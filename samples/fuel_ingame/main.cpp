/*
 * fuel_ingame: End-to-end native ARM32 FUEL Playable Menu -> Continental USA1 / CHALGE1 Loop for PS Vita / Vita3K
 * (Stages E3c + E4a + E4b + E5). Title ID: FUELIG001.
 *
 * Pipeline:
 *   STEP 1  LIBVITA_Common VFS/controller/middleware init + GxmRenderer : RendererZBase (0x3200 bytes) +
 *           internal render-target handle verification + cached 1,584-program game shader build.
 *   STEP 2  Console_Z "BSource User.tsc" retail boot script chain + CareerCatalog (hubinfos.tsc & poi.tsc) +
 *           FSV1 PlayerProfileSave persistence + retail .DPC loading from ux0:/data/fuel/:
 *             - 2D UI & multi-page Fonts_Z: DATAS/LMENU.DPC, DATAS/FONTES.DPC, DATAS/LWYOMING.DPC
 *             - 3D Main Menu scene: WORLD/MENU.DPC (World_Z, Warp_Z skybox, SurfacePc_Z)
 *             - Playable 3D Vehicles: DATAS/VEH.DPC (5 articulated 4-wheel rigs) or DATAS/P_MOTO.DPC
 *             - 3D World, Continental Terrain & Roads: WORLD/CHALGE1.DPC + WORLD/USA1.DPC (4668x4668 Format-6
 *               140 km heightfield, retained 315k-segment GwRoad_Z spatial archive, dynamic play-zone recentering,
 *               Usa1SectorStreamer DisplaySEAD + WorldRef_Z sub-archives, SHARED.DPC cross-archive textures)
 *   STEP 3  Playable _CoreMainLoop (interactive via sceCtrl when pad input is detected; deterministic showcase
 *           for automated Vita3K & PS Vita hardware verification):
 *             - Interactive 3D Main Menu & In-Game Pause/Teleport Menu across 79+ events (CHALGE1, USA1 hubs,
 *               15 USA1 MISSION_COURSEs, 60 EMD career races), 5 vehicles, and 7 weather/daylight presets
 *             - Dynamic 24-hour DaylightManipulator_G + WeatherManager_G lighting/fog & camera-wrapped particles
 *             - ViewportHUD (timer, split/medal target, RPM bar, gear, KMH) + player-up MapHUD road/gate radar
 *             - Live RaceSession medal/fuel progression persisted to ux0:/data/fuel/saves/profile.sav
 *
 * Strictly zero retail game bytes, strings, or asset literals are embedded in this source file.
 */

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <malloc.h>
#include <string>
#include <unordered_map>
#include <vector>

#include <psp2/apputil.h>
#include <psp2/system_param.h>
#include <psp2/gxm.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/dirent.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/controls.h"
#include "fuelgx/language.h"
#include "fuelgx/music_mix.h"
#include "fuelgx/race_alone.h"
#include "fuelgx/race_heat.h"
#include "fuelgx/race_music.h"
#include "fuelgx/music_packs.h"
#include "fuelgx/user_music.h"
#include "fuelgx/livery_wreck.h"
#include "fuelgx/coarse_shadow.h"
#include "fuelgx/io_probe.h"
#include "fuelgx/start_check.h"
#include "fuelgx/vita_notice.h"
#include "fuelgx/card_first.h"
#include "fuelgx/io_meter.h"
#include "fuelgx/jump_parts.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/upload_meter.h"
#include "fuelgx/log_seldom.h"
#include "fuelgx/film_player.h"
#include "fuelgx/film_rules.h"
#include "fuelgx/fit_to_size.h"
#include "fuelgx/flip.h"
#include "fuelgx/headlights.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "fuelgx/frame_workers.h"
#include "fuelgx/ai_traffic.h"
#include "fuelgx/car_occlusion.h"
#include "fuelgx/great_walls.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"
#include "fuelgx/fuel_audio.h"
#include "fuelgx/game_music.h"
#include "fuelgx/procedural_music.h"
#include "fuelgx/game_sound.h"
#include "fuelgx/world_sound.h"
#include "fuelgx/vehicle_sound.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/horizon_glow.h"
#include "fuelgx/picture_exposure.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/game_menu.h"
#include "fuelgx/menu_still.h"
#include "fuelgx/race_display.h"
#include "fuelgx/tutorials.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_vehicle.h"
#include "fuelgx/zone_notice.h"
#include "fuelgx/compass_marks.h"
#include "fuelgx/find_notices.h"
#include "fuelgx/race_flight.h"
#include "fuelgx/race_count_camera.h"
#include "fuelgx/race_end.h"
#include "fuelgx/race_flight_sound.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/falling_scenery.h"
#include "fuelgx/put_back_film.h"
#include "fuelgx/loose_objects.h"
#include "fuelgx/vehicle_debris.h"
#include "fuelgx/screen_effects.h"
#include "fuelgx/lightning.h"
#include "fuelgx/tornado.h"
#include "fuelgx/heap_room.h"
#include "fuelgx/rain_tank.h"
#include "fuelgx/side_thread.h"
#include "fuelgx/snow_tank.h"
#include "fuelgx/wind_tank.h"
#include "fuelgx/solid_check.h"
#include "fuelgx/start_screen.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/vehicle_effects.h"
#include "fuelgx/ground_gloss.h"
#include "fuelgx/vehicle_patches.h"
#include "fuelgx/vehicle_sparks.h"
#include "fuelgx/pilot_fall.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/pilot_vehicle_stream.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/gps_route.h"
#include "fuelgx/race_signs.h"
#include "fuelgx/maverick_model.h"
#include "fuelgx/mesh_order.h"
#include "fuelgx/vista_signs.h"
#include "../../src/retail_ground.h"
#include "../../src/retail_race_route.h"
#include "fuelgx/renderer.h"
#include "fuelgx/renderer_z_base.h"
#include "fuelgx/shader_build.h"
#include "fuelgx/tsc_console.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/retail_shadow.h"
#include "fuelgx/retail_sky_cube.h"
#include "fuelgx/weather_daylight.h"
#include "fuelgx/retail_props.h"
#include "fuelgx/retail_vegetation_gxm.h"
#include "fuelgx/world_axes.h"
#include "fuelgx/world_flyby.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_streaming.h"
#include "fuelgx/retail_water.h"
#include "fuelgx/world_terrain.h"
#include "fuelgx/far_shade_draw.h"
#include "fuelgx/retail_ground_draw.h"
#include "pad_script.h"

extern "C" {
unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u;
int sceUserMainThreadStackSize = 1024 * 1024;
}

#define LOG(...) sceClibPrintf("[fuel_ingame] " __VA_ARGS__)

namespace fuelgx
{
} // namespace fuelgx

namespace
{

using namespace fuelgx;
namespace gs = fuelgx::gameshader;

// Reference-pose captures only (refviews.txt `hudspeed`): the speed shown by the dials and the map zoom.
float g_refHudSpeedMps = 0.0f;

constexpr float kFixedDt = 1.0f / 60.0f;
// Name of the free-ride event at a heliport chosen on the map.
constexpr const char* kHeliportEvent = "HELIPORT";
constexpr int32_t kScreenW = FUELGX_SCREEN_W;
constexpr int32_t kScreenH = FUELGX_SCREEN_H;

// Distinct GxmUploadedScene handle bases above ResourceRegistry's ((entry << 8) | tag) space
// and below kChaseCameraEngineHandle (0x43414D30) and internal target handles (0x7F000100).
constexpr uint32_t kHandleBaseMenuWorld   = 0x10000000u;
constexpr uint32_t kHandleBaseIngameWorld = 0x20000000u;
constexpr uint32_t kHandleBaseVehicles    = 0x30000000u;
constexpr uint32_t kHandleBaseSharedUi    = 0x38000000u;
constexpr uint32_t kHandleBasePilotPlayer  = 0x3A000000u;
constexpr uint32_t kHandleBasePilotAi      = 0x3C000000u;
constexpr uint32_t kHandleBaseLiveryWrecks = 0x5F000000u;
constexpr uint32_t kHandleBaseDebris       = 0x5E000000u;
constexpr uint32_t kHandleBaseFlight       = 0x5D000000u;
constexpr uint32_t kHandleBasePutBack      = 0x5C000000u;
constexpr const char* kPutBackArchive      = "ux0:data/fuel/RTC/TR_DEATH.DPC";

uint32_t g_queueDrawCalls = 0;
uint32_t g_queueDrawErrors = 0;

bool DrawQueuedChecked(const QueueDrawInfo& info, void*)
{
    if (info.marker || !info.item)
        return true;
    const bool ok = gs::DrawQueuedItem(info, nullptr);
    ++g_queueDrawCalls;
    if (!ok)
    {
        if (g_queueDrawErrors < 8u)
            LOG("FAIL DrawQueuedItem: target=%d item=%u\n", static_cast<int>(info.target),
                static_cast<unsigned>(info.itemIndex));
        ++g_queueDrawErrors;
    }
    return ok;
}

bool VitaFileExists(const char* path)
{
    SceIoStat st = {};
    return sceIoGetstat(path, &st) >= 0;
}

// ---- Fallback 1x1 white bitmap + grey-0.5 radiosity bitmap + solid 2D UI material ----------------------------------
alignas(16) uint8_t g_radBitmapRec[0x34] = {};
alignas(16) uint8_t g_radPixels[4 * 4 * 4] = {};
alignas(16) uint8_t g_whiteBitmapRec[0x34] = {};
alignas(16) uint8_t g_whitePixels[4 * 4 * 4] = {};
alignas(16) uint8_t g_solidUiMatRec[0xC4] = {};
constexpr uint32_t kWhiteUiBitmapHandle = 0x0F000001u;

EngineHandleResolver g_prevUiFallbackResolver = nullptr;
Usa1SectorStreamer* g_activeUsa1Streamer = nullptr;

void* UiAndWhiteBitmapResolver(uint32_t handle)
{
    if (handle == kWhiteUiBitmapHandle)
        return g_whiteBitmapRec;
    if (void* skyBm = ResolveSkyDomeBitmapHandle(handle))
        return skyBm;
    if (void* fxBm = ResolveVehicleEffectBitmap(handle))
        return fxBm;
    if (void* screenBm = ResolveScreenEffectBitmap(handle))
        return screenBm;
    if (void* lightningBm = ResolveLightningBitmap(handle))
        return lightningBm;
    if (void* tornadoBm = ResolveTornadoBitmap(handle))
        return tornadoBm;
    if (void* envBm = ResolveSharedEnvCubemapHandle(handle))
        return envBm;
    if (g_activeUsa1Streamer)
    {
        if (void* sbm = g_activeUsa1Streamer->ResolveStreamedBitmapHandle(handle))
            return sbm;
    }
    return g_prevUiFallbackResolver ? g_prevUiFallbackResolver(handle) : nullptr;
}

void InitStaticFallbackResources()
{
    for (int i = 0; i < 16; ++i)
    {
        g_radPixels[i * 4 + 0] = 0x80u;
        g_radPixels[i * 4 + 1] = 0x80u;
        g_radPixels[i * 4 + 2] = 0x80u;
        g_radPixels[i * 4 + 3] = 0xFFu;

        g_whitePixels[i * 4 + 0] = 0xFFu;
        g_whitePixels[i * 4 + 1] = 0xFFu;
        g_whitePixels[i * 4 + 2] = 0xFFu;
        g_whitePixels[i * 4 + 3] = 0xFFu;
    }

    auto initBmp4x4 = [](uint8_t* rec, uint8_t* px, uint32_t hash) {
        std::memset(rec, 0, 0x34u);
        const uint32_t addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(px));
        const int16_t slot = -1;
        const uint16_t kind = 0;
        const int32_t w = 4, h = 4, sz = 64;
        std::memcpy(rec + 0x04u, &hash, 4);
        std::memcpy(rec + 0x0Cu, &addr, 4);
        std::memcpy(rec + 0x10u, &slot, 2);
        std::memcpy(rec + 0x12u, &kind, 2);
        std::memcpy(rec + 0x14u, &w, 4);
        std::memcpy(rec + 0x18u, &h, 4);
        std::memcpy(rec + 0x1Cu, &sz, 4);
        rec[0x20u] = 4u;
        rec[0x29u] = 0u;
        rec[0x2Cu] = 12u; // A8R8G8B8
    };

    initBmp4x4(g_radBitmapRec, g_radPixels, 0x52414430u);
    initBmp4x4(g_whiteBitmapRec, g_whitePixels, 0x57485430u);

    std::memset(g_solidUiMatRec, 0, sizeof(g_solidUiMatRec));
    const float diff[3] = {1.0f, 1.0f, 1.0f};
    const float one = 1.0f;
    const uint16_t bits = 1u;
    const uint32_t whiteH = kWhiteUiBitmapHandle;
    std::memcpy(g_solidUiMatRec + 0x0Cu, diff, 12);
    std::memcpy(g_solidUiMatRec + 0x18u, &one, 4);
    std::memcpy(g_solidUiMatRec + 0x2Cu, &one, 4);
    std::memcpy(g_solidUiMatRec + 0x40u, &one, 4);
    std::memcpy(g_solidUiMatRec + 0x44u, &bits, 2);
    std::memcpy(g_solidUiMatRec + 0x9Cu, &whiteH, 4);
}

const EngineMaterial* SolidUiMaterial()
{
    return reinterpret_cast<const EngineMaterial*>(g_solidUiMatRec);
}

EngineBitmap* DefaultRadiosityBitmap()
{
    return reinterpret_cast<EngineBitmap*>(g_radBitmapRec);
}

// Level ground at the height `user` points to (the rpm probe of the reference poses).
void FlatTerrainCallback(float, float, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    if (outY)
        *outY = *static_cast<const float*>(user);
    if (outNormal)
        *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad)
        *outOnRoad = true;
}

// ---- Terrain callback adapter bridging WorldTerrain to VehiclePhysics --------------------------------------------
void TerrainQueryCallback(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user)
{
    const WorldTerrain* terrain = static_cast<const WorldTerrain*>(user);
    if (terrain && terrain->hasTerrain)
    {
        if (SampleTerrainHeight(*terrain, x, z, outY, outNormal, outOnRoad))
            return;
    }
    if (outY)
        *outY = 0.0f;
    if (outNormal)
        *outNormal = {0.0f, 1.0f, 0.0f};
    if (outOnRoad)
        *outOnRoad = true;
}

float TerrainHeightOnlyCallback(float x, float z, void* user)
{
    const WorldTerrain* terrain = static_cast<const WorldTerrain*>(user);
    float y = 0.0f;
    if (terrain && terrain->hasTerrain && SampleTerrainHeight(*terrain, x, z, &y, nullptr, nullptr))
        return y;
    return 0.0f;
}

// The ground where it is loaded, elsewhere the smooth landscape: never builds the roads of a far place.
float WindGroundCallback(float x, float z, void* user)
{
    float y = 0.0f;
    SampleMarkerHeight(*static_cast<const WorldTerrain*>(user), x, z, &y);
    return y;
}

// The bare height map, at any distance.
float MapHeightCallback(float x, float z, void* user)
{
    float y = 0.0f;
    SampleMapHeight(*static_cast<const WorldTerrain*>(user), x, z, &y);
    return y;
}

// For the fog.
bool TerrainMinHeightCallback(void* user, float x, float z, float* outY)
{
    return SampleMapHeight(*static_cast<const WorldTerrain*>(user), x, z, outY);
}

// Projects a world-space 3D box onto 960x544 screen bounds using ChaseCameraState's viewMatrix & projMatrix.
bool ProjectVehicleScreenBox(const VehicleModel& model, const VehicleState& vehState, const ChaseCameraState& cam,
                             int* outX0, int* outY0, int* outX1, int* outY1,
                             float extraRiderTopY = 0.0f)
{
    const Mat4 worldMat = BuildVehicleChassisWorldMatrix(model, vehState);
    const float topY = model.bboxMax.y + extraRiderTopY;
    const Vec3f corners[8] = {
        {model.bboxMin.x, model.bboxMin.y, model.bboxMin.z},
        {model.bboxMax.x, model.bboxMin.y, model.bboxMin.z},
        {model.bboxMin.x, topY,            model.bboxMin.z},
        {model.bboxMax.x, topY,            model.bboxMin.z},
        {model.bboxMin.x, model.bboxMin.y, model.bboxMax.z},
        {model.bboxMax.x, model.bboxMin.y, model.bboxMax.z},
        {model.bboxMin.x, topY,            model.bboxMax.z},
        {model.bboxMax.x, topY,            model.bboxMax.z},
    };

    float minX = static_cast<float>(kScreenW);
    float minY = static_cast<float>(kScreenH);
    float maxX = -1.0f;
    float maxY = -1.0f;
    int validPts = 0;

    for (int i = 0; i < 8; ++i)
    {
        const Vec3f& c = corners[i];
        const float wx = c.x * worldMat.m[0] + c.y * worldMat.m[4] + c.z * worldMat.m[8]  + worldMat.m[12];
        const float wy = c.x * worldMat.m[1] + c.y * worldMat.m[5] + c.z * worldMat.m[9]  + worldMat.m[13];
        const float wz = c.x * worldMat.m[2] + c.y * worldMat.m[6] + c.z * worldMat.m[10] + worldMat.m[14];

        const float vx = wx * cam.viewMatrix.m[0] + wy * cam.viewMatrix.m[4] + wz * cam.viewMatrix.m[8]  + cam.viewMatrix.m[12];
        const float vy = wx * cam.viewMatrix.m[1] + wy * cam.viewMatrix.m[5] + wz * cam.viewMatrix.m[9]  + cam.viewMatrix.m[13];
        const float vz = wx * cam.viewMatrix.m[2] + wy * cam.viewMatrix.m[6] + wz * cam.viewMatrix.m[10] + cam.viewMatrix.m[14];
        if (vz <= 0.25f)
            continue;

        const float clipX = vx * cam.projMatrix.m[0] + vy * cam.projMatrix.m[4] + vz * cam.projMatrix.m[8]  + cam.projMatrix.m[12];
        const float clipY = vx * cam.projMatrix.m[1] + vy * cam.projMatrix.m[5] + vz * cam.projMatrix.m[9]  + cam.projMatrix.m[13];
        const float clipW = vx * cam.projMatrix.m[3] + vy * cam.projMatrix.m[7] + vz * cam.projMatrix.m[11] + cam.projMatrix.m[15];
        if (clipW <= 0.1f)
            continue;

        const float ndcX = clipX / clipW;
        const float ndcY = clipY / clipW;
        const float sx = (ndcX * 0.5f + 0.5f) * static_cast<float>(kScreenW);
        const float sy = (0.5f - ndcY * 0.5f) * static_cast<float>(kScreenH);
        if (sx < minX) minX = sx;
        if (sy < minY) minY = sy;
        if (sx > maxX) maxX = sx;
        if (sy > maxY) maxY = sy;
        ++validPts;
    }

    if (validPts < 4)
        return false;

    int x0 = static_cast<int>(std::floor(minX));
    int y0 = static_cast<int>(std::floor(minY));
    int x1 = static_cast<int>(std::ceil(maxX));
    int y1 = static_cast<int>(std::ceil(maxY));
    if (x0 < 8) x0 = 8;
    if (y0 < 8) y0 = 8;
    if (x1 > kScreenW - 8) x1 = kScreenW - 8;
    if (y1 > kScreenH - 8) y1 = kScreenH - 8;
    if (x1 - x0 < 24 || y1 - y0 < 20)
        return false;

    *outX0 = x0;
    *outY0 = y0;
    *outX1 = x1;
    *outY1 = y1;
    return true;
}

bool HasPadInteraction(const platform::PadState& pad)
{
    if (pad.held != 0u || pad.pressed != 0u)
        return true;
    return std::fabs(pad.lx) > 0.2f || std::fabs(pad.ly) > 0.2f ||
           std::fabs(pad.rx) > 0.2f || std::fabs(pad.ry) > 0.2f;
}

// ---- Runtime assets container --------------------------------------------------------------------------------------
// A jump to another place behind a black screen, as the original teleports (commands StartFadeToBlack and
// StartFadeFromBlack, 0.3 s each): loading the new place must not show. `cover` is how black the screen is.
struct BlackJump
{
    static constexpr float kFadeTime = 0.3f;
    static constexpr uint32_t kLongestWait = 180u, kLongestShortWait = 20u; // frames
    std::function<void()> go; // waits for the black screen
    float cover = 0.0f;
    uint32_t waited = 0u; // frames behind the black screen since the jump, 0 = none
    bool onSpot = false;  // the place stays: far plants may follow in the open, and the game stands until the picture is clear

    void Begin(std::function<void()> action, bool samePlace = false)
    {
        if (go)
            return;
        go = std::move(action);
        onSpot = samePlace;
    }
    // Once a frame. `complete`: the last frame lacked no ground and plants. True while the game stands still: the screen
    // turns black, or the new place fills in behind it.
    bool Step(float dt, bool complete)
    {
        if (go && cover < 1.0f)
        {
            cover = std::min(1.0f, cover + dt / kFadeTime);
            return true;
        }
        if (go) // a black frame is on the screen
        {
            const std::function<void()> action = std::move(go);
            go = nullptr;
            waited = 1u;
            action();
            return true;
        }
        if (waited > 0u && waited < (onSpot ? kLongestShortWait : kLongestWait) && !(complete && waited > 1u))
        {
            ++waited;
            return true;
        }
        waited = 0u;
        cover = std::max(0.0f, cover - dt / kFadeTime);
        onSpot = onSpot && cover > 0.0f;
        return onSpot;
    }
};

constexpr uint32_t kMaxPilotFalls = 3u;
struct HuntDriver // see DriveHunt
{
    std::vector<Vec3f> way;    // of the prey, what the player has still to drive
    std::vector<float> speeds; // the prey's there
    float seconds = 0.0f, still = 0.0f, told = 0.0f;
    float fastest = 0.0f, preyFastest = 0.0f, preyWay = 0.0f; // m/s, m
    uint32_t caught = 0u;
};

// The vehicles of the opponents, or of the free ride, as they come from the card.
struct ComputerVehicles
{
    DpcScene scene;
    VehicleCatalog catalog;
    std::vector<int32_t> specIndices;
    MultiCategoryShowcaseStats stats;
};

struct VehiclesAhead
{
    ComputerVehicles read;
    bool ok = false; // these three when the thread has ended
    uint32_t micros = 0u;
    bool asked = false; // begun with the question of the pause menu, not with the results
    std::atomic<bool> stop{false}, ended{false};
    std::unique_ptr<SideThread> thread;
    ~VehiclesAhead() { stop = true; } // then the thread, the last member, is waited for
};

struct IngameSession
{
    dpc::ResourceRegistry uiReg;
    const dpc::LoadedMaterial* matMenuCard = nullptr;
    const dpc::LoadedMaterial* matSplash = nullptr;
    const dpc::LoadedFont* fontSmall = nullptr;
    const dpc::LoadedFont* fontLarge = nullptr;
    StartScreen startScreen;
    std::function<void(float)> loadingPicture; // a picture of the loading screen, for the jumps
    OwedFilms owedFilms; // of the zones, played once the place of a jump is loaded
    std::function<FilmStart(const std::string&, bool withSoundOnly)> playFilm; // empty when no film plays, as in the runs of the tests
    bool startCover = false; // the screen over the first camp keeps the picture of the start
    // The statistics on the screen of the jumps: written before its thread starts, taken in a random order, none twice
    // before all seven have been shown.
    std::string statisticLines[kLoadingStatistics];
    uint8_t statisticOrder[kLoadingStatistics] = {0, 1, 2, 3, 4, 5, 6};
    uint32_t statisticAt = kLoadingStatistics;
    float loadingSec = 0.0f; // since the jump began
    float startBackdrop = 0.0f; // of its picture behind the menu
    bool starting = false; // the start still loads the world: no terrain, streamer or vehicle to ask
    // For the log: when the jump was asked for and when its loading picture first showed, and the frames of a flight.
    uint64_t jumpAskedUs = 0u, jumpPictureUs = 0u, jumpLoadUs = 0u, jumpLoadedUs = 0u, jumpStandsUs = 0u, jumpFirstUs = 0u;
    uint32_t jumpLongestUs = 0u; // of the pictures from the end of the load to the clear picture
    struct FlightClock
    {
        bool flying = false;
        int kind = 0;
        uint32_t frames = 0u, slow33 = 0u, slow50 = 0u, longestUs = 0u, longestAt = 0u, heapPeakKiB = 0u, underruns = 0u;
        float sec = 0.0f;
    } flightClock;

    bool hasMenuWorld = false;
    WorldScene menuWorldScene;
    GxmUploadedScene menuWorldGpu;
    GxmWorldRenderPack menuWorldPack;

    bool hasIngameWorld = false;
    std::string ingameLevelName = "CHALGE1";
    WorldScene ingameWorldScene;
    GxmUploadedScene ingameWorldGpu;
    GxmWorldRenderPack ingameWorldPack;

    WorldTerrain terrain;
    std::shared_ptr<TerrainRecenterJob> terrainJob;
    RetailGroundRenderer ground;
    FarShadeRenderer farShade;
    RetailVegetationRenderer vegetation;
    bool tilesAhead = false; // StepTilesAhead has brought plants and ground up to this picture, for a viewer at tilesAheadEye
    Vec3f tilesAheadEye = {0.0f, 0.0f, 0.0f};
    RetailProps props; // drawn by usa1Streamer
    bool propsAfterFill = false; // whoever loads a place calls FinishPlaceProps after FillPlace
    struct PlantsAhead // `plantsahead`: the plants of the new place are made while the rest of it loads (StartPlantsAhead)
    {
        Vec3f eye;
        uint32_t tiles = 0u, micros = 0u;
        std::atomic<bool> ended{false};
        std::unique_ptr<SideThread> thread; // last: it ends before the rest goes
    };
    bool plantsAheadMay = false; // a jump loads and calls FillPlace afterwards
    std::unique_ptr<PlantsAhead> plantsAhead;
    uint32_t placedCollidersSerial = 0;
    VegetationDrawStats peakVegetation;
    WorldTerrainBuildOptions terrainOpts;
    Vec3f chalge1InitialFocus = {0.0f, 0.0f, 0.0f};

    std::string vehArchiveName = "VEH.DPC";
    DpcScene vehScene;
    VehicleCatalog vehCatalog;
    GxmUploadedScene vehGpu;
    uint32_t selectedVehicle = 0;

    VehicleState vehState;
    ChaseCameraState chaseCam;

    // Stage E4b: Cross-archive SHARED.DPC + USA1.DPC sector streamer, race checkpoints & Rtc_Z, sceAudioOut mixer.
    SharedArchiveCatalog sharedCatalog;
    Usa1SectorStreamer usa1Streamer;
    bool usa1DrawOverlay = false;
    uint32_t extractedUsa1Courses = 0;
    uint32_t extractedEmdCourses = 0;
    uint32_t extractedChallengeCourses = 0;
    std::vector<RaceCourse> usa1Courses;
    std::vector<RaceCourse> emdCourses;
    std::vector<RaceCourse> emdChallengeCourses;

    bool hasRaceCourse = false;
    RaceCourse activeCourse;
    RaceSession raceSession;
    std::unique_ptr<AiOpponentState> playerDriver; // Drives the player's vehicle in a test
    std::unique_ptr<HuntDriver> huntDriver;        // the same in a hunt
    RaceRewardState raceRewards[3] = {}; // of the race that ended last
    RaceSignModels raceSignModels;
    std::vector<MovedObjects::Piece> raceSigns; // Drawn by the world streamer
    uint64_t raceSignState = 0u;                // What raceSigns was built for
    uint32_t vistaSignLod = 0u;                 // kVistaSignName; after the signs of a race in raceSigns
    uint32_t wreckageLods[tornado::kWreckageModels] = {}; // Models that fly round the tornado
    tornado::Wreckage wreckage;
    RetailStorm storm;                          // Where the tornado is, for the vehicles
    float stormBreakWait = 0.0f;
    uint32_t stormHeld = 0u;                    // Whom it has, for the log
    uint32_t chaseHelicopterLod = 0u;           // kChaseHelicopterName; the last of raceSigns in a Chopper Chase

    // Stage E5: Career/Hub catalog, playable events, FSV1 profile save, menu controller, & dynamic weather/daylight.
    CareerCatalog careerCatalog;
    std::vector<PlayableEvent> playableEvents;
    uint32_t activeEventIdx = 0;
    PlayerProfileSave profileSave;
    std::string profileSavePath = "ux0:data/fuel/saves/profile.sav";
    ControlBindings controls; // Options > Controls > Custom Config, in a file of its own beside the save
    std::string controlsPath = "ux0:data/fuel/saves/controls.cfg";
    bool profileLoadedOnBoot = false;
    int32_t languageChoice = kLanguageAuto, languageRead = 1; // ttNN.pc
    uint32_t languagesThere = 0u;
    std::string languagePath = "ux0:data/fuel/saves/language.cfg";
    bool profileSaveVerified = false;
    bool raceCompletionRecorded = false;
    IngameMenuState menuState;
    WeatherDaylightState weatherState;
    WeatherFrameOutput weatherOut;
    WeatherParticleSystem weatherParticles;
    bool userPickedWeather = false;
    RaceWeather raceWeather; // of the race entered last
    bool hasRaceWeather = false;
    float raceWeatherShare = 0.0f; // the greatest so far
    DayClock dayClock;
    int dayClockFrom = 0; // the tunable "dayclock" from which on it runs, 0: never
    int32_t vehicleBeforeRace = -1; // the player's own vehicle while a race has forced another one
    uint32_t usa1TerrainRecenterCount = 0;
    uint32_t peakWeatherParticlesDrawn = 0;

    // Stage E6: Retail vehicle specs/liveries/unlocks (E6a), multi-car AI & hub traffic (E6b), & OBB collision (E6c).
    VehicleSpecDatabase vehSpecDb;
    std::vector<int32_t> vehSpecIndices;
    uint32_t opponentPictures = 0u; // of the race so far with opponents, see CheckOpponentTextures
    MaverickModel maverick; // Behind the others in vehCatalog and vehSpecIndices, free ride only
    std::vector<int32_t> loadedRaceSpecs; // The opponents' vehicles in vehCatalog; empty: the free-ride set
    std::unique_ptr<VehiclesAhead> vehiclesAhead; // the free-ride set, read while the results of a race or the question whether to leave it are shown
    uint32_t matchedVehSpecs = 0;

    AiTrafficCatalog aiTrafficCatalog;
    AiRacePack aiRacePack;
    HubTrafficPack hubTrafficPack;
    bool hasActiveHubTraffic = false;
    uint32_t peakAiVehiclesDrawn = 0;
    uint32_t peakHubTrafficActive = 0;

    PhysicWorldIndex physicWorld;
    PhysicWorldIndex usa1PhysicWorld;
    PhysicWorldIndexBuilder usa1PhysicBuilder;
    uint32_t stepsOfPicture = 0u; // of the simulation since the last picture, for the csv
    LooseObjects looseObjects;       // Of USA1.DPC and its sub-archives
    FallingScenery fallingScenery;   // Of the race
    std::vector<uint32_t> fallingSounds; // of it
    bool looseMission = false;       // A mission was on in the last frame
    uint32_t totalWorldCollisionHits = 0;
    uint32_t totalVehicleCollisionHits = 0;

    RtcScene rtcScene;
    uint32_t totalRtcSequences = 0;
    bool rtcPoseVerified = false;

    // Stage E7: Visual authenticity overhaul — retail SHARED.DPC UI atlas, Navigator3dHUD, procedural sky/cloud/sun dome,
    // & 0x008562C0 Post-FX chain.
    SharedUiAtlas uiAtlas;
    GameMenu gameMenu; // the original's menus
    RaceDisplay raceDisplay; // checkpoints, time and ranking during a race
    Tutorials tutorials;     // the original's pop-ups, once per profile
    TutorialPopup tutorialPopup;
    MenuEvent tutorialStart; // "start the race", held back while its pop-ups are read
    bool tutorialsInScript = false; // a play list asks for them; otherwise they are off under one
    uint32_t tutorialsAsked = 0u;   // and may name some to see in free ride, a bit each
    char riderName[64] = "PLAYER";     // the player's row of the ranking: the user name of the console
    int32_t raceNames[kMaxAiOpponents] = {}; // texts of the opponents' names, 1500..1573
    uint32_t raceNamesCourse = 0u;
    float raceNamesElapsed = 0.0f;
    float raceDisplayMaxMicros = 0.0f;
    DrivePad drivePad;
    RaceDisplayValues raceShown;    // distances and ranking, measured a few times per second
    float raceMeasureClock = 0.0f;
    bool raceFirstPicture = false;
    uint32_t raceValuesMicros = 0u; // the most expensive measuring since the last log line
    uint32_t raceDisplayFrames = 0u;
    std::vector<int32_t> playableOfSpec; // vehicle number per spec entry, -1 without a model
    GxmSkyDomePack skyDomePack;
    RetailWater water;
    uint16_t vignetteSlot = kNoTextureSlot;
    VehicleEffects effects; // What the wheels of all vehicles throw up and leave on the ground
    GxmVehicleEffects gxmEffects;
    SnowTank snowTank;
    GxmSnowTank gxmSnow;
    WindTank windTank;
    WindDust windDust;
    GxmWindTank gxmWind;
    RainTank rainTank;
    RainMist rainMist;
    RainSplashes rainSplashes;
    GxmRain gxmRain;
    DamageSmokes damageSmokes;
    int dentWait = 0; // steps until the dents may change again
    VehicleSparks sparks;
    VehiclePatches patches;
    Lightning lightning;
    GxmLightning gxmLightning;
    VehicleDebris debris;
    GxmVehicleDebris gxmDebris;
    uint32_t debrisThrown = 0u, peakDebrisDraws = 0u, ridersFallen = 0u;
    uint64_t effectsUs = 0u;    // CPU time of the steps
    uint32_t effectsSteps = 0u;

    // What the drivers do: the player, the racers, the traffic
    PilotMotion pilots[1u + kMaxAiOpponents + kMaxHubTrafficVehicles];
    PilotFall falls[kMaxPilotFalls]; // riders off their bikes and quads, the first is the player's
    PilotSkinSet pilotSkins; // of the picture that is built
    uint32_t pilotRanks[1u + kMaxAiOpponents] = {}; // Of the last step, 0 = none
    float pilotRankWait[1u + kMaxAiOpponents] = {}; // Seconds until the next gesture for a change of rank
    bool pilotsFinished = false;
    uint32_t activeRoadIndex = 0u;
    float activeRoadStartMeters = 24.0f;
    float runtimeAnimSec = 0.0f;
    float spawnAnimSec = 0.0f; // runtimeAnimSec of the last event start or region change (zone_notice.h)
    ZoneNotice zoneNotice;
    FlightSound flightSound;
    GxmPutBackFilm putBackFilm; // over the way back onto the track
    PutBackClock putBackClock;
    int putBackSound = -1;     // sample of the bank
    bool putBackHeard = false; // the sound of this transition has been started
    uint32_t putBackDraws = 0u, putBackMicros = 0u; // of the last picture, and the longest
    RaceEnd raceEnd;          // from the finish until the race is left (race_end.h)
    RaceEndFilm raceEndFilm;
    RaceResultData raceResultBase;            // what the pages after this race show and is known at its start
    std::vector<uint32_t> raceResultPictures; // of the player's vehicle, then of the opponents'
    struct FinishClock                        // where the time of the picture of the finish goes, microseconds
    {
        uint64_t beganUs = 0u; // of that picture, 0: none or reported
        uint32_t reward = 0u, result = 0u, pages = 0u, save = 0u, world = 0u, draw = 0u, page = 0u;
        uint32_t picture = 0u, longestAfter = 0u, loads = 0u;
    } finishClock;
    bool countCamera = false; // the countdown of this race runs under the camera of race_count_camera.h
    GxmFlightHelicopter flightHelicopter;
    bool postFxEnabled = true;
    uint32_t peakNav3dChevrons = 0u;
    uint32_t peakGpsRoutePoints = 0u; // of the small map's route
    // The GPS route (gps_route.h) and what the HUD gets of it.
    GpsGuide gpsGuide;
    std::unique_ptr<RouteRoads> gpsRoads;
    float gpsAt = 0.0f;
    std::vector<float> gpsRouteXZ;
    Vec3f gpsArrowAt[kRouteChevrons] = {}, gpsArrowDir[kRouteChevrons] = {};
    uint32_t gpsArrows = 0u;
    uint32_t peakVehicleParticles = 0u;

    // Stage E8a: DATAS/PILOT.DPC rider/driver skinning, MultiCategoryVehicleBank, & SHARED.DPC 0xD971E273 cubemap.
    PilotArchiveStreamer pilotStreamer;
    PilotOutfitAsset pilotOutfitPlayer;
    PilotOutfitAsset pilotOutfitAi;
    MultiCategoryVehicleBank categoryVehBank;
    MultiCategoryShowcaseStats categoryShowcaseStats;
    SharedEnvCubemap sharedEnvCube;
    uint32_t envCubePatchedMats = 0u;
    uint32_t peakPilotsDrawn = 0u;
    uint32_t totalPilotSubmeshesDrawn = 0u;

    // Stage E8b: StuntHUD (0x009AC16C) airtime/stunt Fuel tracker & 7-mode / 190-challenge verification telemetry.
    StuntTracker stuntTracker;
    uint32_t peakHelicoDraws = 0u;
    uint32_t verifiedDopplerCaptures = 0u;
    uint32_t verifiedCpTimerBonuses = 0u;
    uint32_t verifiedKnockOutElims = 0u;

    // Stage E9: Retail trtext/tt01.pc localization, full 6-tab retail menus, LOD1 IK-mounted rider,
    //           SHARED.DPC + USA1.DPC GenWorld_Z catalog textures.
    TrTextCatalog trText;
    uint32_t uiIconsResolved = 0u;
    uint32_t menuTabsRenderedMask = 0u; // one bit per MenuTab
    uint32_t menuViewsDrawn = 0u, menuMissing = 0u, menuStageDraws = 0u;
    PlacedObjectStats peakProps;
    uint32_t bonusVehiclesIndexed = 0u;
    int32_t heroBikeVehicleIdx = -1;
    bool lod1ShowcaseActive = false;

    // Stage R1: Dedicated <= 3.5 MiB on-demand 78-vehicle LOD1 player slot + compact LOD3 AI/traffic pack,
    //           19 USA1 START1 hub camp spawns, MusicManager_G + vehicle sounds,
    //           live RtcCutscenePlayer, Free-Roam POI/Doppler/Maverick discovery, near-grass ring & water planes.
    GxmPlayerVehicleSlot playerVehSlot;
    bool usePlayerVehSlot = false;
    uint32_t totalPlayableVehicles = 0u;
    int32_t starterBuggyPlayableIdx = -1;
    int32_t heroBikePlayableIdx = -1;
    int32_t showcaseQuadPlayableIdx = -1;
    int32_t showcaseBuggyPlayableIdx = -1;
    std::vector<Usa1HubCampSpawn> hubCampSpawns;
    RtcCutscenePlayer rtcPlayer;
    RtcCutsceneOutput rtcOut;
    FindNotices notices; // spotted, found, caught, fuel, trophies
    FindNoticePanel noticePanel;
    uint32_t peakWaterDraws = 0u;
    uint32_t peakSubArchiveTextures = 0u;
    uint32_t totalRtcCutscenesPlayed = 0u;
    TrophyWatch trophyWatch;
    int32_t campInside = kCampUnknown; // CampEntered
    std::vector<uint32_t> trophyQueue; // won and not yet announced
    bool holdingsDue = false;          // something was gained that no gathered menu data has seen yet
    bool announceTrophies = false;     // not in runs whose pictures are compared
    BlackJump jump;
    uint64_t leaveBlackUs = 0u, leaveWorkUs = 0u; // of a race left on the spot: the screen is black, the work behind it is done
    uint32_t totalFreeRoamDiscoveries = 0u;

    // Stage R2a: 2-slice reversed-Z PCF shadow atlas, scattering vehicle dirt/damage, tire skidmarks,
    //            screen water/mud/dirt FX, & Special-Race Tornado/SandStorm/SuperCell disasters.
    RetailShadows shadows;
    bool shadowsEnabled = true;
    ScreenEffects screenEffects;
    GxmScreenEffects gxmScreenEffects;
    DisasterAnimState disasterState;
    GxmDisasterRenderPack disasterPack;
    GxmSandStorm sandStorm;
    tornado::State tornado; // with gxmTornado in place of the port's own shape
    GxmTornado gxmTornado;

    // Stage R2b: IT_FUEL barrel clusters, CarcasseLivery_DYN 3D field wrecks, & 10-slot Race Editor.
    LiveryWreckMeshBank liveryWreckBank;
    GxmLiveryWreckRenderPack liveryWreckPack; // the rusty car, where the vehicle of the livery is not in memory
    LiveryWreckVehicle liveryWreck;
    uint32_t peakWreckVehicleDraws = 0u;
    CompassMarks compass; // what the compass and the small map mark in free ride
    int compassRegion = -1; // of the world, and the zone it is
    int32_t compassZone = -1;
    CompassSeen compassSeen; // since the last look for tutorials and notices
    uint32_t compassMicros = 0u, compassSteps = 0u, compassPeakMicros = 0u, compassMostNear = 0u;

    uint32_t peakShadowCasterDraws = 0u;
    uint32_t peakSkidDecalDraws = 0u;
    uint32_t worldBillboards = 0u; // of the last frame: mist cards, glows
    uint32_t peakWorldBillboards = 0u;
    uint32_t peakScreenFxDraws = 0u;
    uint32_t peakDisasterDraws = 0u;
    uint32_t peakLiveryWreckDraws = 0u;
    uint32_t totalFuelBarrelsCollected = 0u;
    uint32_t verifiedEditorCustomGates = 0u;

    AudioMixer audioMixer;
    VitaAudioDriver audioDriver;
    MusicPlayer musicPlayer;
    ProceduralMusicPlayer proceduralMusic;
    MusicMix musicMix; // Which of the two plays
    RaceMusicPlayer raceMusic;
    MyMusic myMusic; // For the whole session: it keeps the order of the files
    RaceHeat raceHeat;
    RaceMusicStats raceMusicStats; // Of the race that is played, for the log
    bool raceMusicRan = false;
    float raceDownSec = 0.0f;      // How long the car has been on its roof
    MusicManager music;
    MusicSituation musicSituation;
    float musicSituationAge = 1.0f; // Seconds
    uint32_t musicGapsLogged = 0u;
    SoundBank soundBank;
    VehicleSoundSystem vehicleSounds;
    GameSoundSystem gameSounds;
    WorldSoundSystem worldSounds;
    WorldFlyby flyby;
    uint32_t vehicleSoundSteps = 0u, vehicleSoundMicros = 0u, vehicleSoundMicrosMax = 0u; // Of the game's thread
    // Stands in for the engine of a vehicle without a sound table
    DpcSoundClip procEngineClip;
    VoiceId procEngineVoice = kInvalidVoiceId;
};

// The vehicle the save keeps: the player's own, not one a race has forced.
static uint32_t OwnVehicle(const IngameSession& sess)
{
    return sess.vehicleBeforeRace >= 0 ? static_cast<uint32_t>(sess.vehicleBeforeRace) : sess.selectedVehicle;
}

// The weather maps of the world, for free ride and what a race leaves open: 0 clear weather in their place.
tune::Tunable gWeatherMap("weathermap", 1);
// 1: the maps of fog, rain and clouds from a tenth on, the air by fog^4 and in rain at least half of it, as in the original; 0: as the port had it.
tune::Tunable gWeatherFix("weatherfix", 1);
tune::Tunable gHazeMap("hazemap", 1); // 1: the haze is thinner where the land is dry, as in the original; 0: as thick everywhere

// Weather, light and scattering constants of the frame for a camera at `eye`.
void EvaluateSessionWeather(IngameSession& sess, const Vec3f& eye, perf::Section before = perf::kSecUpdate)
{
    const perf::SectionScope part(perf::kSecWeather, before);
    if (sess.weatherState.hasAmounts)
    {
        WeatherMapSample map;
        if (gWeatherMap.get() != 0)
            SampleWeatherMaps(sess.terrain, eye.x, eye.z, &map, gWeatherFix.get() == 0);
        SetWeatherMap(&sess.weatherState, map, eye.y);
    }
    WeatherView view;
    view.rootFog = gWeatherFix.get() == 0;
    view.eye = eye;
    view.minGroundY = RetailMinGround(eye, &TerrainMinHeightCallback, &sess.terrain, eye.y);
    if (gHazeMap.get() != 0)
        view.humidity = SampleHumidity(sess.terrain, eye.x, eye.z);
    if (sess.sandStorm.built)
    {
        view.stormAmount = sandstorm::StormAmount(sess.sandStorm.nearestMeters);
        view.leastFog = view.rootFog ? sandstorm::RootFogAmount(view.stormAmount) : view.stormAmount;
    }
    EvaluateWeatherDaylight(sess.weatherState, view, &sess.weatherOut);
}

tune::Tunable gLightning("lightning", 1); // 0: only thunder; 2: bolts without the white flash; 3: the flash stays, for pictures

tune::Tunable gWindTurn("windturn", 1); // 1: the wind turns with the place, has gusts and bends smoke, as in the original; 0: one steady direction

// Wind, then rain, motes and snow around the camera, splashes around the vehicle.
void StepFallingWeather(IngameSession& sess, float dt)
{
    if (gWindTurn.get() > 0 && sess.weatherState.hasAmounts)
    {
        const bool tornado = sess.disasterState.kind == SpecialRaceDisasterKind::Tornado;
        wind::Step(&sess.weatherState.wind, sess.vehState.position, tornado ? &sess.disasterState.worldPos : nullptr, dt);
        sess.weatherState.windVelocity = wind::Now(sess.weatherState.wind, wind::kFull * sess.weatherState.amounts.wind);
        SetWorldParticleWind(sess.weatherState.windVelocity);
    }
    else
    {
        sess.weatherState.wind = wind::State();
        SetWorldParticleWind({0.0f, 0.0f, 0.0f});
    }
    StepWeatherParticles(&sess.weatherParticles, sess.weatherOut, sess.chaseCam.eye, sess.chaseCam.forward, dt);
    const float rain = sess.weatherOut.rainIntensity;
    StepRainTank(&sess.rainTank, rain, sess.vehState.velocity, sess.weatherState.windVelocity, dt);
    StepRainMist(&sess.rainMist, rain, sess.vehState.position, sess.weatherState.windVelocity, RainMistPuffs(), dt);
    StepRainSplashes(&sess.rainSplashes, rain, sess.vehState.position, &TerrainHeightOnlyCallback, &sess.terrain, dt);
    StepSnowTank(&sess.snowTank, sess.weatherOut.retail.snow, sess.weatherState.windVelocity, dt);
    const Vec3f& v = sess.vehState.velocity;
    StepWindTank(&sess.windTank, sess.weatherState.windVelocity, std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z), dt);
    StepWindDust(&sess.windDust, sess.weatherState.windVelocity, sess.chaseCam.eye, sess.chaseCam.forward, WindDustOne(), dt);
}

// 0: no clock, free ride stands at 13:30; 1: when somebody plays; 2: also in play lists. Never in automated runs and reference views.
tune::Tunable gDayClock("dayclock", 1);
// Hour behind the menu of a camp while the clock runs: 20:00 as in the original (0x0046ABD0); -1: that of the clock.
tune::Tunable gCampHour("camphour", 20);

bool DayClockRuns(const IngameSession& sess) { return sess.dayClockFrom > 0 && gDayClock.get() >= sess.dayClockFrom; }

// Free ride has the weather of the place, from the maps of the world.
void UseFreeRideWeather(IngameSession& sess, bool campMenu = false)
{
    if (sess.userPickedWeather)
        return;
    float hour = 13.5f;
    if (DayClockRuns(sess))
        hour = campMenu && gCampHour.get() >= 0 ? static_cast<float>(gCampHour.get() % 24) : sess.dayClock.hour;
    InitWeatherDaylight(&sess.weatherState, WeatherPreset::Clear, hour);
    SetWeatherAmounts(&sess.weatherState, WeatherAmounts());
    sess.menuState.selectedWeatherIdx = 0u;
}

// While the game runs, in a race and its ending too.
void StepDayClock(IngameSession& sess, float dt)
{
    if (!DayClockRuns(sess))
        return;
    sess.dayClock.Step(dt);
    if (!sess.hasRaceCourse && !sess.userPickedWeather)
        sess.weatherState.timeOfDayHours = sess.dayClock.hour;
}

// Weather and hour of a race go with the player's way to the finish until the race is over (race_weather.h). Not with a weather of the
// player's choice, nor after `time` in a list of views.
void StepRaceWeather(IngameSession& sess)
{
    if (!sess.hasRaceCourse || !sess.hasRaceWeather || sess.userPickedWeather || !sess.weatherState.hasAmounts ||
        sess.raceSession.phase != RacePhase::Racing || !sess.activeCourse.hasFinishGate)
        return;
    const Vec3f &from = sess.activeCourse.startPos, &to = sess.activeCourse.finishGate.center, &at = sess.vehState.position;
    const float share = RaceWeatherShare(from.x, from.z, to.x, to.z, at.x, at.z);
    sess.raceWeatherShare = std::max(sess.raceWeatherShare, share);
    SetWeatherAmounts(&sess.weatherState, RaceWeatherAt(sess.raceWeather, share));
    if (sess.raceWeather.startHour >= 0.0f)
        sess.weatherState.timeOfDayHours = RaceHourAt(sess.raceWeather, sess.raceWeatherShare);
}

const Vec4f kBlack = {0.0f, 0.0f, 0.0f, 1.0f};

uint32_t GetSelectableVehicleCount(const IngameSession& sess)
{
    if (sess.usePlayerVehSlot && sess.totalPlayableVehicles > 0u)
        return sess.totalPlayableVehicles;
    return static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
}

int32_t GetSpecIndexForModel(const IngameSession& sess, uint32_t modelIdx)
{
    return modelIdx < sess.vehSpecIndices.size() ? sess.vehSpecIndices[modelIdx] : -1;
}

const VehicleSpecEntry* GetVehicleSpecForModel(const IngameSession& sess, uint32_t modelIdx)
{
    return sess.vehSpecDb.GetEntry(GetSpecIndexForModel(sess, modelIdx));
}

const VehicleModel* GetActivePlayerModel(const IngameSession& sess)
{
    if (sess.usePlayerVehSlot && !sess.playerVehSlot.catalog.vehicles.empty())
        return &sess.playerVehSlot.catalog.vehicles[0];
    if (!sess.vehCatalog.vehicles.empty())
        return &sess.vehCatalog.vehicles[sess.selectedVehicle % static_cast<uint32_t>(sess.vehCatalog.vehicles.size())];
    return nullptr;
}

const VehicleSpecEntry* GetActivePlayerSpec(const IngameSession& sess)
{
    if (sess.usePlayerVehSlot)
    {
        if (sess.playerVehSlot.specIndex >= 0)
            return sess.vehSpecDb.GetEntry(sess.playerVehSlot.specIndex);
        PlayableVehicleDescriptor desc;
        if (sess.categoryVehBank.GetPlayableVehicleDescriptor(sess.selectedVehicle, &desc) && desc.specDbIndex >= 0)
            return sess.vehSpecDb.GetEntry(desc.specDbIndex);
    }
    return GetVehicleSpecForModel(sess, sess.selectedVehicle);
}

// The same for any vehicle the player can have, without loading it.
const VehicleSpecEntry* SpecOfSelectable(const IngameSession& sess, uint32_t vehIdx)
{
    if (!sess.usePlayerVehSlot)
        return GetVehicleSpecForModel(sess, vehIdx);
    PlayableVehicleDescriptor desc;
    return sess.categoryVehBank.GetPlayableVehicleDescriptor(vehIdx, &desc) && desc.specDbIndex >= 0
        ? sess.vehSpecDb.GetEntry(desc.specDbIndex) : nullptr;
}

// The vehicle of the save. A Damocles that an older build let the player choose becomes another one of theirs, see kDamoclesRace.
uint32_t StoredVehicle(const IngameSession& sess, uint32_t count)
{
    const uint32_t stored = sess.profileSave.selectedVehicleIdx % count;
    const int32_t damocles = sess.categoryVehBank.FindPlayableVehicleByMeshCrc(kDamoclesMesh);
    if (static_cast<int32_t>(stored) != damocles)
        return stored;
    for (uint32_t i = 0u; i < count; ++i)
        if (static_cast<int32_t>(i) != damocles && sess.profileSave.IsVehicleOwned(i))
            return i;
    return static_cast<uint32_t>(std::max(sess.starterBuggyPlayableIdx, 0));
}

bool SelectAndStreamPlayerVehicle(Renderer* r, IngameSession& sess, uint32_t vehIdx)
{
    const uint32_t count = GetSelectableVehicleCount(sess);
    if (count == 0u)
        return false;
    const uint32_t safeIdx = vehIdx % count;
    sess.selectedVehicle = safeIdx;
    sess.menuState.selectedVehicleIdx = safeIdx;
    if (!sess.usePlayerVehSlot)
        return true;
    sess.playerVehSlot.coarseShadow = true;
    return ActivatePlayerVehicleOnGxm(r, sess.categoryVehBank, safeIdx, &sess.playerVehSlot,
                                      sess.sharedEnvCube.loaded ? &sess.sharedEnvCube : nullptr,
                                      safeIdx < 128u ? sess.profileSave.vehicleLivery[safeIdx] : 0u);
}

uint32_t PlayerPaint(const IngameSession& sess)
{
    return sess.selectedVehicle < 128u ? sess.profileSave.vehiclePaint[sess.selectedVehicle] : 0u;
}

uint32_t FindHubIndexByNameOrCrc(const CareerCatalog& career, const std::string& hubName)
{
    if (hubName.empty() || career.hubs.empty())
        return 0u;
    const uint32_t crc = ConstZounaNameId(hubName.c_str());
    for (size_t i = 0u; i < career.hubs.size(); ++i)
    {
        if (career.hubs[i].nameCrc == crc)
            return static_cast<uint32_t>(i);
    }
    return 0u;
}

MaverickModel::Shared SharedVehicles(IngameSession& sess)
{
    return {&sess.categoryVehBank, &sess.vehSpecDb, sess.sharedEnvCube.loaded ? &sess.sharedEnvCube : nullptr,
            &sess.vehCatalog, &sess.vehSpecIndices, &sess.hubTrafficPack};
}

void UpdateMaverick(Renderer* r, IngameSession& sess, bool wait = false)
{
    if (sess.hasActiveHubTraffic && !sess.hasRaceCourse)
        sess.maverick.Update(r, SharedVehicles(sess), sess.aiTrafficCatalog.trafficZones, sess.vehState.position, wait);
}

// `*scene` and `*gpu`: where vehicle `model` of vehCatalog is drawn from.
void ComputerVehicleScene(const IngameSession& sess, uint32_t model, const DpcScene** scene, const GxmUploadedScene** gpu)
{
    const ExtraVehicleModel own = sess.maverick.Extra();
    *scene = model == own.index ? own.scene : &sess.vehScene;
    *gpu = model == own.index ? own.gpu : &sess.vehGpu;
}

// Reads the vehicles of the opponents, or with an empty list one of every category and the traffic. Not yet for the GPU.
bool ReadComputerVehicles(const MultiCategoryVehicleBank& bank, const std::vector<int32_t>& raceSpecs, ComputerVehicles* out,
                          const std::atomic<bool>* stop = nullptr)
{
    static constexpr const char* kTrafficMeshIds[] = {"MESH_ID_FLOTTE_BIGTRUCK_1", "MESH_ID_FLOTTE_JEEP_1", "MESH_ID_TRAFFIC_TRUCK"};
    MultiCategoryShowcaseOptions options;
    options.maxTotalSceneBytes = 7u * 1024u * 1024u;
    options.maxDiffuseDim      = 256u;
    options.maxAuxTextureDim   = 128u;
    options.preferredLod       = CategoryVehicleLod::Lod3;
    options.raceSpecs          = raceSpecs.data();
    options.raceSpecCount      = static_cast<uint32_t>(raceSpecs.size());
    options.stop               = stop;
    if (raceSpecs.empty())
    {
        options.trafficMeshIds     = kTrafficMeshIds;
        options.trafficMeshIdCount = static_cast<uint32_t>(std::size(kTrafficMeshIds));
    }
    if (!bank.BuildMultiCategoryShowcaseScene(&out->scene, &out->catalog, &out->specIndices, &options, &out->stats) ||
        out->catalog.vehicles.empty())
        return false;
    OrderSceneTriangles(&out->scene, false, "computer's vehicles");
    return true;
}

tune::Tunable gVehiclesAhead("vehiclesahead", 1); // 0: the vehicles of the free ride are read behind the black screen

// The race is over and its results are shown: the player goes on to the free ride, to a camp or to a race. Or it stands still
// under the question whether to leave it (`asked`). Only here: while somebody drives, 14 MB from the card could be felt.
void ReadVehiclesAhead(IngameSession& sess, bool asked = false)
{
    constexpr uint32_t kRoom = 16u * 1024u * 1024u; // 5 MiB that stay and what it takes to unpack them
    if (gVehiclesAhead.get() <= 0 || !sess.usePlayerVehSlot || sess.vehiclesAhead || sess.loadedRaceSpecs.empty() ||
        !HeapHasRoom(kRoom, "vehicles ahead"))
        return;
    sess.vehiclesAhead = std::make_unique<VehiclesAhead>();
    VehiclesAhead& ahead = *sess.vehiclesAhead;
    ahead.asked = asked;
    const MultiCategoryVehicleBank& bank = sess.categoryVehBank;
    ahead.thread = std::make_unique<SideThread>("fuelgx_vehahead", [&ahead, &bank] {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        ahead.ok = ReadComputerVehicles(bank, {}, &ahead.read, &ahead.stop);
        ahead.micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
        ahead.ended = true;
    }, 512, 8);
}

// In every picture: the pause menu is closed and the race goes on, so they are not wanted. Never waits: the thread ends the
// vehicle it reads, no more than the Maverick's in free ride, and is taken away afterwards.
void DropVehiclesAhead(IngameSession& sess)
{
    if (!sess.vehiclesAhead || !sess.vehiclesAhead->asked || sess.gameMenu.isOpen())
        return;
    sess.vehiclesAhead->stop = true;
    if (!sess.vehiclesAhead->ended)
        return;
    LOG("VEHICLES AHEAD: dropped, the race goes on (%u ms)\n", static_cast<unsigned>(sess.vehiclesAhead->micros / 1000u));
    sess.vehiclesAhead.reset();
}

constexpr int32_t kReleasedVehicles = -2; // in loadedRaceSpecs; no index of a vehicle

// What the GPU has of them; the next LoadComputerVehicles loads whatever it is asked for.
void ReleaseComputerVehicles(Renderer* r, IngameSession& sess)
{
    sess.maverick.Release(r, SharedVehicles(sess));
    if (!sess.vehCatalog.vehicles.empty())
    {
        UnregisterChaseCameraSceneHandles(&sess.vehGpu);
        ReleaseUploadedScene(r, &sess.vehGpu);
    }
    sess.loadedRaceSpecs.assign(1u, kReleasedVehicles);
}

// Loads the vehicles of the opponents, or with an empty list one of every category and the traffic.
bool LoadComputerVehicles(Renderer* r, IngameSession& sess, const std::vector<int32_t>& raceSpecs)
{
    const std::unique_ptr<VehiclesAhead> ahead = std::move(sess.vehiclesAhead); // for a race it is not wanted
    if (!sess.vehCatalog.vehicles.empty() && sess.loadedRaceSpecs == raceSpecs)
        return true;
    ReleaseComputerVehicles(r, sess);

    ComputerVehicles now;
    bool loaded = false;
    if (ahead && raceSpecs.empty())
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        ahead->thread->Join();
        loaded = ahead->ok;
        if (loaded)
            now = std::move(ahead->read);
        LOG("VEHICLES AHEAD: %s in %u ms while the %s shown, waited %u ms for them\n", loaded ? "read" : "NOT read",
            static_cast<unsigned>(ahead->micros / 1000u), ahead->asked ? "question was" : "results were", static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u));
    }
    loaded = loaded || ReadComputerVehicles(sess.categoryVehBank, raceSpecs, &now);
    if (loaded)
    {
        sess.vehScene = std::move(now.scene);
        sess.vehCatalog = std::move(now.catalog);
        sess.vehSpecIndices = std::move(now.specIndices);
        sess.categoryShowcaseStats = now.stats;
        loaded = UploadSceneToGxm(r, sess.vehScene, &sess.vehGpu, kHandleBaseVehicles);
    }
    if (!loaded)
    {
        sess.vehCatalog = VehicleCatalog();
        return !raceSpecs.empty() && LoadComputerVehicles(r, sess, {});
    }
    if (sess.sharedEnvCube.loaded)
        sess.envCubePatchedMats += PatchSceneMaterialsWithEnvCubemap(sess.vehScene, &sess.vehGpu, sess.sharedEnvCube, false);
    RegisterChaseCameraSceneHandles(&sess.vehGpu);
    std::vector<DpcBitmap>().swap(sess.vehScene.bitmaps);
    std::vector<DpcMesh>().swap(sess.vehScene.meshes);
    sess.loadedRaceSpecs = raceSpecs;
    // Room for the Maverick: whoever holds one of these vehicles keeps it when that comes and goes
    sess.vehCatalog.vehicles.reserve(sess.vehCatalog.vehicles.size() + 1u);
    sess.vehSpecIndices.reserve(sess.vehSpecIndices.size() + 1u);
    return true;
}

// The vehicles AddMissionParam lists for the opponents of a race.
std::vector<int32_t> OpponentSpecs(const IngameSession& sess, const MissionParamInfo* mission)
{
    std::vector<int32_t> specs;
    for (size_t i = 0u; mission && i < std::min<size_t>(mission->aiVehicleIds.size(), kMaxAiOpponents); ++i)
    {
        const int32_t spec = sess.vehSpecDb.FindEntryByInfoIndex(static_cast<int32_t>(mission->aiVehicleIds[i]));
        if (spec >= 0 && std::find(specs.begin(), specs.end(), spec) == specs.end())
            specs.push_back(spec);
    }
    return specs;
}

// Paint of the first opponent, another one in every race (0x004F07D0). `firstpaint`: always this one.
uint32_t FirstPaint()
{
    static tune::Tunable fixed("firstpaint", -1);
    return fixed.get() >= 0 ? static_cast<uint32_t>(fixed.get()) : static_cast<uint32_t>(sceKernelGetProcessTimeWide() / 1000u % 10u);
}

// What is left of the memory for textures, and what they and the meshes have.
void LogGpuMemory(const char* when)
{
    SceKernelFreeMemorySizeInfo left = {};
    left.size = sizeof(left);
    sceKernelGetFreeMemorySize(&left);
    FuelgxMemoryStats gpu = {};
    fuelgx_get_memory_stats(&gpu);
    LOG("MEMORY %s: free main %d KiB, video %d KiB; in use main %u of %u KiB, video %u of %u KiB\n", when, left.size_user / 1024,
        left.size_cdram / 1024, static_cast<unsigned>(gpu.lpddrLiveBytes / 1024u), static_cast<unsigned>(gpu.lpddrLiveBlockBytes / 1024u),
        static_cast<unsigned>(gpu.cdramLiveBytes / 1024u), static_cast<unsigned>(gpu.cdramLiveBlockBytes / 1024u));
}

// The least that was free since the last line of the kind.
void LogGpuMemoryLow(const char* when)
{
    const GpuMemoryLow low = TakeGpuMemoryLow();
    if (low.mainKiB == INT32_MAX && low.refused == 0u)
        return; // nothing was taken
    LOG("MEMORY LOWEST %s: main %d KiB, video %d KiB, blocks refused %u\n", when, static_cast<int>(low.mainKiB),
        static_cast<int>(low.videoKiB), static_cast<unsigned>(low.refused));
}

// Says at the first picture of a race, and later only if something is wrong, whether the opponents have their textures.
void CheckOpponentTextures(IngameSession& sess)
{
    const uint32_t picture = sess.opponentPictures++;
    if (picture != 0u && picture != 30u && picture != 150u)
        return;
    const uint32_t missing = CountMissingDiffuse(sess.vehGpu);
    if (picture != 0u && missing == 0u)
        return;
    char paints[2 * kMaxAiOpponents + 1] = {};
    for (uint32_t i = 0u; i < std::min(sess.aiRacePack.activeCount, kMaxAiOpponents); ++i)
        std::snprintf(paints + 2u * i, 3u, " %u", static_cast<unsigned>(sess.aiRacePack.opponents[i].liveryColorIdx % 10u));
    LOG("OPPONENTS picture %u: %u, vehicles %u, WITHOUT TEXTURE %u of %u materials, paints%s\n", static_cast<unsigned>(picture),
        static_cast<unsigned>(sess.aiRacePack.activeCount), static_cast<unsigned>(sess.vehCatalog.vehicles.size()),
        static_cast<unsigned>(missing), static_cast<unsigned>(sess.vehGpu.materialLinkIds.size()), paints);
    LogGpuMemory("race");
    LogGpuMemoryLow("since the jump");
}

void StartHubTraffic(IngameSession& sess)
{
    sess.hubTrafficPack = HubTrafficPack();
    if (DayClockRuns(sess)) // else from 0, so that test runs see the same every time
        sess.hubTrafficPack.traffic.StartAt(sess.dayClock.seconds);
    sess.hubTrafficPack.initialized = true;
    const std::vector<HubTrafficZoneDef>& zones = sess.aiTrafficCatalog.trafficZones;
    for (uint32_t zone = 0u; zone < zones.size() && zone < 32u * std::size(sess.hubTrafficPack.capturedZoneBits); ++zone)
    {
        const uint32_t number = SpecialVehicleNumber(zones, zone);
        if (zones[zone].kind == HubSpecialVehicleKind::Maverick ? sess.profileSave.IsMaverickDiscovered(number)
                                                                : sess.profileSave.IsRadarDiscovered(number))
        {
            sess.hubTrafficPack.capturedZoneBits[zone / 32u] |= 1u << (zone % 32u);
            // Profiles that caught the truck before it revealed anything
            RevealByTruck(sess.careerCatalog, zones[zone].kind, zones[zone].hubCrc, &sess.profileSave);
        }
    }
}

void StepHubTraffic(IngameSession& sess, const ComputerVehicleContext& computerVehicles, float dt)
{
    const std::vector<HubTrafficZoneDef>& zones = sess.aiTrafficCatalog.trafficZones;
    StepHubTrafficPack(&sess.hubTrafficPack, &sess.terrain, sess.vehCatalog, sess.vehState.position, sess.vehState.headingRad, dt,
                       zones.data(), static_cast<uint32_t>(zones.size()), &TerrainQueryCallback, &sess.terrain,
                       &computerVehicles);
    sess.peakHubTrafficActive = std::max(sess.peakHubTrafficActive, sess.hubTrafficPack.activeCount);
}

// No road within 10 m of the player's vehicle, as the music asks (offRoad in game_music.h)
bool OffRoad(const IngameSession& sess)
{
    Vec2f road, direction;
    return !NearestRoadPoint(sess.terrain, sess.vehState.position.x, sess.vehState.position.z, 10.0f, &road, &direction);
}

// Sets the vehicle of a test driver that is stuck back on the course
void PutBackPlayerDriver(IngameSession& sess, AiOpponentState* driver)
{
    Vec3f place;
    float heading = 0.0f;
    PlayerPutBackPlace(*driver, sess.vehState, &place, &heading);
    PlaceVehicleOn(&sess.vehState, GetActivePlayerModel(sess), place, heading, &TerrainQueryCallback, &sess.terrain);
    ResumePlayerDriver(driver, sess.vehState);
}

// Which way to look when put back on the track: on along the race, else along the road (0x005283B0).
void WayForward(void* user, const Vec3f& position, const Vec3f& forward, float* headingRad, bool* onRoad)
{
    const IngameSession& s = *static_cast<const IngameSession*>(user);
    Vec2f road = {position.x, position.z}, along = {0.0f, 0.0f};
    *onRoad = NearestRoadPoint(s.terrain, position.x, position.z, 20.0f, &road, &along);

    const AiCorridorPath& route = s.aiRacePack.corridor;
    if (s.hasRaceCourse && s.aiRacePack.initialized && route.valid && route.points.size() > 1u)
    {
        // The nearest point between the last gate and the next, then 5 m on
        const size_t next = s.raceSession.nextGateIndex, last = route.points.size() - 1u;
        const auto& gates = route.gateWaypointIndices;
        const size_t from = (next > 0u && next <= gates.size()) ? gates[next - 1u] : 0u;
        const size_t to = (next < gates.size() && gates[next] > from) ? gates[next] : last;
        size_t at = from;
        float nearest = 1.0e30f;
        for (size_t i = from; i <= to; ++i)
        {
            const float dx = route.points[i].x - position.x, dz = route.points[i].z - position.z;
            if (dx * dx + dz * dz < nearest)
            {
                nearest = dx * dx + dz * dz;
                at = i;
            }
        }
        const size_t ahead = std::min(at + 1u, last);
        const Vec3f& tangent = route.tangents[at];
        const float dx = route.points[at].x + tangent.x * 5.0f - position.x;
        const float dz = route.points[at].z + tangent.z * 5.0f - position.z;
        *headingRad = nearest < 25.0f * 25.0f ? std::atan2(dx, dz)
                                             : std::atan2(route.points[ahead].x - position.x, route.points[ahead].z - position.z);
        return;
    }
    if (*onRoad)
    {
        const float side = (along.x * forward.x + along.y * forward.z < 0.0f) ? -1.0f : 1.0f;
        *headingRad = std::atan2(along.x * side, along.y * side);
    }
}

Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

const PhysicWorldIndex& ActivePhysicWorld(const IngameSession& sess)
{
    return (sess.usa1DrawOverlay && !sess.usa1PhysicWorld.colliders.empty()) ? sess.usa1PhysicWorld : sess.physicWorld;
}

// The vehicle behind an obstacle, if it is on the course; `simulated`: it runs the full simulation and can be pushed.
VehicleState* ObstacleVehicle(IngameSession& s, int id, bool* simulated = nullptr, uint32_t* model = nullptr)
{
    if (id == kObstaclePlayer)
        return &s.vehState;
    if (id >= kObstacleTraffic)
    {
        HubTrafficVehicle& v = s.hubTrafficPack.vehicles[id - kObstacleTraffic];
        if (!s.hasActiveHubTraffic || !s.hubTrafficPack.initialized || !v.active)
            return nullptr;
        if (simulated)
            *simulated = v.simulated;
        if (model)
            *model = v.vehicleModelIdx;
        return &v.vehState;
    }
    AiOpponentState& ai = s.aiRacePack.opponents[id - kObstacleRacer];
    if (!s.hasRaceCourse || !s.aiRacePack.initialized || !ai.active ||
        static_cast<uint32_t>(id - kObstacleRacer) >= s.aiRacePack.activeCount)
        return nullptr;
    if (simulated)
        *simulated = ai.simulated;
    if (model)
        *model = ai.vehicleModelIdx;
    return &ai.vehState;
}

// Trunks, world objects and vehicles that only move along; the simulated ones meet in VehicleStepBatch
int FindSessionObstacles(void* user, const VehicleState* self, const Vec3f& centre, float radius, RetailObstacle* out,
                         int maxObstacles)
{
    IngameSession& s = *static_cast<IngameSession*>(user);
    const uint32_t models = static_cast<uint32_t>(s.vehCatalog.vehicles.size());
    int count = 0;
    const auto addVehicle = [&](int id)
    {
        bool simulated = true;
        uint32_t index = 0u;
        VehicleState* other = ObstacleVehicle(s, id, &simulated, &index);
        if (!other || other == self || simulated || count >= maxObstacles)
            return;
        const float reach = radius + 6.0f;
        if (LengthSq3(Sub3(other->position, centre)) > reach * reach)
            return;
        index = models ? index % models : 0u;
        const VehicleModel* model = models ? &s.vehCatalog.vehicles[index] : nullptr;
        out[count] = RetailObstacle();
        if (VehicleObstacle(*other, GetVehicleSpecForModel(s, index), model, &out[count]))
            out[count++].id = id;
    };
    for (int i = 0; i < static_cast<int>(kMaxAiOpponents); ++i)
        addVehicle(kObstacleRacer + i);
    for (int i = 0; i < static_cast<int>(kMaxHubTrafficVehicles); ++i)
        addVehicle(kObstacleTraffic + i);

    VegetationTrunk trunks[8];
    const uint64_t trunkStart = perf::Enabled() ? platform::GetProcessTimeMicros() : 0u;
    const uint32_t trunkCount = s.vegetation.CollectTrunks(centre, radius, trunks, 8u);
    if (trunkStart)
        perf::AddColumn(perf::kColTrunks, static_cast<uint32_t>(platform::GetProcessTimeMicros() - trunkStart));
    for (uint32_t i = 0u; i < trunkCount && count < maxObstacles; ++i)
    {
        const VegetationTrunk& t = trunks[i];
        RetailObstacle& o = out[count];
        o = RetailObstacle();
        o.id = kObstacleWorld + count;
        o.shape = t.layer == VegetationLayer::Trees ? RetailShape::kTree : RetailShape::kBush;
        const float foot[3] = {t.foot.x, t.foot.y, t.foot.z};
        std::copy(foot, foot + 3, o.centre);
        o.half[0] = t.radius;
        ++count;
    }

    return CollectWorldObstacles(ActivePhysicWorld(s), &s.looseObjects, centre, radius, out, count, maxObstacles);
}

// RetailSurfaceSource::propNear
bool PropOrVehicleNear(void* user, const VehicleState* self, const Vec3f& centre, float radius)
{
    IngameSession& s = *static_cast<IngameSession*>(user);
    if (SphereTouchesProp(ActivePhysicWorld(s), centre, radius) || s.looseObjects.Touches(centre, radius))
        return true;
    const uint32_t models = static_cast<uint32_t>(s.vehCatalog.vehicles.size());
    const auto touches = [&](int id)
    {
        uint32_t index = 0u;
        const VehicleState* other = ObstacleVehicle(s, id, nullptr, &index);
        const float reach = radius + 6.0f;
        if (!other || other == self || LengthSq3(Sub3(other->position, centre)) > reach * reach)
            return false;
        index = models ? index % models : 0u;
        RetailObstacle box;
        return VehicleObstacle(*other, GetVehicleSpecForModel(s, index), models ? &s.vehCatalog.vehicles[index] : nullptr, &box) &&
               SphereTouchesBox(centre, radius, box.centre, box.axis, box.half);
    };
    for (int i = 0; i < static_cast<int>(kMaxAiOpponents); ++i)
        if (touches(kObstacleRacer + i))
            return true;
    for (int i = 0; i < static_cast<int>(kMaxHubTrafficVehicles); ++i)
        if (touches(kObstacleTraffic + i))
            return true;
    return false;
}

// Ground of the session as the vehicle step asks for it.
tune::Tunable gTornadoForce("tornadoforce", 1);   // 0: the tornado neither pushes nor lifts anything
tune::Tunable gTornadoBreak("tornadobreak", 1);   // 0: it breaks no fences, signs and the like
tune::Tunable gTornadoThings("tornadothings", -1); // most things that fly about at a time, 0 to 17; -1: by preset
tune::Tunable gTornadoEdge("tornadoedge", 15);    // metres over which its dust comes up from the ground; 0: cut off hard

// The tornado as something that takes hold of vehicles and objects: only within 2 km of the player (0x005BEA80), not after the race
bool StormReaches(const IngameSession& sess)
{
    const float x = sess.vehState.position.x - sess.tornado.foot.x, z = sess.vehState.position.z - sess.tornado.foot.z;
    return sess.gxmTornado.built && sess.disasterState.kind == SpecialRaceDisasterKind::Tornado && sess.hasRaceCourse &&
           sess.raceSession.phase != RacePhase::Finished && x * x + z * z < 2000.0f * 2000.0f;
}

RetailSurfaceSource SessionSurfaces(IngameSession& sess)
{
    RetailSurfaceSource source;
    source.user = &sess;
    source.sample = [](void* user, const Vec3f& position, RetailSurfaceBlend* out)
    {
        const IngameSession& s = *static_cast<const IngameSession*>(user);
        SampleDriveSurface(s.terrain, position, out->weights, &out->waterDepthMeters, &out->colour);
        out->wetness = s.weatherOut.wetness;
    };
    source.noise = [](void* user, float x, float z)
    { return SampleDriveNoise(static_cast<const IngameSession*>(user)->terrain, x, z); };
    source.rain = sess.weatherOut.rainIntensity;
    source.way = &WayForward;
    source.obstacles = &FindSessionObstacles;
    source.propNear = &PropOrVehicleNear;
    source.groundId = TerrainGroundId(sess.terrain);
    if (gTornadoForce.get() != 0 && StormReaches(sess))
    {
        const Vec3f& foot = sess.tornado.foot;
        sess.storm.at[0] = foot.x;
        sess.storm.at[1] = foot.y;
        sess.storm.at[2] = foot.z;
        source.storm = &sess.storm;
    }
    return source;
}

// Heavy rain, a ford, dusty wheels and dirt for 4 s: all pictures on the screen at once, for the checks.
void SplashScreenForCheck(IngameSession& sess)
{
    static const float kFord[kRetailMaxWheels] = {0.2f, 0.2f, 0.2f, 0.2f};
    static WheelEmitter dusty[kRetailMaxWheels]; // StepScreenEffects reads all of them
    static const float kSandDust[4] = {0.3f, 0.24f, 0.17f, 1.0f}; // the dirt on the screen takes its colour
    for (WheelEmitter& wheel : dusty)
    {
        wheel.parts[kPartSmoke].on = true;
        std::copy(kSandDust, kSandDust + 4, wheel.parts[kPartSmoke].next.rgba);
    }
    ScreenEffectInput wet;
    wet.speed = 24.0f;
    wet.wetness = 0.8f;
    wet.waterDepth = kFord;
    wet.wheels = dusty;
    wet.frontDirt = 0.65f;
    ResetScreenEffects(&sess.screenEffects);
    for (int step = 0; step < 240; ++step)
        StepScreenEffects(&sess.screenEffects, wet, 1.0f / 60.0f);
}

// What the moving visuals of vehicles cost to fill, for the checks: at most this many pixels of blended quads (the whole
// quad, also where its picture is empty; a particle counts once however much of it is off the screen).
void LogEffectCover(const IngameSession& sess, const char* name)
{
    const float focal = 272.0f / std::tan(sess.chaseCam.fovDeg * 3.14159265f / 360.0f);
    float particlePx = 0.0f, screenPx = 0.0f;
    uint32_t particles = 0u;
    for (uint32_t i = 0u; i < sess.effects.particleCount; ++i)
    {
        const EffectParticle& q = sess.effects.particles[i];
        if (!(q.age > 0.0f))
            continue;
        const Vec3f at = {q.origin.x + q.velocity.x * q.age + 0.5f * q.accel.x * q.age * q.age,
                          q.origin.y + q.velocity.y * q.age + 0.5f * q.accel.y * q.age * q.age,
                          q.origin.z + q.velocity.z * q.age + 0.5f * q.accel.z * q.age * q.age};
        const Vec3f& eye = sess.chaseCam.eye;
        const Vec3f& view = sess.chaseCam.forward;
        const float depth = (at.x - eye.x) * view.x + (at.y - eye.y) * view.y + (at.z - eye.z) * view.z;
        if (depth < 1.0f)
            continue;
        const float edge = 2.0f * q.size * EvalEffectCurve(q.sizeCurve, q.age / q.life) * focal / depth;
        particlePx += std::min(edge, 960.0f) * std::min(edge, 544.0f);
        ++particles;
    }
    for (uint32_t i = 0u; i < sess.screenEffects.count; ++i)
    {
        const ScreenSplat& q = sess.screenEffects.splats[i];
        const float w = std::min(2.0f * q.sizeX * 272.0f, 960.0f), h = std::min(2.0f * q.sizeY * 272.0f, 544.0f);
        screenPx += w * h;
    }
    LOG("REFVIEW EFFECTS %s particles=%u particle_kpx=%.0f screen_pictures=%u screen_kpx=%.0f skid_marks=%u snow_flakes=%u rain_drops=%u "
        "rain_splashes=%u rain_mist=%u wind=%.1f,%.1f wind_dust=%u\n", name,
        static_cast<unsigned>(particles), particlePx / 1000.0, static_cast<unsigned>(sess.screenEffects.count),
        screenPx / 1000.0, static_cast<unsigned>(sess.effects.skids.liveCount),
        static_cast<unsigned>(SnowFlakeCount(sess.weatherOut.retail.snow, sess.gxmSnow.flakes)),
        static_cast<unsigned>(RainCount(sess.weatherOut.rainIntensity, sess.gxmRain.dropCount)),
        static_cast<unsigned>(RainCount(sess.weatherOut.rainIntensity, sess.gxmRain.splashCount)),
        static_cast<unsigned>(sess.rainMist.count), sess.weatherState.windVelocity.x, sess.weatherState.windVelocity.z,
        static_cast<unsigned>(sess.windDust.count));
}

// Mud, water and dirt on the screen, from the player's vehicle
void StepSessionScreenEffects(IngameSession& sess, float dt)
{
    const RetailVehicleDynamics& body = sess.vehState.retail;
    ScreenEffectInput in;
    const Vec3f& v = sess.vehState.velocity;
    in.speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    in.wetness = sess.weatherOut.wetness;
    in.waterDepth = body.waterDepth;
    in.wheels = sess.effects.wheels[0];
    in.frontDirt = body.dirt[1];
    StepScreenEffects(&sess.screenEffects, in, dt);
}

tune::Tunable gFxOff("fxoff", 0); // to measure: 1 no dust, 2 no tracks, 4 no storm or tornado, 8 no rain, motes and snow, 16 only the player's effects

tune::Tunable gQualityPreset("quality", tune::kQualityPerformance); // 0=Performance, 1=Quality, 2=Original (tests only)

// Performance and Quality: area in screens (x100) that the loose pieces of all vehicles may cover, and their largest half edge
tune::Tunable gFxArea("fxarea", 150);
tune::Tunable gFxSize("fxsize", 170);
tune::Tunable gTornadoLook("tornadolook", 1); // 1: the tornado as the original, from the next race on; 0: the port's own shape; 2: in every race, standing 900 m ahead of the start, to look at it; more: as many metres ahead
tune::Tunable gTornadoDust("tornadodust", -1); // quads of dust at its foot, 0 to 64 (the original has 200); -1: by preset
tune::Tunable gStormLook("stormlook", 1); // storms as the original, from the next race on (0: the port's own sheet): sand walls in CR54, a tornado only where the weather of the race says so; 2: all sand walls at once
tune::Tunable gSparks("sparks", 20); // for each 1/60 s of a sliding contact; 0: none. Alive at once: 12 times as many, at most 256
tune::Tunable gDamageSmoke("dmgsmoke", 4); // vehicles that smoke at once when they are damaged (0..4), the player first
tune::Tunable gPatches("carpatches", 200); // metres to which other vehicles have a dark patch on the ground under them, and to 20 m one under each wheel (0: none)
tune::Tunable gDents("dents", 1); // the player's vehicle shows its dents and scratches
tune::Tunable gLooseParts("looseparts", 1); // parts of the player's vehicle swing and fall off after hits (0: none; tests: 2 all are loose, 3 all fall off)
tune::Tunable gLooseSave("loosesave", 1); // knocked-over things cost less: fewer contacts, longer steps away from vehicles, sooner asleep (0: as the original computes them)
tune::Tunable gEngineShake("engineshake", 1); // engine and pipes of the player's vehicle shake with the engine speed, fans turn (0: neither)
tune::Tunable gRiderFall("riderfall", 1); // riders fall off at a wreck (0: they stay in the saddle; tests: 2 the player's lets go above 12 m/s)
tune::Tunable gRiderWalls("riderwalls", 40); // a falling rider is stopped by bridges, walls, trees and objects up to so many metres from the camera, the player's always (0: by the ground only)
tune::Tunable gDamageShow("damageshow", 0); // tests: the look of at least so much damage (percent) on every part, not the damage itself
tune::Tunable gFxLod("fxlod", 1); // 0: computer vehicles throw as much at any distance

// The body that dents are measured on: half the size of all collision shapes together (0x00712410), around the hull.
Vec3f DentBody(const RetailVehicleGeometry& g, Vec3f* half)
{
    float size[3];
    for (int k = 0; k < 3; ++k)
    {
        float low = g.hullCentre[k] - g.hullHalfExtents[k], high = g.hullCentre[k] + g.hullHalfExtents[k];
        low = std::min(low, g.outerCentre[k] - g.outerHalfExtents[k]);
        high = std::max(high, g.outerCentre[k] + g.outerHalfExtents[k]);
        for (int w = 0; w < g.wheelCount; ++w)
        {
            low = std::min(low, g.wheelHub[w][k] - g.wheelMeshRadius[w]);
            high = std::max(high, g.wheelHub[w][k] + g.wheelMeshRadius[w]);
        }
        size[k] = 0.5f * (high - low);
    }
    *half = {size[0], size[1], size[2]};
    return {g.hullCentre[0], g.hullCentre[1], g.hullCentre[2]};
}

void EndRiderFall(IngameSession& sess, uint32_t pilot)
{
    for (PilotFall& f : sess.falls)
        if (sess.pilots[pilot].fall == &f)
            f.active = false;
    sess.pilots[pilot].fall = nullptr;
}

// A rider whose vehicle is a wreck lets go of it until it is put back (0x00528E40): bikes and quads, parameter 655.
void StepRiderFall(IngameSession& sess, uint32_t pilot, const VehicleState& state, const VehicleModel& model,
                   const VehicleSpecEntry* spec, float dt)
{
    constexpr size_t kPpThrowsRider = 655u;
    PilotMotion& motion = sess.pilots[pilot];
    const bool test = gRiderFall.get() == 2 && pilot == 0u && (motion.fall || std::fabs(state.speedKmh) > 43.0f);
    const bool falls = gRiderFall.get() && (state.retail.wrecked || test) && spec && spec->retailParams.size() > kPpThrowsRider &&
                       spec->retailParams[kPpThrowsRider] > 0.5f;
    if (!falls)
    {
        EndRiderFall(sess, pilot);
        return;
    }
    PilotFall* fall = nullptr;
    for (PilotFall& f : sess.falls)
        if (motion.fall == &f)
            fall = &f;
    const RetailVehicleDynamics& d = state.retail;
    if (!fall)
    {
        const PilotRig& rig = pilot == 0u ? sess.pilotOutfitPlayer.rig
                             : sess.pilotOutfitAi.gpuUploaded ? sess.pilotOutfitAi.rig : sess.pilotOutfitPlayer.rig;
        for (uint32_t i = pilot == 0u ? 0u : 1u; i < (pilot == 0u ? 1u : kMaxPilotFalls) && !fall; ++i)
            if (!sess.falls[i].active)
                fall = &sess.falls[i];
        Mat4 skin[kMaxPilotFallBones];
        if (!fall || rig.boneCount() > kMaxPilotFallBones || !EvalPilotSkin(rig, model, state, &motion, skin) ||
            !StartPilotFall(rig.skeleton, skin, BuildPilotWorldMatrix(model, state), {d.velocity[0], d.velocity[1], d.velocity[2]}, dt, fall))
            return;
        motion.fall = fall;
        ++sess.ridersFallen;
    }
    PilotFallBox box;
    RetailObstacle hull;
    const bool solid = VehicleObstacle(state, spec, &model, &hull);
    box.center = {hull.centre[0], hull.centre[1], hull.centre[2]};
    for (int k = 0; k < 3; ++k)
        box.axes[k] = {hull.axis[k][0], hull.axis[k][1], hull.axis[k][2]};
    box.half = {hull.half[0], hull.half[1], hull.half[2]};
    const PilotGroundFn ground = [](void* user, float x, float z) {
        float y = 0.0f;
        return SampleTerrainHeight(*static_cast<const WorldTerrain*>(user), x, z, &y, nullptr, nullptr) ? y : -1.0e6f;
    };
    constexpr int kMaxSolids = 24;
    RetailObstacle solids[kMaxSolids];
    int count = 0;
    Vec3f centre;
    float radius = 0.0f;
    PilotFallReach(*fall, &centre, &radius);
    const Vec3f& eye = sess.chaseCam.eye;
    const float far = static_cast<float>(gRiderWalls.get());
    if (far > 0.0f && (pilot == 0u || std::hypot(centre.x - eye.x, centre.z - eye.z) < far))
        count = FindSessionObstacles(&sess, &state, centre, radius, solids, kMaxSolids);
    StepPilotFall(fall, ground, &sess.terrain, solid ? &box : nullptr, dt, solids, count);
}

// Doors, bumpers and the like that hang or have fallen off the player's vehicle.
void StepLooseParts(IngameSession& sess, const VehicleModel& model, const VehicleSpecEntry& spec,
                    const float (&damage)[kDamageParts], float dt)
{
    VehicleLoose& loose = sess.playerVehSlot.loose;
    const std::vector<VehicleLoosePart>& parts = model.rig.loose;
    const RetailVehicleDynamics& d = sess.vehState.retail;
    if (gEngineShake.get())
        StepVehicleEngineParts(parts, d.displayRpm, d.throttle, d.gear < 0, dt, &loose);
    else
        for (LoosePartState& part : loose.parts)
            part.angle = 0.0f;
    if (!gLooseParts.get())
    {
        for (LoosePartState& part : loose.parts)
            part.mode = LoosePartState::kFast;
        return;
    }
    Vec3f half;
    const Vec3f center = DentBody(spec.retailShape, &half);
    HitVehicleLoose(parts, center, half, damage, &loose);
    for (size_t i = 0u; gLooseParts.get() > 1 && i < parts.size(); ++i)
    {
        LoosePartState& part = loose.parts[i];
        if (part.mode == LoosePartState::kFast)
        {
            part.mode = LoosePartState::kLoose;
            part.point = parts[i].rest;
        }
        part.total = gLooseParts.get() > 2 ? 100.0f : 0.0f;
    }
    const LooseGroundFn ground = [](void* user, float x, float z) {
        float y = 0.0f;
        return SampleTerrainHeight(*static_cast<const WorldTerrain*>(user), x, z, &y, nullptr, nullptr) ? y : -1.0e6f;
    };
    StepVehicleLoose(parts, BuildVehicleChassisWorldMatrix(model, sess.vehState), ground, &sess.terrain, dt, &loose);
}

// Dark patches on the ground under racers and traffic
void DrawPatches(IngameSession& sess, Renderer* r, const Vec3f& eye, const Vec3f& view, bool receiveShadows, float dt)
{
    PatchVehicle vehicles[kMaxAiOpponents + kMaxHubTrafficVehicles];
    static_assert(kMaxAiOpponents + kMaxHubTrafficVehicles <= kMaxPatchVehicles, "a slot for each");
    uint32_t count = 0u;
    const uint32_t models = static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
    for (uint32_t i = 0u; i < kMaxAiOpponents + kMaxHubTrafficVehicles && models != 0u; ++i)
    {
        const int id = i < kMaxAiOpponents ? kObstacleRacer + static_cast<int>(i) : kObstacleTraffic + static_cast<int>(i - kMaxAiOpponents);
        PatchVehicle& v = vehicles[count];
        uint32_t model = 0u;
        v = PatchVehicle();
        v.state = ObstacleVehicle(sess, id, &v.simulated, &model);
        if (!v.state)
            continue;
        v.slot = i;
        v.model = &sess.vehCatalog.vehicles[model % models];
        const VehicleSpecEntry* const spec = GetVehicleSpecForModel(sess, model % models);
        if (spec && spec->retailParams.size() >= static_cast<size_t>(kRetailVehicleParamCount))
            v.params = spec->retailParams.data();
        ++count;
    }
    PatchFrame frame;
    frame.eye = eye;
    frame.view = view;
    frame.fog = sess.weatherOut.retail.fog;
    frame.dt = dt;
    frame.reach = static_cast<float>(gPatches.get());
    DrawVehiclePatches(r, &sess.gxmEffects, &sess.patches, vehicles, count, frame, receiveShadows);
}

// Dust, spray, wheel tracks, exhaust and flying pieces of the player and of all vehicles that run the full simulation.
void StepSessionEffects(IngameSession& sess, const RetailSurfaceSource& surfaces, float dt)
{
    const perf::SectionScope part(perf::kSecFx);
    struct Timed
    {
        const uint64_t start = sceKernelGetProcessTimeWide();
        ~Timed() { perf::AddColumn(perf::kColEffects, static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start)); }
    } timed;
    EffectVehicle vehicles[kMaxEffectVehicles];
    uint32_t count = 0u;
    DamageSmokeWish smokes[kMaxEffectVehicles];
    uint32_t smokeCount = 0u;
    const float least = static_cast<float>(gDamageShow.get()) * 0.01f;
    const auto add = [&](uint32_t slot, const VehicleState& state, const VehicleSpecEntry* spec, const VehicleModel* model)
    {
        if (!spec || spec->retailParams.size() < static_cast<size_t>(kRetailVehicleParamCount))
            return;
        EffectVehicle& v = vehicles[count++];
        v.slot = slot;
        v.state = &state;
        v.params = spec->retailParams.data();
        float damage[kDamageParts];
        for (uint32_t i = 0u; i < kDamageParts; ++i)
            damage[i] = std::max(state.retail.damage[i], least);
        if (model && slot == 0u && sess.usePlayerVehSlot && --sess.dentWait <= 0 &&
            VehicleDentsAreOld(sess.playerVehSlot.dents, damage)) // ten times a second at most
        {
            static constexpr float kWhole[kDamageParts] = {};
            Vec3f half;
            const Vec3f center = DentBody(spec->retailShape, &half);
            ShowPlayerVehicleDamage(&sess.playerVehSlot, gDents.get() ? damage : kWhole, center, half);
            sess.dentWait = 6;
        }
        if (model && slot == 0u && sess.usePlayerVehSlot && !model->rig.loose.empty())
            StepLooseParts(sess, *model, *spec, damage, dt);
        const uint32_t stage = model ? DamageSmokeStage(damage) : 0u;
        if (stage != 0u)
        {
            const Mat4 m = BuildVehicleChassisWorldMatrix(*model, state);
            const Vec3f& f = model->rig.fire;
            DamageSmokeWish& w = smokes[smokeCount++];
            w.vehicle = slot;
            w.stage = stage;
            w.at = {f.x * m.m[0] + f.y * m.m[4] + f.z * m.m[8] + m.m[12], f.x * m.m[1] + f.y * m.m[5] + f.z * m.m[9] + m.m[13],
                    f.x * m.m[2] + f.y * m.m[6] + f.z * m.m[10] + m.m[14]};
            const Vec3f& eye = sess.chaseCam.eye;
            w.distance = std::hypot(w.at.x - eye.x, w.at.z - eye.z);
        }
        if (model && !model->rig.exhausts.empty())
        {
            v.exhausts = model->rig.exhausts.data();
            v.exhaustCount = static_cast<uint32_t>(model->rig.exhausts.size());
            v.chassis = BuildVehicleChassisWorldMatrix(*model, state);
        }
    };
    add(0u, sess.vehState, GetActivePlayerSpec(sess), GetActivePlayerModel(sess));
    for (uint32_t i = 0u; i < kMaxAiOpponents + kMaxHubTrafficVehicles; ++i)
    {
        bool simulated = false;
        uint32_t model = 0u;
        const bool racer = i < kMaxAiOpponents;
        const int id = racer ? kObstacleRacer + static_cast<int>(i) : kObstacleTraffic + static_cast<int>(i - kMaxAiOpponents);
        const VehicleState* state = ObstacleVehicle(sess, id, &simulated, &model);
        if (state && simulated && !(gFxOff.get() & 16))
            add(1u + i, *state, GetVehicleSpecForModel(sess, model),
                model < sess.vehCatalog.vehicles.size() ? &sess.vehCatalog.vehicles[model] : nullptr);
    }
    AssignDamageSmokes(&sess.damageSmokes, smokes, smokeCount, static_cast<uint32_t>(std::max(0, gDamageSmoke.get())));
    for (uint32_t i = 0u; i < kMaxDamageSmokes; ++i)
        sess.usa1Streamer.SetVehicleSmoke(i, sess.damageSmokes.stage[i], sess.damageSmokes.at[i]);
    StepDebris(&sess.debris, dt);
    RetailVehicleDynamics& body = sess.vehState.retail;
    if (body.debrisCount > 0)
    {
        ThrowDebris(&sess.debris, {body.debrisPoint[0], body.debrisPoint[1], body.debrisPoint[2]}, body.debrisCount);
        sess.debrisThrown += static_cast<uint32_t>(body.debrisCount);
        body.debrisCount = 0;
    }
    EffectFrame frame;
    frame.eye = sess.chaseCam.eye;
    frame.view = sess.chaseCam.forward;
    frame.surfaces = &surfaces;
    frame.wetness = sess.weatherOut.wetness;
    frame.dt = dt;
    frame.cheap = gQualityPreset.get() != tune::kQualityOriginal && gFxLod.get();
    const uint64_t start = platform::GetProcessTimeMicros();
    StepVehicleEffects(&sess.effects, vehicles, count, frame);
    const uint32_t sparks = static_cast<uint32_t>(std::max(0, gSparks.get()));
    StepVehicleSparks(&sess.sparks, vehicles, count, frame, sparks, sparks * 12u);
    sess.effectsUs += platform::GetProcessTimeMicros() - start;
    ++sess.effectsSteps;
    StepSessionScreenEffects(sess, dt);
}

// Gestures of the drivers at the end of the race and when one passes another (0x005C2820, 0x0062F770).
void StepPilotGestures(IngameSession& sess, float dt)
{
    const RaceStandings& s = sess.aiRacePack.standings;
    const uint32_t count = std::min(s.totalRacers, kMaxAiOpponents + 1u);
    const auto slot = [](const RacerStandingEntry& e) { return e.isPlayer ? 0u : 1u + static_cast<uint32_t>(e.aiIndex); };
    if (sess.raceSession.phase == RacePhase::Finished)
    {
        if (!sess.pilotsFinished)
            PilotFinishGesture(&sess.pilots[0], static_cast<int>(s.playerRank) - 1);
        sess.pilotsFinished = true;
        return;
    }
    sess.pilotsFinished = false;
    uint32_t byRank[kMaxAiOpponents + 2u] = {}; // Slot + 1
    for (uint32_t i = 0u; i < count; ++i)
        if ((s.entries[i].isPlayer || s.entries[i].aiIndex >= 0) && s.entries[i].rank <= count)
            byRank[s.entries[i].rank] = slot(s.entries[i]) + 1u;
    for (uint32_t rank = 1u; rank <= count; ++rank)
    {
        if (byRank[rank] == 0u)
            continue;
        const uint32_t me = byRank[rank] - 1u;
        sess.pilotRankWait[me] = std::max(0.0f, sess.pilotRankWait[me] - dt);
        const uint32_t before = sess.pilotRanks[me];
        sess.pilotRanks[me] = rank;
        if (before == 0u || before == rank || sess.pilotRankWait[me] > 0.0f)
            continue;
        const bool gained = rank < before;
        const uint32_t otherRank = gained ? rank + 1u : rank - 1u;
        if (otherRank == 0u || otherRank > count || byRank[otherRank] == 0u)
            continue;
        const VehicleState* own = ObstacleVehicle(sess, me == 0u ? kObstaclePlayer : kObstacleRacer + static_cast<int>(me) - 1);
        const uint32_t them = byRank[otherRank] - 1u;
        const VehicleState* other = ObstacleVehicle(sess, them == 0u ? kObstaclePlayer : kObstacleRacer + static_cast<int>(them) - 1);
        if (!own || !other)
            continue;
        const float dx = other->position.x - own->position.x, dz = other->position.z - own->position.z;
        if (dx * dx + dz * dz >= 25.0f * 25.0f)
            continue;
        PilotRankGesture(&sess.pilots[me], gained, own->forward.z * dx - own->forward.x * dz < 0.0f);
        sess.pilotRankWait[me] = 1.0f;
    }
}

// What the drivers of all vehicles do with their bodies.
void StepSessionPilots(IngameSession& sess, float dt)
{
    const perf::SectionScope part(perf::kSecRiderStep);
    const PilotClipSet* clips = sess.pilotOutfitPlayer.rig.clips.get();
    const uint32_t models = static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
    const bool race = sess.hasRaceCourse;
    if (race && sess.aiRacePack.initialized)
        StepPilotGestures(sess, dt);
    for (uint32_t i = 0u; i < 1u + kMaxAiOpponents + kMaxHubTrafficVehicles; ++i)
    {
        const bool player = i == 0u, racer = !player && i <= kMaxAiOpponents;
        uint32_t index = 0u;
        const VehicleState* state = player ? &sess.vehState
                                           : ObstacleVehicle(sess, racer ? kObstacleRacer + static_cast<int>(i) - 1
                                                                         : kObstacleTraffic + static_cast<int>(i - 1u - kMaxAiOpponents),
                                                             nullptr, &index);
        const VehicleModel* model = player ? GetActivePlayerModel(sess)
                                           : (models != 0u ? &sess.vehCatalog.vehicles[index % models] : nullptr);
        const VehicleSpecEntry* spec = player ? GetActivePlayerSpec(sess) : GetVehicleSpecForModel(sess, index % std::max(1u, models));
        const bool empty = !player && !racer && !sess.hubTrafficPack.vehicles[i - 1u - kMaxAiOpponents].HasDriver();
        if (!state || !model || empty)
        {
            EndRiderFall(sess, i);
            sess.pilots[i].cls = DriverClass::None;
            continue;
        }
        if (sess.pilots[i].cls != model->rig.driver.driverClass)
            EndRiderFall(sess, i);
        if (sess.pilots[i].cls != model->rig.driver.driverClass)
            ResetPilotMotion(&sess.pilots[i], model->rig.driver.driverClass);
        PilotRace phase = PilotRace::Driving;
        if (race && sess.raceSession.phase == RacePhase::Countdown)
            phase = PilotRace::Countdown;
        else if (race && sess.raceSession.phase != RacePhase::Racing)
            phase = PilotRace::Over;
        StepPilotMotion(&sess.pilots[i], clips,
                        ReadPilotInput(*state, spec, sess.weatherOut.wetness, phase, player, &sess.pilots[i], dt));
        StepRiderFall(sess, i, *state, *model, spec, dt);
    }
}

// What AI opponents and traffic need of the session; `surfaces` has to outlive the result.
ComputerVehicleContext SessionComputerVehicles(const IngameSession& sess, const RetailSurfaceSource& surfaces)
{
    ComputerVehicleContext context;
    context.specs = &sess.vehSpecDb;
    context.specIndices = &sess.vehSpecIndices;
    context.surfaces = &surfaces;
    context.playerSpec = GetActivePlayerSpec(sess);
    context.driverBoxes = [](void* user, const Vec3f& centre, float radius, std::vector<RetailAiBox>* out)
    { CollectDriverBoxes(*static_cast<const PhysicWorldIndex*>(user), centre, radius, out); };
    context.driverBoxesUser = const_cast<PhysicWorldIndex*>(&ActivePhysicWorld(sess));
    context.solidBelow = [](void* user, const Vec3f& from, float reach, float* y, Vec3f* normal)
    { return FindSolidBelow(*static_cast<const PhysicWorldIndex*>(user), from, reach, y, normal); };
    context.solidBelowUser = context.driverBoxesUser;
    context.hasView = true;
    context.eye = sess.chaseCam.eye;
    context.view = sess.chaseCam.forward;
    context.playerDriver = sess.playerDriver.get();
    return context;
}

// Index in the vehicle bank, or -1.
int32_t PlayerSoundModel(const IngameSession& sess, const VehicleSpecEntry* spec)
{
    return sess.usePlayerVehSlot || !spec
        ? static_cast<int32_t>(sess.selectedVehicle)
        : sess.categoryVehBank.FindPlayableVehicleBySpecIndex(GetSpecIndexForModel(sess, sess.selectedVehicle));
}

// How far the corners of the player's hull are from its origin, seen from above, and what it drives in two steps.
static float PlayerNoseMeters(const IngameSession& sess)
{
    const VehicleSpecEntry* spec = GetActivePlayerSpec(sess);
    const auto side = [spec](int k) { return fabsf(spec->retailShape.hullCentre[k]) + spec->retailShape.hullHalfExtents[k]; };
    const float hull = spec ? hypotf(side(0), side(2)) : 0.0f;
    return hull + 2.0f * kFixedDt * fabsf(sess.vehState.speedMps);
}

// Has the samples of the current vehicle loaded. False when it has none and the substitute engine must do.
bool PreparePlayerSound(IngameSession& sess)
{
    const VehicleSpecEntry* spec = GetActivePlayerSpec(sess);
    const int32_t model = PlayerSoundModel(sess, spec);
    const float* params = spec && !spec->retailParams.empty() ? spec->retailParams.data() : nullptr;
    const int wheels = spec && spec->retailShape.wheelCount > 0 ? spec->retailShape.wheelCount : 4;
    const bool ok = sess.vehicleSounds.SetPlayer(sess.categoryVehBank, static_cast<uint32_t>(model), params, wheels);
    if (ok && sess.procEngineVoice != kInvalidVoiceId)
    {
        sess.audioMixer.StopVoice(sess.procEngineVoice);
        sess.procEngineVoice = kInvalidVoiceId;
    }
    else if (!ok && sess.procEngineVoice == kInvalidVoiceId)
    {
        LOG("VEHICLE SOUND: vehicle %d has no sounds in the game data, using the substitute engine\n", static_cast<int>(model));
        if (sess.procEngineClip.samples.empty())
            BuildProceduralEngineClip(&sess.procEngineClip, 44100u, 2600.0f);
        sess.procEngineVoice = sess.audioMixer.PlayClip(sess.procEngineClip, AudioBus::Sfx, 0.0f, 0.55f, 0.0f);
        sess.audioMixer.SetVoiceLooping(sess.procEngineVoice, true);
    }
    return ok;
}

// Menus, pause and results: the vehicles keep still.
void MuteVehicleSounds(IngameSession& sess)
{
    PreparePlayerSound(sess);
    sess.vehicleSounds.Mute();
    sess.worldSounds.Mute();
    sess.audioMixer.SetVoiceGain(sess.procEngineVoice, 0.0f);
}

float DistanceXZ(const Vec3f& a, const Vec3f& b) { return std::hypot(a.x - b.x, a.z - b.z); }

void StepWorldSounds(IngameSession& sess, const SoundListener& listener, float dt)
{
    WorldSoundInput in;
    in.listener = listener;
    in.speed = sess.vehState.speedMps;
    in.hour = sess.weatherState.timeOfDayHours;
    // From the map of the wind (0x006B4BB0), and towards a tornado
    const Vec3f& breeze = sess.weatherState.windVelocity;
    in.wind = sess.weatherState.hasAmounts ? wind::kFull * sess.weatherState.amounts.wind : std::hypot(breeze.x, breeze.z);
    const DisasterAnimState& disaster = sess.disasterState;
    in.tornado = disaster.kind == SpecialRaceDisasterKind::Tornado;
    if (in.tornado)
    {
        // Every race with a tornado has the big one (0x005B89E0 makes a "Tornade")
        in.motherTornado = true;
        in.wind = std::max(in.wind, (3000.0f - DistanceXZ(disaster.worldPos, sess.chaseCam.eye)) / 3000.0f * 27.0f);
        in.tornadoAt[0] = disaster.worldPos.x;
        in.tornadoAt[1] = disaster.worldPos.y;
        in.tornadoAt[2] = disaster.worldPos.z;
    }
    in.cloud = sess.weatherOut.retail.cloud;
    in.rain = sess.weatherOut.retail.rain;
    in.snow = sess.weatherOut.retail.snow;
    const uint32_t strikes = sess.lightning.strikes; // here and not with the rain: light and thunder come in the same step
    StepLightning(&sess.lightning, in.cloud, sess.chaseCam.eye, sess.chaseCam.forward, &MapHeightCallback, &sess.terrain, dt);
    in.strike = sess.lightning.strikes != strikes;
    in.strikeAt[0] = sess.lightning.thunder.x;
    in.strikeAt[1] = sess.lightning.thunder.y;
    in.strikeAt[2] = sess.lightning.thunder.z;
    sess.vegetation.Surroundings(&in.trees, &in.meadow);
    in.f14 = sess.flyby.flying;
    in.f14At[0] = sess.flyby.at.x;
    in.f14At[1] = sess.flyby.at.y;
    in.f14At[2] = sess.flyby.at.z;

    // The nearest burnt trunks, nearest first
    float nearest[WorldSoundInput::kMaxFires];
    for (const Vec3f& fire : sess.usa1Streamer.placedFires())
    {
        const float d = Distance(fire, {listener.eye[0], listener.eye[1], listener.eye[2]});
        if (d >= WorldSoundInput::kFireRange)
            continue;
        int at = in.fires;
        while (at > 0 && nearest[at - 1] > d)
            --at;
        if (at >= WorldSoundInput::kMaxFires)
            continue;
        in.fires = std::min(in.fires + 1, static_cast<int>(WorldSoundInput::kMaxFires));
        for (int i = in.fires - 1; i > at; --i)
        {
            nearest[i] = nearest[i - 1];
            memcpy(in.fireAt[i], in.fireAt[i - 1], sizeof(in.fireAt[i]));
        }
        nearest[at] = d;
        in.fireAt[at][0] = fire.x;
        in.fireAt[at][1] = fire.y;
        in.fireAt[at][2] = fire.z;
    }

    for (const LooseHit& hit : sess.looseObjects.hits())
    {
        if (in.hits == WorldSoundInput::kMaxHits)
            break;
        WorldSoundInput::Hit& to = in.hit[in.hits++];
        to.object = hit.object;
        to.soundLinkId = hit.soundLinkId;
        memcpy(to.at, hit.at, sizeof(to.at));
        to.speed = hit.speed;
        to.scale = hit.scale;
        to.thrown = hit.thrown;
    }
    sess.looseObjects.ClearHits();
    for (const FallingScenery::Sound& sound : sess.fallingScenery.sounds())
    {
        if (in.hits == WorldSoundInput::kMaxHits)
            break;
        WorldSoundInput::Hit& to = in.hit[in.hits++];
        to.object = sound.object;
        to.soundLinkId = sound.soundLinkId;
        memcpy(to.at, &sound.at.x, sizeof(to.at));
        to.scale = sound.scale;
        to.volume = sound.volume;
        to.pitch = 1.0f;
    }
    sess.fallingScenery.ClearSounds();
    for (const uint32_t link : sess.fallingSounds)
        if (in.expected < WorldSoundInput::kMaxExpected)
            in.expectedLinkId[in.expected++] = link;

    const RaceSession& race = sess.raceSession;
    if (sess.hasRaceCourse)
    {
        in.countdown = race.phase == RacePhase::Countdown;
        in.racing = race.phase == RacePhase::Racing;
        in.remaining = race.countdownRemainingSec;
        in.gates = race.checkpointsCleared;
        in.silentGates = sess.activeCourse.raceScenario == 11u || sess.activeCourse.raceScenario == 13u;
        in.helicopter = race.helicoActive;
        in.helicopterAt[0] = race.helicoPos.x + race.helicoSway.x;
        in.helicopterAt[1] = race.helicoPos.y + race.helicoSway.y;
        in.helicopterAt[2] = race.helicoPos.z + race.helicoSway.z;
    }
    sess.worldSounds.Step(in, dt);
}

void StepVehicleSounds(IngameSession& sess, float dt)
{
    const perf::SectionScope part(perf::kSecSound);
    const uint64_t start = sceKernelGetProcessTimeWide();
    const auto vec = [](const Vec3f& from, float to[3]) {
        to[0] = from.x;
        to[1] = from.y;
        to[2] = from.z;
    };
    SoundListener listener;
    vec(sess.chaseCam.eye, listener.eye);
    vec(sess.chaseCam.right, listener.right);
    vec(sess.chaseCam.forward, listener.forward);
    const bool ok = PreparePlayerSound(sess);
    StepWorldSounds(sess, listener, dt);
    // The volumes follow the view (0x00402930). A camera of its own, as in the count down, has those of the near view.
    const bool counting = sess.countCamera && sess.hasRaceCourse && sess.raceSession.phase == RacePhase::Countdown;
    const RetailCameraView view = counting ? RetailCameraView::Near : sess.chaseCam.retail.view;
    sess.vehicleSounds.BeginFrame(listener, dt, sess.worldSounds.VehicleDuck(),
                                  view == RetailCameraView::Hood ? VehicleSoundView::Hood
                                  : view == RetailCameraView::Far ? VehicleSoundView::Far
                                                                  : VehicleSoundView::Near);

    VehicleSoundInput input;
    float at[3];
    RetailVehicleDynamics& player = sess.vehState.retail;
    if (ok)
    {
        ReadVehicleSoundInput(player, &input);
        if (!player.ready) // Before its first step
            input.rpm = GetActivePlayerSpec(sess)->retailParams[kVehicleSoundIdleRpm];
        float wheels[kVehicleSoundMaxWheels][3];
        for (int w = 0; w < kVehicleSoundMaxWheels; ++w)
        {
            if (player.ready && w < player.wheelCount)
                memcpy(wheels[w], player.wheels[w].centre, sizeof(wheels[w]));
            else
                vec(sess.vehState.position, wheels[w]);
        }
        vec(sess.vehState.position, at);
        sess.vehicleSounds.StepPlayer(input, at, wheels);
    }
    else
    {
        UpdateVehicleEngineAudio(&sess.audioMixer, sess.procEngineVoice, sess.vehState.rpm, player.throttle,
                                 sess.vehState.speedKmh, !OffRoad(sess));
    }
    ClearRetailHit(&player);

    const auto other = [&](uint32_t id, uint32_t modelIdx, bool simulated, const VehicleState& state) {
        const int32_t specIdx = GetSpecIndexForModel(sess, modelIdx);
        const VehicleSpecEntry* spec = sess.vehSpecDb.GetEntry(specIdx);
        const int32_t model = sess.categoryVehBank.FindPlayableVehicleBySpecIndex(specIdx);
        if (!spec || spec->retailParams.empty() || model < 0)
            return;
        if (simulated && state.retail.ready)
        {
            ReadVehicleSoundInput(state.retail, &input);
        }
        else
        {
            float velocity[3];
            vec(state.velocity, velocity);
            ReadPathVehicleSoundInput(velocity, &input);
        }
        vec(state.position, at);
        const int wheelCount = spec->retailShape.wheelCount > 0 ? spec->retailShape.wheelCount : 4;
        sess.vehicleSounds.StepOther(id, sess.categoryVehBank, static_cast<uint32_t>(model), spec->retailParams.data(),
                                     wheelCount, input, at);
    };
    for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
    {
        const AiOpponentState& racer = sess.aiRacePack.opponents[i];
        if (racer.active)
            other(1u + i, racer.vehicleModelIdx, racer.simulated, racer.vehState);
    }
    for (uint32_t i = 0u; i < kMaxHubTrafficVehicles; ++i)
    {
        const HubTrafficVehicle& car = sess.hubTrafficPack.vehicles[i];
        if (car.active)
            other(100u + i, car.vehicleModelIdx, car.simulated, car.vehState);
    }
    sess.vehicleSounds.EndFrame();
    const uint32_t micros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
    perf::AddColumn(perf::kColSound, micros);
    ++sess.vehicleSoundSteps;
    sess.vehicleSoundMicros += micros;
    sess.vehicleSoundMicrosMax = std::max(sess.vehicleSoundMicrosMax, micros);
}

void LogSounds(const IngameSession& sess)
{
    const auto u = [](auto v) { return static_cast<unsigned>(v); };
    const AudioTelemetry audio = sess.audioMixer.GetTelemetry();
    const SoundBankStats bank = sess.soundBank.Stats();
    const VehicleSoundStats vehicles = sess.vehicleSounds.Stats();
    LOG("SOUND: samples=%u loading=%u failed=%u pcm=%u KiB adpcm=%u KiB menu=%d vehicles=%u silent=%u voices=%u starts=%u\n",
        u(bank.samples), u(bank.loading), u(bank.failed), u(bank.pcmBytes / 1024u), u(bank.adpcmBytes / 1024u),
        static_cast<int>(sess.gameSounds.MenuSoundsReady()), u(vehicles.vehicles), u(vehicles.silentVehicles),
        u(vehicles.voices), u(vehicles.starts));
    LOG("SOUND: mix=%u us per 512 frames, longest %u us; sound in the frame=%u us, longest %u us; mixer busy %u times, "
        "longest wait %u us; peak=%d\n",
        u(audio.mixMicros * 512u / std::max<uint64_t>(audio.totalFramesMixed, 1u)), u(audio.mixMicrosMax),
        u(sess.vehicleSoundMicros / std::max(sess.vehicleSoundSteps, 1u)), u(sess.vehicleSoundMicrosMax),
        u(audio.lockWaits), u(audio.lockWaitMicrosMax), static_cast<int>(audio.peakAbsSample));
    const WorldSoundStats world = sess.worldSounds.Stats();
    float trees = 0.0f, meadow = 0.0f;
    sess.vegetation.Surroundings(&trees, &meadow);
    LOG("SOUND: world loops=%u birds=%u frogs=%u strikes=%u countdowns=%u checkpoints=%u trees=%.2f meadow=%.2f fires=%u hits=%u\n",
        u(world.loops), u(world.birds), u(world.frogs), u(world.strikes), u(world.countdowns), u(world.checkpoints),
        static_cast<double>(trees), static_cast<double>(meadow), u(world.fires), u(world.hits));
    LOG("MUSIC: file=%s level=%d jumps=%u gaps=%u underruns=%u, of these procedural=%u; waited for the card %u times, least "
        "ahead %u ms\n",
        sess.musicPlayer.File(), sess.music.Level(), u(sess.musicPlayer.Jumps()), u(sess.audioMixer.MusicGaps()),
        u(audio.musicUnderruns), u(sess.proceduralMusic.Underruns()), u(sess.musicPlayer.StoreMisses()),
        u(sess.musicPlayer.StoreLowest()));
    ioprobe::Report();
    if (sess.proceduralMusic.IsOpen())
    {
        const ProceduralMusicStats pm = sess.proceduralMusic.GetStats();
        LOG("PROCMUSIC: frames=%llu song=%u level=%u sections=%u clips=%u voices=%u cutoff=%.0fHz heap=%u KiB\n",
            static_cast<unsigned long long>(pm.framesGenerated), u(pm.song), u(pm.level), u(pm.sections),
            u(pm.clipsStarted), u(pm.activeVoices), static_cast<double>(pm.filterCutoffHz),
            u(sess.proceduralMusic.HeapBytesUsed() / 1024u));
        const uint64_t blocks = std::max<uint64_t>(pm.framesGenerated / 512u, 1u);
        LOG("PROCMUSIC: us per 512 frames (16 ms), interruptions included: card=%u clips=%u room and mix=%u; reads=%u\n",
            u(pm.readMicros / blocks), u(pm.clipMicros / blocks), u(pm.mixMicros / blocks), u(pm.reads));
        LOG("PROCMUSIC: least left in the ring %u of %u ms, longest read %u us, longest time without a core %u us\n",
            u(pm.lowestFrames / 32u), u(MusicRing::kFrames / 32u), u(pm.readMicrosMax), u(pm.heldMicrosMax));
    }
}

// Cost of mixing for some vehicles like the player's at full throttle. The audio thread must have ended.
void LogMixingCost(IngameSession& sess)
{
    const VehicleSpecEntry* spec = GetActivePlayerSpec(sess);
    const int32_t model = PlayerSoundModel(sess, spec);
    if (model < 0 || !spec || spec->retailParams.empty())
        return;
    constexpr uint32_t kFrames = 512u;
    constexpr int kBuffers = 200;
    std::vector<int16_t> out(kFrames * 2u);
    VehicleSoundInput input;
    input.rpm = 4000.0f;
    input.throttle = 1.0f;
    input.velocity[2] = 20.0f;
    for (const uint32_t vehicles : {1u, 4u, 8u})
    {
        const std::unique_ptr<AudioMixer> mixer(new AudioMixer());
        VehicleSoundSystem sounds;
        sounds.Start(mixer.get(), &sess.soundBank);
        const auto step = [&] {
            sounds.BeginFrame(SoundListener(), 0.011f);
            for (uint32_t i = 0u; i < vehicles; ++i)
            {
                const float at[3] = {static_cast<float>(i), 0.0f, 10.0f};
                sounds.StepOther(i, sess.categoryVehBank, static_cast<uint32_t>(model), spec->retailParams.data(), 4, input, at);
            }
            sounds.EndFrame();
        };
        step();
        for (int wait = 0; wait < 300 && sess.soundBank.Stats().loading > 0u; ++wait)
            platform::SleepMicros(10000u);
        for (int i = 0; i < kBuffers; ++i)
        {
            step();
            mixer->MixStereoFrames(out.data(), kFrames);
        }
        const AudioTelemetry audio = mixer->GetTelemetry();
        LOG("SOUND COST: vehicles=%u voices=%u: %u us per %u frames (10667 us of sound), longest %u us\n",
            static_cast<unsigned>(vehicles), static_cast<unsigned>(sounds.Stats().voices),
            static_cast<unsigned>(audio.mixMicros / static_cast<uint64_t>(kBuffers)), static_cast<unsigned>(kFrames),
            static_cast<unsigned>(audio.mixMicrosMax));
        sounds.Stop();
    }
}

float ExtraRiderHeight(const VehicleModel& model)
{
    return IsRiderClass(model.rig.driver.driverClass) ? 0.62f : 0.0f;
}

HudVehicleMenuInfo BuildHudVehicleMenuInfo(const IngameSession& sess, uint32_t modelIdx)
{
    HudVehicleMenuInfo info;
    info.liveryIdx = sess.menuState.selectedLiveryIdx;
    info.colorIdx = sess.menuState.selectedColorIdx;
    const VehicleSpecEntry* sp = nullptr;
    const VehicleModel* model = nullptr;
    const char* fallbackClass = "BUGGY";

    if (sess.usePlayerVehSlot && sess.totalPlayableVehicles > 0u)
    {
        const uint32_t safeIdx = modelIdx % sess.totalPlayableVehicles;
        PlayableVehicleDescriptor desc;
        if (sess.categoryVehBank.GetPlayableVehicleDescriptor(safeIdx, &desc))
        {
            if (desc.specDbIndex >= 0)
                sp = sess.vehSpecDb.GetEntry(desc.specDbIndex);
            switch (desc.category)
            {
                case VehicleArchiveCategory::Bike:   fallbackClass = "BIKE"; break;
                case VehicleArchiveCategory::Quad:   fallbackClass = "QUAD"; break;
                case VehicleArchiveCategory::Buggy:  fallbackClass = "BUGGY"; break;
                case VehicleArchiveCategory::Truck:  fallbackClass = "TRUCK"; break;
                case VehicleArchiveCategory::Muscle: fallbackClass = "MUSCLE"; break;
                case VehicleArchiveCategory::Suv:    fallbackClass = "SUV"; break;
                default: break;
            }
        }
        if (sess.playerVehSlot.loadedGlobalIdx == safeIdx && !sess.playerVehSlot.catalog.vehicles.empty())
            model = &sess.playerVehSlot.catalog.vehicles[0];
    }
    else
    {
        model = (modelIdx < sess.vehCatalog.vehicles.size()) ? &sess.vehCatalog.vehicles[modelIdx] : nullptr;
        fallbackClass = (model && model->isTwoWheeler)
            ? "BIKE"
            : ((model && model->wheelRadius > 0.65f) ? "TRUCK" : "MUSCLE");
        sp = GetVehicleSpecForModel(sess, modelIdx);
    }

    if (sp)
    {
        const bool genericClass = sp->vehClass.empty() || sp->vehClass == "UNKNOWN" || sp->vehClass == "NONE";
        info.className = genericClass ? fallbackClass : sp->vehClass.c_str();
        info.terrainType = sp->terrainType.empty() ? nullptr : sp->terrainType.c_str();
        if (!sess.trText.Empty() && !sp->meshId.empty())
            info.displayName = sess.trText.GetVehicleDisplayName(sp->meshId.c_str(), info.className);
        else
            info.displayName = info.className;
        info.topSpeedKmh = sp->physics.topSpeedKmh;
        info.massKg = sp->physics.massKg;
        info.liveryCount = !sp->liveries.empty() ? static_cast<uint32_t>(sp->liveries.size()) : 1u;
        info.colorCount = (info.liveryCount > 1u) ? info.liveryCount : 10u;
        info.unlocked = sess.profileSave.IsVehicleOwned(modelIdx) ||
                        IsVehicleUnlocked(*sp, sess.profileSave.totalStars, sess.profileSave.totalFuel,
                                          static_cast<uint32_t>(sess.profileSave.records.size()));
        info.unlockFuelCost = (sp->unlockFuelCost > 0)
            ? static_cast<uint32_t>(sp->unlockFuelCost)
            : ((sp->price > 0) ? static_cast<uint32_t>(sp->price) : 0u);
        info.requiredStars = (sp->tier > 1) ? static_cast<uint32_t>((sp->tier - 1) * 4) : 0u;
        info.speedStat = sp->interfaceParams[0];
        info.accelStat = sp->interfaceParams[1];
        info.gripStat = sp->interfaceParams[2];
        info.handlingStat = sp->interfaceParams[3];
    }
    else
    {
        info.className = fallbackClass;
        info.displayName = fallbackClass;
    }
    return info;
}

// 0 to 2: level of the player's driver on the vehicle, 0 the finest. Read when the driver is loaded.
PilotLodTier PlayerDriverLevel()
{
    static tune::Tunable level("riderlod", 0);
    return static_cast<PilotLodTier>(std::min(std::max(level.get(), 0), 2));
}

bool ReuploadPlayerPilotOutfit(Renderer* r, IngameSession& sess)
{
    if (!r || !sess.pilotStreamer.IsOpen())
        return false;
    PilotOutfitDescriptor desc;
    desc.legsVariant   = sess.menuState.pilotLegsVariant;
    desc.torsoVariant  = sess.menuState.pilotTorsoVariant;
    desc.helmetVariant = sess.menuState.pilotHelmetVariant;
    std::copy(std::begin(sess.profileSave.driverLivery), std::end(sess.profileSave.driverLivery), desc.livery);
    desc.skin          = sess.profileSave.driverSkin;
    desc.lodTier       = PlayerDriverLevel();
    PilotOutfitAsset nextOutfit;
    if (!sess.pilotStreamer.StreamOutfit(desc, &nextOutfit, 512u))
        return false;
    ReleasePilotOutfitGxm(r, &sess.pilotOutfitPlayer);
    sess.pilotOutfitPlayer = static_cast<PilotOutfitAsset&&>(nextOutfit);
    if (!UploadPilotOutfitToGxm(r, &sess.pilotOutfitPlayer, kHandleBasePilotPlayer))
        return false;
    if (sess.sharedEnvCube.loaded)
    {
        PatchSceneMaterialsWithEnvCubemap(
            sess.pilotOutfitPlayer.scene, &sess.pilotOutfitPlayer.gpuScene, sess.sharedEnvCube, false);
    }
    sess.pilotOutfitPlayer.scene.bitmaps.clear();
    FitToSize(sess.pilotOutfitPlayer.scene.bitmaps);
    sess.pilotOutfitPlayer.scene.meshes.clear();
    FitToSize(sess.pilotOutfitPlayer.scene.meshes);
    return true;
}

// What follows from the buttons of the ride.
void ApplyControls(IngameSession& sess)
{
    sess.drivePad.SetOnce(sess.controls.OnceButtons());
    const uint32_t respawn = sess.controls.Of(ControlAction::Respawn);
    sess.tutorialPopup.SetRespawnText(ControlButtonsText(ControlAction::Respawn, respawn & (~respawn + 1u)));
}

// Sliders are linear and everything else is at full volume (0x00832960).
void ApplyMenuOptionsToSession(IngameSession& sess)
{
    const auto part = [](uint8_t percent) { return static_cast<float>(percent) / 100.0f; };
    sess.audioMixer.SetMusicGain(part(sess.menuState.options.musicVolumePct));
    sess.audioMixer.SetSfxGain(part(sess.menuState.options.sfxVolumePct));
    sess.audioMixer.SetDialogGain(part(sess.menuState.options.voiceVolumePct));
    if (sess.menuState.options.cameraDistance == CameraDistancePreset::Near)
        sess.chaseCam.retail.view = RetailCameraView::Hood;
    else if (sess.menuState.options.cameraDistance == CameraDistancePreset::Far)
        sess.chaseCam.retail.view = RetailCameraView::Far;
    else
        sess.chaseCam.retail.view = RetailCameraView::Near;
}

float RouteLength(const RaceCourse& course, uint32_t gatesPassed)
{
    const uint32_t perLap = course.GatesPerLap();
    float length = 0.0f;
    for (uint32_t gate = gatesPassed + 1u; gate < perLap * std::max(course.lapCount, 1u); ++gate)
    {
        const RaceCheckpointGate* from = GetCourseGateByIndex(course, (gate - 1u) % perLap);
        const RaceCheckpointGate* to = GetCourseGateByIndex(course, gate % perLap);
        if (from && to)
            length += std::hypot(to->center.x - from->center.x, to->center.z - from->center.z);
    }
    return length;
}

void ReadMusicSituation(IngameSession& sess)
{
    MusicSituation& s = sess.musicSituation;
    s = MusicSituation();
    s.menu = sess.menuState.screen == MenuScreen::TitlePressStart || sess.gameMenu.isOpen();
    if (!sess.hasRaceCourse)
        return;
    const RaceCourse& course = sess.activeCourse;
    const RaceSession& race = sess.raceSession;
    const Vec3f& at = sess.vehState.position;
    const bool bonus = course.checkpointBonusSec > 0.0f || !course.checkpointBonusesSec.empty();
    s.race = MusicRaceOf(course.raceScenario, course.raceMode, !course.checkpoints.empty(), bonus);
    if (s.race == MusicRace::None) // The courses of the world have no scenario
        s.race = MusicRaceOf(9u, race.ruleMode == ChallengeRuleMode::CircuitRace ? 4u : 0u, false, false);
    s.running = race.phase == RacePhase::Racing;
    s.finished = race.phase == RacePhase::Finished;
    // Straight from gate to gate; the original follows the roads
    s.remaining = race.distanceToNextGateMeters + RouteLength(course, race.checkpointsCleared);
    if (const RaceCheckpointGate* first = GetCourseGateByIndex(course, 0u))
        s.length = std::hypot(first->center.x - course.startPos.x, first->center.z - course.startPos.z) + RouteLength(course, 0u);
    s.timeLeft = race.remainingTimeSec;
    s.place = static_cast<int>(sess.aiRacePack.initialized ? sess.aiRacePack.standings.playerRank : 1u);
    for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
    {
        const AiOpponentState& rival = sess.aiRacePack.opponents[i];
        if (!sess.aiRacePack.initialized || !rival.active)
            continue;
        const Vec3f& to = rival.vehState.position;
        ++s.racers;
        s.rival = std::min(s.rival, std::hypot(std::hypot(to.x - at.x, to.z - at.z), to.y - at.y));
    }
    if (race.hasActiveDopplerTarget)
        s.target = race.nearestDopplerDistMeters;
    s.offRoad = OffRoad(sess);
    s.lastLeg = race.checkpointsCleared + 1u >= course.GatesPerLap() * std::max(course.lapCount, 1u);
}

// The packs of procedural music that are there. Looked for at the start and whenever a menu opens, so that one that was copied meanwhile counts.
MusicPacks gMusicPacks;
bool gMusicPacksLooked = false;

void LookForMusic()
{
    const MusicPacks now = LookForMusicPacks(VitaFileExists, shaders::OnlyPackage());
    if (gMusicPacksLooked && now == gMusicPacks)
        return;
    gMusicPacksLooked = true;
    gMusicPacks = now;
    LOG("MUSIC PACKS: free ride %s, races %u%s\n", now.ride ? "yes" : "no", static_cast<unsigned>(now.race.size()),
        now.Any() ? "" : "; PROCEDURAL is not offered");
}

uint32_t gMusicFiles[MyMusic::kPlaces] = {}; // Of the player, by their names
bool gMusicFilesCounted = false;

bool PlaysFiles(MusicChoice choice) { return choice == MusicChoice::Mine || choice == MusicChoice::All; }

// The folders are there from the moment the option is chosen, so that the player finds them.
void CountMyMusic()
{
    gMusicFilesCounted = true;
    for (uint32_t i = 0u; i < MyMusic::kPlaces; ++i)
    {
        const bool there = UserMusicPlayer::MakeFolder(MyMusic::kFolder[i]);
        gMusicFiles[i] = there ? UserMusicPlayer::Count(MyMusic::kFolder[i]) : 0u;
        LOG("MY MUSIC: %u files in %s%s\n", static_cast<unsigned>(gMusicFiles[i]), MyMusic::kFolder[i], there ? "" : ", which cannot be made");
    }
}

// What the race music hears of the race (race_heat.h), ten times a second.
RaceSeen SeeRace(IngameSession& sess, float dt)
{
    const MusicSituation& m = sess.musicSituation;
    const RaceSession& race = sess.raceSession;
    const VehicleState& car = sess.vehState;
    RaceSeen s;
    s.left = m.remaining;
    s.place = m.place;
    s.going = m.running;
    s.over = race.phase == RacePhase::Finished || race.phase == RacePhase::Failed;
    sess.raceDownSec = car.up.y < 0.25f ? sess.raceDownSec + dt : 0.0f; // A roll through the air is none
    s.down = s.going && (car.recovery.active || sess.raceDownSec > 0.6f);
    // Without laps the last part of the way takes the place of the last lap
    s.lastPart = race.totalLaps > 1u ? race.currentLap >= race.totalLaps : m.remaining < std::min(1500.0f, 0.25f * m.length);
    bool rivals = false;
    if (sess.aiRacePack.initialized)
    {
        const RaceStandings& standings = sess.aiRacePack.standings;
        float mine = 0.0f;
        for (const RacerStandingEntry& e : standings.entries)
            if (e.isPlayer)
                mine = e.progressScore;
        for (const RacerStandingEntry& e : standings.entries)
        {
            if (e.isPlayer || e.aiIndex < 0 || e.aiIndex >= static_cast<int32_t>(kMaxAiOpponents) || e.finished)
                continue;
            const AiOpponentState& rival = sess.aiRacePack.opponents[e.aiIndex];
            if (!rival.active)
                continue;
            rivals = true;
            const Vec3f& to = rival.vehState.position;
            const float metres = std::hypot(std::hypot(to.x - car.position.x, to.z - car.position.z), to.y - car.position.y);
            float& side = e.progressScore > mine ? s.ahead : s.behind;
            side = std::min(side, metres);
        }
    }
    if (rivals || !s.going)
        return s;
    const float pace = race.elapsedRaceSec > 5.0f ? std::max(m.length - m.remaining, 0.0f) / race.elapsedRaceSec : 25.0f;
    if (race.hasActiveDopplerTarget)
        AfterTarget(&s, race.nearestDopplerDistMeters);
    else if (race.hasCountdownTimer)
        AgainstClock(&s, SpareForGate(race.remainingTimeSec, race.distanceToNextGateMeters, pace));
    else if (sess.activeEventIdx < sess.playableEvents.size())
    {
        const PlayableEvent& ev = sess.playableEvents[sess.activeEventIdx];
        const float times[3] = {ev.goldSec, ev.silverSec, ev.bronzeSec};
        AgainstClock(&s, SpareForMedal(times, m.length > 0.0f ? 1.0f - std::min(m.remaining / m.length, 1.0f) : 0.0f, race.elapsedRaceSec));
    }
    return s;
}

// Before the race music is closed from outside, and after it has closed itself.
void LogRaceMusic(IngameSession& sess)
{
    if (sess.raceMusic.IsOpen())
        sess.raceMusicStats = sess.raceMusic.GetStats();
    if (!sess.raceMusicRan)
        return;
    sess.raceMusicRan = false;
    const RaceMusicStats& s = sess.raceMusicStats;
    const auto u = [](auto v) { return static_cast<unsigned>(v); };
    const double seconds = std::max(static_cast<double>(s.frames) / 32000.0, 0.001);
    LOG("RACE MUSIC: riff %d evening %u, %.0f s made; reads=%u (%u KiB) longest=%u us, latest %d ms ahead, misses=%u delays=%u failed=%u, at once=%u, "
        "pieces=%u of 40, memory=%u KiB, mixer and decoder %.2f %% of a core, held %u us, least in the ring %u\n",
        sess.musicMix.Riff(), u(s.evening), seconds, u(s.reads), u(s.readKiB), u(s.readMicrosMax), static_cast<int>(s.leadMillisLeast), u(s.misses),
        u(s.delays), u(s.failedReads), u(s.voicesMost), u(s.piecesMost), u(sess.raceMusic.HeapBytesUsed() / 1024u),
        static_cast<double>(s.mixMicros) / (seconds * 10000.0), u(s.heldMicrosMax), u(s.lowestFrames));
}

// True: the race has our own music, or the game's makes room for it.
bool StepRaceMusic(IngameSession& sess, float dt, bool tick)
{
    const RaceSession& race = sess.raceSession;
    const bool here = sess.hasRaceCourse && sess.menuState.screen == MenuScreen::InGame;
    if (!here && !sess.raceMusic.IsOpen())
        return false;
    if (here && tick && !sess.gameMenu.isOpen())
        sess.raceHeat.Step(SeeRace(sess, 0.1f), 0.1f);
    const bool down = here && race.phase == RacePhase::Racing && (sess.vehState.recovery.active || sess.raceDownSec > 0.6f);
    MusicMix::RaceInput in;
    in.choice = MusicPlayed(sess.menuState.options.musicChoice, !gMusicPacks.race.empty());
    in.here = here && !(sess.jump.go && sess.jump.cover >= 1.0f); // What loads behind the black screen gets the card and the memory
    in.race = sess.activeEventIdx;
    in.down = down;
    in.cover = sess.jump.go ? std::min(sess.jump.cover, 1.0f) : 0.0f;
    in.dt = dt;
    in.files = gMusicFiles[MyMusic::kRace] > 0u;
    const char* packs[kRaceRiffs.size()] = {};
    for (const std::string& pack : gMusicPacks.race)
        packs[in.packCount++] = pack.c_str();
    in.packs = packs;
    const bool was = sess.raceMusic.IsOpen();
    const RaceMusicPlayer::Result before = sess.musicMix.RaceResult();
    const bool taken = sess.musicMix.StepRace(in, &sess.audioMixer, &sess.musicPlayer, &sess.music, &sess.raceMusic);
    if (!was && sess.raceMusic.IsOpen())
    {
        sess.raceMusicRan = true;
        LOG("RACE MUSIC: riff %d for race %u, %u KiB\n", sess.musicMix.Riff(), static_cast<unsigned>(in.race),
            static_cast<unsigned>(sess.raceMusic.HeapBytesUsed() / 1024u));
    }
    else if (!was && sess.musicMix.RaceResult() != before && !taken)
        LOG("RACE MUSIC: not started (%d), the game's own plays\n", static_cast<int>(sess.musicMix.RaceResult()));
    if (!sess.raceMusic.IsOpen())
    {
        LogRaceMusic(sess);
        return taken;
    }
    RaceMusicState state;
    state.phase = race.phase == RacePhase::Racing ? RaceMusicState::Racing
                  : race.phase != RacePhase::Countdown ? RaceMusicState::Finished
                  : sess.rtcPlayer.active || sess.jump.cover > 0.0f || race.countdownRemainingSec <= 0.0f ? RaceMusicState::Before
                                                                                                         : RaceMusicState::Countdown;
    state.countdown = race.countdownRemainingSec;
    state.heat = sess.gameMenu.isOpen() ? std::min(sess.raceHeat.Heat(), 1.0f) : sess.raceHeat.Heat(); // In the pause the band plays on quietly
    state.down = down;
    const RaceSeen& seen = sess.raceHeat.Seen();
    state.lastPart = seen.going && seen.lastPart;
    state.hits = sess.raceHeat.Hits() + (race.hasCountdownTimer && !sess.aiRacePack.initialized ? race.checkpointsCleared : 0u); // Time won
    sess.raceMusic.SetState(state);
    if (tick)
        sess.raceMusicStats = sess.raceMusic.GetStats();
    sess.raceMusic.Pump();
    return true;
}

// Where the player's own music begins, and where the game's plays instead. The titles are in the lines of the player itself.
void LogMyMusic(IngameSession& sess)
{
    static bool mine = false, none[MyMusic::kPlaces] = {};
    if (sess.musicMix.Mine() != mine && (mine = !mine))
        LOG("MY MUSIC: from %s\n", MyMusic::kFolder[sess.musicMix.Place()]);
    for (uint32_t i = 0u; i < MyMusic::kPlaces; ++i)
    {
        if (sess.musicMix.NoFiles(i) && !none[i])
            LOG("MY MUSIC: nothing to play in %s (state %d), the original music instead\n", MyMusic::kFolder[i], static_cast<int>(sess.myMusic.player[i].State()));
        none[i] = sess.musicMix.NoFiles(i);
    }
}

// Each time the music was not there, once it is over, with what the game was doing. A gap the game itself stood still for
// is only seen in the next frame, whose length is `dt`.
void LogMusicGaps(IngameSession& sess, float dt)
{
    const uint32_t gaps = sess.audioMixer.MusicGaps();
    if (gaps == sess.musicGapsLogged)
        return;
    const auto u = [](auto v) { return static_cast<unsigned>(v); };
    const uint64_t mixed = sess.audioMixer.GetTelemetry().totalFramesMixed;
    const uint64_t nowMs = platform::GetProcessTimeMicros() / 1000u;
    const ProceduralMusicStats pm = sess.proceduralMusic.GetStats();
    const char* doing = sess.jump.go ? "before a jump" :
                        sess.jump.waited > 0u ? "new place fills in behind the black screen" :
                        sess.jump.cover > 0.0f ? "screen clears after a jump" :
                        sess.menuState.screen != MenuScreen::InGame ? "main menu" :
                        sess.rtcPlayer.active ? "scene" :
                        sess.gameMenu.isOpen() ? "menu" :
                        sess.hasRaceCourse ? "race" : "free ride";
    for (uint32_t& n = sess.musicGapsLogged; n != gaps; ++n)
    {
        MusicGap gap;
        if (!sess.audioMixer.GetMusicGap(n, &gap))
            continue;
        const uint64_t ago = (mixed - std::min(mixed, gap.begin)) / 48u;
        LOG("MUSIC GAP %u: at %u ms for %u ms, %s, %s; %s, this frame %u ms; procedural=%d, now %u ms made, longest read %u us, "
            "longest time without a core %u us\n",
            u(n + 1u), u(nowMs - std::min(nowMs, ago)), u(gap.frames / 48u), gap.heard ? "HEARD" : "volume at zero",
            gap.closed ? "until the music was ended" : "then it went on", doing, u(dt * 1000.0f), gap.reserve > 0u ? 1 : 0,
            u(pm.framesGenerated / 32u), u(pm.readMicrosMax), u(pm.heldMicrosMax));
    }
}

// Every frame, whatever is on the screen.
void StepMusic(IngameSession& sess, float dt)
{
    const perf::SectionScope part(perf::kSecSound);
    LogMusicGaps(sess, dt);
    if (!gMusicPacksLooked)
        LookForMusic();
    if (!gMusicFilesCounted && PlaysFiles(sess.menuState.options.musicChoice)) // A save was loaded
        CountMyMusic();
    // For a check of the exposure over time: `explog N` logs it every N pictures.
    static tune::Tunable expLog("explog", 0);
    static uint32_t expPictures = 0u;
    if (expLog.get() > 0 && ++expPictures % static_cast<uint32_t>(expLog.get()) == 0u)
    {
        char name[48];
        std::snprintf(name, sizeof(name), "picture %u screen %d", static_cast<unsigned>(expPictures),
                      static_cast<int>(sess.menuState.screen));
        postfx::LogExposure(name);
    }
    const bool tick = (sess.musicSituationAge += dt) >= 0.1f;
    if (tick)
    {
        sess.musicSituationAge = 0.0f;
        ReadMusicSituation(sess);
    }
    if (StepRaceMusic(sess, dt, tick))
    {
        if (!sess.audioDriver.IsPortOpen())
            sess.audioDriver.PumpHostFrames(nullptr, 800u);
        return;
    }
    MusicMix::Input mix;
    mix.here = !sess.hasRaceCourse && sess.menuState.screen == MenuScreen::InGame;
    mix.race = sess.hasRaceCourse && sess.menuState.screen == MenuScreen::InGame;
    mix.choice = MusicPlayed(sess.menuState.options.musicChoice, sess.hasRaceCourse ? !gMusicPacks.race.empty() : gMusicPacks.ride);
    mix.packs = gMusicPacks.ride;
    mix.files = gMusicFiles[sess.hasRaceCourse ? MyMusic::kRace : MyMusic::kRide] > 0u;
    mix.mineVolume = sess.menuState.options.mineVolume;
    mix.cover = sess.jump.go ? sess.jump.cover : 0.0f; // Goes with the picture; StepJump ends it when the screen is black
    mix.dt = dt;
    const uint32_t pieces = sess.musicMix.Pieces();
    sess.musicMix.Step(mix, &sess.audioMixer, &sess.musicPlayer, &sess.music, &sess.proceduralMusic, &sess.myMusic,
                       shaders::OnlyPackage() ? "" : "ux0:data/fuel/MUSIC/freeride_proc.pack", "app0:music/freeride_proc.pack");
    if (sess.musicMix.Pieces() != pieces && mix.choice != MusicChoice::Original)
        LOG("MUSIC MIX: piece %u, %s\n", static_cast<unsigned>(sess.musicMix.Pieces()), sess.musicMix.Kind());
    LogMyMusic(sess);
    if (sess.musicMix.Taken() && !sess.musicMix.Procedural())
    {
        if (!sess.audioDriver.IsPortOpen())
            sess.audioDriver.PumpHostFrames(nullptr, 800u);
        return;
    }
    if (sess.musicMix.Procedural())
    {
        if (tick)
        {
            ProceduralMusicTelemetry t;
            t.speedMps = sess.vehState.speedMps;
            t.altitudeMeters = sess.chaseCam.eye.y;
            t.hourOfDay = sess.weatherState.timeOfDayHours;
            t.cloud = sess.weatherOut.retail.cloud;
            t.rain = sess.weatherOut.retail.rain;
            t.snow = sess.weatherOut.retail.snow;
            t.windMps = std::hypot(sess.weatherState.windVelocity.x, sess.weatherState.windVelocity.z);
            sess.vegetation.Surroundings(&t.trees, &t.meadow);
            t.offRoad = OffRoad(sess);
            t.tornado = sess.disasterState.kind == SpecialRaceDisasterKind::Tornado;
            sess.proceduralMusic.SetTelemetry(t);
        }
        sess.proceduralMusic.Pump();
        if (!sess.audioDriver.IsPortOpen())
            sess.audioDriver.PumpHostFrames(nullptr, 800u);
        return;
    }
    sess.musicPlayer.Update(dt);
    sess.music.Update(&sess.musicPlayer, sess.musicSituation, dt);
    if (!sess.audioDriver.IsPortOpen())
        sess.audioDriver.PumpHostFrames(nullptr, 800u);
}

// The places the compass can mark; again whenever a world or its courses are loaded.
void BuildCompass(IngameSession& sess)
{
    sess.compass.Build(sess.careerCatalog, &sess.emdCourses, &sess.usa1Courses, &sess.emdChallengeCourses);
    sess.compassRegion = -1;
    sess.compassZone = -1;
}

// The zone of the world the player is in, a number of CareerCatalog::hubs; -1: none.
int32_t PlayerZone(IngameSession& sess)
{
    const int region = WorldRegionAt(sess.terrain.genWorld, sess.vehState.position.x, sess.vehState.position.z);
    if (region != sess.compassRegion)
    {
        sess.compassRegion = region;
        sess.compassZone = WorldRegionHub(sess.terrain.genWorld, region, sess.careerCatalog);
    }
    return sess.compassZone;
}

void StepCompass(IngameSession& sess, const ChaseCameraState& cam)
{
    const uint64_t t0 = platform::GetProcessTimeMicros();
    CompassInput in;
    in.player = sess.vehState.position;
    in.zone = PlayerZone(sess);
    in.traffic = sess.hasActiveHubTraffic ? &sess.hubTrafficPack : nullptr;
    in.forward = cam.forward;
    in.halfWidth = std::tan(cam.fovDeg * 0.5f * 3.14159265f / 180.0f) * static_cast<float>(kScreenW) / static_cast<float>(kScreenH);
    const CompassSeen seen = sess.compass.Step(in, sess.careerCatalog, &sess.profileSave);
    sess.compassSeen.challenges = static_cast<uint8_t>(sess.compassSeen.challenges + seen.challenges);
    sess.compassSeen.liveries = static_cast<uint8_t>(sess.compassSeen.liveries + seen.liveries);
    sess.compassSeen.vistas = static_cast<uint8_t>(sess.compassSeen.vistas + seen.vistas);
    sess.compassSeen.truck |= seen.truck;
    sess.compassSeen.maverick |= seen.maverick;
    const uint32_t us = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
    sess.compassMicros += us;
    ++sess.compassSteps;
    sess.compassPeakMicros = std::max(sess.compassPeakMicros, us);
    sess.compassMostNear = std::max(sess.compassMostNear, sess.compass.nearCount());
    if (sess.compassSteps == 600u)
    {
        LOG("COMPASS: %u places, at most %u near, %.1f us a picture, longest %u\n", static_cast<unsigned>(sess.compass.places()),
            static_cast<unsigned>(sess.compassMostNear), static_cast<double>(sess.compassMicros) / 600.0,
            static_cast<unsigned>(sess.compassPeakMicros));
        sess.compassMicros = sess.compassSteps = sess.compassPeakMicros = sess.compassMostNear = 0u;
    }
}

// A wreck has no heading of its own, stands at the height of the ground and leans with it (0x004ED6E0, 0x004FBF10).
LiveryWreckPoiTarget WreckOfLivery(const IngameSession& sess, uint32_t livery)
{
    LiveryWreckPoiTarget t;
    t.worldPos = sess.careerCatalog.vehicleLiveries[livery].worldPos;
    if (sess.terrain.hasTerrain)
    {
        SampleMarkerHeight(sess.terrain, t.worldPos.x, t.worldPos.z, &t.worldPos.y);
        t.up = SampleMarkerNormal(sess.terrain, t.worldPos.x, t.worldPos.z);
    }
    t.poiId = livery;
    return t;
}

// The place the player has just found, noted in the profile, or null: vista points and heliports by standing at them
// (0x004ED0A0), liveries by touching the wreck (0x0051F6C0).
const CompassPlace* StepFinds(IngameSession& sess)
{
    const Vec3f& at = sess.vehState.position;
    const CompassPlace* found = sess.compass.AtPlace(at, sess.profileSave);
    if (!found)
    {
        const CompassPlace* wreck = sess.compass.NearWreck(at, sess.profileSave);
        RetailObstacle box;
        if (wreck && VehicleObstacle(sess.vehState, GetActivePlayerSpec(sess), GetActivePlayerModel(sess), &box))
        {
            const LiveryWreckPoiTarget t = WreckOfLivery(sess, wreck->index);
            Vec3f lo = sess.liveryWreckBank.lo, hi = sess.liveryWreckBank.hi;
            if ((sess.liveryWreck.Box(wreck->index, &lo, &hi) || sess.liveryWreckBank.loaded) && TouchesWreck(box, lo, hi, t.worldPos, t.up))
                found = wreck;
        }
    }
    if (found)
    {
        MarkFound(*found, &sess.profileSave);
        sess.raceSignState = 0u; // the flag of a vista point starts to wave
        LOG("FOUND: %s %u, %.1f m from its middle\n", found->kind == CompassPlace::Kind::Livery ? "livery" :
            found->kind == CompassPlace::Kind::Vista ? "vista point" : "heliport", static_cast<unsigned>(found->index),
            static_cast<double>(std::hypot(at.x - found->pos.x, at.z - found->pos.z)));
    }
    return found;
}

uint32_t GatherNearbyLiveryWreckTargets(const IngameSession& sess,
                                        const Vec3f& camPos,
                                        LiveryWreckPoiTarget* outTargets,
                                        uint32_t maxTargets)
{
    if (!outTargets || maxTargets == 0u)
        return 0u;
    constexpr float kGatherRadSq = (kLiveryWreckMaxDrawDistMeters + 30.0f) * (kLiveryWreckMaxDrawDistMeters + 30.0f);
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(sess.careerCatalog.vehicleLiveries.size()) && count < maxTargets; ++i)
    {
        const VehicleLiveryInfo& vl = sess.careerCatalog.vehicleLiveries[i];
        if (!vl.isPoi || sess.profileSave.IsLiveryDiscovered(i) || sess.liveryWreck.Has(i))
            continue;
        const float dx = vl.worldPos.x - camPos.x;
        const float dz = vl.worldPos.z - camPos.z;
        if ((dx * dx + dz * dz) > kGatherRadSq)
            continue;

        outTargets[count++] = WreckOfLivery(sess, i);
    }
    return count;
}

// The vehicle that stands as the wreck of the nearest livery not found yet: read, taken over and freed on the way.
void StepLiveryWreck(Renderer* r, IngameSession& sess, const Vec3f& eye)
{
    WreckPlace near[8];
    uint32_t count = 0u;
    const std::vector<VehicleLiveryInfo>& liveries = sess.careerCatalog.vehicleLiveries;
    for (uint32_t i = 0u; !sess.hasRaceCourse && i < liveries.size() && count < std::size(near); ++i)
    {
        const float distance = std::hypot(liveries[i].worldPos.x - eye.x, liveries[i].worldPos.z - eye.z);
        if (liveries[i].isPoi && liveries[i].slot != 0u && distance < kWreckForgetMeters && !sess.profileSave.IsLiveryDiscovered(i))
            near[count++] = {i, distance};
    }
    LiveryWreckVehicle::Target target;
    const int32_t livery = ChooseLiveryWreck(near, count, sess.liveryWreck.livery());
    const int32_t vehicle = livery < 0 ? -1 : sess.categoryVehBank.FindPlayableVehicleByMeshCrc(liveries[livery].meshIdCrc);
    if (vehicle >= 0)
    {
        const LiveryWreckPoiTarget place = WreckOfLivery(sess, static_cast<uint32_t>(livery));
        target.livery = livery;
        target.vehicle = static_cast<uint32_t>(vehicle);
        target.liverySet = WreckLivery(liveries[livery].slot);
        target.at = place.worldPos;
        target.up = place.up;
        for (uint32_t i = 0u; i < count; ++i)
            if (static_cast<int32_t>(near[i].livery) == livery)
                target.distance = near[i].distance;
    }
    sess.liveryWreck.Step(r, target, sess.sharedEnvCube.loaded ? &sess.sharedEnvCube : nullptr);
}

// `staticOnly`: without the placed objects.
float GroundHeightUnder(void* user, const float position[3], bool* onObject, bool staticOnly)
{
    const IngameSession& sess = *static_cast<const IngameSession*>(user);
    float height = 0.0f, water = 0.0f;
    if (!sess.terrain.hasTerrain || !SampleTerrainHeight(sess.terrain, position[0], position[2], &height, nullptr, nullptr))
        height = 0.0f;
    else if (SampleTerrainWater(sess.terrain, position[0], position[2], &water))
        height = std::max(height, water);
    float top = 0.0f;
    *onObject = FindSolidBelow(ActivePhysicWorld(sess), {position[0], position[1], position[2]}, 100.0f, &top, nullptr, staticOnly) &&
                top > height;
    return *onObject ? top : height;
}

float CameraGroundHeight(void* user, const float position[3], bool* onObject)
{
    return GroundHeightUnder(user, position, onObject, false);
}

// Start, finish and checkpoint signs (race_signs.h) and the signs at vista points (vista_signs.h). Rebuilt when the race or the
// next gate changes, and every second as the ground under them streams in.
void PlaceRaceSigns(IngameSession& sess)
{
    constexpr float kFreeRideReach = 1000.0f; // As far as the original looks for placed objects (0x0053C400)
    const bool racing = sess.hasRaceCourse;
    const uint32_t nextGate = racing && sess.raceSession.phase != RacePhase::Finished ? sess.raceSession.nextGateIndex : ~0u;
    const uint32_t second = static_cast<uint32_t>(sess.runtimeAnimSec);
    const uint64_t state = (static_cast<uint64_t>(racing ? sess.activeCourse.nameCrc : 1u) << 32) ^
                           (static_cast<uint64_t>(second) << 12) ^ nextGate;
    if (state == sess.raceSignState)
        return;
    sess.raceSignState = state;
    sess.raceSigns.clear();
    if (!sess.usa1DrawOverlay || !sess.terrain.ground)
        return;
    const std::shared_ptr<const retail_ground::GroundWorld> ground = sess.terrain.ground->World();
    if (!ground)
        return;
    RaceSignWorld world;
    world.user = &sess;
    world.ground = [](void* user, const Vec3f& at) {
        // The exact ground of a place far off means building its roads first: 15 to 66 ms on the console, and again and again, because
        // they push those around the player out of the table. There the landscape has to do until the ground is loaded.
        constexpr float kExactReach = 1000.0f;
        const IngameSession& far = *static_cast<const IngameSession*>(user);
        float y = 0.0f, water = 0.0f;
        if (std::hypot(at.x - far.vehState.position.x, at.z - far.vehState.position.z) > kExactReach && SampleMarkerHeight(far.terrain, at.x, at.z, &y))
            return SampleMarkerWater(far.terrain, at.x, at.z, &water, nullptr) ? std::max(y, water) : y;
        const float above[3] = {at.x, at.y + 30.0f, at.z};
        bool onObject = false;
        return GroundHeightUnder(user, above, &onObject, true); // else a sign stands on its own shapes and climbs
    };
    if (racing)
    {
        const Vec3f& start = sess.activeCourse.startPos;
        AddRaceSigns(sess.raceSignModels, sess.activeCourse, nextGate, RaceGateHalfWidth(ground->roads, start.x, start.z),
                     world, &sess.raceSigns);
    }
    const Vec3f& at = sess.vehState.position;
    for (const CompassPlace& place : sess.compass.allPlaces()) // in a race as well: 0x004ED2D0 does not ask
    {
        const float dx = place.pos.x - at.x, dz = place.pos.z - at.z;
        if (place.kind != CompassPlace::Kind::Vista || dx * dx + dz * dz > kVistaSignReach * kVistaSignReach)
            continue;
        Vec3f foot = place.pos;
        SampleMarkerHeight(sess.terrain, foot.x, foot.z, &foot.y);
        foot.y = world.ground(world.user, foot);
        AddVistaSign(sess.vistaSignLod, foot, sess.profileSave.IsVistaDiscovered(place.index), &sess.raceSigns);
    }
    if (racing)
        return;
    for (const RaceCourse& course : sess.emdCourses)
    {
        const float dx = course.startPos.x - at.x, dz = course.startPos.z - at.z;
        if (dx * dx + dz * dz <= kFreeRideReach * kFreeRideReach)
            AddStartSigns(sess.raceSignModels, course.startPos, course.startRotQuat,
                          RaceGateHalfWidth(ground->roads, course.startPos.x, course.startPos.z), world, &sess.raceSigns);
    }
}

void UpdateRaceSigns(IngameSession& sess)
{
    PlaceRaceSigns(sess);
    FadeVistaSigns(sess.vistaSignLod, sess.vehState.position, &sess.raceSigns);
}

// After UpdateRaceSigns, in every picture: the helicopter of a Chopper Chase is drawn in the same way as the signs.
void UpdateChaseHelicopter(IngameSession& sess)
{
    std::vector<MovedObjects::Piece>& signs = sess.raceSigns;
    const bool there = !signs.empty() && signs.back().flies && signs.back().lodLinkId == sess.chaseHelicopterLod;
    if (!sess.hasRaceCourse || !sess.raceSession.helicoActive || sess.chaseHelicopterLod == 0u)
    {
        if (there)
            signs.pop_back();
        return;
    }
    if (!there)
    {
        MovedObjects::Piece helicopter;
        helicopter.lodLinkId = sess.chaseHelicopterLod;
        helicopter.flies = true;
        signs.push_back(helicopter);
    }
    signs.back().world = HelicopterMatrix(sess.raceSession);
}

// Which things fly round the tornado, and how many at a time. Performance leaves out the horse trailer (0.6 MB).
uint32_t WreckageLimit(uint32_t* models)
{
    const int preset = gQualityPreset.get();
    *models = (1u << tornado::kWreckageModels) - 1u;
    if (preset == tune::kQualityPerformance)
        *models &= ~(1u << 16);
    const int most = gTornadoThings.get();
    if (most >= 0)
        return std::min(static_cast<uint32_t>(most), tornado::kWreckageModels);
    return preset == tune::kQualityOriginal ? tornado::kWreckageModels : preset == tune::kQualityBalanced ? 6u : 3u;
}

// After UpdateChaseHelicopter. All models stay in the list of a race with the tornado, so that they are loaded with it; those
// that do not fly are far below the world.
void UpdateWreckage(IngameSession& sess)
{
    std::vector<MovedObjects::Piece>& signs = sess.raceSigns;
    size_t first = 0u;
    while (first < signs.size() && !(signs[first].flies && signs[first].lodLinkId != sess.chaseHelicopterLod))
        ++first;
    uint32_t models = 0u;
    if (WreckageLimit(&models) == 0u || !sess.hasRaceCourse || !sess.gxmTornado.built)
    {
        signs.resize(std::min(first, signs.size()));
        return;
    }
    for (uint32_t i = 0u; i < tornado::kWreckageModels; ++i)
    {
        if ((models >> i & 1u) == 0u || sess.wreckageLods[i] == 0u)
            continue;
        if (first == signs.size())
            signs.emplace_back();
        MovedObjects::Piece& piece = signs[first++];
        piece.lodLinkId = sess.wreckageLods[i];
        piece.flies = true;
        tornado::Flying hidden;
        hidden.at = {sess.tornado.foot.x, -100000.0f, sess.tornado.foot.z};
        piece.world = tornado::WreckageMatrix(sess.wreckage.pieces[i].flies ? sess.wreckage.pieces[i] : hidden);
    }
    signs.resize(first);
}

int CameraContacts(void* user, const float centre[3], float radius, RetailCameraContact* out, int maxContacts)
{
    SphereContact found[16];
    const uint32_t count = CollectSphereContacts(ActivePhysicWorld(*static_cast<const IngameSession*>(user)),
                                                 {centre[0], centre[1], centre[2]}, radius, 1.0f, found,
                                                 static_cast<uint32_t>(std::min(maxContacts, 16)));
    for (uint32_t i = 0u; i < count; ++i)
    {
        const SphereContact& c = found[i];
        out[i] = {{c.point.x, c.point.y, c.point.z}, {c.normal.x, c.normal.y, c.normal.z}, c.distance};
    }
    return static_cast<int>(count);
}

// After the vehicle step and the collisions of the frame.
void StepSessionCamera(IngameSession& sess, float rightStickX = 0.0f, float rightStickY = 0.0f)
{
    const perf::SectionScope part(perf::kSecCamera);
    const VehicleSpecEntry* spec = GetActivePlayerSpec(sess);
    const bool hasParams = spec && spec->retailParams.size() >= static_cast<size_t>(kRetailVehicleParamCount);
    if (sess.menuState.options.invertCameraX) // 0x00404C90
        rightStickX = -rightStickX;
    if (sess.menuState.options.invertCameraY)
        rightStickY = -rightStickY;
    RetailCameraWorld world;
    world.user = &sess;
    world.groundHeight = &CameraGroundHeight;
    world.contacts = &CameraContacts;
    StepChaseCamera(&sess.chaseCam, sess.vehState, hasParams ? spec->retailParams.data() : nullptr, world,
                    rightStickX, rightStickY, 1.0f / 60.0f);
}

// What the vehicle steps of the frame ran into: captured traffic, drivers thrown off their course
void HandleVehicleContacts(IngameSession& sess)
{
    const auto handle = [&](VehicleState& state, int id)
    {
        for (int i = 0; i < state.retail.touchCount; ++i)
        {
            const RetailTouch& touch = state.retail.touches[i];
            const bool world = touch.id >= kObstacleWorld;
            const bool player = id == kObstaclePlayer || touch.id == kObstaclePlayer;
            ++(world ? sess.totalWorldCollisionHits : sess.totalVehicleCollisionHits);
            if (!world)
            {
                const auto shunt = [&touch](VehicleState* hit, int hitId, int byId)
                {
                    if (hit && hitId != kObstaclePlayer && (byId == kObstaclePlayer || byId >= kObstacleTraffic))
                        ShuntRetailVehicle(&hit->retail, touch.point, hitId >= kObstacleTraffic);
                };
                shunt(&state, id, touch.id);
                shunt(ObstacleVehicle(sess, touch.id), touch.id, id);
                const int traffic = std::max(id, touch.id) - kObstacleTraffic;
                const int racer = std::max(id, touch.id) - kObstacleRacer;
                if (player && traffic >= 0) // 0x005C53B0
                    sess.hubTrafficPack.vehicles[traffic].touched = true;
                else if (player && racer >= 0 && racer < static_cast<int>(kMaxAiOpponents)) // 0x0062FBC0
                    sess.aiRacePack.opponents[racer].touched = true;
            }
        }
        state.retail.touchCount = 0;
    };
    handle(sess.vehState, kObstaclePlayer);
    for (int i = 0; i < static_cast<int>(kMaxAiOpponents); ++i)
        handle(sess.aiRacePack.opponents[i].vehState, kObstacleRacer + i);
    for (int i = 0; i < static_cast<int>(kMaxHubTrafficVehicles); ++i)
        handle(sess.hubTrafficPack.vehicles[i].vehState, kObstacleTraffic + i);
}

// Moves the vehicles of `batch` and the loose objects they reach.
void RunVehicleStep(IngameSession& sess, const RetailSurfaceSource& surfaces, VehicleStepBatch* batch, float dt)
{
    // The end of a mission puts everything back (0x0062BAA0), and so does a new start
    const bool mission = sess.hasRaceCourse && sess.raceSession.phase != RacePhase::Countdown;
    if (sess.looseMission && !mission)
    {
        sess.looseObjects.Reset(&sess.usa1PhysicWorld);
        sess.fallingScenery.Reset(&sess.usa1PhysicWorld); // 0x00517F80
    }
    sess.looseMission = mission;
    SetRetailLooseSaving(gLooseSave.get() != 0);
    ++sess.stepsOfPicture;
    const bool hasObjects = &ActivePhysicWorld(sess) == &sess.usa1PhysicWorld;
    if (hasObjects)
        sess.looseObjects.Gather(sess.usa1Streamer, sess.usa1PhysicWorld, &TerrainQueryCallback, &sess.terrain, &surfaces,
                                 dt, batch);
    batch->Run(dt);
    if (hasObjects)
    {
        sess.looseObjects.Finish(sess.usa1Streamer, sess.chaseCam.eye, &sess.usa1PhysicWorld);
        // The original breaks everything within 50 m at once while the player is within 200 m; here one object every 0.1 s, and in
        // Performance only until 48 bodies lie about
        const float x = sess.vehState.position.x - sess.tornado.foot.x, z = sess.vehState.position.z - sess.tornado.foot.z;
        if (gTornadoBreak.get() != 0 && StormReaches(sess) && x * x + z * z < 200.0f * 200.0f && (sess.stormBreakWait -= dt) <= 0.0f)
        {
            sess.stormBreakWait = 0.1f;
            sess.looseObjects.BreakWithin(sess.usa1Streamer, sess.tornado.foot, sess.storm.radius,
                                          gQualityPreset.get() == tune::kQualityPerformance ? 48u : 96u, &sess.usa1PhysicWorld);
        }
    }
    HandleVehicleContacts(sess);
    if (hasObjects)
        sess.fallingScenery.Step(sess.vehState.position, dt, &sess.usa1PhysicWorld);
}

// One frame of all vehicles. They move together, so they can push each other.
void StepSessionVehicles(IngameSession& sess, const VehicleInput& input, const ComputerVehicleContext& computerVehicles, float dt)
{
    const perf::SectionScope part(perf::kSecSim);
    const uint64_t simStart = sceKernelGetProcessTimeWide();
    uint64_t mark = simStart;
    const auto lap = [&mark](perf::Column column) {
        const uint64_t now = sceKernelGetProcessTimeWide();
        perf::AddColumn(column, static_cast<uint32_t>(now - mark));
        mark = now;
    };
    static VehicleStepBatch batch;
    ComputerVehicleContext context = computerVehicles;
    context.batch = &batch;
    // Held at the line until "GO!"
    VehicleInput driven = input;
    if (sess.hasRaceCourse && sess.raceSession.phase == RacePhase::Countdown)
    {
        driven = VehicleInput();
        driven.handbrake = true;
    }
    batch.AddDriven(kObstaclePlayer, &sess.vehState, GetActivePlayerModel(sess), GetActivePlayerSpec(sess), driven,
                    &TerrainQueryCallback, &sess.terrain, context.surfaces);
    if (sess.hasRaceCourse && sess.aiRacePack.initialized)
        StepAiRacePack(&sess.aiRacePack, sess.activeCourse, &sess.terrain, sess.vehCatalog, sess.vehState, sess.raceSession,
                       dt, &TerrainQueryCallback, &sess.terrain, &context);
    lap(perf::kColRacers);
    if (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized)
        StepHubTraffic(sess, context, dt);
    lap(perf::kColTraffic);
    RunVehicleStep(sess, *context.surfaces, &batch, dt);
    lap(perf::kColMove);
    perf::AddColumn(perf::kColSim, static_cast<uint32_t>(sceKernelGetProcessTimeWide() - simStart));
}

// The garage's vehicle page: title, tab icons, vehicle strip, performance rows and button hints, places from the menu script
// (1280 x 720 there, 960 x 544 here).
void EmitMenuProbes(const IngameSession& sess)
{
    LOG("INGAME UI_REGION menu_3d menu_header 364 10 602 72 6.0 3\n");
    LOG("INGAME UI_REGION menu_3d menu_tabbar 340 74 626 116 6.0 3\n");
    LOG("INGAME UI_REGION menu_3d menu_splash 260 404 610 470 8.0 6\n");
    LOG("INGAME UI_REGION menu_3d menu_rows 44 188 350 404 8.0 4\n");
    LOG("INGAME UI_REGION menu_3d menu_footer 680 494 924 522 6.0 3\n");
    LOG("INGAME VIEW menu_3d sky 680 50 930 130\n");
    int box[4] = {};
    sess.gameMenu.stage().ScreenBox(static_cast<float>(kScreenW), static_cast<float>(kScreenH), box);
    LOG("INGAME VIEW menu_3d vehicle %d %d %d %d\n", box[0], box[1], box[2], box[3]);
}

void EmitDriveProbes(const char* phase, const IngameSession& sess)
{
    // Retail HUD regions: compass strip, minimap, dials.
    const GameOptionsState& gps = sess.menuState.options;
    if (HudCompassShown(gps.navigatorShown, gps.navigator3dEnabled, sess.hasRaceCourse))
        LOG("INGAME UI_REGION %s hud_compass 240 28 720 76 6.0 3\n", phase);
    LOG("INGAME UI_REGION %s hud_minimap 96 400 164 466 6.0 3\n", phase);
    LOG("INGAME UI_REGION %s hud_dials 732 360 910 514 6.0 3\n", phase);

    // 3D viewport bands: sky dome upper band, biome terrain/road mid-lower band, and projected 3D vehicle box.
    LOG("INGAME VIEW %s sky 220 20 735 130\n", phase);
    LOG("INGAME VIEW %s ground 120 320 840 465\n", phase);

    int vx0 = 340, vy0 = 250, vx1 = 620, vy1 = 455;
    if (const VehicleModel* pm = GetActivePlayerModel(sess))
    {
        const float riderTop = ExtraRiderHeight(*pm);
        ProjectVehicleScreenBox(*pm, sess.vehState, sess.chaseCam, &vx0, &vy0, &vx1, &vy1, riderTop);
    }
    LOG("INGAME VIEW %s vehicle %d %d %d %d\n", phase, vx0, vy0, vx1, vy1);
}

// The lakes of the picture whose bed the ground may leave out (tunable lakebed), before its ground is gathered; EnqueueWater draws them.
const retail_ground::LakeSheet* ChooseWater(Renderer* r, IngameSession& sess, const WorldCullView& view)
{
    if (!sess.usa1Streamer.IsOpen())
        return nullptr;
    sess.water.SetSeeThrough(sess.vehState.retail.flooded);
    return sess.water.Choose(r, sess.terrain, view, sess.usa1Streamer.ResidentBitmapHandle(kRetailWaterFoamBitmap),
                             sess.usa1Streamer.ResidentBitmapHandle(kRetailWaterNormalBitmap));
}

uint32_t EnqueueWater(Renderer* r, IngameSession& sess, const WorldCullView& view, float timeSec)
{
    if (!sess.usa1Streamer.IsOpen())
        return 0u;
    sess.water.SetSeeThrough(sess.vehState.retail.flooded);
    sess.water.SetLight(sess.weatherOut.light.lightDir); // DLIGHT_DIR: the sun, at night the moon
    return sess.water.Enqueue(r, sess.terrain, view, timeSec,
                              sess.usa1Streamer.ResidentBitmapHandle(kRetailWaterFoamBitmap),
                              sess.usa1Streamer.ResidentBitmapHandle(kRetailWaterNormalBitmap), RetailSceneVariant());
}

void DrawScreenCover(Renderer* r, const Vec4f& colour)
{
    if (colour.w <= 0.0f)
        return;
    const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
    Vec2f p0 = {0.0f, 0.0f}, p1 = {static_cast<float>(kScreenW), static_cast<float>(kScreenH)};
    r->SetMaterial(SolidUiMaterial());
    r->DrawQuadRect(&p0, &p1, uv0, uv1, &colour, &colour, 0.05f, 0u);
}

// Black over the whole picture, `cover` 0..1.
void DrawBlackCover(Renderer* r, float cover)
{
    DrawScreenCover(r, {0.0f, 0.0f, 0.0f, std::min(1.0f, cover)});
}

// A load shorter than this stays black: the picture would only flash.
constexpr float kLoadingPictureAfter = 0.25f;
constexpr float kTitleFade = 0.3f; // the title into the menu

constexpr float kStatisticSeconds = 4.0f; // 0x009DBFB0

void DrawJumpScreen(IngameSession& sess)
{
    if (sess.startCover)
        sess.startScreen.DrawLoading(sess.loadingSec);
    else
    {
        const uint32_t at = sess.statisticAt + static_cast<uint32_t>(sess.loadingSec / kStatisticSeconds);
        sess.startScreen.DrawGenerating(sess.loadingSec,
                                        sess.statisticLines[sess.statisticOrder[at % kLoadingStatistics]].c_str());
    }
}

// While a jump stands behind the black screen it shows its loading screen; runs without a start screen stay black.
void DrawJumpCover(Renderer* r, IngameSession& sess)
{
    if (sess.jump.waited > 0u && !sess.jump.onSpot && sess.startScreen.loaded() && sess.loadingSec >= kLoadingPictureAfter)
        DrawJumpScreen(sess);
    else
        DrawBlackCover(r, sess.jump.cover);
}

MenuGameSources MenuSources(const IngameSession& sess)
{
    MenuGameSources src;
    src.career = &sess.careerCatalog;
    src.profile = &sess.profileSave;
    src.specs = &sess.vehSpecDb;
    src.texts = &sess.gameMenu.texts();
    src.events = &sess.playableEvents;
    src.careerCourses = &sess.emdCourses;
    src.challengeCourses = &sess.emdChallengeCourses;
    src.worldCourses = &sess.usa1Courses;
    src.playableOfSpec = &sess.playableOfSpec;
    if (sess.hasRaceCourse)
    {
        src.running = &sess.activeCourse;
        src.nextGate = sess.raceSession.nextGateIndex;
    }
    return src;
}

int32_t MinutesOfDay(const WeatherDaylightState& weather)
{
    return static_cast<int32_t>(weather.timeOfDayHours * 60.0f + 0.5f) % (24 * 60);
}

// The counters of the profile pages, once a step of driving.
void CountDrivingStats(IngameSession& sess, float driven)
{
    float y = 0.0f;
    Vec3f normal;
    bool onRoad = false;
    TerrainQueryCallback(sess.vehState.position.x, sess.vehState.position.z, &y, &normal, &onRoad, &sess.terrain);
    PlayerProfileSave& p = sess.profileSave;
    CountDriving(p.stats, driven, driven / kFixedDt, sess.selectedVehicle, sess.hasRaceCourse, onRoad);
    p.longestJumpMeters = std::max(p.longestJumpMeters, sess.stuntTracker.longestJumpMeters);
    p.maxAirTimeSec = std::max(p.maxAirTimeSec, sess.stuntTracker.maxAirTimeSec);
}

// The zones of the map as GenWorld_Z draws them (the regions bear the hubs' names).
void SetMapOutlines(const IngameSession& sess)
{
    const GenWorldInfo& gen = sess.terrain.genWorld;
    std::vector<std::pair<MapPoint, MapPoint>> edges;
    std::vector<MapPoint> outline;
    for (size_t r = 0u; r < gen.regions.size(); ++r)
    {
        const int32_t hub = WorldRegionHub(gen, static_cast<int>(r), sess.careerCatalog);
        if (hub < 0)
            continue;
        edges.clear();
        for (const uint32_t e : gen.regions[r].edges)
            if (e < gen.regionEdges.size() && gen.regionEdges[e][0] < gen.regionVertices.size() &&
                gen.regionEdges[e][1] < gen.regionVertices.size())
            {
                const Vec2f a = gen.regionVertices[gen.regionEdges[e][0]], b = gen.regionVertices[gen.regionEdges[e][1]];
                edges.push_back({{a.x, a.y}, {b.x, b.y}});
            }
        if (MapOutlineFromEdges(edges, &outline))
            MapSetZoneOutline(static_cast<uint32_t>(hub), outline);
    }
}

// The trucks and Mavericks of the open map stand where they drive: what is known at once, one new loop a frame.
void PlaceMapTrucks(IngameSession& sess)
{
    if (!sess.gameMenu.isOpen() || sess.gameMenu.screens().tab() != MenuTab::Map || !sess.hubTrafficPack.initialized ||
        !sess.terrain.ground || !sess.terrain.ground->World())
        return;
    const std::vector<HubTrafficZoneDef>& zones = sess.aiTrafficCatalog.trafficZones;
    bool maySearch = true;
    const std::vector<MapItem>& items = sess.gameMenu.screens().data().map.items;
    for (size_t i = 0u; i < items.size(); ++i)
    {
        if (items[i].placed || (items[i].kind != MapItemKind::Doppler && items[i].kind != MapItemKind::Maverick))
            continue;
        const bool maverick = items[i].kind == MapItemKind::Maverick;
        for (uint32_t z = 0u; z < zones.size(); ++z)
        {
            if ((zones[z].kind == HubSpecialVehicleKind::Maverick) != maverick ||
                SpecialVehicleNumber(zones, z) != items[i].number)
                continue;
            const retail_traffic::Zone area = {static_cast<float>(zones[z].minX), static_cast<float>(zones[z].minZ),
                                               static_cast<float>(zones[z].maxX), static_cast<float>(zones[z].maxZ)};
            const auto& roads = sess.terrain.ground->World()->roads;
            Vec2f at;
            if (sess.hubTrafficPack.traffic.ZonePlace(roads, area, z, &maySearch, &at))
                sess.gameMenu.screens().PlaceMapItem(i, {at.x, at.y});
            break;
        }
    }
}

// `meet` of a play script (pad_script.h): x, z and heading.
bool PlaceToMeet(IngameSession& sess, int zone, float put[3])
{
    const auto& zones = sess.aiTrafficCatalog.trafficZones;
    if (zone < 0 || static_cast<size_t>(zone) >= zones.size() || !sess.hasActiveHubTraffic || !sess.terrain.ground)
        return false;
    for (const HubTrafficVehicle& v : sess.hubTrafficPack.vehicles)
        if (v.active && v.sourceZoneIndex == zone)
        {
            put[0] = v.vehState.position.x + 30.0f * v.vehState.forward.x;
            put[1] = v.vehState.position.z + 30.0f * v.vehState.forward.z;
            put[2] = std::atan2(-v.vehState.forward.x, -v.vehState.forward.z);
            return true;
        }
    const HubTrafficZoneDef& z = zones[static_cast<size_t>(zone)];
    const retail_traffic::Zone area = {static_cast<float>(z.minX), static_cast<float>(z.minZ), static_cast<float>(z.maxX),
                                       static_cast<float>(z.maxZ)};
    bool search = true;
    Vec2f at;
    if (!sess.hubTrafficPack.traffic.ZonePlace(sess.terrain.ground->World()->roads, area, static_cast<uint32_t>(zone), &search, &at))
        return false;
    put[0] = at.x + 60.0f; // beside the road, looking at it
    put[1] = at.y;
    put[2] = -1.5707963f;
    return true;
}

// What the computer has the player chase in a test: the nearest car of a hunt, in free ride the nearest truck or Maverick.
const VehicleState* HuntPrey(const IngameSession& sess)
{
    const VehicleState* prey = nullptr;
    float nearest = 0.0f;
    const auto look = [&](const VehicleState& v) {
        const float far = std::hypot(v.position.x - sess.vehState.position.x, v.position.z - sess.vehState.position.z);
        if (!prey || far < nearest)
            prey = &v, nearest = far;
    };
    if (sess.hasRaceCourse)
    {
        for (uint32_t i = 0u; i < sess.aiRacePack.activeCount && sess.raceSession.ruleMode == ChallengeRuleMode::SeekAndDestroy; ++i)
            if (sess.aiRacePack.opponents[i].active)
                look(sess.aiRacePack.opponents[i].vehState);
    }
    else if (sess.hasActiveHubTraffic)
        for (const HubTrafficVehicle& v : sess.hubTrafficPack.vehicles)
            if (v.active && !v.captured && v.sourceZoneIndex >= 0)
                look(v.vehState);
    return prey;
}

// Chases it with gas, brake and wheel alone, along the way it has taken.
VehicleInput DriveHunt(IngameSession& sess, float dt)
{
    VehicleInput input;
    HuntDriver& d = *sess.huntDriver;
    const VehicleState* const prey = HuntPrey(sess);
    if (!prey)
        return input;
    const VehicleState& me = sess.vehState;
    const auto distance = [](const Vec3f& a, const Vec3f& b) { return std::hypot(a.x - b.x, a.z - b.z); };
    const float gap = distance(prey->position, me.position);
    d.seconds += dt;
    if (d.way.empty() || distance(d.way.back(), prey->position) > 200.0f) // another one
        d.way.clear(), d.speeds.clear();
    if (d.way.empty() || distance(d.way.back(), prey->position) > 8.0f)
        d.way.push_back(prey->position), d.speeds.push_back(prey->speedMps);
    size_t next = 0u; // from the nearest point of its way on, a little ahead
    for (size_t i = 1u; i < d.way.size(); ++i)
        if (distance(d.way[i], me.position) < distance(d.way[next], me.position))
            next = i;
    while (next < d.way.size() && distance(d.way[next], me.position) < 8.0f + 0.4f * std::fabs(me.speedMps))
        ++next;
    d.way.erase(d.way.begin(), d.way.begin() + static_cast<std::ptrdiff_t>(next));
    d.speeds.erase(d.speeds.begin(), d.speeds.begin() + static_cast<std::ptrdiff_t>(next));
    Vec3f aim = d.way.empty() || gap < 30.0f ? prey->position : d.way.front();
    if (gap < 30.0f)
        aim.x += 0.2f * prey->velocity.x, aim.z += 0.2f * prey->velocity.z;
    const float turn = std::remainder(std::atan2(aim.x - me.position.x, aim.z - me.position.z) - me.headingRad, 6.2831853f);
    input.steer = std::min(1.0f, std::max(-1.0f, 2.0f * turn));
    float wanted = std::min(std::fabs(turn) > 0.6f ? 12.0f : 100.0f, prey->speedMps + 3.0f + 0.4f * gap); // not past it
    for (size_t i = 0u; i < d.way.size() && gap > 30.0f; ++i) // a quarter faster than the prey, and braking in time for its slow places
    {
        const float there = std::max(8.0f, 1.25f * d.speeds[i]);
        wanted = std::min(wanted, std::sqrt(there * there + 10.0f * distance(d.way[i], me.position)));
    }
    input.throttle = me.speedMps < wanted ? 1.0f : 0.0f;
    input.brake = me.speedMps > wanted + 3.0f ? 0.6f : 0.0f;
    const float speed = std::fabs(me.speedMps);
    d.still = speed < 8.0f ? d.still + (speed < 2.0f ? 3.0f : 1.0f) * dt : 0.0f;
    if (d.still > 6.0f && gap > 30.0f) // against a tree or up a slope: the button that puts it back on its way
    {
        input = VehicleInput();
        input.resetToTrack = d.still < 6.5f;
        d.still = d.still < 7.5f ? d.still : 0.0f;
    }
    d.fastest = std::max(d.fastest, me.speedMps);
    d.preyFastest = std::max(d.preyFastest, prey->speedMps);
    d.preyWay += prey->speedMps * dt;
    if (sess.hasRaceCourse && sess.raceSession.dopplerTargetsCaught != d.caught)
    {
        d.caught = sess.raceSession.dopplerTargetsCaught;
        LOG("HUNT: %u of %u caught after %.1f s\n", static_cast<unsigned>(d.caught),
            static_cast<unsigned>(sess.raceSession.dopplerTargetTotal), static_cast<double>(d.seconds));
    }
    if (d.seconds >= d.told)
    {
        d.told += 5.0f;
        LOG("HUNT: %.0f s, %.0f m to go, prey %.0f km/h, player %.0f km/h\n", static_cast<double>(d.seconds), static_cast<double>(gap),
            static_cast<double>(prey->speedKmh), static_cast<double>(me.speedKmh));
    }
    return input;
}

// The end of a hunt that was driven, for the log.
void EndHunt(IngameSession& sess)
{
    if (const HuntDriver* d = sess.huntDriver.get(); d && d->seconds > 0.0f)
        LOG("HUNT: over after %.1f s, prey %.0f km/h on average, %.0f at most, player %.0f at most, %s\n", static_cast<double>(d->seconds),
            static_cast<double>(d->preyWay / d->seconds * 3.6f), static_cast<double>(d->preyFastest * 3.6f),
            static_cast<double>(d->fastest * 3.6f), HuntPrey(sess) ? "not caught" : "nothing left");
    sess.huntDriver.reset();
}

void CheckHoldings(IngameSession& sess, const MenuProfile& m);

MenuGameData MenuData(IngameSession& sess, MenuMode mode)
{
    SetMapOutlines(sess);
    MenuGameData data;
    const uint32_t hub = sess.activeEventIdx < sess.playableEvents.size()
        ? FindHubIndexByNameOrCrc(sess.careerCatalog, sess.playableEvents[sess.activeEventIdx].hubName) : 0u;
    BuildMenuGameData(MenuSources(sess), mode, hub, sess.selectedVehicle, &data);
    data.options.weather = data.appliedWeather = static_cast<int32_t>(sess.weatherState.targetPreset);
    data.options.daytime = data.appliedDaytime = MinutesOfDay(sess.weatherState);
    data.controls = sess.controls;
    LookForMusic();
    data.musicPacks = gMusicPacks.Any();
    if (PlaysFiles(static_cast<MusicChoice>(data.options.musicChoice)))
    {
        CountMyMusic();
        std::copy(std::begin(gMusicFiles), std::end(gMusicFiles), data.musicFiles);
    }
    data.language = sess.languageChoice;
    data.languageRead = sess.languageRead;
    data.languagesThere = sess.languagesThere;
    data.placingRace = sess.menuState.editor.freeRoamPlacement.active;
    data.placedCheckpoints = sess.menuState.editor.checkpointCount;
    data.map.hasPlayer = !sess.starting; // else the map opens on the zone of the camp
    data.map.player = {sess.vehState.position.x, sess.vehState.position.z};
    data.map.playerYaw = sess.vehState.headingRad;
    data.map.hasTarget = sess.menuState.gpsPinActive;
    data.map.target = {sess.menuState.gpsPinPos.x, sess.menuState.gpsPinPos.z};
    FillEditorRaces(sess.profileSave, &data.editor);
    if (!sess.starting) // else the terrain is still being read
        data.editor.roads = MakeTerrainEditorRoads(sess.terrain);
    CheckHoldings(sess, data.profile);
    return data;
}

// The menu opened while driving.
MenuMode PauseMenuMode(const IngameSession& sess)
{
    if (!sess.hasRaceCourse || sess.activeEventIdx >= sess.playableEvents.size())
        return MenuMode::FreeRide;
    return sess.playableEvents[sess.activeEventIdx].isChallenge ? MenuMode::ChallengeRace : MenuMode::CareerRace;
}

// What the pages after a race show and is known when it starts. Gathering it takes too long for the picture of the finish:
// it goes through the lists of the whole menu.
void MakeRaceResultBase(IngameSession& sess)
{
    RaceResultData& d = sess.raceResultBase;
    d = RaceResultData();
    const PlayableEvent& ev = sess.playableEvents[sess.activeEventIdx];
    const RaceRewardKind rewardKind = RewardKindOfEvent(ev);
    d.kind = rewardKind == RaceRewardKind::Career      ? RaceResultKind::Career
             : rewardKind == RaceRewardKind::Challenge ? RaceResultKind::Challenge
                                                       : RaceResultKind::Custom;
    const MenuGameData game = MenuData(sess, PauseMenuMode(sess));
    d.campName = game.campName;
    if (game.campNameTt >= 0 && sess.gameMenu.texts().Get(game.campNameTt))
        d.campName = sess.gameMenu.texts().Get(game.campNameTt);
    d.location = d.campName;
    d.raceName = ev.idName;
    // The race as the camp lists it: name, type, vehicle and the fuel of the three difficulties.
    for (const std::vector<MenuRace>* list : {&game.career, &game.challenges})
        for (const MenuRace& race : *list)
            if (race.event == static_cast<int32_t>(sess.activeEventIdx))
            {
                if (race.nameTt >= 0 && sess.gameMenu.texts().Get(race.nameTt))
                    d.raceName = sess.gameMenu.texts().Get(race.nameTt);
                d.typeTt = race.typeTt;
                d.vehicleTt = race.vehicleTt;
                d.entrants = race.entrants;
            }
    uint32_t fuel[3];
    RaceFuelOfEvent(sess.careerCatalog, ev, fuel);
    for (int i = 0; i < 3; ++i)
        d.fuel[i] = static_cast<int32_t>(fuel[i]);

    const auto picture = [&game](uint32_t vehicle) {
        for (const MenuVehicle& v : game.vehicles)
            if (v.id == static_cast<int32_t>(vehicle))
                return v.picture;
        return 0u;
    };
    sess.raceResultPictures.assign(1u, picture(sess.selectedVehicle));
    if (sess.aiRacePack.initialized)
        for (const auto& opponent : sess.aiRacePack.opponents)
            sess.raceResultPictures.push_back(picture(opponent.vehicleModelIdx));
}

// The pages for this end of the race. The rewards are those of `reward`, already in `profile`.
RaceResultData MakeRaceResult(const IngameSession& sess, const PlayerProfileSave& profile, bool won, const RaceRewardState reward[3])
{
    RaceResultData d = sess.raceResultBase;
    d.won = won;
    d.timeSec = sess.raceSession.finishTimeSec;
    d.fuelTotal = static_cast<int32_t>(profile.totalFuel);
    d.gps = sess.menuState.options.navigator3dEnabled;
    for (int i = 0; i < 3; ++i)
        d.reward[i] = reward[i];
    const auto picture = [&sess](size_t i) { return i < sess.raceResultPictures.size() ? sess.raceResultPictures[i] : 0u; };
    const RaceStandings& standings = sess.aiRacePack.standings;
    const uint32_t count = sess.aiRacePack.initialized ? standings.totalRacers : 0u;
    for (uint32_t i = 0u; i < count; ++i)
    {
        const RacerStandingEntry& e = standings.entries[i];
        RaceResultRow row;
        row.player = e.isPlayer;
        // The names of the race display.
        const char* name = e.isPlayer ? sess.riderName : sess.gameMenu.texts().Get(sess.raceNames[e.aiIndex]);
        row.name = name ? name : "";
        row.timeSec = e.isPlayer ? sess.raceSession.finishTimeSec : (e.finished ? e.finishTimeSec : 0.0f);
        row.picture = picture(e.isPlayer ? 0u : e.aiIndex + 1u);
        d.ranking.push_back(std::move(row));
    }
    if (d.ranking.empty())
        d.ranking.push_back({sess.riderName, sess.raceSession.finishTimeSec, true, picture(0u)});
    d.entrants = std::max<int32_t>(d.entrants, static_cast<int32_t>(d.ranking.size()));
    return d;
}

// What the race that is driven had paid before, for the reward page of a race that was lost.
void EarlierRewards(const IngameSession& sess, RaceRewardState rows[3])
{
    const PlayableEvent& ev = sess.playableEvents[sess.activeEventIdx];
    int tier = 0;
    if (RewardKindOfEvent(ev) == RaceRewardKind::Career)
        for (const CourseRecordSave& rec : sess.profileSave.records)
            if (rec.courseCrc == ev.nameCrc)
                tier = rec.careerStarsEarned;
    for (int i = 0; i < 3; ++i)
        rows[i] = tier >= 3 - i ? RaceRewardState::Earlier : RaceRewardState::NotWon;
}

// Books the end of a race in `profile`: medal, stars, fuel, and the vehicles that the win gives. `rows`: of the reward page.
RaceResultData SettleRace(const IngameSession& sess, PlayerProfileSave* profile, bool won, float timeSec, RaceRewardState rows[3],
                          uint32_t* rewardMicros)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    const PlayableEvent& ev = sess.playableEvents[sess.activeEventIdx];
    const RaceRewardKind kind = RewardKindOfEvent(ev);
    uint32_t fuel[3];
    RaceFuelOfEvent(sess.careerCatalog, ev, fuel);
    const uint32_t starsBefore = profile->totalStars;
    const RaceReward reward = RecordRaceResult(profile, ev, won, timeSec, sess.menuState.selectedDifficulty, fuel);
    // Legend, expert, rookie.
    for (int i = 0; i < 3; ++i)
        rows[i] = reward.tierBefore >= 3 - i ? RaceRewardState::Earlier
                  : reward.tierAfter >= 3 - i ? RaceRewardState::New
                                              : RaceRewardState::NotWon;
    *rewardMicros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    RaceResultData result = MakeRaceResult(sess, *profile, won, rows);
    if (kind != RaceRewardKind::None)
    {
        MenuGameSources sources = MenuSources(sess);
        sources.profile = profile;
        const RaceUnlockQuery query = {ev.nameCrc, starsBefore, won, reward.tierBefore == 0 && reward.tierAfter > 0,
                                       kind == RaceRewardKind::Career};
        std::vector<int32_t> bonus;
        ListRaceUnlocks(sources, query, &result, &bonus);
        for (int32_t spec : bonus)
            profile->SetVehicleOwned(static_cast<uint32_t>(sess.playableOfSpec[static_cast<size_t>(spec)]), true);
    }
    return result;
}

// While the race loads: the pages that a win or a loss would show now, read and ready for the finish.
void PrepareRaceResults(IngameSession& sess)
{
    if (!sess.gameMenu.ready())
        return;
    PrepareLateSave();
    const uint64_t start = platform::GetProcessTimeMicros();
    const int heap = mallinfo().uordblks;
    MakeRaceResultBase(sess);
    const std::unique_ptr<PlayerProfileSave> copy(new PlayerProfileSave(sess.profileSave));
    RaceRewardState rows[3] = {};
    uint32_t micros = 0u;
    std::vector<RaceResultData> results;
    EarlierRewards(sess, rows);
    results.push_back(MakeRaceResult(sess, sess.profileSave, false, rows));
    results.push_back(SettleRace(sess, copy.get(), true, 1.0f, rows, &micros));
    const uint64_t gathered = platform::GetProcessTimeMicros();
    const uint32_t loads = sess.gameMenu.resultsStats().loads;
    sess.gameMenu.PrepareResults(results);
    const MenuDraw::Stats& s = sess.gameMenu.resultsStats();
    LOG("RESULTS READY: %u pictures, %u of them read now, %u KiB of textures, heap %+d KiB; lists %u us, pages and pictures %u us\n",
        static_cast<unsigned>(s.materials), static_cast<unsigned>(s.loads - loads), static_cast<unsigned>(s.textureBytes / 1024u), (mallinfo().uordblks - heap) / 1024,
        static_cast<unsigned>(gathered - start), static_cast<unsigned>(platform::GetProcessTimeMicros() - gathered));
}

MenuStage::Context MenuStageContext(Renderer* r, IngameSession& sess, const Vec3f& eye)
{
    MenuStage::Context c;
    c.eye = eye;
    c.r = r;
    c.bank = &sess.categoryVehBank;
    c.pilots = &sess.pilotStreamer;
    c.env = &sess.sharedEnvCube;
    c.playerVehicle = sess.usePlayerVehSlot ? &sess.playerVehSlot : nullptr;
    c.playerOutfit = &sess.pilotOutfitPlayer;
    return c;
}

// The player's row of the ranking carries the profile name of the player; on the Vita that is the user name.
void ReadUserName(char* out, size_t cap)
{
    SceAppUtilInitParam init = {};
    SceAppUtilBootParam boot = {};
    sceAppUtilInit(&init, &boot); // an error means it is running already
    SceChar8 name[SCE_SYSTEM_PARAM_USERNAME_MAXSIZE + 1] = {};
    if (sceAppUtilSystemParamGetString(SCE_SYSTEM_PARAM_ID_USERNAME, name, sizeof(name) - 1u) >= 0 && name[0] != 0u)
        std::snprintf(out, cap, "%s", reinterpret_cast<const char*>(name));
}

// Which ttNN.pc is the console's language.
int32_t SystemLanguageFile()
{
    SceAppUtilInitParam init = {};
    SceAppUtilBootParam boot = {};
    sceAppUtilInit(&init, &boot); // an error means it is running already
    int value = 1;
    sceAppUtilSystemParamGetInt(SCE_SYSTEM_PARAM_ID_LANG, &value);
    return LanguageOfSystem(value);
}

// Checkpoints, time and ranking of a running race (race_display.h).
void DrawRaceDisplay(IngameSession& sess, float dt)
{
    const RaceSession& race = sess.raceSession;
    if (!sess.hasRaceCourse || (race.totalGates == 0u && race.dopplerTargetTotal == 0u))
        return;
    // In the countdown the pages are only built, not drawn.
    const bool countdown = race.phase == RacePhase::Countdown;
    // A new race draws the opponents their names, none of them twice (0x00620C20).
    constexpr int32_t kFirstName = 1500, kNames = 74;
    if (sess.raceNamesCourse != sess.activeCourse.nameCrc || race.elapsedRaceSec < sess.raceNamesElapsed)
    {
        sess.raceNamesCourse = sess.activeCourse.nameCrc;
        int32_t pool[kNames];
        for (int32_t i = 0; i < kNames; ++i)
            pool[i] = kFirstName + i;
        uint32_t seed = static_cast<uint32_t>(platform::GetProcessTimeMicros());
        for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
        {
            seed = seed * 1103515245u + 12345u;
            std::swap(pool[i], pool[i + (seed >> 8) % (kNames - i)]);
            sess.raceNames[i] = pool[i];
        }
        LOG("RACE DISPLAY: scenario %u, page %s\n", static_cast<unsigned>(sess.activeCourse.raceScenario),
            RaceInfoPageName(RaceInfoPageFor(sess.activeCourse.raceScenario)));
    }
    const bool restarted = race.elapsedRaceSec < sess.raceNamesElapsed || sess.raceShown.page != RaceInfoPageFor(sess.activeCourse.raceScenario);
    sess.raceNamesElapsed = race.elapsedRaceSec;

    const AiRacePack& pack = sess.aiRacePack;
    const RaceStandings& standings = pack.standings;
    const GameOptionsState& options = sess.menuState.options;
    RaceDisplayValues& v = sess.raceShown;
    // Distances and ranking are measured four times a second: walking the course for every racer is the dear part.
    sess.raceMeasureClock -= dt;
    const bool measure = restarted || sess.raceMeasureClock <= 0.0f;
    v.page = RaceInfoPageFor(sess.activeCourse.raceScenario);
    v.info = options.raceInfo;
    v.miles = options.useMph;
    const uint32_t racers = pack.initialized ? standings.totalRacers : 1u;
    switch (v.page)
    {
    case RaceInfoPage::Circuit:
        v.top = race.currentLap;
        v.topTotal = race.totalLaps;
        break;
    case RaceInfoPage::CatchIA:
        v.top = race.dopplerTargetsCaught;
        v.topTotal = race.dopplerTargetTotal;
        break;
    default:
        v.top = race.checkpointsCleared;
        v.topTotal = race.totalGates * race.totalLaps;
        break;
    }
    v.bottom = race.knockOutAliveCount > 0u ? race.knockOutAliveCount - 1u : 0u;
    v.bottomTotal = racers > 0u ? racers - 1u : 0u;
    v.seconds = race.hasCountdownTimer ? race.remainingTimeSec
                                       : (race.phase == RacePhase::Finished ? race.finishTimeSec : race.elapsedRaceSec);
    v.lowTime = race.hasCountdownTimer && race.remainingTimeSec < 5.0f;

    v.ranking = options.rankingInfo && pack.initialized && racers > 1u;
    if (measure)
    {
        sess.raceMeasureClock = 0.25f;
        const uint64_t start = platform::GetProcessTimeMicros();
        float own = 0.0f, others[kMaxAiOpponents] = {};
        MeasureRaceDistances(pack, sess.activeCourse, sess.vehState.position, race, &own, pack.initialized ? others : nullptr);
        v.metres = own;
        for (RaceRankingRow& row : v.rows)
            row = RaceRankingRow();
        if (v.ranking)
        {
            float metres[kMaxAiOpponents + 1u] = {};
            for (uint32_t i = 0u; i < racers && i <= kMaxAiOpponents; ++i)
                metres[i] = standings.entries[i].isPlayer ? own : others[standings.entries[i].aiIndex];
            SelectRaceRankingRows(standings.playerRank, metres, racers, v.rows);
            for (int i = 0; i < 4; ++i)
                if (v.rows[i].rank != 0u)
                {
                    const RacerStandingEntry& e = standings.entries[v.rows[i].rank - 1u];
                    const char* name = e.isPlayer ? sess.riderName : sess.gameMenu.texts().Get(sess.raceNames[e.aiIndex]);
                    v.names[i] = name ? name : "";
                }
        }
        sess.raceValuesMicros = std::max(sess.raceValuesMicros, static_cast<uint32_t>(platform::GetProcessTimeMicros() - start));
    }
    if (countdown)
    {
        sess.raceDisplay.Prepare(v);
        sess.raceFirstPicture = true;
        sess.raceDisplayMaxMicros = std::max(sess.raceDisplayMaxMicros, static_cast<float>(sess.raceDisplay.cost().micros));
        return;
    }
    sess.raceDisplay.Draw(v, dt);
    const RaceDisplay::Cost& cost = sess.raceDisplay.cost();
    if (sess.raceFirstPicture)
    {
        sess.raceFirstPicture = false;
        LOG("RACE DISPLAY: first picture us=%u built=%u, countdown max_us=%.0f measure_max_us=%u\n",
            static_cast<unsigned>(cost.micros), static_cast<unsigned>(cost.rebuilt),
            static_cast<double>(sess.raceDisplayMaxMicros), static_cast<unsigned>(sess.raceValuesMicros));
        sess.raceDisplayMaxMicros = 0.0f;
    }
    sess.raceDisplayMaxMicros = std::max(sess.raceDisplayMaxMicros, static_cast<float>(cost.micros));
    // Off unless asked for: in a test run every log line is written to the card at once (11 to 43 ms on the console).
    static tune::Tunable raceLog("racelog", 0);
    if (++sess.raceDisplayFrames % 150u == 0u && raceLog.get() > 0)
    {
        static uint32_t lastLogUs = 0u; // what writing this line cost the last time
        const uint64_t began = platform::GetProcessTimeMicros();
        LOG("RACE DISPLAY: quads=%u draws=%u rebuilt=%u us=%u max_us=%.0f measure_max_us=%u last_log_us=%u\n",
            static_cast<unsigned>(cost.quads), static_cast<unsigned>(cost.draws), static_cast<unsigned>(cost.rebuilt),
            static_cast<unsigned>(cost.micros), static_cast<double>(sess.raceDisplayMaxMicros),
            static_cast<unsigned>(sess.raceValuesMicros), static_cast<unsigned>(lastLogUs));
        lastLogUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - began);
        sess.raceDisplayMaxMicros = 0.0f;
        sess.raceValuesMicros = 0u;
    }
}

bool TutorialShowing(const IngameSession& sess)
{
    return sess.tutorials.open() && !sess.rtcPlayer.active && sess.jump.cover <= 0.0f && !sess.gameMenu.resultsOpen();
}

void DrawTutorial(Renderer* r, IngameSession& sess)
{
    if (TutorialShowing(sess))
        sess.tutorialPopup.Draw(sess.tutorials, &sess.gameMenu.script(), &GameMenu::TextOf, sess.gameMenu.textUser(), r,
                                &sess.sharedCatalog, sess.fontSmall, sess.fontLarge, SolidUiMaterial());
}

CareerDifficulty DifficultyOf(const MenuEvent& start) { return static_cast<CareerDifficulty>(2 - std::min(std::max(start.extra, 0), 2)); }

// The first race: the two pop-ups about it come over the page it was chosen on, and it starts when they are read. True while it waits.
bool RaceWaitsForTutorials(IngameSession& sess, const MenuEvent& start)
{
    sess.tutorials.Request(Tutorial::BackOnTrack, sess.profileSave.tutorialsSeen);
    sess.tutorials.Request(Tutorial::SmartGps, sess.profileSave.tutorialsSeen);
    if (!sess.tutorials.open())
        return false;
    if (start.kind == MenuEventKind::StartCareer) // the world may come before they are read, and then only the race is asked for
        sess.menuState.selectedDifficulty = DifficultyOf(start);
    sess.tutorialStart = start;
    return true;
}

void DrawMenuLayer(Renderer* r, IngameSession& sess, const ChaseCameraState& cam, float menuTimeSec, float dt)
{
    if (sess.gameMenu.isOpen())
    {
        const MenuStage::Context c = MenuStageContext(r, sess, cam.eye);
        sess.gameMenu.StepStage(c, dt);
        sess.gameMenu.Draw(c);
        // The garage preview sets its own camera. It must not stay: with directbb=1 the next picture of the world came out
        // seen with it.
        r->SetProjectionMatrix(cam.projMatrix);
        r->SetViewMatrix(cam.cameraWorldMatrix);
        const MenuDraw::Stats& stats = sess.gameMenu.drawStats();
        if (stats.quads > 20u)
            sess.menuTabsRenderedMask |= 1u << static_cast<uint32_t>(sess.gameMenu.screens().tab());
        sess.menuMissing = std::max(sess.menuMissing, static_cast<uint32_t>(stats.missing));
        sess.menuStageDraws = std::max(sess.menuStageDraws, sess.gameMenu.cost().stageDraws);
        return;
    }
    sess.menuState.animTimeSec = menuTimeSec;
    const EngineMaterial* splashMat = sess.matSplash
        ? sess.matSplash->asEngineMaterial()
        : (sess.matMenuCard ? sess.matMenuCard->asEngineMaterial() : nullptr);
    const HudVehicleMenuInfo vehInfo = BuildHudVehicleMenuInfo(sess, sess.selectedVehicle);
    DrawFullMenuOverlay2D(r, sess.fontSmall, sess.fontLarge, SolidUiMaterial(), splashMat,
                          sess.menuState, sess.careerCatalog, sess.playableEvents, sess.profileSave,
                          GetSelectableVehicleCount(sess),
                          sess.vehArchiveName.c_str(),
                          WeatherPresetName(sess.weatherState.targetPreset),
                          sess.weatherOut.clockString,
                          &vehInfo,
                          sess.uiAtlas.loaded ? &sess.uiAtlas : nullptr,
                          sess.trText.Empty() ? nullptr : &sess.trText);
}

void PlayMenuCue(IngameSession& sess, MenuSoundCue cue)
{
    static constexpr MenuSound kSound[] = {MenuSound::Count, MenuSound::Confirm, MenuSound::Back, MenuSound::NavigationOptions,
                                           MenuSound::MoveForward, MenuSound::MoveBackward, MenuSound::Invalid,
                                           MenuSound::PopupOpen, MenuSound::PopupClosed, MenuSound::Start};
    if (cue != MenuSoundCue::None)
        sess.gameSounds.PlayMenuSound(kSound[static_cast<size_t>(cue)]);
}

// Brightness of the display options: a factor on the exposure and its limits (0x0077A3B0).
WeatherPostFxParams WithBrightness(const IngameSession& sess, WeatherPostFxParams p)
{
    p.screenLum *= sess.menuState.options.brightness;
    p.toneMapping.z *= sess.menuState.options.brightness;
    p.toneMapping.w *= sess.menuState.options.brightness;
    p.directExposure *= sess.menuState.options.brightness; // directbb=1
    return p;
}

// 1: the title comes first and the world loads behind it. 0: everything is loaded before the first picture.
tune::Tunable gFastStart("faststart", 1);

// Where the time of the start goes: the milliseconds each step took, collected and written as one line once the first
// picture is on the screen, to the log and to data/fuelgx/boot.txt (a normal start has no log file on the card).
// "(n KiB)": what the metered archive readers took from the card in that step.
static char g_bootLine[1800];
static int g_bootAt = 0;
static uint64_t g_bootLast = 0u;

// The same, step by step, for a start that never gets that far (hung or killed while loading): data/fuelgx/boot_steps.txt
// grows with every step, the run before is kept as boot_steps_prev.txt. A thread of its own writes it (opening a file on
// the card takes 10 - 45 ms), and until the first picture of the world it adds a line every 2 s: whether the title or
// loading picture still moves and who holds the turn (load_turn.h). Nothing where the folder does not exist.
static char g_steps[6000];
static std::atomic<uint32_t> g_stepsLen{0u};
static std::atomic<bool> g_stepsDone{false};
static std::atomic_flag g_stepsLock = ATOMIC_FLAG_INIT;

static void BootStep(const char* format, ...)
{
    char line[160];
    va_list args;
    va_start(args, format);
    const int n = std::min(vsnprintf(line, sizeof(line), format, args), static_cast<int>(sizeof(line)) - 1);
    va_end(args);
    while (g_stepsLock.test_and_set(std::memory_order_acquire))
        sceKernelDelayThread(100);
    const uint32_t at = g_stepsLen.load();
    if (n > 0 && at + static_cast<uint32_t>(n) <= sizeof(g_steps))
    {
        std::memcpy(g_steps + at, line, static_cast<size_t>(n));
        g_stepsLen.store(at + static_cast<uint32_t>(n));
    }
    g_stepsLock.clear(std::memory_order_release);
}

static int BootStepWriter(SceSize, void*)
{
    static const char* const kFile = "ux0:data/fuelgx/boot_steps.txt";
    static const char* const kPrev = "ux0:data/fuelgx/boot_steps_prev.txt";
    sceIoRemove(kPrev);
    sceIoRename(kFile, kPrev);
    uint32_t written = 0u;
    uint64_t beat = platform::GetProcessTimeMicros();
    for (;;)
    {
        const bool done = g_stepsDone.load();
        const uint32_t len = g_stepsLen.load();
        if (len > written)
        {
            const SceUID fd = sceIoOpen(kFile, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
            if (fd < 0)
                break;
            sceIoWrite(fd, g_steps + written, len - written);
            sceIoClose(fd);
            written = len;
        }
        if (done && written == g_stepsLen.load())
            break;
        sceKernelDelayThread(100000);
        const uint64_t now = platform::GetProcessTimeMicros();
        if (now - beat >= 2000000u)
        {
            beat = now;
            const load_turn::Stats st = load_turn::GetStats(); // read without the turn: numbers for a person to look at
            const load_turn::TurnNow turn = load_turn::Peek();
            BootStep("beat %u ms: pictures=%u loader turns=%u ticket %u/%u %s %s\n", static_cast<unsigned>(now / 1000u),
                     static_cast<unsigned>(st.pictures), static_cast<unsigned>(st.loaderHolds),
                     static_cast<unsigned>(turn.serving), static_cast<unsigned>(turn.next),
                     turn.held ? (turn.loader ? "loader has it:" : "picture has it:") : "free", turn.held ? turn.what : "");
        }
    }
    return sceKernelExitDeleteThread(0);
}

static void StartBootSteps()
{
    const SceUID id = sceKernelCreateThread("fuelgx_bootsteps", BootStepWriter, 0x10000100, 16 * 1024, 0,
                                            SCE_KERNEL_CPU_MASK_USER_ALL, nullptr);
    if (id >= 0)
        sceKernelStartThread(id, 0, nullptr);
}

// The same for a jump, one line at its end (LogJumpAndFlight).
static JumpParts g_jumpParts;
static void JumpMark(const char* what)
{
    if (g_jumpParts.Runs() && !load_turn::IsBeside())
        g_jumpParts.Mark(what, platform::GetProcessTimeMicros(), static_cast<uint32_t>(mallinfo().uordblks) / 1024u);
}

static void BootMark(const char* what)
{
    JumpMark(what);
    if (g_bootAt < 0 || load_turn::IsBeside()) // the line is that of the first loader
        return;
    static uint32_t kib = 0u;
    const uint64_t now = platform::GetProcessTimeMicros();
    const uint32_t k = io_meter::kib.load();
    const int left = static_cast<int>(sizeof(g_bootLine)) - g_bootAt;
    const int n = snprintf(g_bootLine + g_bootAt, static_cast<size_t>(left), " %s=%u", what,
                           static_cast<unsigned>((now - g_bootLast) / 1000u));
    g_bootAt += std::min(n, left - 1);
    BootStep("%s %u ms at %u ms\n", what, static_cast<unsigned>((now - g_bootLast) / 1000u),
             static_cast<unsigned>(now / 1000u));
    if (k != kib)
    {
        const int rest = static_cast<int>(sizeof(g_bootLine)) - g_bootAt;
        g_bootAt += std::min(snprintf(g_bootLine + g_bootAt, static_cast<size_t>(rest), "(%u KiB)",
                                      static_cast<unsigned>(k - kib)),
                             rest - 1);
    }
    g_bootLast = now, kib = k;
}

// What the player sees meanwhile (start_screen.h), from the thread that shows it: the time since the start of the program
// and what was read until then.
static char g_screenLine[300];
static int g_screenAt = 0;

static void ScreenMark(const char* what)
{
    const int left = static_cast<int>(sizeof(g_screenLine)) - g_screenAt;
    const int n = snprintf(g_screenLine + g_screenAt, static_cast<size_t>(left), " %s=%u(%u KiB)", what,
                           static_cast<unsigned>(platform::GetProcessTimeMicros() / 1000u),
                           static_cast<unsigned>(io_meter::kib.load()));
    g_screenAt += std::min(n, left - 1);
    BootStep("screen %s at %u ms\n", what, static_cast<unsigned>(platform::GetProcessTimeMicros() / 1000u));
}

static void BootDone(const char* what)
{
    if (g_bootAt < 0)
        return;
    BootMark(what);
    BootStep("done\n");
    g_stepsDone.store(true);
    char line[2300];
    int n = std::min(snprintf(line, sizeof(line), "boot %u ms:%s\n", static_cast<unsigned>(g_bootLast / 1000u), g_bootLine),
                     static_cast<int>(sizeof(line)) - 1);
    g_bootAt = -1;
    LOG("%s", line);
    if (g_screenAt > 0)
    {
        const load_turn::Stats st = load_turn::GetStats();
        const int m = std::min(snprintf(line + n, sizeof(line) - static_cast<size_t>(n),
                                        "screen at ms:%s; pictures=%u longest=%u us, longest wait=%u us, longest turn of the loader=%u us (%s)\n",
                                        g_screenLine, static_cast<unsigned>(st.pictures), static_cast<unsigned>(st.pictureLongestMicros),
                                        static_cast<unsigned>(st.pictureLongestWaitMicros),
                                        static_cast<unsigned>(st.loaderLongestMicros), st.loaderLongestWhat),
                               static_cast<int>(sizeof(line)) - n - 1);
        LOG("%s", line + n);
        n += m;
    }
    const SceUID fd = sceIoOpen("ux0:data/fuelgx/boot.txt", SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd >= 0) // only where the folder exists
    {
        sceIoWrite(fd, line, static_cast<SceSize>(n));
        sceIoClose(fd);
    }
}

ChaseCameraState MenuCamera(const IngameSession& sess)
{
    // The camera of the camp as the original shows it: still, 85 degrees (4:3), up to the horizon.
    ChaseCameraState menuCam = {};
    menuCam.retail = sess.chaseCam.retail; // Keeps the view the player drives with
    menuCam.retail.snap = true;
    menuCam.initialized = true;
    menuCam.aspect = static_cast<float>(kScreenW) / static_cast<float>(kScreenH);
    menuCam.fovDeg = RetailVerticalFovDeg(85.0f);
    menuCam.nearZ = 1.0f;
    menuCam.farZ = 50000.0f;
    menuCam.eye = sess.chaseCam.eye;
    menuCam.target = sess.chaseCam.target;
    if (sess.activeEventIdx < sess.playableEvents.size())
    {
        const uint32_t wantHubCrc = ConstZounaNameId(sess.playableEvents[sess.activeEventIdx].hubName.c_str());
        for (const Usa1HubCampSpawn& camp : sess.hubCampSpawns)
            if (camp.hubNameCrc == wantHubCrc && camp.hasCamera)
            {
                menuCam.eye = camp.cameraPos;
                menuCam.target = camp.cameraTarget;
            }
    }
    RebuildChaseCameraMatrices(&menuCam);
    return menuCam;
}

// A picture without the world: only what `draw` puts on it. Needs nothing of the session, which may still be loading.
void DrawFlatFrame(Renderer* r, RendererZBase* rz, float dt, const std::function<void()>& draw)
{
    r->Virtual5();
    ChaseCameraState camera = {};
    camera.initialized = true;
    camera.aspect = static_cast<float>(kScreenW) / static_cast<float>(kScreenH);
    camera.fovDeg = 60.0f;
    camera.nearZ = 1.0f;
    camera.farZ = 1000.0f;
    camera.target = {0.0f, 0.0f, 1.0f};
    RebuildChaseCameraMatrices(&camera);
    ViewportRecord record = {};
    PopulateViewportForRenderer(camera, kScreenW, kScreenH, &rz->ZState().viewports[0], &record);
    SetViewportRecord(0, record);
    r->SetupViewport(0, dt);
    ConfigureWeatherPostFx(r, ComputeWeatherPostFxParams(WeatherFrameOutput(), 0.0f, dt, true, false, false, false), kNoTextureSlot);
    r->SetProjectionMatrix(camera.projMatrix);
    r->SetViewMatrix(camera.cameraWorldMatrix);
    r->Clear(0, 0, kScreenW, kScreenH, &kBlack, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
    gs::SetShadowMapEnabled(false);
    draw();
    r->RenderAndPresent(dt);
}

// 0: no films. 1: a player's game plays them. 2: a scripted normal start too. 3: as 2, and all of them in a row first.
tune::Tunable gFilms("films", static_cast<int>(FilmMode::Player));
tune::Tunable gFilmPress("filmpress", 0); // for scripted starts: a button after so many milliseconds of every film
bool gFilmsTooSlow = false; // seen in this launch: no more of them

bool FilmThere(const std::string& name) { return !gFilmsTooSlow && VitaFileExists(FilmFile(name).c_str()); }

// Shows a film until it ends or is skipped; the game waits. The music is quiet and begins anew afterwards.
// `withSoundOnly`: a film that can come later rather does that than play without its sound.
FilmStart PlayFilm(Renderer* r, RendererZBase* rz, IngameSession& sess, const std::string& name, bool withSoundOnly, bool scripted)
{
    if (!FilmThere(name))
    {
        LOG("film %s: %s, skipped\n", name.c_str(), gFilmsTooSlow ? "the console was too slow for one before" : "not there");
        return FilmStart::Never;
    }
    // The film is music to the original: its loudness is that of the option
    FilmPlayer film;
    const FilmStart start = film.Open(FilmFile(name).c_str(), static_cast<float>(sess.menuState.options.musicVolumePct) / 100.0f,
                                      FilmAudioTrack(name, sess.languageRead), withSoundOnly);
    if (start != FilmStart::Plays)
        return start;
    sess.musicPlayer.Stop(0.0f);
    sess.musicMix.Close(&sess.proceduralMusic, &sess.myMusic);
    FilmSkip skip;
    platform::PadState pad;
    uint64_t last = platform::GetProcessTimeMicros();
    while (film.Step() && !skip.Over())
    {
        const uint64_t now = platform::GetProcessTimeMicros();
        const float dt = std::min(static_cast<float>(now - last) * 1e-6f, 0.1f);
        last = now;
        platform::PollPadState(&pad);
        const float at = film.Seconds();
        skip.Step(at, scripted ? gFilmPress.get() > 0 && at * 1000.0f > static_cast<float>(gFilmPress.get()) : pad.held != 0u);
        DrawFlatFrame(r, rz, dt, [&] { film.Draw(r, SolidUiMaterial(), skip.Light()); });
    }
    LOG("FILM %s: %s at %.1f s\n", name.c_str(), skip.Skipped() ? "skipped" : "ended", static_cast<double>(film.Seconds()));
    gFilmsTooSlow = gFilmsTooSlow || film.TooSlow();
    DrawFlatFrame(r, rz, kFixedDt, [] {}); // its last frame leaves the screen
    film.Close();
    sess.musicMix.NewPiece();
    sess.music.Restart(&sess.musicPlayer);
    return FilmStart::Plays;
}

// Before the camp of `hub` is visited: the first time it owes the film of its zone, if the file is there. A new game begins
// with its first zone marked as visited, but the film is still due.
void OweZoneFilm(IngameSession& sess, uint32_t hub, bool newGame = false)
{
    if (sess.playFilm && hub < sess.careerCatalog.hubs.size() && (newGame || !sess.profileSave.IsHubVisited(hub)) &&
        FilmThere(ZoneFilm(sess.careerCatalog.hubs[hub].name)))
        sess.owedFilms.Owe(hub);
}

// Memory check: whatever lies in the folder, one after the other.
void PlayAllFilms(IngameSession& sess)
{
    std::vector<std::string> films;
    if (const SceUID dir = sceIoDopen(kFilmFolder); dir >= 0)
    {
        for (SceIoDirent e = {}; sceIoDread(dir, &e) > 0; e = SceIoDirent())
        {
            const std::string name = e.d_name;
            if (name.size() > 4u && strcasecmp(name.c_str() + name.size() - 4u, ".bik") == 0 && strcasecmp(name.c_str(), "Intro_PS3.bik") != 0)
                films.push_back(name.substr(0u, name.size() - 4u));
        }
        sceIoDclose(dir);
    }
    for (const std::string& film : films)
        sess.playFilm(film, false);
}

tune::Tunable gStartSlow("startslow", 0); // for tests: seconds the start waits before it loads the world, as long as on the console

// Console test (docs/CONSOLE_TESTING.md, "Films"): how fast the .bik films decode, with one, two and three threads.
tune::Tunable gFilmSpeed("filmspeed", 0); // so many pictures of each film

void MeasureFilms()
{
#ifdef FUELGX_HAVE_FFMPEG
    for (const char* film : {kIntroFilm, "YellowStone", kTitleFilm})
        for (int workers = 3; workers >= 1; --workers)
            MeasureBinkFilm(FilmFile(film).c_str(), workers, gFilmSpeed.get());
#endif
}

// Whether this picture queues its world, takes it for the menus, or shows the one taken (menu_still.h). The world of a
// ride stands under every page of its menu; in a camp it lives on except where a vehicle or the driver is shown.
static WorldStill StepMenuStill(IngameSession& sess, const ChaseCameraState& cam)
{
    static MenuStillGate gate;
    const MenuScreens& menu = sess.gameMenu.screens();
    const bool wanted = sess.gameMenu.isOpen() && !sess.gameMenu.resultsOpen() && !sess.rtcPlayer.active &&
                        !sess.jump.go && sess.jump.cover <= 0.0f && sess.startBackdrop <= 0.0f && MenuStillAllowed() &&
                        (menu.data().mode != MenuMode::Camp || menu.showsVehicle() || menu.showsDriver());
    MenuStillKey key;
    if (wanted)
    {
        key.Add(cam.cameraWorldMatrix);
        key.Add(cam.projMatrix);
        key.Add(sess.vehState.position);
        key.Add(sess.vehState.forward);
        key.Add(sess.activeEventIdx);
        key.Add(sess.selectedVehicle);
        const uint32_t vehicle = std::min(sess.selectedVehicle, 127u);
        key.Add(sess.profileSave.vehicleLivery[vehicle]);
        key.Add(sess.profileSave.vehiclePaint[vehicle]);
        key.Add(sess.profileSave.driverOutfit);
        key.Add(sess.profileSave.driverLivery);
        const GameOptionsState& options = sess.menuState.options;
        key.Add(options.brightness);
        key.Add(options.navigatorShown);
        key.Add(options.navigator3dEnabled);
        key.Add(options.hdrBloomEnabled);
        key.Add(gQualityPreset.get());
        key.Step(sess.weatherState.timeOfDayHours);
        key.Step(sess.weatherOut.wetness);
        const auto& light = sess.weatherOut.light;
        for (const auto& c : {light.sunColor, light.ambient, light.skyColor})
        {
            key.Step(c.x);
            key.Step(c.y);
            key.Step(c.z);
        }
    }
    const bool whole = sess.ground.Stats().missingTiles + sess.vegetation.Stats().missingTiles == 0u;
    return gate.Step(wanted, key.value(), whole, WorldStillHeld());
}

void DrawMenuFrame(Renderer* r, RendererZBase* rz, IngameSession& sess, float menuTimeSec, float dt)
{
    FinishSubmit();
    r->Virtual5();
    SetDefaultBitmap(DefaultRadiosityBitmap());
    SetDefaultMaterial(SolidUiMaterial());

    const ChaseCameraState menuCam = MenuCamera(sess);

    EvaluateSessionWeather(sess, menuCam.eye);
    UpdateSkyCube(r, sess.weatherOut.light, menuCam.eye, menuCam.target.y);

    ViewportRecord vpRec = {};
    PopulateViewportForRenderer(menuCam, kScreenW, kScreenH, &rz->ZState().viewports[0], &vpRec);
    SetViewportRecord(0, vpRec);
    r->SetupViewport(0, dt);
    ConfigureWeatherPostFx(r, WithBrightness(sess, ComputeWeatherPostFxParams(sess.weatherOut, 0.0f, dt, true, sess.postFxEnabled, sess.postFxEnabled, true)),
                           sess.vignetteSlot);
    r->SetProjectionMatrix(menuCam.projMatrix);
    r->SetViewMatrix(menuCam.cameraWorldMatrix);
    const WorldCullView menuCull = MakeWorldCullView(menuCam.cameraWorldMatrix, menuCam.projMatrix,
                                                     static_cast<float>(kScreenH));

    r->Clear(0, 0, kScreenW, kScreenH, &kBlack, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
    gs::SetShadowMapEnabled(false);
    const WorldStill still = StepMenuStill(sess, menuCam);
    SetWorldStill(still);
    if (still == WorldStill::Show)
    {
        DrawMenuLayer(r, sess, menuCam, menuTimeSec, dt);
        DrawTutorial(r, sess);
        DrawJumpCover(r, sess);
        r->RenderAndPresent(dt);
        return;
    }

    // 1. Atmospheric Sky/Cloud/Sun Dome + live 3D desert/camp stage (avoiding MENU.DPC's flat WhiteTexture cyclorama).
    if (sess.skyDomePack.built)
    {
        sess.menuWorldPack.hasSkybox = false;
        sess.ingameWorldPack.hasSkybox = false;
        EnqueueSkyDome(r, &sess.skyDomePack, sess.weatherOut.light, menuCam.cameraWorldMatrix, menuCam.projMatrix);
    }
    UploadRetailLight(r, sess.weatherOut.light);
    if (sess.ground.Ready())
    {
        QueueItem& qTerr = CurrentQueueItem();
        qTerr.setKind(1u);
        qTerr.setSort(1u, 0u, 0u);
        qTerr.setVariant(RetailSceneVariant());
        qTerr.setFeatureMaskOr(0u);
        qTerr.setFeatureMaskAnd(0xFFFFu);
        qTerr.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
        qTerr.setDepthKey(25.0f);
        qTerr.setTargetDescriptor(0u);
        UploadRetailLight(r, CurrentRetailLight());
        sess.vegetation.Update(menuCam.eye, menuTimeSec);
        sess.ground.Update(menuCam.eye);
        sess.ground.EnqueueMain(menuCull);
        sess.vegetation.EnqueueMain(menuCull);
        const uint32_t menuWater = EnqueueWater(r, sess, menuCull, menuTimeSec);
        if (menuWater > sess.peakWaterDraws)
            sess.peakWaterDraws = menuWater;
        UploadRetailLight(r, sess.weatherOut.light);
        if (sess.usa1DrawOverlay && sess.usa1Streamer.IsOpen())
        {
            sess.usa1Streamer.SetLightingState(sess.weatherOut.lighting);
            sess.usa1Streamer.EnqueueStreamedWorldDraws(r, menuCull, 2000.0f, nullptr);
            if (sess.usa1Streamer.telemetry().backfilledSubArchiveTextures > sess.peakSubArchiveTextures)
                sess.peakSubArchiveTextures = sess.usa1Streamer.telemetry().backfilledSubArchiveTextures;
            UploadRetailLight(r, sess.weatherOut.light);
        }
        else if (sess.hasIngameWorld)
        {
            sess.ingameWorldPack.lighting = sess.weatherOut.lighting;
            EnqueueWorldDraws(r, sess.ingameWorldPack, menuCull, 2000.0f, nullptr);
            UploadRetailLight(r, sess.weatherOut.light);
        }
    }
    else if (sess.hasMenuWorld)
    {
        sess.menuWorldPack.lighting = sess.weatherOut.lighting;
        EnqueueWorldDraws(r, sess.menuWorldPack, menuCull, 1500.0f, nullptr);
        UploadRetailLight(r, sess.weatherOut.light);
    }

    if (sess.startBackdrop > 0.0f && sess.startScreen.loaded())
    {
        // The menu was open before the world was there: the picture behind it gives way to the world
        sess.startScreen.DrawBackdrop(std::min(1.0f, sess.startBackdrop));
        if (sess.ground.Stats().missingTiles + sess.vegetation.Stats().missingTiles == 0u)
            sess.startBackdrop -= dt / 0.5f;
    }
    DrawMenuLayer(r, sess, menuCam, menuTimeSec, dt);
    DrawTutorial(r, sess);
    DrawJumpCover(r, sess);
    r->RenderAndPresent(dt);
    BootDone("menu_picture");
}

struct IngameFrameStats
{
    WorldDrawStats worldStats;
    uint32_t vehicleSubmeshes = 0;
    uint32_t pilotsDrawn = 0;
    uint32_t pilotSubmeshes = 0;
    uint32_t aiVehiclesDrawn = 0;
    uint32_t aiSubmeshes = 0;
    uint32_t vehicleParticlesDrawn = 0;
    uint32_t helicoDraws = 0;
    uint32_t nav3dChevronsDrawn = 0;
    uint32_t streamedWorldDraws = 0;
    uint32_t weatherParticlesDrawn = 0;
    uint32_t shadowCasterDraws = 0;
    uint32_t headlightDraws = 0;
    uint32_t skidDecalDraws = 0;
    uint32_t screenFxDraws = 0;
    uint32_t disasterDraws = 0;
    uint32_t liveryWrecksDrawn = 0;
};

// Finds an unobstructed ~120 m highway sprint corridor passing near `hubFocus` (so nearby streamed USA1 hub buildings
// & props frame the race) and synthesizes 4 intermediate twin-post flare gates + 1 finish gate spaced ~20 m apart.
bool BuildLocalRoadSprintCourse(const WorldTerrain& terrain,
                                const PhysicWorldIndex* physWorld,
                                const Vec3f& hubFocus,
                                const char* courseName,
                                RaceCourse* outCourse,
                                uint32_t* outRoadIndex,
                                float* outStartDist)
{
    if (!outCourse || terrain.roads.empty())
        return false;

    auto corridorClear = [&](uint32_t rIdx, float d0, float spanMeters) -> bool {
        if (!physWorld || physWorld->colliders.empty())
            return true;
        for (float d = d0 - 4.0f; d <= d0 + spanMeters + 6.0f; d += 5.0f)
        {
            Vec3f p = {};
            if (!SampleRoadCenterline(terrain, rIdx, d < 0.0f ? 0.0f : d, &p, nullptr))
                return false;
            for (size_t ci = 0u; ci < physWorld->colliders.size(); ++ci)
            {
                const OrientedBox3D& obb = physWorld->colliders[ci];
                const float dx = p.x - obb.center.x;
                const float dz = p.z - obb.center.z;
                const float clearR = obb.boundingRadius + 3.5f;
                if ((dx * dx + dz * dz) < clearR * clearR)
                {
                    if (IsPointInsideObb(p, obb, 2.8f))
                        return false;
                }
            }
        }
        return true;
    };

    constexpr float kNeedRunMeters = 122.0f;
    uint32_t bestRoad = 0xFFFFFFFFu;
    float bestStartDist = 20.0f;
    float bestScore = -1e12f;

    for (uint32_t ri = 0u; ri < static_cast<uint32_t>(terrain.roads.size()); ++ri)
    {
        const RoadPolyline& rd = terrain.roads[ri];
        if (rd.totalLengthMeters < kNeedRunMeters + 24.0f || rd.points.size() < 2u)
            continue;

        // Sample candidate start offsets along the road to find the cleanest run closest to hubFocus.
        const float maxStart = rd.totalLengthMeters - kNeedRunMeters - 8.0f;
        const float step = std::max(18.0f, maxStart / 16.0f);
        for (float d0 = 16.0f; d0 <= maxStart + 0.5f; d0 += step)
        {
            Vec3f pStart = {}, startTan = {0.0f, 0.0f, 1.0f};
            Vec3f pMid = {}, pEnd = {};
            if (!SampleRoadCenterline(terrain, ri, d0, &pStart, &startTan) ||
                !SampleRoadCenterline(terrain, ri, d0 + 60.0f, &pMid, nullptr) ||
                !SampleRoadCenterline(terrain, ri, d0 + 100.0f, &pEnd, nullptr))
                continue;
            const float dx = pMid.x - hubFocus.x;
            const float dz = pMid.z - hubFocus.z;
            const float distToHub = std::sqrt(dx * dx + dz * dz);
            const float toHubX = hubFocus.x - pStart.x;
            const float toHubZ = hubFocus.z - pStart.z;
            const float toHubLen = std::sqrt(toHubX * toHubX + toHubZ * toHubZ);
            const float tanLen = std::sqrt(startTan.x * startTan.x + startTan.z * startTan.z);
            const float aimTowardHub = (toHubLen > 5.0f && tanLen > 1e-4f)
                ? ((toHubX * startTan.x + toHubZ * startTan.z) / (toHubLen * tanLen))
                : 0.0f;
            const float chordDx = pEnd.x - pStart.x;
            const float chordDz = pEnd.z - pStart.z;
            const float straightness = std::sqrt(chordDx * chordDx + chordDz * chordDz) / 100.0f;
            const float avgGrade = std::fabs(pEnd.y - pStart.y) / 100.0f;
            const bool clear = corridorClear(ri, d0, kNeedRunMeters);
            // Strongly prefer collider-clear, smooth, straight/gentle-curve highway runs aiming toward hubFocus!
            float score = (clear ? 100000.0f : 0.0f) +
                          (straightness >= 0.85f ? straightness * 42000.0f : -25000.0f) -
                          avgGrade * 22000.0f -
                          std::fabs(distToHub - 110.0f) * 24.0f +
                          aimTowardHub * 34000.0f +
                          std::min(rd.totalLengthMeters, 800.0f) * 2.0f;
            if (rd.roadType <= 1u)
                score += 4000.0f; // Prefer wide paved/primary highways when available
            if (score > bestScore)
            {
                bestScore = score;
                bestRoad = ri;
                bestStartDist = d0;
            }
        }
    }

    if (bestRoad == 0xFFFFFFFFu)
    {
        bestRoad = 0u;
        bestStartDist = 20.0f;
        if (!BuildCheckpointCourseFromRoad(terrain, 0u, outCourse, 20.0f, 4u, 1u))
            return false;
        if (outRoadIndex)
            *outRoadIndex = bestRoad;
        if (outStartDist)
            *outStartDist = bestStartDist;
        return true;
    }

    const RoadPolyline& road = terrain.roads[bestRoad];
    RaceCourse course;
    course.name       = (courseName && courseName[0]) ? courseName : "USA1_ROAD_SPRINT";
    course.nameCrc    = ConstZounaNameId(course.name.c_str());
    course.source     = RaceCourseSource::SynthesizedRoad;
    course.lapCount   = 1u;
    course.rawNbLoop  = 0u;
    course.isCircuit  = false;
    course.raceMode   = 0u;

    Vec3f startFwd = {0.0f, 0.0f, 1.0f};
    if (!GetRoadSpawnPose(terrain, bestRoad, bestStartDist, &course.startPos, &course.startYawRad, &startFwd))
    {
        SampleRoadCenterline(terrain, bestRoad, bestStartDist, &course.startPos, &startFwd);
        course.startYawRad = std::atan2(startFwd.x, startFwd.z);
    }
    course.startRotQuat = {0.0f, std::sin(0.5f * course.startYawRad), 0.0f, std::cos(0.5f * course.startYawRad)};

    const float gateHalfW = std::max(10.5f, std::min(16.5f, road.widthMeters * 0.95f));
    auto makeGate = [&](float distAlong, float halfW, bool finishLine) -> RaceCheckpointGate {
        Vec3f center = {}, tangent = {0.0f, 0.0f, 1.0f};
        SampleRoadCenterline(terrain, bestRoad, distAlong, &center, &tangent);
        const float tl = std::sqrt(tangent.x * tangent.x + tangent.z * tangent.z);
        const Vec3f fwd = (tl > 1e-4f) ? Vec3f{tangent.x / tl, 0.0f, tangent.z / tl} : Vec3f{0.0f, 0.0f, 1.0f};
        const Vec3f right = axes::RightOfForwardXZ(fwd);
        Vec3f posL = {center.x - right.x * halfW, center.y, center.z - right.z * halfW};
        Vec3f posR = {center.x + right.x * halfW, center.y, center.z + right.z * halfW};
        SampleMarkerHeight(terrain, posL.x, posL.z, &posL.y);
        SampleMarkerHeight(terrain, posR.x, posR.z, &posR.y);
        RaceCheckpointGate g = BuildTwinPostCheckpointGate(posL, posR);
        g.center.y = center.y;
        g.isFinishLine = finishLine;
        return g;
    };

    constexpr float kGateStepMeters = 20.0f;
    for (uint32_t k = 1u; k <= 4u; ++k)
        course.checkpoints.push_back(makeGate(bestStartDist + kGateStepMeters * static_cast<float>(k), gateHalfW, false));
    course.finishGate    = makeGate(bestStartDist + kGateStepMeters * 5.0f, gateHalfW + 1.5f, true);
    course.hasFinishGate = true;

    *outCourse = course;
    if (outRoadIndex)
        *outRoadIndex = bestRoad;
    if (outStartDist)
        *outStartDist = bestStartDist;
    return true;
}

// Gates and mission starts are placed with SampleMarkerHeight, which gets exact as the ground around them is loaded.
void SnapCourseToTerrainSurface(const WorldTerrain& terrain, RaceCourse* course)
{
    if (!course || !terrain.hasTerrain)
        return;
    auto snapGate = [&](RaceCheckpointGate* g) {
        float cy = g->center.y;
        if (SampleMarkerHeight(terrain, g->center.x, g->center.z, &cy))
            g->center.y = cy;
        SampleMarkerHeight(terrain, g->leftPost.x, g->leftPost.z, &g->leftPost.y);
        SampleMarkerHeight(terrain, g->rightPost.x, g->rightPost.z, &g->rightPost.y);
    };
    SetRaceGateWidthsFromRoads(course, terrain);
    float sy = course->startPos.y;
    if (SampleMarkerHeight(terrain, course->startPos.x, course->startPos.z, &sy))
        course->startPos.y = sy;
    for (size_t i = 0; i < course->checkpoints.size(); ++i)
        snapGate(&course->checkpoints[i]);
    if (course->hasFinishGate)
        snapGate(&course->finishGate);
}

static uint32_t g_behindWalls[2] = {}; // of the last picture: meshes left out, triangles of the walls
static LookRoom g_lookRoom;            // of the camera view (keeplook)
static GreatWalls g_greatWalls;        // of this picture, with `landhide`
// Of the great walls only triangles with an area above so many ten-thousandths of the square of their distance; 0: all of them
static tune::Tunable g_wallSize("wallsize", 0);
static tune::Tunable g_wallRestOn("wallrest", 0); // 1: where they hide next to nothing, only every eighth picture looks for them
static WallRest g_wallRest;
static WallNeed g_wallNeed; // landhide 3
// 1: objects fully behind the great walls are left out too, where landhide draws them (a worker is through with that by then, else none are)
static tune::Tunable g_thingHide("thinghide", 0);
static uint32_t g_wallSeen = 0u;     // changes logged since
static uint32_t g_wallUsed[3] = {}; // of the race, for the log: pictures, those with walls, changes before it
static double g_wallTimes[3] = {}; // the same: pictures with times, sums of the ms of chip and processor that WallNeed was given
static uint32_t g_wallSums[4] = {}; // the same: pictures in which walls were looked for, things and triangles collected, us of the game thread
static size_t g_wallBytes = 0u;     // the most seen since the start of the race
static tune::Tunable g_wallQuick("wallquick", 0); // 1: the great walls are drawn with one division per edge, not one per edge and row
static uint32_t g_lakePictures = 0u, g_lakeBlocks = 0u; // since the start of the race: blocks of the ground left out below lakes
static void ReportLakeBed(const char* what, const GroundDrawStats& ground)
{
    const int mode = ground.lakeMode;
    if (mode > 0 && g_lakePictures != 0u)
        LOG("LAKEBED %s: %.1f blocks below lakes left out in a picture\n", what, 1.0 * g_lakeBlocks / g_lakePictures);
    g_lakePictures = g_lakeBlocks = 0u;
    if (mode < 2)
        return;
    const bool wrong = ground.lakeWrong != 0u; // the self-test has to find some
    LOG("%s: %u lines of sight to them checked since the start, %u come through%s\n", wrong == (mode == 3) ? "LAKEBED check" : "FAIL LAKEBED check",
        static_cast<unsigned>(ground.lakeChecked), static_cast<unsigned>(ground.lakeWrong), mode == 3 ? " (3: some have to)" : "");
}
static void StartLoadReport()
{
    AutoResRaceStart();
    g_wallUsed[0] = g_wallUsed[1] = 0u;
    g_wallTimes[0] = g_wallTimes[1] = g_wallTimes[2] = 0.0;
    g_wallUsed[2] = g_wallNeed.changes();
    g_wallSeen = 0u;
    std::fill(std::begin(g_wallSums), std::end(g_wallSums), 0u);
    g_wallBytes = 0u;
}
static void ReportLoad(const char* what)
{
    AutoResReport(what);
    if (g_lookRoom.limit > 0u && g_lookRoom.pictures > 0u)
        LOG("KEEPLOOK %s: %.0f triangles a picture, at most %u (limit %u), %u times no room\n", what,
                   static_cast<double>(g_lookRoom.sum) / g_lookRoom.pictures, (unsigned)g_lookRoom.most, (unsigned)g_lookRoom.limit,
                   (unsigned)g_lookRoom.refused);
    g_lookRoom.ResetCounts();
    postfx::GlowReport(what);
    if (LandHideOn() && g_wallUsed[0] != 0u)
        LOG("LANDHIDE %s: great walls used in %.1f %% of %u pictures, %u changes; chip %.1f ms, processor %.1f ms on average\n", what, 100.0 * g_wallUsed[1] / g_wallUsed[0],
            static_cast<unsigned>(g_wallUsed[0]), static_cast<unsigned>(g_wallNeed.changes() - g_wallUsed[2]), g_wallTimes[1] / std::max(g_wallTimes[0], 1.0),
            g_wallTimes[2] / std::max(g_wallTimes[0], 1.0));
    if (LandHideOn() && g_wallSums[0] != 0u)
        LOG("LANDHIDE %s: from %.0f m on (loaded from %.0f): %.1f things with %.0f triangles in a picture, collected in %.3f ms; at most %u KiB of triangles in memory\n",
            what, static_cast<double>(GreatWallRadius()), static_cast<double>(GreatWallKeptRadius()), 1.0 * g_wallSums[1] / g_wallSums[0], 1.0 * g_wallSums[2] / g_wallSums[0],
            1e-3 * g_wallSums[3] / g_wallSums[0], static_cast<unsigned>(g_wallBytes / 1024u));
    StartLoadReport();
}
static void DrawGreatWalls() { g_greatWalls.Draw(g_wallQuick.get() > 0, static_cast<float>(g_wallSize.get()) * 1e-4f); }

// Of the last jobs of the workers: micros since the one before. Written by the workers, read after WaitFrameJobs.
static uint32_t g_jobMicros[perf::kColRiderJob - perf::kColWalls + 1] = {};

static void EndJob(perf::Column job, uint64_t* since)
{
    if (!perf::Enabled())
        return;
    const uint64_t now = sceKernelGetProcessTimeWide();
    g_jobMicros[job - perf::kColWalls] = static_cast<uint32_t>(now - *since);
    *since = now;
}

static void LogPropStats(const char* name, const PlacedObjectStats& p, const GroundDrawStats& ground)
{
    if (ground.lakeMode > 0)
        LOG("REFVIEW LAKEBED %s blocks left out %u; ground %u triangles in %u draws; %u lines of sight checked since the start, %u come through\n", name,
            static_cast<unsigned>(ground.lakeBed), static_cast<unsigned>(ground.triangles), static_cast<unsigned>(ground.draws),
            static_cast<unsigned>(ground.lakeChecked), static_cast<unsigned>(ground.lakeWrong));
    if (LandHideOn())
        LOG("REFVIEW BEHIND %s ground blocks %u, triangles of great walls %u; ground %u triangles in %u draws\n", name,
            static_cast<unsigned>(ground.behind), static_cast<unsigned>(g_greatWalls.Triangles()),
            static_cast<unsigned>(ground.triangles), static_cast<unsigned>(ground.draws));
    LOG("REFVIEW WALLS %s meshes behind walls %u, wall triangles %u\n", name, static_cast<unsigned>(g_behindWalls[0]),
        static_cast<unsigned>(g_behindWalls[1]));
    LOG("REFVIEW PROPS %s props=%u parts=%u drawn=%u draws=%u tris=%u verts=%u meshes=%u mesh_kb=%u missing=%u/%u cards=%u/%u\n", name,
        static_cast<unsigned>(p.objects), static_cast<unsigned>(p.parts), static_cast<unsigned>(p.drawnParts),
        static_cast<unsigned>(p.draws), static_cast<unsigned>(p.triangles), static_cast<unsigned>(p.vertices),
        static_cast<unsigned>(p.meshes), static_cast<unsigned>(p.meshBytes / 1024u), static_cast<unsigned>(p.missingMeshes),
        static_cast<unsigned>(p.missingBitmaps), static_cast<unsigned>(p.cardDraws), static_cast<unsigned>(p.cards));
}

void TellPropsHit(IngameSession& sess)
{
    sess.props.Hit(sess.looseObjects.touched());
    sess.looseObjects.ClearTouched();
}

void ForgetFarProps(IngameSession& sess)
{
    for (const uint32_t node : sess.props.Forgotten())
        sess.looseObjects.Restore(node, &sess.usa1PhysicWorld);
}

// One step of the sector streaming around the vehicle, with the props as `eye` sees them.
// Returns the microseconds.
static uint32_t UpdateProps(IngameSession& sess, const Vec3f& vehicle, const Vec3f& eye)
{
    const uint64_t start = platform::GetProcessTimeMicros();
    const float dx = eye.x - vehicle.x, dz = eye.z - vehicle.z;
    const bool follows = dx * dx + dz * dz < 200.0f * 200.0f; // else the camera waits for the next frame
    TellPropsHit(sess);
    sess.props.Update(follows ? eye : vehicle);
    ForgetFarProps(sess);
    return static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
}

static uint32_t UpdateSectors(IngameSession& sess, const Vec3f& vehicle, const Vec3f& eye)
{
    const uint32_t listUs = UpdateProps(sess, vehicle, eye);
    sess.usa1Streamer.UpdateAtPosition(vehicle.x, vehicle.z);
    return listUs;
}

// The course of a race, null in free ride.
const RaceCourse* EventCourse(const IngameSession& sess, const PlayableEvent& ev)
{
    const std::vector<RaceCourse>* const courses = ev.mode == PlayableEventMode::Usa1MissionCourse ? &sess.usa1Courses
        : ev.mode == PlayableEventMode::EmdCareerRace                                              ? &sess.emdCourses
        : ev.mode == PlayableEventMode::EmdChallengeRace                                           ? &sess.emdChallengeCourses
                                                                                                   : nullptr;
    return courses && ev.sourceCourseIndex >= 0 && static_cast<size_t>(ev.sourceCourseIndex) < courses->size()
        ? &(*courses)[static_cast<size_t>(ev.sourceCourseIndex)]
        : nullptr;
}

// Where the world has to be for an event of the continent.
Vec3f EventFocus(const IngameSession& sess, const PlayableEvent& ev)
{
    const RaceCourse* const course = EventCourse(sess, ev);
    return course ? course->startPos : ev.spawnPos;
}

// Where the first picture of a race will look from: behind the player's place on the grid. Else `focus`. Needs the terrain.
Vec3f ExpectedEye(const IngameSession& sess, const PlayableEvent& ev, const Vec3f& focus)
{
    const RaceCourse* const course = EventCourse(sess, ev);
    if (!course)
        return focus;
    const MissionParamInfo* const mission = sess.careerCatalog.FindMissionParamByCrc(ev.nameCrc);
    const std::unique_ptr<VehicleState> player = std::make_unique<VehicleState>();
    player->position = PlayerGridPlace(*course, &sess.terrain, sess.aiTrafficCatalog.FindEmdConfigByCrc(ev.nameCrc), 3u,
                                       mission ? static_cast<uint32_t>(mission->aiVehicleIds.size()) : 0u);
    SampleTerrainHeight(sess.terrain, player->position.x, player->position.z, &player->position.y, nullptr, nullptr);
    player->headingRad = course->startYawRad;
    ChaseCameraState camera;
    InitChaseCamera(&camera, *player, sess.chaseCam.retail.view);
    return camera.eye;
}

// The number of the career race whose objects stand there, -1 = none.
int32_t EventRace(const PlayableEvent& ev)
{
    int32_t activeCrNumber = -1;
    if (ev.mode == PlayableEventMode::EmdCareerRace || ev.mode == PlayableEventMode::Usa1MissionCourse)
    {
        // Match retail mission names like "CR1", "CR16", "CR_1_01", or "..._CR43..." to USA1_CR<N>_*.DPC.
        const std::string& nm = ev.idName;
        for (size_t pos = 0u; pos + 2u < nm.size(); ++pos)
        {
            if ((nm[pos] == 'C' || nm[pos] == 'c') && (nm[pos + 1u] == 'R' || nm[pos + 1u] == 'r'))
            {
                size_t d = pos + 2u;
                if (d < nm.size() && nm[d] == '_')
                    ++d;
                if (d < nm.size() && nm[d] >= '0' && nm[d] <= '9')
                {
                    int32_t val = 0;
                    while (d < nm.size() && nm[d] >= '0' && nm[d] <= '9')
                    {
                        val = val * 10 + static_cast<int32_t>(nm[d] - '0');
                        ++d;
                    }
                    if (val > 0)
                        activeCrNumber = val;
                    break;
                }
            }
        }
    }
    return activeCrNumber;
}

// What was moved, broken or has fallen, after the collision was made anew
void ApplyMovedObjects(IngameSession& sess)
{
    sess.looseObjects.Apply(&sess.usa1PhysicWorld);
    sess.fallingScenery.Apply(&sess.usa1PhysicWorld);
}

// The list of the props at a place is made on a thread of its own while the place loads (0: before anything else loads).
tune::Tunable gPropsAhead("propsahead", 1);

// Tells the streamer which event comes, and starts that list. False: UpdateSectors makes it.
bool AimPlace(IngameSession& sess, const PlayableEvent& ev, const Vec3f& focus)
{
    if (!sess.usa1Streamer.IsOpen())
        return false;
    sess.usa1Streamer.SetActiveCareerRaceNumber(EventRace(ev));
    if (gPropsAhead.get() <= 0)
        return false;
    TellPropsHit(sess);
    const bool ahead = sess.props.Ahead(focus);
    ForgetFarProps(sess);
    return ahead;
}

// The props of the place that was loaded without them, and what of them is solid. Before the first picture and the first
// step of a vehicle there.
void FinishPlaceProps(Renderer* r, IngameSession& sess)
{
    if (!sess.props.Waiting())
        return;
    const uint64_t t0 = platform::GetProcessTimeMicros();
    const Vec3f at = sess.props.AheadEye();
    const uint32_t waitedUs = UpdateSectors(sess, at, at);
    const uint64_t t1 = platform::GetProcessTimeMicros();
    sess.usa1Streamer.UploadActiveSectorsToGxm(r);
    const uint64_t t2 = platform::GetProcessTimeMicros();
    if (!sess.usa1PhysicBuilder.Update(sess.usa1Streamer, true, &sess.usa1PhysicWorld))
        SetPlacedColliders(sess.usa1Streamer, &sess.usa1PhysicWorld);
    ApplyMovedObjects(sess);
    sess.placedCollidersSerial = sess.usa1Streamer.placedCollidersSerial();
    LOG("PLACE: props list of %u ms made beside the loading, waited %u ms for it; loaded in %u ms, upload %u ms; heap highest %u KiB\n",
        static_cast<unsigned>(sess.props.ListMicros() / 1000u), static_cast<unsigned>(waitedUs / 1000u),
        static_cast<unsigned>((t1 - t0) / 1000u - waitedUs / 1000u), static_cast<unsigned>((t2 - t1) / 1000u),
        static_cast<unsigned>(perf::Heap().peak / 1024u));
    BootMark("event_props");
}

// A part of the start in a second thread that loads. Its end is waited for where the pointer goes.
std::unique_ptr<SideThread> LoadBeside(const char* name, std::function<void()> part)
{
    return std::make_unique<SideThread>(name, [part = std::move(part)] {
        const load_turn::Beside loads;
        part();
    }, 1024);
}

// 1: the plants of a place are begun as soon as its terrain is there. 0: after sectors, vehicles and pages, with the ground.
tune::Tunable gPlantsAhead("plantsahead", 0);

// Behind the loading picture of a jump: the plants need the terrain only, so their thread begins as soon as that is there and works
// beside the sectors, the vehicles and the pages, behind them all in priority. FillPlace takes them over and makes what the final
// eye sees beyond that. Nothing else may touch sess.vegetation until then. Without the loading picture nobody shares out the
// tables of the buffers (load_turn.h): then as before.
void StartPlantsAhead(IngameSession& sess, const Vec3f& eye)
{
    if (!sess.plantsAheadMay || gPlantsAhead.get() <= 0 || !load_turn::Active() || sess.plantsAhead || !sess.vegetation.Ready() ||
        !sess.ground.Ready())
        return;
    sess.plantsAhead = std::make_unique<IngameSession::PlantsAhead>();
    IngameSession::PlantsAhead& ahead = *sess.plantsAhead;
    ahead.eye = eye;
    ahead.thread = LoadBeside("fuelgx_plantsahead", [&sess, &ahead] {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        const uint32_t before = sess.vegetation.BuiltTiles();
        uint32_t least = UINT32_MAX;
        for (int same = 0; same < 100; ++same) // room for some may be free only a few passes later, as in FillPlace
        {
            sess.vegetation.FillNow();
            sess.vegetation.Update(ahead.eye, sess.runtimeAnimSec);
            const uint32_t missing = sess.vegetation.Stats().missingTiles;
            if (missing == 0u)
                break;
            if (missing < least)
                least = missing, same = 0;
            platform::SleepMicros(2000u);
        }
        ahead.tiles = sess.vegetation.BuiltTiles() - before;
        ahead.micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
        ahead.ended = true;
    });
}

// Terrain, sectors and collision around it. `stop` is asked between the steps: true gives the place up half way, which a
// second call for another place puts right.
void StreamEventPlace(Renderer* r, IngameSession& sess, const PlayableEvent& ev, const Vec3f& targetFocus,
                      const std::function<bool()>& stop = nullptr)
{
    sess.plantsAhead.reset(); // waits: they read the terrain
    const bool ahead = AimPlace(sess, ev, targetFocus);
    bool recentered = false;
    UpdateContinentalTerrain(&sess.terrain, &sess.terrainJob, targetFocus, 250.0f, &sess.terrainOpts, false, &recentered);
    if (recentered)
        ++sess.usa1TerrainRecenterCount;
    BootMark("event_terrain");
    StartPlantsAhead(sess, ExpectedEye(sess, ev, targetFocus));

    sess.usa1DrawOverlay = sess.usa1Streamer.IsOpen();
    if (sess.usa1Streamer.IsOpen())
    {
        // Warm-pump sector streamer so all nearby hub/sector 3D structures & textures are resident on frame 1.
        uint32_t listUs = 0u, updateUs = 0u, uploadUs = 0u;
        Usa1StepTimes parts;
        const upload_meter::Sums up = upload_meter::sums;
        uint32_t uploadTurnUs = 0u;
        const uint32_t readUs = io_meter::micros.load(), reads = io_meter::reads.load(), kib = io_meter::kib.load();
        const io_meter::Fetches &fm = io_meter::archiveMeshes, &ft = io_meter::archiveTextures;
        const uint32_t meshes[3] = {fm.all.load(), fm.again.load(), fm.againMicros.load()};
        const uint32_t textures[3] = {ft.all.load(), ft.again.load(), ft.againMicros.load()};
        for (int pump = 0; pump < 6; ++pump)
        {
            if (stop && stop())
                return;
            const uint64_t t0 = platform::GetProcessTimeMicros();
            if (ahead)
            {
                sess.usa1Streamer.SetPlacedView(targetFocus, pump == 0); // without props yet
                sess.usa1Streamer.UpdateAtPosition(targetFocus.x, targetFocus.z);
            }
            else
                listUs += UpdateSectors(sess, targetFocus, targetFocus);
            const uint64_t t1 = platform::GetProcessTimeMicros();
            const uint32_t waited = load_turn::GetStats().loaderWaitMicros;
            sess.usa1Streamer.UploadActiveSectorsToGxm(r);
            uploadTurnUs += load_turn::GetStats().loaderWaitMicros - waited;
            updateUs += static_cast<uint32_t>(t1 - t0);
            const Usa1StepTimes& step = sess.usa1Streamer.stepTimes();
            parts.nodes += step.nodes, parts.meshes += step.meshes, parts.textures += step.textures;
            parts.placed += step.placed, parts.archives += step.archives;
            uploadUs += static_cast<uint32_t>(platform::GetProcessTimeMicros() - t1);
        }
        // Read for the archives although the map or another archive has it; the ms are added up over the threads.
        LOG("SECTORS: archives read again: meshes=%u of %u (%u ms) textures=%u of %u (%u ms)\n", static_cast<unsigned>(fm.again.load() - meshes[1]),
            static_cast<unsigned>(fm.all.load() - meshes[0]), static_cast<unsigned>((fm.againMicros.load() - meshes[2]) / 1000u),
            static_cast<unsigned>(ft.again.load() - textures[1]), static_cast<unsigned>(ft.all.load() - textures[0]),
            static_cast<unsigned>((ft.againMicros.load() - textures[2]) / 1000u));
        LOG("SECTORS: computing ms: nodes=%u meshes=%u textures=%u props=%u archives=%u\n", static_cast<unsigned>(parts.nodes / 1000u),
            static_cast<unsigned>(parts.meshes / 1000u), static_cast<unsigned>(parts.textures / 1000u),
            static_cast<unsigned>(parts.placed / 1000u), static_cast<unsigned>(parts.archives / 1000u));
        LOG("SECTORS: update=%u ms (props list %u) upload=%u ms; card %u ms, %u reads, %u KiB\n", static_cast<unsigned>(updateUs / 1000u),
            static_cast<unsigned>(listUs / 1000u), static_cast<unsigned>(uploadUs / 1000u),
            static_cast<unsigned>((io_meter::micros.load() - readUs) / 1000u), static_cast<unsigned>(io_meter::reads.load() - reads),
            static_cast<unsigned>(io_meter::kib.load() - kib));
        const upload_meter::Sums& to = upload_meter::sums;
        LOG("SECTORS: upload ms: waiting for the picture=%u memory=%u copying=%u alpha=%u (%u textures, %u KiB) buffers=%u (%u), of %u\n",
            static_cast<unsigned>(uploadTurnUs / 1000u), static_cast<unsigned>((to.memoryUs - up.memoryUs) / 1000u),
            static_cast<unsigned>((to.copyUs - up.copyUs) / 1000u), static_cast<unsigned>((to.alphaUs - up.alphaUs) / 1000u),
            static_cast<unsigned>(to.textures - up.textures), static_cast<unsigned>(to.textureKiB - up.textureKiB),
            static_cast<unsigned>((to.bufferUs - up.bufferUs) / 1000u), static_cast<unsigned>(to.buffers - up.buffers),
            static_cast<unsigned>(uploadUs / 1000u));
        LOG("SECTORS: upload ms by kind: map textures=%u materials=%u meshes=%u; archives textures=%u materials=%u meshes=%u lists=%u\n",
            static_cast<unsigned>((to.mapTexturesUs - up.mapTexturesUs) / 1000u), static_cast<unsigned>((to.mapMaterialsUs - up.mapMaterialsUs) / 1000u),
            static_cast<unsigned>((to.mapMeshesUs - up.mapMeshesUs) / 1000u), static_cast<unsigned>((to.archiveTexturesUs - up.archiveTexturesUs) / 1000u),
            static_cast<unsigned>((to.archiveMaterialsUs - up.archiveMaterialsUs) / 1000u),
            static_cast<unsigned>((to.archiveMeshesUs - up.archiveMeshesUs) / 1000u), static_cast<unsigned>((to.archiveListsUs - up.archiveListsUs) / 1000u));
        BootMark("event_sectors");
        sess.usa1PhysicBuilder.Now(sess.usa1Streamer, &sess.usa1PhysicWorld);
        ApplyMovedObjects(sess);
        BootMark("event_collision");
        // The synthesized road race looks for solid objects on its way
        if (!sess.propsAfterFill || ev.mode == PlayableEventMode::RoadRace)
            FinishPlaceProps(r, sess);
    }
}

// The walls of sand that the file of the race holds, with `stormlook`; else those of the last race go.
// The tornado of the original and its way through this race. Without its textures the port's own shape stays.
void LoadTornado(Renderer* r, IngameSession& sess, bool tornadoRace)
{
    ReleaseGxmTornado(r, &sess.gxmTornado);
    if (!tornadoRace || gTornadoLook.get() == 0 || !sess.activeCourse.hasFinishGate)
        return;
    DpcBitmap bitmaps[kTornadoBitmaps];
    uint32_t bytes = 0u;
    for (uint32_t i = 0u; i < kTornadoBitmaps; ++i)
    {
        sess.sharedCatalog.FetchBitmapByLinkId(kTornadoBitmapLinkIds[i], &bitmaps[i]);
        bytes += static_cast<uint32_t>(bitmaps[i].pixels.size());
    }
    BuildGxmTornado(r, &sess.gxmTornado, bitmaps);
    const RaceCourse& course = sess.activeCourse;
    tornado::Path path = tornado::PathOfRace(course.startPos, course.startYawRad, course.finishGate.center);
    if (const int look = gTornadoLook.get(); look >= 2)
    {
        const float ahead = look == 2 ? 900.0f : static_cast<float>(look);
        path.from = path.to = {course.startPos.x + std::sin(course.startYawRad) * ahead, course.startPos.y,
                               course.startPos.z + std::cos(course.startYawRad) * ahead};
    }
    tornado::Start(&sess.tornado, path, sess.vehState.position.y, &MapHeightCallback, &sess.terrain);
    sess.wreckage = tornado::Wreckage();
    sess.looseObjects.Prepare(sess.usa1Streamer, sess.wreckageLods, tornado::kWreckageModels);
    if (sess.gxmTornado.built)
        sess.disasterState.worldPos = sess.tornado.foot;
    LOG("TORNADO: built=%d textures=%u bytes, from (%.0f, %.0f) to (%.0f, %.0f)\n", sess.gxmTornado.built ? 1 : 0,
        static_cast<unsigned>(bytes), path.from.x, path.from.z, path.to.x, path.to.z);
}

void StepDisaster(IngameSession& sess, float dt)
{
    if (sess.disasterState.kind == SpecialRaceDisasterKind::None)
        return;
    StepDisasterAnimState(&sess.disasterState, sess.vehState.position, sess.vehState.forward, dt);
    if (sess.disasterState.kind != SpecialRaceDisasterKind::Tornado || !sess.gxmTornado.built)
        return;
    tornado::Step(&sess.tornado, sess.chaseCam.eye.y, &MapHeightCallback, &sess.terrain, dt);
    sess.disasterState.worldPos = sess.tornado.foot; // for its sound and the wind
    uint32_t held = sess.vehState.retail.carried ? 1u : 0u; // bit 0: the player, then the opponents
    for (uint32_t i = 0u; i < kMaxAiOpponents; ++i)
        held |= sess.aiRacePack.opponents[i].active && sess.aiRacePack.opponents[i].driver.lifted ? 2u << i : 0u;
    if (held & ~sess.stormHeld)
        LOG("TORNADO: takes %x after %.1f s, player %.0f m away, %u things thrown\n", static_cast<unsigned>(held & ~sess.stormHeld),
            static_cast<double>(sess.tornado.time),
            static_cast<double>(std::hypot(sess.vehState.position.x - sess.tornado.foot.x, sess.vehState.position.z - sess.tornado.foot.z)),
            static_cast<unsigned>(sess.wreckage.thrown));
    sess.stormHeld = held;
    uint32_t models = 0u;
    const uint32_t most = WreckageLimit(&models);
    if (most == 0u && sess.wreckage.flying == 0u)
        return;
    // Trees as they are around the camera: the tornado throws nothing unless the player is within 500 m
    tornado::Woods woods;
    float meadow = 0.0f;
    VegetationTrunk trunk;
    sess.vegetation.Surroundings(&woods.density, &meadow);
    if (sess.wreckage.wait <= dt)
        woods.near = sess.vegetation.CollectTrunks(sess.tornado.foot, 20.0f, &trunk, 1u) != 0u;
    const uint32_t thrown = sess.wreckage.thrown;
    tornado::Flying solid;
    const int model = tornado::StepWreckage(&sess.wreckage, sess.tornado, {sess.vehState.position, sess.vehState.velocity, sess.vehState.forward}, woods, most,
                                                 sess.looseObjects.thrownCount(), models, &MapHeightCallback, &sess.terrain, dt, &solid);
    if (model >= 0)
        sess.looseObjects.Throw(sess.usa1Streamer, sess.wreckageLods[model], &solid.at.x, solid.turn, &solid.velocity.x, &solid.spin.x,
                                tornado::kWreckageModel[model].large);
    for (uint32_t i = 0u; i < tornado::kWreckageModels && sess.wreckage.thrown != thrown; ++i)
        if (const tornado::Flying& p = static_cast<int>(i) == model ? solid : sess.wreckage.pieces[i]; p.flies && p.age <= dt)
            LOG("TORNADO: throws %s at %.0f %.0f %.0f, player %.0f m away\n", tornado::kWreckageModel[i].name, static_cast<double>(p.at.x),
                static_cast<double>(p.at.y), static_cast<double>(p.at.z),
                static_cast<double>(std::hypot(p.at.x - sess.vehState.position.x, p.at.z - sess.vehState.position.z)));
}

void LoadSandStorm(Renderer* r, IngameSession& sess, bool sandRace)
{
    ReleaseGxmSandStorm(r, &sess.sandStorm);
    if (!sandRace || gStormLook.get() == 0)
        return;
    const uint64_t t0 = platform::GetProcessTimeMicros();
    const int32_t race = sess.usa1Streamer.budget().activeCareerRaceNumber;
    std::vector<SandStormPlace> places;
    for (const WorldRefDesc& ref : sess.usa1Streamer.worldRefs())
    {
        if (race <= 0 || ref.archiveBasename.rfind("USA1_CR" + std::to_string(race) + "_", 0u) != 0u)
            continue;
        WorldScene scene;
        RaceCourseObjects objects;
        if (LoadCourseSceneFromDpcFile(("ux0:data/fuel/WORLD/" + ref.archiveBasename).c_str(), &scene, &objects) &&
            ExtractSandStormPlaces(scene, objects, &places) != 0u)
            break;
    }
    DpcBitmap bitmaps[2];
    uint32_t bytes = 0u;
    for (uint32_t i = 0u; i < 2u && !places.empty(); ++i)
    {
        sess.sharedCatalog.FetchBitmapByLinkId(kSandStormBitmapLinkIds[i], &bitmaps[i]);
        bytes += static_cast<uint32_t>(bitmaps[i].pixels.size());
    }
    const uint64_t t1 = platform::GetProcessTimeMicros();
    BuildGxmSandStorm(r, &sess.sandStorm, places, bitmaps, [&](float x, float z, Vec3f* colour) {
        float y = 0.0f, water = 0.0f, weights[kTerrainSurfaceSpCount];
        SampleMapHeight(sess.terrain, x, z, &y);
        if (colour)
            SampleDriveSurface(sess.terrain, {x, y, z}, weights, &water, colour);
        return y;
    });
    LOG("SAND STORM: race=%d walls=%u built=%d textures=%u bytes, buffers=%u bytes, read %u ms, made %u ms\n", static_cast<int>(race),
        static_cast<unsigned>(places.size()), sess.sandStorm.built ? 1 : 0, static_cast<unsigned>(bytes),
        static_cast<unsigned>(places.size() * sandstorm::kVertices * sizeof(sandstorm::Vertex) + sandstorm::kIndices * 2u),
        static_cast<unsigned>((t1 - t0) / 1000u), static_cast<unsigned>((platform::GetProcessTimeMicros() - t1) / 1000u));
    for (const GxmSandStorm::Wall& wall : sess.sandStorm.walls)
        LOG("SAND STORM: wall at %.0f %.0f %.0f, half %.0f x %.0f\n", static_cast<double>(wall.place.centre.x),
            static_cast<double>(wall.baseY), static_cast<double>(wall.place.centre.z), static_cast<double>(wall.place.halfX),
            static_cast<double>(wall.place.halfZ));
}

// The scenery of this race that falls when the player comes near. Its file is read again only if it has such places.
void LoadFallingScenery(IngameSession& sess)
{
    const uint64_t t0 = platform::GetProcessTimeMicros();
    const int32_t race = sess.usa1Streamer.budget().activeCareerRaceNumber;
    std::vector<FallingPlace> places;
    for (const WorldRefDesc& ref : sess.usa1Streamer.worldRefs())
    {
        const StreamedSubArchive* const loaded = sess.usa1Streamer.FindLoadedSubArchive(ref.linkId);
        if (race <= 0 || !loaded || ref.archiveBasename.rfind("USA1_CR" + std::to_string(race) + "_", 0u) != 0u)
            continue;
        const std::vector<WorldUserDefine>& words = loaded->worldScene.userDefines;
        WorldScene scene;
        RaceCourseObjects objects;
        if (std::any_of(words.begin(), words.end(), [](const WorldUserDefine& w) { return w.text.find(kStartAnimated) != std::string::npos; }) &&
            LoadCourseSceneFromDpcFile(("ux0:data/fuel/WORLD/" + ref.archiveBasename).c_str(), &scene, &objects))
            ExtractFallingPlaces(scene, objects, &places);
    }
    const Usa1SectorStreamer& map = sess.usa1Streamer;
    sess.fallingScenery.Load(places, [&map](uint32_t link) { return map.FindSkinRig(link); },
                             [&map](uint32_t name) { return map.FindEffect(name); }, &sess.usa1PhysicWorld);
    sess.usa1Streamer.ExpectEffects(sess.fallingScenery.EffectDefs());
    sess.fallingSounds = sess.fallingScenery.SoundLinks();
    if (!places.empty())
        LOG("FALLING SCENERY: race=%d places=%u objects=%u sounds=%u, %u ms\n", static_cast<int>(race), static_cast<unsigned>(places.size()),
            static_cast<unsigned>(sess.fallingScenery.size()), static_cast<unsigned>(sess.fallingSounds.size()),
            static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u));
}

// 1: what belongs to the event before goes before the new place is loaded, not after it. 0: as up to c050a5ad.
tune::Tunable gLeaveFirst("leavefirst", 1);

// The opponents and the result pictures of the event before: beside the place that is loaded now there is not always room for them.
void LeavePlace(Renderer* r, IngameSession& sess, const PlayableEvent& to)
{
    LogGpuMemoryLow("until this jump"); // a race that was left, the free ride, the camp
    if (gLeaveFirst.get() <= 0)
        return;
    sess.gameMenu.CloseResults(false);
    if (sess.usePlayerVehSlot && !sess.vehCatalog.vehicles.empty())
    {
        const bool race = to.mode != PlayableEventMode::FreeRideHub;
        const std::vector<int32_t> specs =
            race ? OpponentSpecs(sess, sess.careerCatalog.FindMissionParamByCrc(to.nameCrc)) : std::vector<int32_t>();
        if (specs != sess.loadedRaceSpecs)
            ReleaseComputerVehicles(r, sess);
    }
    GiveBackReleased();
}

void ActivatePlayableEvent(Renderer* r, IngameSession& sess, uint32_t eventIdx, Vec3f* outSpawnPos, float* outSpawnYaw)
{
    postfx::RestartGlowNet();
    if (sess.playableEvents.empty())
    {
        PlayableEvent fallbackEv;
        fallbackEv.idName = "CHALGE1 HIGHWAY";
        fallbackEv.hubName = "CHALGE1";
        fallbackEv.worldKind = PlayableWorldKind::Chalge1;
        fallbackEv.mode = PlayableEventMode::RoadRace;
        fallbackEv.goldSec = 10.0f;
        fallbackEv.silverSec = 14.0f;
        fallbackEv.bronzeSec = 20.0f;
        sess.playableEvents.push_back(fallbackEv);
    }

    const uint32_t safeIdx = eventIdx % static_cast<uint32_t>(sess.playableEvents.size());
    const bool sameRace = sess.activeEventIdx == safeIdx && sess.playableEvents[safeIdx].mode != PlayableEventMode::FreeRideHub; // most likely a restart
    sess.activeEventIdx = safeIdx;
    sess.spawnAnimSec = sess.runtimeAnimSec;
    sess.menuState.selectedEventIdx = safeIdx;
    const PlayableEvent& ev = sess.playableEvents[safeIdx];
    sess.ingameLevelName = ev.idName;
    AutoResPlaceLoaded(); // scripted runs come here without a jump
    sess.musicMix.Close(&sess.proceduralMusic, &sess.myMusic); // Free their buffers before race sectors and opponents load
    LogRaceMusic(sess);
    sess.raceMusic.Close();
    sess.raceHeat.Reset();
    sess.raceDownSec = 0.0f;
    sess.musicMix.NewRace();
    sess.looseObjects.Reset(&sess.usa1PhysicWorld);
    sess.fallingScenery.Clear(&sess.usa1PhysicWorld);

    Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
    float spawnYaw = 0.0f;

    if (ev.worldKind == PlayableWorldKind::Chalge1)
    {
        sess.usa1DrawOverlay = false;
        bool recentered = false;
        UpdateContinentalTerrain(&sess.terrain, &sess.terrainJob, sess.chalge1InitialFocus, 250.0f, &sess.terrainOpts, false, &recentered);
        if (recentered)
            ++sess.usa1TerrainRecenterCount;

        sess.activeRoadIndex = 0u;
        sess.activeRoadStartMeters = 20.0f;
        if (BuildLocalRoadSprintCourse(sess.terrain, &sess.physicWorld, sess.chalge1InitialFocus,
                                       "CHALGE1_HIGHWAY", &sess.activeCourse,
                                       &sess.activeRoadIndex, &sess.activeRoadStartMeters))
        {
            sess.hasRaceCourse = true;
            InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
            spawnPos = sess.activeCourse.startPos;
            spawnYaw = sess.activeCourse.startYawRad;
        }
        else if (!GetRoadSpawnPose(sess.terrain, 0u, 24.0f, &spawnPos, &spawnYaw, nullptr))
        {
            FindVehicleSpawnFromNodes(sess.ingameWorldScene, &spawnPos, &spawnYaw);
        }
    }
    else
    {
        const Vec3f targetFocus = EventFocus(sess, ev);
        BootMark("event_chosen");
        if (!sameRace)
            LeavePlace(r, sess, ev);
        StreamEventPlace(r, sess, ev, targetFocus);

        sess.activeRoadIndex = 0u;
        sess.activeRoadStartMeters = 20.0f;
        if (ev.mode == PlayableEventMode::RoadRace &&
            BuildLocalRoadSprintCourse(sess.terrain, &sess.usa1PhysicWorld, targetFocus,
                                       ev.idName.c_str(), &sess.activeCourse,
                                       &sess.activeRoadIndex, &sess.activeRoadStartMeters))
        {
            sess.hasRaceCourse = true;
            InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
            spawnPos = sess.activeCourse.startPos;
            spawnYaw = sess.activeCourse.startYawRad;
            if (sess.usa1Streamer.IsOpen())
            {
                for (int pump = 0; pump < 3; ++pump)
                {
                    UpdateSectors(sess, spawnPos, spawnPos);
                    sess.usa1Streamer.UploadActiveSectorsToGxm(r);
                }
            }
        }
        else if (ev.mode == PlayableEventMode::Usa1MissionCourse &&
            ev.sourceCourseIndex >= 0 &&
            static_cast<size_t>(ev.sourceCourseIndex) < sess.usa1Courses.size())
        {
            sess.activeCourse = sess.usa1Courses[static_cast<size_t>(ev.sourceCourseIndex)];
            SnapCourseToTerrainSurface(sess.terrain, &sess.activeCourse);
            sess.hasRaceCourse = (sess.activeCourse.GatesPerLap() > 0u);
            InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
            spawnPos = sess.activeCourse.startPos;
            spawnYaw = sess.activeCourse.startYawRad;
        }
        else if (ev.mode == PlayableEventMode::EmdCareerRace &&
                 ev.sourceCourseIndex >= 0 &&
                 static_cast<size_t>(ev.sourceCourseIndex) < sess.emdCourses.size())
        {
            sess.activeCourse = sess.emdCourses[static_cast<size_t>(ev.sourceCourseIndex)];
            SnapCourseToTerrainSurface(sess.terrain, &sess.activeCourse);
            sess.hasRaceCourse = (sess.activeCourse.GatesPerLap() > 0u ||
                                  ClassifyCourseRuleMode(sess.activeCourse) == ChallengeRuleMode::SeekAndDestroy);
            InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
            spawnPos = sess.activeCourse.startPos;
            spawnYaw = sess.activeCourse.startYawRad;
        }
        else if (ev.mode == PlayableEventMode::EmdChallengeRace &&
                 ev.sourceCourseIndex >= 0 &&
                 static_cast<size_t>(ev.sourceCourseIndex) < sess.emdChallengeCourses.size())
        {
            sess.activeCourse = sess.emdChallengeCourses[static_cast<size_t>(ev.sourceCourseIndex)];
            SnapCourseToTerrainSurface(sess.terrain, &sess.activeCourse);
            sess.hasRaceCourse = (sess.activeCourse.GatesPerLap() > 0u ||
                                  ClassifyCourseRuleMode(sess.activeCourse) == ChallengeRuleMode::SeekAndDestroy);
            InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
            spawnPos = sess.activeCourse.startPos;
            spawnYaw = sess.activeCourse.startYawRad;
        }
        else
        {
            sess.hasRaceCourse = false;
            sess.raceSession = RaceSession();
            const Usa1HubCampSpawn* exactCamp = nullptr;
            if (ev.mode == PlayableEventMode::FreeRideHub && !ev.hubName.empty() && ev.idName != kHeliportEvent)
            {
                const uint32_t wantCrc = ConstZounaNameId(ev.hubName.c_str());
                for (size_t hi = 0u; hi < sess.hubCampSpawns.size(); ++hi)
                {
                    if (sess.hubCampSpawns[hi].hubNameCrc == wantCrc)
                    {
                        exactCamp = &sess.hubCampSpawns[hi];
                        break;
                    }
                }
            }
            if (exactCamp)
            {
                spawnPos = exactCamp->startPos;
                spawnYaw = exactCamp->startYawRad;
                SampleTerrainHeight(sess.terrain, spawnPos.x, spawnPos.z, &spawnPos.y, nullptr, nullptr);
            }
            else if (ev.idName == kHeliportEvent ||
                     !SnapPoseToTerrainOrRoad(sess.terrain, targetFocus, 750.0f, &spawnPos, &spawnYaw, nullptr))
            {
                spawnPos = targetFocus;
                SampleTerrainHeight(sess.terrain, spawnPos.x, spawnPos.z, &spawnPos.y, nullptr, nullptr);
            }
        }
    }

    const MissionParamInfo* const weatherLine = sess.hasRaceCourse ? sess.careerCatalog.FindMissionParamByCrc(ev.nameCrc) : nullptr;
    sess.raceWeather = ResolveRaceWeather(weatherLine);
    sess.raceWeatherShare = 0.0f;
    sess.hasRaceWeather = weatherLine != nullptr;
    if (sess.userPickedWeather)
    {
        const WeatherPreset wp = static_cast<WeatherPreset>(
            sess.menuState.selectedWeatherIdx % static_cast<uint32_t>(WeatherPreset::Count));
        InitWeatherDaylight(&sess.weatherState, wp, SuggestedHourForPreset(wp));
    }
    else
    {
        // The film of a zone seen for the first time sets the clock to 8:00 (0x00481E40); the port has the camp instead of the film.
        if (!sess.hasRaceCourse && ev.idName != kHeliportEvent &&
            !sess.profileSave.IsHubVisited(FindHubIndexByNameOrCrc(sess.careerCatalog, ev.hubName)))
            sess.dayClock.SetByFilm();
        UseFreeRideWeather(sess);
        if (sess.hasRaceWeather)
        {
            if (sess.raceWeather.startHour >= 0.0f)
                sess.weatherState.timeOfDayHours = sess.raceWeather.startHour;
            SetWeatherAmounts(&sess.weatherState, sess.raceWeather.start);
        }
        sess.menuState.selectedWeatherIdx = static_cast<uint32_t>(sess.weatherState.targetPreset);
    }
    EvaluateSessionWeather(sess, sess.chaseCam.eye);
    InitWeatherParticles(&sess.weatherParticles);

    BootMark("event_course");
    const uint32_t selVehCount = GetSelectableVehicleCount(sess);
    // The vehicle an earlier race forced on the player goes; the player's own comes back.
    if (sess.vehicleBeforeRace >= 0)
        sess.menuState.selectedVehicleIdx = static_cast<uint32_t>(sess.vehicleBeforeRace);
    sess.vehicleBeforeRace = -1;
    if (selVehCount > 0u)
        sess.selectedVehicle = sess.menuState.selectedVehicleIdx % selVehCount;
    // Stage R1c: retail AddMissionNeededVehicle restrictions of Career/Challenge races. Decided before anything is loaded; at a
    // restart the race's vehicle is still there.
    uint32_t drives = sess.selectedVehicle;
    if (ev.mode == PlayableEventMode::EmdCareerRace ||
        ev.mode == PlayableEventMode::Usa1MissionCourse ||
        ev.mode == PlayableEventMode::EmdChallengeRace)
        drives = VehicleForRace(sess.careerCatalog.FindMissionNeededVehicleByCrc(ev.nameCrc), drives, selVehCount, ev.nameCrc == kDamoclesRace,
                                [&sess](uint32_t i) { return SpecOfSelectable(sess, i); },
                                [&sess](uint32_t i) { return sess.profileSave.IsVehicleOwned(i); });
    if (drives != sess.selectedVehicle)
        sess.vehicleBeforeRace = static_cast<int32_t>(sess.selectedVehicle);
    SelectAndStreamPlayerVehicle(r, sess, drives);
    BootMark("event_player_vehicle");

    const VehicleModel* activeModel = GetActivePlayerModel(sess);
    InitVehicleState(&sess.vehState, activeModel, spawnPos, spawnYaw, &TerrainQueryCallback, &sess.terrain);
    InitChaseCamera(&sess.chaseCam, sess.vehState, sess.chaseCam.retail.view);
    ResetVehicleEffects(&sess.effects);
    ResetVehicleSparks(&sess.sparks);
    sess.raceCompletionRecorded = false;
    sess.gameMenu.CloseResults(sameRace); // the finish makes the pages anew, the pictures on them are the same
    StopRtcCutscene(&sess.rtcPlayer);
    sess.raceEnd = RaceEnd();
    if (sess.hasRaceCourse && !sess.raceEndFilm.loaded && !LoadRaceEndFilm("ux0:data/fuel/RTC/VI_BIKE.DPC", &sess.raceEndFilm))
        LOG("RACE END: no RTC/VI_BIKE.DPC, the player's view stays\n");

    const uint32_t activeHubIdx = FindHubIndexByNameOrCrc(sess.careerCatalog, ev.hubName);
    if (ev.idName != kHeliportEvent) // a heliport is not the camp of its zone
    {
        OweZoneFilm(sess, activeHubIdx); // after a race it comes on the way out of it
        VisitCamp(sess.careerCatalog, activeHubIdx, &sess.profileSave);
        if (ev.mode == PlayableEventMode::FreeRideHub)
            sess.profileSave.selectedEventIdx = safeIdx; // where the next start begins
    }

    // Stage E6b + R1d: Spawn multi-car AI opponents (`EMD_SetNbIA` / `AddMissionParam` / CareerDifficulty) for races,
    // or `TrafficManipulator_G` Free-Roam Doppler Radar Trucks + Mavericks + traffic roamers for open-world hubs.
    if (sess.hasRaceCourse)
    {
        sess.hasActiveHubTraffic = false;
        sess.hubTrafficPack = HubTrafficPack();
        const EmdAiMissionConfig* emdAiCfg = sess.aiTrafficCatalog.FindEmdConfigByCrc(ev.nameCrc);
        sess.usa1Streamer.CollectRoadBlocks(&sess.activeCourse.roadBlocksXZ);
        const MissionParamInfo* mission = sess.careerCatalog.FindMissionParamByCrc(ev.nameCrc);
        const uint32_t listed = mission ? static_cast<uint32_t>(mission->aiVehicleIds.size()) : 0u;
        if (sess.usePlayerVehSlot)
            LoadComputerVehicles(r, sess, OpponentSpecs(sess, mission));
        InitAiRacePack(&sess.aiRacePack, sess.activeCourse, &sess.terrain, sess.vehCatalog,
                       emdAiCfg, 3u, &TerrainQueryCallback, &sess.terrain, listed, FirstPaint());
        sess.opponentPictures = 0u;
        if (mission)
            AssignRaceVehicles(&sess.aiRacePack, mission->aiVehicleIds, sess.vehSpecDb, sess.vehSpecIndices);
        if (sess.aiRacePack.activeCount > 0u || sess.raceSession.helicoActive)
        {
            InitVehicleState(&sess.vehState, activeModel, sess.aiRacePack.playerStart, spawnYaw, &TerrainQueryCallback, &sess.terrain);
            InitChaseCamera(&sess.chaseCam, sess.vehState, sess.chaseCam.retail.view);
        }
        const OpponentPlan plan = OpponentPlanOf(sess.careerCatalog, ev, sess.menuState.selectedDifficulty);
        SetAiRacePackSchedule(&sess.aiRacePack, sess.activeCourse, plan.difficulty, plan.seconds);
        StepChallengeAiRules(&sess.raceSession, sess.activeCourse, &sess.aiRacePack,
                             sess.vehState, &sess.terrain, 0.0f);
        EvaluateRaceStandings(sess.aiRacePack, sess.activeCourse, sess.vehState, sess.raceSession,
                              &sess.aiRacePack.standings);
        JumpMark("opponents");
        PrepareRaceResults(sess);
        BootMark("event_results");
    }
    else
    {
        sess.aiRacePack = AiRacePack();
        if (sess.usePlayerVehSlot)
            LoadComputerVehicles(r, sess, {});
        BootMark("event_computer_vehicles");
        sess.hasActiveHubTraffic = !sess.vehCatalog.vehicles.empty();
        if (sess.hasActiveHubTraffic)
        {
            StartHubTraffic(sess);
        }
    }

    BootMark("event_traffic");
    sess.music.Restart(&sess.musicPlayer);

    // Stage R2a + R2b: Reset per-session screen droplets/mud, world triggers, & Special-Race disasters.
    ResetScreenEffects(&sess.screenEffects);
    if (sess.hasRaceCourse)
        sess.notices.Clear(); // of the ride: the race display stands there
    if (!sess.hasRaceCourse)
        BuildCompass(sess);

    const SpecialRaceDisasterKind disKind = sess.hasRaceCourse && gTornadoLook.get() >= 2 ? SpecialRaceDisasterKind::Tornado
        : sess.hasRaceCourse
        ? ClassifySpecialRaceDisaster(ev.idName.c_str(), sess.raceWeather.tornado,
                                      sess.weatherState.hasAmounts ? WeatherPreset::Clear : sess.weatherState.targetPreset,
                                      gStormLook.get() != 0)
        : SpecialRaceDisasterKind::None;
    const Vec3f disPos = {
        sess.vehState.position.x + sess.vehState.forward.x * 165.0f + sess.vehState.left.x * 42.0f,
        sess.vehState.position.y,
        sess.vehState.position.z + sess.vehState.forward.z * 165.0f + sess.vehState.left.z * 42.0f,
    };
    InitDisasterAnimState(&sess.disasterState, disKind, disPos);
    LoadSandStorm(r, sess, disKind == SpecialRaceDisasterKind::SandStorm);
    LoadTornado(r, sess, disKind == SpecialRaceDisasterKind::Tornado);
    LoadFallingScenery(sess);

    JumpMark("weather_scenery");
    if (outSpawnPos)
        *outSpawnPos = sess.vehState.position;
    if (outSpawnYaw)
        *outSpawnYaw = spawnYaw;
}

// ~0u: none, and event 0 is not the player's.
uint32_t ZoneOfEvent(const IngameSession& sess, uint32_t event)
{
    return event > 0u && event < sess.playableEvents.size()
        ? FindHubIndexByNameOrCrc(sess.careerCatalog, sess.playableEvents[event].hubName) : ~0u;
}

// Every save of the player's profile goes this way.
void WriteProfile(IngameSession& sess)
{
    const uint32_t visited = sess.profileSave.visitedHubsMask;
    sess.profileSave.visitedHubsMask = sess.owedFilms.VisitedToSave(visited, ZoneOfEvent(sess, sess.profileSave.selectedEventIdx));
    SavePlayerProfileLater(sess.profileSavePath.c_str(), sess.profileSave);
    sess.profileSave.visitedHubsMask = visited;
}

int32_t CampEventOfHub(const IngameSession& sess, uint32_t hub)
{
    for (size_t i = 0u; hub < sess.careerCatalog.hubs.size() && i < sess.playableEvents.size(); ++i)
        if (sess.playableEvents[i].mode == PlayableEventMode::FreeRideHub &&
            ConstZounaNameId(sess.playableEvents[i].hubName.c_str()) == sess.careerCatalog.hubs[hub].nameCrc)
            return static_cast<int32_t>(i);
    return -1;
}

// Where a normal start begins, as the original: the camp the save was last at, or that of its last race; the first camp
// in a new game. Event 0 is the race of the automated check and never the player's.
uint32_t StartCampEvent(const IngameSession& sess)
{
    int32_t camp = -1;
    if (sess.profileLoadedOnBoot)
        camp = CampEventOfHub(sess, ZoneOfEvent(sess, sess.profileSave.selectedEventIdx));
    if (camp < 0)
        camp = CampEventOfHub(sess, FindHubIndexByNameOrCrc(sess.careerCatalog, "YellowStone"));
    return static_cast<uint32_t>(std::max(camp, 0));
}

// After anything that could earn a trophy. The holdings (vehicles, liveries, gear) are counted as the profile pages count
// them, and only from the data of the menu where that is gathered anyway (MenuData): gathering it is too long for a picture
// of a ride or of the finish. What only the ride shows comes in `facts`. New ones are queued for their notice.
void CheckTrophies(IngameSession& sess, const TrophyFacts& facts = TrophyFacts())
{
    std::vector<uint32_t> won;
    EvaluateOfflineTrophies(sess.careerCatalog, &sess.profileSave, facts, &won);
    for (const uint32_t id : won)
        LOG("TROPHY: %u won\n", static_cast<unsigned>(id));
    sess.trophyQueue.insert(sess.trophyQueue.end(), won.begin(), won.end());
}

void CheckHoldings(IngameSession& sess, const MenuProfile& m)
{
    if (sess.playableOfSpec.size() != sess.vehSpecDb.entries.size()) // the vehicles are still loading
        return;
    sess.holdingsDue = false;
    TrophyFacts facts;
    facts.vehicles = static_cast<uint32_t>(m.vehicles.have);
    facts.liveries = static_cast<uint32_t>(m.liveries.have);
    facts.gear = static_cast<uint32_t>(m.gear.have);
    facts.vehicleTypes = m.vehicleTypes;
    facts.vehicleTypesAll = m.vehicleTypesAll;
    const uint64_t before = sess.profileSave.unlockedTrophiesMask;
    CheckTrophies(sess, facts);
    if (before != sess.profileSave.unlockedTrophiesMask)
        WriteProfile(sess);
}

// The trophies won, one notice each; more than three at once are one line.
void ShowNextTrophy(IngameSession& sess)
{
    if (!sess.announceTrophies || sess.trophyQueue.empty())
        return;
    const char* const title = PortText(PortWord::TrophyWon);
    if (sess.trophyQueue.size() > 3u)
    {
        char many[96];
        std::snprintf(many, sizeof(many), PortText(PortWord::TrophiesSee), static_cast<unsigned>(sess.trophyQueue.size()));
        sess.trophyQueue.clear();
        sess.notices.Queue(MakeFindNotice(FindNotice::Trophy, title, many));
        return;
    }
    const uint32_t id = sess.trophyQueue.front();
    sess.trophyQueue.erase(sess.trophyQueue.begin());
    const char* const name = sess.gameMenu.texts().Get(static_cast<int32_t>(1700u + id));
    sess.notices.Queue(MakeFindNotice(FindNotice::Trophy, title, name ? name : PortText(PortWord::SeeProfile)));
}

// The panel of what was spotted, found or won: one after the other, and the trophies when nothing else is up.
void StepNotices(IngameSession& sess, float dt)
{
    if (TutorialShowing(sess) || sess.rtcPlayer.active || sess.gameMenu.isOpen())
        return; // the game stands still, or nobody sees the panel
    sess.notices.Step(dt);
    if (!sess.notices.current())
        ShowNextTrophy(sess);
}

// The name the garage shows for the vehicle with this mesh.
const char* VehicleNameOf(const IngameSession& sess, uint32_t meshIdCrc)
{
    const VehicleSpecEntry* spec = sess.vehSpecDb.GetEntry(sess.vehSpecDb.FindEntryByMeshIdCrc(meshIdCrc));
    const char* name = spec ? sess.gameMenu.texts().Get(spec->price) : nullptr;
    return name ? name : "";
}

void SaveProfile(IngameSession& sess)
{
    if (!ProfileSavesHeld()) // else the player's vehicle is not known yet, and the profile keeps its own
        sess.profileSave.selectedVehicleIdx = OwnVehicle(sess); // a new game has chosen none yet and starts in the buggy
    CheckTrophies(sess);
    WriteProfile(sess);
}

bool IsRace(const PlayableEvent& ev) { return ev.mode != PlayableEventMode::FreeRideHub; }

// The preset is the player's choice (tune::PresetOfOption); false where perf.cfg names one and in runs that are compared.
bool gPresetByOption = false;

// Between two pictures: grass, trees and mist come or go at once. Also called where another place begins.
void UsePreset(const IngameSession& sess, const char* why)
{
    AutoResPlaceLoaded(); // also where perf.cfg names the preset
    if (!gPresetByOption)
        return;
    const int before = gQualityPreset.get(), asked = tune::PresetOfOption(sess.menuState.options.performance);
    if (asked != before)
    {
        tune::ApplyQualityPreset(asked);
        postfx::RestartGlowNet(); // the times it has seen are of the other preset
    }
    LOG("GRAPHICS: %s: preset %d -> %d (0=Performance 1=Quality)\n", why, before, gQualityPreset.get());
}

// What the player does in a menu to the profile, the garage and the options. False: `ev` is something else. Also called by
// the thread of the start (load_turn.h) once the garage is loaded, while the world is not there yet.
bool HandleProfileEvent(Renderer* r, IngameSession& sess, const MenuEvent& ev)
{
    MenuScreens& menu = sess.gameMenu.screens();
    const MenuGameData& data = menu.data();
    const auto vehicleOf = [&data](int32_t row) {
        return row >= 0 && static_cast<size_t>(row) < data.vehicles.size() ? data.vehicles[static_cast<size_t>(row)].id : -1;
    };
    switch (ev.kind)
    {
    case MenuEventKind::Save:
        SaveProfile(sess);
        break;
    case MenuEventKind::UseVehicle:
        if (const int32_t id = vehicleOf(ev.value); id >= 0)
        {
            SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(id));
            sess.profileSave.selectedVehicleIdx = sess.selectedVehicle;
            sess.vehicleBeforeRace = -1;
        }
        break;
    case MenuEventKind::BuyVehicle:
        if (const int32_t id = vehicleOf(ev.value); id >= 0)
        {
            const uint32_t price = static_cast<uint32_t>(std::max(0, data.vehicles[static_cast<size_t>(ev.value)].price));
            if (sess.profileSave.totalFuel >= price)
            {
                sess.profileSave.totalFuel -= price;
                sess.profileSave.SetVehicleOwned(static_cast<uint32_t>(id), true);
                SaveProfile(sess);
                sess.gameMenu.Update(MenuData(sess, data.mode));
            }
        }
        break;
    case MenuEventKind::SetLivery:
    case MenuEventKind::SetPaint:
        if (const int32_t id = vehicleOf(ev.extra); id >= 0 && id < 128)
        {
            (ev.kind == MenuEventKind::SetLivery ? sess.profileSave.vehicleLivery : sess.profileSave.vehiclePaint)[id] =
                static_cast<uint8_t>(ev.value);
            if (ev.kind == MenuEventKind::SetLivery && static_cast<uint32_t>(id) == sess.selectedVehicle)
                SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(id));
        }
        break;
    case MenuEventKind::SetDriver:
    {
        const MenuDriver& d = data.driver;
        sess.menuState.pilotHelmetVariant = static_cast<uint8_t>(d.type[0] - 1);
        sess.menuState.pilotTorsoVariant = static_cast<uint8_t>(d.type[1] - 1);
        sess.menuState.pilotLegsVariant = static_cast<uint8_t>(d.type[2] - 1);
        sess.profileSave.driverOutfit.helmetVariant = sess.menuState.pilotHelmetVariant;
        sess.profileSave.driverOutfit.torsoVariant = sess.menuState.pilotTorsoVariant;
        sess.profileSave.driverOutfit.legsVariant = sess.menuState.pilotLegsVariant;
        for (int i = 0; i < 3; ++i)
            sess.profileSave.driverLivery[i] = static_cast<uint8_t>(d.livery[i]);
        sess.profileSave.driverSkin = static_cast<uint8_t>(d.skin);
        ReuploadPlayerPilotOutfit(r, sess);
        break;
    }
    case MenuEventKind::SetOptions:
    {
        // The page "Weather" acts on the world, not on the profile.
        MenuGameData& live = menu.data();
        const bool weather = live.options.weather != live.appliedWeather;
        const bool daytime = live.options.daytime != live.appliedDaytime;
        if (weather || daytime)
        {
            sess.userPickedWeather = true;
            const auto preset = static_cast<WeatherPreset>(live.options.weather);
            if (weather)
            {
                SetWeatherPreset(&sess.weatherState, preset, 0.0f, false);
                sess.menuState.selectedWeatherIdx = static_cast<uint32_t>(live.options.weather);
            }
            // A chosen weather brings its hour; a chosen or taken back time stays.
            const float hour = (weather && ev.extra == 0) ? SuggestedHourForPreset(preset)
                                                          : static_cast<float>(live.options.daytime) / 60.0f;
            AdvanceTimeOfDayHours(&sess.weatherState, hour - sess.weatherState.timeOfDayHours);
            if (!sess.starting) // it asks the terrain
                EvaluateSessionWeather(sess, sess.chaseCam.eye);
            live.options.daytime = live.appliedDaytime = MinutesOfDay(sess.weatherState);
            live.appliedWeather = live.options.weather;
            menu.Refresh();
            LOG("MENU weather=%d daytime=%02d:%02d\n", static_cast<int>(live.appliedWeather),
                static_cast<int>(live.appliedDaytime / 60), static_cast<int>(live.appliedDaytime % 60));
        }
        const bool performance = sess.menuState.options.performance;
        const MusicChoice music = sess.menuState.options.musicChoice;
        StoreMenuOptions(data.options, &sess.menuState.options);
        if (performance != sess.menuState.options.performance)
            UsePreset(sess, "option"); // in a pause at once
        if (!PlaysFiles(music) && PlaysFiles(sess.menuState.options.musicChoice))
        {
            CountMyMusic();
            std::copy(std::begin(gMusicFiles), std::end(gMusicFiles), menu.data().musicFiles);
            menu.Refresh();
        }
        sess.profileSave.options = sess.menuState.options;
        ApplyMenuOptionsToSession(sess);
        const MenuOptions& o = data.options;
        LOG("MENU options saved=%d race=%d ranking=%d gps=%d meter=%d miles=%d brightness=%.3f vibration=%d invert=%d/%d sound=%d music=%d mine=%d\n",
            ev.value, o.raceInfo ? 1 : 0, o.rankingInfo ? 1 : 0, o.gps ? 1 : 0, o.speedMeter ? 1 : 0, o.miles ? 1 : 0,
            static_cast<double>(o.brightness), o.vibration ? 1 : 0, o.invertCameraX ? 1 : 0, o.invertCameraY ? 1 : 0,
            static_cast<int>(o.sound), static_cast<int>(o.music), static_cast<int>(kMineVolumes[MineVolumeIn(o.mineVolume)]));
        if (ev.value == 1)
            SaveProfile(sess);
        break;
    }
    case MenuEventKind::SetLanguage:
    {
        const int32_t choice = ev.value;
        const int32_t file = ChooseLanguage(choice, SystemLanguageFile(), sess.languagesThere);
        const std::string path = TrTextPath("ux0:data/fuel", file);
        const bool read = sess.gameMenu.SetTexts(path);
        if (read)
        {
            sess.languageChoice = choice;
            sess.languageRead = file;
            SetPortLanguage(file);
            LoadTrTextCatalogFromFile(path.c_str(), &sess.trText); // the lines of the ride
            if (!SaveLanguageChoice(sess.languagePath.c_str(), choice))
                LOG("FAIL language: %s not written\n", sess.languagePath.c_str());
        }
        LOG("MENU language %d, texts tt%02d read=%d\n", static_cast<int>(choice), static_cast<int>(file), read ? 1 : 0);
        sess.gameMenu.Update(MenuData(sess, data.mode)); // nothing of the old texts may stay
        break;
    }
    case MenuEventKind::SetControls:
        sess.controls = data.controls;
        ApplyControls(sess);
        if (!SaveControls(sess.controlsPath.c_str(), sess.controls))
            LOG("FAIL controls: %s could not be written\n", sess.controlsPath.c_str());
        LOG("MENU controls %s", ControlsToText(sess.controls).c_str());
        break;
    case MenuEventKind::SetGpsTarget:
        sess.menuState.gpsPinActive = true;
        sess.menuState.gpsPinPos = {static_cast<float>(ev.value), 0.0f, static_cast<float>(ev.extra)};
        std::snprintf(sess.menuState.gpsPinLabel, sizeof(sess.menuState.gpsPinLabel), "GPS");
        break;
    case MenuEventKind::ClearGpsTarget:
        sess.menuState.gpsPinActive = false;
        break;
    case MenuEventKind::BonusCode:
        UnlockBonus(MenuSources(sess), static_cast<uint32_t>(ev.value), &sess.profileSave);
        SaveProfile(sess);
        LOG("MENU bonus code %d unlocked\n", static_cast<int>(ev.value) + 1);
        sess.gameMenu.Update(MenuData(sess, data.mode));
        break;
    default:
        return false;
    }
    if (MenuEventWritesProfile(ev.kind))
        SaveProfile(sess);
    return true;
}

// CPU time of the parts of one StepWorldStreaming call.
struct WorldStreamingTimes
{
    uint32_t terrainUs = 0;
    uint32_t sectorUs = 0;
    uint32_t listUs = 0; // the part of sectorUs for the list of the props
    uint32_t physicUs = 0;
    bool collisionRebuilt = false;
    uint32_t markerUs = 0;
};

// Terrain and road recentering plus USA1 sector streaming around the vehicle, once per fixed tick.
// What is in memory of the world here, to compare two ways of getting to the same place.
static void LogWorld(const IngameSession& sess, const char* name)
{
    const Usa1StreamTelemetry& t = sess.usa1Streamer.telemetry();
    const GroundDrawStats ground = sess.ground.Stats();
    const VegetationDrawStats plants = sess.vegetation.Stats();
    const Vec3f& at = sess.vehState.position;
    LOG("WORLD %s: event=%u at %.2f %.2f %.2f; cells=%u nodes=%u refs=%u archives=%u meshes=%u (%u KiB) bitmaps=%u (%u KiB) sub=%u KiB; "
        "colliders=%u; ground tiles=%u resident=%u missing=%u; plants=%u missing=%u; heap=%u KiB\n",
        name, static_cast<unsigned>(sess.activeEventIdx), static_cast<double>(at.x), static_cast<double>(at.y),
        static_cast<double>(at.z), static_cast<unsigned>(t.activeSeadCells), static_cast<unsigned>(t.activeSeadNodes),
        static_cast<unsigned>(t.activeWorldRefs), static_cast<unsigned>(t.loadedSubArchives),
        static_cast<unsigned>(t.streamedMeshesLoaded), static_cast<unsigned>(t.residentMeshBytes / 1024u),
        static_cast<unsigned>(t.streamedBitmapsLoaded), static_cast<unsigned>(t.residentBitmapBytes / 1024u),
        static_cast<unsigned>(t.residentSubArchiveBytes / 1024u), static_cast<unsigned>(sess.usa1PhysicWorld.colliders.size()),
        static_cast<unsigned>(ground.tiles), static_cast<unsigned>(ground.residentTiles),
        static_cast<unsigned>(ground.missingTiles), static_cast<unsigned>(plants.plants),
        static_cast<unsigned>(plants.missingTiles), static_cast<unsigned>(mallinfo().uordblks / 1024));
}

// While the window picture is taken. True in the first frame of it.
static bool HoldForSnap(PadScript* script)
{
    static int frames = 0;
    const std::string done = "ux0:data/fuelgx/refview_shot_" + script->name();
    const bool first = frames++ == 0;
    if (first)
        LOG("REFVIEW SHOW %s\n", script->name().c_str());
    if (VitaFileExists(done.c_str()) || frames > 1800)
    {
        sceIoRemove(done.c_str());
        script->SnapTaken();
        frames = 0;
    }
    return first;
}

static float FlybyGround(void* user, float x, float z)
{
    float y = 0.0f;
    SampleMarkerHeight(*static_cast<const WorldTerrain*>(user), x, z, &y);
    return y;
}

// Once per simulation tick
static void StepWorldStreaming(Renderer* r, IngameSession& sess, uint32_t tick, WorldStreamingTimes* timesOut = nullptr)
{
    // Except after a jump the work is spread: the list of the props, what is near, and a little to load in every frame.
    constexpr uint32_t kStep = 15u, kListPhase = 7u, kUploadBytesPerFrame = 96u * 1024u;
    static tune::Tunable listAhead("listahead", 1); // 0: what is near is listed after the wait for the submit thread
    perf::Mark(perf::kSecUpdate);
    uint32_t aheadUs = 0u;
    if (listAhead.get() > 0 && (tick % kStep) == 0u)
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        sess.usa1Streamer.PrepareUpdate(sess.vehState.position.x, sess.vehState.position.z);
        aheadUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
        perf::Mark(perf::kSecStream);
    }
    FinishSubmit();
    const perf::SectionScope part(perf::kSecStream, perf::kSecJoin);
    constexpr float kWorldTick = 1.0f / 60.0f;
    WorldStreamingTimes times;
    const bool stepped = sess.usa1Streamer.IsOpen() && (tick % kStep) == 0u;
    if (HasRetainedRoadNetwork(sess.terrain) && (tick % 20u) == 0u)
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        bool recentered = false;
        UpdateContinentalTerrain(&sess.terrain, &sess.terrainJob, sess.vehState.position, 850.0f, &sess.terrainOpts, true, &recentered);
        if (recentered)
            ++sess.usa1TerrainRecenterCount;
        times.terrainUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
    }
    if ((tick % 30u) == 10u)
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        if (sess.hasRaceCourse)
            SnapCourseToTerrainSurface(sess.terrain, &sess.activeCourse);
        times.markerUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
    }
    const RaceSession& race = sess.raceSession;
    const bool raceRuns = sess.hasRaceCourse && (race.phase == RacePhase::Countdown || race.phase == RacePhase::Racing);
    sess.usa1Streamer.SetRaceGate(raceRuns ? static_cast<int32_t>(race.nextGateIndex) : -1);
    StepWorldFlyby(&sess.flyby, sess.chaseCam.eye, sess.chaseCam.forward, kWorldTick, &FlybyGround, &sess.terrain);
    sess.usa1Streamer.SetFlyby(sess.flyby.flying ? &sess.flyby.world : nullptr);
    if (sess.usa1Streamer.IsOpen())
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        const Vec3f& at = sess.vehState.position;
        const bool step = (tick % kStep) == 0u, jump = step && sess.usa1Streamer.IsJump(at.x, at.z);
        if (jump)
            times.listUs = UpdateSectors(sess, at, sess.chaseCam.eye);
        else if (step)
            sess.usa1Streamer.UpdateAtPosition(at.x, at.z);
        else if ((tick % kStep) == kListPhase)
            times.listUs = UpdateProps(sess, at, sess.chaseCam.eye);
        if (!step)
            sess.usa1Streamer.PumpReader();
        sess.usa1Streamer.UploadActiveSectorsToGxm(r, jump ? UINT32_MAX : kUploadBytesPerFrame);
        const uint64_t t1 = platform::GetProcessTimeMicros();
        times.sectorUs = static_cast<uint32_t>(t1 - t0) + aheadUs;
        const bool built = sess.usa1PhysicBuilder.Update(sess.usa1Streamer, tick == 0u || jump, &sess.usa1PhysicWorld);
        if (built)
        {
            ApplyMovedObjects(sess); // what broke during the build stays broken
            times.collisionRebuilt = true;
        }
        if (!built && sess.placedCollidersSerial != sess.usa1Streamer.placedCollidersSerial())
        {
            SetPlacedColliders(sess.usa1Streamer, &sess.usa1PhysicWorld);
            ApplyMovedObjects(sess);
        }
        sess.placedCollidersSerial = sess.usa1Streamer.placedCollidersSerial();
        times.physicUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t1);
    }
    perf::AddColumn(perf::kColTerrain, times.terrainUs);
    perf::AddColumn(perf::kColSector, times.sectorUs);
    perf::AddColumn(perf::kColPhysic, times.physicUs);
    perf::AddColumn(perf::kColPropList, times.listUs);
    perf::AddColumn(perf::kColPropTake, times.listUs != 0u ? sess.props.TakeMicros() : 0u);
    const Usa1StepTimes& step = sess.usa1Streamer.stepTimes();
    if (stepped)
    {
        perf::AddColumn(perf::kColNear, step.nodes + step.meshes + step.textures);
        perf::AddColumn(perf::kColPlaced, step.placed);
        perf::AddColumn(perf::kColArchives, step.archives);
    }
    perf::AddColumn(perf::kColUpload, step.upload);
    perf::AddColumn(perf::kColStream, times.terrainUs + times.markerUs + times.sectorUs + times.physicUs);
    if (timesOut)
        *timesOut = times;
}

tune::Tunable gStillTime("stilltime", 0); // 1: wind, clouds, exposure and water stand still, to compare two builds

float NextAnimSec(const IngameSession& sess, float dt)
{
    return gStillTime.get() > 0 ? 100.0f : sess.runtimeAnimSec + (dt > 0.0f ? dt : 1.0f / 60.0f);
}

// The tiles of plants and ground for a viewer at `eye`. The time before the call belongs to `before`.
void UpdateTiles(IngameSession& sess, const Vec3f& eye, float animSec, perf::Section before)
{
    perf::Mark(before);
    if (!perf::Off(perf::kVegetation))
    {
        sess.vegetation.Update(eye, animSec); // first: the ground tiles ask for the light under the trees
        perf::AddColumn(perf::kColVeg, sess.vegetation.Stats().updateMicros);
    }
    perf::Mark(perf::kSecVegUpdate);
    if (!perf::Off(perf::kGround))
    {
        sess.ground.Update(eye);
        perf::AddColumn(perf::kColGround, sess.ground.Stats().updateMicros);
    }
    perf::Mark(perf::kSecGroundUpdate);
}

tune::Tunable gTileAhead("tileahead", 0); // 1: the tiles of a picture while the submit thread still works on the one before

// Before the wait for the submit thread, with the camera of the picture that comes. Only where DrawIngameFrame takes that camera
// as it is, and where no tile has to be waited for (a jump).
void StepTilesAhead(IngameSession& sess, float dt)
{
    sess.tilesAhead = false;
    const bool count = sess.countCamera && sess.hasRaceCourse && sess.raceSession.phase == RacePhase::Countdown;
    if (gTileAhead.get() <= 0 || count || sess.rtcPlayer.active || sess.raceEnd.running || sess.gameMenu.isOpen() || sess.jump.go ||
        sess.jump.cover > 0.0f || !sess.vegetation.CanUpdateAhead(sess.chaseCam.eye) || !sess.ground.CanUpdateAhead(sess.chaseCam.eye))
        return;
    sess.tilesAhead = true;
    sess.tilesAheadEye = sess.chaseCam.eye;
    UpdateTiles(sess, sess.chaseCam.eye, NextAnimSec(sess, dt), perf::kSecUpdate);
}

// One tick of a drive. The streaming waits until the picture before is through; the sounds need nothing of it and fill that
// time (`soundfirst` 0: after it).
static void StepSoundAndStreaming(Renderer* r, IngameSession& sess, uint32_t tick, float dt, bool sound)
{
    static tune::Tunable soundFirst("soundfirst", 1);
    const auto sounds = [&] {
        StepVehicleSounds(sess, dt);
        StepMusic(sess, dt);
    };
    const bool first = soundFirst.get() > 0;
    if (sound && first)
        sounds();
    StepTilesAhead(sess, dt);
    StepWorldStreaming(r, sess, tick);
    if (sound && !first)
        sounds();
}

// Detail of the placed world objects (world_lod.h).
tune::Tunable gLodScale("lodscale", 100); // percent of the distances of the original for coarser parts and fading out
// Percent of the original's distances for the coarser parts alone, 0: as lodscale. Objects fade out where they did (docs/PROPS.md).
tune::Tunable gObjLod("objlod", 0);
// Triangles a picture may spend on parts that keep their gloss and colour where objlod or objauto want a coarser one (KeepLook).
tune::Tunable gKeepLook("keeplook", 0);
tune::Tunable gObjView("objview", static_cast<int>(kObjectViewDistance)); // metres: view distance of ordinary objects
// Metres: view distance of the objects that still have objfarpx pixels of projected radius there (0: objview for all).
tune::Tunable gObjFar("objfar", 0);
tune::Tunable gObjFarPx("objfarpx", 8);
constexpr float kDetailViewMeters = 300.0f;                              // the detail step's: Performance's
tune::Tunable gObjMinPx("objminpx", static_cast<int>(kMinProjectedRadiusPixels)); // smallest projected radius in pixels
tune::Tunable gObjHeavyPx("objheavypx", 0); // the same for what has kHeavyTriangles (600) or more, which fades there; 0: as objminpx
// Tenths of a pixel: smallest projected radius of opponents, traffic and the Maverick, and of their drivers. They have no simpler level.
tune::Tunable gVehMinPx("vehminpx", 0);
tune::Tunable gBlendFar("blendfar", 0); // > 0: metres beyond which translucent world submeshes are skipped (0 = retail)

tune::Tunable gHeadlight("headlights", 1);  // 0: no beams, lamps still glow; 2: the light pass even if nothing reads it
// Percent of the lamps' light while the sun is still above the horizon. On the PC the lamps burn at 21:00 but light nothing
// (docs/VEHICLE_EFFECTS.md, "Headlight beams").
tune::Tunable gHeadDusk("headdusk", 0);
// 1: only draws that reach into the beam (and within headrange) take the night forms of the fast pairs.
tune::Tunable gHeadCull("headcull", 1);
tune::Tunable gFilm("film", 0); // refview drives: a picture every this many steps, names <drive>_000 and on
uint32_t g_headCullAll = 0u, g_headCullLit = 0u; // headcull: draws with a night form, and those that took it
tune::Tunable gHeadRange("headrange", 0);   // > 0: metres beyond which nothing is lit (0: as far as the light reaches)

// What stands in the beams, drawn a second time into the headlights' light buffer (headlights.h): ground, world objects,
// the vehicles and the player's driver. Vegetation and water are left out and read the light of what lies behind them.
void EnqueueHeadlightPass(Renderer* r, IngameSession& sess, const HeadlightLamps& lamps, float strength,
                          const ChaseCameraState& cam, const WorldCullView& cullView, IngameFrameStats* st)
{
    const float range = gHeadRange.get() > 0 ? static_cast<float>(gHeadRange.get()) : HeadlightRange();
    WorldCullView view = MakeHeadlightCullView(lamps, range, static_cast<float>(kScreenH));
    view.eye = cullView.eye; // the levels of detail of the main view, so that the same surfaces are drawn
    view.forward = cullView.forward;
    view.viewDistance = range;
    view.lodScale = cullView.lodScale;
    view.largeLodScale = cullView.largeLodScale;
    view.lookRoom = cullView.lookRoom;
    if (!BeginHeadlightPass(lamps, strength, cam.cameraWorldMatrix, cam.projMatrix))
        return;
    const uint32_t before = r->GetQueuedItemCount();
    QueueItem& q = CurrentQueueItem();
    q.setKind(1u);
    q.setSort(1u, 0u, 0u);
    q.setVariant(RetailSceneVariant());
    q.setFeatureMaskOr(0u);
    q.setFeatureMaskAnd(0xFFFFu);
    q.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
    q.setDepthKey(25.0f);
    q.setTargetDescriptor(0u);
    SetGeometryCategory(GeometryCategory::Terrain);
    if (!perf::Off(perf::kGround))
        sess.ground.EnqueueLit(cullView, view, range);
    SetGeometryCategory(GeometryCategory::World);
    if (sess.usa1DrawOverlay && sess.usa1Streamer.IsOpen() && !perf::Off(perf::kWorld))
        sess.usa1Streamer.EnqueueStreamedWorldDraws(r, view, range, nullptr);
    else if (sess.hasIngameWorld)
    {
        const bool hadSkybox = sess.ingameWorldPack.hasSkybox;
        sess.ingameWorldPack.hasSkybox = false;
        EnqueueWorldDraws(r, sess.ingameWorldPack, view, range, nullptr);
        sess.ingameWorldPack.hasSkybox = hadSkybox;
    }
    SetGeometryCategory(GeometryCategory::Vehicle);
    UploadRetailLight(r, sess.weatherOut.light);
    // The player's vehicle and driver get next to no light (they are behind the lamps) but hide the ground behind them.
    q.setKind(1u);
    q.setSort(1u, 0u, 0u);
    q.setVariant(6u);
    q.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
    q.setDepthKey(5.0f);
    q.setTargetDescriptor(0u);
    const uint32_t vCount = static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
    const VehicleModel* playerModel = GetActivePlayerModel(sess);
    uint32_t subs = 0u;
    if (sess.usePlayerVehSlot && !sess.playerVehSlot.catalog.vehicles.empty())
        EnqueuePlayerVehicleSlotDraws(r, sess.playerVehSlot, sess.vehState, SolidUiMaterial(), &subs, 0u, false, true);
    else if (vCount > 0u)
        EnqueueVehicleDraws(r, sess.vehCatalog, sess.selectedVehicle, sess.vehState, sess.vehScene, sess.vehGpu,
                            SolidUiMaterial(), &subs, 0u, false, true);
    if (sess.pilotOutfitPlayer.gpuUploaded && playerModel != nullptr)
        EnqueuePilotDraws(r, sess.pilotOutfitPlayer, *playerModel, sess.vehState, &sess.pilots[0], SolidUiMaterial(),
                          &subs, false, true, &sess.pilotSkins);
    const auto lit = [&](uint32_t modelIdx, const VehicleState& vs) {
        if (!vCount || !SphereInView(view, vs.position, 4.0f) || Distance(vs.position, cam.eye) > range)
            return;
        uint32_t n = 0u;
        const DpcScene* scene;
        const GxmUploadedScene* gpu;
        ComputerVehicleScene(sess, modelIdx % vCount, &scene, &gpu);
        EnqueueVehicleDraws(r, sess.vehCatalog, modelIdx % vCount, vs, *scene, *gpu, SolidUiMaterial(), &n, 0u, false, true);
    };
    if (sess.hasRaceCourse && sess.aiRacePack.initialized)
        for (uint32_t ai = 0u; ai < std::min(sess.aiRacePack.activeCount, kMaxAiOpponents); ++ai)
            if (sess.aiRacePack.opponents[ai].active)
                lit(sess.aiRacePack.opponents[ai].vehicleModelIdx, sess.aiRacePack.opponents[ai].vehState);
    if (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized)
        for (uint32_t ti = 0u; ti < kMaxHubTrafficVehicles; ++ti)
            if (sess.hubTrafficPack.vehicles[ti].active)
                lit(sess.hubTrafficPack.vehicles[ti].vehicleModelIdx, sess.hubTrafficPack.vehicles[ti].vehState);
    gxm::InvalidateStateBlock(19u);
    SetGeometryCategory(GeometryCategory::Other);
    EndHeadlightPass();
    st->headlightDraws = r->GetQueuedItemCount() - before;
}

// The objective of the navigator: the next gate or truck of the race, or the target pinned on the map.
bool GpsObjective(const IngameSession& sess, Vec3f* out)
{
    if (sess.rtcPlayer.active)
        return false;
    if (!sess.hasRaceCourse)
    {
        *out = sess.menuState.gpsPinPos;
        return sess.menuState.gpsPinActive;
    }
    return RaceGpsObjective(sess.raceSession, sess.activeCourse, out);
}

// The way the computer drivers take, which the GPS shows in a race; not when the player hunts trucks.
bool RaceTrack(const IngameSession& sess, RouteTrack* out)
{
    const AiCorridorPath& path = sess.aiRacePack.corridor;
    if (!sess.hasRaceCourse || sess.raceSession.ruleMode == ChallengeRuleMode::SeekAndDestroy || !path.valid ||
        path.gateWaypointIndices.empty() || path.gateWaypointIndices.size() != sess.activeCourse.GatesPerLap())
        return false;
    *out = {path.points.data(), path.points.size(), path.gateWaypointIndices.data(), path.gateWaypointIndices.size(),
            path.isClosedLoop, !sess.activeCourse.trackCurves.empty()};
    return true;
}

void UpdateGpsGuide(IngameSession& sess)
{
    const uint64_t began = sceKernelGetProcessTimeWide();
    const float dt = std::min(0.1f, std::max(0.0f, sess.runtimeAnimSec - sess.gpsAt));
    sess.gpsAt = sess.runtimeAnimSec;
    sess.gpsRouteXZ.clear();
    sess.gpsArrows = 0u;
    Vec3f target;
    if (!GpsObjective(sess, &target))
    {
        sess.gpsGuide.Clear();
        return;
    }
    if (!sess.gpsRoads)
        sess.gpsRoads = MakeTerrainRouteRoads(sess.terrain);
    const Vec3f at = sess.vehState.position;
    RouteTrack track;
    if (RaceTrack(sess, &track))
        sess.gpsGuide.UpdateRace(sess.gpsRoads.get(), {at.x, at.z}, track,
                                 {sess.raceSession.nextGateIndex, sess.raceSession.currentLap, sess.raceSession.totalLaps}, dt);
    else
        sess.gpsGuide.Update(sess.gpsRoads.get(), {at.x, at.z}, {target.x, target.z}, dt);
    // The small map shows 300 m of it, as the original's (30 points, 10 m apart: 0x004A2250)
    float shown = 0.0f;
    RouteVec last;
    for (const RouteVec& p : sess.gpsGuide.Ahead())
    {
        if (!sess.gpsRouteXZ.empty())
            shown += std::hypot(p.x - last.x, p.z - last.z);
        last = p;
        sess.gpsRouteXZ.push_back(p.x);
        sess.gpsRouteXZ.push_back(p.z);
        if (shown >= 300.0f)
            break;
    }
    sess.peakGpsRoutePoints = std::max(sess.peakGpsRoutePoints, static_cast<uint32_t>(sess.gpsRouteXZ.size() / 2u));
    const GameOptionsState& options = sess.menuState.options;
    if (!options.navigatorShown || !options.navigator3dEnabled)
        return; // only the small map shows the route
    RouteChevron chevrons[kRouteChevrons];
    const float heading = sess.vehState.headingRad;
    const uint64_t routed = sceKernelGetProcessTimeWide();
    sess.gpsArrows = sess.gpsGuide.Chevrons({std::sin(heading), std::cos(heading)}, chevrons);
    for (uint32_t i = 0u; i < sess.gpsArrows; ++i)
    {
        const RouteChevron& c = chevrons[i];
        float y = at.y;
        const uint64_t begin = sceKernelGetProcessTimeWide();
        SampleMarkerHeight(sess.terrain, c.at.x, c.at.z, &y);
        const uint64_t high = sceKernelGetProcessTimeWide();
        float water = 0.0f;
        bool loaded = false;
        if (SampleMarkerWater(sess.terrain, c.at.x, c.at.z, &water, &loaded))
            y = std::max(y, water);
        const uint64_t end = sceKernelGetProcessTimeWide();
        if (end - begin > 5000u)
            LOG("GPS SLOW: arrow %u at %.0f %.0f, height %u us, water %u us, ground loaded %d\n", static_cast<unsigned>(i),
                static_cast<double>(c.at.x), static_cast<double>(c.at.z), static_cast<unsigned>(high - begin),
                static_cast<unsigned>(end - high), loaded ? 1 : 0);
        sess.gpsArrowAt[i] = {c.at.x, y + 7.5f, c.at.z}; // the height of the original's 3D route (0x004BC355)
        sess.gpsArrowDir[i] = {c.forward.x, 0.0f, c.forward.z};
    }
    const uint64_t done = sceKernelGetProcessTimeWide();
    if (done - began > 5000u)
        LOG("GPS SLOW: route %u us, arrows %u us\n", static_cast<unsigned>(routed - began), static_cast<unsigned>(done - routed));
}

// The helicopter of the flight before a race or to a heliport, loaded for as long as the flight runs, and the player's
// vehicle where it holds it: moved while the frame is drawn, put back afterwards.
static bool HelicopterFlight(const RtcCutscenePlayer& p)
{
    return p.active && p.hasLoadedScene &&
           (p.kind == RtcCutsceneKind::RaceStart || p.kind == RtcCutsceneKind::HeliportAirlift);
}

struct RaceFlightFrame
{
    IngameSession& sess;
    const Vec3f place, left, up, forward;
    RaceFlightPose pose;
    bool active = false;

    RaceFlightFrame(Renderer* r, IngameSession& s)
        : sess(s), place(s.vehState.position), left(s.vehState.left), up(s.vehState.up), forward(s.vehState.forward)
    {
        const bool flying = HelicopterFlight(s.rtcPlayer);
        const bool sounding = s.flightSound.held();
        const bool started = s.flightSound.trackPlayed();
        s.flightSound.Step(s.audioMixer, s.soundBank, flying, flying ? s.rtcPlayer.timeSec : 0.0f,
                           "ux0:data/fuel/RTC/TELEPORT_HELICO.DPC");
        if (flying && !started && s.flightSound.trackPlayed())
            LOG("RACE flight sound from %.2f s, sample bank %u KiB\n", static_cast<double>(s.rtcPlayer.timeSec),
                static_cast<unsigned>(s.soundBank.Stats().adpcmBytes / 1024u));
        else if (sounding && !s.flightSound.held())
            LOG("RACE flight sound ended, sample bank %u KiB\n", static_cast<unsigned>(s.soundBank.Stats().adpcmBytes / 1024u));
        if (!flying)
        {
            s.usa1Streamer.SetFlightDust(false, Mat4());
            if (s.flightHelicopter.built || s.flightHelicopter.failed)
                ReleaseGxmFlightHelicopter(r, &s.flightHelicopter);
            return;
        }
        if (!s.flightHelicopter.built && !s.flightHelicopter.failed)
        {
            const struct mallinfo before = mallinfo();
            s.flightHelicopter.failed = !BuildGxmFlightHelicopter(r, &s.flightHelicopter,
                                                                  "ux0:data/fuel/RTC/TELEPORT_HELICO.DPC", kHandleBaseFlight);
            LOG("RACE flight helicopter %s, %u submeshes, heap %+d KiB, arena %u -> %u KiB\n",
                s.flightHelicopter.failed ? "not loaded" : "loaded",
                static_cast<unsigned>(s.flightHelicopter.gpu.submeshes.size()),
                static_cast<int>(mallinfo().uordblks - before.uordblks) / 1024,
                static_cast<unsigned>(before.arena / 1024), static_cast<unsigned>(mallinfo().arena / 1024));
        }
        Mat4 dust = {};
        const bool dusty = EvaluateFlightEffect(s.rtcPlayer, kFlightDustEffect, &dust);
        s.usa1Streamer.SetFlightDust(dusty, dust);
        active = EvaluateRaceFlight(s.rtcPlayer, &pose);
        if (active)
        {
            s.vehState.position = {place.x + pose.vehicleOffset.x, place.y + pose.vehicleOffset.y,
                                   place.z + pose.vehicleOffset.z};
            FlightVehicleAxes(pose, &s.vehState.left, &s.vehState.up, &s.vehState.forward);
        }
    }
    ~RaceFlightFrame()
    {
        sess.vehState.position = place;
        sess.vehState.left = left;
        sess.vehState.up = up;
        sess.vehState.forward = forward;
    }
    // What the ropes hold: the vehicle's size, at the hook.
    FlightLoad Load() const
    {
        const VehicleState& v = sess.vehState;
        Vec3f size = {1.6f, 1.5f, 3.0f};
        if (sess.usePlayerVehSlot && !sess.playerVehSlot.catalog.vehicles.empty())
            size = sess.playerVehSlot.catalog.vehicles[0].dimensions;
        return {{place.x + pose.hookOffset.x, place.y + pose.hookOffset.y, place.z + pose.hookOffset.z},
                v.left, v.up, v.forward, size};
    }
};

// Lets the player's vehicle sink into its springs. The game stands still during the flight over the start, and the camera of
// "3" looks from 50 m along the vehicle's axis: a bike not yet settled lifts it by 1.5 m.
void SettleOnGrid(IngameSession& sess)
{
    const RetailSurfaceSource surfaces = SessionSurfaces(sess);
    VehicleInput held;
    held.handbrake = true;
    static VehicleStepBatch batch;
    for (int i = 0; i < 30; ++i)
    {
        batch.AddDriven(kObstaclePlayer, &sess.vehState, GetActivePlayerModel(sess), GetActivePlayerSpec(sess), held,
                        &TerrainQueryCallback, &sess.terrain, &surfaces);
        batch.Run(kFixedDt);
    }
    sess.vehState.retail.touchCount = 0;
}

// The camera of "3, 2, 1" in place of the player's view. Returns the length of its radial blur, 0 outside the count.
float ApplyRaceCountCamera(IngameSession& sess, ChaseCameraState* cam)
{
    if (!sess.countCamera || !sess.hasRaceCourse || sess.rtcPlayer.active ||
        sess.raceSession.phase != RacePhase::Countdown)
        return 0.0f;
    const VehicleState& veh = sess.vehState;
    Vec3f at = {veh.position.x, veh.position.y + 0.7f, veh.position.z};
    if (veh.retail.ready) // the centre of mass, moved as far as collisions moved the vehicle
        at = {veh.retail.position[0] + veh.position.x - veh.retailSeen.position.x,
              veh.retail.position[1] + veh.position.y - veh.retailSeen.position.y,
              veh.retail.position[2] + veh.position.z - veh.retailSeen.position.z};
    const RaceCountShot shot =
        EvaluateRaceCountCamera(at, veh.forward, veh.left, kRaceCountdownSec - sess.raceSession.countdownRemainingSec);
    const float eye[3] = {shot.eye.x, shot.eye.y, shot.eye.z};
    bool onObject = false;
    cam->eye = {shot.eye.x, std::max(shot.eye.y, CameraGroundHeight(&sess, eye, &onObject) + 0.5f), shot.eye.z};
    cam->target = shot.target;
    cam->rollRad = shot.rollRad;
    cam->fovDeg = RetailVerticalFovDeg(shot.fov43Deg);
    RebuildChaseCameraMatrices(cam);
    return shot.blur;
}

// The film after the finish in place of the player's view.
void ApplyRaceEndCamera(const IngameSession& sess, ChaseCameraState* cam)
{
    RtcCameraPose pose;
    if (sess.rtcPlayer.active || !EvaluateRaceEndCamera(sess.raceEnd, sess.raceEndFilm, &pose))
        return;
    pose.nearZ = cam->nearZ;
    pose.farZ = cam->farZ;
    ApplyRtcPoseToChaseCamera(pose, nullptr, cam);
}

// The world goes on under the pages of the result. Nothing here counts: result, reward, statistics and save belong to the
// step of the finish.
float g_refPutBack = -1.0f; // moment of the film a reference picture shows, below 0: none

// Moment of the film over the way back onto the track, below 0 when there is none.
float PutBackTime(const IngameSession& sess)
{
    return g_refPutBack >= 0.0f ? g_refPutBack : sess.putBackClock.Time(sess.vehState.recovery);
}

// The film over the way back onto the track, once a picture before the world's steps: its sound, and whether the world
// stands still because the new place loads (PutBackClock).
bool HoldPutBack(IngameSession& sess, float dt)
{
    const VehicleRecovery& back = sess.vehState.recovery;
    if (back.active && back.time == 0.0f)
    {
        sess.putBackMicros = 0u;
        LOG("PUTBACK begins at %.1f %.1f %.1f, %.1f m/s, sound %s\n", static_cast<double>(sess.vehState.position.x),
            static_cast<double>(sess.vehState.position.y), static_cast<double>(sess.vehState.position.z),
            static_cast<double>(sess.vehState.speedMps), sess.soundBank.Ready(sess.putBackSound) ? "ready" : "missing");
    }
    if (!back.active)
        sess.putBackHeard = false;
    else if (!sess.putBackHeard && sess.soundBank.Ready(sess.putBackSound))
    {
        sess.putBackHeard = true;
        AudioMixer::Batch batch(&sess.audioMixer);
        VoiceId right = kInvalidVoiceId;
        sess.soundBank.Play(batch, sess.putBackSound, false, 1.0f, 1.0f, 0.0f, &right);
    }
    const float waited = sess.putBackClock.waited();
    const bool holds = sess.putBackClock.Hold(back, dt, sess.ground.Stats().missingTiles + sess.vegetation.Stats().missingTiles != 0u);
    if (!holds && waited > 0.0f && sess.putBackClock.waited() > waited)
        LOG("PUTBACK to %.1f %.1f %.1f at %.1f m/s; the world stood still for %.2f s, still missing ground=%u plants=%u; film %u draws, longest %u us\n",
            static_cast<double>(sess.vehState.position.x), static_cast<double>(sess.vehState.position.y),
            static_cast<double>(sess.vehState.position.z), static_cast<double>(sess.vehState.speedMps),
            static_cast<double>(sess.putBackClock.waited()), static_cast<unsigned>(sess.ground.Stats().missingTiles),
            static_cast<unsigned>(sess.vegetation.Stats().missingTiles), static_cast<unsigned>(sess.putBackDraws),
            static_cast<unsigned>(sess.putBackMicros));
    return holds;
}

void StepRaceEnding(IngameSession& sess, int steps)
{
    const RetailSurfaceSource surfaces = SessionSurfaces(sess);
    const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
    VehicleInput braking;
    braking.raceEnding = true;
    for (int i = 0; i < steps; ++i)
    {
        StepSessionVehicles(sess, braking, computerVehicles, kFixedDt);
        StepDisaster(sess, kFixedDt);
        StepSessionCamera(sess);
        StepFallingWeather(sess, kFixedDt);
        StepSessionEffects(sess, surfaces, kFixedDt);
        StepSessionPilots(sess, kFixedDt);
        if (sess.putBackClock.Stops(sess.vehState.recovery))
            break;
    }
}

// What is solid within 60 m of the car and in view, but not drawn (solid_check.h). `solidcheck` N: every N pictures, a line for
// each thing that comes nearer than 60, 30, 15 and 8 m unseen, and the sums every 100 checks.
tune::Tunable gSolidCheck("solidcheck", 0);

void CheckSolids(IngameSession& sess, const WorldCullView& view)
{
    using solid_check::Fate;
    static std::unordered_map<uint64_t, uint32_t> told;
    static uint32_t sums[2][solid_check::kFates][4] = {}, checks = 0u;
    static std::vector<uint32_t> near;
    static VegetationTrunk trunks[256];
    const solid_check::Notes& notes = *solid_check::g_notes;
    const Vec3f& car = sess.vehState.position;
    const auto tell = [&](uint64_t key, bool plant, Fate fate, const Vec3f& at, float radius, const char* what, uint32_t object) {
        const float metres = std::max(hypotf(at.x - car.x, at.z - car.z) - radius, 0.0f);
        const uint32_t ring = metres < 8.0f ? 3u : metres < 15.0f ? 2u : metres < 30.0f ? 1u : 0u;
        ++sums[plant ? 1 : 0][static_cast<uint32_t>(fate)][ring];
        if (fate == Fate::Drawn || fate == Fate::OutOfView)
            return;
        uint32_t& rings = told[key];
        if (rings & (1u << ring))
            return;
        rings |= 1u << ring;
        LOG("SOLID %s, %s: %.0f m from the car, %.0f m from the eye, at %.1f %.1f %.1f, radius %.2f, node %08x, object %08x\n",
            what, solid_check::FateName(fate), static_cast<double>(metres), static_cast<double>(Distance(at, view.eye)),
            static_cast<double>(at.x), static_cast<double>(at.y), static_cast<double>(at.z), static_cast<double>(radius),
            static_cast<unsigned>(key), static_cast<unsigned>(object));
        if (!plant && (fate == Fate::NotLoaded || fate == Fate::NotListed))
        {
            char why[256];
            sess.usa1Streamer.DescribeMissing(object, why, sizeof(why));
            LOG("SOLID   %08x: %s\n", static_cast<unsigned>(key), why);
        }
    };
    const uint32_t count = sess.vegetation.CollectTrunks(car, 60.0f, trunks, 256u);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const VegetationTrunk& t = trunks[i];
        const bool bush = t.layer == VegetationLayer::Bushes;
        const uint64_t key = solid_check::PlantKey(t.foot.x, t.foot.z, bush);
        const auto found = notes.plants.find(key);
        const Fate fate = found != notes.plants.end() ? found->second : Fate::OutOfView; // its tile is out of view
        if (SphereInView(view, {t.foot.x, t.foot.y + 1.0f, t.foot.z}, 1.0f))
            tell(key, true, fate, t.foot, t.radius, bush ? "bush" : "tree", 0u);
    }
    const PhysicWorldIndex& world = ActivePhysicWorld(sess);
    QueryWorldCollidersNear(world, car.x, car.z, 60.0f, &near);
    for (const uint32_t index : near)
    {
        const OrientedBox3D& box = world.colliders[index];
        if ((box.isTriggerOrVolume && box.mesh < 0) || !SphereInView(view, box.center, box.boundingRadius))
            continue;
        const auto found = notes.nodes.find(box.sourceNodeLinkId);
        const Fate fate = found != notes.nodes.end() ? found->second : Fate::NotListed;
        const WorldNode* node = nullptr;
        const DpcLod* lod = nullptr;
        sess.usa1Streamer.FindObject(box.sourceNodeLinkId, &node, &lod);
        const bool placed = index + world.placedColliders >= world.colliders.size();
        tell(box.sourceNodeLinkId, false, fate, box.center, box.boundingRadius,
             placed ? (box.prop == PropKind::Fixed ? "prop" : "prop that breaks or moves")
                    : (box.prop == PropKind::Fixed ? "map object" : "map object that breaks or moves"),
             node ? node->objectLinkId : 0u);
        if (fate == Fate::NotListed)
        {
            float ground = 0.0f;
            SampleTerrainHeight(sess.terrain, box.center.x, box.center.z, &ground, nullptr, nullptr);
            LOG("SOLID   %08x: half size %.2f %.2f %.2f, mesh %d, %.1f m over the ground, node flags %08x\n",
                static_cast<unsigned>(box.sourceNodeLinkId), static_cast<double>(box.halfExtents.x),
                static_cast<double>(box.halfExtents.y), static_cast<double>(box.halfExtents.z), static_cast<int>(box.mesh),
                static_cast<double>(box.center.y - ground), node ? static_cast<unsigned>(node->flags) : 0u);
        }
    }
    if (++checks % 100u != 0u)
        return;
    for (uint32_t p = 0u; p < 2u; ++p)
        for (uint32_t f = 0u; f < solid_check::kFates; ++f)
            if (sums[p][f][0] + sums[p][f][1] + sums[p][f][2] + sums[p][f][3] > 0u)
                LOG("SOLID sum %s %s: %u within 8 m, %u within 15, %u within 30, %u within 60\n", p ? "plants" : "objects",
                    solid_check::FateName(static_cast<Fate>(f)), static_cast<unsigned>(sums[p][f][3]), static_cast<unsigned>(sums[p][f][2]),
                    static_cast<unsigned>(sums[p][f][1]), static_cast<unsigned>(sums[p][f][0]));
    std::memset(sums, 0, sizeof(sums));
}

void DrawIngameFrame(Renderer* r, RendererZBase* rz, IngameSession& sess, float dt, IngameFrameStats* outStats)
{
    perf::Mark(perf::kSecUpdate);
    FinishSubmit();
    perf::Mark(perf::kSecJoin);
    WritePlayerVehicleDents(&sess.playerVehSlot);
    sess.startBackdrop = 0.0f; // the camp menu is left
    const RaceFlightFrame flight(r, sess);
    r->Virtual5();
    SetDefaultBitmap(DefaultRadiosityBitmap());
    SetDefaultMaterial(SolidUiMaterial());
    const bool tilesAhead = sess.tilesAhead;
    sess.tilesAhead = false;
    const float animBefore = sess.runtimeAnimSec;
    sess.runtimeAnimSec = NextAnimSec(sess, dt);
    if (gStillTime.get() > 0)
        dt = 0.0f;
    SetVehicleHeadlights(IsHeadlightHour(sess.weatherState.timeOfDayHours));

    // 1. CameraGame_G (or active RtcCutscenePlayer sweep) -> RendererZBase::viewports[0] -> GxmRenderer::SetupViewport.
    ChaseCameraState renderCam = sess.chaseCam;
    if (sess.rtcPlayer.active)
    {
        RtcCameraPose rtcPose = {};
        rtcPose.valid = true;
        rtcPose.eye = sess.rtcOut.eye;
        rtcPose.target = sess.rtcOut.target;
        rtcPose.up = sess.rtcOut.up;
        rtcPose.fovDeg = sess.rtcOut.fovDeg;
        rtcPose.fovRadians = sess.rtcOut.fovDeg * (3.14159265f / 180.0f);
        rtcPose.nearZ = 0.25f;
        rtcPose.farZ = 3500.0f;
        if (HelicopterFlight(sess.rtcPlayer)) // ends in the player's view
        {
            rtcPose.nearZ = sess.chaseCam.nearZ;
            rtcPose.farZ = sess.chaseCam.farZ;
        }
        ApplyRtcPoseToChaseCamera(rtcPose, nullptr, &renderCam);
    }
    const float countBlur = ApplyRaceCountCamera(sess, &renderCam);
    ApplyRaceEndCamera(sess, &renderCam);
    StepLiveryWreck(r, sess, renderCam.eye);
    EvaluateSessionWeather(sess, renderCam.eye, perf::kSecSetup);

    ViewportRecord vpRec = {};
    PopulateViewportForRenderer(renderCam, kScreenW, kScreenH, &rz->ZState().viewports[0], &vpRec);
    SetViewportRecord(0, vpRec);
    r->SetupViewport(0, dt);
    const bool effPostFx = sess.postFxEnabled && !perf::Off(perf::kPostFx);
    const bool stopped = sess.gameMenu.isOpen() || sess.gameMenu.resultsOpen() || TutorialShowing(sess); // a menu or a pop-up over the game
    WeatherPostFxParams postFx = ComputeWeatherPostFxParams(sess.weatherOut, sess.vehState.speedKmh, dt, stopped,
                                                            effPostFx, effPostFx, effPostFx || stopped);
    if (sess.raceEnd.running && sess.gameMenu.resultsOpen())
        postFx.tint.w = 0.0f; // comes with the page
    postFx.tint.w = std::max(postFx.tint.w, 0.7f * sess.raceEnd.fade);
    postFx.tint.w = std::max(postFx.tint.w, 0.7f * WorldEdgeTint(sess.vehState.position)); // or the tint behind the menu
    postfx::SetMenuOverPicture(stopped);
    {
        const float eye[3] = {renderCam.eye.x, renderCam.eye.y, renderCam.eye.z};
        const float ahead[3] = {renderCam.forward.x, renderCam.forward.y, renderCam.forward.z};
        const Vec3f d = sess.weatherOut.light.sunDir;
        const float sun[3] = {d.x, sess.weatherOut.light.day ? d.y : 0.0f, d.z};
        float open = 0.0f;
        if (postfx::GlowAsksSun() && sun[1] > 0.0f && glow::LowSun(sun[1]) > 0.0f)
        {
            // The map does not know the hollows and plateaus of places: at Crater Lake its camp lies 22 m below it, and the sun was never open
            static glow::GroundBeforeSun before;
            open = glow::OpenSun(postfx::GlowAsksGround()
                                     ? before.Share(eye, sun, 2, [&](float x, float z, float* y) {
                                           return SampleMarkerHeight(sess.terrain, std::floor(x), std::floor(z), y); // whole metres: one point of the ground, not four
                                       })
                                     : glow::SunBehindGround(eye, sun, [&](float x, float z, float* y) { return SampleMapHeight(sess.terrain, x, z, y); }));
        }
        // The bloom of the original from the sky in the view, and where that sky begins: a side of the view at a time.
        static float skylines[3] = {}, bloom[3] = {};
        static uint32_t side = 0u;
        if (postfx::GlowAsksBloom() && sun[1] > 0.0f)
        {
            const float exposed = postfx::ShownExposure() / exposure::kDirectScale;
            bloom[0] = bloom[1] = bloom[2] = 0.0f;
            for (int i = -1; i <= 1; ++i)
            {
                const float turn = 0.4f * static_cast<float>(i);
                const float x = ahead[0] + turn * ahead[2], z = ahead[2] - turn * ahead[0];
                const float far = kSunDistanceMeters / std::max(std::hypot(x, z), 0.01f);
                Vec3f extinction, sky;
                RetailScatter(sess.weatherOut.light, renderCam.eye,
                              {eye[0] + x * far, eye[1] + 0.08f * kSunDistanceMeters, eye[2] + z * far}, &extinction, &sky);
                bloom[0] += glow::OriginalBloom(sky.x * exposed) / 3.0f;
                bloom[1] += glow::OriginalBloom(sky.y * exposed) / 3.0f;
                bloom[2] += glow::OriginalBloom(sky.z * exposed) / 3.0f;
            }
            const float turn = 0.4f * (static_cast<float>(side) - 1.0f);
            skylines[side] = glow::Skyline(eye, ahead[0] + turn * ahead[2], ahead[2] - turn * ahead[0],
                                           [&](float x, float z, float* y) { return SampleMapHeight(sess.terrain, x, z, y); });
            side = (side + 1u) % 3u;
        }
        else
            skylines[0] = skylines[1] = skylines[2] = bloom[0] = bloom[1] = bloom[2] = 0.0f;
        glow::SunLobe lobe;
        if (postfx::GlowAsksLobe() && sun[1] > 0.0f && glow::LowSun(sun[1]) < 1.0f)
        {
            const float exposed = postfx::ShownExposure() / exposure::kDirectScale;
            glow::FitSunLobe(renderCam.viewMatrix.m, renderCam.projMatrix.m, sun, [&](const float* d, float u, float v, float* out, float* source, float* wanted, float* laid) {
                const float far = kSunDistanceMeters / std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
                Vec3f sky;
                RetailScatter(sess.weatherOut.light, renderCam.eye, {eye[0] + d[0] * far, eye[1] + d[1] * far, eye[2] + d[2] * far}, nullptr, &sky);
                const float light[3] = {sky.x * exposed, sky.y * exposed, sky.z * exposed};
                const float leaves = postfx::VignetteLeaves(u, v);
                float shown[3], less[3];
                for (int i = 0; i < 3; ++i)
                {
                    out[i] = glow::OriginalBloom(light[i]);
                    shown[i] = exposure::ToneCurve(std::min(light[i] * exposure::kDirectScale, 1.0f));
                }
                glow::LessGlow(shown, out, postfx::kGlowMost, postfx::GlowSkyShare(), leaves, less);
                glow::LobeSource(less, postfx::GlowLevel(), source);
                glow::SkyRoom(light, shown, out, leaves, wanted, laid);
            }, &lobe);
        }
        static glow::SkySources sources;
        float source = 1.0f;
        if (postfx::GlowAsksSource() && sun[1] > 0.0f)
        {
            const float exposed = postfx::ShownExposure() / exposure::kDirectScale;
            const float turn = glow::SkySources::Turn(sources.column());
            const float x = ahead[0] + turn * ahead[2], z = ahead[2] - turn * ahead[0];
            float most = 0.0f;
            for (const float up : {0.02f, 0.15f, 0.4f}) // near the horizon to the upper edge of the picture
            {
                Vec3f sky;
                RetailScatter(sess.weatherOut.light, renderCam.eye,
                              {eye[0] + x * kSunDistanceMeters, eye[1] + up * kSunDistanceMeters, eye[2] + z * kSunDistanceMeters}, nullptr, &sky);
                const float light[3] = {sky.x * exposed, sky.y * exposed, sky.z * exposed};
                float shown[3];
                for (int i = 0; i < 3; ++i)
                    shown[i] = exposure::ToneCurve(std::min(light[i] * exposure::kDirectScale, 1.0f));
                most = std::max(most, glow::SkySource(shown, postfx::GlowLevel()));
            }
            source = sources.Take(most);
        }
        const float lobeOut[6] = {lobe.gain[0], lobe.gain[1], lobe.gain[2], lobe.radius, lobe.share, lobe.sky};
        postfx::SetGlowView(renderCam.viewMatrix.m, renderCam.projMatrix.m, eye, ahead, sun, open,
                            (skylines[0] + skylines[1] + skylines[2]) / 3.0f, bloom, lobeOut, source);
        float mirrored = 0.0f;
        if (gxm::SceneHasGroundGloss())
        {
            const Vec3f& c = sess.weatherOut.light.sunColor;
            const float levels = 4.0f * std::max(c.x, std::max(c.y, c.z)) * postfx::ShownExposure() * 1.85f * 255.0f;
            const float* p = renderCam.projMatrix.m;
            mirrored = gloss::Shown(ahead, 1.0f / p[0], 1.0f / p[5], sun, levels);
        }
        gxm::SetGroundGloss(mirrored);
    }
    if (countBlur > 0.0f && !stopped && effPostFx)
    {
        postFx.motionBlurScale = countBlur; // the pass runs where the preset has it (tunable "radialblur")
        postFx.motionBlurEnabled = true;
    }
    ConfigureWeatherPostFx(r, WithBrightness(sess, postFx), sess.vignetteSlot);

    // SetViewMatrix (0x0084FA20) takes camera-to-world (cameraWorldMatrix) and inverts rotation + stores eye at +0x50.
    r->SetProjectionMatrix(renderCam.projMatrix);
    r->SetViewMatrix(renderCam.cameraWorldMatrix);
    const WorldStill still = StepMenuStill(sess, renderCam);
    SetWorldStill(still);
    if (still == WorldStill::Show)
    {
        sess.runtimeAnimSec = animBefore; // wind, water and clouds go on from where the picture left them
        r->Clear(0, 0, kScreenW, kScreenH, &kBlack, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
        DrawMenuLayer(r, sess, renderCam, sess.runtimeAnimSec, dt);
        DrawTutorial(r, sess);
        DrawJumpCover(r, sess);
        perf::Mark(perf::kSecHud);
        r->RenderAndPresent(dt);
        if (outStats)
            *outStats = IngameFrameStats();
        return;
    }
    WorldCullView cullView = MakeWorldCullView(renderCam.cameraWorldMatrix, renderCam.projMatrix,
                                               static_cast<float>(kScreenH));
    cullView.viewDistance = static_cast<float>(std::min(std::max(gObjView.get(), 50), 5000));
    cullView.farDistance = static_cast<float>(std::min(std::max(gObjFar.get(), 0), 5000));
    cullView.farPixels = static_cast<float>(std::min(std::max(gObjFarPx.get(), 1), 64));
    // The detail step (tunable detailstep) draws the limit in over some seconds; objects fade in the band at its end.
    if (cullView.viewDistance > kDetailViewMeters)
        cullView.viewDistance -= (cullView.viewDistance - kDetailViewMeters) * AutoResDetail();
    if (cullView.farDistance > kDetailViewMeters)
        cullView.farDistance -= (cullView.farDistance - kDetailViewMeters) * AutoResDetail();
    cullView.clearLens = sess.rtcPlayer.active && (sess.rtcPlayer.kind == RtcCutsceneKind::HeliportAirlift ||
                                                   sess.rtcPlayer.kind == RtcCutsceneKind::RaceStart);
    cullView.minProjectedPixels = static_cast<float>(std::min(std::max(gObjMinPx.get(), 0), 64));
    cullView.minHeavyPixels = static_cast<float>(std::min(std::max(gObjHeavyPx.get(), 0), 64));
    cullView.minVehiclePixels = 0.1f * static_cast<float>(std::min(std::max(gVehMinPx.get(), 0), 100));
    cullView.blendDistance = gBlendFar.get() > 0 ? static_cast<float>(gBlendFar.get()) : 0.0f;
    cullView.lodScale = cullView.largeLodScale = cullView.fadeScale = 0.01f * static_cast<float>(std::min(std::max(gLodScale.get(), 10), 200));
    if (gObjLod.get() > 0)
        cullView.lodScale = 0.01f * static_cast<float>(std::min(std::max(gObjLod.get(), 5), 200));
    // The parts are loaded for, and chosen anew at once with, the values of the tunables; the slide of objauto keeps the dead bands.
    const float setLodScale = cullView.lodScale;
    if (gObjLod.get() <= 0)
        cullView.lodScale = AutoResPartScale(cullView.lodScale);
    g_lookRoom.Begin(static_cast<uint32_t>(std::max(gKeepLook.get(), 0)));
    cullView.lookRoom = &g_lookRoom;
    static OcclusionPicture walls; // filled where the world is queued; before that it hides nothing
    if (WallCullOn())
    {
        walls.Begin(renderCam.cameraWorldMatrix, renderCam.projMatrix);
        cullView.walls = &walls;
    }
    static float s_lastLodScale = 1.0f;
    if (setLodScale != s_lastLodScale)
    {
        cullView.resetLodHistory = true;
        s_lastLodScale = setLodScale;
    }
    sess.usa1Streamer.SetPlacedLodScale(setLodScale, cullView.largeLodScale, cullView.fadeScale);
    {
        const perf::SectionScope part(perf::kSecSigns, perf::kSecSetup);
        UpdateRaceSigns(sess);
        UpdateMaverick(r, sess);
        UpdateChaseHelicopter(sess);
        UpdateWreckage(sess);
    }

    solid_check::Notes solidNotes;
    static uint32_t solidPicture = 0u;
    const bool checkSolids = gSolidCheck.get() > 0 && ++solidPicture % static_cast<uint32_t>(gSolidCheck.get()) == 0u;
    solid_check::g_notes = checkSolids ? &solidNotes : nullptr;

    r->Clear(0, 0, kScreenW, kScreenH, &kBlack, 1.0f, 0,
             ClearTarget | ClearDepth | ClearStencil);

    IngameFrameStats st = {};
    const uint32_t vCount = static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
    const VehicleModel* playerModel = GetActivePlayerModel(sess);

    // The headlights of the player's vehicle: the draws of the main scene read their light buffer (headlights.h).
    HeadlightLamps headlights;
    float headlightStrength = 1.0f;
    // Two ways to show them: the light pass, for the translated shaders (its target and programs exist from the first
    // frame on, so that switching the lights on loads nothing), and per vertex in the night forms of the fast pairs.
    const bool passReady =
        gHeadlight.get() > 0 && (gHeadlight.get() > 1 || HeadlightsWouldShow()) && PrepareHeadlights();
    HeadlightLamps fastLamp;
    const float hourShare = HeadlightHourShare(sess.weatherOut.light.day, sess.weatherOut.light.sunDir.y,
                                               0.01f * static_cast<float>(std::min(std::max(gHeadDusk.get(), 0), 100))) *
                            HeadlightSwitchShare(sess.weatherState.timeOfDayHours);
    if (gHeadlight.get() > 0 && hourShare > 0.0f && playerModel != nullptr && IsHeadlightHour(sess.weatherState.timeOfDayHours))
    {
        Vec3f lamp[2], up, forward;
        if (VehicleHeadlampsWorld(*playerModel, sess.vehState, lamp, &up, &forward))
        {
            const HeadlightLamps two = AimHeadlights(lamp, up, forward);
            if (HeadlightsInFastShaders())
                fastLamp = MergeHeadlights(two);
            if (passReady)
            {
                headlights = two;
                headlightStrength = hourShare;
            }
        }
    }
    UseFastHeadlights(fastLamp, renderCam.cameraWorldMatrix, renderCam.projMatrix, static_cast<float>(gHeadRange.get()),
                      hourShare);
    TakeHeadlightDrawCounts(&g_headCullAll, &g_headCullLit); // of the frame before
    HeadlightCull& headCull = HeadlightCullState();
    headCull.lamp = fastLamp.count != 0u;
    headCull.lampPos = fastLamp.pos[0];
    headCull.on = gHeadCull.get() > 0 && headCull.lamp;
    if (headCull.on)
    {
        const float range = gHeadRange.get() > 0 ? static_cast<float>(gHeadRange.get()) : HeadlightRange();
        headCull.view = MakeHeadlightCullView(fastLamp, range, static_cast<float>(kScreenH));
        headCull.view.viewDistance = range;
    }
    UseHeadlightBuffer(headlights.count != 0u);

    if (!tilesAhead)
        UpdateTiles(sess, renderCam.eye, sess.runtimeAnimSec, perf::kSecSetup);
    else
    {
        perf::Mark(perf::kSecSetup);
        static uint32_t others = 0u;
        if (memcmp(&sess.tilesAheadEye, &renderCam.eye, sizeof(Vec3f)) != 0 && LogThis(++others))
            LOG("FAIL tileahead: the tiles are not for the camera of the picture (%u times)\n", static_cast<unsigned>(others));
    }
    if (playerModel != nullptr && sess.usa1Streamer.IsOpen())
        SetCarOcclusion(MakeCarOcclusionBox(BuildVehicleChassisWorldMatrix(*playerModel, sess.vehState),
                                            playerModel->rig.occlusionHalf),
                        sess.usa1Streamer.ResidentBitmapHandle(kCarOcclusionBitmap));
    // 1b. Sun shadows: slice 0 and one of 1 - 3 per frame (retail_shadow.h), by the clock of the original.
    static tune::Tunable shadowHours("shadowhours", 1); // 0: until 22:00 and from 6:00 on, as before 2026-12-28
    const RetailLight& sunLight = sess.weatherOut.light;
    const bool activeShadows = sess.shadowsEnabled && !perf::Off(perf::kShadows) && sunLight.day && (sunLight.shadows || shadowHours.get() <= 0);
    // The shade of hills and large buildings, which the shadow map does not hold
    sess.farShade.Update(sess.ground, sess.usa1PhysicWorld, sess.vegetation, renderCam.cameraWorldMatrix, renderCam.projMatrix,
                         sess.weatherOut.light.lightDir, activeShadows);
    sess.shadows.groundAt = {sess.vehState.position.x, sess.vehState.groundY, sess.vehState.position.z};
    sess.shadows.groundNormal = sess.vehState.groundNormal;
    if (activeShadows && ShadowMaskOn())
    {
        // The lowest ground within reach of slice 0; a place without a tile of ground counts as bottomless
        constexpr int32_t kSide = 17;
        constexpr float kCell = 4.0f, kReach = 0.5f * kCell * static_cast<float>(kSide - 1), kBelow = 2.0f;
        float heights[kSide * kSide];
        std::fill(std::begin(heights), std::end(heights), -INFINITY);
        sess.ground.SampleHeights(renderCam.eye.x - kReach, renderCam.eye.z - kReach, kCell, kSide, kSide, heights);
        sess.shadows.lowest = *std::min_element(std::begin(heights), std::end(heights)) - kBelow;
    }
    const uint32_t shadowMask = BeginRetailShadows(r, &sess.shadows, renderCam.cameraWorldMatrix, renderCam.projMatrix,
                                                   sess.weatherOut.light.lightDir, activeShadows);
    static tune::Tunable vehicleCull("vehcull", 1); // 0: vehicles and drivers beside the picture are queued too
    const WorldCullView* const vehicleView = vehicleCull.get() > 0 ? &cullView : nullptr;
    // Low-detail drivers of nearby AI racers and hub traffic.
    const PilotOutfitAsset& aiPilotAsset = sess.pilotOutfitAi.gpuUploaded ? sess.pilotOutfitAi : sess.pilotOutfitPlayer;
    const auto forShownDrivers = [&](auto&& use) {
        if (!aiPilotAsset.gpuUploaded || vCount == 0u)
            return;
        const auto test = [&](uint32_t modelIdx, const VehicleState& vs, PilotMotion* motion, bool* small) {
            const float dx = vs.position.x - renderCam.eye.x;
            const float dy = vs.position.y - renderCam.eye.y;
            const float dz = vs.position.z - renderCam.eye.z;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > 260.0f * 260.0f || (vehicleView && !VehicleInView(*vehicleView, vs.position)))
                return;
            if (distSq > 18.0f * 18.0f)
            {
                const float invD = 1.0f / std::sqrt(distSq);
                const float dotF = (dx * renderCam.forward.x + dy * renderCam.forward.y + dz * renderCam.forward.z) * invD;
                if (dotF < -0.35f)
                    return;
            }
            if (VehicleTooSmall(cullView, vs.position, kDriverSeenRadius, small))
                return;
            use(sess.vehCatalog.vehicles[modelIdx % vCount], vs, motion);
        };
        if (sess.hasRaceCourse && sess.aiRacePack.initialized)
        {
            const uint32_t aiCap = std::min(sess.aiRacePack.activeCount, kMaxAiOpponents);
            for (uint32_t ai = 0u; ai < aiCap; ++ai)
            {
                const AiOpponentState& op = sess.aiRacePack.opponents[ai];
                if (op.active)
                    test(op.vehicleModelIdx, op.vehState, &sess.pilots[1u + ai], &op.driverSmall);
            }
        }
        if (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized)
        {
            for (uint32_t ti = 0u; ti < kMaxHubTrafficVehicles; ++ti)
            {
                const HubTrafficVehicle& tv = sess.hubTrafficPack.vehicles[ti];
                if (tv.active && tv.HasDriver())
                    test(tv.vehicleModelIdx, tv.vehState, &sess.pilots[1u + kMaxAiOpponents + ti], &tv.driverSmall);
            }
        }
    };
    static tune::Tunable riderJob("riderjob", 1); // poses of the drivers: 0 when they are drawn, 1 on a worker after the plants, 2 before them
    sess.pilotSkins.Clear();
    if (riderJob.get() > 0)
    {
        if (sess.pilotOutfitPlayer.gpuUploaded && playerModel != nullptr)
            sess.pilotSkins.Add(sess.pilotOutfitPlayer.rig, *playerModel, sess.vehState, &sess.pilots[0]);
        forShownDrivers([&](const VehicleModel& model, const VehicleState& vs, PilotMotion* motion) {
            sess.pilotSkins.Add(aiPilotAsset.rig, model, vs, motion);
        });
    }

    struct HazePicture
    {
        ~HazePicture() { EndObjectHaze(); }
    } hazePicture;
    BeginObjectHaze(sess.weatherOut.light, renderCam.eye, postfx::ShownExposure());
    bool smallest = false;
    float gpuMs = 0.0f, cpuMs = 0.0f;
    const bool timed = AutoResLoad(&smallest, &gpuMs, &cpuMs);
    const bool useWalls = LandHideUsed(g_wallNeed.Picture(smallest, timed ? gpuMs : 0.0f, cpuMs));
    if (perf::Enabled() && g_wallNeed.changes() != g_wallUsed[2] + g_wallSeen)
    {
        g_wallSeen = g_wallNeed.changes() - g_wallUsed[2];
        LOG("LANDHIDE %s at picture %u: chip %.1f ms, processor %.1f ms\n", g_wallNeed.on() ? "on" : "off", static_cast<unsigned>(g_wallUsed[0]),
            static_cast<double>(gpuMs), static_cast<double>(cpuMs));
    }
    if (timed)
    {
        g_wallTimes[0] += 1.0;
        g_wallTimes[1] += static_cast<double>(gpuMs);
        g_wallTimes[2] += static_cast<double>(cpuMs);
    }
    ++g_wallUsed[0];
    g_wallUsed[1] += useWalls;
    const bool lookForWalls = g_wallRest.Look(g_greatWalls.Picture() != nullptr, sess.ground.Stats().behind) || g_wallRestOn.get() <= 0;
    g_greatWalls.Begin(renderCam.cameraWorldMatrix, renderCam.projMatrix, renderCam.nearZ);
    if (useWalls && lookForWalls && sess.usa1DrawOverlay && sess.usa1Streamer.IsOpen() && !perf::Off(perf::kWorld))
    {
        const uint64_t since = perf::Enabled() ? sceKernelGetProcessTimeWide() : 0u;
        sess.usa1Streamer.CollectGreatWalls(cullView, renderCam.farZ, &g_greatWalls); // what EnqueueStreamedWorldDraws draws below
        if (perf::Enabled())
        {
            g_wallSums[3] += static_cast<uint32_t>(sceKernelGetProcessTimeWide() - since);
            g_wallSums[1] += g_greatWalls.Things();
            g_wallSums[2] += g_greatWalls.Collected();
            if (g_wallSums[0]++ % 256u == 0u)
                g_wallBytes = std::max(g_wallBytes, sess.usa1Streamer.WallBytes());
        }
    }
    cullView.greatWalls = &g_greatWalls;
    const uint32_t groundMask = RetailShadowGroundMask(shadowMask), plantMask = RetailShadowPlantMask(shadowMask);
    const uint32_t landMask = groundMask | plantMask;
    bool groundPrepared = false;
    bool vegPrepared = false;
    if (FrameWorkersEnabled())
    {
        WorldCullView shadowViews[kShadowSliceCount] = {};
        for (uint32_t slice = 0u; slice < kShadowSliceCount; ++slice)
            if (landMask & (1u << slice))
                shadowViews[slice] = ComputeRetailShadowSliceView(sess.shadows, slice, cullView);
        // The HUD's picture of the vehicle and the camera, unless a menu or a flight stands in its place
        static tune::Tunable mapJob("mapjob", 1); // roads of the small map: 0 when the HUD is drawn, 1 on a worker after the ground
        if (mapJob.get() > 0 && !stopped && !sess.rtcPlayer.active && g_refHudSpeedMps <= 0.0f)
            AskHudMapRoads(sess.vehState, HudCompassAzimuth(renderCam.forward.x, renderCam.forward.z), &sess.terrain);
        FrameJob jobs[kMaxFrameWorkers];
        uint32_t jobCount = 0u;
        perf::Mark(perf::kSecCastGround);
        sess.ground.SetLake(perf::Off(perf::kWater) ? nullptr : ChooseWater(r, sess, cullView));
        perf::Mark(perf::kSecWater);
        if (!perf::Off(perf::kGround) && sess.ground.BeginPrepareFrame(cullView, shadowViews, groundMask))
        {
            groundPrepared = true;
            jobs[jobCount++] = {[](void* arg) {
                                    uint64_t at = perf::Enabled() ? sceKernelGetProcessTimeWide() : 0u;
                                    DrawGreatWalls();
                                    EndJob(perf::kColWalls, &at);
                                    static_cast<RetailGroundRenderer*>(arg)->RunPrepareFrame();
                                    EndJob(perf::kColGroundJob, &at);
                                    RunHudMapRoads();
                                    EndJob(perf::kColRoadJob, &at);
                                },
                                &sess.ground};
        }
        if (!perf::Off(perf::kVegetation) && sess.vegetation.BeginPrepareFrame(cullView, shadowViews, plantMask))
        {
            vegPrepared = true;
            jobs[jobCount++] = {[](void* arg) {
                                    IngameSession& s = *static_cast<IngameSession*>(arg);
                                    const bool first = riderJob.get() > 1;
                                    uint64_t at = perf::Enabled() ? sceKernelGetProcessTimeWide() : 0u;
                                    const auto poses = [&] {
                                        s.pilotSkins.Run();
                                        EndJob(perf::kColRiderJob, &at);
                                    };
                                    if (first)
                                        poses();
                                    s.vegetation.RunPrepareFrame();
                                    EndJob(perf::kColPlantJob, &at);
                                    if (!first)
                                        poses();
                                },
                                &sess};
        }
        if (!groundPrepared)
            DrawGreatWalls();
        if (jobCount > 0u)
            DispatchFrameJobs(jobs, jobCount);
    }
    else
        DrawGreatWalls();
    StepCoarseShadow(r);
    if (shadowMask)
        UploadRetailLight(r, sess.weatherOut.light); // the caster shaders push along DLIGHT_DIR
    for (uint32_t slice = 0u; slice < kShadowSliceCount; ++slice)
    {
        if (!(shadowMask & (1u << slice)))
            continue;
        const WorldCullView casterView = BeginRetailShadowSlice(r, &sess.shadows, slice, cullView);
        if (sess.usa1DrawOverlay && sess.usa1Streamer.IsOpen())
            st.shadowCasterDraws += sess.usa1Streamer.EnqueueStreamedWorldDraws(r, casterView, 2400.0f, nullptr);
        else if (sess.hasIngameWorld)
        {
            const bool hadSkybox = sess.ingameWorldPack.hasSkybox;
            sess.ingameWorldPack.hasSkybox = false;
            st.shadowCasterDraws += EnqueueWorldDraws(r, sess.ingameWorldPack, casterView, 2600.0f, nullptr);
            sess.ingameWorldPack.hasSkybox = hadSkybox;
        }
        perf::Mark(perf::kSecCastWorld);
        if ((groundMask & (1u << slice)) && !groundPrepared && !perf::Off(perf::kGround))
            sess.ground.EnqueueShadow(casterView, slice);
        perf::Mark(perf::kSecCastGround);
        if ((plantMask & (1u << slice)) && !vegPrepared && !perf::Off(perf::kVegetation))
            sess.vegetation.EnqueueShadow(casterView, slice);
        perf::Mark(perf::kSecCastPlants);
        if (slice >= 2u)
            continue; // a vehicle is about three texels long in slice 2
        if (slice == 0u)
            UseThinCasterBias(r, slice);
        uint32_t subs = 0u;
        if (sess.usePlayerVehSlot && !sess.playerVehSlot.catalog.vehicles.empty())
            EnqueuePlayerVehicleSlotDraws(r, sess.playerVehSlot, sess.vehState, SolidUiMaterial(), &subs, 0u, false, true);
        else if (vCount > 0u)
            EnqueueVehicleDraws(r, sess.vehCatalog, sess.selectedVehicle, sess.vehState, sess.vehScene, sess.vehGpu,
                                SolidUiMaterial(), &subs, 0u, false, true);
        st.shadowCasterDraws += subs;
        if (sess.pilotOutfitPlayer.gpuUploaded && playerModel != nullptr)
        {
            subs = 0u;
            EnqueuePilotDraws(r, sess.pilotOutfitPlayer, *playerModel, sess.vehState, &sess.pilots[0], SolidUiMaterial(),
                              &subs, false, true, &sess.pilotSkins);
            st.shadowCasterDraws += subs;
        }
        auto castOther = [&](uint32_t modelIdx, const VehicleState& vs) {
            if (!vCount || !SphereInView(casterView, vs.position, 4.0f) ||
                Distance(vs.position, renderCam.eye) > kShadowSplits[slice + 1u] + 20.0f)
                return;
            uint32_t n = 0u;
            const DpcScene* scene;
            const GxmUploadedScene* gpu;
            ComputerVehicleScene(sess, modelIdx % vCount, &scene, &gpu);
            EnqueueVehicleDraws(r, sess.vehCatalog, modelIdx % vCount, vs, *scene, *gpu, SolidUiMaterial(), &n, 0u, false, true);
            st.shadowCasterDraws += n;
        };
        if (sess.hasRaceCourse && sess.aiRacePack.initialized)
            for (uint32_t ai = 0u; ai < std::min(sess.aiRacePack.activeCount, kMaxAiOpponents); ++ai)
                if (sess.aiRacePack.opponents[ai].active)
                    castOther(sess.aiRacePack.opponents[ai].vehicleModelIdx, sess.aiRacePack.opponents[ai].vehState);
        if (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized)
            for (uint32_t ti = 0u; ti < kMaxHubTrafficVehicles; ++ti)
                if (sess.hubTrafficPack.vehicles[ti].active)
                    castOther(sess.hubTrafficPack.vehicles[ti].vehicleModelIdx, sess.hubTrafficPack.vehicles[ti].vehState);
        if (sess.liveryWreck.livery() >= 0 && SphereInView(casterView, sess.liveryWreck.at(), 4.0f) &&
            Distance(sess.liveryWreck.at(), renderCam.eye) < kShadowSplits[slice + 1u] + 20.0f)
            st.shadowCasterDraws += sess.liveryWreck.DrawShadow(r, SolidUiMaterial());
        gxm::InvalidateStateBlock(19u);
        perf::Mark(perf::kSecCastVehicle);
    }
    EndRetailShadows(r, &sess.shadows);
    sess.peakShadowCasterDraws = std::max(sess.peakShadowCasterDraws, st.shadowCasterDraws);
    SetGeometryCategory(GeometryCategory::Other);
    UploadRetailLight(r, sess.weatherOut.light);
    if (!groundPrepared && !perf::Off(perf::kCube))
        EnqueueCubeFace(r, &sess.ground, &sess.skyDomePack, sess.weatherOut.light, renderCam.eye, renderCam.cameraWorldMatrix,
                    renderCam.projMatrix);

    perf::Mark(perf::kSecCube);
    SetGeometryCategory(GeometryCategory::Other);
    // 2. Atmospheric Sky/Cloud/Sun Dome (sortA = 0, bNoFog, seamless horizon-fog continuity) + World_Z scene graph.
    if (sess.skyDomePack.built)
    {
        sess.ingameWorldPack.hasSkybox = false;
        EnqueueSkyDome(r, &sess.skyDomePack, sess.weatherOut.light, renderCam.cameraWorldMatrix, renderCam.projMatrix);
    }
    if (sess.hasIngameWorld && !sess.usa1DrawOverlay)
    {
        sess.ingameWorldPack.lighting = sess.weatherOut.lighting;
        EnqueueWorldDraws(r, sess.ingameWorldPack, cullView, 2600.0f, &st.worldStats);
    }
    UploadRetailLight(r, sess.weatherOut.light);

    perf::Mark(perf::kSecSky);
    // 3. Enqueue GenWorld_Z Ring 0 bump ground (`ground.vhl/phl`), vegetation (`ground_rotshape`),
    //    Fresnel/refractive water (`ground_water.vhl/phl`), & roads.
    QueueItem& qTerrain = CurrentQueueItem();
    qTerrain.setKind(1u);
    qTerrain.setSort(1u, 0u, 0u);
    qTerrain.setVariant(RetailSceneVariant());
    qTerrain.setFeatureMaskOr(0u);
    qTerrain.setFeatureMaskAnd(0xFFFFu);
    qTerrain.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
    qTerrain.setDepthKey(25.0f);
    qTerrain.setTargetDescriptor(0u);
    SetGeometryCategory(GeometryCategory::Terrain);
    if (!groundPrepared && !perf::Off(perf::kGround))
        sess.ground.EnqueueMain(cullView);
    perf::Mark(perf::kSecGroundQueue);
    SetGeometryCategory(GeometryCategory::Prop);
    if (!vegPrepared && !perf::Off(perf::kVegetation))
    {
        sess.vegetation.EnqueueMain(cullView);
        const VegetationDrawStats& v = sess.vegetation.Stats();
        VegetationDrawStats& peak = sess.peakVegetation;
        peak.draws = std::max(peak.draws, v.draws);
        peak.triangles = std::max(peak.triangles, v.triangles);
        peak.plants = std::max(peak.plants, v.plants);
        peak.updateMicros = std::max(peak.updateMicros, v.updateMicros);
        peak.dropped = std::max(peak.dropped, v.dropped);
    }
    perf::Mark(perf::kSecPlantQueue);
    SetGeometryCategory(GeometryCategory::Terrain);
    const uint32_t waterDraws = perf::Off(perf::kWater) ? 0u : EnqueueWater(r, sess, cullView, gStillTime.get() > 0 ? 100.0f : sess.runtimeAnimSec);
    if (waterDraws > sess.peakWaterDraws)
        sess.peakWaterDraws = waterDraws;
    UploadRetailLight(r, sess.weatherOut.light);

    perf::Mark(perf::kSecWater);
    SetGeometryCategory(GeometryCategory::World);
    // 3b. Enqueue streamed USA1 hub/sector 3D structures, props, & vegetation (100% textured via Pass-1 diffuse backfill).
    if (sess.usa1DrawOverlay && sess.usa1Streamer.IsOpen() && !perf::Off(perf::kWorld))
    {
        sess.usa1Streamer.SetLightingState(sess.weatherOut.lighting);
        WorldDrawStats streamStats;
        solidNotes.takesNodes = true;
        cullView.greatPicture = g_thingHide.get() > 0 ? g_greatWalls.Picture() : nullptr;
        st.streamedWorldDraws = sess.usa1Streamer.EnqueueStreamedWorldDraws(
            r, cullView, renderCam.farZ, &streamStats);
        cullView.greatPicture = nullptr;
        solidNotes.takesNodes = false;
        {
            const PlacedObjectStats& now = sess.usa1Streamer.placedStats();
            st.helicoDraws = now.flyingDraws;
            sess.peakHelicoDraws = std::max(sess.peakHelicoDraws, st.helicoDraws);
            PlacedObjectStats& peak = sess.peakProps;
            peak.objects = std::max(peak.objects, now.objects);
            peak.parts = std::max(peak.parts, now.parts);
            peak.meshes = std::max(peak.meshes, now.meshes);
            peak.meshBytes = std::max(peak.meshBytes, now.meshBytes);
            peak.draws = std::max(peak.draws, now.draws);
            peak.triangles = std::max(peak.triangles, now.triangles);
        }
        g_behindWalls[0] = streamStats.culledByWalls;
        g_behindWalls[1] = streamStats.wallTriangles;
        sess.worldBillboards = streamStats.billboardInstancesQueued;
        sess.peakWorldBillboards = std::max(sess.peakWorldBillboards, sess.worldBillboards);
        if (sess.usa1Streamer.telemetry().backfilledSubArchiveTextures > sess.peakSubArchiveTextures)
            sess.peakSubArchiveTextures = sess.usa1Streamer.telemetry().backfilledSubArchiveTextures;
        perf::Mark(perf::kSecWorldQueue);
        sess.usa1Streamer.StepEffects(dt, renderCam.eye, &cullView);
        st.streamedWorldDraws += sess.usa1Streamer.EnqueueParticleDraws(r, cullView);
        const SunThroughSmoke& sun = LastSunThroughSmoke();
        EnqueueSunThroughSmoke(r, &sess.skyDomePack, sess.weatherOut.light, renderCam.eye, renderCam.projMatrix, sun.through, sun.smoke,
                               sun.distance - 0.01f, sun.withAir, sun.asSeen);
        UploadRetailLight(r, sess.weatherOut.light);
    }

    perf::Mark(perf::kSecParticles);
    SetGeometryCategory(GeometryCategory::Other);
    // 3c. Stage R2b: Enqueue Free-Roam 3D `CarcasseLivery_DYN` field wrecks & race start beacons.
    if (!sess.hasRaceCourse)
    {
        if (sess.liveryWreckPack.uploaded)
        {
            LiveryWreckPoiTarget wreckTargets[kMaxLiveryWrecksPerFrame] = {};
            const uint32_t nWrecks = GatherNearbyLiveryWreckTargets(
                sess, renderCam.eye, wreckTargets, kMaxLiveryWrecksPerFrame);
            if (nWrecks > 0u)
            {
                EnqueueLiveryWreckDraws(r, &sess.liveryWreckPack, wreckTargets, nWrecks,
                                        renderCam.eye, renderCam.forward,
                                        kLiveryWreckMaxDrawDistMeters, &st.liveryWrecksDrawn);
                if (st.liveryWrecksDrawn > sess.peakLiveryWreckDraws)
                    sess.peakLiveryWreckDraws = st.liveryWrecksDrawn;
                UploadRetailLight(r, sess.weatherOut.light);
            }
        }
    }

    perf::Mark(perf::kSecPoi);
    SetGeometryCategory(GeometryCategory::Vehicle);
    // 4. Enqueue articulated Skel_Z + SkinPc_Z player vehicle (78-vehicle LOD1 slot, scattering `variant=6/7` + `+bDirt`)
    //    + compact LOD3 AI & hub traffic + tire skidmark/dirt-rut ribbon decals.
    if (playerModel != nullptr || vCount > 0u)
    {
        QueueItem& qVeh = CurrentQueueItem();
        qVeh.setKind(1u);
        qVeh.setSort(1u, 0u, 0u);
        qVeh.setVariant(activeShadows ? 7u : 6u);
        qVeh.setFeatureMaskOr(0u);
        qVeh.setFeatureMaskAnd(0xFFFFu);
        qVeh.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
        qVeh.setDepthKey(5.0f);
        qVeh.setTargetDescriptor(0u);
        if (sess.sharedEnvCube.loaded)
            ApplySharedEnvCubemapToQueueItem(&sess.sharedEnvCube, &qVeh);
        UploadRetailLight(r, sess.weatherOut.light, kPlayerCarOcclusion);
        // The player's vehicle and driver are behind the lamps (headcull: day programs).
        HeadlightCullState().itemOutside = HeadlightCullState().on;
        SetGeometryCategory(kPlayerVehicleCategory);
        if (sess.usePlayerVehSlot && !sess.playerVehSlot.catalog.vehicles.empty())
        {
            EnqueuePlayerVehicleSlotDraws(r, sess.playerVehSlot, sess.vehState,
                                          nullptr, &st.vehicleSubmeshes, PlayerPaint(sess),
                                          activeShadows, false);
        }
        else if (vCount > 0u)
        {
            EnqueueVehicleDraws(r, sess.vehCatalog, sess.selectedVehicle, sess.vehState, sess.vehScene, sess.vehGpu,
                                nullptr, &st.vehicleSubmeshes, PlayerPaint(sess),
                                activeShadows, false);
        }
        SetGeometryCategory(GeometryCategory::Vehicle);

        // The player's driver.
        if (sess.pilotOutfitPlayer.gpuUploaded && playerModel != nullptr)
        {
            uint32_t pSubs = 0u;
            if (EnqueuePilotDraws(r, sess.pilotOutfitPlayer, *playerModel,
                                  sess.vehState, &sess.pilots[0], nullptr, &pSubs, activeShadows, false, &sess.pilotSkins))
            {
                ++st.pilotsDrawn;
                st.pilotSubmeshes += pSubs;
            }
        }
        HeadlightCullState().itemOutside = false;
        UploadRetailLight(r, sess.weatherOut.light);
        if (sess.liveryWreck.livery() >= 0 && Distance(sess.liveryWreck.at(), renderCam.eye) < kLiveryWreckMaxDrawDistMeters &&
            (!vehicleView || SphereInView(*vehicleView, sess.liveryWreck.at(), kVehicleCullRadius)))
        {
            const HeadlightCullScope beam(sess.liveryWreck.at(), 4.0f);
            const uint32_t draws = sess.liveryWreck.Draw(r, renderCam.eye, activeShadows);
            if (draws > sess.peakWreckVehicleDraws)
            {
                sess.peakWreckVehicleDraws = draws;
                LOG("LIVERY WRECK: %u draws\n", static_cast<unsigned>(draws));
            }
        }

        perf::Mark(perf::kSecVehicleQueue);
        if (vCount > 0u)
        {
            if (sess.hasRaceCourse && sess.aiRacePack.activeCount > 0u)
                CheckOpponentTextures(sess);
            EnqueueAiAndTrafficDraws(r,
                                     (sess.hasRaceCourse && sess.aiRacePack.initialized) ? &sess.aiRacePack : nullptr,
                                     (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized) ? &sess.hubTrafficPack : nullptr,
                                     sess.vehCatalog, sess.vehScene, sess.vehGpu,
                                     renderCam.eye, renderCam.forward, 850.0f,
                                     &st.aiVehiclesDrawn, &st.aiSubmeshes, vehicleView, sess.maverick.Extra());
            if (st.aiVehiclesDrawn > sess.peakAiVehiclesDrawn)
                sess.peakAiVehiclesDrawn = st.aiVehiclesDrawn;
        }

        perf::Mark(perf::kSecOthersQueue);
        forShownDrivers([&](const VehicleModel& model, const VehicleState& vs, PilotMotion* motion) {
            uint32_t aSubs = 0u;
            if (EnqueuePilotDraws(r, aiPilotAsset, model, vs, motion, nullptr, &aSubs, activeShadows, false, &sess.pilotSkins))
            {
                ++st.pilotsDrawn;
                st.pilotSubmeshes += aSubs;
            }
        });
        sess.totalPilotSubmeshesDrawn += st.pilotSubmeshes;
        if (st.pilotsDrawn > sess.peakPilotsDrawn)
            sess.peakPilotsDrawn = st.pilotsDrawn;
        gxm::InvalidateStateBlock(19u);
        perf::Count(perf::kCntVehicles, st.aiVehiclesDrawn + st.pilotsDrawn);

        perf::Mark(perf::kSecRidersQueue);
        if (!perf::Off(perf::kEffects))
            sess.peakDebrisDraws = std::max(sess.peakDebrisDraws, DrawVehicleDebris(r, sess.gxmDebris, sess.debris,
                                                                                    renderCam.eye, renderCam.forward));
        if (flight.active)
        {
            const FlightLoad load = flight.Load();
            DrawFlightHelicopter(r, sess.flightHelicopter, flight.pose.helicopter, sess.rtcPlayer.timeSec, &load,
                                 flight.pose.ropesFree, FlightBeamsShown(sess.weatherState.timeOfDayHours));
        }

        // Wheel tracks, then dust, stones and spray above them.
        if (sess.gxmEffects.built && !perf::Off(perf::kEffects))
        {
            if (gPatches.get() > 0)
                DrawPatches(sess, r, renderCam.eye, renderCam.forward, activeShadows, dt);
            if (!(gFxOff.get() & 2))
                st.skidDecalDraws = DrawSkidTrails(r, &sess.gxmEffects, sess.effects.skids, renderCam.eye,
                                                   renderCam.forward, activeShadows) / 2u;
            sess.peakSkidDecalDraws = std::max(sess.peakSkidDecalDraws, st.skidDecalDraws);
            perf::Mark(perf::kSecTracks);
            EffectDrawLimits fxLimits;
            if (gQualityPreset.get() != tune::kQualityOriginal)
                fxLimits = {gFxArea.get() / 100.0f, static_cast<float>(gFxSize.get())};
            if (!(gFxOff.get() & 1))
                st.vehicleParticlesDrawn = DrawEffectParticles(r, &sess.gxmEffects, sess.effects, renderCam.eye,
                                                               renderCam.forward, activeShadows, fxLimits, &sess.sparks) / 2u;
            sess.peakVehicleParticles = std::max(sess.peakVehicleParticles, st.vehicleParticlesDrawn);
            if (!(gFxOff.get() & 8))
            {
                DrawRain(r, &sess.gxmRain, sess.gxmEffects, sess.rainTank, sess.rainSplashes, sess.rainMist, sess.weatherOut.rainIntensity, renderCam,
                         activeShadows);
                DrawSnowTank(r, &sess.gxmSnow, sess.gxmEffects, sess.snowTank, sess.weatherOut.retail.snow,
                             sess.weatherState.windVelocity, renderCam.eye, renderCam.forward, activeShadows);
                DrawWindTank(r, &sess.gxmWind, sess.gxmEffects, sess.windTank, sess.windDust, sess.weatherState.windVelocity,
                             &WindGroundCallback, &sess.terrain, renderCam.eye, renderCam.forward, activeShadows);
            }
            if (gLightning.get() != 0 && !(gFxOff.get() & 4))
                DrawLightning(r, &sess.gxmLightning, sess.lightning, sess.weatherOut.retail.fog, renderCam.eye, renderCam.forward);
            UploadRetailLight(r, sess.weatherOut.light);
            perf::Mark(perf::kSecDust);
        }
    }

    SetGeometryCategory(GeometryCategory::Other);
    // 4b. Smart 3D GPS PATH_FINDER chevrons. The objects at the gates of a race and the helicopter of a Chopper Chase are
    // models that the world streamer draws (race_signs.h, docs/WORLD_OBJECTS.md).
    UpdateGpsGuide(sess);
    st.nav3dChevronsDrawn = sess.gpsArrows;
    sess.peakNav3dChevrons = std::max(sess.peakNav3dChevrons, sess.gpsArrows);

    perf::Mark(perf::kSecNavigator);
    // 4c. Stage R2a: Enqueue Special-Race Disasters (`tornado`/`sand`/`supercell`),
    //     & Screen Water/Mud/Dirt (`sfx.phl`), followed by the 2D dust motes.
    if (sess.disasterState.kind != SpecialRaceDisasterKind::None && sess.disasterPack.built && !(gFxOff.get() & 4))
    {
        const bool tornado = sess.gxmTornado.built && sess.disasterState.kind == SpecialRaceDisasterKind::Tornado;
        const int preset = gQualityPreset.get();
        const uint32_t dust = preset == tune::kQualityOriginal ? 64u : preset == tune::kQualityBalanced ? 32u : 16u;
        st.disasterDraws = sess.sandStorm.built
            ? DrawSandStorm(r, &sess.sandStorm, sess.vehState.position, renderCam.eye, dt, gStormLook.get() == 2)
            : tornado ? DrawTornado(r, &sess.gxmTornado, sess.tornado, renderCam.eye, preset == tune::kQualityPerformance ? 1u : 2u,
                                    gTornadoDust.get() >= 0 ? static_cast<uint32_t>(gTornadoDust.get()) : dust,
                                    static_cast<float>(std::max(gTornadoEdge.get(), 0)))
            : UpdateAndEnqueueDisasterFx(r, &sess.disasterPack, sess.disasterState, sess.weatherOut, renderCam.eye);
        if (st.disasterDraws > sess.peakDisasterDraws)
            sess.peakDisasterDraws = st.disasterDraws;
        UploadRetailLight(r, sess.weatherOut.light);
    }
    if (sess.gxmScreenEffects.built && !sess.rtcPlayer.active && !sess.raceEnd.running && !perf::Off(perf::kEffects))
    {
        st.screenFxDraws = DrawScreenEffects(r, &sess.gxmScreenEffects, sess.screenEffects);
        if (st.screenFxDraws > sess.peakScreenFxDraws)
            sess.peakScreenFxDraws = st.screenFxDraws;
    }

    if (!perf::Off(perf::kEffects) && !(gFxOff.get() & 8))
        st.weatherParticlesDrawn = EnqueueWeatherParticles2D(
            r, sess.weatherParticles, sess.weatherOut, renderCam, SolidUiMaterial(), kScreenW, kScreenH);
    if (st.weatherParticlesDrawn > sess.peakWeatherParticlesDrawn)
        sess.peakWeatherParticlesDrawn = st.weatherParticlesDrawn;

    if (perf::Enabled())
    {
        perf::Picture picture;
        picture.x = static_cast<int32_t>(sess.vehState.position.x);
        picture.z = static_cast<int32_t>(sess.vehState.position.z);
        picture.y = sess.vehState.position.y;
        const Vec3f *const eye = &renderCam.eye, *const forward = &renderCam.forward;
        picture.eye[0] = eye->x, picture.eye[1] = eye->y, picture.eye[2] = eye->z;
        picture.forward[0] = forward->x, picture.forward[1] = forward->y, picture.forward[2] = forward->z;
        picture.fov = 2.0f * std::atan(1.0f / renderCam.projMatrix.m[5]) * 57.29578f;
        picture.gates = sess.hasRaceCourse ? sess.raceSession.checkpointsCleared : 0u;
        const uint32_t opponents = sess.hasRaceCourse && sess.aiRacePack.initialized
            ? std::min(sess.aiRacePack.activeCount, kMaxAiOpponents) : 0u;
        for (uint32_t ai = 0u; ai < opponents; ++ai)
        {
            const AiOpponentState& op = sess.aiRacePack.opponents[ai];
            const float dx = op.vehState.position.x - renderCam.eye.x, dz = op.vehState.position.z - renderCam.eye.z;
            if (op.active && dx * renderCam.forward.x + dz * renderCam.forward.z > 0.0f && dx * dx + dz * dz < 60.0f * 60.0f)
                ++picture.cars;
        }
        picture.dust = st.vehicleParticlesDrawn;
        picture.tracks = st.skidDecalDraws;
        picture.screen = st.screenFxDraws;
        picture.bodies = sess.looseObjects.bodyCount();
        picture.loose = sess.looseObjects.steppedCount();
        picture.behind = g_behindWalls[0];
        static RetailStepWork counted;
        const RetailStepWork& work = RetailWorkDone();
        picture.steps = sess.stepsOfPicture;
        sess.stepsOfPicture = 0u;
        picture.awake = work.loose - counted.loose;
        picture.contacts = work.contacts - counted.contacts;
        picture.impulses = work.impulses - counted.impulses;
        counted = work;
        perf::NotePicture(picture);
    }
    perf::Mark(perf::kSecEffects);
    // 5. Stage R1c: Authentic Retail SHARED.DPC COMPTEUR Analog RPM & Damage Dials, Top Compass, & Frameless Minimap.
    static const PlayableEvent kDefaultHudEvent = {"USA1 SALT LAKE SPRINT", "Salt Lake", 0u};
    const PlayableEvent& activeEv = (!sess.playableEvents.empty() && sess.activeEventIdx < sess.playableEvents.size())
        ? sess.playableEvents[sess.activeEventIdx]
        : kDefaultHudEvent;
    Vec3f oppRadarPos[kMaxAiOpponents + kMaxHubTrafficVehicles] = {};
    const uint32_t oppRadarCount = CollectOpponentRadarPositions(
        (sess.hasRaceCourse && sess.aiRacePack.initialized) ? &sess.aiRacePack : nullptr,
        (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized) ? &sess.hubTrafficPack : nullptr,
        oppRadarPos, kMaxAiOpponents + kMaxHubTrafficVehicles);
    HudExtraTelemetry hudExtra = {};
    hudExtra.damageNormalized = sess.vehState.damageNormalized;
    if (const VehicleSpecEntry* hudSpec = GetActivePlayerSpec(sess))
        hudExtra.engineMaxRpm = hudSpec->physics.redlineRpm;
    hudExtra.cameraForward    = renderCam.forward;
    hudExtra.viewMatrix       = renderCam.viewMatrix.m;
    hudExtra.projMatrix       = renderCam.projMatrix.m;
    hudExtra.timeSeconds      = sess.runtimeAnimSec;
    hudExtra.navigatorArrows  = sess.menuState.options.navigator3dEnabled;
    hudExtra.routeXZ          = sess.gpsRouteXZ.data();
    hudExtra.routeCount       = static_cast<uint32_t>(sess.gpsRouteXZ.size() / 2u);
    hudExtra.routeArrowAt     = sess.gpsArrowAt;
    hudExtra.routeArrowDir    = sess.gpsArrowDir;
    hudExtra.routeArrowCount  = sess.gpsArrows;
    if (!sess.hasRaceCourse && activeEv.mode == PlayableEventMode::FreeRideHub)
    {
        // The original draws the emblem of every camp in free ride, visited or not (0x004AB220). No two are within the
        // map's reach of each other: the nearest is enough.
        float nearest = 0.0f;
        for (const Usa1HubCampSpawn& camp : sess.hubCampSpawns)
        {
            const float dx = camp.startPos.x - sess.vehState.position.x, dz = camp.startPos.z - sess.vehState.position.z;
            if (hudExtra.hasCamp && dx * dx + dz * dz >= nearest)
                continue;
            nearest = dx * dx + dz * dz;
            hudExtra.hasCamp = true;
            hudExtra.campPos = camp.startPos;
        }
    }
    // Region name over what is being played (zone_notice.h). A world without regions shows the camp's in free ride.
    const bool freeRideCamp = !sess.hasRaceCourse && activeEv.mode == PlayableEventMode::FreeRideHub &&
                              !activeEv.hubName.empty();
    if (!sess.terrain.genWorld.regions.empty() || freeRideCamp)
    {
        const bool regions = !sess.terrain.genWorld.regions.empty();
        const int region = regions ? WorldRegionAt(sess.terrain.genWorld, sess.vehState.position.x,
                                                   sess.vehState.position.z)
                                   : 0;
        const uint32_t nameTt = regions
                                    ? WorldRegionNameTt(sess.terrain.genWorld, region, sess.careerCatalog)
                                    : activeEv.titleTtId; // hub uid = text id of its name ("Offshore Shack")
        const bool counting = sess.hasRaceCourse && sess.raceSession.phase == RacePhase::Countdown;
        hudExtra.bannerAlpha = StepZoneNotice(&sess.zoneNotice, region, counting, sess.runtimeAnimSec,
                                              &sess.spawnAnimSec);
        hudExtra.bannerTitle = (nameTt != 0u && !sess.trText.Empty())
                                   ? sess.trText.GetText(nameTt, activeEv.hubName.c_str())
                                   : activeEv.hubName.c_str();
        if (!sess.trText.Empty())
            hudExtra.bannerStatus = sess.trText.GetText(
                ZoneNoticeStatusTt(sess.hasRaceCourse, activeEv.isChallenge,
                                   activeEv.isChallenge && activeEv.sourceCourseIndex < 0),
                nullptr);
    }

    if (sess.gameMenu.isOpen())
        DrawMenuLayer(r, sess, renderCam, sess.runtimeAnimSec, dt);
    else if (sess.gameMenu.resultsOpen() && !sess.rtcPlayer.active)
        sess.gameMenu.DrawResults(sess.raceEnd.running ? sess.raceEnd.fade : 1.0f);
    else if (sess.raceEnd.running)
        ; // the page is gone, the screen turns black
    else if (const float film = PutBackTime(sess); !sess.rtcPlayer.active && film >= 0.0f && film < PutBackClock::kHudAt)
        ; // the film of the way back takes it away (message 0x10D)
    else if (!sess.rtcPlayer.active && !TutorialShowing(sess))
    {
        const VehicleState* hudVeh = &sess.vehState;
        static VehicleState refHudVeh;
        if (g_refHudSpeedMps > 0.0f)
        {
            refHudVeh = sess.vehState;
            refHudVeh.velocity = {sess.vehState.forward.x * g_refHudSpeedMps, sess.vehState.forward.y * g_refHudSpeedMps,
                                  sess.vehState.forward.z * g_refHudSpeedMps};
            refHudVeh.speedKmh = g_refHudSpeedMps * 3.6f;
            hudVeh = &refHudVeh;
        }
        if (!sess.hasRaceCourse)
        {
            StepCompass(sess, renderCam);
            hudExtra.marks = sess.compass.marks();
            hudExtra.markCount = sess.compass.count();
        }
        DrawIngameHudAndRadar2D(r, sess.fontSmall, sess.fontLarge, SolidUiMaterial(),
                                activeEv, *hudVeh, &sess.terrain,
                                sess.hasRaceCourse ? &sess.activeCourse : nullptr,
                                sess.hasRaceCourse ? &sess.raceSession : nullptr,
                                sess.profileSave,
                                &sess.menuState,
                                oppRadarPos, oppRadarCount,
                                sess.uiAtlas.loaded ? &sess.uiAtlas : nullptr,
                                sess.trText.Empty() ? nullptr : &sess.trText,
                                &hudExtra);

        if (!sess.gameMenu.isOpen() && !sess.gameMenu.resultsOpen())
        {
            DrawRaceDisplay(sess, dt);
            sess.noticePanel.Draw(sess.notices);
            const TrTextCatalog* trPtr = sess.trText.Empty() ? nullptr : &sess.trText;
            if (!sess.hasRaceCourse && sess.menuState.editor.freeRoamPlacement.active)
            {
                DrawFreeRoamEditorHudOverlay2D(r, sess.fontSmall, SolidUiMaterial(),
                                               sess.menuState.editor, trPtr);
            }
        }
    }
    else if (sess.rtcOut.letterboxRatio > 0.01f)
    {
        const float barH = std::min(68.0f, static_cast<float>(kScreenH) * sess.rtcOut.letterboxRatio);
        r->SetMaterial(SolidUiMaterial());
        const Vec4f barCol = {0.02f, 0.02f, 0.03f, 0.94f};
        const float uv0[2] = {0.0f, 0.0f};
        const float uv1[2] = {1.0f, 1.0f};
        Vec2f p0 = {0.0f, 0.0f}, p1 = {static_cast<float>(kScreenW), barH};
        r->DrawQuadRect(&p0, &p1, uv0, uv1, &barCol, &barCol, 0.05f, 0u);
        Vec2f b0 = {0.0f, static_cast<float>(kScreenH) - barH}, b1 = {static_cast<float>(kScreenW), static_cast<float>(kScreenH)};
        r->DrawQuadRect(&b0, &b1, uv0, uv1, &barCol, &barCol, 0.05f, 0u);
    }

    // Lightning over all of it, as in the original (layer 1000), for this one picture
    if ((gLightning.get() & 1) != 0 && !(gFxOff.get() & 4) && !perf::Off(perf::kEffects))
        DrawScreenCover(r, {1.0f, 1.0f, 1.0f, sess.lightning.flash});
    if (gLightning.get() != 3)
        sess.lightning.flash = 0.0f;

    // The transition over the way back onto the track. Not in a menu: there the game stands still, and the menu would stay
    // covered.
    if (const float film = PutBackTime(sess); film >= 0.0f && !sess.rtcPlayer.active && !sess.gameMenu.isOpen())
    {
        const uint64_t begun = platform::GetProcessTimeMicros();
        sess.putBackDraws = DrawPutBackFilm(r, sess.putBackFilm, film);
        sess.putBackMicros = std::max(sess.putBackMicros, static_cast<uint32_t>(platform::GetProcessTimeMicros() - begun));
        r->SetProjectionMatrix(renderCam.projMatrix);
        r->SetViewMatrix(renderCam.cameraWorldMatrix);
    }

    DrawTutorial(r, sess);
    DrawJumpCover(r, sess);
    perf::Mark(perf::kSecHud);
    if (groundPrepared || vegPrepared)
    {
        r->Virtual106(); // close the HUD's 2D batch segment before queuing 3D items
        perf::Mark(perf::kSecHud);
        WaitFrameJobs();
        perf::Mark(perf::kSecJobWait);
        for (uint32_t job = perf::kColWalls; job <= perf::kColRiderJob; ++job)
        {
            perf::AddColumn(static_cast<perf::Column>(job), g_jobMicros[job - perf::kColWalls]);
            g_jobMicros[job - perf::kColWalls] = 0u;
        }
        if (groundPrepared)
        {
            sess.ground.FinishPrepareFrame();
            ++g_lakePictures;
            g_lakeBlocks += sess.ground.Stats().lakeBed;
        }
        if (vegPrepared)
            sess.vegetation.FinishPrepareFrame();
        if (checkSolids)
        {
            CheckSolids(sess, cullView);
            solid_check::g_notes = nullptr;
        }
        QueueItem& qPost = CurrentQueueItem();
        qPost.setKind(1u);
        qPost.setSort(1u, 0u, 0u);
        qPost.setVariant(RetailSceneVariant());
        qPost.setFeatureMaskOr(0u);
        qPost.setFeatureMaskAnd(0xFFFFu);
        qPost.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
        qPost.setDepthKey(25.0f);
        qPost.setTargetDescriptor(0u);
        if (landMask && (groundPrepared || vegPrepared))
        {
            UploadRetailLight(r, sess.weatherOut.light);
            for (uint32_t slice = 0u; slice < kShadowSliceCount; ++slice)
            {
                if (!(landMask & (1u << slice)))
                    continue;
                ResumeRetailShadowSlice(r, &sess.shadows, slice);
                if (groundPrepared)
                    sess.ground.CommitPreparedShadow(slice);
                if (vegPrepared)
                    sess.vegetation.CommitPreparedShadow(slice);
            }
            EndRetailShadows(r, &sess.shadows);
        }
        perf::Mark(perf::kSecCastGround);
        UploadRetailLight(r, sess.weatherOut.light);
        if (groundPrepared)
        {
            SetGeometryCategory(GeometryCategory::Terrain);
            sess.ground.CommitPreparedMain();
        }
        perf::Mark(perf::kSecGroundQueue);
        if (vegPrepared)
        {
            SetGeometryCategory(GeometryCategory::Prop);
            sess.vegetation.CommitPreparedMain();
            const VegetationDrawStats& v = sess.vegetation.Stats();
            VegetationDrawStats& peak = sess.peakVegetation;
            peak.draws = std::max(peak.draws, v.draws);
            peak.triangles = std::max(peak.triangles, v.triangles);
            peak.plants = std::max(peak.plants, v.plants);
            peak.updateMicros = std::max(peak.updateMicros, v.updateMicros);
            peak.dropped = std::max(peak.dropped, v.dropped);
        }
        perf::Mark(perf::kSecPlantQueue);
        if (groundPrepared && !perf::Off(perf::kCube))
        {
            SetGeometryCategory(GeometryCategory::Other);
            UploadRetailLight(r, sess.weatherOut.light);
            EnqueueCubeFace(r, &sess.ground, &sess.skyDomePack, sess.weatherOut.light, renderCam.eye,
                            renderCam.cameraWorldMatrix, renderCam.projMatrix);
        }
        perf::Mark(perf::kSecCube);
    }
    if (headlights.count != 0u)
    {
        r->Virtual106(); // as above: close the HUD's 2D batch segment before queuing 3D items
        EnqueueHeadlightPass(r, sess, headlights, headlightStrength, renderCam, cullView, &st);
    }
    r->RenderAndPresent(dt);
    BootDone("world_picture");

    if (outStats)
        *outStats = st;
}

// Once a frame of the interactive loop, `us` after the one before. When the page of the result has faded in, one line says
// where the time of the picture of the finish went, and how long the longest picture after it was.
static void LogFinish(IngameSession& sess, uint32_t us)
{
    IngameSession::FinishClock& c = sess.finishClock;
    if (c.beganUs == 0u)
        return;
    if (c.picture == 0u)
        c.picture = us;
    else
        c.longestAfter = std::max(c.longestAfter, us);
    if (sess.raceEnd.running && sess.raceEnd.fade < 1.0f)
        return;
    c.beganUs = 0u;
    LOG("FINISHCLOCK: picture %u us: reward %u, result %u, pages %u, save %u, sound and streaming %u, drawing %u, of it the page %u; "
        "longest picture of the fade %u us, %u pictures loaded late, writing the save took %u us; heap %u KiB\n",
        static_cast<unsigned>(c.picture), static_cast<unsigned>(c.reward), static_cast<unsigned>(c.result),
        static_cast<unsigned>(c.pages), static_cast<unsigned>(c.save), static_cast<unsigned>(c.world),
        static_cast<unsigned>(c.draw), static_cast<unsigned>(c.page), static_cast<unsigned>(c.longestAfter),
        static_cast<unsigned>(sess.gameMenu.resultsStats().loads - c.loads), static_cast<unsigned>(LateProfileSaveMicros()),
        static_cast<unsigned>(mallinfo().uordblks / 1024));
}

// Once a frame of the interactive loop, `us` after the one before: the times of a jump from the press to the clear
// picture, and of a flight its slow pictures, the heap at its fullest and the music's underruns.
static void LogJumpAndFlight(IngameSession& sess, uint32_t us)
{
    const uint64_t now = platform::GetProcessTimeMicros();
    const auto ms = [](uint64_t a, uint64_t b) { return b > a ? static_cast<unsigned>((b - a) / 1000u) : 0u; };
    if (sess.jumpAskedUs != 0u && !sess.jump.go)
    {
        if (sess.jumpFirstUs == 0u && sess.jumpLoadedUs > sess.jumpAskedUs)
            sess.jumpFirstUs = now, JumpMark("first_picture");
        // The frame that just ended: behind the loading picture, then fading in.
        if (sess.jumpLoadedUs > sess.jumpAskedUs && now > sess.jumpLoadedUs + us)
            sess.jumpLongestUs = std::max(sess.jumpLongestUs, us);
        if (sess.jumpStandsUs == 0u && sess.jump.waited == 0u && sess.jumpLoadedUs > sess.jumpAskedUs)
            sess.jumpStandsUs = now, JumpMark("new_place");
    }
    if (sess.jumpAskedUs != 0u && !sess.jump.go && sess.jump.waited == 0u && sess.jump.cover <= 0.0f)
    {
        LOG("JUMPCLOCK: load after %u ms, loading picture after %u ms, loaded after %u ms, new place after %u ms, "
            "clear after %u ms, first picture %u ms after the load, longest of the others %u us; heap highest %u KiB\n",
            ms(sess.jumpAskedUs, sess.jumpLoadUs), ms(sess.jumpAskedUs, sess.jumpPictureUs),
            ms(sess.jumpAskedUs, sess.jumpLoadedUs), ms(sess.jumpAskedUs, sess.jumpStandsUs),
            ms(sess.jumpAskedUs, now), ms(sess.jumpLoadedUs, sess.jumpFirstUs), static_cast<unsigned>(sess.jumpLongestUs),
            static_cast<unsigned>(perf::Heap().peak / 1024u));
        JumpMark("fade_in");
        char parts[640];
        g_jumpParts.Write(parts, sizeof(parts));
        const perf::HeapWatch heap = perf::Heap();
        LOG("JUMPPARTS ms:%s; heap: at least %u KiB never taken, most in use at a mark %u KiB (%s)\n", parts,
            static_cast<unsigned>((heap.limit - std::min(heap.limit, heap.lately)) / 1024u), static_cast<unsigned>(g_jumpParts.HeapKiB()),
            g_jumpParts.HeapAt());
        g_jumpParts.End();
        sess.jumpAskedUs = 0u;
    }
    auto& f = sess.flightClock;
    const bool flying = sess.rtcPlayer.active && !sess.jump.go && sess.jump.waited == 0u;
    if (flying)
    {
        const uint32_t underruns = sess.audioMixer.GetTelemetry().musicUnderruns;
        if (!f.flying)
            f = {true, static_cast<int>(sess.rtcPlayer.kind), 0u, 0u, 0u, 0u, 0u, 0u, underruns, 0.0f};
        else
        {
            ++f.frames;
            f.slow33 += us > 33400u ? 1u : 0u;
            f.slow50 += us > 50000u ? 1u : 0u;
            if (us > f.longestUs)
                f.longestUs = us, f.longestAt = f.frames;
            f.sec += static_cast<float>(us) * 1e-6f;
        }
        f.heapPeakKiB = std::max(f.heapPeakKiB, static_cast<uint32_t>(mallinfo().uordblks / 1024));
    }
    else if (f.flying && !sess.rtcPlayer.active)
    {
        f.flying = false;
        LOG("FLIGHTCLOCK: kind %d, %u pictures in %.2f s, %u > 33.4 ms, %u > 50 ms, longest %u us (picture %u), heap at most %u KiB, "
            "music underruns %u\n",
            f.kind, static_cast<unsigned>(f.frames), static_cast<double>(f.sec), static_cast<unsigned>(f.slow33),
            static_cast<unsigned>(f.slow50), static_cast<unsigned>(f.longestUs), static_cast<unsigned>(f.longestAt),
            static_cast<unsigned>(f.heapPeakKiB),
            static_cast<unsigned>(sess.audioMixer.GetTelemetry().musicUnderruns - f.underruns));
    }
}

// A file the program notes something down in. A try with the package alone (packtest.flag) begins with none and leaves the
// others as they are. The folder is made here: a fresh card has none, and without it no note is ever kept.
std::string NotesPath(const char* name)
{
    static const std::string folder = [] {
        const std::string f = shaders::OnlyPackage() ? std::string(shaders::CacheFolder()) : std::string("ux0:data/fuelgx/");
        shaders::MakeFolders(f.c_str());
        return f;
    }();
    return folder + name;
}

// The shader programs of earlier launches (shader_build.h, LoadUsedVariants), so that no picture of a race reads them.

const std::string& UsedShadersPath()
{
    static const std::string path = NotesPath("usedshaders.txt");
    return path;
}
tune::Tunable gUsedShaders("usedshaders", 1); // 0: each program when the first picture needs it
int gUsedShadersQuality = -1;                 // read for this quality setting

void LoadUsedShaders()
{
    if (gUsedShaders.get() == 0)
        return;
    gUsedShadersQuality = gQualityPreset.get();
    const shaders::UsedVariants u = shaders::LoadUsedVariants(UsedShadersPath().c_str());
    LOG("USED SHADERS: quality %d, %u listed, %u read, %u KiB, %u ms; in no pack: %u read, %u not there, %u left out, %u ms\n",
        gUsedShadersQuality, static_cast<unsigned>(u.listed), static_cast<unsigned>(u.loaded), static_cast<unsigned>(u.bytes / 1024u),
        static_cast<unsigned>(u.micros / 1000u), static_cast<unsigned>(u.loose), static_cast<unsigned>(u.missing),
        static_cast<unsigned>(u.left), static_cast<unsigned>(u.looseMicros / 1000u));
}

tune::Tunable gLateShaders("lateshaders", 1); // 0: a picture waits for a program it needs for the first time

// The programs that were read while somebody drove: none of them was on a list. Not in a race, a line takes time.
void LogLateShaders(const char* where)
{
    FinishSubmit();
    const shaders::LateStats st = shaders::TakeLateStats();
    if (st.programs > 0u)
        LOG("SHADERS LATE %s: %u programs not on the list (%u in no pack), longest read %u us (%s), there after at most %u us, "
            "at most %u us in a picture\n",
            where, static_cast<unsigned>(st.programs), static_cast<unsigned>(st.loose), static_cast<unsigned>(st.longestUs), st.longest,
            static_cast<unsigned>(st.waitUs), static_cast<unsigned>(st.pictureUs));
}

// Where a picture may take long: behind the black screen, in a menu outside a race and at the end.
void KeepUsedShaders()
{
    FinishSubmit();
    static uint32_t failed = 0u;
    if (gUsedShaders.get() != 0 && !shaders::AppendUsedVariants(UsedShadersPath().c_str()) && LogThis(++failed))
        LOG("USED SHADERS: %s cannot be written (%u times)\n", UsedShadersPath().c_str(), static_cast<unsigned>(failed));
    LogLateShaders("drive");
}

bool StepJump(IngameSession& sess, float dt)
{
    if (sess.jump.go)
        KeepUsedShaders();
    if (sess.jump.go && sess.jump.cover >= 1.0f)
    {
        sess.musicMix.Close(&sess.proceduralMusic, &sess.myMusic); // Before anything loads: its thread would not get the card and the processor in time
        LogRaceMusic(sess);
        sess.raceMusic.Close();
    }
    const uint32_t waited = sess.jump.waited;
    const bool stands = sess.jump.Step(dt, sess.ground.Stats().missingTiles + sess.vegetation.Stats().missingTiles == 0u);
    if (waited > 0u && sess.jump.waited == 0u && sess.jump.onSpot)
    {
        const uint64_t now = platform::GetProcessTimeMicros();
        LOG("RACE LEFT: black for %u ms: %u ms free-ride vehicles and preset, then %u pictures in %u ms for ground and plants; "
            "still missing ground=%u plants=%u\n",
            static_cast<unsigned>((now - sess.leaveBlackUs) / 1000u), static_cast<unsigned>((sess.leaveWorkUs - sess.leaveBlackUs) / 1000u),
            static_cast<unsigned>(waited), static_cast<unsigned>((now - sess.leaveWorkUs) / 1000u),
            static_cast<unsigned>(sess.ground.Stats().missingTiles), static_cast<unsigned>(sess.vegetation.Stats().missingTiles));
    }
    else if (waited > 0u && sess.jump.waited == 0u)
        LOG("JUMP: %u frames behind the black screen, missing ground=%u plants=%u\n", static_cast<unsigned>(waited),
            static_cast<unsigned>(sess.ground.Stats().missingTiles), static_cast<unsigned>(sess.vegetation.Stats().missingTiles));
    return stands;
}

// The original flies over the start before the countdown and ends behind the player's place on the grid; the main loop
// holds the game while it does.
static bool StartRaceFlight(IngameSession& sess)
{
    StartLoadReport();
    const bool started = StartRtcCutscene(&sess.rtcPlayer, RtcCutsceneKind::RaceStart, sess.vehState.position,
                                          sess.vehState.headingRad, "ux0:data/fuel/RTC/TELEPORT_HELICO.DPC");
    if (started)
    {
        ++sess.totalRtcCutscenesPlayed;
        StepRtcCutscene(&sess.rtcPlayer, 0.0f, &sess.rtcOut);
        const Vec3f& at = sess.vehState.position;
        const Vec3f& line = sess.activeCourse.startPos;
        LOG("RACE flight %.1f s from %.1f %.1f %.1f yaw %.3f, start line %.1f %.1f %.1f yaw %.3f\n",
            static_cast<double>(sess.rtcPlayer.durationSec), static_cast<double>(at.x), static_cast<double>(at.y),
            static_cast<double>(at.z), static_cast<double>(sess.vehState.headingRad), static_cast<double>(line.x),
            static_cast<double>(line.y), static_cast<double>(line.z), static_cast<double>(sess.activeCourse.startYawRad));
    }
    return started;
}

// The same flight to a heliport, from where the player's vehicle has been put.
static bool StartHeliportFlight(IngameSession& sess)
{
    const bool started = StartRtcCutscene(&sess.rtcPlayer, RtcCutsceneKind::HeliportAirlift, sess.vehState.position,
                                          sess.vehState.headingRad, "ux0:data/fuel/RTC/TELEPORT_HELICO.DPC", nullptr,
                                          0u, 3.2f); // the length only for a stand-in without the file
    if (started)
    {
        ++sess.totalRtcCutscenesPlayed;
        StepRtcCutscene(&sess.rtcPlayer, 0.0f, &sess.rtcOut);
    }
    return started;
}

// More of the start in a second loading thread: the plant index after the heights and roads, effects, pictures and shader
// programs beside plants and ground. 0: in turn.
tune::Tunable gStartBeside("startbeside", 1);
tune::Tunable gTerrainBeside("terrainbeside", 1); // 0: the start reads the ground after the vehicles, not beside them
// Until the garage is there the ground's thread reads the card only while the vehicles' one does not. 0: both at once.
tune::Tunable gGarageFirst("garagefirst", 1);
// The trees and bushes are 600 records of some hundred bytes in about 50 blocks of the archive. 0: one read of the card for each.
tune::Tunable gPlantBlocks("plantblocks", 64); // at most so many blocks of 32 KiB, given back when the plants are read
// The start makes the water for the first picture beside the sectors, the ground and the plants. 0: that picture waits for it.
tune::Tunable gWaterAhead("waterahead", 1);
tune::Tunable gFillTogether("filltogether", 1); // 0: the ground of a place is made after its plants
// Behind black the plants' one thread goes before the three of the ground, which leave it no core and then two idle ones.
// 0: as while driving.
tune::Tunable gPlantsFirst("plantsfirst", 1);

// Plants and ground change places, 166 and 168 with the game at 160, for as long as this lives. Nothing is above 166 that
// was not before.
class PlantsFirst
{
public:
    PlantsFirst(IngameSession& sess, bool on) : sess_(sess), on_(on)
    {
        if (on_)
            Say(sess_.ground.GoLast(true) & sess_.vegetation.GoFirst(true));
    }
    ~PlantsFirst()
    {
        if (on_)
            Say(sess_.vegetation.GoFirst(false) & sess_.ground.GoLast(false));
    }
    PlantsFirst(const PlantsFirst&) = delete;
    PlantsFirst& operator=(const PlantsFirst&) = delete;

private:
    static void Say(bool set)
    {
        if (!set)
            LOG("FAIL PLACE: the priority of plants or ground is not the one asked for\n");
    }
    IngameSession& sess_;
    const bool on_;
};

// The courses in the archive of the world, and the places of the camps, which come from the same scene.
void LoadUsa1Courses(IngameSession& sess)
{
    WorldScene scene;
    RaceCourseObjects objects;
    sess.extractedUsa1Courses = 0u;
    if (LoadCourseSceneFromDpcFile("ux0:data/fuel/WORLD/USA1.DPC", &scene, &objects))
    {
        sess.extractedUsa1Courses = ExtractMissionCoursesFromWorldScene(scene, &sess.usa1Courses, objects);
        ExtractUsa1HubCampSpawnsFromWorldScene(scene, &sess.hubCampSpawns, &objects.splines);
    }
}

// All ground and plants around `eye`, before a picture needs them. For the loader, behind the loading picture.
void FillPlace(IngameSession& sess, const Vec3f& eye)
{
    constexpr uint64_t kStuckMicros = 1500000u; // nothing came for so long: no room for the rest
    if (!sess.ground.Ready())
        return;
    const uint64_t t0 = platform::GetProcessTimeMicros();
    uint64_t lastUs = t0;
    uint32_t passes = 0u, ground = 0u, plants = 0u, least = UINT32_MAX, plantsUs = 0u, groundUs = 0u;
    // Only once: a ground update that has to finish asks for coarse tiles in place of the finest. These come in the
    // passes after it, as in the pictures of a drive. Room for plants may also be free only some passes later.
    sess.ground.FillNow();
    uint32_t aheadTiles = 0u, aheadMs = 0u, aheadWaitMs = 0u;
    float aheadMetres = 0.0f;
    const bool first = gPlantsFirst.get() > 0 && gFillTogether.get() > 0;
    const PlantsFirst order(sess, first);
    // The plants are made by one thread, the ground by three: side by side
    const std::function<void()> meanwhile = [&] {
        sess.ground.Update(eye, false, first);
        groundUs += sess.ground.Stats().updateMicros;
    };
    if (sess.plantsAhead)
    {
        IngameSession::PlantsAhead& ahead = *sess.plantsAhead;
        if (VegetationCanopy* const canopy = sess.vegetation.Canopy())
            canopy->SetEye(eye); // the ground asks it
        while (!ahead.ended) // the ground's threads have the time meanwhile
        {
            meanwhile();
            platform::SleepMicros(2000u);
        }
        ahead.thread->Join();
        aheadTiles = ahead.tiles, aheadMs = ahead.micros / 1000u;
        aheadMetres = std::hypot(eye.x - ahead.eye.x, eye.z - ahead.eye.z);
        aheadWaitMs = static_cast<uint32_t>((platform::GetProcessTimeMicros() - t0) / 1000u);
        sess.plantsAhead.reset();
        lastUs = platform::GetProcessTimeMicros();
    }
    const uint32_t built = sess.vegetation.BuiltTiles();
    do
    {
        if (passes++ > 0u) // with the plants through, the ground's threads have work for longer and need the core
            platform::SleepMicros(first && plants == 0u ? 10000u : 2000u);
        sess.vegetation.FillNow();
        sess.vegetation.Update(eye, sess.runtimeAnimSec, passes == 1u && gFillTogether.get() > 0 ? meanwhile : std::function<void()>());
        sess.ground.Update(eye, !first, first);
        plantsUs += sess.vegetation.Stats().updateMicros;
        groundUs += sess.ground.Stats().updateMicros;
        ground = sess.ground.Stats().missingTiles;
        plants = sess.vegetation.Stats().missingTiles;
        if (ground + plants < least)
        {
            least = ground + plants;
            lastUs = platform::GetProcessTimeMicros();
        }
    } while (least > 0u && platform::GetProcessTimeMicros() - lastUs < kStuckMicros);
    if (first)
        sess.ground.Update(eye); // the filling is over: from here on as in every picture
    LOG("PLACE: filled in %u ms, %u passes, plants=%u ms ground=%u ms, missing ground=%u plants=%u, plants first=%d\n",
        static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u), static_cast<unsigned>(passes),
        static_cast<unsigned>(plantsUs / 1000u), static_cast<unsigned>(groundUs / 1000u), static_cast<unsigned>(ground),
        static_cast<unsigned>(plants), first ? 1 : 0);
    if (aheadTiles > 0u)
        LOG("PLANTS AHEAD: %u tiles in %u ms beside the loading, waited %u ms for them; the camera is %d m from there, %u tiles made after it\n",
            static_cast<unsigned>(aheadTiles), static_cast<unsigned>(aheadMs), static_cast<unsigned>(aheadWaitMs),
            static_cast<int>(aheadMetres), static_cast<unsigned>(sess.vegetation.BuiltTiles() - built));
}

// Where the next picture looks from.
Vec3f NextEye(const IngameSession& sess)
{
    if (sess.gameMenu.isOpen()) // after a jump only the menu of a camp
        return MenuCamera(sess).eye;
    return sess.rtcPlayer.active ? sess.rtcOut.eye : sess.chaseCam.eye;
}

// The lines of the next jump's screen, with a new order when all seven have been shown.
void NextStatistics(IngameSession& sess)
{
    if (sess.statisticAt >= kLoadingStatistics)
    {
        uint32_t seed = static_cast<uint32_t>(platform::GetProcessTimeMicros());
        for (uint32_t i = kLoadingStatistics - 1u; i > 0u; --i)
        {
            seed = seed * 1664525u + 1013904223u;
            std::swap(sess.statisticOrder[i], sess.statisticOrder[(seed >> 16) % (i + 1u)]);
        }
        sess.statisticAt %= kLoadingStatistics;
    }
    const MenuGameSources src = MenuSources(sess);
    for (uint32_t i = 0u; i < kLoadingStatistics; ++i)
        sess.statisticLines[i] = LoadingStatistic(src, i, sess.menuState.options.useMph);
}

// Behind a black screen, once the place of the active event is there: the film its zone still owes, one try.
// Returns how long it took in microseconds, 0 if none was shown.
uint64_t PlayZoneFilm(IngameSession& sess, bool race)
{
    const uint32_t zone = ZoneOfEvent(sess, sess.activeEventIdx);
    if (!sess.playFilm || !sess.owedFilms.DueAt(zone, race))
        return 0u;
    const std::string film = ZoneFilm(sess.careerCatalog.hubs[zone].name);
    const uint64_t from = platform::GetProcessTimeMicros();
    const FilmStart start = sess.playFilm(film, true);
    if (sess.owedFilms.Tried(zone, start))
        SaveProfile(sess); // the save may have left the visit out
    else
        LOG("film %s: still owed, it comes at the next arrival\n", film.c_str());
    return start == FilmStart::Plays ? platform::GetProcessTimeMicros() - from : 0u;
}

// The sounds of leaving and arriving go with it. `race`: what is there after it, for the preset. `arrives`: the active event is
// where the player is then, so its zone may show its film.
void BeginJump(Renderer* r, IngameSession& sess, bool race, std::function<void()> action, bool arrives = true)
{
    if (sess.jump.go)
        return;
    sess.worldSounds.PlayTransition(false);
    sess.jumpAskedUs = platform::GetProcessTimeMicros();
    sess.jumpPictureUs = sess.jumpStandsUs = sess.jumpFirstUs = 0u;
    sess.jumpLongestUs = 0u;
    g_jumpParts.Begin(sess.jumpAskedUs);
    perf::WatchHeapAnew();
    const bool onPicture = sess.jump.waited > 0u && sess.jump.cover >= 1.0f; // of the start: it stays
    // While the player is moved the original plays TrackLoading (0x004E6610), from the start of the teleport (0x0057E650)
    // until the camp or the free ride is there (0x0057DFF0). Not at the start of the game, where the menu's music stays,
    // and not towards a race, whose own music goes first.
    const bool song = !onPicture && !race && !sess.musicMix.Taken();
    if (song)
        sess.musicPlayer.Stop(BlackJump::kFadeTime);
    sess.jump.Begin([r, &sess, onPicture, race, arrives, song, action = std::move(action)] {
        // The loading screen of the original, from a thread of its own while this one loads.
        if (!onPicture)
        {
            NextStatistics(sess);
            sess.startCover = false;
            sess.loadingSec = 0.0f;
        }
        sess.jumpLoadUs = platform::GetProcessTimeMicros();
        JumpMark("fade_out");
        const bool shown = sess.loadingPicture && sess.startScreen.Run(sess.loadingPicture);
        if (sess.holdingsDue)
            (void)MenuData(sess, MenuMode::FreeRide); // hidden here; it checks the holdings
        UsePreset(sess, "jump"); // before anything of the new place is listed or loaded
        if (gUsedShadersQuality != gQualityPreset.get())
            LoadUsedShaders();
        // Before the place loads, which needs the most memory: to a race they are dropped, else they go to the GPU now.
        if (race)
            sess.vehiclesAhead.reset();
        else if (sess.vehiclesAhead)
        {
            sess.aiRacePack = AiRacePack(); // its opponents are vehicles of the other set
            LoadComputerVehicles(r, sess, {});
        }
        JumpMark("preset_shaders");
        sess.propsAfterFill = true;
        sess.campInside = kCampUnknown;
        if (song)
            sess.music.Loading(&sess.musicPlayer); // the player's own thread reads it while this one loads
        sess.plantsAheadMay = true;
        action();
        sess.plantsAheadMay = false;
        JumpMark("menu_count_in");
        FillPlace(sess, NextEye(sess));
        JumpMark("filling");
        sess.propsAfterFill = false;
        FinishPlaceProps(r, sess);
        LogPropStats("jump", sess.usa1Streamer.placedStats(), sess.ground.Stats()); // nothing of them is drawn yet
        sess.ground.FillNow(); // the little the camera still moves
        sess.vegetation.FillNow();
        if (shown)
            sess.startScreen.Stop();
        JumpMark("picture_ends");
        const uint64_t took = arrives ? PlayZoneFilm(sess, race) : 0u; // not part of the loading
        if (took > 0u)
        {
            JumpMark("film");
            sess.jumpAskedUs += took, sess.jumpLoadUs += took;
            if (sess.jumpPictureUs)
                sess.jumpPictureUs += took;
        }
        if (song)
        {
            sess.musicMix.NewPiece();
            sess.music.Restart(&sess.musicPlayer); // arrived: it fades and the place's music follows
        }
        sess.jumpLoadedUs = platform::GetProcessTimeMicros();
        // The next jump goes on after the last one that was on the screen
        if (!sess.startCover && sess.loadingSec >= kLoadingPictureAfter)
            sess.statisticAt += 1u + static_cast<uint32_t>(sess.loadingSec / kStatisticSeconds);
        if (took > 0u)
            sess.loadingSec = 0.0f; // from the black end of the film into the place, no loading picture again
        sess.worldSounds.PlayTransition(true);
    });
}

// The race goes and the place stays: a short black screen without loading picture and sounds, the music goes on.
void BeginLeave(IngameSession& sess, std::function<void()> action)
{
    sess.jump.Begin([&sess, action = std::move(action)] {
        sess.leaveBlackUs = platform::GetProcessTimeMicros();
        UsePreset(sess, "race left");
        action();
        sess.leaveBlackUs += PlayZoneFilm(sess, false);
        sess.leaveWorkUs = platform::GetProcessTimeMicros();
    }, true);
}

// The frames of a "run" or "tour" (reference-pose capture mode): log lines and refview_run_<name>.csv.
class RunRecorder
{
public:
    // Simulation times of a tour in microseconds; `sim` = vehicles with traffic and contacts, `fx` = weather, particles, decals.
    struct Work
    {
        uint32_t sim = 0u, sound = 0u, fx = 0u;
    };

    explicit RunRecorder(const char* name) : name_(name)
    {
        // Per frame, for the least value of several runs: a busy host stretches single frames in the emulator.
        file_ = std::fopen((std::string("ux0:data/fuelgx/refview_run_") + name + ".csv").c_str(), "w");
        if (file_)
        {
            std::setvbuf(file_, nullptr, _IOFBF, 256u * 1024u); // written at the end: the card would stop the drive
            std::fputs("tick,m,cpu,terrain,marker,sector,physic,ground,veg,submit,sim,sound,fx,draws,missing,dropped,kmh,traffic\n", file_);
        }
    }
    RunRecorder(const RunRecorder&) = delete;
    RunRecorder& operator=(const RunRecorder&) = delete;

    void Begin()
    {
        fuelgx::GetFrameGeometryStats(true);
        start_ = platform::GetProcessTimeMicros();
    }
    void End(const IngameSession& sess, uint32_t tick, float metres, const WorldStreamingTimes& st, const Work& work)
    {
        const uint32_t wallUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start_);
        const fuelgx::FrameGeometryStats geo = fuelgx::GetFrameGeometryStats(false);
        const uint32_t us = wallUs - geo.presentUs;
        const VegetationDrawStats& veg = sess.vegetation.Stats();
        const GroundDrawStats& ground = sess.ground.Stats();
        const unsigned traffic = sess.hasActiveHubTraffic ? static_cast<unsigned>(sess.hubTrafficPack.activeCount) : 0u;
        const auto u = [](uint32_t v) { return static_cast<unsigned>(v); };
        const auto ms = [](uint32_t v) { return static_cast<double>(v) / 1000.0; };
        ++frames_;
        sumUs_ += us;
        slow_ += us > 16667u ? 1u : 0u;
        rebuilds_ += st.collisionRebuilt ? 1u : 0u;
        maxUs_ = std::max(maxUs_, us);
        max_.terrainUs = std::max(max_.terrainUs, st.terrainUs);
        max_.sectorUs = std::max(max_.sectorUs, st.sectorUs);
        max_.physicUs = std::max(max_.physicUs, st.physicUs);
        maxWork_.sim = std::max(maxWork_.sim, work.sim);
        maxWork_.sound = std::max(maxWork_.sound, work.sound);
        maxWork_.fx = std::max(maxWork_.fx, work.fx);
        maxTraffic_ = std::max(maxTraffic_, traffic);
        maxVeg_.dropped = std::max(maxVeg_.dropped, veg.dropped);
        maxVeg_.triangles = std::max(maxVeg_.triangles, veg.triangles);
        maxGround_.dropped = std::max(maxGround_.dropped, ground.dropped);
        maxGround_.waiting = std::max(maxGround_.waiting, ground.waiting);
        maxGround_.cut = std::max(maxGround_.cut, ground.cut);
        maxGround_.residentVertices = std::max(maxGround_.residentVertices, ground.residentVertices);
        groundHoles_ += ground.complete ? 0u : 1u;
        if (tick > 0u) // the first frame fills everything
        {
            maxVeg_.missingTiles = std::max(maxVeg_.missingTiles, veg.missingTiles);
            maxVeg_.updateMicros = std::max(maxVeg_.updateMicros, veg.updateMicros);
            maxGround_.missingTiles = std::max(maxGround_.missingTiles, ground.missingTiles);
            maxGround_.updateMicros = std::max(maxGround_.updateMicros, ground.updateMicros);
        }
        const double kmh = static_cast<double>(sess.vehState.speedKmh);
        if (file_)
            std::fprintf(file_, "%u,%.0f,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%u,%.0f,%u\n", u(tick), static_cast<double>(metres), u(us),
                         u(st.terrainUs), u(st.markerUs), u(st.sectorUs), u(st.physicUs), u(ground.updateMicros),
                         u(veg.updateMicros), u(geo.submitUs), u(work.sim), u(work.sound), u(work.fx), u(geo.draws),
                         u(ground.missingTiles), u(ground.dropped), kmh, traffic);
        if (st.sectorUs > 4000u)
        {
            const Usa1StepTimes& s = sess.usa1Streamer.stepTimes();
            Later("REFVIEW STEP %s tick=%u thread_clock=%d all=%u list=%u nodes=%u meshes=%u textures=%u placed=%u archives=%u upload=%u\n",
                name_.c_str(), u(tick), platform::GetThreadTimeMicros() != 0u ? 1 : 0, u(st.sectorUs), u(st.listUs), u(s.nodes),
                u(s.meshes), u(s.textures), u(s.placed), u(s.archives), u(s.upload));
        }
        if (!perf::Enabled() && (us > 25000u || wallUs > 50000u))
            Later("REFVIEW SLOW %s tick=%u m=%.0f x=%.0f z=%.0f kmh=%.0f wall=%.1f cpu=%.1f terrain=%.1f marker=%.1f sector=%.1f physic=%.1f "
                "ground=%.1f veg=%.1f submit=%.1f sim=%.1f sound=%.1f fx=%.1f draws=%u traffic=%u\n", name_.c_str(), u(tick),
                static_cast<double>(metres), static_cast<double>(sess.vehState.position.x),
                static_cast<double>(sess.vehState.position.z), kmh, ms(wallUs), ms(us), ms(st.terrainUs), ms(st.markerUs), ms(st.sectorUs),
                ms(st.physicUs), ms(ground.updateMicros), ms(veg.updateMicros), ms(geo.submitUs), ms(work.sim), ms(work.sound),
                ms(work.fx), u(geo.draws), traffic);
    }
    void Finish()
    {
        if (file_)
            std::fclose(file_);
        file_ = nullptr;
        for (const std::string& line : later_)
            LOG("%s", line.c_str());
        later_.clear();
        const auto u = [](uint32_t v) { return static_cast<unsigned>(v); };
        const auto ms = [](uint32_t v) { return static_cast<double>(v) / 1000.0; };
        const char* const name = name_.c_str();
        LOG("REFVIEW RUN %s frames=%u avg=%.2f max=%.1f over16.7=%u terrain_max=%.1f sector_max=%.1f physic_max=%.1f rebuilds=%u\n",
            name, u(frames_), frames_ ? static_cast<double>(sumUs_) / 1000.0 / frames_ : 0.0, ms(maxUs_), u(slow_),
            ms(max_.terrainUs), ms(max_.sectorUs), ms(max_.physicUs), u(rebuilds_));
        LOG("REFVIEW RUN %s veg_update_max_us=%u veg_missing_tiles_max=%u veg_dropped_max=%u veg_tris_max=%u\n", name,
            u(maxVeg_.updateMicros), u(maxVeg_.missingTiles), u(maxVeg_.dropped), u(maxVeg_.triangles));
        LOG("REFVIEW RUN %s ground_update_max_us=%u ground_missing_tiles_max=%u ground_dropped_max=%u "
            "ground_cut_max=%u ground_waiting_max=%u ground_hole_frames=%u ground_vertices_max=%u\n", name,
            u(maxGround_.updateMicros), u(maxGround_.missingTiles), u(maxGround_.dropped), u(maxGround_.cut), u(maxGround_.waiting), u(groundHoles_), u(maxGround_.residentVertices));
        LOG("REFVIEW RUN %s sim_max=%.1f sound_max=%.1f fx_max=%.1f traffic_max=%u\n", name, ms(maxWork_.sim), ms(maxWork_.sound),
            ms(maxWork_.fx), maxTraffic_);
    }

private:
    // A line for the log, printed after the drive: on the console every line goes over the network and can stop the game.
    __attribute__((format(printf, 2, 3))) void Later(const char* format, ...)
    {
        char text[512];
        va_list args;
        va_start(args, format);
        std::vsnprintf(text, sizeof(text), format, args);
        va_end(args);
        if (later_.size() < 400u)
            later_.push_back(text);
    }

    std::string name_;
    std::vector<std::string> later_;
    std::FILE* file_ = nullptr;
    uint64_t start_ = 0u, sumUs_ = 0u;
    uint32_t frames_ = 0u, slow_ = 0u, rebuilds_ = 0u, maxUs_ = 0u;
    unsigned maxTraffic_ = 0u;
    WorldStreamingTimes max_;
    Work maxWork_;
    VegetationDrawStats maxVeg_;
    GroundDrawStats maxGround_;
    uint32_t groundHoles_ = 0u; // frames with a place without ground
};

// Way points of a "run" or "tour".
struct RunPath
{
    std::vector<Vec3f> points;
    std::vector<float> at; // metres from the start

    explicit RunPath(std::vector<Vec3f> p) : points(std::move(p)), at(1, 0.0f)
    {
        for (size_t i = 1u; i < points.size(); ++i)
            at.push_back(at.back() + Distance(points[i - 1u], points[i]));
    }
    float Length() const { return at.back(); }
    size_t SegmentAt(float metres) const // its end point
    {
        size_t seg = 1u;
        while (seg + 1u < points.size() && metres > at[seg])
            ++seg;
        return seg;
    }
    Vec3f Position(float metres, float* yaw) const
    {
        const size_t seg = SegmentAt(metres);
        const Vec3f& a = points[seg - 1u];
        const float dx = points[seg].x - a.x, dz = points[seg].z - a.z, len = at[seg] - at[seg - 1u];
        const float k = len > 0.0f ? (metres - at[seg - 1u]) / len : 0.0f;
        *yaw = std::atan2(dx, dz);
        return {a.x + dx * k, 0.0f, a.z + dz * k};
    }
    // The nearest place within the next 60 m, so that a road which comes back beside itself does not count.
    float Advance(float metres, const Vec3f& p) const
    {
        float best = metres, bestSq = 1.0e30f;
        for (size_t seg = SegmentAt(metres); seg < points.size() && at[seg - 1u] < metres + 60.0f; ++seg)
        {
            const Vec3f& a = points[seg - 1u];
            const float dx = points[seg].x - a.x, dz = points[seg].z - a.z, sq = dx * dx + dz * dz;
            float k = sq > 0.0f ? ((p.x - a.x) * dx + (p.z - a.z) * dz) / sq : 0.0f;
            k = std::min(1.0f, std::max(0.0f, k));
            const float ex = a.x + dx * k - p.x, ez = a.z + dz * k - p.z, d = ex * ex + ez * ez;
            if (d < bestSq)
            {
                bestSq = d;
                best = std::max(metres, at[seg - 1u] + (at[seg] - at[seg - 1u]) * k);
            }
        }
        return best;
    }
    // 4 m right of the way, which runs in the middle of the road: traffic comes towards the test on the other side.
    Vec3f Lane(float metres) const
    {
        float yaw = 0.0f;
        const Vec3f p = Position(std::min(Length(), metres), &yaw);
        return {p.x - 4.0f * std::cos(yaw), 0.0f, p.z + 4.0f * std::sin(yaw)};
    }
    // Speed that the bend at this place and those ahead allow at 4 m/s2 sideways and 6 m/s2 of braking.
    float SpeedLimit(float metres, float wanted) const
    {
        float limit = wanted;
        for (size_t i = std::max<size_t>(SegmentAt(metres), 2u) - 1u; i + 1u < points.size() && at[i] < metres + 150.0f; ++i)
        {
            const Vec3f &a = points[i - 1u], &b = points[i], &c = points[i + 1u];
            float turn = std::fabs(std::atan2(c.x - b.x, c.z - b.z) - std::atan2(b.x - a.x, b.z - a.z));
            turn = turn > 3.14159265f ? 6.2831853f - turn : turn;
            const float radius = 0.5f * (at[i + 1u] - at[i - 1u]) / std::max(turn, 1.0e-4f);
            limit = std::min(limit, std::sqrt(4.0f * radius + 12.0f * std::max(0.0f, at[i] - metres)));
        }
        return limit;
    }
};

// The time of a test drive. Off: every frame advances the game by 1/60 s, so two builds draw the same pictures. On (line
// "realtime 1" of a pose list): by the time that really passed, in steps of 1/60 s, as the player gets it.
struct DriveClock
{
    bool real = false;
    int highestRate = 0; // At most this many frames a second, to try slower ones on a fast machine; 0: no limit
    float dt = kFixedDt; // of this frame
    int steps = 1;

    void Start()
    {
        last_ = platform::GetProcessTimeMicros();
        behind_ = 0.0f;
    }
    void Next()
    {
        perf::InputRead(); // the steering of a test drive is worked out right after this
        if (!real)
            return;
        uint64_t now = platform::GetProcessTimeMicros();
        if (highestRate > 0 && now - last_ < 1000000u / static_cast<uint32_t>(highestRate))
        {
            platform::SleepMicros(static_cast<uint32_t>(1000000u / static_cast<uint32_t>(highestRate) - (now - last_)));
            now = platform::GetProcessTimeMicros();
        }
        dt = std::min(std::max(static_cast<float>(now - last_) * 1e-6f, 0.001f), 0.1f);
        last_ = now;
        behind_ = std::min(behind_ + dt, 4.0f * kFixedDt);
        for (steps = 0; behind_ >= kFixedDt && steps < 4; ++steps)
            behind_ -= kFixedDt;
    }

private:
    uint64_t last_ = 0u;
    float behind_ = 0.0f;
};

// What happens during a test drive. On the console a log line waits for the network, so there they are written after it.
class DriveNotes
{
public:
    explicit DriveNotes(bool later) : later_(later)
    {
        if (later)
            lines_.reserve(64u);
    }
    void Add(const char* format, ...) __attribute__((format(printf, 2, 3)))
    {
        char line[192];
        va_list args;
        va_start(args, format);
        std::vsnprintf(line, sizeof(line), format, args);
        va_end(args);
        if (later_)
            lines_.emplace_back(line);
        else
            LOG("%s", line);
    }
    void Write()
    {
        for (const std::string& line : lines_)
            LOG("%s", line.c_str());
        lines_.clear();
    }

private:
    bool later_;
    std::vector<std::string> lines_;
};

// A drive along the way points as in free ride: physics, contacts, traffic, particles, sound, weather, streaming. The steering
// is only for the test.
void DriveTour(Renderer* r, RendererZBase* rz, IngameSession& sess, const char* name, const RunPath& path, float speed, DriveClock clock)
{
    float yaw = 0.0f;
    const Vec3f start = path.Position(0.0f, &yaw);
    const VehicleModel* model = GetActivePlayerModel(sess);
    const auto place = [&](const Vec3f& p) {
        InitVehicleState(&sess.vehState, model, {p.x, sess.vehState.position.y, p.z}, yaw, &TerrainQueryCallback, &sess.terrain);
        InitChaseCamera(&sess.chaseCam, sess.vehState);
    };
    place(start);
    ResetVehicleEffects(&sess.effects);
    ResetVehicleSparks(&sess.sparks);
    postfx::ResetExposure();
    StartHubTraffic(sess);
    sess.hasActiveHubTraffic = true;

    RunRecorder recorder(name);
    DriveNotes notes(fuelgx_console_diag_active() != 0);
    float metres = 0.0f, farthestFromRoad = 0.0f;
    uint32_t stuck = 0u, putBack = 0u, backing = 0u;
    const uint32_t recoveriesBefore = sess.vehState.recovery.count;
    const uint32_t limit = static_cast<uint32_t>(6.0f * path.Length() / (speed * kFixedDt));
    uint32_t tick = 0u, steps = 0u;
    clock.Start();
    for (; steps < limit && metres < path.Length() - 5.0f; ++tick)
    {
        const uint64_t frameStart = platform::GetProcessTimeMicros();
        clock.Next();
        steps += static_cast<uint32_t>(clock.steps);
        recorder.Begin();
        RunRecorder::Work work;
        uint64_t t = frameStart;
        const auto lap = [&t]() {
            const uint64_t now = platform::GetProcessTimeMicros();
            const uint32_t us = static_cast<uint32_t>(now - t);
            t = now;
            return us;
        };

        StepWeatherDaylight(&sess.weatherState, clock.dt);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);
        work.fx += lap();

        const float mps = std::fabs(sess.vehState.speedMps);
        const Vec3f target = path.Lane(metres + std::max(7.0f, 0.45f * mps));
        const Vec3f beyond = path.Lane(metres + std::max(14.0f, 0.9f * mps));
        VehicleInput input = ComputeAutopilotInput(sess.vehState, target, beyond, 3.6f * path.SpeedLimit(metres, speed));
        if (backing > 0u)
        {
            backing -= std::min(backing, static_cast<uint32_t>(clock.steps));
            input.throttle = 0.0f;
            input.brake = 1.0f;
            input.steer = -input.steer;
        }
        const RetailSurfaceSource surfaces = SessionSurfaces(sess);
        const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
        for (int step = 0; step < clock.steps; ++step)
        {
            StepSessionVehicles(sess, input, computerVehicles, kFixedDt);
            work.sim += lap();
            StepSessionEffects(sess, surfaces, kFixedDt);
            StepSessionPilots(sess, kFixedDt);
            StepSessionCamera(sess);
            StepFallingWeather(sess, kFixedDt);
            work.fx += lap();
        }

        WorldStreamingTimes streaming;
        StepWorldStreaming(r, sess, tick, &streaming);
        lap();
        StepVehicleSounds(sess, clock.dt);
        StepMusic(sess, clock.dt);
        work.sound = lap();
        DrawIngameFrame(r, rz, sess, clock.dt, nullptr);

        metres = path.Advance(metres, sess.vehState.position);
        recorder.End(sess, tick, metres, streaming, work);

        const Vec3f road = path.Position(metres, &yaw);
        const float ex = road.x - sess.vehState.position.x, ez = road.z - sess.vehState.position.z;
        const float off = std::sqrt(ex * ex + ez * ez);
        farthestFromRoad = std::max(farthestFromRoad, off);
        const uint32_t stood = stuck;
        stuck = mps < 1.5f ? stuck + static_cast<uint32_t>(clock.steps) : 0u;
        // Standing for 1.5 s: 2 s backwards, turning the other way
        if (stood < 90u && stuck >= 90u && backing == 0u)
            backing = 120u;
        if (stuck > 240u || off > 60.0f)
        {
            notes.Add("REFVIEW TOUR %s put back at m=%.0f, %.0f m from the path\n", name, static_cast<double>(metres), static_cast<double>(off));
            place(road);
            stuck = 0u;
            ++putBack;
        }
        const uint64_t us = platform::GetProcessTimeMicros() - frameStart;
        if (us < 16667u)
            platform::SleepMicros(static_cast<uint32_t>(16667u - us));
    }
    recorder.Finish();
    notes.Write();
    LOG("REFVIEW TOUR %s %s: %.0f of %.0f m in %.1f s, mean %.0f km/h, farthest from the path %.1f m, put back %u, recoveries %u\n", name,
        metres >= path.Length() - 5.0f ? "done" : "NOT DONE", static_cast<double>(metres), static_cast<double>(path.Length()),
        static_cast<double>(steps) * static_cast<double>(kFixedDt),
        steps ? 3.6 * static_cast<double>(metres) / (static_cast<double>(steps) * static_cast<double>(kFixedDt)) : 0.0,
        static_cast<double>(farthestFromRoad), static_cast<unsigned>(putBack),
        static_cast<unsigned>(sess.vehState.recovery.count - recoveriesBefore));
    LogSounds(sess);
}

} // namespace

// What a player reads when something is missing (start_check.h). The system's own dialog: it needs no shader of ours.
void TellPlayer(StartNotice notice, const std::string& detail = std::string())
{
    ShowNotice(StartNoticeText(notice, SystemLanguageFile(), detail).c_str());
}

GameFolder LookAtGameFolder()
{
    static const std::string root = "ux0:data/fuel/";
    return CheckGameFolder([](const std::string& p) { return VitaFileExists((root + p).c_str()); },
                           [] {
                               std::vector<std::string> names;
                               const SceUID dir = sceIoDopen(root.c_str());
                               for (SceIoDirent e = {}; dir >= 0 && sceIoDread(dir, &e) > 0; e = SceIoDirent())
                                   if (SCE_S_ISDIR(e.d_stat.st_mode))
                                       names.push_back(e.d_name);
                               if (dir >= 0)
                                   sceIoDclose(dir);
                               return names;
                           });
}

// The first bytes of a file, "" when it cannot be read.
std::string ReadSmallFile(const char* path)
{
    char buf[256];
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return std::string();
    const int n = sceIoRead(fd, buf, sizeof(buf));
    sceIoClose(fd);
    return n > 0 ? std::string(buf, static_cast<size_t>(n)) : std::string();
}

void WriteSmallFile(const char* path, const std::string& text)
{
    const SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0)
    {
        LOG("FAIL %s cannot be written: 0x%08X\n", path, static_cast<unsigned>(fd));
        return;
    }
    sceIoWrite(fd, text.data(), text.size());
    sceIoClose(fd);
}

// What a passed shader check holds for: this program, the packs in its package and on the card, and the game's shader files.
std::string ShaderCheckKey()
{
    std::string key = shaders::SourceStamp() + "\n";
    const std::string card = shaders::CacheFolder();
    for (const std::string& path : {std::string("app0:eboot.bin"), std::string("app0:shaders/shadercache.pack"),
                                    std::string("app0:shaders/shadervariants.pack"), card + "shadercache.pack", card + "shadervariants.pack"})
    {
        SceIoStat st = {};
        if (sceIoGetstat(path.c_str(), &st) < 0)
            st = {};
        char line[48];
        snprintf(line, sizeof(line), "%llu %02u %02u%02u%02u\n", static_cast<unsigned long long>(st.st_size),
                 static_cast<unsigned>(st.st_mtime.day), static_cast<unsigned>(st.st_mtime.hour), static_cast<unsigned>(st.st_mtime.minute),
                 static_cast<unsigned>(st.st_mtime.second));
        key += line;
    }
    return key;
}

// Of a play script: how long the active race takes at a speed
static float PlayRaceSeconds(const IngameSession& sess, float kmh)
{
    return sess.aiRacePack.corridor.totalLengthMeters * static_cast<float>(std::max(1u, sess.activeCourse.lapCount)) * 3.6f / kmh;
}

int main(void)
{
    StartBootSteps();
    BootMark("to_main");
    LOG("start. FUEL Menu -> In-Game 3D World & Vehicle loop (Vita3K / PS Vita).\n");
    InitStaticFallbackResources();
    perf::Init();
    const bool refviews = VitaFileExists("ux0:data/fuelgx/refviews.txt");
    const bool isAutomatedRun = VitaFileExists("ux0:data/fuelgx/autotest.flag") ||
                                (fuelgx_console_diag_active() != 0 && !refviews);
    // A list that begins with "start" plays a normal start with the pad script of the lines after it ("start saved": from
    // refview_profile.sav instead of a new game; "start tutorials": with the pop-ups). "start views": the start with the title, then the reference commands below it.
    PadScript padScript;
    bool playStart = false, playSaved = false, playTutorials = false, startViews = false;
    if (refviews && !isAutomatedRun)
    {
        FILE* list = std::fopen("ux0:data/fuelgx/refviews.txt", "r");
        char line[64] = {}, word[16] = {}, more[16] = {};
        if (list && std::fgets(line, sizeof(line), list) && std::sscanf(line, " %15s %15s", word, more) >= 1)
        {
            startViews = std::strcmp(word, "start") == 0 && std::strcmp(more, "views") == 0;
            playStart = std::strcmp(word, "start") == 0 && !startViews, playSaved = std::strcmp(more, "saved") == 0;
            playTutorials = std::strcmp(more, "tutorials") == 0;
        }
        if (playStart)
            padScript.Start(list);
        else if (list)
            std::fclose(list);
    }
    {
        // Automated runs and reference views are Original, as the pictures of the PC they are compared with. A player's game
        // and a scripted normal start take the player's choice, once the profile is read. `set quality N` of perf.cfg wins over both.
        const bool original = isAutomatedRun || (refviews && !playStart);
        if (!tune::HasOverride("quality", tune::Layer::Config))
        {
            gPresetByOption = !original;
            tune::ApplyQualityPreset(original ? tune::kQualityOriginal : tune::PresetOfOption(false));
        }
        if (isAutomatedRun || refviews)
            AutoResScripted();
        LOG("quality preset=%d (0=Performance 1=Quality 2=Original)%s\n", gQualityPreset.get(), gPresetByOption ? ", by the option" : "");
    }
    // The title at once and the rest behind it. The checks load everything first.
    const bool fastStart = gFastStart.get() != 0 && !isAutomatedRun && (!refviews || playStart || startViews);

    // =========================================================================================================
    // STEP 1: LIBVITA_Common + GxmRenderer : RendererZBase (0x3200 B) + Cached Game Shaders
    // =========================================================================================================
    platform::Vfs vfs(platform::kDefaultVitaDataRoot);
    const bool saveDirOk = vfs.EnsureSaveDir(platform::kDefaultSaveSubdir);
    const bool ctrlOk = platform::InitController();
    const bool stubsOk = platform::stubs::InitAllMiddlewareStubs("FUEL_VITA");

    if (!isAutomatedRun)
        if (const GameFolder game = LookAtGameFolder(); !game.missing.empty())
        {
            LOG("FAIL the game is not in ux0:data/fuel: %s is missing, found in \"%s\"\n", game.missing.c_str(), game.tooDeep.c_str());
            TellPlayer(game.tooDeep.empty() ? StartNotice::NoGame : StartNotice::GameTooDeep,
                       game.tooDeep.empty() ? game.missing : game.tooDeep);
            sceKernelExitProcess(1);
            return 1;
        }

    // Without the compiler the game runs on the shader programs of the package or the card alone (docs/SHADERS.md, "Shipped packs").
    const bool compiler = shaders::CompilerAvailable();
    if (!compiler && !shaders::ShaderPacksUsable())
    {
        LOG("FAIL no usable shader pack and no libshacccg.suprx\n");
        TellPlayer(StartNotice::NoPrograms);
        sceKernelExitProcess(1);
        return 1;
    }

    // Other shader files of the game than the packs were made from. Finding out which programs are missing would take minutes
    // in the dark, so without the compiler the message comes at once. With it the start makes them, further below.
    const bool otherShaderFiles = !isAutomatedRun && !shaders::RequestIndexFits();
    if (otherShaderFiles && !compiler)
    {
        LOG("FAIL shader programs: none made for these game files\n");
        TellPlayer(StartNotice::OtherEdition);
        sceKernelExitProcess(1);
        return 1;
    }

    Renderer* r = CreateGxmRenderer();
    const bool rdrOk = (r != nullptr) && r->Initialize(kScreenW, kScreenH, 0, false);
    BootMark("display");
    if (!rdrOk || !saveDirOk || !ctrlOk || !stubsOk)
    {
        LOG("STEP 1 FAIL: rdr=%d saveDir=%d ctrl=%d stubs=%d\n",
            static_cast<int>(rdrOk), static_cast<int>(saveDirOk), static_cast<int>(ctrlOk), static_cast<int>(stubsOk));
        LOG("FAIL step 1 init\n");
        if (r)
        {
            r->Shutdown();
            delete r;
        }
        if (!compiler && saveDirOk && ctrlOk && stubsOk)
            TellPlayer(StartNotice::OtherEdition); // a built-in program of this version is not in the pack
        sceKernelExitProcess(1);
        return 1;
    }

    RendererZBase* rz = static_cast<RendererZBase*>(r);
    EngineBitmap* shadowTarget = r->GetShadowSliceTarget(0);
    EngineObject* shadowMat = r->Virtual48(0);
    r->Virtual77();
    r->Virtual102(0);

    const bool zbaseOk = (rz->ZState().width == kScreenW) && (rz->ZState().height == kScreenH) &&
                         (rz->ZState().lightingType == 2u) && (shadowTarget != nullptr) && (shadowMat != nullptr) &&
                         ((rz->ZState().engineFlags & kEngineFlagCaptureShot) != 0u);
    if (!zbaseOk)
    {
        LOG("STEP 1 FAIL: RendererZBase state/target-handle check failed\n");
        LOG("FAIL RendererZBase\n");
        r->Shutdown();
        delete r;
        sceKernelExitProcess(1);
        return 1;
    }

    BootMark("checks");
    // Other shader files and the compiler: all that the two presets can ask for is made here, once, with a picture that counts.
    // The note stays on the card until the end is reached, so a start after a stop goes on.
    const std::string buildNote = NotesPath("shaderbuild.txt");
    const bool makesPrograms = compiler && !isAutomatedRun && !refviews &&
                               (otherShaderFiles || ReadSmallFile(buildNote.c_str()) == shaders::SourceStamp());
    float buildProg = 0.0f;
    if (makesPrograms)
    {
        LOG("shader programs: none made for these game files, the console compiles them\n");
        WriteSmallFile(buildNote.c_str(), shaders::SourceStamp());
        const uint64_t t0 = platform::GetProcessTimeMicros();
        shaders::PrebuildStats made;
        const int32_t language = SystemLanguageFile();
        ShowWhile(
            0u,
            [&] {
                buildProg = r->BuildShaderPrograms(0xFFFFu);
                if (buildProg < 1.0f)
                    return;
                PrepareHeadlights();
                made = gameshader::PrebuildShaders(0u, nullptr, tune::kQualityBalanced, shaders::PrebuildMode::Missing);
                shaders::ReleaseCompiler();
            },
            [language, t0] {
                const shaders::WorkProgress w = shaders::WorkDone();
                const uint32_t seconds = static_cast<uint32_t>((platform::GetProcessTimeMicros() - t0) / 1000000u);
                return NoticeBar{StartWorkText(language, seconds, std::max(w.step, 1u), w.done, w.total),
                                 w.total ? w.done * 100u / w.total : 0u};
            });
        LOG("shader programs made: %u compiled of %u, %u there, %u failed, %u s\n", static_cast<unsigned>(made.compiled),
            static_cast<unsigned>(made.wanted), static_cast<unsigned>(made.present), static_cast<unsigned>(made.failed),
            static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000000u));
        if (made.complete)
            sceIoRemove(buildNote.c_str());
    }
    else
        buildProg = r->BuildShaderPrograms(0xFFFFu);
    BootMark("shaders");
    const shaders::BuildStats& shStats = shaders::Stats();
    if (buildProg < 1.0f || !shaders::BuildFinished() || !shStats.registered)
    {
        LOG("STEP 1 FAIL: game shader cache not ready (prog=%d/1000, registered=%d; run backend_shaders first)\n",
            static_cast<int>(buildProg * 1000.0f), static_cast<int>(shStats.registered));
        LOG("FAIL shaders\n");
        if (!compiler)
            TellPlayer(StartNotice::OtherEdition);
        sceKernelExitProcess(1);
        return 1;
    }
    // Every program the two presets can ask for is there: looked up once for this program, these packs and these game
    // files, then taken from the marker file.
    const std::string checkedKey = compiler ? std::string() : ShaderCheckKey();
    const std::string checkPath = NotesPath("shadercheck.txt");
    if (!compiler && checkedKey != ReadSmallFile(checkPath.c_str()))
    {
        PrepareHeadlights();
        const uint64_t t0 = platform::GetProcessTimeMicros();
        uint32_t missing = shStats.compileFailed;
        const int32_t language = SystemLanguageFile();
        ShowWhile(
            3000u, // about 2.2 s on the console: a text that is gone before it is read only unsettles
            [&] { missing += gameshader::PrebuildShaders(0u, nullptr, tune::kQualityBalanced, shaders::PrebuildMode::Check).missing; },
            [language] {
                const shaders::WorkProgress w = shaders::WorkDone();
                return NoticeBar{StartNoticeText(StartNotice::ChecksPrograms, language), w.step == 2u && w.total ? w.done * 100u / w.total : 0u};
            });
        LOG("shader check: %u programs missing, %u ms\n", static_cast<unsigned>(missing),
            static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u));
        if (missing)
        {
            LOG("FAIL shader pack does not belong to this program\n");
            // The renderer stays until the program ends: the message with the bar may still be on its display buffer, and the
            // emulator ends when that is freed.
            TellPlayer(StartNotice::OtherEdition);
            sceKernelExitProcess(1);
            return 1;
        }
        WriteSmallFile(checkPath.c_str(), checkedKey);
        BootMark("shader_check");
    }
    SetQueueCallbacks({&DrawQueuedChecked, nullptr, nullptr});
    LOG("STEP 1 PASS: RendererZBase (0x3200 B) + LIBVITA_Common + %u game shader programs ready\n",
        static_cast<unsigned>(shaders::ProgramCount()));
    if (VitaFileExists("ux0:data/fuelgx/prebuild_shaders.flag"))
    {
        // tools/prebuild_shaders.sh: make the program cache and end. A part per launch, the compiler's memory grows.
        PrepareHeadlights(); // its two programs are not game shaders: this compiles them into the same cache
        const bool complete = gameshader::PrebuildShaders(1500u, "ux0:data/fuelgx/shadervariants.txt").complete;
        if (complete) // what a player's console asks for: Performance and Quality (tools/make_release_shaders.py)
            gameshader::PrebuildShaders(0u, "ux0:data/fuelgx/shadervariants_release.txt", tune::kQualityBalanced,
                                        shaders::PrebuildMode::Check);
        LOG("PREBUILD %s\n", complete ? "DONE" : "PART");
        sceKernelExitProcess(0);
        return 0;
    }

    // =========================================================================================================
    // STEP 2: Console_Z .tsc Boot + Retail Menu / Vehicle / In-Game World .DPC Loading
    // =========================================================================================================
    console::Console con(&vfs);
    const auto runConsole = [&] {
        con.InitializeDefaults();
        // 56,000 lines whose commands do nothing in the console; LoadVehicleSpecDatabaseFromVfs reads them.
        con.SkipScript("Param/VehiclesParam.tsc");
        if (vfs.FileExists("User.tsc"))
            con.ExecuteCommand("BSource User.tsc");
        con.ExecuteCommand("PlayMovie VIDEOS\\720P\\Intro.bik");
        BootMark("console");
    };
    if (!fastStart)
        runConsole();

    // Allocate IngameSession (~260 KiB) on the 160 MiB user heap rather than the 256 KiB PS Vita default stack!
    IngameSession* sessHeap = new IngameSession();
    IngameSession& sess = *sessHeap;
    sess.tutorialsInScript = playTutorials;
    sess.dayClockFrom = isAutomatedRun || (refviews && !playStart) ? 0 : playStart ? 2 : 1;

    // 2a. 2D UI & Fonts_Z (LMENU.DPC, FONTES.DPC, LWYOMING.DPC).
    const dpc::Archive* arcLmenu = nullptr;
    const dpc::Archive* arcFontes = nullptr;
    const dpc::Archive* arcLwyoming = nullptr;
    if (VitaFileExists("ux0:data/fuel/DATAS/LMENU.DPC"))
        sess.uiReg.LoadArchiveFromFile("ux0:data/fuel/DATAS/LMENU.DPC", &arcLmenu, nullptr);
    if (VitaFileExists("ux0:data/fuel/DATAS/FONTES.DPC"))
        sess.uiReg.LoadArchiveFromFile("ux0:data/fuel/DATAS/FONTES.DPC", &arcFontes, nullptr);
    if (VitaFileExists("ux0:data/fuel/DATAS/LWYOMING.DPC"))
        sess.uiReg.LoadArchiveFromFile("ux0:data/fuel/DATAS/LWYOMING.DPC", &arcLwyoming, nullptr);

    if (arcLmenu && arcLmenu->materialObjCount > 0u && arcLmenu->materialObjs[0]->entryCount > 0u &&
        arcLmenu->materialObjs[0]->entries[0].count > 0u)
    {
        sess.matMenuCard = sess.uiReg.ResolveMaterialFromHandle(arcLmenu->materialObjs[0]->entries[0].matHandles[0]);
    }
    if (arcLwyoming && arcLwyoming->materialObjCount > 0u && arcLwyoming->materialObjs[0]->entryCount > 0u &&
        arcLwyoming->materialObjs[0]->entries[0].count > 0u)
    {
        sess.matSplash = sess.uiReg.ResolveMaterialFromHandle(arcLwyoming->materialObjs[0]->entries[0].matHandles[0]);
    }
    if (arcFontes && arcFontes->fontCount > 0u)
    {
        sess.fontLarge = arcFontes->fonts[0];
        sess.fontSmall = arcFontes->fonts[arcFontes->fontCount - 1u];
    }

    BootMark("ui_archives");
    dpc::ResourceRegistry::SetActive(&sess.uiReg);
    g_prevUiFallbackResolver = &dpc::ResourceRegistry::ResolveActiveHandle;
    InstallChaseCameraHandleResolver(&UiAndWhiteBitmapResolver);
    SetDefaultBitmap(DefaultRadiosityBitmap());
    SetDefaultMaterial(SolidUiMaterial());

    // 2a-e4b / e9. Load retail trtext/tt01.pc localization + VehiclesDef.tsc TT names, and index cross-archive
    //              DATAS/SHARED.DPC, WORLD/GLOBAL.DPC, & WORLD/USA1.DPC for external UI/vehicle/terrain textures.
    // The language: the console's, else English, else what was copied. Runs that are compared stay with tt01.
    for (uint32_t i = 0u; i < kLanguageCount; ++i)
        if (VitaFileExists(TrTextPath("ux0:data/fuel", kLanguages[i].file).c_str()))
            sess.languagesThere |= 1u << i;
    if (refviews)
        sess.languagePath = "ux0:data/fuel/saves/refview_language.cfg";
    sess.announceTrophies = !isAutomatedRun && (!refviews || playStart);
    if (sess.announceTrophies)
    {
        if (!refviews || playSaved)
            sess.languageChoice = LoadLanguageChoice(sess.languagePath.c_str());
        sess.languageRead = ChooseLanguage(sess.languageChoice, SystemLanguageFile(), sess.languagesThere);
    }
    const std::string textPath = TrTextPath("ux0:data/fuel", sess.languageRead);
    LOG("TEXT: tt%02d (choice %d, there %02x)\n", static_cast<int>(sess.languageRead), static_cast<int>(sess.languageChoice),
        static_cast<unsigned>(sess.languagesThere));
    sess.gameMenu.SetTextFile(textPath);
    SetPortLanguage(sess.languageRead);
    if (VitaFileExists(textPath.c_str()))
        LoadTrTextCatalogFromFile(textPath.c_str(), &sess.trText);
    if (VitaFileExists("ux0:data/fuel/GameTsc/Story/VehiclesDef.tsc"))
        ParseVehicleDefTtIdsFromFile("ux0:data/fuel/GameTsc/Story/VehiclesDef.tsc", &sess.trText);

    // Each startup part that reads an archive: its time and what it took from the card, for one log line. The rest of
    // the time is CPU.
    BootMark("text");

    // The title and then, by itself, the menu, from here on in a thread of its own (StartScreen::Run). This thread loads on and says how
    // far it is; what the player chooses meanwhile waits in `chosen` for the world.
    std::atomic<bool> menuReady{false}, garageReady{false};
    std::atomic<int32_t> wantedEvent{-1}; // whose place is loaded
    bool titleShown = false, leaving = false; // of that thread until it has ended
    float titleLight = 1.0f; // the title goes when the menu is ready
    platform::PadState startPad;
    FirstStart firstStart;
    float startSeconds = 0.0f;
    MenuEvent chosen;
    const bool scriptedFilms = refviews;
    sess.tutorials.enabled = !padScript.active() || sess.tutorialsInScript;
    if (FilmsPlay(gFilms.get(), isAutomatedRun, scriptedFilms) && fastStart)
        sess.playFilm = [r, rz, &sess, scriptedFilms](const std::string& name, bool withSoundOnly) {
            return PlayFilm(r, rz, sess, name, withSoundOnly, scriptedFilms);
        };
    if (!isAutomatedRun && (!refviews || playStart || startViews) &&
        !sess.startScreen.Load(r, "ux0:data/fuel/WORLD/MENU.DPC", sess.fontSmall, sess.fontLarge, SolidUiMaterial(),
                               sess.matSplash ? sess.matSplash->asEngineMaterial() : nullptr, &sess.trText))
        LOG("START: no title picture\n");
    if (sess.startScreen.loaded())
        sess.loadingPicture = [r, rz, &sess](float dt) {
            sess.loadingSec += dt;
            DrawFlatFrame(r, rz, dt, [&] {
                if (sess.loadingSec >= kLoadingPictureAfter)
                {
                    if (sess.jumpPictureUs == 0u)
                        sess.jumpPictureUs = platform::GetProcessTimeMicros();
                    DrawJumpScreen(sess);
                }
            });
        };
    const auto startMenuStep = [&](const platform::PadState& pad, bool waits) {
        // The pop-ups of the pages as in the running game; one still open when the world comes stays open there
        platform::PadState own = pad;
        if (!waits && sess.tutorialStart.kind == MenuEventKind::None)
            sess.tutorials.OnMenu(sess.gameMenu.screens(), sess.profileSave.tutorialsSeen);
        uint32_t seen = sess.profileSave.tutorialsSeen;
        bool finished = false;
        sess.tutorials.Step(&own, !waits, &seen, &finished);
        if (finished)
        {
            PlayMenuCue(sess, MenuSoundCue::Start);
            sess.profileSave.tutorialsSeen = seen;
            SaveProfile(sess);
        }
        MenuEvent read;
        if (!sess.tutorials.open())
            read = std::exchange(sess.tutorialStart, MenuEvent());
        // A page whose data is not there yet can only be left
        if (waits)
        {
            constexpr uint32_t kLeave = platform::kPadL1 | platform::kPadR1 | platform::kPadBack;
            own.held &= kLeave, own.pressed &= kLeave, own.released &= kLeave;
            own.lx = own.ly = 0.0f;
        }
        MenuEvent ev = sess.gameMenu.Step(own, kFixedDt);
        PlayMenuCue(sess, ev.sound);
        if (read.kind != MenuEventKind::None)
            ev = read;
        int32_t event = -1;
        switch (ev.kind)
        {
        case MenuEventKind::Close:
            event = static_cast<int32_t>(sess.activeEventIdx);
            break;
        case MenuEventKind::StartCareer:
        case MenuEventKind::StartChallenge:
            if (RaceWaitsForTutorials(sess, ev))
                return;
            event = ev.value;
            break;
        case MenuEventKind::GoToCamp:
            event = CampEventOfHub(sess, static_cast<uint32_t>(ev.value));
            break;
        case MenuEventKind::FlyToHeliport: // the flight itself begins in the main loop
            event = CampEventOfHub(sess, static_cast<uint32_t>(ev.zone));
            break;
        default:
            HandleProfileEvent(r, sess, ev);
            return;
        }
        if (event < 0)
            return;
        chosen = ev;
        wantedEvent = event;
        ScreenMark("chosen");
    };
    const auto leave = [] {
        LOG("START: left while loading\n");
        FinishProfileSave();
        sceGxmDisplayQueueFinish();
        sceKernelExitProcess(0);
    };
    // START + SELECT leaves a test run (a play or reference list, or the console's test flag), not a player's game.
    const bool testRun = isAutomatedRun || refviews || fuelgx_console_diag_active() != 0;
    QuitPair quitPair;
    const auto startPicture = [&](float dt) {
        platform::PollPadState(&startPad);
        platform::PadState pad = startPad;
        if (padScript.active())
        {
            const std::string line = padScript.line();
            if (padScript.Next(&pad) == PadScript::Step::Snap)
                HoldForSnap(&padScript);
            if (padScript.newLine())
                LOG("PLAY '%s' -> loading, title=%d menu=%d tab=%d view=%d chosen=%d garage=%d\n", line.c_str(), menuReady ? 0 : 1,
                    sess.gameMenu.isOpen() ? 1 : 0, static_cast<int>(sess.gameMenu.screens().tab()),
                    static_cast<int>(sess.gameMenu.screens().screen()), static_cast<int>(chosen.kind), garageReady ? 1 : 0);
        }
        if (!testRun)
            pad = quitPair.Without(pad);
        leaving = leaving || (testRun && QuitPair::Held(pad));
        if (leaving && !ProfileSaveWaits()) // a save that was asked for is written first, see garageLoaded
            leave();
        pad = firstStart.Without(pad, sess.gameMenu.isOpen());
        startSeconds += dt;
        const bool ready = menuReady; // the whole picture long
        bool waits = false;
        // Not while the title goes: a button held then, as from skipping the intro, does nothing until it is let go (GameMenu::Keys)
        if (sess.gameMenu.isOpen() && titleLight <= 0.0f && chosen.kind == MenuEventKind::None && !leaving)
        {
            const auto pageWaits = [&] {
                const MenuScreens& menu = sess.gameMenu.screens();
                const bool garage = menu.tab() == MenuTab::Garage || menu.showsVehicle() || menu.showsDriver();
                // Points of the race editor lie on the roads of the world
                return (garage && !garageReady) || menu.tab() == MenuTab::Editor;
            };
            startMenuStep(pad, pageWaits());
            waits = pageWaits();
        }
        if (ready && titleShown)
            titleLight -= dt / kTitleFade;
        if (ready && !sess.gameMenu.isOpen())
        {
            SaveProfile(sess); // keeps the counters of the profile pages; it waits until garageLoaded
            sess.menuState.screen = MenuScreen::TopMenu;
            sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
            ScreenMark("menu");
        }
        if (ready)
            StepMusic(sess, dt);
        DrawFlatFrame(r, rz, dt, [&] {
            if (!ready)
                sess.startScreen.DrawTitle(startSeconds, 1.0f);
            else if (!sess.gameMenu.isOpen() || chosen.kind != MenuEventKind::None || leaving || waits)
                sess.startScreen.DrawLoading(startSeconds);
            else
            {
                sess.startScreen.DrawBackdrop(1.0f);
                const MenuStage::Context c = MenuStageContext(r, sess, {0.0f, 0.0f, 0.0f});
                if (garageReady)
                    sess.gameMenu.StepStage(c, dt);
                sess.gameMenu.Draw(c);
                DrawTutorial(r, sess);
            }
            if (ready && titleLight > 0.0f)
                sess.startScreen.DrawTitle(startSeconds, titleLight);
        });
        if (!titleShown)
            ScreenMark("title");
        titleShown = true;
    };
    const auto menuLoaded = [&] {
        sess.activeEventIdx = StartCampEvent(sess);
        sess.menuState.selectedEventIdx = sess.activeEventIdx;
        if (sess.activeEventIdx < sess.playableEvents.size()) // as ActivatePlayableEvent does when it gets there
        {
            // Before the world is there, or the camp menu has no challenges in a new game until then
            const uint32_t hub = FindHubIndexByNameOrCrc(sess.careerCatalog, sess.playableEvents[sess.activeEventIdx].hubName);
            // It would stutter while the world loads, and nobody waits for it: it plays when the player gets there
            OweZoneFilm(sess, hub, !sess.profileLoadedOnBoot);
            VisitCamp(sess.careerCatalog, hub, &sess.profileSave);
            sess.profileSave.selectedEventIdx = sess.activeEventIdx;
        }
        wantedEvent = static_cast<int32_t>(sess.activeEventIdx);
        const load_turn::Hold turn("menu ready");
        menuReady = true;
        ScreenMark("menu_ready");
    };
    // Profile, career and garage are complete: from here on saving writes, and first what was asked for before.
    const auto garageLoaded = [&] {
        const load_turn::Hold turn("garage ready");
        garageReady = true;
        ScreenMark("garage_ready");
        HoldProfileSaves(false);
        if (ProfileSaveWaits())
            SaveProfile(sess);
    };
    if (fastStart)
    {
        BootMark("title_data");
        sess.starting = true;
        HoldProfileSaves(true); // a half loaded profile never reaches the file
        if (sess.playFilm) // before the loading: with it the film would stutter, and here nearly all memory is free
        {
            auto saved = std::make_unique<PlayerProfileSave>(); // for the volume alone; the profile is read later
            if (LoadPlayerProfileFromFile((vfs.GetSaveDir(platform::kDefaultSaveSubdir) + "/profile.sav").c_str(), saved.get()))
                sess.menuState.options.musicVolumePct = saved->options.musicVolumePct;
            saved.reset();
            if (gFilmSpeed.get() > 0)
                MeasureFilms();
            sess.playFilm(kIntroFilm, false);
            if (gFilms.get() == static_cast<int>(FilmMode::All))
                PlayAllFilms(sess);
            BootMark("intro_film");
        }
        if (sess.startScreen.loaded())
            sess.startScreen.Run(startPicture);
        runConsole();
    }
    // The world is there: the main thread shows the pictures again.
    uint64_t startEnded = 0u;
    const auto endStart = [&] {
        HoldProfileSaves(false);
        const bool running = sess.startScreen.running();
        sess.startScreen.Stop();
        sess.starting = false;
        if (!running)
            return;
        if (leaving) // asked for in the last picture
            leave();
        startEnded = platform::GetProcessTimeMicros();
        ScreenMark("world");
        LogGpuMemory("world");
        BootMark("start_screen_ends");
    };
    struct StartupPart
    {
        uint64_t us = 0u;
        uint32_t readUs = 0u, reads = 0u, kib = 0u;
        void Begin() { Count(~0u); us -= platform::GetProcessTimeMicros(); }
        void End() { us += platform::GetProcessTimeMicros(); Count(1u); }
        void Count(uint32_t sign) // ~0u subtracts: the differences of the meter's counters
        {
            const uint32_t s = sign == 1u ? 1u : ~0u;
            readUs += s * io_meter::micros.load(), reads += s * io_meter::reads.load(), kib += s * io_meter::kib.load();
        }
    };
    StartupPart shared, courses, streamer, pilot, terrain, plants_, vegetation, props, ground, wrecks;
    shared.Begin();
    if (VitaFileExists("ux0:data/fuel/DATAS/SHARED.DPC"))
    {
        sess.sharedCatalog.AddArchive("ux0:data/fuel/DATAS/SHARED.DPC");
        LoadSharedEnvCubemap(sess.sharedCatalog, &sess.sharedEnvCube, r);
    }
    if (VitaFileExists("ux0:data/fuel/WORLD/GLOBAL.DPC"))
        sess.sharedCatalog.AddArchive("ux0:data/fuel/WORLD/GLOBAL.DPC");
    shared.End();
    BootMark("shared");
    const bool hasUsa1Dpc = VitaFileExists("ux0:data/fuel/WORLD/USA1.DPC");

    // Pre-open USA1.DPC mission courses, 19 START1 camp spawns, & sector streamer FIRST while heap usage is < 15 MiB
    // so their temporary 45 MiB Block[4] scan buffers never overlap with retained continental terrain/road or vehicles!
    Vec3f cr1ProbeFocus = {-53541.7f, 1200.8f, -28881.6f};
    // The parts of the start. In which order they run is said below, after the last one.
    bool vehBankOpen = false, vehOk = false, musicOpen = false, terrainLoaded = false;
    DpcScene ingameGeom;
    bool geomLoaded = false;

    const auto loadCourses = [&] {
        if (hasUsa1Dpc)
        {
            courses.Begin();
            LoadUsa1Courses(sess);
            courses.End();
            BootMark("courses");
            for (size_t ci = 0; ci < sess.usa1Courses.size(); ++ci)
            {
                if (!sess.usa1Courses[ci].checkpoints.empty())
                {
                    cr1ProbeFocus = sess.usa1Courses[ci].startPos;
                    break;
                }
            }
        }
    };
    const auto openStreamer = [&] {
        if (!hasUsa1Dpc)
            return;
        Usa1StreamBudget usa1Budget;
        usa1Budget.maxResidentMeshBytes = 8u * 1024u * 1024u;
        usa1Budget.maxResidentBitmapBytes = 6u * 1024u * 1024u; // the first camp needs 4.4 MiB, 2 MiB of it for the generated props
        usa1Budget.maxSubArchiveBitmapBytes = 10u * 1024u * 1024u; // 100% slot-0 diffuse backfill for USA1 hubs!
        usa1Budget.maxMeshesPerUpdate = 48u;
        usa1Budget.maxBitmapsPerUpdate = 48u;
        usa1Budget.maxArchivesPerUpdate = 1u;
        sess.usa1Streamer.SetMovedObjects(&sess.looseObjects.moved());
        sess.usa1Streamer.SetFallenScenery(&sess.fallingScenery.fallen(), &sess.fallingScenery.effects());
        streamer.Begin();
        if (sess.usa1Streamer.Open("ux0:data/fuel/WORLD/USA1.DPC", "ux0:data/fuel/WORLD",
                                   sess.sharedCatalog.providerCount() > 0u ? &sess.sharedCatalog : nullptr,
                                   &usa1Budget))
        {
            sess.usa1Streamer.BindRenderer(r);
            for (uint32_t i = 0u; i < kRaceSignCount; ++i)
                sess.raceSignModels.lod[i] = sess.usa1Streamer.FindLodByName(RaceSignName(static_cast<RaceSign>(i)));
            sess.chaseHelicopterLod = sess.usa1Streamer.FindLodByName(kChaseHelicopterName);
            sess.vistaSignLod = sess.usa1Streamer.FindLodByName(kVistaSignName);
            for (uint32_t i = 0u; i < tornado::kWreckageModels; ++i)
                sess.wreckageLods[i] = sess.usa1Streamer.FindLodByName(tornado::kWreckageModel[i].name);
            sess.raceSigns.reserve(512u);
            sess.usa1Streamer.SetAddedObjects(&sess.raceSigns);
        }
        streamer.End();
        BootMark("streamer");
    };
    // 2b. Retail 3D Main Menu fallback scene (WORLD/MENU.DPC, needed only when outdoor USA1/CHALGE1 terrain is absent).
    const auto loadMenuWorld = [&] {
        if (hasUsa1Dpc || !VitaFileExists("ux0:data/fuel/WORLD/MENU.DPC"))
            return;
        DpcScene menuGeom;
        if (LoadWorldSceneFromFile("ux0:data/fuel/WORLD/MENU.DPC", &sess.menuWorldScene) &&
            LoadDpcSceneFromFile("ux0:data/fuel/WORLD/MENU.DPC", &menuGeom))
        {
            if (sess.sharedCatalog.providerCount() > 0u)
                sess.sharedCatalog.BackfillMissingSceneBitmaps(&menuGeom, 32u, 4u * 1024u * 1024u);
            if (UploadSceneToGxm(r, menuGeom, &sess.menuWorldGpu, kHandleBaseMenuWorld, true) &&
                BuildGxmWorldRenderPack(r, sess.menuWorldScene, menuGeom, &sess.menuWorldGpu, &sess.menuWorldPack))
            {
                RegisterChaseCameraSceneHandles(&sess.menuWorldGpu);
                sess.hasMenuWorld = true;
            }
        }
    };
    // 2c. Stage E8a Multi-Category Retail Playable Vehicle Bank (BIKE/QUAD/BUGGY/TRUCK/MUSCLE/SUV + VEH.DPC)
    //     and DATAS/PILOT.DPC articulated IT_Pilot (0x009C4854 / 0x009B00CC) rider/driver outfits.
    const auto openVehicles = [&] {
        LoadVehicleSpecDatabaseFromVfs(&vfs, &sess.vehSpecDb);
        BootMark("veh_table");
        vehBankOpen = sess.categoryVehBank.OpenFromGameRoot(
                "ux0:data/fuel",
                sess.vehSpecDb.entries.empty() ? nullptr : &sess.vehSpecDb,
                sess.sharedCatalog.providerCount() > 0u ? &sess.sharedCatalog : nullptr) &&
            sess.categoryVehBank.openCategoryCount() > 0u;
        if (!vehBankOpen)
            return;
        sess.categoryVehBank.OpenBonusAndTrafficArchives(
            "ux0:data/fuel",
            sess.vehSpecDb.entries.empty() ? nullptr : &sess.vehSpecDb,
            sess.sharedCatalog.providerCount() > 0u ? &sess.sharedCatalog : nullptr);
        sess.categoryVehBank.AttachVehicleShapes(&sess.vehSpecDb);
        sess.liveryWreck.Open(&sess.categoryVehBank);
        BootMark("veh_open");
        sess.bonusVehiclesIndexed = sess.categoryVehBank.bonusVehicleCount();
        sess.totalPlayableVehicles = sess.categoryVehBank.playableVehicleCount();

        // Locate retail starter buggy ("MESH_ID_BUGGY_OFF_3") plus Bike / Quad / Buggy showcase vehicles
        // across the unified 78-vehicle playable catalog.
        sess.starterBuggyPlayableIdx =
            sess.categoryVehBank.FindPlayableVehicleByMeshCrc(ConstZounaNameId(kStarterVehicleMeshId));
        for (uint32_t gi = 0u; gi < sess.totalPlayableVehicles; ++gi)
        {
            PlayableVehicleDescriptor pvd;
            if (!sess.categoryVehBank.GetPlayableVehicleDescriptor(gi, &pvd) || pvd.isBonus)
                continue;
            if (pvd.category == VehicleArchiveCategory::Bike && sess.heroBikePlayableIdx < 0)
                sess.heroBikePlayableIdx = static_cast<int32_t>(gi);
            else if (pvd.category == VehicleArchiveCategory::Quad && sess.showcaseQuadPlayableIdx < 0)
                sess.showcaseQuadPlayableIdx = static_cast<int32_t>(gi);
            else if (pvd.category == VehicleArchiveCategory::Buggy && sess.showcaseBuggyPlayableIdx < 0)
                sess.showcaseBuggyPlayableIdx = static_cast<int32_t>(gi);
        }
        sess.heroBikeVehicleIdx = sess.heroBikePlayableIdx;
        if (sess.starterBuggyPlayableIdx < 0)
            sess.starterBuggyPlayableIdx = (sess.showcaseBuggyPlayableIdx >= 0) ? sess.showcaseBuggyPlayableIdx : 0;
    };
    const auto loadVehicles = [&] {
        if (vehBankOpen)
        {
            // Opponents and traffic at LOD3 in sess.vehGpu; the player's vehicle is streamed at LOD1 into sess.playerVehSlot
            if (LoadComputerVehicles(r, sess, {}))
            {
                BootMark("veh_computer");
                sess.vehArchiveName = "STREAM_78VEH_LOD1";
                sess.lod1ShowcaseActive = true;
                sess.matchedVehSpecs = sess.categoryVehBank.matchedSpecVehicleCount();

                // A fast start knows the player's own vehicle by now, the other order takes the starter first
                const uint32_t initGlobalVeh = fastStart ? sess.selectedVehicle : isAutomatedRun
                    ? static_cast<uint32_t>((sess.heroBikePlayableIdx >= 0) ? sess.heroBikePlayableIdx : 0)
                    : static_cast<uint32_t>(sess.starterBuggyPlayableIdx);
                if (sess.totalPlayableVehicles > 0u &&
                    (sess.playerVehSlot.coarseShadow = true) &&
                    ActivatePlayerVehicleOnGxm(r, sess.categoryVehBank, initGlobalVeh, &sess.playerVehSlot,
                                               sess.sharedEnvCube.loaded ? &sess.sharedEnvCube : nullptr,
                                               fastStart && initGlobalVeh < 128u ? sess.profileSave.vehicleLivery[initGlobalVeh] : 0u))
                {
                    sess.usePlayerVehSlot = true;
                    sess.selectedVehicle = initGlobalVeh;
                    sess.menuState.selectedVehicleIdx = initGlobalVeh;
                }
                else
                {
                    sess.usePlayerVehSlot = false;
                    const int32_t bikeIdx = sess.categoryShowcaseStats.categoryCatalogIndices[static_cast<uint32_t>(VehicleArchiveCategory::Bike)];
                    sess.selectedVehicle = static_cast<uint32_t>((bikeIdx >= 0) ? bikeIdx : 0);
                    sess.menuState.selectedVehicleIdx = sess.selectedVehicle;
                }

                vehOk = true;
            }
        }

        if (!vehOk)
        {
            const char* const kVehPaths[] = {
                "ux0:data/fuel/DATAS/VEH.DPC",
                "ux0:data/fuel/DATAS/P_MOTO.DPC",
            };
            const char* const kVehLabels[] = {"VEH.DPC", "P_MOTO.DPC"};
            for (size_t i = 0; i < 2u; ++i)
            {
                if (!VitaFileExists(kVehPaths[i]))
                    continue;
                if (LoadDpcSceneFromFile(kVehPaths[i], &sess.vehScene) &&
                    BuildVehicleCatalog(sess.vehScene, &sess.vehCatalog) &&
                    !sess.vehCatalog.vehicles.empty())
                {
                    if (sess.sharedCatalog.providerCount() > 0u)
                        sess.sharedCatalog.BackfillMissingSceneBitmaps(&sess.vehScene, 32u, 4u * 1024u * 1024u);
                    if (UploadSceneToGxm(r, sess.vehScene, &sess.vehGpu, kHandleBaseVehicles))
                    {
                        if (sess.sharedEnvCube.loaded)
                        {
                            sess.envCubePatchedMats += PatchSceneMaterialsWithEnvCubemap(
                                sess.vehScene, &sess.vehGpu, sess.sharedEnvCube, false);
                        }
                        RegisterChaseCameraSceneHandles(&sess.vehGpu);
                        sess.vehArchiveName = kVehLabels[i];
                        if (!sess.vehSpecDb.entries.empty())
                        {
                            sess.matchedVehSpecs = MatchVehicleCatalogToSpecs(
                                sess.vehScene, sess.vehCatalog, sess.vehSpecDb, &sess.vehSpecIndices);
                        }
                        sess.vehScene.bitmaps.clear();
                        FitToSize(sess.vehScene.bitmaps);
                        sess.vehScene.meshes.clear();
                        FitToSize(sess.vehScene.meshes);
                        vehOk = true;
                        break;
                    }
                }
            }
        }

        BootMark("veh_player");
    };
    const auto loadPilots = [&] {
        // Stream LOD0 (player) and LOD2 (AI) 3-part modular IT_PILOT_SKIN rider/driver outfits from DATAS/PILOT.DPC.
        pilot.Begin();
        if (VitaFileExists("ux0:data/fuel/DATAS/PILOT.DPC") &&
            sess.pilotStreamer.Open("ux0:data/fuel/DATAS/PILOT.DPC",
                                    sess.sharedCatalog.providerCount() > 0u ? &sess.sharedCatalog : nullptr))
        {
            if (fastStart)
                ReuploadPlayerPilotOutfit(r, sess); // the player's own at once
            PilotOutfitDescriptor playerPilotDesc; // The outfit of a new game: legs 1, chest 1, head 1
            playerPilotDesc.lodTier = PlayerDriverLevel();
            if (!fastStart && sess.pilotStreamer.StreamOutfit(playerPilotDesc, &sess.pilotOutfitPlayer, 512u) &&
                UploadPilotOutfitToGxm(r, &sess.pilotOutfitPlayer, kHandleBasePilotPlayer))
            {
                if (sess.sharedEnvCube.loaded)
                {
                    sess.envCubePatchedMats += PatchSceneMaterialsWithEnvCubemap(
                        sess.pilotOutfitPlayer.scene, &sess.pilotOutfitPlayer.gpuScene, sess.sharedEnvCube, false);
                }
                sess.pilotOutfitPlayer.scene.bitmaps.clear();
                FitToSize(sess.pilotOutfitPlayer.scene.bitmaps);
                sess.pilotOutfitPlayer.scene.meshes.clear();
                FitToSize(sess.pilotOutfitPlayer.scene.meshes);
            }
            PilotOutfitDescriptor aiPilotDesc;
            aiPilotDesc.legsVariant   = 1u;
            aiPilotDesc.torsoVariant  = 2u;
            aiPilotDesc.helmetVariant = 3u;
            aiPilotDesc.lodTier       = PilotLodTier::LowLod2;
            if (sess.pilotStreamer.StreamOutfit(aiPilotDesc, &sess.pilotOutfitAi, 256u) &&
                UploadPilotOutfitToGxm(r, &sess.pilotOutfitAi, kHandleBasePilotAi))
            {
                if (sess.sharedEnvCube.loaded)
                {
                    sess.envCubePatchedMats += PatchSceneMaterialsWithEnvCubemap(
                        sess.pilotOutfitAi.scene, &sess.pilotOutfitAi.gpuScene, sess.sharedEnvCube, false);
                }
                sess.pilotOutfitAi.scene.bitmaps.clear();
                FitToSize(sess.pilotOutfitAi.scene.bitmaps);
                sess.pilotOutfitAi.scene.meshes.clear();
                FitToSize(sess.pilotOutfitAi.scene.meshes);
            }
        }
        pilot.End();
        BootMark("pilot");
    };
    const auto loadTerrain = [&] {
        // 2d. Retail 3D In-Game World, Terrain & Road Network (WORLD/CHALGE1.DPC preferred).
        struct WorldCandidate
        {
            const char* path;
            const char* name;
        };
        const WorldCandidate kWorldCandidates[] = {
            {"ux0:data/fuel/WORLD/CHALGE1.DPC", "CHALGE1"},
            {"ux0:data/fuel/WORLD/USA1_HUB_SALTLAKE_37923066.DPC", "SALTLAKE"},
            {"ux0:data/fuel/WORLD/USA1_CR1_57AD4EF1.DPC", "USA1_CR1"},
            {"ux0:data/fuel/WORLD/MENU.DPC", "MENU_WORLD"},
        };

        const char* loadedWorldPath = nullptr;
        if (!hasUsa1Dpc)
        {
            for (const WorldCandidate& wc : kWorldCandidates)
            {
                if (!VitaFileExists(wc.path))
                    continue;
                if (LoadWorldSceneFromFile(wc.path, &sess.ingameWorldScene) &&
                    LoadDpcSceneFromFile(wc.path, &ingameGeom))
                {
                    if (sess.sharedCatalog.providerCount() > 0u)
                        sess.sharedCatalog.BackfillMissingSceneBitmaps(&ingameGeom, 48u, 6u * 1024u * 1024u);
                    if (UploadSceneToGxm(r, ingameGeom, &sess.ingameWorldGpu, kHandleBaseIngameWorld, true) &&
                        BuildGxmWorldRenderPack(r, sess.ingameWorldScene, ingameGeom, &sess.ingameWorldGpu, &sess.ingameWorldPack))
                    {
                        RegisterChaseCameraSceneHandles(&sess.ingameWorldGpu);
                        sess.hasIngameWorld = true;
                        sess.ingameLevelName = wc.name;
                        geomLoaded = true;
                        loadedWorldPath = wc.path;
                        FindVehicleSpawnFromNodes(sess.ingameWorldScene, &sess.chalge1InitialFocus, nullptr);
                        break;
                    }
                }
            }
        }


        // The GenWorld data of WORLD/USA1.DPC, focused at Boysen Canyon Hub.
        sess.terrainOpts.fallbackToProcedural = true;
        if (hasUsa1Dpc)
        {
            WorldTerrainBuildOptions usa1BootOpts = sess.terrainOpts;
            usa1BootOpts.hasExplicitFocus = true;
            usa1BootOpts.explicitFocus = {46038.2f, 0.0f, -6096.6f};
            terrain.Begin();
            LoadWorldTerrainFromFile("ux0:data/fuel/WORLD/USA1.DPC", &sess.terrain, &usa1BootOpts);
            terrain.End();
        }
        if (!sess.terrain.hasTerrain && loadedWorldPath)
        {
            LoadWorldTerrainFromFile(loadedWorldPath, &sess.terrain, &sess.terrainOpts);
            sess.chalge1InitialFocus = sess.terrain.focusCenter;
        }
        if (!sess.terrain.hasTerrain)
        {
            BuildProceduralTerrain(sess.chalge1InitialFocus, 1536.0f, 0x4655454Cu, &sess.terrain);
            sess.chalge1InitialFocus = sess.terrain.focusCenter;
        }
    };
    const auto loadCareer = [&] {
        // Races and career data; the vegetation keeps their places free.
        std::string missOfficialPath;
        if (vfs.ResolvePath("GameTsc/Story/miss_official.tsc", &missOfficialPath) && !missOfficialPath.empty())
        {
            sess.extractedEmdCourses = ParseEmdCoursesFromTscFile(missOfficialPath.c_str(), &sess.emdCourses);
        }
        std::string missChallengePath;
        if (vfs.ResolvePath("GameTsc/Story/missChallenge.tsc", &missChallengePath) && !missChallengePath.empty())
        {
            sess.extractedChallengeCourses = ParseEmdCoursesFromTscFile(missChallengePath.c_str(), &sess.emdChallengeCourses);
        }

        ParseHubInfosFromVfs(&vfs, &sess.careerCatalog);
        ApplyMissionTimes(sess.careerCatalog, &sess.emdCourses);
        ApplyMissionTimes(sess.careerCatalog, &sess.emdChallengeCourses);
        ParsePoiFromVfs(&vfs, &sess.careerCatalog);
        ParseTrophiesFromVfs(&vfs, &sess.careerCatalog);
        BootMark("career");
    };
    // Ground materials and plant types are resident in USA1.DPC, which the shared catalog does not index.
    std::unique_ptr<SharedArchiveCatalog> plantIndex;
    bool plantIndexOk = false;
    const auto loadPlantIndex = [&] {
        plants_.Begin();
        plantIndex = std::make_unique<SharedArchiveCatalog>();
        plantIndexOk = plantIndex->AddArchive("ux0:data/fuel/WORLD/USA1.DPC") && plantIndex->AddArchive("ux0:data/fuel/DATAS/SHARED.DPC");
        plants_.End();
    };
    const auto loadGround = [&] {
        if (hasUsa1Dpc && sess.terrain.hasTerrain)
        {
            uint64_t t0 = platform::GetProcessTimeMicros();
            if (!plantIndex)
                loadPlantIndex();
            const std::unique_ptr<SharedArchiveCatalog> index = std::move(plantIndex); // gone with the end of this part
            const SharedArchiveCatalog& plants = *index;
            const bool open = plantIndexOk;
            const uint64_t indexed = platform::GetProcessTimeMicros();
            BootMark("plant_index");
            std::vector<VegetationClearing> clearings;
            for (const std::vector<RaceCourse>* courses : {&sess.emdCourses, &sess.emdChallengeCourses, &sess.usa1Courses})
                AppendCourseClearings(*courses, sess.careerCatalog, &clearings);
            AppendPoiClearings(sess.careerCatalog, &clearings);
            vegetation.Begin();
            index->KeepBlocks(static_cast<size_t>(std::max(gPlantBlocks.get(), 0)));
            const bool ok = open && sess.vegetation.Init(r, sess.terrain, plants, std::move(clearings));
            index->KeepBlocks(0u);
            vegetation.End();
            BootMark("vegetation");
            LOG("vegetation: %s in %u ms (archive index %u ms), heap %u KiB\n", ok ? "loaded" : "NOT loaded",
                static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u),
                static_cast<unsigned>((indexed - t0) / 1000u),
                static_cast<unsigned>(mallinfo().uordblks / 1024));
            t0 = platform::GetProcessTimeMicros();
            std::string landRules, roadRules;
            props.Begin();
            const bool propsOk = ok && vfs.ReadFileText("AutoMesh/AutoMesh.txt", &landRules) &&
                                 vfs.ReadFileText("AutoMesh/RoadMesh.txt", &roadRules) &&
                                 sess.props.Init(landRules, roadRules, *sess.vegetation.World(), &sess.usa1Streamer);
            props.End();
            BootMark("props");
            LOG("props: %s in %u ms, heap %u KiB\n", propsOk ? "loaded" : "NOT loaded",
                static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u),
                static_cast<unsigned>(mallinfo().uordblks / 1024));
            // The place the game begins at is known since the menu is ready, so its list is done long before it is needed.
            if (const int32_t event = wantedEvent; propsOk && event >= 0 && static_cast<size_t>(event) < sess.playableEvents.size())
                AimPlace(sess, sess.playableEvents[static_cast<size_t>(event)],
                         EventFocus(sess, sess.playableEvents[static_cast<size_t>(event)]));
            t0 = platform::GetProcessTimeMicros();
            ground.Begin();
            VegetationCanopy* const canopy = ok ? sess.vegetation.Canopy() : nullptr;
            const bool groundOk = open && sess.ground.Init(r, sess.terrain, plants, canopy ? &VegetationCanopy::Light : nullptr, canopy);
            ground.End();
            BootMark("ground");
            LOG("ground: %s in %u ms, heap %u KiB\n", groundOk ? "loaded" : "NOT loaded",
                static_cast<unsigned>((platform::GetProcessTimeMicros() - t0) / 1000u),
                static_cast<unsigned>(mallinfo().uordblks / 1024));
        }

        // The solid objects come from ingameGeom, which is freed next
        if (sess.hasIngameWorld && geomLoaded)
            BuildPhysicWorldIndex(sess.ingameWorldScene, ingameGeom, &sess.physicWorld);

        // Free temporary CPU world mesh/bitmap copies now that all GXM VBs/IBs and textures are staged.
        ingameGeom = DpcScene();
    };
    const auto loadCheckedSectors = [&] {
        // 2e. Stage E4b + E5: Warm-stream initial USA1 sector + EMD race catalog + Career/Save.
        // The automated check looks at CR1's start. The game activates its event below, which streams where it is: these
        // sectors would be read for nothing (10 s on the console).
        if (sess.usa1Streamer.IsOpen() && isAutomatedRun)
        {
            UpdateSectors(sess, cr1ProbeFocus, cr1ProbeFocus);
            BootMark("sector_read");
            sess.usa1Streamer.UploadActiveSectorsToGxm(r);
            BootMark("sector_upload");
            sess.usa1PhysicBuilder.Now(sess.usa1Streamer, &sess.usa1PhysicWorld);
            BootMark("sector_collision");
            ApplyMovedObjects(sess);
        }
    };
    const auto listEvents = [&] {
        BootMark("world_prep");
        for (size_t hi = 0u; hi < sess.hubCampSpawns.size(); ++hi)
        {
            SetHubCampPosition(&sess.careerCatalog, sess.hubCampSpawns[hi].hubName.c_str(), sess.hubCampSpawns[hi].startPos);
            SetHubCampRing(&sess.careerCatalog, sess.hubCampSpawns[hi].hubName.c_str(), sess.hubCampSpawns[hi].ring);
        }
        ParseEmdAiConfigsFromVfs(&vfs, &sess.aiTrafficCatalog, "GameTsc/Story/miss_official.tsc");
        ParseEmdAiConfigsFromVfs(&vfs, &sess.aiTrafficCatalog, "GameTsc/Story/missChallenge.tsc");
        ParseHubAiAndTrafficFromVfs(&vfs, &sess.aiTrafficCatalog, "GameTsc/Story/hubinfos.tsc");
        BuildPlayableEventListWithChallenges(sess.careerCatalog, sess.usa1Courses,
                                             sess.emdCourses, sess.emdChallengeCourses,
                                             &sess.playableEvents);
        // Stage E7: Keep scenic USA1 Boysen Canyon Hub sprint race at Event 0 for automated verification,
        // while normal retail interactive play defaults to Hub 0 Offshore Shack ("YellowStone") Free Roam!
        if (fastStart ? hasUsa1Dpc : sess.usa1Streamer.IsOpen() && HasRetainedRoadNetwork(sess.terrain))
        {
            PlayableEvent canyonSprint;
            canyonSprint.idName = "USA1 BOYSEN SPRINT";
            canyonSprint.hubName = "Boysen Canyon";
            canyonSprint.nameCrc = ConstZounaNameId(canyonSprint.idName.c_str());
            canyonSprint.worldKind = PlayableWorldKind::Usa1Continent;
            canyonSprint.mode = PlayableEventMode::RoadRace;
            canyonSprint.spawnPos = {46038.2f, 0.0f, -6096.6f};
            canyonSprint.sourceCourseIndex = -1;
            canyonSprint.goldSec = 45.0f;
            canyonSprint.silverSec = 60.0f;
            canyonSprint.bronzeSec = 80.0f;
            canyonSprint.fuelReward = 1500u;
            sess.playableEvents.insert(sess.playableEvents.begin(), canyonSprint);
        }
        BootMark("events");
    };
    const auto loadProfile = [&] {
        PrepareLateSave(); // every save of the game is written by its own thread
        sess.profileSavePath = vfs.GetSaveDir(platform::kDefaultSaveSubdir) + "/profile.sav";
        if (VitaFileExists("ux0:data/fuelgx/refviews.txt"))
        {
            // Reference pictures start from a new profile (retail defaults: miles, odometer 0) and never touch the saved one.
            sess.profileSavePath = vfs.GetSaveDir(platform::kDefaultSaveSubdir) + "/refview_profile.sav";
            sess.controlsPath = vfs.GetSaveDir(platform::kDefaultSaveSubdir) + "/refview_controls.cfg";
            if (playSaved)
                LoadControls(sess.controlsPath.c_str(), &sess.controls);
            sess.profileLoadedOnBoot = playSaved && LoadPlayerProfileFromFile(sess.profileSavePath.c_str(), &sess.profileSave);
        }
        else
        {
            sess.profileLoadedOnBoot = LoadPlayerProfileFromFile(sess.profileSavePath.c_str(), &sess.profileSave);
            sess.controlsPath = vfs.GetSaveDir(platform::kDefaultSaveSubdir) + "/controls.cfg";
            LoadControls(sess.controlsPath.c_str(), &sess.controls);
        }
        ApplyControls(sess);
        LoadEditorFromProfileSlot(&sess.menuState.editor, sess.profileSave, 0u,
                                  sess.trText.Empty() ? nullptr : &sess.trText);
        if (fastStart)
        {
            // Their models follow (loadVehicles, loadPilots)
            const uint32_t count = sess.totalPlayableVehicles;
            sess.usePlayerVehSlot = count > 0u;
            sess.selectedVehicle = count == 0u ? 0u : sess.profileLoadedOnBoot ? StoredVehicle(sess, count)
                                                                               : static_cast<uint32_t>(sess.starterBuggyPlayableIdx);
            sess.menuState.selectedVehicleIdx = sess.selectedVehicle;
        }
        else if (!isAutomatedRun && sess.profileLoadedOnBoot && GetSelectableVehicleCount(sess) > 0u)
        {
            SelectAndStreamPlayerVehicle(r, sess, StoredVehicle(sess, GetSelectableVehicleCount(sess)));
        }
        sess.menuState.extendedPauseMode = true;
        sess.menuState.options = sess.profileSave.options;
        UsePreset(sess, "profile"); // before anything of the world is loaded
        sess.menuState.pilotHelmetVariant = sess.profileSave.driverOutfit.helmetVariant;
        sess.menuState.pilotTorsoVariant  = sess.profileSave.driverOutfit.torsoVariant;
        sess.menuState.pilotLegsVariant   = sess.profileSave.driverOutfit.legsVariant;
        sess.menuState.pilotSuitColorIdx  = sess.profileSave.driverOutfit.suitColorIdx;
        sess.menuState.selectedLiveryIdx  = sess.profileSave.selectedLiveryIdx;
        sess.menuState.selectedColorIdx   = sess.profileSave.selectedColorIdx;
        if (sess.profileLoadedOnBoot && !fastStart)
            ReuploadPlayerPilotOutfit(r, sess);
        UseFreeRideWeather(sess, !isAutomatedRun);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);
        InitWeatherParticles(&sess.weatherParticles);

        BootMark("profile");
    };
    const auto loadEffects = [&] {
        const char* const kRtcCandidates[] = {
            "ux0:data/fuel/RTC/THE_INTRO.DPC",
            "ux0:data/fuel/RTC/HUB_SALT_LAKE.DPC",
            "ux0:data/fuel/DATAS/RTCSYS.DPC",
        };
        for (size_t ri = 0; ri < 3u; ++ri)
        {
            if (!VitaFileExists(kRtcCandidates[ri]))
                continue;
            if (LoadRtcSceneFromFile(kRtcCandidates[ri], &sess.rtcScene) && !sess.rtcScene.sequences.empty())
            {
                sess.totalRtcSequences = static_cast<uint32_t>(sess.rtcScene.sequences.size());
                RtcCameraPose pose0 = {}, pose1 = {};
                if (EvaluateRtcCamera(sess.rtcScene, 0u, 0.25f, &pose0) &&
                    EvaluateRtcCamera(sess.rtcScene, 0u, 2.50f, &pose1) &&
                    pose0.valid && pose1.valid)
                {
                    sess.rtcPoseVerified = true;
                }
                break;
            }
        }

        BootMark("rtc");
            {
            BootMark("heli_nav");
            DpcBitmap sun, vignette;
            const bool hasSun = sess.usa1Streamer.IsOpen() && sess.usa1Streamer.FetchUsa1BitmapByLinkId(kSkySunBitmapLinkId, &sun);
            BuildGxmSkyDome(r, &sess.skyDomePack, hasSun ? &sun : nullptr);
            if (sess.sharedCatalog.FetchBitmapByLinkId(kVignetteBitmapLinkId, &vignette))
            {
                exposure::Vignette strength;
                sess.vignetteSlot = CreateBitmapTexture(vignette, &strength);
                postfx::SetVignetteStrength(strength);
            }
            LOG("RETAIL SKY: dome=%d sun=%d vignette=%d\n", static_cast<int>(sess.skyDomePack.built),
                static_cast<int>(sess.skyDomePack.hasSun), static_cast<int>(sess.vignetteSlot != kNoTextureSlot));
        }
        {
            BootMark("sky");
            DpcBitmap atlas, exhaust, diffuse, normal, splash, spark, patch, leaves, branches;
            const bool hasAtlas = sess.sharedCatalog.FetchBitmapByLinkId(kEffectAtlasLinkId, &atlas);
            const bool hasExhaust = sess.sharedCatalog.FetchBitmapByLinkId(kExhaustSmokeLinkId, &exhaust);
            const bool hasSplash = sess.sharedCatalog.FetchBitmapByLinkId(kRainSplashLinkId, &splash);
            const bool hasSpark = sess.sharedCatalog.FetchBitmapByLinkId(kSparkLinkId, &spark);
            const bool hasPatch = sess.sharedCatalog.FetchBitmapByLinkId(kPatchBitmapLinkId, &patch);
            const bool hasLeaves = sess.sharedCatalog.FetchBitmapByLinkId(kWindLeavesLinkId, &leaves);
            const bool hasBranches = sess.sharedCatalog.FetchBitmapByLinkId(kWindBranchesLinkId, &branches);
            const bool hasTrail = sess.sharedCatalog.FetchBitmapByLinkId(kSkidTrailDiffuseLinkId, &diffuse) &&
                                  sess.sharedCatalog.FetchBitmapByLinkId(kSkidTrailNormalLinkId, &normal);
            ResetVehicleEffects(&sess.effects);
            ResetVehicleSparks(&sess.sparks);
            BuildGxmVehicleEffects(r, &sess.gxmEffects, hasAtlas ? &atlas : nullptr, hasExhaust ? &exhaust : nullptr,
                                   hasTrail ? &diffuse : nullptr, hasTrail ? &normal : nullptr, hasSplash ? &splash : nullptr,
                                   hasSpark ? &spark : nullptr, hasPatch ? &patch : nullptr, hasLeaves ? &leaves : nullptr,
                                   hasBranches ? &branches : nullptr, &sess.effects.skids);
            const bool hasDebris = BuildGxmVehicleDebris(r, &sess.gxmDebris, "ux0:data/fuel/DATAS/FONTES.DPC", kHandleBaseDebris);
            DpcBitmap bolt;
            const bool hasBolt = sess.sharedCatalog.FetchBitmapByLinkId(kLightningBitmapLinkId, &bolt) &&
                                 BuildGxmLightning(r, &sess.gxmLightning, bolt);
            LOG("RETAIL LIGHTNING: built=%d\n", hasBolt ? 1 : 0);
            LOG("RETAIL VEHICLE FX: atlas=%d exhaust=%d trails=%d debris=%d splash=%d spark=%d patch=%d leaves=%d\n", hasAtlas ? 1 : 0, hasExhaust ? 1 : 0,
                sess.effects.skids.vertices ? 1 : 0, hasDebris ? 1 : 0, hasSplash ? 1 : 0, hasSpark ? 1 : 0, hasPatch ? 1 : 0,
                hasLeaves && hasBranches ? 1 : 0);
        }
        {
            BootMark("vehicle_fx");
            DpcBitmap bitmaps[kScreenPictureCount];
            const DpcBitmap* pictures[kScreenPictureCount] = {};
            uint32_t found = 0u;
            for (uint32_t i = 0u; i < kScreenPictureCount; ++i)
                if (sess.sharedCatalog.FetchBitmapByLinkId(kScreenPictureLinkIds[i], &bitmaps[i]))
                {
                    pictures[i] = &bitmaps[i];
                    ++found;
                }
            ResetScreenEffects(&sess.screenEffects);
            BuildGxmScreenEffects(r, &sess.gxmScreenEffects, pictures);
            LOG("RETAIL SCREEN FX: pictures=%u/%u\n", static_cast<unsigned>(found), static_cast<unsigned>(kScreenPictureCount));
        }
        BootMark("screen_fx");
        BuildGxmDisasterRenderPack(r, &sess.disasterPack);
        {
            const struct mallinfo before = mallinfo();
            const uint64_t begun = platform::GetProcessTimeMicros();
            if (!BuildGxmPutBackFilm(r, &sess.putBackFilm, kPutBackArchive, kHandleBasePutBack))
                LOG("PUTBACK film not loaded: no picture over the way back\n");
            else
                LOG("PUTBACK film loaded in %u us: %u draws, textures %u KiB, heap %+d KiB\n",
                    static_cast<unsigned>(platform::GetProcessTimeMicros() - begun), static_cast<unsigned>(sess.putBackFilm.draws.size()),
                    static_cast<unsigned>(sess.putBackFilm.gpu.bitmapBytes / 1024u),
                    static_cast<int>(mallinfo().uordblks - before.uordblks) / 1024);
        }
        BuildCompass(sess);
        BootMark("disasters");
        wrecks.Begin();
        if (LoadLiveryWreckMeshBank(hasUsa1Dpc ? "ux0:data/fuel/WORLD/USA1.DPC" : nullptr,
                                    sess.sharedCatalog.providerCount() > 0u ? &sess.sharedCatalog : nullptr,
                                    &sess.liveryWreckBank) &&
            UploadLiveryWreckPackToGxm(r, sess.liveryWreckBank, &sess.liveryWreckPack, kHandleBaseLiveryWrecks))
        {
            RegisterChaseCameraSceneHandles(&sess.liveryWreckPack.gpuScene);
            sess.liveryWreckBank.scene.bitmaps.clear();
            FitToSize(sess.liveryWreckBank.scene.bitmaps);
            sess.liveryWreckBank.scene.meshes.clear();
            FitToSize(sess.liveryWreckBank.scene.meshes);
        }
        wrecks.End();
        BootMark("wrecks");
    };
    const auto loadUiAtlas = [&] {
        InitStuntTracker(&sess.stuntTracker);
        if (sess.sharedCatalog.providerCount() > 0u)
        {
            LoadSharedUiAtlas(r, sess.sharedCatalog, kHandleBaseSharedUi, &sess.uiAtlas);
            sess.uiIconsResolved = 0u;
            for (size_t ic = 0u; ic < kSharedUiIconSlotCount; ++ic)
            {
                if (sess.uiAtlas.icons[ic] != nullptr)
                    ++sess.uiIconsResolved;
            }
        }
        BootMark("ui_atlas");
    };
    const auto loadMenu = [&] {
        if (sess.fontSmall && sess.fontLarge)
        {
            const uint32_t heapBefore = static_cast<uint32_t>(mallinfo().uordblks);
            const bool menuOk = sess.gameMenu.Load("ux0:data/fuel", r, &sess.sharedCatalog, sess.fontSmall, sess.fontLarge, SolidUiMaterial());
            LOG("MENU: %s, heap +%u KiB\n", menuOk ? "loaded" : "NOT loaded",
                static_cast<unsigned>((static_cast<uint32_t>(mallinfo().uordblks) - heapBefore) / 1024u));
            if (menuOk && !sess.raceDisplay.Load(&sess.gameMenu.script(), &GameMenu::TextOf, sess.gameMenu.textUser(), r,
                                                 &sess.sharedCatalog, sess.fontSmall, sess.fontLarge, SolidUiMaterial()))
                LOG("RACE DISPLAY: NOT loaded\n");
            if (menuOk)
            {
                const uint32_t before = static_cast<uint32_t>(mallinfo().uordblks);
                const bool ok = sess.noticePanel.Load(&sess.gameMenu.script(), &GameMenu::TextOf, sess.gameMenu.textUser(), r,
                                                      &sess.sharedCatalog, sess.fontSmall, sess.fontLarge, SolidUiMaterial());
                LOG("NOTICES: %s, textures %u KiB, heap +%d KiB\n", ok ? "loaded" : "NOT loaded",
                    static_cast<unsigned>(sess.noticePanel.textureBytes() / 1024u),
                    static_cast<int>(static_cast<uint32_t>(mallinfo().uordblks) - before) / 1024);
            }
            ReadUserName(sess.riderName, sizeof(sess.riderName));
            sess.playableOfSpec.assign(sess.vehSpecDb.entries.size(), -1);
            for (size_t i = 0u; i < sess.playableOfSpec.size(); ++i)
                sess.playableOfSpec[i] = sess.categoryVehBank.FindPlayableVehicleBySpecIndex(static_cast<int32_t>(i));
            if (!sess.profileLoadedOnBoot && menuOk)
            {
                GiveStarterVehicles(MenuSources(sess), &sess.profileSave);
                const std::vector<MenuVehicle> all = MenuData(sess, MenuMode::Camp).vehicles;
                for (const MenuVehicle& v : all)
                    if (v.owned)
                        LOG("MENU: starter vehicle %s = %d\n", v.name.c_str(), static_cast<int>(v.id));
            }
        }
        BootMark("menu");
        postfx::ResetStats();
    };
    const auto startSound = [&] {
        // 2f. Stage E4b: sceAudioOut 48 kHz stereo mixer + MUSIC/*.wav BGM stream + VEH.DPC Sound_Z SFX.
        ApplyMenuOptionsToSession(sess);
        {
            std::string levels;
            std::vector<MusicManager::Track> tracks;
            if (vfs.ReadFileText("GameTsc/Story/Levels.tsc", &levels))
                MusicManager::ParseTracks(levels.data(), levels.size(), &tracks);
            LOG("MUSIC: %u race tracks\n", static_cast<unsigned>(tracks.size()));
            sess.music.SetTracks(std::move(tracks));
            sess.music.Seed(static_cast<uint32_t>(sceKernelGetProcessTimeWide()));
            sess.musicMix.Seed(static_cast<uint32_t>(sceKernelGetProcessTimeWide()));
        }
        musicOpen = sess.musicPlayer.Open(&sess.audioMixer, "ux0:data/fuel/MUSIC");

        if (!sess.soundBank.Start())
            LOG("SOUND: no loader thread, effects stay silent\n");
        sess.vehicleSounds.Start(&sess.audioMixer, &sess.soundBank);
        {
            SoundRef film;
            SoundRef* const found[] = {&film};
            if (FindArchiveSounds(kPutBackArchive, &kPutBackSound, found, 1u))
                sess.putBackSound = sess.soundBank.Acquire(film, false); // kept: it must be there at once
        }
        {
            std::string param;
            VehicleSoundMix mixes[kVehicleSoundViews];
            if (vfs.ReadFileText("Param/pp001.tsc", &param) && ParseVehicleSoundMixes(param.data(), param.size(), mixes))
                sess.vehicleSounds.SetMixes(mixes);
            else
                LOG("SOUND: no volumes by view in Param/pp001.tsc, every view sounds like the near one\n");
        }
        SoundArchive sharedSounds;
        if (const StreamIndexTable* index = sess.sharedCatalog.providerStreamIndex(0u))
            sharedSounds = {"ux0:data/fuel/DATAS/SHARED.DPC", index};
        sess.gameSounds.Start(&sess.audioMixer, &sess.soundBank, sharedSounds);
        sess.flyby.random = static_cast<uint32_t>(sceKernelGetProcessTimeWide());

        sess.audioDriver.Init(&sess.audioMixer);

        BootMark("audio");
    };
    const auto startWorldSounds = [&] {
        sess.worldSounds.Start(&sess.audioMixer, &sess.soundBank,
                               {"ux0:data/fuel/WORLD/USA1.DPC", &sess.usa1Streamer.streamIndex()},
                               static_cast<uint32_t>(sceKernelGetProcessTimeWide()));
    };
    const auto loadUsedShaders = [&] {
        LoadUsedShaders();
        BootMark("used_shaders");
    };
    if (!fastStart)
    {
        loadCourses(); // first, while the heap is small: it needs 45 MiB for a moment, as openStreamer
        openStreamer();
        loadMenuWorld();
        openVehicles();
        loadVehicles();
        loadPilots();
        if (vehOk)
        {
            loadTerrain();
            BootMark("terrain");
            loadCareer();
            loadGround();
            loadCheckedSectors();
            listEvents();
            loadProfile();
            loadEffects();
            loadUiAtlas();
            loadMenu();
            startSound();
            startWorldSounds();
            loadUsedShaders();
        }
    }
    else
    {
        // What the menu shows
        loadCourses();
        openVehicles();
        loadCareer();
        listEvents();
        loadProfile();
        loadMenu();
        startSound();
        menuLoaded();
        // The garage
        {
            // The ground's heights and roads need only the card and memory of their own: beside the vehicles
            card_first::Window garageFirst(gGarageFirst.get() > 0);
            std::unique_ptr<SideThread> beside;
            if (gTerrainBeside.get() > 0 && hasUsa1Dpc)
                beside = LoadBeside("fuelgx_terrain", [&] {
                    loadTerrain();
                    if (gStartBeside.get() > 0)
                        loadPlantIndex();
                });
            openStreamer();
            loadVehicles();
            loadPilots();
            garageFirst.Close();
            if (vehOk)
                garageLoaded();
            if (gStartSlow.get() > 0)
                sceKernelDelayThread(static_cast<SceUInt>(gStartSlow.get()) * 1000u * 1000u);
            LOG("BOOT: the ground's thread waited %u ms for the card in %u reads\n",
                static_cast<unsigned>(card_first::g_waitedMicros.load() / 1000u), static_cast<unsigned>(card_first::g_waits.load()));
            terrainLoaded = beside != nullptr;
        }
        if (terrainLoaded)
            BootMark("terrain_rest");
        if (vehOk)
        {
            // The world
            loadMenuWorld();
            if (!terrainLoaded)
            {
                loadTerrain();
                BootMark("terrain");
            }
            const auto rest = [&] {
                loadEffects();
                loadUiAtlas();
                loadUsedShaders();
            };
            {
                std::unique_ptr<SideThread> beside;
                if (gStartBeside.get() > 0)
                    beside = LoadBeside("fuelgx_effects", rest);
                loadGround();
                if (!beside)
                    rest();
                startWorldSounds();
            }
            BootMark("effects_rest");
        }
    }


    if (!vehOk)
    {
        endStart();
        LOG("STEP 2 FAIL: no retail vehicle .DPC staged under ux0:data/fuel/DATAS/ (run stage_game_data.py --ingame)\n");
        LOG("FAIL missing vehicle DPC\n");
        ReleaseGxmWorldRenderPack(r, &sess.menuWorldPack);
        ReleaseUploadedScene(r, &sess.menuWorldGpu);
        gs::Release();
        r->Shutdown();
        delete r;
        delete sessHeap;
        sceKernelExitProcess(1);
        return 1;
    }

    const std::pair<const char*, const StartupPart*> parts[] = {
        {"shared", &shared},   {"courses+spawns", &courses}, {"streamer", &streamer},
        {"pilot", &pilot},     {"terrain", &terrain}, {"vegetation_index", &plants_}, {"vegetation", &vegetation},
        {"props", &props},     {"ground", &ground},   {"wrecks", &wrecks}};
    char startupLine[512];
    int at = 0;
    for (const auto& part : parts)
        at += snprintf(startupLine + at, sizeof(startupLine) - static_cast<size_t>(at), " %s=%u(read %u, %u, %u KiB)",
                       part.first, static_cast<unsigned>(part.second->us / 1000u), part.second->readUs / 1000u,
                       part.second->reads, part.second->kib);
    LOG("startup ms(read ms, reads, size):%s\n", startupLine);
    LOG("startup terrain ms: landscape=%u roads=%u (side by side)\n", sess.terrain.landscapeMicros / 1000u,
        sess.terrain.roadsMicros / 1000u);
    const struct mallinfo miStep2 = mallinfo();
    LOG("STEP 2 PASS: tsc(levels=%u vehDefs=%u fatal=%u) menu3d=%d world=%s(nodes=%u insts=%u genWorld=%d roads=%u) "
        "veh=%s(models=%u) heap=%u/%u KiB\n",
        static_cast<unsigned>(con.State().levelDefs.size()),
        static_cast<unsigned>(con.State().vehicleDefs.size()),
        static_cast<unsigned>(con.Stats().fatalErrors),
        static_cast<int>(sess.hasMenuWorld),
        sess.ingameLevelName.c_str(),
        static_cast<unsigned>(sess.ingameWorldScene.nodes.size()),
        static_cast<unsigned>(sess.ingameWorldPack.instances.size()),
        static_cast<int>(sess.terrain.hasGenWorld),
        static_cast<unsigned>(sess.terrain.roads.size()),
        sess.vehArchiveName.c_str(),
        static_cast<unsigned>(sess.vehCatalog.vehicles.size()),
        static_cast<unsigned>(static_cast<unsigned>(miStep2.uordblks) / 1024u),
        static_cast<unsigned>(static_cast<unsigned>(miStep2.arena) / 1024u));
    LOG("STEP 2b PASS: e4b sharedMats=%u usa1(open=%d courses=%u streamLoads=%u+%u) emdCourses=%u rtc(seqs=%u ok=%d) "
        "audio(port=%d bgm=%d)\n",
        static_cast<unsigned>(sess.sharedCatalog.materialCount()),
        static_cast<int>(sess.usa1Streamer.IsOpen()),
        static_cast<unsigned>(sess.extractedUsa1Courses),
        static_cast<unsigned>(sess.usa1Streamer.telemetry().totalStreamedMeshLoads),
        static_cast<unsigned>(sess.usa1Streamer.telemetry().totalStreamedBitmapLoads),
        static_cast<unsigned>(sess.extractedEmdCourses),
        static_cast<unsigned>(sess.totalRtcSequences),
        static_cast<int>(sess.rtcPoseVerified),
        static_cast<int>(sess.audioDriver.IsPortOpen()),
        static_cast<int>(musicOpen));

    LOG("STEP 2c PASS: e5 hubs=%u careerRaces=%u challenges=%u pois=%u playableEvents=%u "
        "roadLines=%u saveLoaded=%d\n",
        static_cast<unsigned>(sess.careerCatalog.hubs.size()),
        static_cast<unsigned>(sess.careerCatalog.careerRaces.size()),
        static_cast<unsigned>(sess.careerCatalog.challengeRaces.size()),
        static_cast<unsigned>(sess.careerCatalog.pois.size()),
        static_cast<unsigned>(sess.playableEvents.size()),
        static_cast<unsigned>(sess.terrain.rawRoadSegmentCount),
        static_cast<int>(sess.profileLoadedOnBoot));

    LOG("STEP 2d PASS: e6 vehSpecs=%u(colors=%u unlocks=%u matched=%u) ai(emd=%u speeds=%u trafficZones=%u) "
        "phys(colliders=%u usa1Colliders=%u sead=%d)\n",
        static_cast<unsigned>(sess.vehSpecDb.entries.size()),
        static_cast<unsigned>(sess.vehSpecDb.totalColorCount),
        static_cast<unsigned>(sess.vehSpecDb.unlockRuleCount),
        static_cast<unsigned>(sess.matchedVehSpecs),
        static_cast<unsigned>(sess.aiTrafficCatalog.emdConfigs.size()),
        static_cast<unsigned>(sess.aiTrafficCatalog.missionSpeeds.size()),
        static_cast<unsigned>(sess.aiTrafficCatalog.trafficZones.size()),
        static_cast<unsigned>(sess.physicWorld.colliders.size()),
        static_cast<unsigned>(sess.usa1PhysicWorld.colliders.size()),
        static_cast<int>(sess.physicWorld.usesCollideSead || sess.usa1PhysicWorld.usesCollideSead));

    LOG("STEP 2e PASS: e7 uiAtlas=%d(slots=%u) skyDome=%d vehFx=%d groundMaps=%u postFx=%d\n",
        static_cast<int>(sess.uiAtlas.loaded),
        static_cast<unsigned>(sess.uiAtlas.resolvedSlotCount),
        static_cast<int>(sess.skyDomePack.built),
        static_cast<int>(sess.gxmEffects.built),
        static_cast<unsigned>(sess.terrain.binaryGridCount),
        static_cast<int>(sess.postFxEnabled));

    LOG("STEP 2f PASS: e8 pilot(open=%d player=%d ai=%d) multiVeh(cats=%u indexed=%u matched=%u) "
        "envCube=%d(patched=%u) challenges=%u helico=%d\n",
        static_cast<int>(sess.pilotStreamer.IsOpen()),
        static_cast<int>(sess.pilotOutfitPlayer.gpuUploaded),
        static_cast<int>(sess.pilotOutfitAi.gpuUploaded),
        static_cast<unsigned>(sess.categoryVehBank.openCategoryCount()),
        static_cast<unsigned>(sess.categoryVehBank.totalVehicleCount()),
        static_cast<unsigned>(sess.categoryVehBank.matchedSpecVehicleCount()),
        static_cast<int>(sess.sharedEnvCube.loaded),
        static_cast<unsigned>(sess.envCubePatchedMats),
        static_cast<unsigned>(sess.extractedChallengeCourses),
        static_cast<int>(sess.chaseHelicopterLod != 0u));

    LOG("STEP 2g PASS: e9 trtext=%u uiIcons=%u lod1Veh=%d bonusVehs=%u\n",
        static_cast<unsigned>(sess.trText.Count()),
        static_cast<unsigned>(sess.uiIconsResolved),
        static_cast<int>(sess.lod1ShowcaseActive),
        static_cast<unsigned>(sess.bonusVehiclesIndexed));

    LOG("STEP 2h PASS: r1 mode=%s playableVehs=%u hubSpawns=%u hudSprites=%u trophies=%u dopplers=%u mavericks=%u\n",
        isAutomatedRun ? "autotest" : "retail_interactive",
        static_cast<unsigned>(GetSelectableVehicleCount(sess)),
        static_cast<unsigned>(sess.hubCampSpawns.size()),
        static_cast<unsigned>(sess.uiAtlas.resolvedHudCount),
        static_cast<unsigned>(sess.careerCatalog.trophies.size()),
        static_cast<unsigned>(sess.careerCatalog.CountRadarTrucks()),
        static_cast<unsigned>(sess.careerCatalog.CountMavericks()));

    LOG("STEP 2i PASS: r2 shadowAtlas=%d skid=%d sfx=%d disaster=%d wrecks=%d(parts=%u) "
        "triggers=%u\n",
        static_cast<int>(IsTargetValid(kTargetShadowAtlas)),
        static_cast<int>(sess.effects.skids.vertices != nullptr),
        static_cast<int>(sess.gxmScreenEffects.built),
        static_cast<int>(sess.disasterPack.built),
        static_cast<int>(sess.liveryWreckPack.uploaded),
        static_cast<unsigned>(sess.liveryWreckPack.gpuScene.submeshes.size()),
        static_cast<unsigned>(sess.compass.places()));

    perf::LogState("after load");
    BootMark("ready");

    // =========================================================================================================
    // STEP 3: Retail Interactive Boot Flow (default) OR Deterministic Automated Verification (autotest.flag)
    // =========================================================================================================
    platform::PadState pad;
    const bool allowInteractive = !isAutomatedRun;
    bool interactivePlay = !isAutomatedRun;

    const uint32_t vehCount = static_cast<uint32_t>(sess.vehCatalog.vehicles.size());
    const uint32_t selectableVehCount = GetSelectableVehicleCount(sess);
    const uint32_t weatherCount = static_cast<uint32_t>(WeatherPreset::Count);

    // Find Hub 0 Offshore Shack ("YellowStone") Free-Roam event index for retail campaign default boot.
    uint32_t offshoreShackEventIdx = 0u;
    for (size_t ei = 0u; ei < sess.playableEvents.size(); ++ei)
    {
        if (sess.playableEvents[ei].mode == PlayableEventMode::FreeRideHub &&
            ConstZounaNameId(sess.playableEvents[ei].hubName.c_str()) == ConstZounaNameId("YellowStone"))
        {
            offshoreShackEventIdx = static_cast<uint32_t>(ei);
            break;
        }
    }

    auto handleFullMenuAction = [&](MenuAction act, uint32_t prevWeather,
                                    Vec3f* outPos, float* outYaw, bool* outLaunch) {
        const uint32_t nextVeh = (selectableVehCount > 0u) ? (sess.menuState.selectedVehicleIdx % selectableVehCount) : 0u;
        if (nextVeh != sess.selectedVehicle)
            SelectAndStreamPlayerVehicle(r, sess, nextVeh);
        sess.profileSave.selectedVehicleIdx = sess.selectedVehicle;
        sess.profileSave.selectedLiveryIdx  = sess.menuState.selectedLiveryIdx;
        sess.profileSave.selectedColorIdx   = sess.menuState.selectedColorIdx;
        if (sess.menuState.selectedWeatherIdx != prevWeather)
        {
            sess.userPickedWeather = true;
            const WeatherPreset wp = static_cast<WeatherPreset>(sess.menuState.selectedWeatherIdx % weatherCount);
            SetWeatherPreset(&sess.weatherState, wp, 0.4f, true);
        }
        if (act == MenuAction::OutfitChanged)
        {
            sess.profileSave.driverOutfit.helmetVariant = sess.menuState.pilotHelmetVariant;
            sess.profileSave.driverOutfit.torsoVariant  = sess.menuState.pilotTorsoVariant;
            sess.profileSave.driverOutfit.legsVariant   = sess.menuState.pilotLegsVariant;
            sess.profileSave.driverOutfit.suitColorIdx  = sess.menuState.pilotSuitColorIdx;
            ReuploadPlayerPilotOutfit(r, sess);
        }
        else if (act == MenuAction::OptionsChanged)
        {
            sess.profileSave.options = sess.menuState.options;
            ApplyMenuOptionsToSession(sess);
        }
        else if (act == MenuAction::PurchaseVehicle || act == MenuAction::SaveProfile || act == MenuAction::SetGpsPin)
        {
            CheckTrophies(sess);
            WriteProfile(sess);
        }
        else if (act == MenuAction::LaunchCustomRace)
        {
            RaceCourse customCourse;
            PlayableEvent customEv;
            if (BuildCustomRaceCourseFromEditor(sess.menuState.editor, sess.careerCatalog, sess.profileSave,
                                                &customCourse, &customEv,
                                                &TerrainHeightOnlyCallback, &sess.terrain))
            {
                sess.playableEvents.push_back(customEv);
                const uint32_t newIdx = static_cast<uint32_t>(sess.playableEvents.size() - 1u);
                sess.menuState.selectedEventIdx = newIdx;
                ActivatePlayableEvent(r, sess, newIdx, outPos, outYaw);
                SnapCourseToTerrainSurface(sess.terrain, &customCourse);
                sess.activeCourse = customCourse;
                sess.hasRaceCourse = (sess.activeCourse.GatesPerLap() > 0u);
                InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
                InitAiRacePack(&sess.aiRacePack, sess.activeCourse, &sess.terrain, sess.vehCatalog,
                               nullptr, sess.menuState.editor.aiCount, &TerrainQueryCallback, &sess.terrain, 0u, FirstPaint());
                if (sess.aiRacePack.activeCount > 0u)
                {
                    InitVehicleState(&sess.vehState, GetActivePlayerModel(sess), sess.aiRacePack.playerStart,
                                     sess.activeCourse.startYawRad, &TerrainQueryCallback, &sess.terrain);
                    InitChaseCamera(&sess.chaseCam, sess.vehState, sess.chaseCam.retail.view);
                }
                SetAiRacePackSchedule(&sess.aiRacePack, sess.activeCourse,
                                      static_cast<uint8_t>(sess.menuState.selectedDifficulty), 0.0f);
                const WeatherPreset wp = static_cast<WeatherPreset>(sess.menuState.editor.weatherIdx % weatherCount);
                InitWeatherDaylight(&sess.weatherState, wp, static_cast<float>(sess.menuState.editor.hourOfDay));
                EvaluateSessionWeather(sess, sess.chaseCam.eye);
                CheckTrophies(sess);
                if (outLaunch)
                    *outLaunch = true;
            }
        }
        else if (act == MenuAction::TeleportToHub)
        {
            if (outLaunch)
                *outLaunch = true;
        }
        else if (act == MenuAction::LaunchEvent)
        {
            if (outLaunch)
                *outLaunch = true;
        }
    };

    // Stage the initial 3D stage before entering the menu:
    //   - Normal Retail Launch: Hub 0 Offshore Shack ("YellowStone") Camp Free Roam (or the last camp of the save)!
    //   - Automated Run: Event 0 USA1 BOYSEN SPRINT showcase!
    if (!sess.playableEvents.empty())
    {
        const uint32_t bootEvIdx = isAutomatedRun
            ? 0u
            : fastStart ? sess.activeEventIdx
            : StartCampEvent(sess);
        // Once: the game activates the selected event before its loop.
        if (isAutomatedRun)
            ActivatePlayableEvent(r, sess, bootEvIdx, nullptr, nullptr);
        else
            sess.menuState.selectedEventIdx = bootEvIdx;
    }

    if (!isAutomatedRun)
        sess.menuState.screen = MenuScreen::TitlePressStart;

    // ---- Phase 1: Retail 3D 6-Tab TopMenu (runs ONLY in isAutomatedRun; normal retail launch goes directly to interactive loop) ----
    for (int f = 0; (isAutomatedRun && f < 160); ++f)
    {
        const uint64_t frameStartUs = platform::GetProcessTimeMicros();
        // Every menu sound once
        if (f % 12 == 11 && f / 12 < static_cast<int>(MenuSound::Count))
            sess.gameSounds.PlayMenuSound(static_cast<MenuSound>(f / 12));
        platform::PollPadState(&pad);
        platform::stubs::UpdateDirectSound(kFixedDt);

        StepWeatherDaylight(&sess.weatherState, kFixedDt);
        MuteVehicleSounds(sess);
        StepMusic(sess, kFixedDt);

        if (f == 0)
        {
            sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
            sess.gameMenu.screens().Show(MenuTab::Garage, MenuView::Vehicle, 0);
        }
        sess.gameMenu.Step(platform::PadState(), kFixedDt);
        DrawMenuFrame(r, rz, sess, static_cast<float>(f) * kFixedDt, kFixedDt);
        if (f == 30)
        {
            EmitMenuProbes(sess);
            LOG("INGAME SHOW menu_3d\n");
        }
        const uint64_t elapsedUs = platform::GetProcessTimeMicros() - frameStartUs;
        if (elapsedUs < 16667ull)
            platform::SleepMicros(static_cast<uint32_t>(16667ull - elapsedUs));
    }

    // ---- Stage E9c + R1 Automated All-Menus, 78-Vehicle Hot-Swap, Offshore Shack, Coastal Water & Rtc_Z Verification Burst ----
    if (!interactivePlay)
    {
        const uint32_t savedVeh = sess.selectedVehicle;
        const int32_t quadIdx  = sess.usePlayerVehSlot
            ? sess.showcaseQuadPlayableIdx
            : sess.categoryShowcaseStats.categoryCatalogIndices[static_cast<uint32_t>(VehicleArchiveCategory::Quad)];
        const int32_t buggyIdx = sess.usePlayerVehSlot
            ? sess.starterBuggyPlayableIdx
            : sess.categoryShowcaseStats.categoryCatalogIndices[static_cast<uint32_t>(VehicleArchiveCategory::Buggy)];

        sess.menuState.screen = MenuScreen::TitlePressStart;
        DrawMenuFrame(r, rz, sess, 2.75f, kFixedDt);

        sess.gameMenu.Close(r);
        const auto drawMenu = [&](MenuTab tab, MenuView view, int32_t selection, MenuPopup popup) {
            sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
            sess.gameMenu.screens().Show(tab, view, selection);
            if (popup != MenuPopup::None)
                sess.gameMenu.screens().ShowPopup(popup);
            sess.gameMenu.Step(platform::PadState(), kFixedDt);
            DrawMenuFrame(r, rz, sess, 2.80f, kFixedDt);
            sess.menuViewsDrawn += sess.gameMenu.drawStats().quads > 20u ? 1u : 0u;
            sess.gameMenu.Close(r);
        };
        // Every page once; the vehicle is changed between three of them as a player would.
        for (uint32_t t = 0u; t < static_cast<uint32_t>(MenuTab::Count); ++t)
            drawMenu(static_cast<MenuTab>(t), MenuView::Tab, 0, MenuPopup::None);
        for (uint32_t v = static_cast<uint32_t>(MenuView::Career); v <= static_cast<uint32_t>(MenuView::Skin); ++v)
        {
            if (static_cast<MenuView>(v) == MenuView::Livery && quadIdx >= 0)
                SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(quadIdx));
            if (static_cast<MenuView>(v) == MenuView::Paint && buggyIdx >= 0)
                SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(buggyIdx));
            drawMenu(v < static_cast<uint32_t>(MenuView::Controls) ? MenuTab::Race
                         : (v < static_cast<uint32_t>(MenuView::ProfileGeneral) ? MenuTab::Options
                            : (v < static_cast<uint32_t>(MenuView::Vehicle) ? MenuTab::Profile : MenuTab::Garage)), static_cast<MenuView>(v), 0,
                     MenuPopup::None);
        }
        for (uint32_t p = static_cast<uint32_t>(MenuPopup::LeaveRace); p <= static_cast<uint32_t>(MenuPopup::BonusFailed); ++p)
            drawMenu(MenuTab::Race, MenuView::Tab, 0, static_cast<MenuPopup>(p));
        drawMenu(MenuTab::Editor, MenuView::EditorList, 0, MenuPopup::None);
        drawMenu(MenuTab::Editor, MenuView::EditorMap, 0, MenuPopup::None);
        drawMenu(MenuTab::Editor, MenuView::Tab, 0, MenuPopup::EditorValid);
        SelectAndStreamPlayerVehicle(r, sess, savedVeh);

        // GPU-verify Tsunami Reef ("Islands") coastal Pacific water plane + live RtcCutscenePlayer helicopter airlift!
        for (size_t ei = 0u; ei < sess.playableEvents.size(); ++ei)
        {
            if (sess.playableEvents[ei].mode == PlayableEventMode::FreeRideHub &&
                ConstZounaNameId(sess.playableEvents[ei].hubName.c_str()) == ConstZounaNameId("Islands"))
            {
                ActivatePlayableEvent(r, sess, static_cast<uint32_t>(ei), nullptr, nullptr);
                if (StartRtcCutscene(&sess.rtcPlayer, RtcCutsceneKind::HeliportAirlift,
                                     sess.vehState.position, sess.vehState.headingRad,
                                     "ux0:data/fuel/RTC/TELEPORT_HELICO.DPC", nullptr, 0u, 1.5f))
                {
                    ++sess.totalRtcCutscenesPlayed;
                    StepRtcCutscene(&sess.rtcPlayer, kFixedDt, &sess.rtcOut);
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    StopRtcCutscene(&sess.rtcPlayer);
                }
                DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                break;
            }
        }

        // Also GPU-verify the pause menu over the game and the results screen.
        sess.gameMenu.Open(MenuData(sess, PauseMenuMode(sess)));
        sess.gameMenu.Step(platform::PadState(), kFixedDt);
        DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
        sess.menuViewsDrawn += sess.gameMenu.drawStats().quads > 20u ? 1u : 0u;
        sess.gameMenu.Close(r);

        if (!sess.playableEvents.empty())
        {
            const RaceRewardState rewards[3] = {RaceRewardState::New, RaceRewardState::New, RaceRewardState::New};
            MakeRaceResultBase(sess);
            sess.gameMenu.OpenResults(MakeRaceResult(sess, sess.profileSave, true, rewards));
            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
            sess.gameMenu.CloseResults();
        }
    }

    // ---- Stage E5 Automated Continental USA1 + Storm Particle Verification Burst (when !interactivePlay) ----
    // Runs right after menu_3d's >2.1 s hold window and before Phase 2 drive_start so USA1 dynamic terrain/road
    // recentering, Usa1SectorStreamer 3D sector rendering, and RainStorm particles are GPU-verified every run.
    if (!interactivePlay && HasRetainedRoadNetwork(sess.terrain) && sess.playableEvents.size() > 1u)
    {
        uint32_t usa1TestIdx = offshoreShackEventIdx > 0u ? offshoreShackEventIdx : 1u;
        for (size_t ei = 1u; ei < sess.playableEvents.size(); ++ei)
        {
            if (sess.playableEvents[ei].mode == PlayableEventMode::Usa1MissionCourse)
            {
                usa1TestIdx = static_cast<uint32_t>(ei);
                break;
            }
        }
        ActivatePlayableEvent(r, sess, usa1TestIdx, nullptr, nullptr);
        SetWeatherPreset(&sess.weatherState, WeatherPreset::RainStorm, 0.0f, true);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);

        VehicleInput cruiseIn = {};
        cruiseIn.throttle = 0.85f;
        const RetailSurfaceSource surfaces = SessionSurfaces(sess);
        const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
        for (int uf = 0; uf < 18; ++uf)
        {
            StepWeatherDaylight(&sess.weatherState, kFixedDt);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
            StepSessionVehicles(sess, cruiseIn, computerVehicles, kFixedDt);
            StepSessionCamera(sess);
            StepFallingWeather(sess, kFixedDt);
            StepMusic(sess, kFixedDt);
            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
        }
    }

    // ---- Transition: Launch selected PlayableEvent (event 0 USA1 BOYSEN SPRINT in automated showcase) ----
    Vec3f initialSpawnPos = sess.vehState.position;
    float spawnYaw = sess.vehState.headingRad;
    const uint32_t launchEventIdx = interactivePlay ? sess.menuState.selectedEventIdx : 0u;
    if (sess.startScreen.running())
    {
        // The world of the event, and once more when the player has chosen another one meanwhile. ActivatePlayableEvent then
        // finds everything there.
        sess.propsAfterFill = true;
        for (int32_t event = -1; event != wantedEvent;)
        {
            event = wantedEvent;
            const PlayableEvent& ev = sess.playableEvents[static_cast<size_t>(event) % sess.playableEvents.size()];
            const Vec3f focus = EventFocus(sess, ev);
            const auto firstEye = [&] { return event == static_cast<int32_t>(sess.activeEventIdx) ? MenuCamera(sess).eye : focus; };
            std::unique_ptr<SideThread> water; // waited for at the end of this pass, before the first picture draws water
            if (gWaterAhead.get() > 0 && sess.terrain.ground && sess.usa1Streamer.IsOpen())
                water = LoadBeside("fuelgx_waterstart", [r, &sess, world = sess.terrain.ground->World(), eye = firstEye()] {
                    sess.water.Prepare(r, world, eye.x, eye.z);
                });
            StreamEventPlace(r, sess, ev, focus, [&] { return event != wantedEvent; });
            if (event != wantedEvent)
                continue;
            if (event != static_cast<int32_t>(sess.activeEventIdx) && sess.usePlayerVehSlot && ev.mode != PlayableEventMode::FreeRideHub)
                LoadComputerVehicles(r, sess, OpponentSpecs(sess, sess.careerCatalog.FindMissionParamByCrc(ev.nameCrc)));
            BootMark("start_opponents");
            if (sess.ground.Ready())
            {
                // The ground and the plants the first camera sees: a second or two that would otherwise stand between the
                // loading picture and the first one of the world
                const Vec3f eye = firstEye();
                FillPlace(sess, eye);
                BootMark("start_ground");
            }
            FinishPlaceProps(r, sess);
        }
        sess.propsAfterFill = false;
    }
    endStart();
    if (chosen.kind == MenuEventKind::None) // else the main loop carries it out as it begins, there is no camp to see first
    {
        const float hour = sess.weatherState.timeOfDayHours;
        ActivatePlayableEvent(r, sess, launchEventIdx, &initialSpawnPos, &spawnYaw);
        if (!sess.userPickedWeather && DayClockRuns(sess)) // the menu of the camp is open or comes with the title
        {
            UseFreeRideWeather(sess, true);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
        }
        if (sess.userPickedWeather && fastStart && sess.gameMenu.isOpen()) // the hour chosen on the page "Weather"
        {
            AdvanceTimeOfDayHours(&sess.weatherState, hour - sess.weatherState.timeOfDayHours);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
        }
        BootMark("event_rest");
    }
    padScript.SetWorldLoaded();
    if (sess.usa1Streamer.IsOpen())
        g_activeUsa1Streamer = &sess.usa1Streamer; // its pictures are found from here on; nobody asked for them before

    // ---- Stage E6 Automated HubTrafficPack + OBB Fender-Rub Verification Burst (6 frames before Phase 2) ----
    if (!interactivePlay && !sess.terrain.roads.empty() && vehCount > 0u)
    {
        sess.hasRaceCourse = false;
        sess.hasActiveHubTraffic = true;
        StartHubTraffic(sess);
        VehicleInput cruiseIn = {};
        cruiseIn.throttle = 0.70f;
        const RetailSurfaceSource surfaces = SessionSurfaces(sess);
        // The original has no traffic at the camp: look from a crossing 2 km away where it does, and bring one here
        ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
        computerVehicles.eye = {-49250.0f, 0.0f, -29750.0f};
        computerVehicles.view = {0.0f, 0.0f, -1.0f};
        StepHubTraffic(sess, computerVehicles, kFixedDt);
        HubTrafficVehicle* rub = nullptr;
        int rubId = kObstacleTraffic;
        for (HubTrafficVehicle& vehicle : sess.hubTrafficPack.vehicles)
        {
            if (vehicle.active)
            {
                rub = &vehicle;
                break;
            }
            ++rubId;
        }
        // Half in the player's side, on its way through
        VehicleTarget beside;
        const Vec3f& left = sess.vehState.left;
        const Vec3f& ahead = sess.vehState.forward;
        beside.position = {sess.vehState.position.x + left.x * 1.35f + ahead.x * 0.4f, sess.vehState.position.y,
                           sess.vehState.position.z + left.z * 1.35f + ahead.z * 0.4f};
        beside.velocity = {ahead.x * 10.0f - left.x * 2.5f, 0.0f, ahead.z * 10.0f - left.z * 2.5f};
        beside.orientation[1] = std::sin(0.5f * sess.vehState.headingRad);
        beside.orientation[3] = std::cos(0.5f * sess.vehState.headingRad);
        for (int tf = 0; tf < 6; ++tf)
        {
            VehicleStepBatch pair;
            pair.AddDriven(kObstaclePlayer, &sess.vehState, GetActivePlayerModel(sess), GetActivePlayerSpec(sess), cruiseIn,
                           &TerrainQueryCallback, &sess.terrain, &surfaces);
            if (rub)
            {
                const uint32_t model = rub->vehicleModelIdx % vehCount;
                pair.AddComputer(rubId, &rub->vehState, &sess.vehCatalog.vehicles[model], GetVehicleSpecForModel(sess, model),
                                 beside, true, kFixedDt, &TerrainQueryCallback, &sess.terrain, &surfaces);
                beside.position.x += beside.velocity.x * kFixedDt;
                beside.position.z += beside.velocity.z * kFixedDt;
            }
            RunVehicleStep(sess, surfaces, &pair, kFixedDt);
            StepSessionCamera(sess);
            StepMusic(sess, kFixedDt);
            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
        }
        // Re-activate clean starting grid for Phase 2 drive_start -> Phase 3 drive_active!
        ActivatePlayableEvent(r, sess, launchEventIdx, &initialSpawnPos, &spawnYaw);
    }

    // ---- Stage E8 Automated Challenge Modes (Chopper Chase 3D Helico + Seek & Destroy Doppler + CP Attack + Knock-Out) Burst ----
    if (!interactivePlay && !sess.emdChallengeCourses.empty() && vehCount > 0u)
    {
        // 1. One picture of a Chopper Chase with its helicopter in view.
        for (size_t ei = 0u; ei < sess.playableEvents.size(); ++ei)
        {
            if (sess.playableEvents[ei].isChallenge &&
                sess.playableEvents[ei].ruleMode == ChallengeRuleMode::HelicoChase)
            {
                sess.activeCourse = sess.emdChallengeCourses[static_cast<size_t>(sess.playableEvents[ei].sourceCourseIndex)];
                SnapCourseToTerrainSurface(sess.terrain, &sess.activeCourse);
                sess.hasRaceCourse = true;
                InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
                sess.raceSession.helicoPos = {
                    sess.vehState.position.x + sess.vehState.forward.x * 42.0f,
                    sess.vehState.position.y + 16.0f,
                    sess.vehState.position.z + sess.vehState.forward.z * 42.0f,
                };
                UpdateRaceSigns(sess);
                UpdateChaseHelicopter(sess);
                for (int i = 0; i < 90; ++i) // its model is read in the background
                {
                    StepWorldStreaming(r, sess, static_cast<uint32_t>(i));
                    platform::SleepMicros(5000u);
                }
                DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                break;
            }
        }
        // 2. Step a retail Seek & Destroy (Doppler), CheckpointTimer, and KnockOut rule cycle against real missChallenge courses!
        for (size_t ci = 0u; ci < sess.emdChallengeCourses.size(); ++ci)
        {
            if (ClassifyCourseRuleMode(sess.emdChallengeCourses[ci]) == ChallengeRuleMode::SeekAndDestroy &&
                !sess.emdChallengeCourses[ci].forcedStartPositionsXZ.empty())
            {
                RaceCourse dopCourse = sess.emdChallengeCourses[ci];
                RaceSession dopSess;
                InitRaceSession(&dopSess, dopCourse, 0.0f);
                AiRacePack dopPack;
                const EmdAiMissionConfig* dopCfg = sess.aiTrafficCatalog.FindEmdConfigByCrc(dopCourse.nameCrc);
                InitAiRacePack(&dopPack, dopCourse, &sess.terrain, sess.vehCatalog, dopCfg, 2u, nullptr, nullptr);
                VehicleState pVeh = sess.vehState;
                if (dopPack.activeCount > 0u)
                {
                    pVeh.position = dopPack.opponents[0].vehState.position;
                    pVeh.position.x += 2.5f;
                    // Close by is not enough: a contact of the player with racer 0, by the way every contact takes
                    StepChallengeAiRules(&dopSess, dopCourse, &dopPack, pVeh, &sess.terrain, kFixedDt);
                    const uint32_t withoutTouch = dopSess.dopplerTargetsCaught;
                    sess.vehState.retail.touches[0] = RetailTouch();
                    sess.vehState.retail.touches[0].id = kObstacleRacer;
                    sess.vehState.retail.touchCount = 1;
                    HandleVehicleContacts(sess);
                    dopPack.opponents[0].touched = withoutTouch == 0u && sess.aiRacePack.opponents[0].touched;
                    sess.aiRacePack.opponents[0].touched = false;
                    StepChallengeAiRules(&dopSess, dopCourse, &dopPack, pVeh, &sess.terrain, kFixedDt);
                    sess.verifiedDopplerCaptures += dopSess.dopplerTargetsCaught;
                }
                break;
            }
        }
        for (size_t ci = 0u; ci < sess.emdChallengeCourses.size(); ++ci)
        {
            if (ClassifyCourseRuleMode(sess.emdChallengeCourses[ci]) == ChallengeRuleMode::CheckpointTimer &&
                !sess.emdChallengeCourses[ci].checkpoints.empty())
            {
                RaceCourse cpCourse = sess.emdChallengeCourses[ci];
                RaceSession cpSess;
                InitRaceSession(&cpSess, cpCourse, 0.0f);
                const RaceCheckpointGate& g0 = cpCourse.checkpoints[0];
                const Vec3f p0 = {g0.center.x - g0.forwardNormal.x * 4.0f, g0.center.y, g0.center.z - g0.forwardNormal.z * 4.0f};
                const Vec3f p1 = {g0.center.x + g0.forwardNormal.x * 4.0f, g0.center.y, g0.center.z + g0.forwardNormal.z * 4.0f};
                if (StepRaceSession(&cpSess, cpCourse, p0, p1, g0.headingYawRad, kFixedDt) > 0u &&
                    cpSess.lastTimeBonusAddedSec > 0.0f)
                {
                    ++sess.verifiedCpTimerBonuses;
                }
                break;
            }
        }
        for (size_t ci = 0u; ci < sess.emdChallengeCourses.size(); ++ci)
        {
            if (ClassifyCourseRuleMode(sess.emdChallengeCourses[ci]) == ChallengeRuleMode::KnockOut &&
                sess.emdChallengeCourses[ci].checkpoints.size() >= 2u)
            {
                RaceCourse koCourse = sess.emdChallengeCourses[ci];
                RaceSession koSess;
                InitRaceSession(&koSess, koCourse, 0.0f);
                AiRacePack koPack;
                InitAiRacePack(&koPack, koCourse, nullptr, sess.vehCatalog, nullptr, 3u, nullptr, nullptr);
                koSess.checkpointsCleared = 1u;
                koSess.nextGateIndex = 1u;
                for (uint32_t ai = 0u; ai + 1u < koPack.activeCount; ++ai)
                {
                    koPack.opponents[ai].raceSession.checkpointsCleared = 1u;
                    koPack.opponents[ai].raceSession.nextGateIndex = 1u;
                }
                StepChallengeAiRules(&koSess, koCourse, &koPack, sess.vehState, nullptr, kFixedDt);
                sess.verifiedKnockOutElims += koSess.knockOutEliminatedCount;
                break;
            }
        }

        // Restore clean showcase starting grid for Phase 2 drive_start -> Phase 3 drive_active!
        ActivatePlayableEvent(r, sess, launchEventIdx, &initialSpawnPos, &spawnYaw);
        InitStuntTracker(&sess.stuntTracker);
    }

    // ---- Stage R2a + R2b Automated Shaders, World Collectibles, SDX Voiceover & 10-Slot Race Editor Burst ----
    if (!interactivePlay)
    {
        const PlayerProfileSave savedCiProfile = sess.profileSave;
        const CustomRaceEditorState savedCiEditor = sess.menuState.editor;

        // 1. Offshore Shack Free-Roam Livery Wreck and Fuel Barrel pass.
        ActivatePlayableEvent(r, sess, offshoreShackEventIdx, nullptr, nullptr);
        sess.hasRaceCourse = false;

        // Ensure an uncollected Livery POI is directly inside the camera cone for GPU verification.
        VehicleLiveryInfo tempPoiLivery;
        bool pushedTempLivery = false;
        {
            LiveryWreckPoiTarget probeWrecks[kMaxLiveryWrecksPerFrame] = {};
            if (GatherNearbyLiveryWreckTargets(sess, sess.chaseCam.eye, probeWrecks, kMaxLiveryWrecksPerFrame) == 0u)
            {
                tempPoiLivery.hubName = "YellowStone";
                tempPoiLivery.hubNameCrc = ConstZounaNameId("YellowStone");
                tempPoiLivery.isPoi = true;
                tempPoiLivery.worldPos = {
                    sess.vehState.position.x + sess.vehState.forward.x * 26.0f - sess.vehState.left.x * 6.5f,
                    sess.vehState.position.y,
                    sess.vehState.position.z + sess.vehState.forward.z * 26.0f - sess.vehState.left.z * 6.5f,
                };
                SampleTerrainHeight(sess.terrain, tempPoiLivery.worldPos.x, tempPoiLivery.worldPos.z,
                                    &tempPoiLivery.worldPos.y, nullptr, nullptr);
                sess.careerCatalog.vehicleLiveries.push_back(tempPoiLivery);
                pushedTempLivery = true;
            }
        }
        // Drive over the nearest fuel barrel of the generator; the profile stays as it is.
        {
            constexpr Vec3f kProbeBarrel = {-50518.0f, 787.5f, -30125.0f}; // one the generator puts near the camp
            sess.props.Update(kProbeBarrel);
            std::vector<uint32_t> gone; // nobody drives here
            const FuelDrumsTaken found = sess.props.CollectBarrels(kProbeBarrel, 0.0f, &gone);
            LOG("PROPS: %u barrels collected, their list put right in %u us\n", static_cast<unsigned>(found.drums),
                static_cast<unsigned>(sess.props.CollectMicros()));
            sess.totalFuelBarrelsCollected += found.drums;
            if (found.fuel > 0u)
                sess.notices.Queue(MakeFuelNotice(found.fuel, sess.profileSave.totalFuel + found.fuel));
            UpdateSectors(sess, sess.vehState.position, sess.chaseCam.eye);
            sess.usa1Streamer.UploadActiveSectorsToGxm(r);
        }

        StepMusic(sess, kFixedDt);
        DrawIngameFrame(r, rz, sess, kFixedDt, nullptr); // the camp with the wreck and its mist cards

        // 2. GPU-verify Special-Race Tornado (`tornado.vhl/phl`), Skidmarks (`decal.vhl/phl`), & Screen FX (`sfx.phl`).
        {
            InitWeatherDaylight(&sess.weatherState, WeatherPreset::SunsetHaze, 17.0f); // Sun 11 degrees high, it sets at 18 h
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
            // Aim camera directly toward the low sunset sun with the tornado funnel in view
            const Vec3f sunDir = sess.weatherOut.light.sunDir;
            const float sunYaw = std::atan2(sunDir.x, sunDir.z);
            const VehicleModel* r2Model = GetActivePlayerModel(sess);
            InitVehicleState(&sess.vehState, r2Model, sess.vehState.position, sunYaw, &TerrainQueryCallback, &sess.terrain);
            sess.vehState.speedMps = 22.0f;
            sess.vehState.speedKmh = 79.2f;
            sess.vehState.dirtiness = 0.65f;
            std::fill(std::begin(sess.vehState.retail.dirt), std::end(sess.vehState.retail.dirt), 0.65f);
            sess.vehState.damageNormalized = sess.vehState.retail.damage[0] = 0.35f;
            InitChaseCamera(&sess.chaseCam, sess.vehState);
            StepSessionCamera(sess);


            SplashScreenForCheck(sess);

            const Vec3f tornadoPos = {
                sess.vehState.position.x + sess.vehState.forward.x * 135.0f,
                sess.vehState.position.y,
                sess.vehState.position.z + sess.vehState.forward.z * 135.0f,
            };
            InitDisasterAnimState(&sess.disasterState, SpecialRaceDisasterKind::Tornado, tornadoPos);
            StepDisasterAnimState(&sess.disasterState, sess.vehState.position, sess.vehState.forward, kFixedDt);
            // The player camera looks down at the vehicle and would leave the sun above the picture
            const Vec3f eye = sess.chaseCam.eye;
            SetFixedChaseCamera(&sess.chaseCam, eye, {eye.x + sunDir.x, eye.y + sunDir.y, eye.z + sunDir.z},
                                sess.chaseCam.fovDeg);
            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
            InitDisasterAnimState(&sess.disasterState, SpecialRaceDisasterKind::None, tornadoPos);
            ResetScreenEffects(&sess.screenEffects);
        }

        // 3. Exercise 10-slot Free-Roam Race Editor checkpoint placement + 'FSV1' v4 save/load round-trip.
        {
            PlayerProfileSave v4TestProf = savedCiProfile;
            v4TestProf.fuelDrumsCollected = 1u;
            CustomRaceEditorState edTest = {};
            edTest.ruleMode = ChallengeRuleMode::CareerCheckpoint;
            BeginFreeRoamEditorPlacement(edTest, 0, sess.vehState.position);
            for (int wp = 1; wp <= 4; ++wp)
            {
                const Vec3f dropPt = {
                    sess.vehState.position.x + static_cast<float>(wp) * 32.0f,
                    sess.vehState.position.y,
                    sess.vehState.position.z + static_cast<float>(wp) * 18.0f,
                };
                DropFreeRoamEditorCheckpoint(edTest, dropPt);
            }
            sess.menuState.editor = edTest;
            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
            if (FinalizeFreeRoamEditorToProfile(edTest, v4TestProf))
            {
                RaceCourse builtCustom;
                PlayableEvent builtEv;
                if (BuildCustomRaceCourseFromProfileSlot(v4TestProf, 0u, sess.careerCatalog,
                                                         &builtCustom, &builtEv,
                                                         &TerrainHeightOnlyCallback, &sess.terrain))
                {
                    sess.verifiedEditorCustomGates = builtCustom.GatesPerLap();
                }
            }
        }

        if (pushedTempLivery && !sess.careerCatalog.vehicleLiveries.empty())
            sess.careerCatalog.vehicleLiveries.pop_back();
        sess.profileSave = savedCiProfile;
        sess.menuState.editor = savedCiEditor;
        sess.notices.Clear();
        BuildCompass(sess);

        // Restore clean showcase starting grid for Phase 2 drive_start -> Phase 3 drive_active!
        ActivatePlayableEvent(r, sess, launchEventIdx, &initialSpawnPos, &spawnYaw);
        InitStuntTracker(&sess.stuntTracker);
    }
    sess.weatherState.dynamicCycleEnabled = true;
    sess.weatherState.timeScaleHoursPerSec = 0.15f; // Gentle live clock progression (9 game min / real sec)

    if (!interactivePlay)
        sess.menuState.screen = MenuScreen::InGame; // The music asks

    // ---- Phase 2: In-Game Starting Line (150 frames automated; skipped directly into play if interactive) ----
    // The test drive has to reach the finish in 360 frames: from the start line, not from the last place of the grid
    if (!interactivePlay && sess.hasRaceCourse && sess.aiRacePack.activeCount > 0u)
    {
        InitVehicleState(&sess.vehState, GetActivePlayerModel(sess), sess.activeCourse.startPos, spawnYaw, &TerrainQueryCallback, &sess.terrain);
        InitChaseCamera(&sess.chaseCam, sess.vehState, sess.chaseCam.retail.view);
    }
    IngameFrameStats startFrameStats = {};
    for (int f = 0; (!interactivePlay && f < 150); ++f)
    {
        const uint64_t frameStartUs = platform::GetProcessTimeMicros();
        platform::PollPadState(&pad);
        platform::stubs::UpdateDirectSound(kFixedDt);
        if (allowInteractive && HasPadInteraction(pad))
        {
            interactivePlay = true;
            break;
        }

        StepWeatherDaylight(&sess.weatherState, kFixedDt);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);
        StepFallingWeather(sess, kFixedDt);

        StepVehicleSounds(sess, kFixedDt);
        StepMusic(sess, kFixedDt);

        StepSessionCamera(sess);
        DrawIngameFrame(r, rz, sess, kFixedDt, &startFrameStats);

        if (f == 20)
        {
            EmitDriveProbes("drive_start", sess);
            LOG("INGAME SHOW drive_start\n");
        }
        const uint64_t elapsedUs = platform::GetProcessTimeMicros() - frameStartUs;
        if (elapsedUs < 16667ull)
            platform::SleepMicros(static_cast<uint32_t>(16667ull - elapsedUs));
    }

    // ---- Phase 3: Active In-Game Driving along GwRoad_Z / Terrain (360 frames automated, active screenshot mid-race) ----
    float roadCursorMeters = sess.activeRoadStartMeters;
    float peakSpeedKmh = 0.0f;
    int32_t peakGear = 1;
    IngameFrameStats activeFrameStats = {};

    for (int f = 0; (!interactivePlay && f < 360); ++f)
    {
        const uint64_t frameStartUs = platform::GetProcessTimeMicros();
        platform::PollPadState(&pad);
        platform::stubs::UpdateDirectSound(kFixedDt);
        if (allowInteractive && HasPadInteraction(pad))
        {
            interactivePlay = true;
            break;
        }

        // Smoothly transition into warm 18:00 Golden Hour sunset so drive_active (~f=110) showcases sunset glow & bloom.
        if (f == 30)
            SetWeatherPreset(&sess.weatherState, WeatherPreset::SunsetHaze, 1.2f, true);

        StepWeatherDaylight(&sess.weatherState, kFixedDt);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);

        // Closed-loop project vehicle position onto activeRoadIndex so targetPt stays 11 m ahead on centerline
        // (never drifting ahead during launch/jumps or cutting across S-curve chords past checkpoint gates).
        const uint32_t driveRoadIdx = (!sess.terrain.roads.empty() && sess.activeRoadIndex < sess.terrain.roads.size())
            ? sess.activeRoadIndex
            : 0u;
        if (!sess.terrain.roads.empty() && driveRoadIdx < sess.terrain.roads.size())
        {
            const RoadPolyline& rd = sess.terrain.roads[driveRoadIdx];
            float bestDistSq = 1.0e30f;
            float bestArc = roadCursorMeters;
            float cumArc = 0.0f;
            for (size_t si = 0u; si + 1u < rd.points.size(); ++si)
            {
                const Vec3f& a = rd.points[si];
                const Vec3f& b = rd.points[si + 1u];
                const float abx = b.x - a.x;
                const float abz = b.z - a.z;
                const float segLenSq = abx * abx + abz * abz;
                const float segLen = std::sqrt(segLenSq + (b.y - a.y) * (b.y - a.y));
                if (cumArc + segLen >= roadCursorMeters - 12.0f && cumArc <= roadCursorMeters + 45.0f)
                {
                    float t = 0.0f;
                    if (segLenSq > 1.0e-5f)
                    {
                        t = ((sess.vehState.position.x - a.x) * abx + (sess.vehState.position.z - a.z) * abz) / segLenSq;
                        if (t < 0.0f) t = 0.0f;
                        if (t > 1.0f) t = 1.0f;
                    }
                    const float px = a.x + abx * t;
                    const float pz = a.z + abz * t;
                    const float dx = sess.vehState.position.x - px;
                    const float dz = sess.vehState.position.z - pz;
                    const float dSq = dx * dx + dz * dz;
                    if (dSq < bestDistSq)
                    {
                        bestDistSq = dSq;
                        bestArc = cumArc + segLen * t;
                    }
                }
                cumArc += segLen;
            }
            if (bestArc > roadCursorMeters - 4.0f)
                roadCursorMeters = bestArc;
        }
        else
        {
            const float stepAdv = (sess.vehState.speedMps > 2.0f ? sess.vehState.speedMps : 8.0f) * kFixedDt;
            roadCursorMeters += stepAdv;
        }

        Vec3f targetPt = sess.vehState.position;
        Vec3f lookPt = sess.vehState.position;
        if (!SampleRoadCenterline(sess.terrain, driveRoadIdx, roadCursorMeters + 10.0f, &targetPt, nullptr))
        {
            targetPt.x += std::sin(spawnYaw) * 20.0f;
            targetPt.z += std::cos(spawnYaw) * 20.0f;
        }
        if (!SampleRoadCenterline(sess.terrain, driveRoadIdx, roadCursorMeters + 22.0f, &lookPt, nullptr))
        {
            lookPt.x = targetPt.x + std::sin(spawnYaw) * 20.0f;
            lookPt.z = targetPt.z + std::cos(spawnYaw) * 20.0f;
        }
        Vec3f activeGatePt = {};
        if (sess.hasRaceCourse && GetActiveRaceWaypoint(sess.raceSession, sess.activeCourse, &activeGatePt))
        {
            const float gdx = activeGatePt.x - sess.vehState.position.x;
            const float gdz = activeGatePt.z - sess.vehState.position.z;
            const float gDist = std::sqrt(gdx * gdx + gdz * gdz);
            if (gDist < 22.0f)
            {
                const float w = 1.0f - (gDist / 22.0f) * 0.5f;
                targetPt.x = targetPt.x * (1.0f - w) + activeGatePt.x * w;
                targetPt.z = targetPt.z * (1.0f - w) + activeGatePt.z * w;
            }
        }
        VehicleInput vInput = ComputeAutopilotInput(sess.vehState, targetPt, lookPt, 112.0f);

        const Vec3f prevVehPos = sess.vehState.position;
        const RetailSurfaceSource surfaces = SessionSurfaces(sess);
        const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);

        // Stage E8b showcase: launch aimed directly toward the next road/gate chord at f=102 (~0.6 s, ~12 m jump),
        // landing right on the highway centerline at ~f=131 so StuntHUD flashes on screen at drive_active (f=135)
        // without overshooting the Boysen Canyon curve!
        if (f == 102 && sess.vehState.speedKmh >= 30.0f)
        {
            Vec3f jumpAim = targetPt;
            SampleRoadCenterline(sess.terrain, driveRoadIdx, roadCursorMeters + 13.0f, &jumpAim, nullptr);
            const float jdx = jumpAim.x - sess.vehState.position.x;
            const float jdz = jumpAim.z - sess.vehState.position.z;
            const float jLen = std::sqrt(jdx * jdx + jdz * jdz);
            const float horizSpd = std::min(std::max(sess.vehState.speedMps, 18.0f), 22.5f);
            if (jLen > 1.0f)
            {
                const float ux = jdx / jLen;
                const float uz = jdz / jLen;
                sess.vehState.headingRad = std::atan2(ux, uz);
                sess.vehState.velocity.x = ux * horizSpd;
                sess.vehState.velocity.z = uz * horizSpd;
            }
            const float slopeVy = (jLen > 1.0f)
                ? std::max(0.0f, ((jumpAim.y - sess.vehState.position.y) / jLen) * horizSpd)
                : std::max(0.0f, sess.vehState.forward.y * horizSpd);
            sess.vehState.velocity.y = slopeVy + 4.5f; // Enough to lift long-travel suspension off the ground
            sess.vehState.position.y += 0.14f;
            for (uint32_t w = 0u; w < kVehicleWheelCount; ++w)
                sess.vehState.wheelGrounded[w] = false;
        }
        StepSessionVehicles(sess, vInput, computerVehicles, kFixedDt);
        StepStuntTracker(&sess.stuntTracker, sess.vehState, kFixedDt);
        StepDisaster(sess, kFixedDt);
        StepSessionCamera(sess);
        StepFallingWeather(sess, kFixedDt);

        StepSessionEffects(sess, surfaces, kFixedDt);
        StepSessionPilots(sess, kFixedDt);

        if (sess.hasRaceCourse)
        {
            StepRaceSession(
                &sess.raceSession, sess.activeCourse, prevVehPos, sess.vehState.position,
                sess.vehState.headingRad, kFixedDt);
            if (sess.aiRacePack.initialized)
            {
                StepChallengeAiRules(&sess.raceSession, sess.activeCourse, &sess.aiRacePack,
                                     sess.vehState, &sess.terrain, kFixedDt);
                EvaluateRaceStandings(sess.aiRacePack, sess.activeCourse, sess.vehState, sess.raceSession,
                                      &sess.aiRacePack.standings);
            }
            if (sess.raceSession.phase == RacePhase::Finished && !sess.raceCompletionRecorded)
            {
                sess.raceCompletionRecorded = true;
                ReportLoad("race finished");
                ReportLakeBed("race finished", sess.ground.Stats());
                const PlayableEvent& done = sess.playableEvents[sess.activeEventIdx];
                uint32_t fuel[3];
                RaceFuelOfEvent(sess.careerCatalog, done, fuel);
                RecordRaceResult(&sess.profileSave, done, !sess.aiRacePack.initialized || sess.aiRacePack.standings.playerRank <= 1u,
                                 sess.raceSession.finishTimeSec, sess.menuState.selectedDifficulty, fuel);
                if (SavePlayerProfileToFile(sess.profileSavePath.c_str(), sess.profileSave))
                {
                    PlayerProfileSave checkLoad;
                    sess.profileSaveVerified = LoadPlayerProfileFromFile(sess.profileSavePath.c_str(), &checkLoad) &&
                                               (checkLoad.totalFuel == sess.profileSave.totalFuel) &&
                                               !checkLoad.records.empty();
                }
            }
        }

        if (sess.usa1Streamer.IsOpen() && (f % 30) == 0)
        {
            UpdateSectors(sess, sess.vehState.position, sess.vehState.position);
            sess.usa1Streamer.UploadActiveSectorsToGxm(r);
        }

        StepVehicleSounds(sess, kFixedDt);
        StepMusic(sess, kFixedDt);

        if (sess.vehState.speedKmh > peakSpeedKmh)
            peakSpeedKmh = sess.vehState.speedKmh;
        if (sess.vehState.gear > peakGear)
            peakGear = sess.vehState.gear;

        DrawIngameFrame(r, rz, sess, kFixedDt, &activeFrameStats);

        // Trigger drive_active screenshot mid-race (~f=135) once the boosted player pulls clear of trailing AI
        // while Navigator3dHUD GPS chevrons, AI leaders, boost flames, & dust are live!
        if (f == 135)
        {
            EmitDriveProbes("drive_active", sess);
            LOG("INGAME SHOW drive_active\n");
        }

        if (f == 350)
        {
            const float dx = sess.vehState.position.x - initialSpawnPos.x;
            const float dy = sess.vehState.position.y - initialSpawnPos.y;
            const float dz = sess.vehState.position.z - initialSpawnPos.z;
            const float distMeters = std::sqrt(dx * dx + dy * dy + dz * dz);
            const float maxWheelSpin = std::fabs(sess.vehState.wheelSpinRad[0]) > std::fabs(sess.vehState.wheelSpinRad[2])
                ? std::fabs(sess.vehState.wheelSpinRad[0])
                : std::fabs(sess.vehState.wheelSpinRad[2]);
            const AudioTelemetry audTel = sess.audioDriver.GetTelemetry();
            const uint32_t usa1Loads = sess.usa1Streamer.telemetry().totalStreamedMeshLoads +
                                       sess.usa1Streamer.telemetry().totalStreamedBitmapLoads +
                                       sess.usa1Streamer.telemetry().totalSubArchiveLoads;
            const uint32_t totalWorldDraws =
                activeFrameStats.worldStats.submeshesQueued + activeFrameStats.streamedWorldDraws;

            // Format via guest newlib snprintf -> "%s" so Vita3K's HLE sceClibPrintf never drops leading %f args.
            char metricBuf[240] = {};
            std::snprintf(metricBuf, sizeof(metricBuf),
                          "INGAME METRIC speed_kmh=%.2f peak_kmh=%.2f dist_m=%.2f gear=%d wheel_spin=%.2f "
                          "world_submeshes=%u veh_submeshes=%u gxm_errors=%u",
                          static_cast<double>(sess.vehState.speedKmh),
                          static_cast<double>(peakSpeedKmh),
                          static_cast<double>(distMeters),
                          static_cast<int>(peakGear),
                          static_cast<double>(maxWheelSpin),
                          static_cast<unsigned>(totalWorldDraws),
                          static_cast<unsigned>(activeFrameStats.vehicleSubmeshes),
                          static_cast<unsigned>(g_queueDrawErrors));
            LOG("%s\n", metricBuf);

            char e4bBuf[240] = {};
            std::snprintf(e4bBuf, sizeof(e4bBuf),
                          "INGAME METRIC cp_cleared=%u shared_mats=%u usa1_streamed=%u usa1_courses=%u "
                          "emd_courses=%u rtc_seqs=%u audio_frames=%llu audio_peak=%d",
                          static_cast<unsigned>(sess.raceSession.checkpointsCleared),
                          static_cast<unsigned>(sess.sharedCatalog.materialCount()),
                          static_cast<unsigned>(usa1Loads),
                          static_cast<unsigned>(sess.extractedUsa1Courses),
                          static_cast<unsigned>(sess.extractedEmdCourses),
                          static_cast<unsigned>(sess.totalRtcSequences),
                          static_cast<unsigned long long>(audTel.totalFramesMixed),
                          static_cast<int>(audTel.peakAbsSample));
            LOG("%s\n", e4bBuf);

            char e5Buf[240] = {};
            std::snprintf(e5Buf, sizeof(e5Buf),
                          "INGAME METRIC e5_events=%u e5_hubs=%u usa1_recenter=%u weather_particles=%u "
                          "profile_saved=%u profile_stars=%u profile_fuel=%u",
                          static_cast<unsigned>(sess.playableEvents.size()),
                          static_cast<unsigned>(sess.careerCatalog.hubs.size()),
                          static_cast<unsigned>(sess.usa1TerrainRecenterCount),
                          static_cast<unsigned>(sess.peakWeatherParticlesDrawn),
                          static_cast<unsigned>(sess.profileSaveVerified ? 1u : 0u),
                          static_cast<unsigned>(sess.profileSave.totalStars),
                          static_cast<unsigned>(sess.profileSave.totalFuel));
            LOG("%s\n", e5Buf);

            char e6Buf[240] = {};
            std::snprintf(e6Buf, sizeof(e6Buf),
                          "INGAME METRIC e6_veh_specs=%u e6_veh_colors=%u e6_ai_racers=%u e6_ai_drawn=%u "
                          "e6_player_rank=%u e6_total_racers=%u e6_hub_traffic=%u e6_world_colliders=%u "
                          "e6_veh_collisions=%u",
                          static_cast<unsigned>(sess.vehSpecDb.entries.size()),
                          static_cast<unsigned>(sess.vehSpecDb.totalColorCount),
                          static_cast<unsigned>(sess.aiRacePack.activeCount),
                          static_cast<unsigned>(sess.peakAiVehiclesDrawn),
                          static_cast<unsigned>(sess.aiRacePack.standings.playerRank),
                          static_cast<unsigned>(sess.aiRacePack.standings.totalRacers),
                          static_cast<unsigned>(sess.peakHubTrafficActive),
                          static_cast<unsigned>(sess.physicWorld.colliders.size() + sess.usa1PhysicWorld.colliders.size()),
                          static_cast<unsigned>(sess.totalVehicleCollisionHits));
            LOG("%s\n", e6Buf);

            const postfx::Stats& pfxStats = postfx::GetStats();
            char e7Buf[240] = {};
            std::snprintf(e7Buf, sizeof(e7Buf),
                          "INGAME METRIC nav3d_chevrons=%u nav_route_points=%u postfx_passes=%u "
                          "veh_particles=%u ui_slots=%u",
                          static_cast<unsigned>(sess.peakNav3dChevrons),
                          static_cast<unsigned>(sess.peakGpsRoutePoints),
                          static_cast<unsigned>(pfxStats.fxPassCount),
                          static_cast<unsigned>(sess.peakVehicleParticles),
                          static_cast<unsigned>(sess.uiAtlas.resolvedSlotCount));
            LOG("%s\n", e7Buf);
            LOG("INGAME METRIC wheel_fx_step_us=%u wheel_fx_dropped=%u wheel_trails=%u\n",
                static_cast<unsigned>(sess.effectsUs / std::max(1u, sess.effectsSteps)),
                static_cast<unsigned>(sess.effects.dropped), static_cast<unsigned>(sess.effects.skids.liveCount));
            LOG("INGAME METRIC debris_thrown=%u debris_draws=%u\n", static_cast<unsigned>(sess.debrisThrown),
                static_cast<unsigned>(sess.peakDebrisDraws));

            char e8Buf[256] = {};
            std::snprintf(e8Buf, sizeof(e8Buf),
                          "INGAME METRIC e8_pilots_drawn=%u e8_pilot_submeshes=%u e8_veh_categories=%u "
                          "e8_env_cubemap=%u e8_challenge_courses=%u e8_stunt_jumps=%u "
                          "e8_helico_draws=%u e8_mode_rules=%u",
                          static_cast<unsigned>(sess.peakPilotsDrawn),
                          static_cast<unsigned>(sess.totalPilotSubmeshesDrawn),
                          static_cast<unsigned>(sess.categoryVehBank.openCategoryCount()),
                          static_cast<unsigned>(sess.sharedEnvCube.loaded ? 1u : 0u),
                          static_cast<unsigned>(sess.extractedChallengeCourses),
                          static_cast<unsigned>(sess.stuntTracker.totalJumpsCompleted),
                          static_cast<unsigned>(sess.peakHelicoDraws),
                          static_cast<unsigned>(sess.verifiedDopplerCaptures + sess.verifiedCpTimerBonuses + sess.verifiedKnockOutElims));
            LOG("%s\n", e8Buf);

            uint32_t tabsRenderedCount = 0u;
            for (uint32_t tb = 0u; tb < static_cast<uint32_t>(MenuTab::Count); ++tb)
            {
                if ((sess.menuTabsRenderedMask & (1u << tb)) != 0u)
                    ++tabsRenderedCount;
            }
            char e9Buf[256] = {};
            std::snprintf(e9Buf, sizeof(e9Buf),
                          "INGAME METRIC e9_trtext=%u e9_ui_icons=%u e9_menu_tabs=%u "
                          "e9_lod1_veh=%u e9_bonus_vehs=%u",
                          static_cast<unsigned>(sess.trText.Count()),
                          static_cast<unsigned>(sess.uiIconsResolved),
                          static_cast<unsigned>(tabsRenderedCount),
                          static_cast<unsigned>(sess.lod1ShowcaseActive ? 1u : 0u),
                          static_cast<unsigned>(sess.bonusVehiclesIndexed));
            LOG("%s\n", e9Buf);
            LOG("INGAME METRIC menu_views=%u menu_missing=%u menu_stage_draws=%u\n", static_cast<unsigned>(sess.menuViewsDrawn),
                static_cast<unsigned>(sess.menuMissing), static_cast<unsigned>(sess.menuStageDraws));

            LOG("INGAME METRIC props=%u props_parts=%u props_meshes=%u props_mesh_kb=%u props_draws=%u props_tris=%u\n",
                static_cast<unsigned>(sess.peakProps.objects), static_cast<unsigned>(sess.peakProps.parts),
                static_cast<unsigned>(sess.peakProps.meshes), static_cast<unsigned>(sess.peakProps.meshBytes / 1024u),
                static_cast<unsigned>(sess.peakProps.draws), static_cast<unsigned>(sess.peakProps.triangles));

            LOG("INGAME METRIC veg_draws=%u veg_tris=%u veg_plants=%u veg_update_us=%u veg_dropped=%u\n",
                static_cast<unsigned>(sess.peakVegetation.draws), static_cast<unsigned>(sess.peakVegetation.triangles),
                static_cast<unsigned>(sess.peakVegetation.plants),
                static_cast<unsigned>(sess.peakVegetation.updateMicros),
                static_cast<unsigned>(sess.peakVegetation.dropped));

            char r1Buf[256] = {};
            std::snprintf(r1Buf, sizeof(r1Buf),
                          "INGAME METRIC r1_playable_vehs=%u r1_hub_spawns=%u r1_hud_sprites=%u "
                          "r1_water_draws=%u r1_subarch_tex=%u "
                          "r1_trophies_def=%u r1_doppler_zones=%u r1_rtc_cutscenes=%u",
                          static_cast<unsigned>(GetSelectableVehicleCount(sess)),
                          static_cast<unsigned>(sess.hubCampSpawns.size()),
                          static_cast<unsigned>(sess.uiAtlas.resolvedHudCount),
                          static_cast<unsigned>(sess.peakWaterDraws),
                          static_cast<unsigned>(sess.peakSubArchiveTextures),
                          static_cast<unsigned>(sess.careerCatalog.trophies.size()),
                          static_cast<unsigned>(sess.careerCatalog.CountRadarTrucks()),
                          static_cast<unsigned>(sess.totalRtcCutscenesPlayed));
            LOG("%s\n", r1Buf);

            char r2Buf[256] = {};
            std::snprintf(r2Buf, sizeof(r2Buf),
                          "INGAME METRIC r2_shadow_draws=%u r2_skid_draws=%u "
                          "r2_screen_fx=%u r2_disaster_draws=%u "
                          "r2_fuel_barrels=%u r2_livery_wrecks=%u "
                          "r2_editor_gates=%u",
                          static_cast<unsigned>(sess.peakShadowCasterDraws),
                          static_cast<unsigned>(sess.peakSkidDecalDraws),
                          static_cast<unsigned>(sess.peakScreenFxDraws),
                          static_cast<unsigned>(sess.peakDisasterDraws),
                          static_cast<unsigned>(sess.totalFuelBarrelsCollected),
                          static_cast<unsigned>(sess.peakLiveryWreckDraws),
                          static_cast<unsigned>(sess.verifiedEditorCustomGates));
            LOG("%s\n", r2Buf);
            LOG("INGAME METRIC world_billboards=%u\n", static_cast<unsigned>(sess.peakWorldBillboards));
        }
        const uint64_t elapsedUs = platform::GetProcessTimeMicros() - frameStartUs;
        if (elapsedUs < 16667ull)
            platform::SleepMicros(static_cast<uint32_t>(16667ull - elapsedUs));
    }

    // Reference-pose capture mode (tools/run_refviews.sh): active ONLY while `ux0:data/fuelgx/refviews.txt` is staged.
    // One command per line, '#' starts a comment:
    //   time <hour> [weather]                              time of day for the following poses, and a WeatherPreset by number (0 = clear; 7 = that of the place)
    //   bright <0.5..2>                                    the brightness option for the following poses
    //   show <0..4> <scale>                                picture = scale x HDR scene (1), exposure (2) , bloom (3) or shadow atlas (4); 0 = normal
    //   pose <name> <x> <z> <yawRad>                       chase camera behind the parked starter buggy
    //   cam  <name> <x> <z> <yawRad> <eye xyz> <target xyz> <fovYDeg>   the same with an exact camera
    //   vehicle <MESH_ID name | index | none>              player vehicle of the following poses
    //   traffic <s>                                        free-ride traffic of the next pose after this time
    //   dust <m/s>                                         the next pose at this speed: wheel dust after a second, radial blur
    //   vistas <0|1>                                       all vista points count as found for the following poses, or none
    //   splash                                             mud, water and dirt on the screen in the next pose
    //   body <origin xyz> <forward xyz> <up xyz> <wheel travel FL FR RL RR> <steerRad>   exact chassis for the next pose
    //   via  <x> <z>                                       a point the next run passes between its two ends
    //   race <n> <gate>                                    the countdown of career race CR<n> at this gate; 0 0: free ride
    //   fall <s>                                           the falling scenery of that race so long after its start; < 0: it stands
    //   window <x0> <x1> <z0> <z1>                         in the next races "pixcount 1" counts only while the player's vehicle is
    //                                                      in this rectangle; 0 0 0 0: everywhere
    //   putback <s>                                        the film of the way back onto the track at that moment over the next pictures; < 0: none
    //   flight <name> [s]                                  the race start flight of the race of "gate" (after "gate 0 0":
    //                                                      the flight to a heliport): a picture, or all of it timed
    //   pin  <x> <z>                                       pins the target of the free-ride GPS on the map there
    //   flyby <seed> <s>                                   the F14 starts with the next drive, or stands in the next cam as after <s>
    //   run  <name> <x0> <z0> <x1> <z1> <m/s>              slides the parked vehicle over the map (no physics), world streaming; logs "REFVIEW RUN"
    //                                                      (CPU ms) and slow frames, writes refview_run_<name>.csv
    //   tour <name> <x0> <z0> <x1> <z1> <m/s>              the same, but driven: physics, contacts, traffic, particles, sound; slower
    //                                                      in bends; also logs "REFVIEW TOUR"
    //   measure <frames> <part>...                         (perf.cfg) every following pose is then measured with the whole game
    //                                                      frame, once per word: "all" = nothing left out, else that part left out
    //   realtime 1 [fps]                                   tour, race and switch advance by the time that really passed, at
    //                                                      no more than so many frames a second
    //   switch <name> <frames> <quality>...                the quality setting changes while the car drives, as from the menu
    //   race <name> <frames> [event]                       a race with its computer drivers, the player's vehicle driven like theirs
    //                                                      (frames 0: to the finish; event: a number, CR<n> or a name without
    //                                                      spaces, else the first one; a name starting with "emd": the first one of a script); logs
    //                                                      checkpoints and times
    //   jump <name> <event>|camp<n>                        as from the map: to an event by its number, or to the camp of a hub
    //   state <name>                                       logs clocks and memory (perf.cfg)
    //   drive <name> <x> <z> <yawRad> <s> <throttle> <steer> <brake after s> <side view 0|1>   real drive with physics; logs "REFVIEW DRIVE", its last moment is a picture
    // Per pose: stream the world of the place in (log "REFVIEW STREAM <name> ..."), settle, log "REFVIEW SHOW <name>",
    // hold for the window screenshot, log "REFVIEW STATS <name> ...".
    //   start [saved | views]                              only as the first line: a normal start, see above PadScript
    //   play                                               the rest of the list plays the game from the title on (pad_script.h)
    if (!isAutomatedRun && refviews && !playStart)
    {
        if (sess.usePlayerVehSlot && sess.starterBuggyPlayableIdx >= 0)
            SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(sess.starterBuggyPlayableIdx));
        ActivatePlayableEvent(r, sess, offshoreShackEventIdx, &initialSpawnPos, &spawnYaw);
        InitWeatherDaylight(&sess.weatherState, WeatherPreset::Clear, 8.85f);
        sess.weatherState.dynamicCycleEnabled = false;
        EvaluateSessionWeather(sess, sess.chaseCam.eye);

        FILE* rf = std::fopen("ux0:data/fuelgx/refviews.txt", "r");
        char line[512];
        float exactBody[14] = {};
        bool hasExactBody = false;
        float dustSpeed = 0.0f, trafficSeconds = 0.0f, flybySeconds = 0.0f;
        bool splash = false;
        Vec3f streamedAt = initialSpawnPos;
        std::vector<Vec3f> via;
        float window[4] = {}; // x from, to, z from, to
        int measureFrames = 0;
        std::vector<std::string> measureParts;
        std::string poseSet; // the values of the last "set" line, which "measure" must not drop
        const bool onConsole = fuelgx_console_diag_active() != 0; // nobody creates the "picture taken" file there
        // One frame of the game as the interactive loop runs it, the player's vehicle standing on the hand brake.
        DriveClock clock;
        flip::Plan flips; // line "flip": the switches that change during the races that follow
        int flipPhase = 0;
        auto gameFrame = [&](uint32_t tick, const VehicleInput& input, const float* fixedCam, bool race) {
            fuelgx::GetFrameGeometryStats(true);
            clock.Next();
            const float raceDt = static_cast<float>(clock.steps) * kFixedDt;
            platform::stubs::UpdateDirectSound(clock.dt);
            StepWeatherDaylight(&sess.weatherState, clock.dt);
            if (race)
                StepRaceWeather(sess);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
            const Vec3f prevPos = sess.vehState.position;
            const RetailSurfaceSource surfaces = SessionSurfaces(sess);
            const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
            for (int step = 0; step < clock.steps; ++step)
            {
                // A test driver steers in every step, as the computer drivers do
                if (!perf::Off(perf::kPhysics))
                    StepSessionVehicles(sess, sess.huntDriver ? DriveHunt(sess, kFixedDt) :
                                        sess.playerDriver ? DrivePlayer(*sess.playerDriver, &sess.vehState) : input,
                                        computerVehicles, kFixedDt);
                if (fixedCam)
                    SetFixedChaseCamera(&sess.chaseCam, {fixedCam[0], fixedCam[1], fixedCam[2]},
                                        {fixedCam[3], fixedCam[4], fixedCam[5]}, fixedCam[6]);
                else
                    StepSessionCamera(sess);
                if (!perf::Off(perf::kEffects))
                {
                    StepDisaster(sess, kFixedDt);
                    StepFallingWeather(sess, kFixedDt);
                    StepSessionEffects(sess, surfaces, kFixedDt);
                }
                StepSessionPilots(sess, kFixedDt);
            }
            if (race && sess.hasRaceCourse)
            {
                const perf::SectionScope part(perf::kSecRules);
                StepRaceSession(&sess.raceSession, sess.activeCourse, prevPos, sess.vehState.position,
                                sess.vehState.headingRad, raceDt);
                if (sess.aiRacePack.initialized)
                {
                    StepChallengeAiRules(&sess.raceSession, sess.activeCourse, &sess.aiRacePack, sess.vehState,
                                         &sess.terrain, raceDt);
                    EvaluateRaceStandings(sess.aiRacePack, sess.activeCourse, sess.vehState, sess.raceSession,
                                          &sess.aiRacePack.standings);
                }
            }
            StepSoundAndStreaming(r, sess, tick, clock.dt, !perf::Off(perf::kSound));
            AllowSubmitAhead();
            DrawIngameFrame(r, rz, sess, clock.dt, nullptr);
        };
        // The last moment of a drive stands still for the screenshot, as for a pose.
        const auto showLastMoment = [&](const char* shown) {
            LOG("REFVIEW SHOW %s\n", shown);
            const std::string shotDone = std::string("ux0:data/fuelgx/refview_shot_") + shown;
            for (int held = 0; held < (onConsole ? 12 : 1800) && !VitaFileExists(shotDone.c_str()); ++held)
                DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
            sceIoRemove(shotDone.c_str());
        };
        while (rf && std::fgets(line, sizeof(line), rf))
        {
            FinishSubmit();
            char name[64] = {};
            float v[10] = {};
            float hour = 0.0f;
            unsigned weather = 0u; // a WeatherPreset, clear when left out; 7: that of the place
            if (std::sscanf(line, " time %f %u", &hour, &weather) >= 1 && weather == static_cast<unsigned>(WeatherPreset::Count))
            {
                InitWeatherDaylight(&sess.weatherState, WeatherPreset::Clear, hour);
                SetWeatherAmounts(&sess.weatherState, WeatherAmounts());
                EvaluateSessionWeather(sess, sess.chaseCam.eye);
                continue;
            }
            if (std::sscanf(line, " time %f %u", &hour, &weather) >= 1 && weather < static_cast<unsigned>(WeatherPreset::Count))
            {
                InitWeatherDaylight(&sess.weatherState, static_cast<WeatherPreset>(weather), hour);
                sess.weatherState.dynamicCycleEnabled = false;
                EvaluateSessionWeather(sess, sess.chaseCam.eye);
                continue;
            }
            if (startViews && std::strncmp(line, "start", 5) == 0)
                continue;
            if (std::sscanf(line, " bright %f", &sess.menuState.options.brightness) == 1)
                continue;
            if (std::sscanf(line, " %63s", name) == 1 && std::strcmp(name, "play") == 0)
            {
                padScript.Start(rf);
                sess.menuState.screen = MenuScreen::TitlePressStart;
                break;
            }
            int show = 0;
            float showScale = 1.0f;
            if (std::sscanf(line, " show %d %f", &show, &showScale) >= 1)
            {
                postfx::Config cfg = postfx::GetConfig();
                cfg.show = static_cast<uint8_t>(show);
                cfg.showScale = showScale;
                postfx::SetConfig(cfg);
                continue;
            }
            int race = 0, raceGate = 0;
            const bool challenge = std::sscanf(line, " challenge %d %d", &race, &raceGate) == 2;
            // In the countdown of CR<race>, or of course <race> of missChallenge.tsc, at this gate
            if (challenge || std::sscanf(line, " gate %d %d", &race, &raceGate) == 2)
            {
                char prefix[16];
                const int length = std::snprintf(prefix, sizeof(prefix), "CR%d-", race);
                uint32_t event = offshoreShackEventIdx;
                for (size_t i = 0u; i < sess.playableEvents.size(); ++i)
                    if (challenge ? sess.playableEvents[i].mode == PlayableEventMode::EmdChallengeRace &&
                                        sess.playableEvents[i].sourceCourseIndex == race
                                  : strncasecmp(sess.playableEvents[i].idName.c_str(), prefix,
                                                static_cast<size_t>(length)) == 0)
                        event = static_cast<uint32_t>(i);
                Vec3f at = {};
                float yaw = 0.0f;
                ActivatePlayableEvent(r, sess, event, &at, &yaw);
                sess.raceSession.nextGateIndex = static_cast<uint32_t>(raceGate);
                LOG("REFVIEW RACE %s gate %d of %u\n", sess.playableEvents[event].idName.c_str(), raceGate,
                    static_cast<unsigned>(sess.raceSession.totalGates));
                streamedAt = {at.x + 1.0e6f, at.y, at.z}; // the next view streams again, for the race and its gate
                continue;
            }
            // "flight <name> <s>": the picture of the race start flight after so long; without a time the whole flight runs
            // in frames of 1/30 s and is timed as a "run". After "gate".
            float flightAt = -1.0f;
            float fallAt = 0.0f;
            if (std::sscanf(line, " putback %f", &g_refPutBack) == 1) // the film of the way back at that moment, < 0: none
                continue;
            if (std::sscanf(line, " fall %f", &fallAt) == 1)
            {
                sess.fallingScenery.Reset(&sess.usa1PhysicWorld);
                sess.fallingScenery.StartAll();
                uint32_t most = 0u, steps = 0u;
                const uint64_t t0 = platform::GetProcessTimeMicros();
                for (float t = 0.0f; t <= fallAt; t += kFixedDt, ++steps)
                {
                    const uint64_t before = platform::GetProcessTimeMicros();
                    sess.fallingScenery.Step(sess.vehState.position, kFixedDt, &sess.usa1PhysicWorld);
                    most = std::max(most, static_cast<uint32_t>(platform::GetProcessTimeMicros() - before));
                    sess.usa1Streamer.StepEffects(kFixedDt, sess.chaseCam.eye);
                }
                LOG("REFVIEW FALL %.2f s, %u steps of %u objects in %u us, longest %u us, %u effects, %u boxes\n", static_cast<double>(fallAt),
                    static_cast<unsigned>(steps), static_cast<unsigned>(sess.fallingScenery.size()),
                    static_cast<unsigned>(platform::GetProcessTimeMicros() - t0), static_cast<unsigned>(most),
                    static_cast<unsigned>(sess.fallingScenery.effects().size()), static_cast<unsigned>(sess.usa1PhysicWorld.movingColliders));
                continue;
            }
            if (std::sscanf(line, " flight %63s %f", name, &flightAt) >= 1)
            {
                if (!(sess.hasRaceCourse ? StartRaceFlight(sess) : StartHeliportFlight(sess)))
                {
                    LOG("FAIL REFVIEW flight %s: no sequence\n", name);
                    continue;
                }
                if (flightAt >= 0.0f)
                {
                    StepRtcCutscene(&sess.rtcPlayer, flightAt, &sess.rtcOut);
                    for (uint32_t tick = 0u; tick < 90u; ++tick)
                    {
                        StepWorldStreaming(r, sess, tick);
                        DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    }
                    const Vec3f& eye = sess.rtcOut.eye;
                    const Vec3f& tgt = sess.rtcOut.target;
                    const Vec3f& chase = sess.chaseCam.eye;
                    const Vec3f& car = sess.vehState.position;
                    LOG("REFVIEW FLIGHT %s eye %.1f %.1f %.1f target %.1f %.1f %.1f fov %.1f chase %.1f %.1f %.1f vehicle %.1f %.1f %.1f\n",
                        name, static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z),
                        static_cast<double>(tgt.x), static_cast<double>(tgt.y), static_cast<double>(tgt.z),
                        static_cast<double>(sess.rtcOut.fovDeg), static_cast<double>(chase.x), static_cast<double>(chase.y),
                        static_cast<double>(chase.z), static_cast<double>(car.x), static_cast<double>(car.y),
                        static_cast<double>(car.z));
                    showLastMoment(name);
                }
                else
                {
                    sess.ground.FillNow();
                    sess.vegetation.FillNow();
                    RunRecorder recorder(name);
                    for (uint32_t tick = 0u; sess.rtcPlayer.active; ++tick)
                    {
                        recorder.Begin();
                        StepRtcCutscene(&sess.rtcPlayer, 1.0f / 30.0f, &sess.rtcOut);
                        WorldStreamingTimes streaming;
                        StepWorldStreaming(r, sess, tick, &streaming);
                        AllowSubmitAhead();
                        DrawIngameFrame(r, rz, sess, 1.0f / 30.0f, nullptr);
                        recorder.End(sess, tick, 0.0f, streaming, RunRecorder::Work());
                    }
                    recorder.Finish();
                }
                StopRtcCutscene(&sess.rtcPlayer);
                continue;
            }
            // "count <name> <s>": the picture of the countdown camera after so long; without a time the three seconds run
            // in frames of 1/30 s and are timed as a "run". After "gate".
            float countAt = -1.0f;
            if (std::sscanf(line, " count %63s %f", name, &countAt) >= 1)
            {
                if (!sess.hasRaceCourse)
                {
                    LOG("FAIL REFVIEW count %s: no race\n", name);
                    continue;
                }
                InitRaceSession(&sess.raceSession, sess.activeCourse, kRaceCountdownSec);
                sess.countCamera = true;
                SettleOnGrid(sess);
                if (countAt >= 0.0f)
                {
                    sess.raceSession.countdownRemainingSec = kRaceCountdownSec - countAt;
                    for (uint32_t tick = 0u; tick < 90u; ++tick)
                    {
                        StepWorldStreaming(r, sess, tick);
                        DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    }
                    ChaseCameraState cam = sess.chaseCam;
                    ApplyRaceCountCamera(sess, &cam);
                    const Vec3f &car = sess.vehState.position, &f = sess.vehState.forward;
                    LOG("REFVIEW COUNT %s eye %.1f %.1f %.1f vehicle %.1f %.1f %.1f forward %.3f %.3f %.3f\n", name,
                        static_cast<double>(cam.eye.x), static_cast<double>(cam.eye.y), static_cast<double>(cam.eye.z),
                        static_cast<double>(car.x), static_cast<double>(car.y), static_cast<double>(car.z),
                        static_cast<double>(f.x), static_cast<double>(f.y), static_cast<double>(f.z));
                    showLastMoment(name);
                }
                else
                {
                    // As in the game: the flight before it, so that the first picture of the count costs what it costs there.
                    if (!StartRaceFlight(sess))
                        LOG("FAIL REFVIEW count %s: no sequence\n", name);
                    sess.ground.FillNow();
                    sess.vegetation.FillNow();
                    RunRecorder recorder(name);
                    uint32_t counted = 0u;
                    for (uint32_t tick = 0u; counted < 90u; ++tick)
                    {
                        recorder.Begin();
                        if (sess.rtcPlayer.active)
                            StepRtcCutscene(&sess.rtcPlayer, 1.0f / 30.0f, &sess.rtcOut);
                        if (!sess.rtcPlayer.active)
                        {
                            if (counted == 0u)
                                LOG("REFVIEW COUNT %s starts at tick %u\n", name, static_cast<unsigned>(tick));
                            sess.raceSession.countdownRemainingSec = kRaceCountdownSec - static_cast<float>(counted++) / 30.0f;
                        }
                        WorldStreamingTimes streaming;
                        StepWorldStreaming(r, sess, tick, &streaming);
                        AllowSubmitAhead();
                        DrawIngameFrame(r, rz, sess, 1.0f / 30.0f, nullptr);
                        recorder.End(sess, tick, 0.0f, streaming, RunRecorder::Work());
                    }
                    StopRtcCutscene(&sess.rtcPlayer);
                    recorder.Finish();
                }
                sess.countCamera = false;
                InitRaceSession(&sess.raceSession, sess.activeCourse, 0.0f);
                continue;
            }
            int used = 0;
            char tuneArg[192] = {};
            if (std::sscanf(line, " set %191s", tuneArg) == 1)
            {
                tune::ClearSegment();
                poseSet = std::strcmp(tuneArg, "default") != 0 ? tuneArg : "";
                if (!tune::SetSegment(poseSet.c_str()))
                    LOG("FAIL REFVIEW set: cannot read '%s'\n", tuneArg);
                continue;
            }
            if (std::sscanf(line, " flipphase %d", &flipPhase) == 1)
                continue;
            if (std::sscanf(line, " flip %n%63s", &used, name) == 1)
            {
                char why[160] = {};
                if (std::strcmp(name, "off") == 0)
                    flips = flip::Plan();
                else if (!flip::Parse(line + used, &flips, why, sizeof(why)))
                    LOG("FAIL REFVIEW flip: %s\n", why);
                for (uint32_t i = 0u; i < flips.count; ++i)
                    if (std::strcmp(flips.switches[i].name, "landhide") == 0 && !tune::HasOverride("landhide", tune::Layer::Config))
                    {
                        LOG("FAIL REFVIEW flip: landhide needs `set landhide 2` (or 1, 3) in perf.cfg, or places are loaded without their walls\n");
                        flips = flip::Plan();
                    }
                continue;
            }
            if (std::sscanf(line, " state %63s", name) == 1)
            {
                perf::LogState(name);
                LogGpuMemory(name);
                continue;
            }
            if (std::sscanf(line, " measure %d %n", &measureFrames, &used) == 1)
            {
                measureParts.clear();
                const char* p = line + used;
                char word[96];
                while (std::sscanf(p, "%95s%n", word, &used) == 1)
                {
                    measureParts.push_back(word);
                    p += used;
                }
                continue;
            }
            int realTime = 0, highestRate = 0;
            if (std::sscanf(line, " realtime %d %d", &realTime, &highestRate) >= 1)
            {
                clock = DriveClock();
                clock.real = realTime != 0;
                clock.highestRate = highestRate;
                clock.Start();
                continue;
            }
            int switchFrames = 0;
            if (std::sscanf(line, " switch %63s %d %n", name, &switchFrames, &used) == 2 && switchFrames > 0)
            {
                VehicleInput input = {};
                input.throttle = 0.6f;
                clock.Start();
                int preset = 0, step = 0;
                for (const char* p = line + used; std::sscanf(p, "%d%n", &preset, &used) == 1; p += used, ++step)
                {
                    uint64_t last = platform::GetProcessTimeMicros();
                    FinishSubmit(); // as the game's menu does: the frame before is drawn with the settings it was made with
                    tune::ApplyQualityPreset(preset);
                    uint32_t first = 0u, longest = 0u, rest = 0u;
                    for (int f = 0; f < switchFrames; ++f)
                    {
                        gameFrame(static_cast<uint32_t>(f), input, nullptr, false);
                        const uint64_t now = platform::GetProcessTimeMicros();
                        const uint32_t us = static_cast<uint32_t>(now - last);
                        last = now;
                        first = f == 0 ? us : first;
                        longest = std::max(longest, us);
                        rest += f >= switchFrames / 2 ? us : 0u;
                    }
                    LOG("REFVIEW SWITCH %s %d quality=%d first=%.1f longest=%.1f ms, second half mean=%.1f ms, kmh=%.0f\n", name, step,
                        gQualityPreset.get(), first / 1000.0, longest / 1000.0,
                        rest / 1000.0 / std::max(switchFrames - switchFrames / 2, 1), static_cast<double>(sess.vehState.speedKmh));
                    perf::LogState("switch");
                }
                streamedAt = sess.vehState.position;
                continue;
            }
            int raceFrames = 0;
            char raceId[32] = {};
            if (std::sscanf(line, " race %63s %d %31s", name, &raceFrames, raceId) >= 2)
            {
                const size_t idLength = std::strlen(raceId);
                uint32_t raceEvent = static_cast<uint32_t>(std::strtoul(raceId, nullptr, 10));
                if (strncasecmp(raceId, "CR", 2u) == 0)
                    for (uint32_t i = 0u; i < sess.playableEvents.size() && raceEvent == 0u; ++i)
                        if (strncasecmp(sess.playableEvents[i].idName.c_str(), raceId, idLength) == 0 &&
                            sess.playableEvents[i].idName[idLength] == '-')
                            raceEvent = i;
                for (uint32_t i = 0u; i < sess.playableEvents.size() && raceEvent == 0u && idLength > 0u; ++i)
                    if (strcasecmp(sess.playableEvents[i].idName.c_str(), raceId) == 0)
                        raceEvent = i;
                Vec3f startPos = {};
                float startYaw = 0.0f;
                if (raceEvent == 0u && std::strncmp(name, "emd", 3) == 0) // the first race of a script
                    for (uint32_t i = 0u; i < sess.playableEvents.size() && raceEvent == 0u; ++i)
                        if (sess.playableEvents[i].mode == PlayableEventMode::EmdCareerRace)
                            raceEvent = i;
                // Between two pictures; the submit thread may still draw the last one with the values before.
                const auto setFlips = [&](uint32_t stretch) {
                    FinishSubmit();
                    const uint32_t bits = flip::Bits(flips.count, stretch, static_cast<uint32_t>(flipPhase));
                    for (uint32_t i = 0u; i < flips.count; ++i)
                        flip::ForNames(flips.switches[i].name, [&](const char* one) {
                            if (std::strcmp(one, flip::kNothing) != 0 && !tune::SetRaw(one, flips.switches[i].value[bits >> i & 1u], tune::Layer::Segment))
                                LOG("FAIL REFVIEW flip: no room for %s\n", one);
                        });
                    tune::ResolveAll();
                    perf::NoteFlip(bits);
                };
                if (flips.count > 0u)
                    setFlips(0u);
                ActivatePlayableEvent(r, sess, raceEvent, &startPos, &startYaw);
                sess.shadowsEnabled = true;
                for (int i = 0; i < 8; ++i)
                    StepWorldStreaming(r, sess, 0u);
                LOG("REFVIEW RACE %s event=%s course=%d drivers=%u start=%.2f %.2f %.4f fog=%.2f wet=%.2f hour=%.1f\n", name, sess.ingameLevelName.c_str(),
                    static_cast<int>(sess.hasRaceCourse), static_cast<unsigned>(sess.aiRacePack.activeCount),
                    static_cast<double>(startPos.x), static_cast<double>(startPos.z), static_cast<double>(startYaw),
                    static_cast<double>(sess.weatherOut.retail.fog), static_cast<double>(sess.weatherOut.wetness),
                    static_cast<double>(sess.weatherState.timeOfDayHours));
                if (sess.hasRaceCourse && sess.raceSession.ruleMode == ChallengeRuleMode::SeekAndDestroy)
                    sess.huntDriver.reset(new HuntDriver());
                else if (sess.hasRaceCourse && sess.aiRacePack.initialized)
                {
                    const MissionTimeInfo* times = sess.careerCatalog.FindMissionTimeByCrc(sess.activeCourse.nameCrc);
                    sess.playerDriver.reset(new AiOpponentState());
                    StartPlayerDriver(sess.aiRacePack, sess.activeCourse, sess.vehState, times ? times->goldSec : 0.0f,
                                      sess.playerDriver.get());
                }
                const int warm = 60;
                perf::LogState(name); // the load has needed the most memory
                const float longest = 20.0f * 60.0f; // Game time, for a race to the finish
                uint32_t passed = sess.raceSession.checkpointsCleared, putBack = 0u;
                float slowest = 0.0f, still = 0.0f, driven = 0.0f;
                int pictures = 0, counted = 0;
                // By the time of the game, not by pictures: two drives do not have the same number of them, and the opposite phase has to
                // meet the same places. Before the recording every combination comes once, so that its programs are there.
                uint32_t flipSteps = 0u, flipStretch = 0u;
                const uint32_t flipEvery = clock.real ? 2u * flips.every : flips.every; // steps of 1/60 s
                if (flips.count > 0u)
                {
                    char column[1024];
                    flip::ColumnName(flips, column, sizeof(column));
                    perf::SetFlipColumn(column);
                    LOG("REFVIEW FLIP %s phase %d every %u pictures: %s\n", name, flipPhase, static_cast<unsigned>(flips.every), column);
                }
                DriveNotes notes(onConsole);
                static tune::Tunable pixelCount("pixcount", 0);
                clock.Start();
                for (int f = 0; (raceFrames > 0 ? f < warm + raceFrames : driven < longest) &&
                                sess.raceSession.phase != RacePhase::Finished && sess.raceSession.phase != RacePhase::Failed; ++f)
                {
                    if (f == warm && pixelCount.get() > 0)
                        fuelgx::gameshader::PixelCountBegin();
                    if (flips.count > 0u)
                    {
                        const uint32_t period = flip::Period(flips.count);
                        const uint32_t stretch = f < warm ? static_cast<uint32_t>(f) * period / static_cast<uint32_t>(warm) : flipSteps / flipEvery;
                        if (stretch != flipStretch || f == warm)
                            setFlips(stretch);
                        flipStretch = stretch;
                    }
                    if (f == warm)
                    {
                        perf::Begin(name);
                        shaders::SetLateReads(gLateShaders.get() > 0);
                        StartLoadReport();
                    }
                    AiOpponentState* const driver = sess.playerDriver.get();
                    if (driver && driver->driver.resetWanted)
                    {
                        notes.Add("REFVIEW RACE %s put back at %.1f s, x=%.0f z=%.0f\n", name,
                            static_cast<double>(sess.raceSession.elapsedRaceSec), static_cast<double>(sess.vehState.position.x),
                            static_cast<double>(sess.vehState.position.z));
                        PutBackPlayerDriver(sess, driver);
                        ++putBack;
                    }
                    if (pixelCount.get() > 0)
                    {
                        const Vec3f& at = sess.vehState.position;
                        const bool inside = !(window[0] < window[1]) ||
                                            (at.x >= window[0] && at.x <= window[1] && at.z >= window[2] && at.z <= window[3]);
                        fuelgx::gameshader::PixelCountPause(!inside);
                        counted += f >= warm && inside ? 1 : 0;
                    }
                    gameFrame(static_cast<uint32_t>(f), VehicleInput(), nullptr, true);
                    const float passedSec = static_cast<float>(clock.steps) * kFixedDt;
                    driven += passedSec;
                    flipSteps += f >= warm ? static_cast<uint32_t>(clock.steps) : 0u;
                    ++pictures;
                    still = f > warm && std::fabs(sess.vehState.speedMps) < 1.0f ? still + passedSec : 0.0f;
                    slowest = std::max(slowest, still);
                    if (sess.raceSession.checkpointsCleared != passed)
                    {
                        passed = sess.raceSession.checkpointsCleared;
                        notes.Add("REFVIEW RACE %s checkpoint %u of %u at %.2f s, %.0f km/h, place %u of %u\n", name,
                            static_cast<unsigned>(passed), static_cast<unsigned>(sess.raceSession.totalGates),
                            static_cast<double>(sess.raceSession.elapsedRaceSec), static_cast<double>(sess.vehState.speedKmh),
                            static_cast<unsigned>(sess.aiRacePack.standings.playerRank),
                            static_cast<unsigned>(sess.aiRacePack.standings.totalRacers));
                    }
                }
                perf::End();
                if (flips.count > 0u)
                {
                    perf::SetFlipColumn("");
                    tune::ClearSegment();
                    tune::SetSegment(poseSet.c_str());
                }
                shaders::SetLateReads(false);
                LogLateShaders(name);
                ReportLoad("measured"); // the PERF lines above name the segment
                ReportLakeBed("measured", sess.ground.Stats());
                if (pixelCount.get() > 0)
                {
                    LOG("REFVIEW RACE %s pixels counted in %d of %d pictures\n", name, counted, pictures - warm);
                    fuelgx::gameshader::PixelCountReport(name, static_cast<uint32_t>(counted));
                    fuelgx::gameshader::PixelCountPause(false);
                }
                notes.Write();
                EndHunt(sess);
                sess.playerDriver.reset();
                LOG("REFVIEW RACE %s %s after %.2f s, put back %u, longest stand %.1f s, %.2f steps a picture\n", name,
                    sess.raceSession.phase == RacePhase::Finished ? "FINISHED" : "not finished",
                    static_cast<double>(sess.raceSession.elapsedRaceSec), static_cast<unsigned>(putBack),
                    static_cast<double>(slowest), static_cast<double>(driven / kFixedDt) / static_cast<double>(std::max(1, pictures)));
                LOG("REFVIEW SHOW %s\n", name);
                const std::string raceShot = std::string("ux0:data/fuelgx/refview_shot_") + name;
                for (int held = 0; held < (onConsole ? 12 : 1800) && !VitaFileExists(raceShot.c_str()); ++held)
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                sceIoRemove(raceShot.c_str());
                postfx::LogExposure(name);
                LOG("REFVIEW RACE %s end kmh=%.1f cp=%u/%u hour=%.2f cloud=%.2f rain=%.2f snow=%.2f fog=%.2f plants=%u\n", name,
                    static_cast<double>(sess.vehState.speedKmh), static_cast<unsigned>(sess.raceSession.checkpointsCleared),
                    static_cast<unsigned>(sess.raceSession.totalGates), static_cast<double>(sess.weatherState.timeOfDayHours),
                    static_cast<double>(sess.weatherOut.retail.cloud), static_cast<double>(sess.weatherOut.retail.rain),
                    static_cast<double>(sess.weatherOut.retail.snow), static_cast<double>(sess.weatherOut.retail.fog),
                    static_cast<unsigned>(sess.vegetation.Stats().triangles));
                if (ObjectHazeWanted())
                {
                    const ObjectHazeCounts haze = TakeObjectHazeCounts();
                    LOG("REFVIEW HAZE %s: %u objects took the haze of their middle, %u did not, %u changes, largest error %.1f steps, exposure %.3f\n", name,
                        static_cast<unsigned>(haze.taken), static_cast<unsigned>(haze.refused), static_cast<unsigned>(haze.changed), static_cast<double>(haze.worst),
                        static_cast<double>(postfx::ShownExposure()));
                }
                continue;
            }
            unsigned flybySeed = 0u;
            if (std::sscanf(line, " flyby %u %f", &flybySeed, &flybySeconds) == 2)
            {
                sess.flyby = WorldFlyby();
                sess.flyby.random = flybySeed;
                sess.flyby.waited = kFlybyInterval;
                continue;
            }
            if (std::sscanf(line, " window %f %f %f %f", &v[0], &v[1], &v[2], &v[3]) == 4)
            {
                std::copy(v, v + 4, window);
                continue;
            }
            if (std::sscanf(line, " pin %f %f", &v[0], &v[1]) == 2)
            {
                sess.menuState.gpsPinActive = true;
                sess.menuState.gpsPinPos = {v[0], 0.0f, v[1]};
                continue;
            }
            if (std::sscanf(line, " via %f %f", &v[0], &v[1]) == 2)
            {
                via.push_back({v[0], 0.0f, v[1]});
                continue;
            }
            unsigned jumpTo = 0u, camp = 0u;
            const bool toCamp = std::sscanf(line, " jump %63s camp%u", name, &camp) == 2;
            if (toCamp)
                jumpTo = static_cast<unsigned>(CampEventOfHub(sess, camp)); // -1: out of range below
            if ((toCamp || std::sscanf(line, " jump %63s %u", name, &jumpTo) == 2) && jumpTo < sess.playableEvents.size())
            {
                RunRecorder recorder(name);
                BeginJump(r, sess, IsRace(sess.playableEvents[jumpTo]), [&] { ActivatePlayableEvent(r, sess, jumpTo, nullptr, nullptr); });
                bool closing = true;
                for (uint32_t t = 0u; t < 300u && (closing || sess.jump.cover > 0.0f); ++t)
                {
                    const float shown = sess.jump.cover; // on the screen while this frame is made
                    recorder.Begin();
                    WorldStreamingTimes st;
                    closing = StepJump(sess, kFixedDt);
                    if (!sess.jump.go)
                        StepWorldStreaming(r, sess, t, &st);
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    recorder.End(sess, t, shown, st, RunRecorder::Work());
                    LOG("REFVIEW JUMP %s tick=%u behind=%.2f cover=%.2f veg=%.1f ground=%.1f missing=%u\n", name,
                        static_cast<unsigned>(t), static_cast<double>(shown), static_cast<double>(sess.jump.cover),
                        static_cast<double>(sess.vegetation.Stats().updateMicros) / 1000.0,
                        static_cast<double>(sess.ground.Stats().updateMicros) / 1000.0,
                        static_cast<unsigned>(sess.ground.Stats().missingTiles + sess.vegetation.Stats().missingTiles));
                }
                recorder.Finish();
                streamedAt = sess.vehState.position;
                continue;
            }
            const bool isTour = std::sscanf(line, " tour %63s %f %f %f %f %f", name, &v[0], &v[1], &v[2], &v[3], &v[4]) == 6;
            if ((isTour || std::sscanf(line, " run %63s %f %f %f %f %f", name, &v[0], &v[1], &v[2], &v[3], &v[4]) == 6) && v[4] > 0.0f)
            {
                std::vector<Vec3f> points(1, Vec3f{v[0], 0.0f, v[1]});
                points.insert(points.end(), via.begin(), via.end());
                points.push_back({v[2], 0.0f, v[3]});
                via.clear();
                const RunPath path(std::move(points));
                if (isTour)
                {
                    perf::Begin(name);
                    DriveTour(r, rz, sess, name, path, v[4], clock);
                    perf::End();
                    ReportLoad("measured"); // the PERF lines above name the segment
                    ReportLakeBed("measured", sess.ground.Stats());
                    streamedAt = sess.vehState.position;
                    showLastMoment(name); // still at speed: the tour ends before the last way point
                    continue;
                }
                RunRecorder recorder(name);
                const uint32_t ticks = static_cast<uint32_t>(path.Length() / (v[4] * kFixedDt));
                perf::Begin(name);
                for (uint32_t t = 0u; t < ticks; ++t)
                {
                    const float metres = path.Length() * static_cast<float>(t) / static_cast<float>(ticks);
                    float yaw = 0.0f;
                    const Vec3f p = path.Position(metres, &yaw);
                    InitVehicleState(&sess.vehState, GetActivePlayerModel(sess), {p.x, sess.vehState.position.y, p.z}, yaw,
                                     &TerrainQueryCallback, &sess.terrain);
                    InitChaseCamera(&sess.chaseCam, sess.vehState);
                    recorder.Begin();
                    WorldStreamingTimes st;
                    StepWorldStreaming(r, sess, t, &st);
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    recorder.End(sess, t, metres, st, RunRecorder::Work());
                }
                perf::End();
                ReportLoad("measured"); // the PERF lines above name the segment
                ReportLakeBed("measured", sess.ground.Stats());
                recorder.Finish();
                LogPropStats(name, sess.usa1Streamer.placedStats(), sess.ground.Stats());
                streamedAt = sess.vehState.position;
                continue;
            }
            if (std::sscanf(line, " drive %63s %f %f %f %f %f %f %f %f", name, &v[0], &v[1], &v[2], &v[3], &v[4], &v[5], &v[6], &v[7]) == 9)
            {
                const VehicleModel* model = GetActivePlayerModel(sess);
                InitVehicleState(&sess.vehState, model, {v[0], sess.vehState.position.y, v[1]}, v[2], &TerrainQueryCallback, &sess.terrain);
                InitChaseCamera(&sess.chaseCam, sess.vehState);
                ResetVehicleEffects(&sess.effects);
                ResetVehicleSparks(&sess.sparks);
                postfx::ResetExposure();
                LOG("REFVIEW DRIVE %s start\n", name);
                ResetScreenEffects(&sess.screenEffects); // the mud of the drive before stays on the screen for four seconds
                const int ticks = static_cast<int>(v[3] / kFixedDt);
                // Counted from the seconds as tools/run_refviews.sh counts them, short of the last picture
                const int films = gFilm.get() > 0 ? (static_cast<int>(v[3] * 60.0f + 0.5f) - 2) / gFilm.get() : 0;
                uint64_t lastShown = 0;
                perf::Begin(name);
                for (int t = 0; t < ticks; ++t)
                {
                    const uint64_t t0 = platform::GetProcessTimeMicros();
                    const RetailSurfaceSource surfaces = SessionSurfaces(sess);
                    VehicleInput in = {};
                    const bool braking = static_cast<float>(t) * kFixedDt >= v[6];
                    in.throttle = braking ? 0.0f : v[4];
                    in.brake = braking ? 1.0f : 0.0f;
                    in.steer = v[5];
                    fuelgx::GetFrameGeometryStats(true);
                    const uint64_t simStart = platform::GetProcessTimeMicros();
                    VehicleStepBatch batch;
                    batch.AddDriven(kObstaclePlayer, &sess.vehState, model, GetActivePlayerSpec(sess), in, &TerrainQueryCallback,
                                    &sess.terrain, &surfaces);
                    RunVehicleStep(sess, surfaces, &batch, kFixedDt);
                    perf::AddColumn(perf::kColSim, static_cast<uint32_t>(platform::GetProcessTimeMicros() - simStart));
                    const uint32_t stepUs = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t0);
                    StepSessionEffects(sess, surfaces, kFixedDt);
                    StepSessionPilots(sess, kFixedDt);
                    StepVehicleSounds(sess, kFixedDt);
                    const VehicleState& d = sess.vehState;
                    if (v[7] != 0.0f)
                    {
                        float eye[3] = {d.position.x - d.forward.z * 4.5f, d.position.y + 0.8f, d.position.z + d.forward.x * 4.5f};
                        bool onObject = false;
                        eye[1] = std::max(eye[1], CameraGroundHeight(&sess, eye, &onObject) + 1.2f);
                        SetFixedChaseCamera(&sess.chaseCam, {eye[0], eye[1], eye[2]}, {d.position.x, d.position.y + 0.2f, d.position.z}, 50.0f);
                    }
                    else
                        StepSessionCamera(sess);
                    StepWorldStreaming(r, sess, static_cast<uint32_t>(t), nullptr);
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    // As a line of a pose list, to measure a place standing: every 5 s, and every frame over 60 ms (the
                    // number is the frame of perf_<name>.csv, which also has its draws).
                    const uint64_t shown = platform::GetProcessTimeMicros();
                    const bool slow = perf::Enabled() && t > 0 && shown - lastShown > 60000u;
                    lastShown = shown;
                    if (slow || t % 300 == 299 || t + 1 == ticks)
                    {
                        const ChaseCameraState& c = sess.chaseCam;
                        LOG("REFVIEW %s cam %s%d %.2f %.2f %.4f %.4f %.4f %.4f %.4f %.4f %.4f %.4f\n", slow ? "SLOW" : "PLACE", name, t,
                            d.position.x, d.position.z, d.headingRad, c.eye.x, c.eye.y, c.eye.z, c.eye.x + c.forward.x,
                            c.eye.y + c.forward.y, c.eye.z + c.forward.z, c.fovDeg);
                    }
                    if (t % 6 == 0 && !perf::Enabled())
                    {
                        char text[320];
                        snprintf(text, sizeof(text), "t=%.2f kmh=%.1f debris=%u sparks=%u damage=%.2f fallen=%u x=%.1f y=%.2f z=%.1f spin=%.2f %.2f %.2f %.2f travel=%.3f %.3f %.3f %.3f objects=%u/%u broke=%u step_us=%u", static_cast<double>(t) * 1.0 / 60.0,
                                 static_cast<double>(d.speedKmh), static_cast<unsigned>(sess.debrisThrown), static_cast<unsigned>(sess.sparks.count),
                                 static_cast<double>(*std::max_element(sess.vehState.retail.damage, sess.vehState.retail.damage + kRetailDamageParts)), static_cast<unsigned>(sess.ridersFallen), static_cast<double>(d.position.x), static_cast<double>(d.position.y),
                                 static_cast<double>(d.position.z), static_cast<double>(d.wheelSpinRad[0]),
                                 static_cast<double>(d.wheelSpinRad[1]), static_cast<double>(d.wheelSpinRad[2]), static_cast<double>(d.wheelSpinRad[3]),
                                 static_cast<double>(d.suspTravel[0]), static_cast<double>(d.suspTravel[1]), static_cast<double>(d.suspTravel[2]),
                                 static_cast<double>(d.suspTravel[3]), sess.looseObjects.steppedCount(), sess.looseObjects.bodyCount(),
                                 sess.looseObjects.brokenCount(), stepUs);
                        LOG("REFVIEW DRIVE %s %s\n", name, text);
                        // Engine and wheels of the same moment, to compare with the original's tachometer
                        const RetailVehicleDynamics& engine = d.retail;
                        const RetailWheelState* w = engine.wheels;
                        const VehicleSpecEntry* spec = GetActivePlayerSpec(sess);
                        if (spec && spec->retailParams.size() >= static_cast<size_t>(kRetailVehicleParamCount))
                        {
                            const float* params = spec->retailParams.data();
                            const auto slip = [&](int wheel) { return static_cast<double>(WheelEffectSlip(engine, params, wheel)); };
                            const auto kmh = [&](int wheel) { return static_cast<double>(w[wheel].jointSpeed) * 3.6; };
                            snprintf(text, sizeof(text), "t=%.2f gear=%d target=%d rpm=%.0f shown=%.0f throttle=%.2f slip=%.2f %.2f %.2f %.2f tread_kmh=%.0f %.0f %.0f %.0f", static_cast<double>(t) / 60.0,
                                     engine.gear, engine.targetGear, static_cast<double>(engine.engineRpm), static_cast<double>(engine.displayRpm),
                                     static_cast<double>(engine.throttle), slip(0), slip(1), slip(2), slip(3), kmh(0), kmh(1), kmh(2), kmh(3));
                            LOG("REFVIEW ENGINE %s %s\n", name, text);
                        }
                    }
                    const uint64_t us = platform::GetProcessTimeMicros() - t0;
                    if (us < 16667u && !perf::NoVsync())
                        platform::SleepMicros(static_cast<uint32_t>(16667u - us));
                    if (films > 0 && (t + 1) % gFilm.get() == 0 && (t + 1) / gFilm.get() <= films)
                    {
                        char frame[80];
                        std::snprintf(frame, sizeof(frame), "%s_%03d", name, (t + 1) / gFilm.get() - 1);
                        showLastMoment(frame);
                    }
                }
                perf::End();
                ReportLoad("measured"); // the PERF lines above name the segment
                ReportLakeBed("measured", sess.ground.Stats());
                LogSounds(sess);
                LOG("REFVIEW DRIVE %s end\n", name);
                LogEffectCover(sess, name);
                streamedAt = sess.vehState.position;
                showLastMoment(name);
                if (HeadlightCullState().on) // counts of the frame before the one shown
                    LOG("REFVIEW HEADCULL %s %u of %u draws take the night programs, %u of %u triangles of plants\n", name, g_headCullLit, g_headCullAll,
                        static_cast<unsigned>(sess.vegetation.Stats().beamTriangles), static_cast<unsigned>(sess.vegetation.Stats().triangles));
                continue;
            }
            // screen <name> <mode> <tab> <view> <selection> [popup]: a page of the menus (numbers of MenuMode, MenuTab, MenuView, MenuPopup)
            int menuArgs[5] = {};
            if (std::sscanf(line, " screen %63s %d %d %d %d %d", name, &menuArgs[0], &menuArgs[1], &menuArgs[2], &menuArgs[3],
                            &menuArgs[4]) >= 5)
            {
                const MenuMode mode = static_cast<MenuMode>(menuArgs[0]);
                const uint32_t heap0 = static_cast<uint32_t>(mallinfo().uordblks);
                sess.gameMenu.Open(MenuData(sess, mode));
                sess.gameMenu.screens().Show(static_cast<MenuTab>(menuArgs[1]), static_cast<MenuView>(menuArgs[2]), menuArgs[3]);
                if (menuArgs[4] > 0)
                    sess.gameMenu.screens().ShowPopup(static_cast<MenuPopup>(menuArgs[4]));
                uint64_t micros[3] = {};
                uint32_t frames = 0u;
                const auto draw = [&](int count) {
                    platform::PadState none;
                    for (int i = 0; i < count; ++i)
                    {
                        sess.gameMenu.Step(none, kFixedDt);
                        if (mode == MenuMode::Camp)
                            DrawMenuFrame(r, rz, sess, sess.runtimeAnimSec, kFixedDt);
                        else
                            DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                        const GameMenu::Cost& cost = sess.gameMenu.cost();
                        micros[0] += cost.stepMicros;
                        micros[1] += cost.buildMicros;
                        micros[2] += cost.drawMicros;
                        ++frames;
                    }
                };
                draw(40);
                std::fill(micros, micros + 3, 0u);
                frames = 0u;
                draw(20);
                const MenuDraw::Stats& ds = sess.gameMenu.drawStats();
                LOG("MENU SCREEN %s quads=%u materials=%u missing=%u textures_kb=%u load_ms=%.1f step_us=%u build_us=%u draw_us=%u "
                    "stage(draws=%u tex_kb=%u load_ms=%.1f) heap_kb=%u (%+d)\n", name,
                    static_cast<unsigned>(ds.quads), static_cast<unsigned>(ds.materials), static_cast<unsigned>(ds.missing),
                    static_cast<unsigned>(ds.textureBytes / 1024u), ds.loadMicros / 1000.0,
                    static_cast<unsigned>(micros[0] / frames), static_cast<unsigned>(micros[1] / frames), static_cast<unsigned>(micros[2] / frames),
                    static_cast<unsigned>(sess.gameMenu.cost().stageDraws), static_cast<unsigned>(sess.gameMenu.stage().bytes() / 1024u),
                    sess.gameMenu.stage().loadMicros() / 1000.0, static_cast<unsigned>(mallinfo().uordblks / 1024),
                    static_cast<int>((static_cast<int64_t>(mallinfo().uordblks) - static_cast<int64_t>(heap0)) / 1024));
                LOG("REFVIEW SHOW %s\n", name);
                const std::string done = std::string("ux0:data/fuelgx/refview_shot_") + name;
                for (int held = 0; held < 1800 && !VitaFileExists(done.c_str()); held += 5)
                    draw(5);
                sceIoRemove(done.c_str());
                sess.gameMenu.Close(r);
                continue;
            }
            unsigned long long fuel = 0u;
            unsigned stars = 0u;
            if (std::strncmp(line, "tutorials", 9) == 0) // the pop-ups come in the played part, as for a player
            {
                sess.tutorialsInScript = true;
                std::sscanf(line, "tutorials %u", &sess.tutorialsAsked);
                continue;
            }
            if (std::sscanf(line, " profile %llu %u", &fuel, &stars) == 2) // of the reference profile
            {
                sess.profileSave.totalFuel = static_cast<uint32_t>(fuel);
                sess.profileSave.totalStars = stars;
                continue;
            }
            if (std::sscanf(line, " vehicle %63s", name) == 1)
            {
                int32_t idx = sess.categoryVehBank.FindPlayableVehicleByMeshCrc(ConstZounaNameId(name));
                if (idx < 0 && name[0] >= '0' && name[0] <= '9')
                    idx = std::atoi(name);
                const bool ok = idx >= 0 && SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(idx));
                LOG("REFVIEW VEHICLE %s index=%d ok=%d\n", name, static_cast<int>(idx), ok ? 1 : 0);
                continue;
            }
            float body[14] = {};
            if (std::sscanf(line, " body %f %f %f %f %f %f %f %f %f %f %f %f %f %f", &body[0], &body[1], &body[2],
                            &body[3], &body[4], &body[5], &body[6], &body[7], &body[8], &body[9], &body[10], &body[11],
                            &body[12], &body[13]) == 14)
            {
                std::copy(body, body + 14, exactBody);
                hasExactBody = true;
                continue;
            }
            if (std::sscanf(line, " dust %f", &dustSpeed) == 1 || std::sscanf(line, " traffic %f", &trafficSeconds) == 1)
                continue;
            if (int all = 0; std::sscanf(line, " vistas %d", &all) == 1)
            {
                for (uint64_t& mask : sess.profileSave.discoveredVistasMask)
                    mask = all != 0 ? ~uint64_t{0u} : 0u;
                sess.raceSignState = 0u;
                continue;
            }
            if (std::sscanf(line, " %63s", name) == 1 && std::strcmp(name, "splash") == 0)
            {
                splash = true;
                continue;
            }
            if (std::sscanf(line, " hudspeed %f", &g_refHudSpeedMps) == 1) // HUD only: the speed the capture was taken at
                continue;
            const bool isCam = std::sscanf(line, " cam %63s %f %f %f %f %f %f %f %f %f %f", name, &v[0], &v[1], &v[2], &v[3],
                                           &v[4], &v[5], &v[6], &v[7], &v[8], &v[9]) == 11;
            if (!isCam && std::sscanf(line, " pose %63s %f %f %f", name, &v[0], &v[1], &v[2]) != 4)
                continue;
            const VehicleModel* poseModel = GetActivePlayerModel(sess);
            const bool exact = hasExactBody && poseModel;
            hasExactBody = false;
            const auto park = [&]() {
                InitVehicleState(&sess.vehState, poseModel, {v[0], sess.vehState.position.y, v[1]}, v[2],
                                 &TerrainQueryCallback, &sess.terrain);
                if (exact)
                    PlaceVehicleChassis(&sess.vehState, *poseModel, {exactBody[0], exactBody[1], exactBody[2]},
                                        {exactBody[3], exactBody[4], exactBody[5]}, {exactBody[6], exactBody[7], exactBody[8]},
                                        &exactBody[9], exactBody[13]);
                InitChaseCamera(&sess.chaseCam, sess.vehState);
            };
            park();
            if (Distance(sess.vehState.position, streamedAt) > 100.0f) // the world of this place, as after a drive there
            {
                for (int i = 0; i < 90; ++i) // as many frames as the game would have, for what is read in the background
                {
                    UpdateRaceSigns(sess); // a frame of the game builds them when it draws
                    StepWorldStreaming(r, sess, 0u);
                    platform::SleepMicros(16667u);
                }
                streamedAt = sess.vehState.position;
                park();
            }
            if (isCam && flybySeconds > 0.0f)
            {
                SetFixedChaseCamera(&sess.chaseCam, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}, v[9]);
                for (; flybySeconds > 0.0f; flybySeconds -= kFixedDt)
                    StepWorldFlyby(&sess.flyby, sess.chaseCam.eye, sess.chaseCam.forward, kFixedDt, &FlybyGround, &sess.terrain);
                sess.usa1Streamer.SetFlyby(sess.flyby.flying ? &sess.flyby.world : nullptr);
                sess.usa1Streamer.UpdateAtPosition(sess.vehState.position.x, sess.vehState.position.z);
                sess.usa1Streamer.UploadActiveSectorsToGxm(r);
                LOG("REFVIEW FLYBY %s at %.1f %.1f %.1f\n", name, static_cast<double>(sess.flyby.at.x),
                    static_cast<double>(sess.flyby.at.y), static_cast<double>(sess.flyby.at.z));
            }
            const Usa1StreamTelemetry& stream = sess.usa1Streamer.telemetry();
            LOG("REFVIEW STREAM %s archives=%u (%u KiB) nodes=%u meshes=%u (%u KiB) bitmaps=%u (%u KiB)\n", name,
                static_cast<unsigned>(stream.loadedSubArchives), static_cast<unsigned>(stream.residentSubArchiveBytes / 1024u),
                static_cast<unsigned>(stream.activeSeadNodes), static_cast<unsigned>(stream.streamedMeshesLoaded),
                static_cast<unsigned>(stream.residentMeshBytes / 1024u), static_cast<unsigned>(stream.streamedBitmapsLoaded),
                static_cast<unsigned>(stream.residentBitmapBytes / 1024u));
            if (poseModel)
            {
                Vec3f hubs[4];
                ComputeVehicleWheelHubs(*poseModel, sess.vehState, hubs);
                for (int c = 0; c < 4; ++c)
                    LOG("REFVIEW HUB %s %d %.4f %.4f %.4f\n", name, c, static_cast<double>(hubs[c].x),
                        static_cast<double>(hubs[c].y), static_cast<double>(hubs[c].z));
            }
            ResetVehicleEffects(&sess.effects);
            ResetVehicleSparks(&sess.sparks);
            postfx::ResetExposure();

            uint64_t cpuUs = 0u, submitUs = 0u, presentUs = 0u, wallStart = 0u;
            uint64_t sumDraws = 0u, sumTris = 0u, sumSrecvDraws = 0u, sumSrecvTris = 0u;
            uint64_t sumFxPasses = 0u, sumPartDraws = 0u, sumPartQuads = 0u, sumPartPx = 0u, sumPartLeft = 0u;
            uint64_t sumWaterDraws = 0u, sumWaterTris = 0u;
            uint64_t sumCatDraws[fuelgx::kGeometryCategoryCount] = {};
            uint64_t sumCatTris[fuelgx::kGeometryCategoryCount] = {};
            int measured = 0;
            auto pump = [&](int count, bool measure) {
                if (measure)
                    wallStart = platform::GetProcessTimeMicros();
                for (int cf = 0; cf < count; ++cf)
                {
                    const uint64_t tStart = platform::GetProcessTimeMicros();
                    const RetailSurfaceSource surfaces = SessionSurfaces(sess);
                    if (isCam)
                        SetFixedChaseCamera(&sess.chaseCam, {v[3], v[4], v[5]}, {v[6], v[7], v[8]}, v[9]);
                    else
                    {
                        VehicleInput hold = {};
                        hold.handbrake = true;
                        StepVehiclePhysicsWithSpec(&sess.vehState, GetActivePlayerModel(sess), GetActivePlayerSpec(sess),
                                                   hold, kFixedDt, &TerrainQueryCallback, &sess.terrain, &surfaces);
                        StepSessionCamera(sess);
                    }
                    if (!measure) // then it stands still for the picture
                        StepFallingWeather(sess, kFixedDt);
                    CountParticlePixels(measure);
                    const uint32_t fxBefore = measure ? postfx::GetStats().fxPassCount : 0u;
                    if (measure)
                        fuelgx::GetFrameGeometryStats(true);
                    DrawIngameFrame(r, rz, sess, kFixedDt, nullptr);
                    if (measure)
                    {
                        cpuUs += platform::GetProcessTimeMicros() - tStart;
                        sumFxPasses += postfx::GetStats().fxPassCount - fxBefore;
                        const WorldParticleDrawStats& ps = LastWorldParticleStats();
                        sumPartDraws += ps.draws;
                        sumPartQuads += ps.quads;
                        sumPartPx += ps.approxPixels;
                        sumPartLeft += ps.left;
                        sumWaterDraws += sess.water.tilesDrawn();
                        sumWaterTris += sess.water.trianglesDrawn();
                        const fuelgx::FrameGeometryStats fgs = fuelgx::GetFrameGeometryStats(false);
                        submitUs += fgs.submitUs;
                        presentUs += fgs.presentUs;
                        sumDraws += fgs.draws;
                        sumTris += fgs.triangles;
                        sumSrecvDraws += fgs.shadowRecvDraws;
                        sumSrecvTris += fgs.shadowRecvTriangles;
                        for (uint32_t ci = 0u; ci < fuelgx::kGeometryCategoryCount; ++ci)
                        {
                            sumCatDraws[ci] += fgs.categoryDraws[ci];
                            sumCatTris[ci] += fgs.categoryTriangles[ci];
                        }
                        ++measured;
                    }
                }
            };
            pump(60, false);
            park(); // Again on the ground that has been loaded by now
            if (dustSpeed > 0.0f)
            {
                // One second of driving straight up to the pose; dust and tracks then stand still.
                const RetailSurfaceSource surfaces = SessionSurfaces(sess);
                VehicleState standing = sess.vehState;
                VehicleInput hold = {};
                hold.handbrake = true;
                for (int t = 0; t < 60; ++t)
                    StepVehiclePhysicsWithSpec(&standing, GetActivePlayerModel(sess), GetActivePlayerSpec(sess), hold,
                                               kFixedDt, &TerrainQueryCallback, &sess.terrain, &surfaces);
                const VehicleState parked = sess.vehState;
                const Vec3f fwd = standing.forward;
                float endY = 0.0f;
                SampleTerrainHeight(sess.terrain, standing.position.x, standing.position.z, &endY, nullptr, nullptr);
                for (int t = 60; t >= 0; --t)
                {
                    sess.vehState = standing;
                    RetailVehicleDynamics& d = sess.vehState.retail;
                    const float back = -dustSpeed * static_cast<float>(t) * kFixedDt;
                    float y = endY;
                    SampleTerrainHeight(sess.terrain, standing.position.x + fwd.x * back,
                                        standing.position.z + fwd.z * back, &y, nullptr, nullptr);
                    const float move[3] = {fwd.x * back, y - endY, fwd.z * back};
                    for (int k = 0; k < 3; ++k)
                        d.position[k] += move[k];
                    sess.vehState.position = {standing.position.x + move[0], standing.position.y + move[1],
                                              standing.position.z + move[2]};
                    d.velocity[0] = fwd.x * dustSpeed;
                    d.velocity[1] = fwd.y * dustSpeed;
                    d.velocity[2] = fwd.z * dustSpeed;
                    d.brakePedal = 0.0f;
                    for (int w = 0; w < d.wheelCount; ++w)
                    {
                        RetailWheelState& wheel = d.wheels[w];
                        for (int k = 0; k < 3; ++k)
                            wheel.centre[k] += move[k];
                        wheel.jointSpeed = dustSpeed;
                        wheel.demand = 0.0f;
                        SampleDriveSurface(sess.terrain, {wheel.centre[0], wheel.centre[1] - wheel.radius, wheel.centre[2]},
                                           wheel.weights, &d.waterDepth[w]);
                    }
                    StepSessionEffects(sess, surfaces, kFixedDt);
                    StepSessionPilots(sess, kFixedDt);
                }
                sess.vehState = parked;
                sess.vehState.speedKmh = dustSpeed * 3.6f;
                dustSpeed = 0.0f; // speedKmh stays for the radial blur and the speedometer
            }
            StartHubTraffic(sess);
            sess.hasActiveHubTraffic = true;
            if (trafficSeconds > 0.0f)
            {
                UpdateMaverick(r, sess, true);
                const RetailSurfaceSource surfaces = SessionSurfaces(sess);
                const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);
                for (float t = 0.0f; t < trafficSeconds; t += kFixedDt)
                    StepHubTraffic(sess, computerVehicles, kFixedDt);
                for (const HubTrafficVehicle& tv : sess.hubTrafficPack.vehicles)
                    if (tv.active)
                        LOG("REFVIEW TRAFFIC %s model %u zone %d at %.1f %.1f %.1f\n", name,
                            static_cast<unsigned>(tv.vehicleModelIdx), static_cast<int>(tv.sourceZoneIndex),
                            static_cast<double>(tv.vehState.position.x), static_cast<double>(tv.vehState.position.y),
                            static_cast<double>(tv.vehState.position.z));
                trafficSeconds = 0.0f;
            }
            pump(60, false);
            ResetScreenEffects(&sess.screenEffects);
            if (splash)
                SplashScreenForCheck(sess);
            splash = false;
            LogEffectCover(sess, name);
            sess.spawnAnimSec = sess.runtimeAnimSec - 100.0f; // The retail captures were taken long after the camp name faded
            if (isCam)
            {
                // The poses are not simulated (the camera is fixed), so the engine would show the value InitVehicleState sets.
                // A copy of the vehicle runs the engine model instead: parked on the hand brake for two seconds, or, when the
                // pose names a speed (`hudspeed`), rolling at that speed with a throttle that holds it, the gearbox shifting
                // by itself.
                VehicleState probe = sess.vehState;
                const RetailSurfaceSource probeSurfaces = SessionSurfaces(sess);
                const float target = g_refHudSpeedMps;
                // A rolling probe runs on level tarmac at the pose's height: the beach would hold a 15 s run back and the
                // streamed terrain may end under it.
                float flatY = 0.0f;
                Vec3f flatN = {};
                bool flatRoad = false;
                TerrainQueryCallback(sess.vehState.position.x, sess.vehState.position.z, &flatY, &flatN, &flatRoad, &sess.terrain);
                if (target > 0.0f)
                {
                    InitVehicleState(&probe, poseModel, {sess.vehState.position.x, flatY, sess.vehState.position.z},
                                     sess.vehState.headingRad, &FlatTerrainCallback, &flatY);
                    probe.velocity = {probe.forward.x * target, probe.forward.y * target, probe.forward.z * target};
                }
                float held = 0.0f;
                for (int f = 0; f < (target > 0.0f ? 900 : 120); ++f)
                {
                    VehicleInput drive = {};
                    drive.handbrake = target <= 0.0f;
                    if (target > 0.0f)
                    {
                        const float speed = std::sqrt(probe.velocity.x * probe.velocity.x + probe.velocity.y * probe.velocity.y +
                                                      probe.velocity.z * probe.velocity.z);
                        drive.throttle = std::min(1.0f, std::max(0.0f, 0.35f + (target - speed) * 0.5f));
                        drive.brake = speed > target + 1.0f ? 0.5f : 0.0f;
                        held = speed;
                    }
                    StepVehiclePhysicsWithSpec(&probe, poseModel, GetActivePlayerSpec(sess), drive, kFixedDt,
                                               target > 0.0f ? &FlatTerrainCallback : &TerrainQueryCallback,
                                               target > 0.0f ? static_cast<void*>(&flatY) : static_cast<void*>(&sess.terrain),
                                               target > 0.0f ? nullptr : &probeSurfaces);
                }
                LOG("REFVIEW PROBE %s speed %.2f/%.2f rpm %.0f gear %d engine %.0f tacho %.0f display %.0f\n", name,
                    static_cast<double>(held), static_cast<double>(target), static_cast<double>(probe.rpm), probe.gear,
                    static_cast<double>(probe.retail.engineRpm), static_cast<double>(probe.retail.tachoRpm),
                    static_cast<double>(probe.retail.displayRpm));
                sess.vehState.rpm = probe.rpm;
                sess.vehState.gear = probe.gear;
            }
            LOG("REFVIEW POSE %s vehicle %.2f %.2f %.2f rpm %.0f gear %d speed %.2f\n", name, sess.vehState.position.x, sess.vehState.position.y,
                sess.vehState.position.z, static_cast<double>(sess.vehState.rpm), sess.vehState.gear,
                static_cast<double>(sess.vehState.speedMps));
            {
                const ChaseCameraState& c = sess.chaseCam;
                const float* mass = sess.vehState.retail.position;
                LOG("REFVIEW CAMERA %s eye %.4f %.4f %.4f forward %.4f %.4f %.4f fovy %.4f near %.3f mass %.4f %.4f %.4f\n", name,
                    c.eye.x, c.eye.y, c.eye.z, c.forward.x, c.forward.y, c.forward.z, c.fovDeg, c.nearZ, mass[0], mass[1],
                    mass[2]);
            }
            LOG("REFVIEW SHOW %s\n", name);
            // Hold the pose until the runner has taken its screenshot (it then creates this file), 30 s at most.
            const std::string shotDone = std::string("ux0:data/fuelgx/refview_shot_") + name;
            for (int held = 0; held < (onConsole ? 20 : 1800) && !VitaFileExists(shotDone.c_str()); held += 10)
                pump(10, false);
            sceIoRemove(shotDone.c_str());
            pump(60, true);
            sess.vehState.speedKmh = 0.0f;
            const uint64_t wallUs = platform::GetProcessTimeMicros() - wallStart;
            const uint64_t div = measured ? static_cast<uint64_t>(measured) : 1u;
            char stat[416];
            postfx::LogExposure(name);
            std::snprintf(stat, sizeof(stat), "REFVIEW STATS %s frame_ms=%.2f fps=%.1f draws=%u tris=%u billboards=%u", name,
                          measured ? static_cast<double>(cpuUs) / measured / 1000.0 : 0.0,
                          wallUs ? measured * 1.0e6 / static_cast<double>(wallUs) : 0.0,
                          static_cast<unsigned>((sumDraws + div / 2u) / div),
                          static_cast<unsigned>((sumTris + div / 2u) / div),
                          static_cast<unsigned>(sess.worldBillboards));
            LOG("%s\n", stat);
            int len = std::snprintf(stat, sizeof(stat), "REFVIEW CATS %s cpu_ms=%.2f submit_ms=%.2f", name,
                                    measured ? static_cast<double>(cpuUs - presentUs) / measured / 1000.0 : 0.0,
                                    measured ? static_cast<double>(submitUs) / measured / 1000.0 : 0.0);
            for (uint32_t ci = 0u; ci < fuelgx::kGeometryCategoryCount && len < static_cast<int>(sizeof(stat)); ++ci)
                len += std::snprintf(stat + len, sizeof(stat) - static_cast<size_t>(len), " %s=%u/%u",
                                     fuelgx::GeometryCategoryName(static_cast<fuelgx::GeometryCategory>(ci)),
                                     static_cast<unsigned>((sumCatDraws[ci] + div / 2u) / div),
                                     static_cast<unsigned>((sumCatTris[ci] + div / 2u) / div));
            if (len < static_cast<int>(sizeof(stat)))
                len += std::snprintf(stat + len, sizeof(stat) - static_cast<size_t>(len), " srecv=%u/%u",
                                     static_cast<unsigned>((sumSrecvDraws + div / 2u) / div),
                                     static_cast<unsigned>((sumSrecvTris + div / 2u) / div));
            if (len < static_cast<int>(sizeof(stat)))
                len += std::snprintf(stat + len, sizeof(stat) - static_cast<size_t>(len), " fx=%.1f part=%u/%u/%ukpx partleft=%u",
                                     static_cast<double>(sumFxPasses) / static_cast<double>(div),
                                     static_cast<unsigned>((sumPartDraws + div / 2u) / div),
                                     static_cast<unsigned>((sumPartQuads + div / 2u) / div),
                                     static_cast<unsigned>(((sumPartPx + div / 2u) / div + 500u) / 1000u),
                                     static_cast<unsigned>((sumPartLeft + div / 2u) / div));
            if (len < static_cast<int>(sizeof(stat)))
                std::snprintf(stat + len, sizeof(stat) - static_cast<size_t>(len), " water=%u/%u",
                              static_cast<unsigned>((sumWaterDraws + div / 2u) / div),
                              static_cast<unsigned>((sumWaterTris + div / 2u) / div));
            LOG("%s\n", stat);
            if (HeadlightCullState().on)
                LOG("REFVIEW HEADCULL %s %u of %u draws take the night programs, %u of %u triangles of plants\n", name, g_headCullLit, g_headCullAll,
                        static_cast<unsigned>(sess.vegetation.Stats().beamTriangles), static_cast<unsigned>(sess.vegetation.Stats().triangles));

            for (size_t vi = 0u; measureFrames > 0 && vi < measureParts.size(); ++vi)
            {
                // A part to leave out, or values for this segment: "shadowreads=4,objview=500" (tunable.h).
                const std::string& what = measureParts[vi];
                FinishSubmit(); // the submit thread still reads the settings of the frame before
                const bool values = what.find('=') != std::string::npos;
                const uint32_t part = values ? 0u : perf::PartByName(what.c_str());
                if (values && !tune::SetSegment(what.c_str()))
                    LOG("FAIL REFVIEW measure: cannot read '%s'\n", what.c_str());
                perf::SetOff(perf::ConfigOff() | part);
                if (part == perf::kSound)
                    sess.audioDriver.Shutdown(); // no mixing either
                sess.shadowsEnabled = true;
                park();
                ResetVehicleEffects(&sess.effects);
                ResetVehicleSparks(&sess.sparks);
                StartHubTraffic(sess); // every variant sees the same traffic
                VehicleInput hold = {};
                hold.handbrake = true;
                const float* fixedCam = isCam ? &v[3] : nullptr;
                std::string segment = std::string(name) + "_" + what;
                for (char& c : segment) // it becomes a file name
                    c = c == '=' ? '-' : c == ',' ? '+' : c;
                for (uint32_t f = 0u; f < 45u; ++f)
                    gameFrame(f, hold, fixedCam, false);
                static tune::Tunable pixcount("pixcount", 0);
                if (pixcount.get() > 0)
                    fuelgx::gameshader::PixelCountBegin();
                perf::Begin(segment.c_str());
                for (int f = 0; f < measureFrames; ++f)
                    gameFrame(static_cast<uint32_t>(f), hold, fixedCam, false);
                perf::End();
                ReportLoad("measured"); // the PERF lines above name the segment
                ReportLakeBed("measured", sess.ground.Stats());
                if (pixcount.get() > 0)
                    fuelgx::gameshader::PixelCountReport(segment.c_str(), static_cast<uint32_t>(measureFrames));
                // Picture of the segment, with its settings still in force (kShotDelayFrames = 5)
                postfx::LogExposure(segment.c_str());
                LOG("REFVIEW SHOW %s\n", segment.c_str());
                for (uint32_t f = 0u; f < 7u; ++f)
                    gameFrame(f, hold, fixedCam, false);
                if (part == perf::kSound)
                    sess.audioDriver.Init(&sess.audioMixer);
                perf::LogUnknownTunables();
                FinishSubmit();
                tune::ClearSegment();
                tune::SetSegment(poseSet.c_str()); // for the next variant, and the views and drives that follow
                perf::SetOff(perf::ConfigOff());
            }
            LogPropStats(name, sess.usa1Streamer.placedStats(), sess.ground.Stats());
        }
        if (!padScript.active())
        {
            if (rf)
                std::fclose(rf);
            perf::LogState("end");
            LogSounds(sess);
            LOG("REFVIEW DONE\n");
            interactivePlay = false;
        }
    }

    // ---- Full Playable Interactive Retail Loop (Title -> 6-Tab Menu <-> 19-Zone Campaign & Free Roam) ----
    bool inMainMenu = !isAutomatedRun;
    uint32_t interactiveTick = 0;
    const auto startAirlift = [&] {
        StartHeliportFlight(sess);
        ++sess.profileSave.stats.heliportUses;
    };

    // To free ride, as `KillMission 1` of the original: the race goes and the player stays where it ended.
    const auto ownBack = [&] {
        return sess.vehicleBeforeRace >= 0 && sess.activeEventIdx < sess.playableEvents.size() &&
            sess.playableEvents[sess.activeEventIdx].nameCrc == kDamoclesRace;
    };
    const auto leaveRace = [&]() {
        sess.hasRaceCourse = false;
        sess.raceSession = RaceSession();
        sess.aiRacePack = AiRacePack();
        sess.playerDriver.reset();
        if (sess.usePlayerVehSlot)
            LoadComputerVehicles(r, sess, {});
        // The race's vehicle stays, but not the Damocles (0x0062BA30)
        if (ownBack())
        {
            SelectAndStreamPlayerVehicle(r, sess, static_cast<uint32_t>(sess.vehicleBeforeRace));
            sess.vehicleBeforeRace = -1;
            PlaceVehicleOn(&sess.vehState, GetActivePlayerModel(sess), Vec3f(sess.vehState.position), sess.vehState.headingRad,
                           &TerrainQueryCallback, &sess.terrain);
            InitChaseCamera(&sess.chaseCam, sess.vehState, sess.chaseCam.retail.view);
        }
        // The vehicle stands where it is (not snapped to the terrain, which can lie under what it stands on): with the
        // speed of the finish it would roll on by itself, at Offshore Shack into the lake.
        sess.vehState.velocity = {};
        sess.vehState.yawRateRad = sess.vehState.speedMps = sess.vehState.speedKmh = 0.0f;
        ResetVehicleEffects(&sess.effects);
        ResetVehicleSparks(&sess.sparks);
        InitDisasterAnimState(&sess.disasterState, SpecialRaceDisasterKind::None, sess.vehState.position);
        UseFreeRideWeather(sess);
        EvaluateSessionWeather(sess, sess.chaseCam.eye);
        BuildCompass(sess);
        sess.gameMenu.CloseResults();
        StopRtcCutscene(&sess.rtcPlayer);
        sess.raceEnd.Stop();
        sess.hasActiveHubTraffic = vehCount > 0u;
        if (sess.hasActiveHubTraffic)
            StartHubTraffic(sess);
        sess.music.Restart(&sess.musicPlayer);
    };
    // Behind a short black screen when the light changes with it; else the game goes on at once.
    const auto toFreeRide = [&] {
        const auto leave = [&] {
            if (sess.gameMenu.isOpen())
                sess.gameMenu.Close(r);
            leaveRace();
        };
        const bool lightChanges = !sess.userPickedWeather &&
            (sess.hasRaceWeather || std::fabs(sess.weatherState.timeOfDayHours - (DayClockRuns(sess) ? sess.dayClock.hour : 13.5f)) > 0.1f);
        if (lightChanges || ownBack() || sess.owedFilms.Owed(ZoneOfEvent(sess, sess.activeEventIdx)))
            BeginLeave(sess, leave);
        else
            leave();
    };
    const auto campEvent = [&](uint32_t hubIdx) {
        if (hubIdx < sess.careerCatalog.hubs.size())
            for (size_t ei = 0u; ei < sess.playableEvents.size(); ++ei)
                if (sess.playableEvents[ei].mode == PlayableEventMode::FreeRideHub &&
                    ConstZounaNameId(sess.playableEvents[ei].hubName.c_str()) == sess.careerCatalog.hubs[hubIdx].nameCrc)
                    return static_cast<uint32_t>(ei);
        return offshoreShackEventIdx;
    };
    const auto saveProfile = [&]() {
        SaveProfile(sess);
        if (!sess.hasRaceCourse)
            KeepUsedShaders();
    };
    const auto enterGame = [&]() {
        sess.gameMenu.Close(r);
        inMainMenu = false;
        sess.menuState.screen = MenuScreen::InGame;
    };
    // A race started by the player begins with the flight over the start and the countdown; play lists count at once.
    const auto countIn = [&] {
        if (!sess.hasRaceCourse)
            return;
        InitRaceSession(&sess.raceSession, sess.activeCourse, kRaceCountdownSec);
        sess.countCamera = !padScript.active();
        if (!padScript.active())
            StartRaceFlight(sess);
    };
    // From a menu, which stays until the screen is black.
    const auto startEvent = [&](uint32_t eventIdx) {
        BeginJump(r, sess, IsRace(sess.playableEvents[eventIdx % sess.playableEvents.size()]), [&, eventIdx] {
            enterGame();
            ActivatePlayableEvent(r, sess, eventIdx, &initialSpawnPos, &spawnYaw);
            countIn();
        });
    };
    // To the camp of a zone, with its menu.
    const auto goToCamp = [&](uint32_t hubIdx) {
        BeginJump(r, sess, false, [&, hubIdx, camp = campEvent(hubIdx)] {
            enterGame();
            ActivatePlayableEvent(r, sess, camp, &initialSpawnPos, &spawnYaw);
            UseFreeRideWeather(sess, true);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
            inMainMenu = true;
            sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
        });
    };
    // Into the camp of a closed zone (0x00481D70): taken to its spot all the same, the game says why it stays closed, and
    // OK leaves the player standing there in the free ride.
    const auto turnAwayAtCamp = [&](uint32_t hubIdx) {
        BeginJump(r, sess, false, [&, hubIdx] {
            const HubInfo& hub = sess.careerCatalog.hubs[hubIdx];
            for (const Usa1HubCampSpawn& camp : sess.hubCampSpawns)
                if (camp.hubNameCrc == hub.nameCrc)
                {
                    sess.looseObjects.Reset(&sess.usa1PhysicWorld);
                    InitVehicleState(&sess.vehState, GetActivePlayerModel(sess), {camp.startPos.x, camp.startPos.y, camp.startPos.z},
                                     camp.startYawRad, &TerrainQueryCallback, &sess.terrain);
                    InitChaseCamera(&sess.chaseCam, sess.vehState);
                }
            sess.gameMenu.Open(MenuData(sess, PauseMenuMode(sess)));
            sess.gameMenu.screens().ShowAlone(MenuPopup::HubLocked); // the box and nothing under it
            PlayMenuCue(sess, MenuSoundCue::PopupOpen);
        }, false);
    };
    // One frame of the open menu: input and what follows from it.
    std::function<void(const MenuEvent&)> applyMenuEvent;
    const auto stepGameMenu = [&]() {
        PlaceMapTrucks(sess);
        const bool asked = sess.gameMenu.screens().popup() == MenuPopup::LeaveRace;
        const MenuEvent ev = sess.gameMenu.Step(pad, kFixedDt);
        PlayMenuCue(sess, ev.sound);
        if (!asked && sess.gameMenu.screens().popup() == MenuPopup::LeaveRace)
            ReadVehiclesAhead(sess, true);
        applyMenuEvent(ev);
    };
    applyMenuEvent = [&](const MenuEvent& ev) {
        if (HandleProfileEvent(r, sess, ev))
        {
            // Graphics switched in a pause: the programs of the other preset now, behind the menu, and not one by one on the drive.
            if (gUsedShadersQuality >= 0 && gUsedShadersQuality != gQualityPreset.get())
            {
                FinishSubmit();
                LoadUsedShaders();
            }
            return;
        }
        switch (ev.kind)
        {
        case MenuEventKind::None:
            break;
        case MenuEventKind::Close:
            if (inMainMenu)
                startEvent(sess.activeEventIdx);
            else
                sess.gameMenu.Close(r);
            break;
        case MenuEventKind::StartCareer:
        case MenuEventKind::StartChallenge:
            if (ev.value < 0)
                break;
            if (ev.kind == MenuEventKind::StartCareer)
                sess.menuState.selectedDifficulty = DifficultyOf(ev);
            if (!RaceWaitsForTutorials(sess, ev))
                startEvent(static_cast<uint32_t>(ev.value));
            break;
        case MenuEventKind::RestartRace:
            startEvent(sess.activeEventIdx);
            break;
        case MenuEventKind::LeaveRace:
            toFreeRide();
            break;
        case MenuEventKind::GoToCamp:
            sess.profileSave.selectedEventIdx = campEvent(static_cast<uint32_t>(ev.value)); // saved before the jump
            goToCamp(static_cast<uint32_t>(ev.value));
            break;
        case MenuEventKind::FlyToHeliport:
        {
            // A free-ride event at the heliport, made from the one of its zone's camp and used again every time.
            PlayableEvent at = sess.playableEvents[campEvent(static_cast<uint32_t>(ev.zone))];
            at.idName = kHeliportEvent;
            at.mode = PlayableEventMode::FreeRideHub;
            at.spawnPos = {static_cast<float>(ev.value), 0.0f, static_cast<float>(ev.extra)};
            uint32_t slot = 0u;
            while (slot < sess.playableEvents.size() && sess.playableEvents[slot].idName != kHeliportEvent)
                ++slot;
            if (slot == sess.playableEvents.size())
                sess.playableEvents.push_back(at);
            else
                sess.playableEvents[slot] = at;
            BeginJump(r, sess, false, [&, slot] {
                enterGame();
                ActivatePlayableEvent(r, sess, slot, &initialSpawnPos, &spawnYaw);
                startAirlift();
            });
            break;
        }
        case MenuEventKind::EditorSave:
        {
            const MenuEditorData& editor = sess.gameMenu.screens().data().editor;
            const uint32_t slot = static_cast<uint32_t>(ev.value);
            const bool stored = StoreEditedRace(editor.races[slot % kEditorSlots], slot, sess.careerCatalog, &sess.profileSave);
            if (stored)
                saveProfile();
            LOG("MENU race %d saved=%d points=%u\n", static_cast<int>(ev.value), stored ? 1 : 0,
                static_cast<unsigned>(editor.races[slot % kEditorSlots].points.size()));
            break;
        }
        case MenuEventKind::EditorDelete:
            sess.profileSave.DeleteCustomRaceSlot(static_cast<uint32_t>(ev.value));
            saveProfile();
            LOG("MENU race %d deleted\n", static_cast<int>(ev.value));
            break;
        case MenuEventKind::EditorTry:
            LoadEditorFromProfileSlot(&sess.menuState.editor, sess.profileSave, static_cast<uint32_t>(ev.value),
                                      sess.trText.Empty() ? nullptr : &sess.trText);
            LOG("MENU race %d try checkpoints=%u\n", static_cast<int>(ev.value),
                static_cast<unsigned>(sess.menuState.editor.checkpointCount));
            BeginJump(r, sess, true, [&] {
                bool launchNow = false;
                handleFullMenuAction(MenuAction::LaunchCustomRace, sess.menuState.selectedWeatherIdx, &initialSpawnPos,
                                     &spawnYaw, &launchNow);
                if (!launchNow)
                {
                    UsePreset(sess, "no race");
                    return;
                }
                enterGame();
                countIn();
            });
            break;
        case MenuEventKind::PlaceRace:
        {
            CustomRaceEditorState& editor = sess.menuState.editor;
            if (!editor.freeRoamPlacement.active)
            {
                int32_t freeSlot = sess.profileSave.FindFirstFreeCustomRaceSlot();
                if (freeSlot < 0)
                    freeSlot = static_cast<int32_t>(editor.activeSlot % kMaxSavedCustomRaces);
                BeginFreeRoamEditorPlacement(editor, freeSlot, sess.vehState.position);
            }
            else
            {
                if (FinalizeFreeRoamEditorToProfile(editor, sess.profileSave))
                    saveProfile();
                editor.freeRoamPlacement.active = false;
            }
            LOG("MENU custom race placing=%d slot=%d checkpoints=%u\n", editor.freeRoamPlacement.active ? 1 : 0,
                static_cast<int>(editor.freeRoamPlacement.slotIdx), static_cast<unsigned>(editor.checkpointCount));
            sess.gameMenu.Close(r);
            break;
        }
        default:
            break;
        }
        if (MenuEventWritesProfile(ev.kind))
            saveProfile();
    };
    sess.tutorials.enabled = !padScript.active() || sess.tutorialsInScript; // a list may have begun or asked for them since
    if (startEnded != 0u)
        sess.startScreen.DropTitle(sess.sharedCatalog);
    if (chosen.kind != MenuEventKind::None)
    {
        // Out of the loading picture into what the player chose there
        sess.menuState.screen = MenuScreen::TopMenu;
        sess.jump.cover = 1.0f;
        sess.jump.waited = 1u;
        sess.startCover = true;
        sess.loadingSec = kLoadingPictureAfter; // the loading picture of the start stays until the place is whole
        applyMenuEvent(chosen);
    }
    else if (startEnded != 0u)
    {
        // The menu stays as it is, the world comes in behind it
        sess.menuState.screen = MenuScreen::TopMenu;
        SaveProfile(sess); // with what the arrival at the camp found
        if (!sess.gameMenu.isOpen())
            sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
        else
            sess.gameMenu.Update(MenuData(sess, MenuMode::Camp)); // the map knows the player now
        sess.startBackdrop = 1.0f;
    }
    uint64_t prevInteractiveUs = platform::GetProcessTimeMicros();
    float simAccumSec = 0.0f;
    // Real-time 60 Hz fixed-timestep accumulator for interactive play (keeps padScript deterministic).
    const auto takeSimSteps = [&](float realDt) {
        simAccumSec = padScript.active() ? kFixedDt : std::min(simAccumSec + realDt, 4.0f * kFixedDt);
        int steps = 0;
        while (simAccumSec >= kFixedDt && steps < 4)
        {
            simAccumSec -= kFixedDt;
            ++steps;
        }
        return steps == 0 && padScript.active() ? 1 : steps;
    };
    float menuAnimSec = startSeconds;
    platform::PadState polled = pad; // what is really held, for a player's game
    while (interactivePlay)
    {
        const uint64_t t0 = platform::GetProcessTimeMicros();
        const float realDt = padScript.active()
            ? kFixedDt
            : std::min(std::max(static_cast<float>(t0 - prevInteractiveUs) * 1e-6f, 0.001f), 0.1f);
        LogJumpAndFlight(sess, static_cast<uint32_t>(t0 - prevInteractiveUs));
        LogFinish(sess, static_cast<uint32_t>(t0 - prevInteractiveUs));
        prevInteractiveUs = t0;
        ++interactiveTick;
        CountPlayedTime(sess.profileSave.stats, realDt);
        if (inMainMenu || sess.gameMenu.isOpen() || sess.rtcPlayer.active || sess.gameMenu.resultsOpen() || sess.tutorials.open())
            FinishSubmit();
        if (testRun)
            platform::PollPadState(&pad); // the pad script goes on from its own last pad
        else
        {
            platform::PollPadState(&polled);
            pad = quitPair.Without(polled);
        }
        perf::InputRead();
        platform::stubs::UpdateDirectSound(realDt);
        DropVehiclesAhead(sess);
        // Behind the black screen and in a camp the pictures wait, so that the first one that shows is whole
        shaders::SetLateReads(gLateShaders.get() > 0 && !inMainMenu && sess.jump.cover < 1.0f);
        const bool heldPicture = padScript.active() && !padScript.name().empty(); // `snap`: the end of a race waits
        sess.raceEnd.Step(heldPicture ? 0.0f : realDt, sess.gameMenu.resultsOpen());
        if (padScript.active() || playStart)
        {
            const std::string line = padScript.line();
            const PadScript::Step step = padScript.Next(&pad);
            const MenuScreens& menu = sess.gameMenu.screens();
            if (padScript.newLine())
                LOG("PLAY '%s' -> title=%d camp=%d menu=%d mode=%d tab=%d view=%d popup=%d race=%d event=%u vehicle=%u fuel=%u heap_kb=%u quality=%d\n",
                    line.c_str(), sess.menuState.screen == MenuScreen::TitlePressStart ? 1 : 0, inMainMenu ? 1 : 0,
                    menu.isOpen() ? 1 : 0, static_cast<int>(menu.data().mode), static_cast<int>(menu.tab()),
                    static_cast<int>(menu.screen()), static_cast<int>(menu.popup()), sess.hasRaceCourse ? 1 : 0,
                    static_cast<unsigned>(sess.activeEventIdx), static_cast<unsigned>(sess.selectedVehicle),
                    static_cast<unsigned>(sess.profileSave.totalFuel), static_cast<unsigned>(mallinfo().uordblks / 1024),
                    gQualityPreset.get());
            if (const std::string name = padScript.TakeEvent(); !name.empty())
            {
                MenuEvent chosen;
                for (size_t i = 0u; i < sess.playableEvents.size() && chosen.kind == MenuEventKind::None; ++i)
                    if (IsRace(sess.playableEvents[i]) && strcasecmp(sess.playableEvents[i].idName.c_str(), name.c_str()) == 0)
                    {
                        chosen.kind = MenuEventKind::StartChallenge;
                        chosen.value = static_cast<int32_t>(i);
                    }
                LOG("PLAY event '%s' %s\n", name.c_str(), chosen.kind == MenuEventKind::None ? "not found" : "starts");
                applyMenuEvent(chosen);
            }
            // The line comes while the race of `event` still loads: it waits for the race.
            if (const float kmh = sess.hasRaceCourse && sess.raceSession.phase < RacePhase::Finished ? padScript.TakeRivalKmh() : 0.0f; kmh > 0.0f)
            {
                const float seconds = PlayRaceSeconds(sess, kmh);
                SetAiRacePackSchedule(&sess.aiRacePack, sess.activeCourse, 2u, seconds);
                LOG("PLAY rivals plan %.0f s for '%s'\n", static_cast<double>(seconds), sess.activeCourse.name.c_str());
            }
            if (step == PadScript::Step::Done)
            {
                FinishProfileSave();
                sceIoRemove(sess.profileSavePath.c_str());
                LOG("REFVIEW DONE\n");
                break;
            }
            if (step == PadScript::Step::Snap && HoldForSnap(&padScript))
                LogWorld(sess, padScript.name().c_str());
        }

        if (testRun && QuitPair::Held(pad))
            break;

        if (inMainMenu)
            pad = firstStart.Without(pad, sess.gameMenu.isOpen());
        else
            firstStart.End();

        // Tutorial pop-ups: what asks for them, and their input. Under one the game stands still.
        bool tutorialHeld = false;
        {
            const bool busy = sess.rtcPlayer.active || sess.jump.cover > 0.0f || sess.gameMenu.resultsOpen();
            uint32_t seen = sess.profileSave.tutorialsSeen;
            sess.tutorials.Watch(sess.profileSave);
            if (sess.gameMenu.isOpen() && (sess.jump.go || sess.tutorialStart.kind != MenuEventKind::None))
                ; // this page is about to go
            else if (sess.gameMenu.isOpen())
                sess.tutorials.OnMenu(sess.gameMenu.screens(), seen);
            else if (!inMainMenu && !busy && !sess.hasRaceCourse)
            {
                sess.tutorials.Request(Tutorial::FreeRide, seen);
                for (uint32_t i = 0u; i < static_cast<uint32_t>(Tutorial::Count); ++i)
                    if ((sess.tutorialsAsked >> i) & 1u)
                        sess.tutorials.Request(static_cast<Tutorial>(i), seen);
                sess.tutorials.OnCompass(sess.compassSeen, seen);
                for (uint32_t i = 0u; i < sess.compassSeen.challenges; ++i)
                    sess.notices.Queue(MakeFindNotice(FindNotice::ChallengeSpotted));
                for (uint32_t i = 0u; i < sess.compassSeen.liveries; ++i)
                    sess.notices.Queue(MakeFindNotice(FindNotice::LiverySpotted));
                for (uint32_t i = 0u; i < sess.compassSeen.vistas; ++i)
                    sess.notices.Queue(MakeFindNotice(FindNotice::VistaSpotted));
                sess.compassSeen = CompassSeen();
            }
            if (sess.tutorials.open())
                sess.drivePad.Away(pad);
            bool finished = false;
            tutorialHeld = sess.tutorials.Step(&pad, !busy && (!inMainMenu || sess.gameMenu.isOpen()), &seen, &finished);
            if (finished)
            {
                PlayMenuCue(sess, MenuSoundCue::Start);
                sess.profileSave.tutorialsSeen = seen;
                saveProfile();
            }
            if (!sess.tutorials.open() && sess.tutorialPopup.loaded())
            {
                FinishSubmit();
                sess.tutorialPopup.Release();
            }
            if (!sess.tutorials.open() && sess.tutorialStart.kind != MenuEventKind::None)
            {
                const uint32_t event = static_cast<uint32_t>(sess.tutorialStart.value);
                sess.tutorialStart = MenuEvent();
                startEvent(event);
            }
        }

        if (inMainMenu || sess.gameMenu.isOpen() || sess.rtcPlayer.active || sess.gameMenu.resultsOpen())
            sess.drivePad.Away(pad);

        if (StepJump(sess, realDt))
        {
            simAccumSec = 0.0f;
            menuAnimSec += realDt;
            MuteVehicleSounds(sess);
            StepMusic(sess, realDt);
            StepWorldStreaming(r, sess, interactiveTick);
            if (inMainMenu)
                DrawMenuFrame(r, rz, sess, menuAnimSec, realDt);
            else
                DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else if (inMainMenu)
        {
            simAccumSec = 0.0f;
            menuAnimSec += realDt;
            if (sess.menuState.screen == MenuScreen::TitlePressStart)
            {
                // Everything was loaded before the first picture: the menu opens at once
                saveProfile(); // keeps the counters of the profile pages
                sess.menuState.screen = MenuScreen::TopMenu;
                sess.startScreen.DropTitle(sess.sharedCatalog);
                sess.gameMenu.Open(MenuData(sess, MenuMode::Camp));
                prevInteractiveUs = platform::GetProcessTimeMicros();
            }
            else
                stepGameMenu();
            // The clock stands in the camp as in the original: the light does not change under the pages. A change of
            // the weather still blends over.
            StepWeatherDaylight(&sess.weatherState, realDt);
            MuteVehicleSounds(sess);
            StepMusic(sess, realDt);
            if (inMainMenu)
                DrawMenuFrame(r, rz, sess, menuAnimSec, realDt);
            else
                DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else if (sess.gameMenu.resultsOpen())
        {
            padScript.Arrived();
            sess.playerDriver.reset();
            const RaceResultAction action = sess.gameMenu.StepResults(pad, realDt, sess.vehState.recovery.active);
            if (action == RaceResultAction::FreeRide)
                toFreeRide();
            else if (action == RaceResultAction::Retry)
                startEvent(sess.activeEventIdx);
            else if (action == RaceResultAction::Camp)
                goToCamp(FindHubIndexByNameOrCrc(sess.careerCatalog, sess.playableEvents[sess.activeEventIdx].hubName));
            if (action != RaceResultAction::None)
            {
                prevInteractiveUs = platform::GetProcessTimeMicros();
                simAccumSec = 0.0f;
                MuteVehicleSounds(sess);
                StepMusic(sess, realDt);
            }
            else
            {
                StepWeatherDaylight(&sess.weatherState, realDt);
                StepDayClock(sess, realDt);
                const int steps = heldPicture ? 0 : takeSimSteps(realDt);
                StepRaceEnding(sess, HoldPutBack(sess, realDt) ? 0 : steps);
                StepSoundAndStreaming(r, sess, static_cast<uint32_t>(interactiveTick), realDt, true);
            }
            DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else if (tutorialHeld && sess.tutorials.open() && !sess.gameMenu.isOpen())
        {
            simAccumSec = 0.0f;
            MuteVehicleSounds(sess);
            StepMusic(sess, realDt);
            DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else if (sess.gameMenu.isOpen())
        {
            simAccumSec = 0.0f;
            stepGameMenu();
            MuteVehicleSounds(sess);
            StepMusic(sess, realDt);
            DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else if (sess.rtcPlayer.active)
        {
            simAccumSec = 0.0f;
            if (pad.WasPressed(platform::kPadConfirm) || pad.WasPressed(platform::kPadStart))
                SkipRtcCutscene(&sess.rtcPlayer);
            if (!StepRtcCutscene(&sess.rtcPlayer, realDt, &sess.rtcOut) || sess.rtcOut.finished)
                StopRtcCutscene(&sess.rtcPlayer);
            if (!sess.rtcPlayer.active && sess.hasRaceCourse && sess.raceSession.phase == RacePhase::Countdown)
                SettleOnGrid(sess);
            StepWeatherDaylight(&sess.weatherState, realDt);
            StepDayClock(sess, realDt);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);
            StepVehicleSounds(sess, realDt);
            StepMusic(sess, realDt);
            DrawIngameFrame(r, rz, sess, realDt, nullptr);
        }
        else
        {
            StepNotices(sess, realDt);

            if (pad.IsHeld(platform::kPadStart)) // may load something
                FinishSubmit();
            const auto nextView = [&sess] {
                const RetailCameraView view = NextRetailCameraView(sess.chaseCam.retail.view);
                sess.chaseCam.retail.view = view;
                sess.menuState.options.cameraDistance = view == RetailCameraView::Hood ? CameraDistancePreset::Near
                    : (view == RetailCameraView::Far ? CameraDistancePreset::Far : CameraDistancePreset::Default);
                sess.profileSave.options.cameraDistance = sess.menuState.options.cameraDistance;
            };
            // L + Start -> next camera view (near, hood, far), unless Options > Controls gave that a button of its own;
            // plain Start -> the pause menu.
            const uint32_t viewButton = sess.controls.Of(ControlAction::View);
            if (pad.WasPressed(platform::kPadStart))
            {
                if (viewButton == 0u && pad.IsHeld(platform::kPadL1))
                    nextView();
                else
                {
                    PlayMenuCue(sess, MenuSoundCue::Start);
                    saveProfile(); // keeps the counters of the profile pages
                    sess.gameMenu.Open(MenuData(sess, PauseMenuMode(sess)));
                }
            }
            if (!sess.hasRaceCourse && sess.menuState.editor.freeRoamPlacement.active)
            {
                if (sess.menuState.editor.freeRoamPlacement.noticeTimer > 0.0f)
                {
                    sess.menuState.editor.freeRoamPlacement.noticeTimer =
                        std::max(0.0f, sess.menuState.editor.freeRoamPlacement.noticeTimer - kFixedDt);
                }
                if (pad.WasPressed(platform::kPadConfirm))
                    DropFreeRoamEditorCheckpoint(sess.menuState.editor, sess.vehState.position);
                else if (pad.WasPressed(platform::kPadTriangle))
                    UndoFreeRoamEditorCheckpoint(sess.menuState.editor);
            }

            StepWeatherDaylight(&sess.weatherState, realDt);
            StepDayClock(sess, realDt);
            StepRaceWeather(sess);
            EvaluateSessionWeather(sess, sess.chaseCam.eye);

            platform::PadState ride = sess.drivePad.Ride(pad);
            if (!sess.hasRaceCourse && sess.menuState.editor.freeRoamPlacement.active) // Triangle takes a point back
            {
                ride.held &= ~static_cast<uint32_t>(platform::kPadTriangle);
                ride.pressed &= ~static_cast<uint32_t>(platform::kPadTriangle);
            }
            if (ride.pressed & viewButton)
                nextView();
            ride = sess.controls.Apply(ride); // from here on the buttons stand where the default ones are
            if ((ride.pressed & platform::kPadSelect) && !sess.gameMenu.isOpen()) // the map, as on the PlayStation 3
            {
                PlayMenuCue(sess, MenuSoundCue::Start);
                saveProfile();
                sess.gameMenu.Open(MenuData(sess, PauseMenuMode(sess)));
                sess.gameMenu.screens().Show(MenuTab::Map, MenuView::Tab, 0);
            }
            if (GpsTogglePressed(ride))
            {
                // One switch, as in the original: it sets what Options > Display calls "GPS" (world+0x33F3).
                GameOptionsState& gps = sess.menuState.options;
                gps.navigatorShown = gps.navigator3dEnabled = !(gps.navigatorShown && gps.navigator3dEnabled);
                sess.profileSave.options = sess.menuState.options;
                WriteProfile(sess);
                std::printf("RIDE 3D GPS shown=%d\n", sess.menuState.options.navigatorShown ? 1 : 0);
            }
            VehicleInput vInput = BuildVehicleInputFromPad(ride);
            // A play script that drives: the computer takes the wheel of the player's vehicle, as in the `race` check.
            if (padScript.driving() && sess.hasRaceCourse && sess.aiRacePack.initialized && !sess.playerDriver)
            {
                const MissionTimeInfo* times = sess.careerCatalog.FindMissionTimeByCrc(sess.activeCourse.nameCrc);
                const float seconds = padScript.driveKmh() > 0.0f ? PlayRaceSeconds(sess, padScript.driveKmh()) : times ? times->goldSec : 0.0f;
                sess.playerDriver.reset(new AiOpponentState());
                StartPlayerDriver(sess.aiRacePack, sess.activeCourse, sess.vehState, seconds, sess.playerDriver.get());
            }
            else if (!padScript.driving() && padScript.active())
                sess.playerDriver.reset();
            if (padScript.hunting() && !sess.huntDriver)
                sess.huntDriver.reset(new HuntDriver());
            else if (sess.huntDriver && (!padScript.hunting() || !HuntPrey(sess)))
            {
                EndHunt(sess);
                padScript.Arrived();
            }
            if (AiOpponentState* driver = sess.playerDriver.get(); driver && padScript.active() && driver->driver.resetWanted)
                PutBackPlayerDriver(sess, driver);
            float put[3];
            const bool sets = padScript.TakePut(put) || PlaceToMeet(sess, padScript.TakeMeet(), put);
            if (sets && !sess.hasRaceCourse)
            {
                sess.looseObjects.Reset(&sess.usa1PhysicWorld); // as every way to another place
                InitVehicleState(&sess.vehState, GetActivePlayerModel(sess), {put[0], sess.vehState.position.y, put[1]}, put[2],
                                 &TerrainQueryCallback, &sess.terrain);
                InitChaseCamera(&sess.chaseCam, sess.vehState);
            }
            const Vec3f prevVehPos = sess.vehState.position;
            const RetailSurfaceSource surfaces = SessionSurfaces(sess);
            const ComputerVehicleContext computerVehicles = SessionComputerVehicles(sess, surfaces);

            int simSteps = takeSimSteps(realDt);
            if (HoldPutBack(sess, realDt))
                simSteps = 0; // vehicles, opponents and the clock of the race (0x00680F90, 0x00633190)

            for (int simStep = 0; simStep < simSteps; ++simStep)
            {
                StepSessionVehicles(sess, sess.huntDriver ? DriveHunt(sess, kFixedDt) :
                                    sess.playerDriver && padScript.active() ? DrivePlayer(*sess.playerDriver, &sess.vehState) : vInput,
                                    computerVehicles, kFixedDt);
                StepStuntTracker(&sess.stuntTracker, sess.vehState, kFixedDt);
                StepDisaster(sess, kFixedDt);
                StepSessionCamera(sess, pad.rx, pad.ry);
                StepFallingWeather(sess, kFixedDt);
                StepSessionEffects(sess, surfaces, kFixedDt);
                StepSessionPilots(sess, kFixedDt);

                // The odometer counts what the original counts (0x0042D3E0): speed times time, so teleports and respawns add nothing.
                const float driven = HudOdometerStep(sess.vehState.velocity, kFixedDt);
                sess.profileSave.totalDistanceMeters += driven;
                CountDrivingStats(sess, driven);
                if (sess.putBackClock.Stops(sess.vehState.recovery))
                    simSteps = simStep + 1;
            }

            // Trophies that only the ride can show: a fall, camp to camp without a jump, distance, a race without a
            // wreck or without the GPS.
            if (sess.hasRaceCourse)
            {
                if (sess.raceSession.phase == RacePhase::Countdown)
                    sess.trophyWatch.raceWrecked = sess.trophyWatch.raceGps = false;
                else
                {
                    const GameOptionsState& o = sess.menuState.options;
                    sess.trophyWatch.raceWrecked |= sess.vehState.isWrecked;
                    sess.trophyWatch.raceGps |= o.navigatorShown && o.navigator3dEnabled;
                }
            }
            {
                bool airborne = true;
                for (uint32_t w = 0u; w < kVehicleWheelCount; ++w)
                    airborne = airborne && !sess.vehState.wheelGrounded[w];
                TrophyFacts facts;
                if (sess.trophyWatch.Step(sess.careerCatalog, sess.vehState.position, airborne, sess.vehState.recovery.count,
                                          !sess.hasRaceCourse, sess.profileSave.stats.freeRideMeters, &facts))
                {
                    const uint64_t before = sess.profileSave.unlockedTrophiesMask;
                    CheckTrophies(sess, facts);
                    if (before != sess.profileSave.unlockedTrophiesMask)
                        WriteProfile(sess);
                }
            }

            // Driving into a camp's ring takes the player into the camp. Not in runs that compare pictures or measure.
            if (sess.hasRaceCourse || sess.menuState.editor.freeRoamPlacement.active)
                sess.campInside = kCampUnknown;
            else if (sess.announceTrophies && !sess.gameMenu.isOpen())
            {
                const int32_t hub = CampEntered(sess.careerCatalog, sess.vehState.position, &sess.campInside);
                if (hub >= 0 && static_cast<size_t>(hub) < sess.careerCatalog.hubs.size())
                {
                    LOG("CAMP: driven into hub %d\n", static_cast<int>(hub));
                    if (IsHubUnlocked(sess.careerCatalog.hubs[static_cast<size_t>(hub)], sess.profileSave.totalStars))
                    {
                        sess.profileSave.selectedEventIdx = campEvent(static_cast<uint32_t>(hub)); // saved before the jump
                        saveProfile();
                        goToCamp(static_cast<uint32_t>(hub));
                    }
                    else
                        turnAwayAtCamp(static_cast<uint32_t>(hub));
                }
            }

            // Clear Free-Roam 3D GPS Pin automatically once the player arrives within 30 m of the pinned destination.
            if (!sess.hasRaceCourse && sess.menuState.gpsPinActive)
            {
                const float pdx = sess.menuState.gpsPinPos.x - sess.vehState.position.x;
                const float pdz = sess.menuState.gpsPinPos.z - sess.vehState.position.z;
                if ((pdx * pdx + pdz * pdz) <= 30.0f * 30.0f)
                    sess.menuState.gpsPinActive = false;
            }

            // Stage R1c + R1d + R2b: Free-Roam Fuel Barrels, Heliport/Vista/Livery discovery, Doppler/Maverick captures
            if (!sess.hasRaceCourse)
            {
                std::vector<uint32_t> gone;
                if (const FuelDrumsTaken found = sess.props.CollectBarrels(sess.vehState.position, PlayerNoseMeters(sess), &gone); found.fuel > 0u)
                {
                    for (const uint32_t node : gone)
                        sess.looseObjects.Remove(node, &sess.usa1PhysicWorld);
                    LOG("PROPS: %u barrels collected for %u fuel, their list put right in %u us\n", static_cast<unsigned>(found.drums),
                        static_cast<unsigned>(found.fuel), static_cast<unsigned>(sess.props.CollectMicros()));
                    sess.totalFuelBarrelsCollected += found.drums;
                    sess.profileSave.totalFuel = std::min(sess.profileSave.totalFuel + found.fuel, 99999999u); // 0x0051D600
                    sess.profileSave.fuelDrumsCollected += found.drums;
                    sess.notices.Queue(MakeFuelNotice(found.fuel, sess.profileSave.totalFuel));
                    CheckTrophies(sess);
                    WriteProfile(sess);
                }

                if (const CompassPlace* const find = StepFinds(sess))
                {
                    ++sess.totalFreeRoamDiscoveries;
                    sess.holdingsDue = sess.holdingsDue || find->kind == CompassPlace::Kind::Livery;
                    if (find->kind == CompassPlace::Kind::Vista)
                        sess.notices.Queue(MakeFindNotice(FindNotice::VistaFound));
                    else if (find->kind == CompassPlace::Kind::Livery) // a heliport is noted without a sign (0x004ED0A0)
                    {
                        sess.notices.Queue(MakeFindNotice(FindNotice::LiveryFound,
                                                          VehicleNameOf(sess, sess.careerCatalog.vehicleLiveries[find->index].meshIdCrc)));
                    }
                    CheckTrophies(sess);
                    WriteProfile(sess);
                }

                if (sess.hasActiveHubTraffic && sess.hubTrafficPack.initialized)
                {
                    HubSpecialCaptureEvent capEv = {};
                    if (CheckFreeRoamSpecialVehicleCapture(&sess.hubTrafficPack, &capEv))
                    {
                        ++sess.totalFreeRoamDiscoveries;
                        sess.tutorials.Request(TutorialForCapture(capEv.kind), sess.profileSave.tutorialsSeen);
                        LOG("CAUGHT: %s of line %d\n", capEv.kind == HubSpecialVehicleKind::Maverick ? "Maverick" : "truck",
                            static_cast<int>(capEv.sourceZoneIndex));
                        const uint32_t number = SpecialVehicleNumber(sess.aiTrafficCatalog.trafficZones,
                                                                     static_cast<uint32_t>(capEv.sourceZoneIndex));
                        if (capEv.kind == HubSpecialVehicleKind::Maverick)
                        {
                            const int32_t mavPlayIdx = sess.categoryVehBank.FindPlayableVehicleByMeshCrc(capEv.meshIdCrc);
                            if (mavPlayIdx >= 0)
                                sess.profileSave.SetVehicleOwned(static_cast<uint32_t>(mavPlayIdx), true);
                            sess.holdingsDue = true;
                            sess.profileSave.MarkMaverickDiscovered(number);
                        }
                        else
                        {
                            sess.profileSave.MarkRadarDiscovered(number);
                            RevealByTruck(sess.careerCatalog, capEv.kind,
                                          sess.aiTrafficCatalog.trafficZones[capEv.sourceZoneIndex].hubCrc, &sess.profileSave);
                        }
                        sess.notices.ShowNow(MakeCaughtNotice(capEv.kind, VehicleNameOf(sess, capEv.meshIdCrc))); // pays nothing (0x005C53B0)
                        CheckTrophies(sess);
                        WriteProfile(sess);
                    }
                }
            }

            if (sess.hasRaceCourse)
            {
                const float raceDt = simSteps > 0 ? static_cast<float>(simSteps) * kFixedDt : 0.0f;
                StepRaceSession(
                    &sess.raceSession, sess.activeCourse, prevVehPos, sess.vehState.position,
                    sess.vehState.headingRad, raceDt);
                if (sess.aiRacePack.initialized)
                {
                    StepChallengeAiRules(&sess.raceSession, sess.activeCourse, &sess.aiRacePack,
                                         sess.vehState, &sess.terrain, raceDt);
                    EvaluateRaceStandings(sess.aiRacePack, sess.activeCourse, sess.vehState, sess.raceSession,
                                          &sess.aiRacePack.standings);
                }
                if (sess.raceSession.phase == RacePhase::Finished && !sess.raceCompletionRecorded)
                {
                    sess.raceCompletionRecorded = true;
                    sess.profileSave.selectedVehicleIdx = OwnVehicle(sess);
                    if (sess.playableEvents[sess.activeEventIdx].idName != kHeliportEvent) // it is not in the list of the next start
                        sess.profileSave.selectedEventIdx = sess.activeEventIdx;
                    sess.profileSave.selectedWeatherIdx = static_cast<uint8_t>(sess.weatherState.targetPreset);
                    sess.profileSave.preferredHour = sess.weatherState.timeOfDayHours;
                    sess.profileSave.totalStuntsCompleted += sess.stuntTracker.totalStuntsCompleted;
                    sess.stuntTracker.totalStuntsCompleted = 0u; // counted: the next finish adds only its own
                    if (sess.stuntTracker.longestJumpMeters > sess.profileSave.longestJumpMeters)
                        sess.profileSave.longestJumpMeters = sess.stuntTracker.longestJumpMeters;
                    if (sess.stuntTracker.maxAirTimeSec > sess.profileSave.maxAirTimeSec)
                        sess.profileSave.maxAirTimeSec = sess.stuntTracker.maxAirTimeSec;

                    const PlayableEvent& finEv = sess.playableEvents[sess.activeEventIdx];
                    const uint32_t finishPlace = sess.aiRacePack.initialized ? sess.aiRacePack.standings.playerRank : 1u;
                    const RaceRewardKind rewardKind = RewardKindOfEvent(finEv);
                    const bool playerWon = rewardKind == RaceRewardKind::Career ? finishPlace <= 1u
                                                                                : ChallengeWon(sess.raceSession.ruleMode, finishPlace);
                    IngameSession::FinishClock& clock = sess.finishClock;
                    clock = IngameSession::FinishClock();
                    clock.beganUs = t0;
                    const uint64_t t1 = platform::GetProcessTimeMicros();
                    RaceResultData result = SettleRace(sess, &sess.profileSave, playerWon, sess.raceSession.finishTimeSec,
                                                       sess.raceRewards, &clock.reward);
                    const uint64_t t2 = platform::GetProcessTimeMicros();
                    TrophyFacts raceFacts;
                    if (rewardKind == RaceRewardKind::Career && playerWon)
                    {
                        raceFacts.wonWithoutCrash = !sess.trophyWatch.raceWrecked;
                        raceFacts.wonWithoutGps = !sess.trophyWatch.raceGps;
                    }
                    sess.holdingsDue = sess.holdingsDue || playerWon; // counted behind the next black
                    CheckTrophies(sess, raceFacts);
                    sess.gameMenu.OpenResults(std::move(result));
                    sess.raceEnd.Begin(sess.vehState.position, sess.vehState.headingRad);
                    ReadVehiclesAhead(sess);
                    const uint64_t t3 = platform::GetProcessTimeMicros();
                    WriteProfile(sess);
                    clock.result = static_cast<uint32_t>(t2 - t1) - clock.reward;
                    clock.pages = static_cast<uint32_t>(t3 - t2);
                    clock.save = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t3);
                    clock.loads = sess.gameMenu.resultsStats().loads;
                }
                else if (sess.raceSession.phase == RacePhase::Failed && !sess.raceCompletionRecorded)
                {
                    sess.raceCompletionRecorded = true;
                    EarlierRewards(sess, sess.raceRewards);
                    sess.finishClock = IngameSession::FinishClock();
                    sess.finishClock.beganUs = t0;
                    sess.finishClock.loads = sess.gameMenu.resultsStats().loads;
                    const uint64_t t1 = platform::GetProcessTimeMicros();
                    sess.gameMenu.OpenResults(MakeRaceResult(sess, sess.profileSave, false, sess.raceRewards));
                    sess.finishClock.pages = static_cast<uint32_t>(platform::GetProcessTimeMicros() - t1);
                    sess.raceEnd.Begin(sess.vehState.position, sess.vehState.headingRad);
                    ReadVehiclesAhead(sess);
                }
            }

            if (padScript.active() && sess.finishClock.beganUs == t0)
                LOG("PLAY race '%s' %s after %.2f s, place %u of %u, fuel=%u\n", sess.activeCourse.name.c_str(),
                    sess.raceSession.phase == RacePhase::Finished ? "finished" : "failed", static_cast<double>(sess.raceSession.elapsedRaceSec),
                    static_cast<unsigned>(sess.aiRacePack.standings.playerRank), static_cast<unsigned>(sess.aiRacePack.standings.totalRacers),
                    static_cast<unsigned>(sess.profileSave.totalFuel));

            const uint64_t beforeStreaming = platform::GetProcessTimeMicros();
            StepSoundAndStreaming(r, sess, static_cast<uint32_t>(interactiveTick), realDt, true);

            if (sess.vehState.speedKmh > peakSpeedKmh)
                peakSpeedKmh = sess.vehState.speedKmh;
            if (sess.vehState.gear > peakGear)
                peakGear = sess.vehState.gear;

            AllowSubmitAhead();
            const uint64_t beforeDraw = platform::GetProcessTimeMicros();
            DrawIngameFrame(r, rz, sess, realDt, nullptr);
            if (sess.finishClock.beganUs == t0) // the race ended in this picture
            {
                sess.finishClock.world = static_cast<uint32_t>(beforeDraw - beforeStreaming);
                sess.finishClock.draw = static_cast<uint32_t>(platform::GetProcessTimeMicros() - beforeDraw);
                sess.finishClock.page = sess.gameMenu.cost().resultsMicros;
            }
        }

        const uint64_t elapsed = platform::GetProcessTimeMicros() - t0;
        if (elapsed < 16667ull)
            platform::SleepMicros(static_cast<uint32_t>(16667ull - elapsed));
    }

    FinishProfileSave();
    KeepUsedShaders();
    const float dx = sess.vehState.position.x - initialSpawnPos.x;
    const float dy = sess.vehState.position.y - initialSpawnPos.y;
    const float dz = sess.vehState.position.z - initialSpawnPos.z;
    const float totalDist = std::sqrt(dx * dx + dy * dy + dz * dz);

    unsigned stubFuncs = 0, stubCalls = 0;
    GetStubTotals(&stubFuncs, &stubCalls);
    LogStubSummary();

    const bool step3Ok = (g_queueDrawCalls > 0u) && (g_queueDrawErrors == 0u) &&
                         (!isAutomatedRun || (peakSpeedKmh >= 35.0f && totalDist >= 35.0f)) &&
                         (stubFuncs == 0u && stubCalls == 0u);
    const struct mallinfo miStep3 = mallinfo();
    const shaders::BuildStats& endSh = shaders::Stats();
    LOG("STEP 3 %s: draws=%u errors=%u peakSpeed=%.1f km/h dist=%.1f m gear=%d cp=%u/%u stubs=%u/%u opaqueGxp=%u(%u/%u) heap=%u/%u KiB\n",
        step3Ok ? "PASS" : "FAIL",
        static_cast<unsigned>(g_queueDrawCalls),
        static_cast<unsigned>(g_queueDrawErrors),
        static_cast<double>(peakSpeedKmh),
        static_cast<double>(totalDist),
        static_cast<int>(peakGear),
        static_cast<unsigned>(sess.raceSession.checkpointsCleared),
        static_cast<unsigned>(sess.raceSession.totalGates),
        stubFuncs, stubCalls,
        static_cast<unsigned>(endSh.opaquePrograms),
        static_cast<unsigned>(endSh.opaqueCompiled),
        static_cast<unsigned>(endSh.opaqueFromCache),
        static_cast<unsigned>(static_cast<unsigned>(miStep3.uordblks) / 1024u),
        static_cast<unsigned>(static_cast<unsigned>(miStep3.arena) / 1024u));

    LogSounds(sess);
    sess.audioDriver.Shutdown();
    LogMixingCost(sess);
    sess.vehicleSounds.Stop();
    sess.gameSounds.Stop();
    sess.worldSounds.Stop();
    sess.soundBank.Stop();
    LogRaceMusic(sess);
    sess.raceMusic.Close();
    sess.musicMix.Close(&sess.proceduralMusic, &sess.myMusic);
    sess.musicPlayer.Close();
    sceGxmDisplayQueueFinish();
    g_activeUsa1Streamer = nullptr;
    sess.props.Release();
    sess.usa1Streamer.ReleaseAllGxmResources(r);
    sess.usa1Streamer.Close();
    sess.liveryWreck.Close(r);
    UnregisterChaseCameraSceneHandles(&sess.liveryWreckPack.gpuScene);
    ReleaseGxmLiveryWreckRenderPack(r, &sess.liveryWreckPack);
    ReleaseGxmDisasterRenderPack(r, &sess.disasterPack);
    ReleaseGxmPutBackFilm(r, &sess.putBackFilm);
    ReleaseGxmSandStorm(r, &sess.sandStorm);
    ReleaseGxmTornado(r, &sess.gxmTornado);
    ReleaseGxmScreenEffects(r, &sess.gxmScreenEffects);
    ReleaseGxmSnowTank(r, &sess.gxmSnow);
    ReleaseGxmWindTank(r, &sess.gxmWind);
    ReleaseGxmRain(r, &sess.gxmRain);
    ReleaseGxmLightning(r, &sess.gxmLightning);
    ReleaseGxmVehicleEffects(r, &sess.gxmEffects, &sess.effects.skids);
    ReleaseGxmVehicleDebris(r, &sess.gxmDebris);
    ReleaseGxmSkyDome(r, &sess.skyDomePack);
    ReleaseSkyCube(r);
    if (sess.vignetteSlot != kNoTextureSlot)
        r->ReleaseTextureSlot(sess.vignetteSlot);
    ReleaseSharedUiAtlas(r, &sess.uiAtlas);
    ReleasePilotOutfitGxm(r, &sess.pilotOutfitAi);
    ReleasePilotOutfitGxm(r, &sess.pilotOutfitPlayer);
    sess.pilotStreamer.Close();
    ReleasePlayerVehicleSlot(r, &sess.playerVehSlot);
    sess.maverick.Release(r, SharedVehicles(sess));
    sess.vehiclesAhead.reset(); // reads from the bank
    sess.categoryVehBank.Close();
    ReleaseSharedEnvCubemap(r, &sess.sharedEnvCube);

    UnregisterChaseCameraSceneHandles(&sess.ingameWorldGpu);
    UnregisterChaseCameraSceneHandles(&sess.vehGpu);
    UnregisterChaseCameraSceneHandles(&sess.menuWorldGpu);
    sess.farShade.Release();
    sess.ground.Release();
    sess.vegetation.Release();
    ShutdownFrameWorkers();
    sess.water.Release(r);
    sess.terrainJob.reset();
    ReleaseGxmWorldRenderPack(r, &sess.ingameWorldPack);
    ReleaseUploadedScene(r, &sess.ingameWorldGpu);
    ReleaseUploadedScene(r, &sess.vehGpu);
    ReleaseGxmWorldRenderPack(r, &sess.menuWorldPack);
    ReleaseUploadedScene(r, &sess.menuWorldGpu);
    gs::Release();
    r->Shutdown();
    delete r;
    delete sessHeap;

    LOG("done\n");
    sceKernelExitProcess(step3Ok ? 0 : 1);
    return step3Ok ? 0 : 1;
}
