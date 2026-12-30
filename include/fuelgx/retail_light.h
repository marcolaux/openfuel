// fuelgx/retail_light.h
//
// The light, scattering and exposure constants of the retail game as functions of the hour, the weather and the camera.
// Everything here was read from FUEL.exe (addresses at each function in retail_light.cpp) and reproduces the shader
// constants of the seven traced frames (tests/retail_light_test.cpp).
//
// Use by other modules (one frame):
//   RetailLight light;
//   EvaluateRetailLight(inputs, &light);          // host and Vita
//   SetCurrentRetailLight(light);                 // done once per frame by EvaluateWeatherDaylight
//   UploadRetailLight(renderer, CurrentRetailLight()); // Vita: state blocks 4 (scatter), 14 (light), 15 (no linear fog)
// Every draw queued after UploadRetailLight sees these blocks. The retail shaders read them by themselves:
//   variants 6 (sky + sun, scattering) and 7 (the same with shadows) of the technique table;
//   vertex c6..c16 = scatter[0..10], c64 = lightDir, c65 = ambient, c66 = sunColor, c67 = skyDir, c68 = skyColor;
//   pixel gDSunColor = sunColor * scatter[0].z (4), gDSkyColor, gDSkyDir, gDLight.
// Light directions are written in world space; the queue turns them (and EYE_LOCAL) into the space of each object when the
// object is drawn (gxm_uniforms.cpp), as retail does. Set the item variant to RetailSceneVariant() (6 or 7), never 2.
// A module that changes one of these blocks for its own draw calls UploadRetailLight again afterwards.
// The scene is linear HDR: do not clamp, do not multiply by 0.5 and do not add a fog of your own.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{

// Outputs of the retail weather manager (0x005B89E0), all 0 .. 1. Clear weather is all zero.
struct RetailWeather
{
    float cloud = 0.0f; // manager +0xB0
    float fog = 0.0f;   // +0xB4
    float rain = 0.0f;  // +0xB8
    float snow = 0.0f;  // +0xBC
};

// The quad of the sun and the moon, traced: distance of its centre and side length
constexpr float kSunDistanceMeters = 42636.0f;
constexpr float kSunSideMeters = 4300.0f;

// Humidity of the haze (0x005BBF62 to 0x005BBFB7): twice the map at the camera (slot 2, 0x004DDE20), at least the rain and the snow.
constexpr float HazeHumidity(float map, const RetailWeather& w)
{
    const float twice = 2.0f * map, land = twice > 1.0f ? 1.0f : twice > 0.0f ? twice : 0.0f, falling = w.rain > w.snow ? w.rain : w.snow;
    return land > falling ? land : falling;
}

// Fog of the haze (0x005BBEE6): that of the weather, at least half of the rain or the snow.
constexpr float HazeFog(const RetailWeather& w)
{
    const float least = 0.5f * (w.rain > w.snow ? w.rain : w.snow);
    return w.fog > least ? w.fog : least;
}

// Air near the ground (C_SCATTERCONSTANTS2.y, 0x00640AB3): the root of fog^8, not of the fog. A little fog is next to nothing:
// 1.1 at .17, 13.5 at .4, 501 at 1.
constexpr float FogAir(float fog) { return 0.7f + 500.0f * (fog * fog) * (fog * fog); }

struct RetailLightInputs
{
    float hour = 8.0f; // 0 .. 24
    RetailWeather weather;
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    float minGroundY = 0.0f; // lowest ground within 2000 m of the camera, RetailMinGround
    bool plain = false;      // light object without a weather (0x00678610): all its colours are white
    float humidity = 1.0f;   // HazeHumidity; makes the haze up to twice as thick
    bool rootFog = false;    // `weatherfix 0`: the air by the root of the fog, as the port had it
    float hazeScale = 1.0f;  // multiplier on atmospheric scattering density (1.0 = retail)
};

struct RetailLight
{
    Vec3f sunDir = {0.0f, 1.0f, 0.0f};   // towards the sun, below the horizon at night (C_SCATTERCONSTANTS3.xyz)
    Vec3f lightDir = {0.0f, 1.0f, 0.0f}; // DLIGHT_DIR: shading, shadows and sun quad; always above the horizon
    Vec3f skyDir = {0.0f, 1.0f, 0.0f};   // DSKY_DIR
    bool day = true;
    bool shadows = true;                 // the original casts them from 6:30 to 21:30 only (RetailShadowHour)
    Vec3f sunColor = {1.0f, 1.0f, 1.0f}; // DLIGHT_COLOR; shaders use 4 x this
    Vec3f ambient = {1.0f, 1.0f, 1.0f};  // gDLight.Ambient
    Vec3f skyColor = {1.0f, 1.0f, 1.0f}; // DSKY_COLOR
    float skyColorW = 0.0f;              // gDSkyColor.w

    // Vertex registers c6 .. c16: C_SCATTERCONSTANTS1, 2, C_TERM_MULTIPLIERS, C_BETA_1, C_BETA_DASH_1, C_BETA_2,
    // C_BETA_DASH_2, C_BETA_1_PLUS_2, C_ONE_OVER_BETA_1_PLUS_2, C_HG, C_SCATTERCONSTANTS3.
    float scatter[11][4] = {};

    float screenLum = 0.5f;      // gHDRSettings.y (SCREENLUM)
    Vec4f toneMapping = {};      // grey, white, lowest and highest exposure
    Vec4f blueShift = {};
    Vec4f bloom = {};            // luminance scale, threshold, scale, star weight
};

// Direction towards the sun by the game clock (0x00780920). The day part runs from 06:00 to 22:00, 11.25 degrees per hour.
Vec3f RetailSunDirection(float hour);

// 0x00640830 (23400 s, 77400 s) by 0x006408A0: between them flag 0x20000 of the world lets 0x00758C70 draw the shadow map, at any other hour
// flag 0x80000 has it draw the light of the headlights.
inline bool RetailShadowHour(float hour) { return hour > 6.5f && hour <= 21.5f; }
// Inverse for the day part: the hour whose sun is nearest to `sunDir`.
float RetailHourFromSun(const Vec3f& sunDir);

void EvaluateRetailLight(const RetailLightInputs& in, RetailLight* out);

// The light of the frame being built.
void SetCurrentRetailLight(const RetailLight& light);
const RetailLight& CurrentRetailLight();

// Lowest height of a 5 x 5 grid, 1000 m apart, around the camera (0x0077A240). `height` returns false where the ground is
// not known; `fallback` is returned when no point is known.
using RetailHeightFn = bool (*)(void* user, float x, float z, float* outY);
float RetailMinGround(const Vec3f& eye, RetailHeightFn height, void* user, float fallback);

// scatteringbase of scattering.h for one point: light = colour x extinction + inscatter.
void RetailScatter(const RetailLight& light, const Vec3f& eye, const Vec3f& pos, Vec3f* extinction, Vec3f* inscatter);

// Green over red of the sunlight that reaches `eye` through the air: about .75 at noon, falling to .05 as the sun sets.
float SunGreenToRed(const RetailLight& light, const Vec3f& eye);

// The colour of light with which the shader of the sun (ph_skysun, by day) shows its disc as it is behind smoke that lets
// `through` of it pass and shows `smoke` (times `exposure`) itself. False when hardly any direct
// light comes through the air (under clouds) and at night. `withAir`: reckons with the shader giving the air before the disc this
// colour too; without it (up to 2026-12-29) the disc lost its blue behind smoke. `asSeen`: only as far as the disc
// differs from the sky once both are cut to white (SunStandsOut); false too where it does not.
bool SunColorThroughSmoke(const RetailLight& light, const Vec3f& eye, float through, const Vec3f& smoke, float exposure, Vec3f* color,
                          bool withAir = true, bool asSeen = false);

// 0: the disc looks like the sky beside it, 1: clearly another colour. Both as on the display, 0 .. 1.
float SunStandsOut(const float disc[3], const float sky[3]);

// Distance along level ground at which only `left` (0 .. 1) of an object's own colour comes through the haze. Beyond it an object
// has the colour of the horizon. `farthest` when the haze is thinner than that.
float RetailHazeReach(const RetailLight& light, const Vec3f& eye, float left, float farthest);

// Tone curve of ph_tonemapping without bloom.
Vec3f RetailToneMap(const Vec3f& hdr, float exposure);

#ifdef __vita__
// `occlusion` is gDLight.Ambient.w, the part of the sky light an object receives. In the trace it is 1 for the placed world
// and other cars, kPlayerCarOcclusion for the player's car and pilot, and .24 - .67 for a few generated meshes.
void UploadRetailLight(Renderer* r, const RetailLight& light, float occlusion = 1.0f);
constexpr float kPlayerCarOcclusion = 0.6661146f;
// Technique variant of a scene draw: 7 (scattering and shadows) while the shadow map is on, else 6 (scattering).
uint8_t RetailSceneVariant();
// As 7, but the shadow is looked up in slice 1 (`farslice`): the fast shaders read a single slice, and which one is decided by constants.
constexpr uint8_t kFarSliceVariant = 7u | 8u;
void SetFarSliceDepth(float depth); // for draws that lie completely beyond it; INFINITY: no such slice
float FarSliceDepth();
// For a draw whose nearest view depth is `nearestDepth`: 6 when it lies completely beyond the depth given to
// SetShadowPlainDepth (where the shadows have faded out), else RetailSceneVariant().
void SetShadowPlainDepth(float depth);
float ShadowPlainDepth();
inline uint8_t RetailSceneVariant(float nearestDepth)
{
    return nearestDepth > ShadowPlainDepth() ? 6u : nearestDepth > FarSliceDepth() ? kFarSliceVariant : RetailSceneVariant();
}
#endif

} // namespace fuelgx
