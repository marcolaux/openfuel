// fuelgx/ingame_vehicle.h
//
// Stage E4a: Portable C++17 playable vehicle catalog, Skel_Z + SkinPc_Z hierarchical bone-palette
// skinning evaluator & GXM slot-19 uploader, MVehicle_G-style off-road driving physics, and
// the player camera (retail_camera.h).
//
// Reverse-engineered against libfuel.obj:
//   - Skel_Z::Load (0x007B4830) / Skel_Z::EndLoad (0x007B4EE0)
//   - Skin_Z::Load (0x0087FC30) / SkinPc_Z::Load (0x00842770) / SkinPc_Z::EndLoad (0x00842910)
//   - SkinPc_Z CPU/GPU bone-palette packer & BlendMatPacket_Z slot-19 uploader (0x00842250 / 0x00845620)
//   - AnimationManager_Z standard vehicle rig Name_Z CRCs (0x00747550 / 0x008E5710)
//   - MVehicle_G wheel/suspension setup (0x0069E020) & Camera_Z viewport evaluation (0x00843100)
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host
// and 32-bit PS Vita (__vita__).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/object_haze.h"
#include "fuelgx/renderer.h"
#include "fuelgx/retail_camera.h"
#include "fuelgx/retail_vehicle_dynamics.h"
#include "fuelgx/vehicle_drawn.h"
#include "fuelgx/renderer_z_base.h"
#include "fuelgx/vita_platform.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Constants & Zouna Vehicle Skeleton Bone Name_Z CRCs (0x00747550 / 0x008E5710)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kMaxVehicleBonePalette = 21u; // BlendMatPacket_Z slot 19: c[125..250] = 21 * 6 vec4s
constexpr uint32_t kMaxVehicleSkelBones   = 64u;
constexpr uint32_t kVehicleWheelCount     = 4u;
constexpr uint32_t kVehicleMaxWheels      = 6u; // With a second rear axle

// Standard 4-corner wheel / suspension indexing (vehicle space: +X = left side, +Y up, +Z forward;
// retail WheelFLRelPosX = +0.6279, WheelFRRelPosX = -0.6279; see world_axes.h).
// For 2-wheelers (isTwoWheeler == true), front wheel uses index 0 (mirrored to 1) and rear uses 2 (mirrored to 3).
enum VehicleCornerIndex : uint32_t
{
    kWheelFrontLeft  = 0u, // +X, +Z
    kWheelFrontRight = 1u, // -X, +Z
    kWheelRearLeft   = 2u, // +X, -Z
    kWheelRearRight  = 3u, // -X, -Z
    kWheelSecondRearLeft  = 4u, // Bones LEFTLEG and RIGHTLEG (0x00A022A0)
    kWheelSecondRearRight = 5u,
};

// Standard Zouna engine skeleton bone CRCs registered by AnimationManager_Z (0x00747550) & MVehicle_G (0x008E5710).
// Note: Zouna vehicle rigs map Biped-named nodes to vehicle parts (HIPS = chassis, LEFTHAND = +X/+Z FL wheel,
// RIGHTHAND = -X/+Z FR wheel, LEFTFOOT = +X/-Z RL wheel, RIGHTFOOT = -X/-Z RR wheel).
constexpr uint32_t kBoneCrcSol       = 0xDB92CD3Du; // DpcNameId("SOL")       - root ground node
constexpr uint32_t kBoneCrcHips      = 0xFEEAF0F3u; // DpcNameId("HIPS")      - main chassis body
constexpr uint32_t kBoneCrcHead      = 0xFE1DB489u; // DpcNameId("HEAD")      - upper chassis / cockpit
constexpr uint32_t kBoneCrcLeftHand  = 0x8918C9CAu; // DpcNameId("LEFTHAND")  - front +X (+Z) wheel hub (FL)
constexpr uint32_t kBoneCrcRightHand = 0x1CC80409u; // DpcNameId("RIGHTHAND") - front -X (+Z) wheel hub (FR)
constexpr uint32_t kBoneCrcLeftFoot  = 0xAD5E73E4u; // DpcNameId("LEFTFOOT")  - rear  +X (-Z) wheel hub (RL)
constexpr uint32_t kBoneCrcRightFoot = 0x388EBE27u; // DpcNameId("RIGHTFOOT") - rear  -X (-Z) wheel hub (RR)

// Synthetic engine handle used by PopulateViewportForRenderer so GxmRenderer::SetupViewport(0, dt)
// resolves the active ChaseCameraState's Camera_Z record via ResolveChaseCameraHandle.
constexpr uint32_t kChaseCameraEngineHandle = 0x43414D30u; // 'CAM0'

// ---------------------------------------------------------------------------------------------------------
// 2. Skel_Z + SkinPc_Z Articulated Vehicle Catalog & Pose Evaluation
// ---------------------------------------------------------------------------------------------------------

struct VehicleBoneInfo
{
    int32_t boneIndex = -1;
    int32_t parentIndex = -1;
    uint32_t nameCrc = 0;
    Vec3f restHubPos = {0.0f, 0.0f, 0.0f}; // Bone rest origin in vehicle object space
    Mat4 globalRest = {};                  // Orthonormal global bind-pose matrix in vehicle object space
    Mat4 inverseBind = {};                 // Inverse(globalRest)
    int8_t cornerIndex = -1;               // -1 = chassis/other, 0 = FL, 1 = FR, 2 = RL, 3 = RR
    bool isWheelSpin = false;              // Receives axle pitch rotation (wheelSpinRad)
    bool isSteering = false;               // Receives front steering yaw (steerRad)
    bool isSuspension = false;             // Receives vertical suspension travel (suspOffset)
};

// Pre-resolved 21-slot bone palette mapping for one DpcDrawGroup / DpcSkinSection of a vehicle mesh.
struct VehicleSectionPaletteMap
{
    uint32_t meshLinkId = 0;
    uint32_t localMeshIndex = 0;
    uint32_t groupIndex = 0;
    int32_t slotToBone[kMaxVehicleBonePalette] = {};
};

struct VehicleModel
{
    uint32_t lodLinkId = 0;
    uint32_t skinLinkId = 0;
    uint32_t skelLinkId = 0;
    int32_t lodIndex = -1;
    int32_t skinIndex = -1;
    int32_t skelIndex = -1;

    std::vector<uint32_t> meshLinkIds;
    std::vector<uint32_t> meshIndices;
    uint32_t totalVertices = 0;
    uint32_t totalTriangles = 0;

    // Rest-pose object-space bounding box and derived physical dimensions.
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
    Vec3f dimensions = {0.0f, 0.0f, 0.0f}; // {width (lateral), height (vertical), length (longitudinal)}
    Vec3f forwardAxis = {0.0f, 0.0f, 1.0f};
    float forwardYawOffsetRad = 0.0f;      // Rotation around +Y aligning model rest forwardAxis to +Z

    // Vertical offset added along chassis up so tire bottoms at bboxMin.y sit cleanly on terrainY (0 sinking/floating).
    float groundClearanceOffsetY = 0.0f;

    float wheelbase = 2.60f;
    float trackWidth = 1.60f;
    float wheelRadius = 0.38f;
    Vec3f wheelHubRestPos[kVehicleWheelCount] = {};

    bool isTwoWheeler = false;
    bool usesSkinning = false;
    bool usesSynthesizedPaletteBones = false; // True for legacy .07 skinned vehicles (e.g. P_MOTO.DPC)

    // Classified skeleton (or synthesized palette-cluster) bones and per-corner bone indices (-1 if absent).
    std::vector<VehicleBoneInfo> classifiedBones;
    int32_t wheelSpinBones[kVehicleWheelCount] = {-1, -1, -1, -1};
    int32_t steerBones[kVehicleWheelCount]     = {-1, -1, -1, -1};
    int32_t suspBones[kVehicleWheelCount]      = {-1, -1, -1, -1};

    // Pre-resolved 21-bone palette index table for each (localMeshIndex, groupIndex) draw section.
    std::vector<VehicleSectionPaletteMap> sectionPalettes;

    // Separate part meshes of a retail vehicle and how they move; empty for models that are one skinned mesh.
    VehicleRig rig;
};

struct VehicleCatalog
{
    std::vector<VehicleModel> vehicles;
    uint32_t raceVehicleCount = 0u; // > 0: the vehicles behind these are only for the traffic
};

// Enumerates all playable vehicle models in `vehScene` (from Lod_Z -> highest-detail Skin_Z / Mesh_Z + Skel_Z,
// unclaimed Skin_Z + Mesh_Z pairs such as P_MOTO.DPC, and full-proportion standalone vehicle Mesh_Z objects),
// computes rest bounds, groundClearanceOffsetY, wheelbase/trackWidth/wheelRadius/isTwoWheeler, and classifies
// wheel-spin, front-steering, and suspension bones.
bool BuildVehicleCatalog(const DpcScene& vehScene, VehicleCatalog* out);

// Number of skin matrices written by EvalVehicleBonePalette for `(model, skel)`.
uint32_t GetVehicleSkinMatrixCount(const VehicleModel& model, const DpcSkel* skel);

// Rig input of `model` for the state of its simulated wheels.
VehicleRigInput MakeVehicleRigInput(const VehicleModel& model, float steerRad,
                                    const float (&wheelSpinRad)[kVehicleMaxWheels],
                                    const float (&suspOffset)[kVehicleMaxWheels]);

// Evaluates hierarchical articulated skinning matrices `skinMatrix[b] = invBind[b] * animatedGlobal[b]`
// (D3D row-vector convention `v' = v * M`), applying vertical suspension travel `suspOffset`,
// front steering yaw `steerRad`, and wheel axle pitch spin `wheelSpinRad` around each bone's local frame.
// `outSkinMatrices` must have room for at least `GetVehicleSkinMatrixCount(model, skel)` matrices.
bool EvalVehicleBonePalette(const VehicleModel& model, const DpcSkel* skel, float steerRad,
                            const float (&wheelSpinRad)[kVehicleMaxWheels],
                            const float (&suspOffset)[kVehicleMaxWheels], Mat4* outSkinMatrices,
                            const VehicleRigInput* rigInput = nullptr); // Replaces the three values for models with parts

// Resolves the 21-entry BlendMatPacket_Z bone palette for `(localMeshIndex, groupIndex)` from `skinMatrices`.
void ResolveSectionBonePalette21(const VehicleModel& model, uint32_t localMeshIndex, uint32_t groupIndex,
                                 const Mat4* skinMatrices, uint32_t skinMatrixCount,
                                 Mat4 outPalette21[kMaxVehicleBonePalette]);

// Packs 21 row-major D3D skinning matrices into a slot-19 state block (`slot19BlockBase + 0x10`, registers
// c[125..250]: 6 vec4s per bone = 3 transposed 4x3 position rows + 3 transposed 3x3 rotation rows).
void PackBonePaletteToSlot19(const Mat4 palette21[kMaxVehicleBonePalette], void* slot19BlockBase);

// Evaluates the GPU slot-19 vertex skinning transform (`Vertex1Blend_Z` shaderId 2/3 or `Vertex4Blend_Z` shaderId 4/5)
// on a single raw D3D9 vertex, returning the transformed vehicle-space position.
Vec3f TransformVertexBySlot19(const void* slot19BlockBase, const Vec3f& bindPos, uint16_t shaderId,
                              const uint8_t* rawVertexBytes);

// ---------------------------------------------------------------------------------------------------------
// 3. MVehicle_G Off-Road Driving Physics
// ---------------------------------------------------------------------------------------------------------

using TerrainSampleFn = void (*)(float x, float z, float* outY, Vec3f* outNormal, bool* outOnRoad, void* user);

struct VehicleInput
{
    float throttle = 0.0f;      // [0..1]
    float brake = 0.0f;         // [0..1] (engages reverse cleanly when stopped)
    float steer = 0.0f;         // [-1..1] (+1 = left, -1 = right: positive turns towards +X and increases the yaw)
    bool handbrake = false;
    bool resetToTrack = false;
    bool raceEnding = false; // the player's vehicle after the finish: full brake, no way back onto the track

    // Stage R1a: Left-stick Y pitch/weight transfer (+1 pull back: bike wheelie & nose-up air pitch;
    // -1 push forward: nose-down landing alignment).
    float pitchInput = 0.0f;

    bool pulled = false; // By ChaseTargetInput only: the pull towards its driver that every computer vehicle has
};

// Where the vehicle has been, a point every 10 m while it drove normally (0x005283B0)
struct VehicleTrail
{
    static constexpr uint32_t kMaxPoints = 64u;
    struct Point
    {
        Vec3f position = {0.0f, 0.0f, 0.0f};
        float headingRad = 0.0f;
        bool onRoad = false;
    };
    Point points[kMaxPoints]; // Oldest first
    uint32_t count = 0u;
    float timer = 0.0f;       // Until the next look, once a second
};

// Way back onto the track after a wreck, a roll-over or the reset button (0x00528E40, 0x00529CE0, 0x00528C10). The
// transition RTC/TR_DEATH.DPC plays meanwhile; the vehicle is moved when its message 0x10B comes.
struct VehicleRecovery
{
    // Of the world's time: behind the film the world stands still from the move on, until the place is loaded and the film
    // goes on at 1.51 of its 2 s (put_back_film.h).
    static constexpr float kMoveTime = 0.967f, kDuration = kMoveTime + 0.49f;
    uint32_t count = 0u;     // Transitions begun
    bool active = false;
    float time = 0.0f;       // Since the transition began
    float buttonTime = 0.0f; // Reset button held
};

struct VehicleState
{
    Vec3f position = {0.0f, 0.0f, 0.0f}; // World ground-contact anchor under vehicle center
    Vec3f velocity = {0.0f, 0.0f, 0.0f}; // World velocity (m/s)
    float headingRad = 0.0f;             // Yaw (0 = +Z south, +pi/2 = +X east; a right turn decreases it)
    float yawRateRad = 0.0f;             // Angular yaw velocity (rad/s)

    // Orthonormal chassis basis (det = +1); `left` is the local +X axis, the vehicle's left side.
    Vec3f left    = {1.0f, 0.0f, 0.0f};
    Vec3f up      = {0.0f, 1.0f, 0.0f};
    Vec3f forward = {0.0f, 0.0f, 1.0f};

    float pitchRad = 0.0f;    // Nose-up pitch (> 0 uphill / acceleration squat)
    float rollRad = 0.0f;     // Chassis roll (terrain cross-slope + cornering body roll)
    float bikeLeanRad = 0.0f; // Motorcycle lean into turns (> 0 leaning left, towards +X)

    float steerAngleRad = 0.0f; // Smoothed front-wheel steering angle (rad, > 0 left)
    float wheelSpinRad[kVehicleMaxWheels] = {};
    float suspTravel[kVehicleMaxWheels] = {};
    bool wheelGrounded[kVehicleMaxWheels] = {true, true, true, true, true, true};
    Vec3f groundNormal = {0.0f, 1.0f, 0.0f}; // Sampled terrain surface normal under vehicle
    float groundY = 0.0f;                    // Sampled terrain height under vehicle center

    // Automatic gearbox + reverse (-1 = Reverse, 1..N = forward gears).
    int32_t gear = 1;
    float rpm = 1000.0f;     // Clamped [idleRpm..redlineRpm]
    float speedMps = 0.0f;   // Signed forward speed along chassis heading (m/s)
    float speedKmh = 0.0f;   // Signed forward speed (km/h)
    bool reversing = false;

    Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
    float spawnHeadingRad = 0.0f;

    float damageNormalized = 0.0f; // The worst damaged part, for the COMPTEUR_DEGAT gauge
    float waterDepthMeters = 0.0f;
    bool inDeepWater = false;      // Every wheel deeper than the vehicle can wade (VPP 581): it drowns
    bool isWrecked = false;        // Out of control until it is put back on the track
    VehicleTrail trail;
    VehicleRecovery recovery;


    // Shown dirt, a tenth of the sum of RetailVehicleDynamics::dirt, fed to VS Slot 9 C_USER0.x (+bDirt)
    float dirtiness = 0.0f;

    // The retail simulation behind a vehicle with a VehiclePP block (vehicle_specs.h StepVehiclePhysicsWithSpec);
    // `retail.ready` = false before the first step. `retailSeen` is what the last step wrote to this struct.
    RetailVehicleDynamics retail;
    float surfaceBump = 0.0f; // RetailWheelSurface::bumpHeight of the last step
    // What is drawn instead of the simulated pose (vehicle_drawn.h); `drawnTravel` is its `suspTravel`.
    DrawnVehicle drawn;
    float drawnTravel[kVehicleMaxWheels] = {};
    RetailVehicleInput controls; // Of the last step; the driver's body follows them (pilot_motion.h)
    struct
    {
        Vec3f position = {0.0f, 0.0f, 0.0f};
        Vec3f velocity = {0.0f, 0.0f, 0.0f};
        float headingRad = 0.0f;
        float yawRateRad = 0.0f;
    } retailSeen;

    // Only for vehicles the computer drives (vehicle_specs.h StepComputerVehicle)
    float restHeight = 0.0f; // Centre of mass above the ground while it is not simulated
    RetailWheelSurface drivenSurface;                       // Ground under the whole vehicle ...
    Vec3f drivenSurfaceAt = {1.0e9f, 0.0f, 0.0f}; // ... taken here
};

// Initializes `state` at `spawnPos` & `spawnHeadingRad`, snapping `position.y` and pitch/roll to `terrainFn` if given.
void InitVehicleState(VehicleState* state, const VehicleModel* model,
                      const Vec3f& spawnPos = {0.0f, 0.0f, 0.0f}, float spawnHeadingRad = 0.0f,
                      TerrainSampleFn terrainFn = nullptr, void* terrainUser = nullptr);

// Maps Vita / XInput PadState controls to VehicleInput. The buttons are the default ones: the ride hands in the pad after
// ControlBindings::Apply (controls.h), which moves the player's own choice onto these.
//   - Left stick X (linear, like the original) + D-pad Left/Right -> steer [-1..1] (right on the pad = negative steer)
//   - R trigger (kPadR1) OR Cross (kPadConfirm) -> throttle
//   - L trigger (kPadL1) -> brake / reverse
//   - Square (kPadSquare) -> handbrake
//   - Triangle (kPadTriangle), without L -> resetToTrack
//   - Select (kPadSelect) -> resetToTrack
VehicleInput BuildVehicleInputFromPad(const platform::PadState& pad);

// Circle: "Hide/Show 3D GPS" (TT 1246, PageOptionsControllerConfigPS3.tsc).
bool GpsTogglePressed(const platform::PadState& pad);

// The buttons that act once, held over from a menu: they do nothing in the ride until they were let go.
class DrivePad
{
public:
    // Every picture in which the pad does not drive (menu, result page, camera flight).
    void Away(const platform::PadState& pad)
    {
        blocked_ = pad.held & once_;
    }
    // The buttons that act once, as the player has them (ControlBindings::OnceButtons).
    void SetOnce(uint32_t buttons) { once_ = buttons; }
    // The pad as the ride sees it.
    platform::PadState Ride(const platform::PadState& pad)
    {
        blocked_ &= pad.held;
        platform::PadState own = pad;
        own.held &= ~blocked_;
        own.pressed &= ~blocked_;
        return own;
    }

private:
    uint32_t blocked_ = 0u;
    uint32_t once_ = platform::kPadTriangle | platform::kPadBack | platform::kPadSelect;
};

// START and SELECT held together are the way out of a test run. A player presses the two close together (Menu and
// Map), so in a normal game the pair does nothing: both are dropped from the pad until each was let go.
class QuitPair
{
public:
    static bool Held(const platform::PadState& pad) { return (pad.held & Buttons()) == Buttons(); }
    // The pad as a normal game sees it. `pad` is the caller's copy: the poll needs what was really held.
    platform::PadState Without(const platform::PadState& pad)
    {
        if (Held(pad))
            blocked_ = Buttons();
        blocked_ &= pad.held;
        platform::PadState own = pad;
        own.held &= ~blocked_;
        own.pressed &= ~blocked_;
        return own;
    }

private:
    static uint32_t Buttons() { return platform::kPadStart | platform::kPadSelect; }
    uint32_t blocked_ = 0u;
};

// The menu opens without a button at the start, and START in it leaves the camp. Who presses START there out of habit, and every list
// for the pad script that still does, means the title: the first START does nothing, unless the menu was used before.
class FirstStart
{
public:
    platform::PadState Without(const platform::PadState& pad, bool menuOpen)
    {
        if (!over_ && pad.WasPressed(platform::kPadStart))
            blocked_ = platform::kPadStart;
        over_ = over_ || blocked_ != 0u || (menuOpen && pad.pressed != 0u);
        blocked_ &= pad.held;
        platform::PadState own = pad;
        own.held &= ~blocked_;
        own.pressed &= ~blocked_;
        return own;
    }

    void End() { over_ = true; } // the camp was left

private:
    bool over_ = false;
    uint32_t blocked_ = 0u;
};

// Stateless pure-pursuit steering + speed controller for automated driving along road waypoints.
VehicleInput ComputeAutopilotInput(const VehicleState& state, const Vec3f& targetPos, const Vec3f& lookaheadPos,
                                   float targetSpeedKmh);

// As InitVehicleState, but at the height of `place` where that is more than 1 m above the terrain: on a bridge, not under it.
void PlaceVehicleOn(VehicleState* state, const VehicleModel* model, const Vec3f& place, float headingRad, TerrainSampleFn terrainFn,
                    void* terrainUser);

// Puts the vehicle back onto its trail at rest (0x005288D0, 0x005273B0): the newest point farther than `distance`
// metres away; `repair` also takes off damage and dirt. Without a trail it stays where it is, on its wheels.
void PutVehicleBackOnTrail(VehicleState* state, const VehicleModel* model, float distance, bool repair,
                           TerrainSampleFn terrainFn = nullptr, void* terrainUser = nullptr);

// The same for the vehicle as it is drawn: the smoothed wheels of `state.drawn` where there are any.
VehicleRigInput MakeDrawnRigInput(const VehicleModel& model, const VehicleState& state);
// World positions of the two headlamps of the vehicle as it is drawn, and the axes of its chassis; false: it has none.
bool VehicleHeadlampsWorld(const VehicleModel& model, const VehicleState& state, Vec3f out[2], Vec3f* up, Vec3f* forward);

// Whether the drawn vehicles have their headlights on (IsHeadlightHour), for all of them at once.
void SetVehicleHeadlights(bool on);
bool VehicleHeadlights();

// Builds the row-major D3D world matrix for `model` as `physState` is drawn (incorporating chassis orientation basis,
// model forwardYawOffsetRad, and groundClearanceOffsetY so tires rest cleanly on terrainY).
Mat4 BuildVehicleChassisWorldMatrix(const VehicleModel& model, const VehicleState& physState);
// The vehicle with the riders on it, for the haze they share (object_haze.h). `chassisWorld`: of the function above.
HazeBox VehicleHazeBox(const VehicleModel& model, const Mat4& chassisWorld);

// The inverse of the above: sets the state so that the chassis stands at `origin` with the given axes, wheel travel
// and steering angle (reference pictures and tests).
void PlaceVehicleChassis(VehicleState* state, const VehicleModel& model, const Vec3f& origin, const Vec3f& forward,
                         const Vec3f& up, const float suspTravel[4], float steerRad);
// World positions of the wheel centres FL, FR, RL, RR as they are drawn.
void ComputeVehicleWheelHubs(const VehicleModel& model, const VehicleState& state, Vec3f outHubs[4]);

// ---------------------------------------------------------------------------------------------------------
// 4. Player Camera (retail_camera.h) & Engine Viewport Integration
// ---------------------------------------------------------------------------------------------------------

// Binary-compatible Zouna Camera_Z object (`camObj` +0x98 -> `camData` with +0x728 nearZ, +0x730 farZ,
// +0x758 cameraWorld, +0x798 viewMatrix, +0x82C eyePos) consumed by GxmRenderer::SetupViewport(0, dt).
struct alignas(16) ChaseCameraEngineView
{
    uint8_t camObj[0xA0] = {};
    uint8_t camData[0x840] = {};
};

struct ChaseCameraState
{
    RetailCameraState retail; // View and motion of the player camera
    bool initialized = false;

    Vec3f eye     = {0.0f, 2.0f, -6.0f};
    Vec3f target  = {0.0f, 1.0f, 0.0f};
    // Screen axes: right = forward x up (see world_axes.h).
    Vec3f right   = {-1.0f, 0.0f, 0.0f};
    Vec3f up      = {0.0f, 1.0f, 0.0f};
    Vec3f forward = {0.0f, 0.0f, 1.0f};

    float rollRad = 0.0f; // Camera_Z +0x81C
    float fovDeg = 61.645f; // Vertical
    float nearZ  = 1.0f;
    float farZ   = 50000.0f;
    float aspect = 960.0f / 544.0f;

    Mat4 cameraWorldMatrix = {}; // Row-major camera-to-world (rows = right, up, forward, eye; det = -1)
    Mat4 viewMatrix        = {}; // Row-major world-to-camera (Inverse(cameraWorldMatrix))
    Mat4 projMatrix        = {}; // Row-major perspective projection (0x00843100: +Z into the screen)

    ChaseCameraEngineView engineView;
};

// Rebuilds the basis, the matrices and the Camera_Z record from eye, target, rollRad, fovDeg, nearZ, farZ, aspect.
void RebuildChaseCameraMatrices(ChaseCameraState* cam);

// Behind a parked vehicle; the next step cuts to the rest position of `view`.
void InitChaseCamera(ChaseCameraState* cam, const VehicleState& veh, RetailCameraView view = RetailCameraView::Near);

// Puts the camera at an exact pose (reference captures): only rebuilds the matrices.
void SetFixedChaseCamera(ChaseCameraState* cam, const Vec3f& eye, const Vec3f& target, float fovYDeg);

// Moves the player camera after a vehicle step. `vehicleParams` are the VehiclePP values by number
// (VehicleSpecEntry::retailParams); without them, or before the first vehicle step, the camera waits behind the vehicle.
void StepChaseCamera(ChaseCameraState* cam, const VehicleState& veh, const float* vehicleParams,
                     const RetailCameraWorld& world, float rightStickX, float rightStickY, float dt);

// Fills `outVpZ` (0x22C-byte Viewport_Z state) and `outVpRec` (`hasEngineViewport = true`, `targetHandle =
// kChaseCameraEngineHandle`, Rayleigh/Mie scatter cameraState, and exact projX/projY matching `cam.projMatrix`)
// and updates the active Camera_Z record resolved by `ResolveChaseCameraHandle`.
void PopulateViewportForRenderer(const ChaseCameraState& cam, int32_t screenW, int32_t screenH,
                                 ViewportZState* outVpZ, ViewportRecord* outVpRec);

// Resolves `kChaseCameraEngineHandle` to the active `Camera_Z` `camObj` populated by `PopulateViewportForRenderer`.
void* ResolveChaseCameraHandle(uint32_t handle);

// ---------------------------------------------------------------------------------------------------------
// 5. Vita GXM Articulated Vehicle Draw Submission & Handle Resolver Chaining
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

// Registers a GxmUploadedScene alongside ResolveChaseCameraHandle and installs a combined EngineHandleResolver
// via SetEngineHandleResolver so both `GxmRenderer::SetupViewport` (camera handle) and bitmap textures resolve.
void RegisterChaseCameraSceneHandles(const GxmUploadedScene* scene);
void UnregisterChaseCameraSceneHandles(const GxmUploadedScene* scene);
void RegisterExtraEngineHandleResolver(EngineHandleResolver resolver);
void InstallChaseCameraHandleResolver(EngineHandleResolver fallback = nullptr);

// Damage to draw: meshes[i] takes the place of submesh i where it has a stream0; `loose`: parts that swing or have fallen off.
struct VehicleDamageDraw
{
    const EngineMesh* meshes = nullptr;
    const VehicleLoose* loose = nullptr;
};

// Draws `cat.vehicles[vehicleIdx]` at `physState`. A model with a rig draws one item per part and material with the
// scattering techniques (variant 7 when `receiveShadows`, else 6) in paint `paintIndex` of its rig or in that colour (kPaintIsColour); the shadow pass
// (`passKind = 7`) and models without a rig draw the single skinned mesh.
bool EnqueueVehicleDraws(Renderer* r, const VehicleCatalog& cat, uint32_t vehicleIdx,
                         const VehicleState& physState, const DpcScene& vehScene,
                         const GxmUploadedScene& vehGpu, const EngineMaterial* fallbackMat,
                         uint32_t* outSubmeshesDrawn = nullptr,
                         uint32_t paintIndex = 0u,
                         bool receiveShadows = false,
                         bool shadowCasterPass = false,
                         const VehicleDamageDraw* damage = nullptr);

// Bitmap handles of vehicle_effects.h
constexpr uint32_t kVehicleFxAtlasBmpHandle   = 0x0F700012u;
constexpr uint32_t kExhaustSmokeBmpHandle     = 0x0F700013u;
constexpr uint32_t kRainSplashBmpHandle       = 0x0F700014u;
constexpr uint32_t kSparkBmpHandle            = 0x0F700015u;
constexpr uint32_t kVehiclePatchBmpHandle     = 0x0F700016u;
constexpr uint32_t kWindLeavesBmpHandle       = 0x0F700017u;
constexpr uint32_t kWindBranchesBmpHandle     = 0x0F700018u;
constexpr uint32_t kWheelSkidDiffuseBmpHandle = 0x0F700102u;
constexpr uint32_t kWheelSkidNormalBmpHandle  = 0x0F700103u;

#endif // __vita__

} // namespace fuelgx
