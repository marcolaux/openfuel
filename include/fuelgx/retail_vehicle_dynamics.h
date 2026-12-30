// fuelgx/retail_vehicle_dynamics.h
//
// The retail FUEL vehicle simulation: a six-degree-of-freedom rigid body on spring/damper wheels with friction-circle
// tyres, an engine/clutch/gearbox joint system, and the arcade assists layered on top. Ported from the original
// per-frame step (pre-step 0x00526BD0, integrator 0x006837C0, post-step 0x00529CE0); every tuning value comes from the
// vehicle's `VehiclePP` block in Param/VehiclesParam.tsc.
//
// World convention: right-handed, +X east, +Y up, +Z south; body axes are X left, Y up, Z forward.
// Loose objects (barriers, bins, the pieces of what a vehicle breaks) are bodies of the same simulation without wheels.
// Units: metres, seconds, kilograms; engine speed in rpm, wheel joint speed in m/s at the tread.
//
// All arithmetic uses double intermediates and stores floats, like the original x87 code.
#pragma once

#include <stdint.h>

namespace fuelgx
{

// Front left, rear left, front right, rear right, second rear axle left and right (0x008E5710); a bike has the first two.
constexpr int kRetailMaxWheels = 6;
constexpr bool IsRetailRearWheel(int wheel) { return wheel % 2 != 0 || wheel == 4; }
constexpr int kRetailVehicleParamCount = 679;  // VehiclePP indices 0..678
constexpr int kRetailSurfaceSlots = 18;        // SP_* surface weights
constexpr int kRetailDamageParts = 10;         // Eight sides from the front left on, the top, the whole
constexpr int kRetailMaxGroundTriangles = 128;
constexpr int kRetailMaxObstacles = 24;
constexpr int kRetailMaxTouches = 4;
constexpr int kRetailMaxContacts = 48;
constexpr int kRetailMaxBreaks = 8;

// Surface response under one wheel: the weighted mix of the 18 SP_* rows (0x005C6790).
struct RetailWheelSurface
{
    float peakGrip = 1.0f;       // Scales the static friction peak
    float slideGrip = 0.8f;      // Scales the sliding friction
    float slideGain = 1.0f;      // Scales the viscous part of sliding friction
    float drag = 0.01f;          // Rolling drag of the ground
    float offRoad = 0.0f;        // 0 = road tyre values, 1 = off-road tyre values
    float bumpAmplitude = 0.0f;
    float bumpHeight = 0.0f;
    float sinkDepth = 0.0f;
    float weights[kRetailSurfaceSlots] = {1.0f}; // Normalised SP_* mix
    float dirt = 0.0f;           // How well it sticks to the body
};

// Mixes the retail surface table for normalised-or-not `weights`; `wetness` 0 = dry, 1 = wet.
RetailWheelSurface MixRetailSurface(const float weights[kRetailSurfaceSlots], float wetness);

// The tornado as a force on everything that moves (0x006810A0, 0x00681540): inwards near the ground and outwards higher up, round
// clockwise as seen from above, and up.
struct RetailStorm
{
    float at[3] = {};                // Its foot
    float force = 30000.0f, radius = 50.0f; // N, m (0x005BEA80)
};
// Newtons on a body of `mass` and `bodyRadius` at `position`. False outside.
bool RetailStormForce(const RetailStorm& storm, const float position[3], float bodyRadius, float mass, float out[3]);

struct RetailVehicleInput
{
    float throttle = 0.0f;  // 0..1
    float brake = 0.0f;     // 0..1, drives backwards once stopped
    float steer = 0.0f;     // -1..1, > 0 steers right (towards body -X, yaw decreases)
    float lean = 0.0f;      // -1..1, > 0 shifts the rider's weight forward
    bool handbrake = false;
    bool raceEnding = false; // full brake, pedals off (0x0052F4C0)
    float rain = 0.0f;      // 0..1, washes the dirt off
    const RetailStorm* storm = nullptr;
};

// Rigid geometry the parameters do not contain; read from the vehicle's meshes.
struct RetailVehicleGeometry
{
    int wheelCount = 0;
    float wheelHub[kRetailMaxWheels][3] = {};     // Model space
    float wheelMeshRadius[kRetailMaxWheels] = {}; // Visual tyre radius
    float hullCentre[3] = {};                     // Collision box, model space
    float hullHalfExtents[3] = {};
    float outerCentre[3] = {};                    // Around the wheels too: what other vehicles run into
    float outerHalfExtents[3] = {};
    float width = 0.0f, length = 0.0f;            // Of all boxes of the shown object together (0x005CA7A0)
};

struct RetailFriction
{
    float peak = 0.0f;       // Friction coefficient up to which the tyre grips
    float fade = 0.0f;       // Width of the grip-to-slide transition
    float slide = 0.0f;      // Sliding friction coefficient
    float stiffness = 0.0f;  // Force per slip speed while gripping
    float slideGain = 0.0f;  // Extra sliding force with slip speed
};

struct RetailTyreMaterial
{
    float compliance = 0.0f; // Spring constant is 1/compliance - 1
    float travel = 0.0f;     // Beyond this depth the wheel is a hard contact
    float preload = 0.0f;
    float compressDamping = 1.0f, reboundDamping = 1.0f;         // Linear: 1/x - 1
    float compressDampingLow = 1.0f, reboundDampingLow = 1.0f;   // Speed-limited part: 1/x - 1
    float maxAccel = 0.0f;
    float referenceLoad = 0.0f, loadSensitivity = 1.0f;
    float heightOffset = 0.0f;                                   // Ground height under this wheel (bumps, sinking)
    float normalTilt[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    RetailFriction longitudinal, lateral;
};

struct RetailWheelState
{
    float hub[3] = {};         // Relative to the centre of mass, body space
    float centre[3] = {};      // World
    float radius = 0.0f;       // Tyre radius plus suspension travel
    float rollAxis[3] = {0.0f, 0.0f, 1.0f}; // Rolling direction, body space
    float drawnAxis[3] = {0.0f, 0.0f, 1.0f}; // Same for the drawn wheel, which steers further at speed
    float treadVelocity[3] = {};  // World
    float slipVelocity[3] = {};   // World, from drive/brake torque
    bool spinning = false;        // Driven and past the friction limit: the tread moves on its own

    float compression = 0.0f;     // Suspension compression this step
    float frictionAccel[3] = {};
    float demand = 0.0f, capacity = 0.0f; // Friction demand and limit; ratio > 1 = sliding
    float slip[3] = {};           // Velocity of the tread over the ground, world
    float torqueAccel = 0.0f;
    float jointSpeed = 0.0f;      // m/s at the tread, > 0 forward
    float jointAccel = 0.0f;
    float jointAngle = 0.0f;
    float brakeRelease = 1.0f;    // ABS
    float groundTime = 0.0f;      // 0..1 s of contact
    // What sound and traces read: compression with the unevenness of the ground, of this frame and the one before, and
    // the SP_* weights of the frame.
    float shownCompression = 0.0f, lastShownCompression = 0.0f;
    float weights[kRetailSurfaceSlots] = {};

    float bumpTimer = 0.0f, bumpPeriod = 0.0f, bumpRough = 0.0f, bumpHeight = 0.0f;
    RetailTyreMaterial material;
};

// One thing other than the ground that the vehicle ran into during the last frame, at its hardest contact.
struct RetailTouch
{
    int id = 0;                       // RetailObstacle::id
    float point[3] = {}, normal[3] = {}; // The normal points to the vehicle
    float motion[3] = {};             // Of the vehicle at the point, relative to the obstacle
    float approach = 0.0f;            // m/s along the normal
};

struct RetailVehicleDynamics
{
    bool ready = false;
    bool playerControlled = true;
    int wheelCount = 0;

    // Rigid body
    float orientation[4] = {0.0f, 0.0f, 0.0f, 1.0f}; // x y z w
    float position[3] = {};        // Centre of mass
    float positionError[3] = {};   // Compensated-sum remainder
    float velocity[3] = {};
    float angularVelocity[3] = {};
    float accel[3] = {};
    float angularAccel[3] = {};
    float frameAccel[3] = {};      // Velocity change over the previous frame
    float lastVelocity[3] = {};
    float up[3] = {0.0f, 1.0f, 0.0f}, left[3] = {1.0f, 0.0f, 0.0f}, forward[3] = {0.0f, 0.0f, 1.0f};

    float mass = 0.0f, inverseMass = 0.0f;
    float inverseInertia[9] = {};        // Forces, row-vector convention
    float inverseImpactInertia[9] = {};  // Hard contacts
    float centreOfMass[3] = {};          // Model space, with the rider's shift
    float appliedCentreOfMass[3] = {};   // The one hubs and inertia were built for
    float boundingRadius = 0.0f;

    // Drivetrain
    float engineRpm = 500.0f, engineAccel = 0.0f;
    int gear = 0, targetGear = 0, gearBeforeShift = 0;
    float shiftTimer = 0.0f;       // 0 = no shift in progress
    float shiftOpen = 0.0f, shiftHold = 0.0f, shiftClose = 0.0f;
    float sinceUpshift = 0.0f, sinceDownshift = 0.0f;
    float shiftReluctance = 0.0f;
    float slowTimer = 0.0f;
    float throttle = 0.0f;         // After clutch and traction logic
    float standstillBrake = 0.0f;
    float lastDrivePedal = 0.0f;
    float tachoRpm = 0.0f;         // Smoothed, before the rattle terms
    float displayRpm = 0.0f;       // What the tachometer and the engine sound show
    bool tachoLimited = false;     // The limiter threw the tachometer back in this frame
    float brakePedal = 0.0f;       // 0..1, the pedal that slows down in the current gear; 1 for a wreck (0x005CD8F0)

    // Steering and assists
    float steerYaw = 0.0f, steerLinear = 0.0f, steerYawAlt = 0.0f, steerAlt = 0.0f;
    float steerGripAngle = 0.0f, steerAngle = 0.0f;
    float bodySteerAxis[3] = {0.0f, 0.0f, 1.0f};
    float counterSteer = 0.0f, yawGrip = 0.0f, yawCommand = 0.0f;
    float steerIdleTime = 0.0f;
    float slopeGrip = 1.0f;

    float speed = 0.0f, forwardSpeed = 0.0f, drivenWheelSpeed = 0.0f;
    float airTime = 0.0f;          // No wheel on the ground
    float partialAirTime = 0.0f;   // Not all wheels on the ground
    float airControlTime = 0.0f;
    float upsideDownTime = 0.0f;
    bool resetWanted = false;      // Rolled over and stuck
    float groundNormal[3] = {0.0f, 1.0f, 0.0f};       // Under the centre of mass
    float smoothedGround[3] = {0.0f, 1.0f, 0.0f};
    float groundHeight = 0.0f;
    float waterDepth[kRetailMaxWheels] = {};
    float hardestImpact = 0.0f;    // Largest normal impulse speed of the last step, m/s

    RetailTouch touches[kRetailMaxTouches];
    int touchCount = 0;
    int broken[kRetailMaxBreaks] = {}; // RetailObstacle::id of what broke during the last frame
    int brokenCount = 0;

    // Loose objects only. One stands still until something touches it with more than `frozen` m/s; < 0 = it moves.
    float frozen = -1.0f;
    // Loose objects only: the fastest parting at a contact with a vehicle, object or other loose body, m/s. Whoever
    // sounds the hit sets it back to 0.
    float hitSpeed = 0.0f;
    float substep = 0.01f;
    float restTime = 0.0f, restPoint[3] = {}, unrest = 0.0f; // Asleep after 2 s at one place (0x0070B5D0)

    // The hit that slid fastest since ClearRetailHit, player's vehicle only (0x0051E9E0). Slide speed and approach speed
    // are scaled by the share of the other mass; `hitVector` is the motion at the contact times that approach speed.
    float hitSlide = 0.0f, hitVector[3] = {};
    // Pieces to throw off at `debrisPoint`, player's vehicle only; the owner sets the count back to 0.
    int debrisCount = 0;
    float debrisWait = 0.0f, debrisPoint[3] = {};
    // Contacts that throw sparks, player's vehicle only: they slide at 10 m/s or more (0x005D07F0). `sparkSerial` rises with
    // each; the fastest one of the frame stays.
    uint32_t sparkSerial = 0u;
    float sparkSlide = 0.0f, sparkPoint[3] = {}, sparkMotion[3] = {};

    // Damage and wreck (0x0051EE90, 0x00528E40)
    float damage[kRetailDamageParts] = {}; // 0..1
    float hitDamage = 0.0f, hitDirection[3] = {}; // Worst contact of the frame, body space
    float frameDamage = 0.0f;
    float dirt[kRetailDamageParts] = {};   // 0..1
    float scrape = 0.0f;                   // Worst sliding contact of the frame
    float takeOffHeight = 0.0f;
    float drownTime = 0.0f;
    bool flooded = false;          // Every wheel deeper than VPP 581: the controls are dead and the brakes on
    bool wrecked = false;          // Until the owner places the vehicle anew
    float stormTime = 0.0f;        // Seconds within the tornado's radius
    bool stormProof = false;       // Loose objects only: thrown by the tornado, which has no more hold on it
    bool carried = false;          // Wrecked because the tornado took it: rises (state 2 of 0x00528E40)
    float hullFriction = 0.0f;     // A wreck's differs, from the frame after it broke

    uint32_t randomState = 0x2F6E2B1u;
    RetailWheelState wheels[kRetailMaxWheels];

    // Vehicles the computer drives chase a pose that the driver logic moves along its path (retail_ai_driver.h).
    bool following = false;
    float followPosition[3] = {};
    float followOrientation[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    float followVelocity[3] = {};
    float followLastSpeed = 0.0f, followPedal = 0.0f; // Pedal > 0 throttle, < 0 brake
    float shuntTime = 0.0f;        // Set by ShuntRetailVehicle; no help from the target while >= 1 s
    float shuntBrakeTime = 0.0f;   // Same; brakes and leaves the throttle meanwhile
};

// One ground triangle; (b - a) x (c - a) points out of the ground.
struct RetailTriangle
{
    float a[3], b[3], c[3];
};

enum class RetailShape : uint8_t
{
    kBox,
    kSphere, // Of radius half[0]; stops the hull only
    kFaces,  // `faces`, one-sided like the ground
    kTree,   // A trunk of radius half[0] that starts at `centre`; stops the hull only
    kBush,
};

// Something solid in the way: a building, a trunk, a vehicle that only moves along at `velocity`.
struct RetailObstacle
{
    int id = 0;                    // Chosen by the owner, comes back in RetailTouch
    RetailShape shape = RetailShape::kBox;
    float centre[3] = {};
    float axis[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
    float half[3] = {};
    const RetailTriangle* faces = nullptr; // Read before the owner is asked again
    int faceCount = 0;
    float mass = 0.0f;             // > 0 = vehicle
    float velocity[3] = {};
    bool breaks = false;           // A hard hit breaks it: it is gone for the hitter, see RetailVehicleDynamics::broken
};

struct RetailGround
{
    void* user = nullptr;
    // Collects the ground triangles near a sphere, asked once per frame; returns how many were written.
    int (*triangles)(void* user, const float centre[3], float radius, RetailTriangle* out, int maxTriangles) = nullptr;
    // Solid objects near a sphere, asked once per frame; may be null.
    int (*obstacles)(void* user, const float centre[3], float radius, RetailObstacle* out, int maxObstacles) = nullptr;
    // Ground height and normal below `position`; false when there is none.
    bool (*below)(void* user, const float position[3], float* height, float normal[3]) = nullptr;
    // Unevenness of loose ground too fine for the triangles, 0..1; may be null.
    float (*noise)(void* user, float x, float z) = nullptr;
    // How far the water stands above the ground at a place; 0 without water. Asked for wheels that drive on water only,
    // may be null.
    float (*water)(void* user, const float position[3], float* groundHeight) = nullptr;
};

// What a loose object is made of, in the space of its model.
struct RetailLooseShape
{
    static constexpr int kMaxBoxes = 8, kMaxSpheres = 8;
    struct Box
    {
        float centre[3] = {};
        float axis[3][3] = {{1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, 0.0f, 1.0f}};
        float half[3] = {};
    } boxes[kMaxBoxes];
    struct Sphere
    {
        float centre[3] = {};
        float radius = 0.0f;
    } spheres[kMaxSpheres];
    int boxCount = 0, sphereCount = 0;
    float density = 50.0f; // User define MASSEVOLUMIQUE; counts for more than 1 m3 only

    // From FinishRetailLooseShape
    float centreOfMass[3] = {};
    float mass = 0.0f, boundingRadius = 0.0f;
    float inverseInertia[9] = {};
};

// Mass and inertia (0x00712DE0, 0x00531560, 0x00531A80). False for a shape without volume.
bool FinishRetailLooseShape(RetailLooseShape* shape);

// Everything constant for one vehicle or loose object.
struct RetailVehicleSetup
{
    const RetailLooseShape* loose = nullptr; // A loose object; the rest does not count then
    const float* params = nullptr; // [kRetailVehicleParamCount], indexed by VehiclePP number
    bool riddenAstride = false;    // Bikes and quads
    RetailVehicleGeometry geometry;
};

// Places the vehicle at rest with its reference point (model origin) at `origin`, heading `yaw` (forward = sin,0,cos).
void InitRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const float origin[3], float yaw);

// Places the vehicle at rest above `ground`, upright on `normal` (0x005273B0). It drops onto its springs from there.
void PlaceRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const float ground[3], const float normal[3],
                        float yaw);

// Height of the centre of mass above the ground of a vehicle that is placed or not simulated (0x005CAE60).
float RetailPlacementHeight(const RetailVehicleSetup& setup);

// Places a loose object with its model origin at `origin`, orientation x y z w. It stands until something touches it.
// `spawned`: a piece that just broke off, which only sleeps after a while.
void InitRetailLoose(RetailVehicleDynamics* state, const RetailLooseShape& shape, const float origin[3],
                     const float orientation[4], bool spawned);

// Whether it lies still; StepRetailVehicles leaves loose objects that sleep alone unless something awake is near.
bool RetailLooseSleeps(const RetailVehicleDynamics& state);

// Work done by StepRetailVehicles since the program started, to keep an eye on its cost
struct RetailStepWork
{
    uint32_t bodies = 0u;      // Vehicles and loose objects moved
    uint32_t loose = 0u;       // Of which loose objects
    uint32_t triangles = 0u;   // Taken from the ground and the faces of objects
    uint32_t faceTests = 0u;   // Triangle looked at by a hull or sphere
    uint32_t separations = 0u; // Box against triangle, axis by axis
    uint32_t contacts = 0u;
    uint32_t impulses = 0u;    // Contacts worked on by the impulse iteration
};
const RetailStepWork& RetailWorkDone();

// Cheaper loose objects, not from the original (docs/VEHICLE_DYNAMICS.md): fewer contacts, longer steps away from vehicles, sooner
// asleep. Vehicles that touch none move the same bit for bit. Off from the start, the game turns it on (`loosesave`).
void SetRetailLooseSaving(bool on);
bool RetailLooseSaving();

struct RetailVehicleStep
{
    RetailVehicleDynamics* state = nullptr;
    const RetailVehicleSetup* setup = nullptr;
    RetailVehicleInput input;
    const RetailWheelSurface* surfaces = nullptr; // One entry per wheel
    const RetailGround* ground = nullptr;
    int id = 0;                                   // RetailTouch::id for the others
};

// Advances vehicles and loose objects that may run into each other by one rendered frame of `dt` seconds. Their order
// matters like in the original: of two that touch, the first counts as the one that hits. Vehicles come first.
void StepRetailVehicles(const RetailVehicleStep* steps, int count, float dt);

// The same for one that is alone.
void StepRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const RetailVehicleInput& input,
                       const RetailWheelSurface* surfaces, const RetailGround& ground, float dt);

// For the reader of `hitSlide` and `hitVector` (0x0051FE20).
void ClearRetailHit(RetailVehicleDynamics* state);

// The player or a traffic car ran into this computer-driven vehicle at `contact` (0x0051F6C0).
void ShuntRetailVehicle(RetailVehicleDynamics* state, const float contact[3], bool isTraffic);

// Steering and pedals that chase `follow*` (0x005C97D0).
RetailVehicleInput FollowRetailTarget(RetailVehicleDynamics* state);

// One of the two collision boxes of a vehicle whose model origin is at `origin`.
void RetailVehicleBox(const RetailVehicleSetup& setup, bool outer, const float origin[3], const float left[3],
                      const float up[3], const float forward[3], RetailObstacle* out);

// World position of the model origin.
void RetailVehicleOrigin(const RetailVehicleDynamics& state, float out[3]);

} // namespace fuelgx
