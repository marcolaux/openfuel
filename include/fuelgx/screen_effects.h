#pragma once
// include/fuelgx/screen_effects.h
//
// Mud, water and dirt on the screen, by the rules of the original (addresses: docs/VEHICLE_EFFECTS.md, section 7). Everything
// belongs to the player's vehicle. The rules are portable; the GXM part is in screen_effects_gxm.cpp.
#include <cstdint>

#include "fuelgx/vehicle_effects.h"

namespace fuelgx
{

enum class ScreenSplatKind : uint8_t
{
    Mud,    // FX_SCREEN_TERRE01..03, from wheels that smoke
    Splash, // FX_SCREEN_SPLASH01, from wheels in water
    Drop,   // A quarter of FX_SCREEN_SPLASH02, rain
    Dirt,   // FX_SCREEN_DIRT01, four strips along the edges
};

struct ScreenSplat
{
    ScreenSplatKind kind = ScreenSplatKind::Mud;
    uint8_t picture = 0u; // Mud: which of the three
    float x = 0.0f, y = 0.0f, sizeX = 0.0f, sizeY = 0.0f; // Half the edge; 1 = half the height of the screen
    float turn = 0.0f;
    float age = 0.0f;
    float uv[4] = {0.0f, 0.0f, 1.0f, 1.0f}; // u and v at (-x, -y) and at (+x, +y)
};

// Rain gives at most one drop a frame and each lives for 4 s: 120 at 30 frames a second
constexpr uint32_t kMaxScreenSplats = 160u;

struct ScreenEffects
{
    ScreenSplat splats[kMaxScreenSplats];
    uint32_t count = 0u;
    float dropTimer = 0.0f, splashTimer = 0.0f, mudTimer = 0.0f;
    float dirt = 0.0f; // Dirt on the front of the vehicle, 0..1
    Vec3f dirtColour = {0.5f, 0.5f, 0.5f}; // Follows the dust of the wheels
    uint32_t random = 0x2C1B3C6Du;
};

struct ScreenEffectInput
{
    float speed = 0.0f;                 // m/s
    float wetness = 0.0f;               // Of the weather, 0..1
    const float* waterDepth = nullptr;  // At each of kRetailMaxWheels wheels, metres
    const WheelEmitter* wheels = nullptr; // Of the player, VehicleEffects::wheels[0]
    float frontDirt = 0.0f;             // RetailVehicleDynamics::dirt[1]
};

void ResetScreenEffects(ScreenEffects* fx);
void StepScreenEffects(ScreenEffects* fx, const ScreenEffectInput& in, float dt);

// Splats of one kind and picture as quads of 4 vertices for sfx.vhl:vh_screendirt and vh_screenwater. Returns the quads.
// `mudPlace`: red and green of mud are its place in the picture (0 to 1 from the upper left corner) in place of its colour, .5.
uint32_t PackScreenSplats(const ScreenEffects& fx, ScreenSplatKind kind, uint32_t picture, SpecialEffectsVertex* out,
                          bool mudPlace = false);

#ifdef __vita__

// Bitmaps in SHARED.DPC
enum ScreenPicture : uint32_t
{
    kScreenMud0, // 128 x 128
    kScreenMud1,
    kScreenMud2,
    kScreenSplashNormal, // 256 x 256
    kScreenDropNormal,   // 2 x 2 pictures
    kScreenDirt,         // 512 x 512
    kScreenWaterDiffuse, // Of both kinds of water
    kScreenPictureCount,
};
constexpr uint32_t kScreenPictureLinkIds[kScreenPictureCount] = {0xDB610263u, 0x262FA0C5u, 0xA8B5DB40u, 0x81DF5314u,
                                                                 0x0EE2E4C3u, 0xD68C7616u, 0x5531E9F1u};
constexpr uint32_t kScreenDraws = kScreenWaterDiffuse; // One material per picture before it
constexpr uint32_t kScreenPictureHandleBase = 0x0F700130u;

struct GxmScreenEffects
{
    bool built = false;
    VertexBuffer* vertices[kFrameSets] = {};
    IndexBuffer* quads = nullptr;
    EngineMesh mesh[kFrameSets][kScreenDraws];
    EffectBitmap pictures[kScreenPictureCount];
    alignas(16) uint8_t materials[kScreenDraws][0xC4] = {};
};

// What is missing in the data (nullptr) is not drawn.
bool BuildGxmScreenEffects(Renderer* r, GxmScreenEffects* out, const DpcBitmap* const (&pictures)[kScreenPictureCount]);
void ReleaseGxmScreenEffects(Renderer* r, GxmScreenEffects* pack);
void* ResolveScreenEffectBitmap(uint32_t handle);

// One draw per picture that is in use. Returns the splats.
uint32_t DrawScreenEffects(Renderer* r, GxmScreenEffects* pack, const ScreenEffects& fx);

#endif // __vita__

} // namespace fuelgx
