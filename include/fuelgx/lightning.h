// fuelgx/lightning.h
//
// Lightning as the original has it: SpecialEffectsSuperCell_G (0x005E32A0 step, 0x005E2D40 new bolt, 0x005E3110 quads). While the clouds
// are full a strike comes every 0 to 5 s and makes two bolts 850 to 4250 m away. One kind in four stays inside the clouds and is not
// seen. The sky flashes white for one picture when the last bolt is ahead, and the thunder comes from there at the same moment.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

struct SpecialEffectsVertex;
struct DpcBitmap;

constexpr uint32_t kLightningBitmapLinkId = 0x8A6A8850u; // ECLAIR01, 1024 x 256: four bolts side by side, clear in alpha, blurred in colour
constexpr float kLightningCloud = 0.95f;                 // from this amount of cloud on
constexpr float kLightningEverySeconds = 5.0f;           // Param 5231, the longest wait
constexpr float kLightningFadeSeconds = 0.3f;
constexpr uint32_t kLightningPictures = 3u; // the original never picks the fourth
constexpr uint32_t kLightningBands = 16u;   // of a bolt's quad, each as wide as what is lit in it
constexpr uint32_t kMaxLightningBolts = 8u;

struct LightningBolt
{
    Vec3f foot = {0.0f, 0.0f, 0.0f};
    float height = 0.0f;
    float life = 0.0f; // seconds left; 0: free
    uint32_t picture = 0u;
};

struct Lightning
{
    LightningBolt bolts[kMaxLightningBolts];
    float wait = 0.0f;
    uint32_t seed = 0u; // 0: not started
    uint32_t strikes = 0u;
    Vec3f thunder = {0.0f, 0.0f, 0.0f}; // place of the last strike
    float flash = 0.0f;                 // white over the next picture, 0..1; the picture sets it back
    float flashAge = 0.0f;
};

using LightningGround = float (*)(float x, float z, void* user); // Height of the land, at any distance

// One step of the game. `cloud` 0..1.
void StepLightning(Lightning* l, float cloud, const Vec3f& eye, const Vec3f& forward, LightningGround ground, void* user, float dt);

// Full, then fading over the last 0.3 s.
float LightningAlpha(const LightningBolt& bolt);

// The lit part of each band of the three pictures, as shares of the picture's width. [0] clear weather (alpha), [1] fog (red).
struct LightningShape
{
    float from[2][kLightningPictures][kLightningBands] = {}, to[2][kLightningPictures][kLightningBands] = {};
};
// `pixels`: DXT5, 1024 x 256. False when there is too little of it.
bool ReadLightningShape(const uint8_t* pixels, size_t bytes, LightningShape* out);

// 4 vertices for each lit band of the bolts ahead of the camera; `fog` 0..1 of the weather. Returns the quads.
constexpr uint32_t kMaxLightningQuads = kMaxLightningBolts * kLightningBands;
uint32_t FillLightning(const Lightning& l, const LightningShape& shape, float fog, const Vec3f& eye, const Vec3f& forward,
                       SpecialEffectsVertex* out);

#ifdef __vita__

struct GxmLightning
{
    bool built = false;
    alignas(16) uint8_t bitmapRec[0x34] = {};
    alignas(16) uint8_t materialRec[0xC4] = {};
    LightningShape shape;
    VertexBuffer* vertices[kFrameSets] = {};
    IndexBuffer* indices = nullptr;
    EngineMesh mesh[kFrameSets];
};

void* ResolveLightningBitmap(uint32_t handle);
bool BuildGxmLightning(Renderer* r, GxmLightning* out, const DpcBitmap& picture);
// One draw while a bolt ahead is alive, none otherwise. Returns the quads.
uint32_t DrawLightning(Renderer* r, GxmLightning* pack, const Lightning& l, float fog, const Vec3f& eye, const Vec3f& forward);
void ReleaseGxmLightning(Renderer* r, GxmLightning* pack);

#endif // __vita__

} // namespace fuelgx
