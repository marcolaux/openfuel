// fuelgx/rain_tank.h
//
// Falling rain as the original draws it. SpecialEffectsRainTank_G (0x005E1CB0): 12,288 drops at fixed places of a box that the vertex
// program rain.vhl:vh_rain wraps around a point ahead of the camera; nothing is moved here but the way they have fallen.
// SpecialEffectsSplashTank_G (0x005E10E0): 1024 splashes on the ground around the player's vehicle, their picture changed by vh_splash.
// It rains wherever the camera is while the weather has rain; the original knows no roof, tunnel or menu that stops it.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct SpecialEffectsVertex;

constexpr uint32_t kRainSplashes = 1024u;              // 0x005BBBBC; the share of the amount of rain is drawn
constexpr uint32_t kRainDrops = kRainSplashes * 12u;
constexpr uint32_t kSplashPlaces = kRainSplashes * 3u; // 0x005E0BF4
constexpr uint32_t kMaxRainMist = 48u;                 // puffs alive; 4 at least every .2 s for at most 1.8 s
constexpr uint32_t kRainConstantVectors = 8u;          // C_USER0..C_USER7
constexpr uint32_t kSplashConstantVectors = 5u;        // C_USER0..C_USER4
constexpr float kRainBoxHalf = 30.0f;                  // metres
constexpr float kSplashSeconds = 0.25f;                // Param 5039, the 16 pictures of a splash
constexpr float kSplashRange = 20.0f;                  // Param 5037, metres around the vehicle

struct RainTank
{
    Vec3f fallen = {0.0f, 0.0f, 0.0f};  // way so far, in half boxes, within one box
    Vec3f vehicle = {0.0f, 0.0f, 0.0f}; // smoothed velocity of the player's vehicle, m/s
    Vec3f lean = {0.0f, 0.0f, 0.0f};    // of the drops, from that and the wind
};

struct RainSplashes
{
    struct Splash
    {
        Vec3f place = {0.0f, 0.0f, 0.0f};
        float age = 0.0f;
        uint32_t changed = 0u; // `steps` when it got its place; 0: has none yet
        bool mirrored = false;
    };
    Splash splashes[kRainSplashes];
    Vec3f places[kSplashPlaces];
    bool known[kSplashPlaces] = {};
    uint32_t next = 0u, nextPlace = 0u, steps = 0u;
    uint32_t seed = 0u; // 0: not started
    float time = 0.0f;  // within kSplashSeconds
};

// Sheets of mist in the heaviest rain (0x005E1920, 0x005E1CB0; Param 5050 to 5063): every .2 to 3 s four puffs, spread evenly around the
// player's vehicle, 25 m above it, that grow to 80 to 90 m, fall with 12 to 16 m/s and the wind, and are gone after 1 to 1.8 s.
struct RainMist
{
    struct Puff
    {
        Vec3f at = {0.0f, 0.0f, 0.0f}, velocity = {0.0f, 0.0f, 0.0f};
        float age = 0.0f, life = 1.0f, size = 0.0f, roll = 0.0f, rollSpeed = 0.0f; // size: half a side when it is gone, metres
    };
    Puff puffs[kMaxRainMist];
    uint32_t count = 0u; // the first ones are alive
    float wait = 0.0f;   // seconds to the next ones
    uint32_t random = 0x4D495354u;
};

using SplashGround = float (*)(float x, float z, void* user); // Height of the terrain

// One step of the game, 1/60 s. `wind` and `vehicle` in m/s, `amount` 0..1.
void StepRainTank(RainTank* tank, float amount, const Vec3f& vehicle, const Vec3f& wind, float dt);
void StepRainSplashes(RainSplashes* s, float amount, const Vec3f& vehiclePosition, SplashGround ground, void* user, float dt);

// `puffs`: how many at once, 4 in the original. New ones only while the rain is as heavy as it can be.
void StepRainMist(RainMist* mist, float amount, const Vec3f& vehicle, const Vec3f& wind, uint32_t puffs, float dt);

// How many of `full` to draw at this amount.
uint32_t RainCount(float amount, uint32_t full);

// When in the row of pictures splash `i` starts, seconds.
float SplashStart(uint32_t i);

// 4 vertices for each drop, the same ones in every run.
constexpr uint32_t kRainDropSeed = 0x44524F50u;
// Returns the seed for the drops behind these.
uint32_t FillRainDrops(SpecialEffectsVertex* out, uint32_t drops, uint32_t seed = kRainDropSeed);
// Writes those of the first `count` splashes that have changed since step `since`, 4 vertices each; returns how many.
uint32_t FillRainSplashes(const RainSplashes& s, uint32_t since, SpecialEffectsVertex* out, uint32_t count);

// 4 vertices for each puff that can be before the camera; returns how many.
uint32_t FillRainMist(const RainMist& mist, const Vec3f& eye, const Vec3f& forward, SpecialEffectsVertex* out);

// C_USER0.. of vh_rain and vh_splash; the axes are those of the camera.
void RainConstants(const RainTank& tank, const Vec3f& eye, const Vec3f& right, const Vec3f& up, const Vec3f& forward,
                   float out[kRainConstantVectors][4]);
void SplashConstants(const RainSplashes& s, float out[kSplashConstantVectors][4]);

#ifdef __vita__

struct GxmVehicleEffects;
struct ChaseCameraState;

struct GxmRain
{
    VertexBuffer* drops = nullptr;
    VertexBuffer* splashes[kFrameSets] = {};
    VertexBuffer* mist[kFrameSets] = {};
    IndexBuffer* indices = nullptr; // of both
    EngineMesh dropMesh, splashMesh[kFrameSets], mistMesh[kFrameSets];
    uint32_t dropCount = 0u, splashCount = 0u; // at full rain
    uint32_t dropsReady = 0u, dropSeed = kRainDropSeed; // filled over some pictures
    uint32_t filled[kFrameSets] = {};          // RainSplashes::steps when the buffer was filled
    bool failed = false;                       // no memory for them
};

// With the pictures of the vehicles' effects, among them those of the rain. The buffers come with the first rain. Returns the quads.
uint32_t DrawRain(Renderer* r, GxmRain* pack, const GxmVehicleEffects& effects, const RainTank& tank, const RainSplashes& splashes,
                  const RainMist& mist, float amount, const ChaseCameraState& camera, bool receiveShadows);
uint32_t RainMistPuffs(); // the tunable `rainmist`
void ReleaseGxmRain(Renderer* r, GxmRain* pack);

#endif // __vita__

} // namespace fuelgx
