// fuelgx/weather_daylight.h
//
// Weather and time of day: game state, the inputs of the retail light model (retail_light.h), sky, post effects, shadows.
//
// Portable C++17 module providing:
//   - 7 weather presets matching FUEL's desert/mountain/storm atmosphere
//   - The amounts of a race's weather (race_weather.h) in place of a preset
//   - Zero-allocation camera-wrapped 3D weather particle ring (rain streaks & dust motes) + portable projector
//   - Under __vita__, the sky dome and sun, the HDR chain configuration and 2D weather particles
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host and
// 32-bit PS Vita (__vita__). Strictly zero retail game asset bytes or strings embedded.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <functional>
#include <unordered_map>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/picture_exposure.h"
#include "fuelgx/race_weather.h"
#include "fuelgx/renderer.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/sand_storm.h"
#include "fuelgx/weather_wind.h"
#include "fuelgx/world_scene.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct ChaseCameraState;

// ---------------------------------------------------------------------------------------------------------
// 1. Weather Presets & Dynamic Daylight State
// ---------------------------------------------------------------------------------------------------------

enum class WeatherPreset : uint8_t
{
    Clear        = 0,
    PartlyCloudy = 1,
    Overcast     = 2,
    DustStorm    = 3,
    RainStorm    = 4,
    SunsetHaze   = 5,
    NightClear   = 6,
    Count        = 7
};

// Short HUD-friendly uppercase labels for each WeatherPreset.
const char* WeatherPresetName(WeatherPreset p);

struct WeatherDaylightState
{
    float timeOfDayHours = 13.5f;         // [0.0f, 24.0f) wrapping smoothly
    float timeScaleHoursPerSec = 0.0f;    // 0 = fixed time; e.g. 0.1f = dynamic cycle (6 min/sec)
    bool dynamicCycleEnabled = false;
    WeatherPreset currentPreset = WeatherPreset::Clear;
    WeatherPreset targetPreset = WeatherPreset::Clear;
    float transitionAlpha = 1.0f;         // [0..1] smooth blend from currentPreset to targetPreset
    float transitionDurationSec = 3.0f;
    Vec3f windVelocity = {2.0f, 0.0f, 1.0f};
    wind::State wind; // which way it blows and its gusts; stepped by the game (`windturn`)
    // The weather of a race stands in place of the presets, which then only name what is nearest to it. Choosing a preset ends it.
    bool hasAmounts = false;
    WeatherAmounts given;   // by the race; open ones come from the maps of the world
    WeatherMapSample map;   // at the camera, SetWeatherMap
    float mapY = 0.0f;      // height of the camera
    WeatherAmounts amounts; // CloseAmounts of these
};

struct WeatherFrameOutput
{
    RetailLight light;                       // the light of the frame (retail model)
    RetailWeather retail;                    // weather values that went into `light`
    WorldLightingState lighting;             // the same directions and colours for older consumers, no linear fog
    float sunElevationDeg = 55.0f;           // of the true sun, negative at night
    float wetness = 0.0f;                    // [0..1]
    float dustIntensity = 0.0f;              // [0..1]
    float rainIntensity = 0.0f;              // [0..1]
    float roadGripMultiplier = 1.0f;         // 1.0 dry, 0.90 dust, 0.84 rain
    char clockString[8] = "13:30";           // Formatted "HH:MM"
};

// What the retail light model needs from the camera and the world.
struct WeatherView
{
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    float minGroundY = 0.0f; // RetailMinGround
    float humidity = 1.0f;   // of the map at the eye, SampleHumidity
    float leastFog = 0.0f;   // fog of the weather is at least this much: near a sand storm (0x005BBA30)
    bool rootFog = false;    // `weatherfix 0`: the haze as before 2026-12-28, then with
    float stormAmount = 0.0f; // 0..1, how far the light of the sun has gone from that of the weather to that of full fog
};

// ---------------------------------------------------------------------------------------------------------
// 2. Daylight & Weather Control / Evaluation API
// ---------------------------------------------------------------------------------------------------------

void InitWeatherDaylight(WeatherDaylightState* state,
                         WeatherPreset preset = WeatherPreset::Clear,
                         float hour = 13.5f);

// Weather by amounts, open ones closed by CloseAmounts; at once, the hour stays.
void SetWeatherAmounts(WeatherDaylightState* state, const WeatherAmounts& amounts);
// The maps of the world at the camera, once a frame. Only a weather by amounts has them.
void SetWeatherMap(WeatherDaylightState* state, const WeatherMapSample& map, float eyeY);

void SetWeatherPreset(WeatherDaylightState* state,
                      WeatherPreset preset,
                      float transitionSec = 0.0f,
                      bool applySuggestedHour = false);

void CycleWeatherPreset(WeatherDaylightState* state,
                        int delta,
                        float transitionSec = 1.2f,
                        bool applySuggestedHour = true);

void AdvanceTimeOfDayHours(WeatherDaylightState* state, float deltaHours);

float SuggestedHourForPreset(WeatherPreset preset);

void StepWeatherDaylight(WeatherDaylightState* state, float dt);

// Evaluates the weather and the retail light and makes that light the current one (SetCurrentRetailLight).
void EvaluateWeatherDaylight(const WeatherDaylightState& state, const WeatherView& view, WeatherFrameOutput* out);

// Constants of the HDR chain for this frame.
struct WeatherPostFxParams
{
    Vec4f toneMapping = {}; // slot 32 +0x10 gToneMapping (grey, white, lowest and highest exposure)
    Vec4f blueShift = {};   // slot 32 +0x20 gBlueShift
    Vec3f nightHue = {};    // exposure::NightHue
    Vec4f bloom = {};       // slot 32 +0x30 gBloom (luminance scale, threshold, scale, star weight)
    float screenLum = 0.5f;      // slot 32 +0x44 gHDRSettings.y
    float oldWeight = 0.0f;      // slot 32 +0x40 gHDRSettings.x: weight of the last exposure
    float directExposure = 0.3f; // slot 32 +0x48 gHDRSettings.z: analytical exposure for directbb=1
    bool menu = false;           // asked for behind a menu or a pop-up
    float averageLum = 1.0f;     // estimate behind directExposure
    Vec4f tint = {};        // slot 32 +0x50 gTintLerp
    float wetness = 0.0f;   // slot 32 +0x60 gGlobalWetness.x
    float motionBlurScale = 0.0f; // gMotionBlurSettings0.w
    bool bloomEnabled = true;
    bool toneMappingEnabled = true;
    bool motionBlurEnabled = false;
};

// `menu` selects the sepia tint of the retail main menu.
WeatherPostFxParams ComputeWeatherPostFxParams(const WeatherFrameOutput& out, float speedKmh, float dt, bool menu,
                                               bool enableBloom = true, bool enableTonemap = true,
                                               bool enableMotionBlur = false);

// ---------------------------------------------------------------------------------------------------------
// 4. Dust motes around the camera (the rain: rain_tank.h)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kMaxWeatherParticles = 96u;

struct WeatherParticle
{
    Vec3f pos = {0.0f, 0.0f, 0.0f};
    Vec3f vel = {0.0f, 0.0f, 0.0f};
    float alpha = 0.45f;
    float size = 0.5f;
};

struct WeatherParticleSystem
{
    WeatherParticle particles[kMaxWeatherParticles] = {};
    uint32_t rngState = 0xF0E12009u;
    bool initialized = false;
};

struct WeatherScreenQuad
{
    Vec2f p0 = {0.0f, 0.0f};
    Vec2f p1 = {0.0f, 0.0f};
    Vec4f colorTop = {0.5f, 0.5f, 0.5f, 0.5f};
    Vec4f colorBottom = {0.5f, 0.5f, 0.5f, 0.5f};
    float depth = 0.30f;
};

void InitWeatherParticles(WeatherParticleSystem* sys, uint32_t seed = 0xF0E12009u);

void StepWeatherParticles(WeatherParticleSystem* sys,
                          const WeatherFrameOutput& weather,
                          const Vec3f& camEye,
                          const Vec3f& camForward,
                          float dt);

uint32_t ProjectWeatherParticlesToScreen(const WeatherParticleSystem& sys,
                                         const WeatherFrameOutput& weather,
                                         const Mat4& viewMatrix,
                                         const Mat4& projMatrix,
                                         int32_t screenW,
                                         int32_t screenH,
                                         WeatherScreenQuad* outQuads,
                                         uint32_t maxQuads);

// ---------------------------------------------------------------------------------------------------------
// 4c. Stage R2a: Special-Race Disasters
// ---------------------------------------------------------------------------------------------------------

enum class SpecialRaceDisasterKind : uint8_t
{
    None      = 0,
    Tornado   = 1,
    SandStorm = 2,
    SuperCell = 3,
};

// `tornado`: RaceWeather::tornado, the word TOR: CR21 and CR36. The sand storm of CR54 and, unless
// `asOriginal`, a tornado in CR9, CR72 and the challenges called "tornado race" go by the name. `preset`: weather the player or the race editor chose, Clear for that of a race.
SpecialRaceDisasterKind ClassifySpecialRaceDisaster(const char* eventName,
                                                    bool tornado,
                                                    WeatherPreset preset,
                                                    bool asOriginal = false);

struct DisasterAnimState
{
    SpecialRaceDisasterKind kind = SpecialRaceDisasterKind::None;
    Vec3f worldPos = {0.0f, 0.0f, 0.0f};
    float timeSec = 0.0f;
    float orbitAngleRad = 0.0f;
    float intensity = 1.0f;
    float funnelBaseRadius = 9.0f;
    float funnelTopRadius  = 64.0f;
    float funnelHeight     = 175.0f;
};

void InitDisasterAnimState(DisasterAnimState* state,
                           SpecialRaceDisasterKind kind,
                           const Vec3f& initialWorldPos);

void StepDisasterAnimState(DisasterAnimState* state,
                           const Vec3f& anchorWorldPos,
                           const Vec3f& anchorForward,
                           float dt);

// ---------------------------------------------------------------------------------------------------------
// 5. PS Vita GXM Integration
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

// Projects the dust motes and draws them with DrawQuadRect.
// Returns the number of particles submitted.
uint32_t EnqueueWeatherParticles2D(Renderer* r,
                                   const WeatherParticleSystem& sys,
                                   const WeatherFrameOutput& weather,
                                   const ChaseCameraState& cam,
                                   const EngineMaterial* solidWhiteUiMat,
                                   int32_t screenW,
                                   int32_t screenH);

// The retail sky: a dome of 45 km radius around the camera whose vertices carry the inscattered light (warp.vhl#vh_sky), and
// the sun or moon as a textured quad (vh_skysun). Drawn first, without depth.
constexpr uint32_t kSkySunBitmapHandle = 0x0F700001u;
constexpr uint32_t kSkySunBitmapLinkId = 0xFE03D852u; // USA1.DPC, 256 x 256 DXT5
constexpr float kSkyDomeRadiusMeters = 45000.0f;

constexpr uint32_t kSkyParts = 32u; // main view and a face of the cube, up to 4 runs each, for four pictures

struct GxmSkyDomePack
{
    bool built = false;
    bool hasSun = false;
    VertexBuffer* vb = nullptr; // dome vertices, then the 4 of the sun quad
    IndexBuffer* ib = nullptr;  // the dome ring by ring, the dome in patches (sky_patches.h), the sun
    EngineMesh dome = {};
    EngineMesh parts[kSkyParts] = {}; // with `skysectors`: the runs in view, in turn
    uint32_t nextPart = 0u;
    EngineMesh sun = {};
    DpcBitmap sunBitmap;
    alignas(16) uint8_t bitmapRec[0x34] = {};
    alignas(16) uint8_t materialRec[0xC4] = {};
};

// `sunBitmap` may be null: no sun disc then.
bool BuildGxmSkyDome(Renderer* r, GxmSkyDomePack* out, const DpcBitmap* sunBitmap);

// Resolves a bitmap handle of this module (sun, disasters) to its `EngineBitmap*`, else null.
void* ResolveSkyDomeBitmapHandle(uint32_t handle);

// Queues the sky as the first draws of the frame, around the eye of `cameraWorld` (the matrix of SetViewMatrix). `proj` is the scene projection; it is set again afterwards.
// With `cubeFace` into a face of the reflection cube, without the sun, as retail.
bool EnqueueSkyDome(Renderer* r, GxmSkyDomePack* pack, const RetailLight& light, const Mat4& cameraWorld, const Mat4& proj,
                    const TargetDescriptor* cubeFace = nullptr);

// The disc of the sun once more, over the smoke that lies in front of it, with the light that comes through the smoke. After
// blending the original has it far brighter than white there; drawn straight to the display (directbb=1) the disc is cut to white
// first, and the smoke then takes light from it. `through`, `smoke`: see SunThroughSmoke; `depthKey`: before that smoke.
// Draws nothing without smoke, at night or when no direct light comes through the air. Depth is tested: hills and objects cover it.
bool EnqueueSunThroughSmoke(Renderer* r, GxmSkyDomePack* pack, const RetailLight& light, const Vec3f& eye, const Mat4& proj,
                            float through, const Vec3f& smoke, float depthKey, bool withAir = true, bool asSeen = false);

void ReleaseGxmSkyDome(Renderer* r, GxmSkyDomePack* pack);

constexpr uint32_t kVignetteBitmapLinkId = 0x880444B4u; // SHARED.DPC, 256 x 256 DXT5

// Texture slot with a copy of an archive bitmap, kNoTextureSlot on failure. The caller releases it. `strength`: for
// postfx::SetVignetteStrength.
uint16_t CreateBitmapTexture(const DpcBitmap& bmp, exposure::Vignette* strength = nullptr);

// Hands the constants of ComputeWeatherPostFxParams to the HDR chain (gxm_postfx.h) and to slot 32, which the sun shader
// reads too. Call after `r->SetupViewport(0, dt)`. `vignetteSlot`: texture slot of the retail vignette or kNoTextureSlot.
void ConfigureWeatherPostFx(Renderer* r, const WeatherPostFxParams& params, uint16_t vignetteSlot);

// ---------------------------------------------------------------------------------------------------------
// 5b. Stage R2a: Vita GXM Cascaded Shadow Pass Helpers, Special-Race Disasters
// ---------------------------------------------------------------------------------------------------------

// Custom procedural bitmap handles resolved by ResolveSkyDomeBitmapHandle (strict range 0x0F700120..0x0F70014F).
constexpr uint32_t kTornadoDiffuseBmpHandle    = 0x0F700123u;
constexpr uint32_t kTornadoNormalBmpHandle     = 0x0F700124u;
constexpr uint32_t kSandStormDiffuseBmpHandle  = 0x0F700125u;
constexpr uint32_t kSuperCellDiffuseBmpHandle  = 0x0F700126u;

// Special-Race Disasters (`tornado.vhl/phl` kinds 35,36,38 `decl 30/31`, `sand.vhl/phl` kind 20 `decl 29`,
// `supercell.vhl/phl` kind 24 `decl 7`).
constexpr uint32_t kDisasterTexDim           = 64u;
constexpr uint32_t kTornadoRadialSlices      = 16u;
constexpr uint32_t kTornadoHeightRings       = 12u;
constexpr uint32_t kTornadoCollarRings       = 4u;
constexpr uint32_t kTornadoBaseSmokeQuads    = 24u;
constexpr uint32_t kSandStormSlices          = 16u;
constexpr uint32_t kSandStormRings           = 6u;
constexpr uint32_t kSuperCellBillboards      = 6u;

struct GxmDisasterRenderPack
{
    bool built = false;
    uint32_t tornadoDiffHandle   = kTornadoDiffuseBmpHandle;
    uint32_t tornadoNormHandle   = kTornadoNormalBmpHandle;
    uint32_t sandStormDiffHandle = kSandStormDiffuseBmpHandle;
    uint32_t superCellDiffHandle = kSuperCellDiffuseBmpHandle;

    VertexBuffer* funnelVb     = nullptr;
    IndexBuffer*  funnelIb     = nullptr;
    VertexBuffer* collarVb     = nullptr;
    IndexBuffer*  collarIb     = nullptr;
    VertexBuffer* baseSmokeVb[kFrameSets] = {};
    IndexBuffer*  baseSmokeIb  = nullptr;
    VertexBuffer* sandWallVb   = nullptr;
    IndexBuffer*  sandWallIb   = nullptr;
    VertexBuffer* superCellVb[kFrameSets] = {};
    IndexBuffer*  superCellIb  = nullptr;

    EngineMesh funnelMesh        = {};
    EngineMesh collarMesh        = {};
    EngineMesh baseSmokeMesh[kFrameSets] = {};
    EngineMesh sandWallMesh      = {};
    EngineMesh superCellMesh[kFrameSets] = {};

    alignas(16) uint8_t tornadoDiffBmpRec[0x34]   = {};
    alignas(16) uint8_t tornadoNormBmpRec[0x34]   = {};
    alignas(16) uint8_t sandStormDiffBmpRec[0x34] = {};
    alignas(16) uint8_t superCellDiffBmpRec[0x34] = {};

    alignas(16) uint8_t tornadoMatRec[0xC4]     = {};
    alignas(16) uint8_t tornadoSmokeMatRec[0xC4] = {};
    alignas(16) uint8_t sandStormMatRec[0xC4]   = {};
    alignas(16) uint8_t superCellMatRec[0xC4]   = {};

    alignas(16) uint32_t tornadoDiffPixels[kDisasterTexDim * kDisasterTexDim]   = {};
    alignas(16) uint32_t tornadoNormPixels[kDisasterTexDim * kDisasterTexDim]   = {};
    alignas(16) uint32_t sandStormDiffPixels[kDisasterTexDim * kDisasterTexDim] = {};
    alignas(16) uint32_t superCellDiffPixels[kDisasterTexDim * kDisasterTexDim] = {};
};

bool BuildGxmDisasterRenderPack(Renderer* r, GxmDisasterRenderPack* out);

uint32_t UpdateAndEnqueueDisasterFx(Renderer* r,
                                    GxmDisasterRenderPack* pack,
                                    const DisasterAnimState& state,
                                    const WeatherFrameOutput& weather,
                                    const Vec3f& camEye);

void ReleaseGxmDisasterRenderPack(Renderer* r, GxmDisasterRenderPack* pack);

// The sand storms of a race as the original draws them (sand_storm.h). Everything is made while the race loads; driving only
// draws it. Textures of SHARED.DPC, material FX_SANDSTORM01 (0x3FAFE815).
constexpr uint32_t kSandStormBitmapLinkIds[2] = {0x8BCE6CB4u, 0x1947D088u}; // 256 x 64 and the normals, 1024 x 256; DXT5
constexpr uint32_t kSandStormBitmapHandle = 0x0F700127u;                    // and the next one

struct GxmSandStorm
{
    struct Wall
    {
        SandStormPlace place;
        float baseY = 0.0f;
        bool begun = false;
        float age = 0.0f; // seconds since it began
        EngineMesh mesh = {};
    };
    bool built = false;
    float timeSec = 0.0f;
    float nearestMeters = 1e30f; // from the camera to the nearest wall that has begun; 0 inside
    std::vector<Wall> walls;
    VertexBuffer* vb = nullptr;
    IndexBuffer* ib = nullptr;
    alignas(16) uint8_t bitmapRec[2][0x34] = {};
    alignas(16) uint8_t materialRec[0xC4] = {};
};

// `ground` answers with the height of the ground at x, z and, where asked, its colour.
bool BuildGxmSandStorm(Renderer* r, GxmSandStorm* out, const std::vector<SandStormPlace>& places, const DpcBitmap bitmaps[2],
                       const std::function<float(float, float, Vec3f*)>& ground);
// Lets the storms begin whose box the vehicle is in (all of them with `all`) and queues their walls. Returns the draws.
uint32_t DrawSandStorm(Renderer* r, GxmSandStorm* storm, const Vec3f& vehicle, const Vec3f& camEye, float dt, bool all);
void ReleaseGxmSandStorm(Renderer* r, GxmSandStorm* storm);

#endif // __vita__

} // namespace fuelgx
