// fuelgx/vehicle_effects.h
//
// What wheels throw up and leave behind: smoke, water, stones and grass as billboards (SpecialEffectsWheelEmitter_G
// 0x005F0EF0, player 0x005EEFC0), the trails on the ground (SpecialEffectsRibbonTrail_G 0x005EEC30, 0x005DF2C0), and
// the smoke and flames of the exhaust pipes (0x005CF2D0, 0x005EDB20).
// The rules and their addresses are described in docs/VEHICLE_EFFECTS.md. Portable logic; the drawing is in
// ingame_vehicle.h.
#pragma once

#include <stdint.h>

#include <vector>

#include "fuelgx/ai_traffic.h"
#include "fuelgx/renderer.h"
#include "fuelgx/vehicle_rig.h"
#include "fuelgx/vehicle_specs.h"

namespace fuelgx
{

constexpr uint32_t kMaxEffectVehicles = 1u + kMaxAiOpponents + kMaxHubTrafficVehicles;
constexpr uint32_t kMaxEffectParticles = 768u; // All vehicles together
constexpr uint32_t kMaxExhaustFlames = 32u;    // All vehicles together
constexpr uint32_t kMaxEffectQuads = kMaxEffectParticles + 3u * kMaxExhaustFlames;
constexpr uint32_t kMaxSkidTrails = 192u;      // All vehicles together
constexpr uint32_t kSkidTrailPoints = 32u;
constexpr uint32_t kSkidTrailVertices = kSkidTrailPoints * 2u;
constexpr uint32_t kMaxSkidTrailsPerWheel = 30u;

enum class EffectCell : uint8_t // Pictures of the effect atlas
{
    Stones,   // 0x2A
    Water,    // 0x2B
    Grass,    // 0x2C
    AxleDust, // 0x2E
    Smoke,    // 0x2F
    Flame,    // 0x30
    Exhaust,  // 0x06, a picture of its own
};

// Course of alpha or size over the life u = 0..1
enum class EffectCurve : uint8_t
{
    One,          // 0x004BEAE0
    Fall,         // 1 - u, 0x004BEAB0
    FallSquared,  // 0x005F4810
    Bell,         // 1 - ln(2.35 u + 0.38)^2, 0x005F47C0
    Grow,         // 0.75 u + 0.25, 0x005D2FD0
    GrowRoot,     // Square root of the above, 0x005EDAD0
    Root,         // 0x005F4840
};
float EvalEffectCurve(EffectCurve curve, float u);

struct EffectParticle
{
    Vec3f origin = {0.0f, 0.0f, 0.0f}, velocity = origin, accel = origin;
    float age = 0.0f, life = 1.0f;
    float size = 0.0f; // Half the edge, metres
    float roll = 0.0f, rollSpeed = 0.0f;
    float rgba[4] = {};
    EffectCell cell = EffectCell::Smoke;
    EffectCurve alphaCurve = EffectCurve::One, sizeCurve = EffectCurve::One;
    bool mirrored = false;
    int8_t anchor = -1;   // Wheel of the player's vehicle it moves along with
    bool fades = false;   // Close to the camera and before its end; its size has a limit
    bool player = false;
};

// What the next particle of an emitter will be like; drawn when the one before it was born (0x004C56E0).
struct NextParticle
{
    float step = 1.0f;     // Metres
    float interval = 1.0f; // Seconds, on a wheel that spins on the spot
    bool bySlip = false;   // That happened before: intervals are short from then on
    float size = 0.0f;     // Also lifts the emitter
    float life = 1.0f, roll = 0.0f, rollSpeed = 0.0f;
    float rgba[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    Vec3f velocity = {0.0f, 0.0f, 0.0f}, accel = velocity, offset = velocity;
};

struct WheelSubEmitter
{
    bool on = false;
    NextParticle next;
    float timer = 0.0f;
    Vec3f position = {0.0f, 0.0f, 0.0f}, lastEmit = position;
};

enum WheelEmitterPart : uint32_t
{
    kPartSmoke = 0u,
    kPartWater = 1u,
    kPartStones = 2u,
    kPartGrass = 3u,
    kPartCount = 4u,
};

enum class WheelMotion : uint8_t
{
    Rolling,        // Moves, tyre holds
    Slipping,       // Moves, tyre slips
    SpinningInPlace,
    Standing,
};

struct WheelEmitter
{
    bool made = false;    // Since the first touch
    bool active = false;
    bool placed = false;
    bool trailOn = false;
    WheelMotion motion = WheelMotion::Rolling; // Of the frame before
    int16_t trail = -1;   // Growing entry of SkidTrails
    float time = 0.0f;    // Runs four times as fast as the clock
    float drawnCompression = -1.0f; // Metres, follows the spring a little late; < 0 = not known yet
    Vec3f drawnAxis;                // Rolling direction, follows the steering a little late; in the vehicle's frame
    Vec3f position = {0.0f, 0.0f, 0.0f};
    WheelSubEmitter parts[kPartCount];
};

// The pipes of one vehicle
struct ExhaustState
{
    float smokeTimer[kMaxExhausts] = {}, smokeInterval[kMaxExhausts] = {};
    NextParticle smoke[kMaxExhausts];
    float backfire = 0.0f;     // 1 = just now, gone after half a second
    float backfireWait = 0.0f;
    float lastRpm = 0.0f;
};

// Three quads that stand in the world: two along the jet, one across it.
struct ExhaustFlame
{
    Vec3f position = {0.0f, 0.0f, 0.0f}, direction = {0.0f, 0.0f, 1.0f};
    float reach = 0.0f;  // Half the diagonal of the quad across, metres
    float length = 0.0f;
    bool topSpeed = false;
};

// SpecialEffectsTrailVertex_Z (decl = 24) of decal.vhl:vh_decal
struct SkidTrailVertex
{
    float positionTangent[4]; // xyz position, w = z of the tangent
    uint16_t uvTangent[4];    // FLOAT16: u, v, x and y of the tangent
    uint16_t rgba[4];         // FLOAT16
    float normalLift[4];      // xyz normal of the ground, w = metres above it
    float deepnessTarmac[2];
};
static_assert(sizeof(SkidTrailVertex) == 56u, "SpecialEffectsTrailVertex_Z stride");

struct SkidTrail
{
    enum class State : uint8_t { Free, Growing, Finished, Fading };
    State state = State::Free;
    uint8_t wheel = 0u;       // Vehicle slot * kRetailMaxWheels + wheel
    uint16_t count = 0u;      // Points, the last one follows the wheel while the trail grows
    uint32_t serial = 0u;     // Rises with the age
    bool tarmac = false;      // some of it lies on tarmac
    float fade = 1.0f;
    float lastV = 0.0f;       // Texture v of the last fixed point
    float firstV = 0.0f;
    Vec3f points[3] = {};     // The newest ones, last = newest
    Vec3f normals[3] = {};
    Vec3f side = {1.0f, 0.0f, 0.0f};
    Vec3f middle = {0.0f, 0.0f, 0.0f}; // Of the bounds
    float reach = 0.0f;
};

struct SkidTrails
{
    SkidTrail trails[kMaxSkidTrails];
    // kSkidTrailVertices per trail, written in place; set by the owner. nullptr = no trails.
    SkidTrailVertex* vertices = nullptr;
    uint32_t nextSerial = 1u;
    uint32_t liveCount = 0u;
};

struct VehicleEffects
{
    EffectParticle particles[kMaxEffectParticles];
    uint32_t particleCount = 0u; // The first ones are alive
    uint32_t peakParticles = 0u, dropped = 0u;
    uint32_t random = 0x56465831u;
    WheelEmitter wheels[kMaxEffectVehicles][kRetailMaxWheels];
    WheelEmitter axles[kMaxEffectVehicles]; // Dust of the rear axle
    struct
    {
        Vec3f colour = {0.5f, 0.5f, 0.5f};
        Vec3f at = {1.0e9f, 0.0f, 0.0f};
    } ground[kMaxEffectVehicles]; // Below computer vehicles, looked up every 5 m
    SkidTrails skids;
    ExhaustState exhausts[kMaxEffectVehicles];
    ExhaustFlame flames[kMaxExhaustFlames]; // Of this frame
    uint32_t flameCount = 0u;
    float time = 0.0f;
};

struct VehicleSparks; // vehicle_sparks.h

struct EffectVehicle
{
    uint32_t slot = 0u; // Always the same for a vehicle; 0 = the player
    const VehicleState* state = nullptr;
    const float* params = nullptr; // VehiclePP values by number
    const VehicleExhaust* exhausts = nullptr;
    uint32_t exhaustCount = 0u;
    Mat4 chassis = {};             // Chassis -> world, for the pipes
};

struct EffectFrame
{
    Vec3f eye = {0.0f, 0.0f, 0.0f}, view = {0.0f, 0.0f, 1.0f};
    const RetailSurfaceSource* surfaces = nullptr;
    float wetness = 0.0f; // Of the weather, 0..1
    float dt = 0.0f;
    bool cheap = false; // Performance: computer vehicles throw fewer, larger pieces with distance, none behind the camera
};

// Performance limits of one picture. 0 = none.
struct EffectDrawLimits
{
    float screens = 0.0f;   // Area of all loose pieces, in screens; beyond it the other vehicles' farthest fade out
    float halfPixels = 0.0f; // Largest half edge of one loose piece on a 960x544 picture
    // > 0: octagons, 8 vertices a quad; a dust puff keeps this part of a half edge at each corner of its square (0.414:
    // the regular octagon), everything else repeats its corners
    float corner = 0.0f;
};

// Forgets all particles and trails; keeps `skids.vertices`.
void ResetVehicleEffects(VehicleEffects* fx);

// One frame. Vehicles that are not listed, e.g. those that only move along their path, stop their emitters.
void StepVehicleEffects(VehicleEffects* fx, const EffectVehicle* vehicles, uint32_t count, const EffectFrame& frame);

// Slip of one tyre as trails and smoke see it (0x005DA710); above 1.5 it slips.
float WheelEffectSlip(const RetailVehicleDynamics& d, const float* params, int wheel);

// SpecialEffectsVertex_Z (decl = 22) of sfx.vhl:vh_billboard_soft
struct SpecialEffectsVertex
{
    float positionRotation[4]; // Centre of the billboard, roll
    uint16_t uvscale[4];       // FLOAT16: u, v, offset of the corner in metres
    uint16_t rgba[4];          // FLOAT16
};
static_assert(sizeof(SpecialEffectsVertex) == 32u, "SpecialEffectsVertex_Z stride");

// Writes 4 vertices per visible quad (8 with `limits.corner`), far to near, those with the exhaust picture first; room for kMaxEffectQuads.
// Returns the quads, `outExhaust` how many of them have the exhaust picture.
uint32_t PackEffectParticles(const VehicleEffects& fx, const Vec3f& eye, const Vec3f& view, SpecialEffectsVertex* out,
                             uint32_t* outExhaust = nullptr, const EffectDrawLimits& limits = {});

// Triangle list over SkidTrails::vertices of the trails near the view; room for kMaxSkidIndices. Returns the indices.
constexpr uint32_t kMaxSkidIndices = kMaxSkidTrails * (kSkidTrailPoints - 1u) * 6u;
// The marks the port may light as flat ground: those of the other vehicles that do not touch tarmac, where the black mark
// takes its shape from the normal map.
enum class SkidTrailSet : uint8_t { All, Full, Flat };
uint32_t PackSkidTrailIndices(const SkidTrails& skids, const Vec3f& eye, const Vec3f& view, uint16_t* out,
                              SkidTrailSet set = SkidTrailSet::All);

#ifdef __vita__

// Bitmaps in SHARED.DPC
constexpr uint32_t kEffectAtlasLinkId = 0x34D30850u;       // 512 x 512
constexpr uint32_t kExhaustSmokeLinkId = 0x67471AE7u;      // 64 x 64
constexpr uint32_t kSkidTrailDiffuseLinkId = 0x54E0A3B5u;  // 256 x 64
constexpr uint32_t kSkidTrailNormalLinkId = 0xDD0FDBD9u;
constexpr uint32_t kSparkLinkId = 0x5218D400u;             // 32 x 8, FX_SPARKLE, for vehicle_sparks.h
constexpr uint32_t kRainSplashLinkId = 0xD40AA332u;        // 256 x 16, FX_SPLASH, for rain_tank.h
constexpr uint32_t kWindLeavesLinkId = 0x75D7FF11u;        // 128 x 32, of material 0x8CA61447, for wind_tank.h
constexpr uint32_t kWindBranchesLinkId = 0x9F9654FFu;      // 128 x 32, of material 0xCA822F65

struct EffectBitmap
{
    alignas(16) uint8_t record[0x34] = {};
    std::vector<uint8_t> pixels;
};

struct GxmVehicleEffects
{
    bool built = false;
    VertexBuffer* billboards[kFrameSets] = {}; // SpecialEffectsVertex_Z
    IndexBuffer* quads = nullptr;
    IndexBuffer* octagons = nullptr; // With `dustoct`
    VertexBuffer* trails = nullptr;                   // SkidTrails::vertices
    IndexBuffer* trailIndices[kFrameSets] = {};
    EngineMesh billboardMesh[kFrameSets], exhaustMesh[kFrameSets], sparkMesh[kFrameSets], trailMesh[kFrameSets], trailFlatMesh[kFrameSets];
    VertexBuffer* patches[kFrameSets] = {}; // Of vehicle_patches.h
    EngineMesh patchMesh[kFrameSets];
    EffectBitmap atlas, exhaust, trailDiffuse, trailNormal, splash, spark, patch, leaves, branches;
    alignas(16) uint8_t billboardMaterial[0xC4] = {}, exhaustMaterial[0xC4] = {}, trailMaterial[0xC4] = {}, splashMaterial[0xC4] = {},
                        sparkMaterial[0xC4] = {}, patchMaterial[0xC4] = {}, leafMaterial[0xC4] = {}, branchMaterial[0xC4] = {};
};

// What is missing in the data is not drawn. Gives `skids` its vertices.
bool BuildGxmVehicleEffects(Renderer* r, GxmVehicleEffects* out, const DpcBitmap* atlas, const DpcBitmap* exhaust,
                            const DpcBitmap* trailDiffuse, const DpcBitmap* trailNormal, const DpcBitmap* splash,
                            const DpcBitmap* spark, const DpcBitmap* patch, const DpcBitmap* leaves, const DpcBitmap* branches,
                            SkidTrails* skids);
void ReleaseGxmVehicleEffects(Renderer* r, GxmVehicleEffects* pack, SkidTrails* skids);
void* ResolveVehicleEffectBitmap(uint32_t handle);

// One draw each, a second one with exhaust smoke, a third one with sparks; both return the triangles.
uint32_t DrawSkidTrails(Renderer* r, GxmVehicleEffects* pack, const SkidTrails& skids, const Vec3f& eye,
                        const Vec3f& view, bool receiveShadows);
// Dark patches under the other vehicles, one draw with the program of the trails
struct VehiclePatches;
struct PatchVehicle;
struct PatchFrame;
uint32_t DrawVehiclePatches(Renderer* r, GxmVehicleEffects* pack, VehiclePatches* patches, const PatchVehicle* vehicles, uint32_t count,
                            const PatchFrame& frame, bool receiveShadows);
uint32_t DrawEffectParticles(Renderer* r, GxmVehicleEffects* pack, const VehicleEffects& fx, const Vec3f& eye,
                             const Vec3f& view, bool receiveShadows, const EffectDrawLimits& limits = {},
                             const VehicleSparks* sparks = nullptr);

#endif // __vita__

} // namespace fuelgx
