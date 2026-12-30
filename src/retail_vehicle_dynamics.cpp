// src/retail_vehicle_dynamics.cpp
//
// See retail_vehicle_dynamics.h. Addresses in comments are the original FUEL.exe functions each part implements.

#include "fuelgx/retail_vehicle_dynamics.h"

#include <math.h>
#include <string.h>

#include <algorithm>
#include <initializer_list>
#include <iterator>
#include <memory>
#include <vector>

namespace fuelgx
{

namespace
{

// ---------------------------------------------------------------------------------------------------------
// VehiclePP indices (Param/VehiclesParam.tsc)
// ---------------------------------------------------------------------------------------------------------
enum VehicleParam : int
{
    kMass = 2,
    kInertiaScale = 4,        // x3, forces
    kImpactInertiaScale = 7, // x3, hard contacts
    kHullDrop = 10,
    kComHeight = 11,
    kComForward = 12,

    kRollAssistGain = 15, kRollAssistMax = 16,             // Towards the lean target
    kRollReturnGain = 17, kRollReturnMax = 18,             // From the wrong side
    kRollLiftGain = 19, kRollLiftMax = 20,                 // While the body is below the target
    kLeanLimit = 21, kLeanPerLateralAccel = 22, kLeanPerSteer = 23, kLeanSpeedScale = 24,
    kAirControlDelay = 33, kAirSelfRighting = 36,
    kRiderShiftDrive = 37, kRiderShiftRest = 38, kRiderShiftSide = 39, kRiderShiftSpeed = 40,
    kAirRoll = 41, kAirYaw = 42, kAirPitch = 43, kAirDamping = 44,

    kDrivenFront = 46, kDrivenRear = 47,
    kRollRadiusFront = 49, kRollRadiusRear = 50,
    kWheelInertiaFront = 53, kWheelInertiaRear = 54,
    kTravelFront = 55, kTravelRear = 56,
    kWheelReaction = 68, kSlipPerTorque = 69,

    kSpringTravel = 71, kSpringPreload = 73, kSpringCompliance = 75, // Front/rear pairs from here on
    kSpringDampCompress = 79, kSpringDampRebound = 81,
    kSpringDampCompressLow = 83, kSpringDampReboundLow = 85,
    kSpringMaxAccel = 89,
    kAntiRoll = 87,
    kImpactPivot = 13,
    kBrakeDragCoast = 91, kBrakeDragBoost = 92,

    kDragGrounded = 93, kDragAirborne = 94, kDragAxes = 95, // x3
    kSpinDragFast = 98, kSpinDragSpeed = 99, kSpinDragSlow = 100,
    kSpinDragPitch = 101, kSpinDragYaw = 102, kSpinDragYawSteering = 103, kSpinDragRoll = 104,
    kSlopeGripAngle = 107,

    // Tyre table: road block, the same block for off-road follows at +kOffRoad.
    kGripPeakLong = 108, kGripPeakLat = 110, kGripFadeLong = 112, kGripFadeLat = 114,
    kGripSlideLong = 116, kGripSlideLat = 118,
    kSlideGainLongSlow = 120, kSlideGainLatSlow = 122, kSlideGainLongFast = 124, kSlideGainLatFast = 126,
    kSlideGainSpeed = 128, kRollingDrag = 129,
    kOffRoad = 132 - 108,
    kTyreStiffnessSlow = 156, kTyreStiffnessFast = 158,
    kSpeedGripFront = 164, kSpeedGripRear = 174, kSpeedGripBrakeFront = 184, kSpeedGripBrakeRear = 194, // x10

    kYawGripSlow = 204, kYawGripFast = 228, // Two 9-entry condition blocks each, see YawConditions
    kYawRampSpeed = 222, kYawFadeSpeed = 224,
    kYawSurface = 246,                         // x18
    kYawSpeedDivisor = 264, kYawAirBlendTime = 265,
    kYawForceSlow = 266, kYawForceFast = 268,
    kCounterSteerRate = 270,
    kYawRateCoast = 271, kYawRateBrake = 272, kYawRateHandbrake = 273, kYawRateThrottle = 274,

    kLoadSensitivity = 275, kReferenceLoadSlow = 277, kReferenceLoadSpeed = 279, kReferenceLoadFast = 280,
    kBreakSpeed = 575, // Faster hits break what can break
    kBodyFriction = 282, kBodyRestitution = 283, kBodyRestitutionSide = 284,
    kVehicleRestitution = 285, kPlayerRestitution = 286,
    kGravityAirDelay = 287, kGravity = 288, kGravityAirborne = 289,
    kDownforce = 291, kDownforceAirborne = 292,
    kVisualSteerSlow = 295, kVisualSteerFast = 296, kVisualSteerSpeed = 297,
    kSteerGripCoast = 298, kSteerGripBrake = 299, kSteerGripThrottle = 300, kSteerGripAirborne = 301,
    kSteerMaxCoast = 302, kSteerMaxBrake = 303, kSteerMaxThrottle = 304, kSteerMaxAirborne = 305,
    kSteerRate = 306, kSteerRateReturn = 307, kSteerRateOpposite = 308,
    kYawSteerRate = 309, kYawSteerRateReturn = 310, kYawSteerRateOpposite = 311,
    kYawSteerWeight = 312, kYawSteerAltWeight = 313, kSteerAltGrip = 314,
    kSteerAltRate = 315, kYawSteerAltRate = 316, kSteerAltRateReturn = 317, kYawSteerAltRateReturn = 318,
    kSteerAltRateOpposite = 319, kYawSteerAltRateOpposite = 320,
    kSteerSmoothing = 321, kYawUsesWheelSpeed = 322,

    kEngineInertia = 323, kEngineMaxRpm = 324, kEngineIdleRpm = 325, kIdleGovernor = 326,
    kEngineTorque = 327, kUphillTorque = 328, kEngineBraking = 329,
    kTorqueCurve = 338,       // x11
    kGearCount = 349, kFinalDrive = 350,
    kGearRatio = 351,         // [0] reverse, [1..] forward
    kGearEfficiency = 359,
    kTachoCurve = 367, kTachoAtIdle = 368, kTachoAtMax = 369, kTachoCompression = 370, kTachoSpin = 371,
    kTachoRise = 389, kTachoRiseSpinning = 390, kTachoLimiter = 391, kTachoLimiterDrop = 392,
    kSilentReverse = 677,
    kShiftGuardSame = 374, kShiftGuardOther = 375, kReverseDelay = 376,
    kRigidClutch = 377, kEngineReaction = 378, kClutchStiffness = 379, kClutchLossStraight = 380, kClutchLossSideways = 381,
    kDownshiftTimes = 382, kUpshiftTimes = 385,
    kDownshiftBlip = 388,
    kSlipSpeedScale = 393, kShiftReluctanceRecovery = 394,
    kBrakeTorqueFront = 395, kBrakeTorqueRear = 396, kHandbrakeTorque = 397,
    kHasAbs = 398, kAbsRelease = 399, kAbsRecover = 400,
    kWreckDamage = 584, kHitPoints = 585,
    kFrontHitSpeed = 586, kFrontHitDamage = 587, kSideHitSpeed = 588, kSideHitDamage = 589,
    kTopHitSpeed = 590, kTopHitDamage = 591, kScrapeSpeed = 592, kScrapeDirt = 593,
    kDirtSpeed = 594, kDirtRate = 595, kDirtFade = 596, kDirtWash = 597, kDirtRain = 598,
    kWreckSideSpeed = 599, kWreckTilt = 627,
    kWheelHitSlip = 643,
    kWreckLandingTime = 628, kWreckLandingPitch = 629, kWreckLandingRoll = 630,
    kWaterDrag = 577, kWaterDragDeep = 579, kWaterMinDepth = 580, kWaterDeepDepth = 581,
    kDrivesOnWater = 631, // The hovercraft
    kStandstillSpeed = 663,
    kBumpKick = 664, kBumpHeight = 665, kBumpDip = 666, kGroundNoise = 667,
};

// Conditions inside each yaw-grip block; the 9 values are {road x4, airborne, off-road x4}.
enum YawConditions : int { kYawCoast = 0, kYawThrottle = 1, kYawBrake = 2, kYawHandbrake = 3 };

constexpr double kDegree = 0.01745329238474369;
constexpr double kPi2 = 6.283185482025146;
constexpr double kRateBase = 30.30303; // Smoothing rates are "per 33 ms"
constexpr double kTinyLoad = 9.999999974752427e-07;
constexpr float kSpeedCap = 83.34f;
constexpr float kSubstep = 0.01f;
constexpr double kDragVolume = 200.0;

// ---------------------------------------------------------------------------------------------------------
// Vector helpers
// ---------------------------------------------------------------------------------------------------------
struct V3
{
    double x, y, z;
};

inline V3 Load(const float v[3]) { return {v[0], v[1], v[2]}; }
inline void Store(float out[3], const V3& v)
{
    out[0] = static_cast<float>(v.x);
    out[1] = static_cast<float>(v.y);
    out[2] = static_cast<float>(v.z);
}
inline V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline V3 operator*(const V3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
inline double Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 Cross(const V3& a, const V3& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
inline double Length(const V3& a) { return sqrt(Dot(a, a)); }
inline V3 Normalised(const V3& a, double minLength = 1e-3)
{
    const double len = Length(a);
    return (len > minLength) ? a * (1.0 / len) : a;
}
inline V3 Rounded(const V3& v) { return {static_cast<float>(v.x), static_cast<float>(v.y), static_cast<float>(v.z)}; }
inline void Accumulate(float out[3], const V3& v) { Store(out, Load(out) + v); }

inline double Clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
inline double Clamp01(double v) { return Clamp(v, 0.0, 1.0); }
inline double Min(double a, double b) { return a < b ? a : b; }
inline double Max(double a, double b) { return a > b ? a : b; }
inline double Lerp(double a, double b, double t) { return (1.0 - t) * a + t * b; }

// out = v rotated by q
inline V3 Rotate(const float q[4], const V3& v)
{
    const V3 u = {q[0], q[1], q[2]};
    const V3 t = Cross(u, v) * 2.0;
    return v + t * static_cast<double>(q[3]) + Cross(u, t);
}
// Shortest rotation that takes the up axis to the unit vector `v` (0x006443A0).
inline void RotationFromUp(const V3& v, float q[4])
{
    V3 half = Normalised({v.x, v.y + 1.0, v.z});
    if (half.x * half.x + half.z * half.z < 1e-6f)
        half = {0.0, 1.0, 0.0};
    q[0] = static_cast<float>(half.z);
    q[1] = 0.0f;
    q[2] = static_cast<float>(-half.x);
    q[3] = static_cast<float>(half.y);
}
inline V3 RotateInverse(const float q[4], const V3& v)
{
    const float inv[4] = {-q[0], -q[1], -q[2], q[3]};
    return Rotate(inv, v);
}

// v * (R^T M R): `m` is a body-space matrix in row-vector convention, `v` a world vector.
inline V3 ApplyWorld(const float q[4], const float m[9], const V3& v)
{
    const V3 l = RotateInverse(q, v);
    return Rotate(q, {l.x * m[0] + l.y * m[3] + l.z * m[6],
                      l.x * m[1] + l.y * m[4] + l.z * m[7],
                      l.x * m[2] + l.y * m[5] + l.z * m[8]});
}

bool Invert3x3(const double m[9], float out[9])
{
    const double c0 = m[4] * m[8] - m[5] * m[7];
    const double c1 = m[5] * m[6] - m[3] * m[8];
    const double c2 = m[3] * m[7] - m[4] * m[6];
    const double det = m[0] * c0 + m[1] * c1 + m[2] * c2;
    if (fabs(det) < 1e-12)
        return false;
    const double s = 1.0 / det;
    const double inv[9] = {c0, m[2] * m[7] - m[1] * m[8], m[1] * m[5] - m[2] * m[4],
                           c1, m[0] * m[8] - m[2] * m[6], m[2] * m[3] - m[0] * m[5],
                           c2, m[1] * m[6] - m[0] * m[7], m[0] * m[4] - m[1] * m[3]};
    for (int i = 0; i < 9; ++i)
        out[i] = static_cast<float>(inv[i] * s);
    return true;
}

// Exponential approach that covers (1 - 1/rate) of the distance every 33 ms (0x004100B0, 0x0040FB70).
inline double SmoothFraction(double rate, double dt) { return 1.0 - 1.0 / pow(rate, dt * kRateBase); }
inline double Smooth(double current, double target, double rate, double dt)
{
    const double d = target - current;
    return fabs(d) < kTinyLoad ? target : current + d * SmoothFraction(rate, dt);
}

// Corner `i` (0..7) of a box around the origin.
inline V3 Corner(int i, const V3& half)
{
    return {(i & 1) ? half.x : -half.x, (i & 2) ? half.y : -half.y, (i & 4) ? half.z : -half.z};
}

inline bool IsRear(int wheel) { return IsRetailRearWheel(wheel); }

// ---------------------------------------------------------------------------------------------------------
// One frame of simulation
// ---------------------------------------------------------------------------------------------------------
struct Contact
{
    V3 point, normal;
    V3 surfaceVelocity; // Ground plus tread
    double depth;
    int wheel;          // -1 = hull
    int obstacle = -1;  // -1 = ground
    class Stepper* other = nullptr; // The vehicle that was hit
    double restitution, friction;
    // Hard-contact solver
    V3 arm, angularResponse;
    double effectiveMass, bias;
    V3 otherArm, otherResponse; // The same for the vehicle that was hit
    double push = 0.5; // Part of the depth it works off per second
    uint32_t seen = 0u, otherSeen = 0u; // Stepper::kicks of both bodies when it last had nothing to do

    void Reset() // What the makers of a contact do not set themselves
    {
        surfaceVelocity = {0.0, 0.0, 0.0};
        restitution = friction = 0.0;
        push = 0.5;
        seen = otherSeen = 0u;
    }
};

struct Triangle
{
    V3 a, b, c;
    V3 e0, e1, e2;     // b - a, c - a, c - b
    V3 cross, normal;  // e0 x e1, raw and unit
    double area2;      // Length of `cross`
    V3 low, high;
    int obstacle;      // -1 = ground
    mutable bool hasInside;
    mutable V3 inside[3]; // Unit, in the plane, towards the inside of e0, e1, e2; made when needed

    // Whether the box centre +- reach is clear of the box around the triangle
    bool Clear(const V3& centre, const V3& reach) const
    {
        return centre.y - reach.y > high.y || centre.x + reach.x < low.x || centre.x - reach.x > high.x ||
               centre.z + reach.z < low.z || centre.z - reach.z > high.z || centre.y + reach.y < low.y;
    }
};

// The triangles a wheel can touch as long as its centre stays within a metre of `centre`
struct WheelTriangles
{
    V3 centre;
    int count = -1;
    uint16_t index[1024];
};

// Triangles near the vehicles that are solved together, those of each vehicle in one run. The original has no limit.
std::vector<Triangle> triangleStore;

RetailStepWork work;
bool looseSaving = false; // SetRetailLooseSaving

// Collision box in world space
struct Box
{
    V3 centre;
    V3 axis[3];
    double half[3];
};

// Half the size of the upright box around it, and a little more
V3 BoxReach(const Box& box)
{
    const V3 &ax = box.axis[0], &ay = box.axis[1], &az = box.axis[2];
    const double(&half)[3] = box.half;
    return {fabs(ax.x) * half[0] + fabs(ay.x) * half[1] + fabs(az.x) * half[2] + 1e-3,
            fabs(ax.y) * half[0] + fabs(ay.y) * half[1] + fabs(az.y) * half[2] + 1e-3,
            fabs(ax.z) * half[0] + fabs(ay.z) * half[1] + fabs(az.z) * half[2] + 1e-3};
}

struct Ball
{
    V3 centre;
    double radius;
};

struct Overlap
{
    V3 normal; // Unit
    double depth;
};

// Deepest-overlap search over the separating axes
struct Separation
{
    double depth;
    V3 normal; // From the box towards the triangle
    int feature; // 1 = triangle face, 2..4 = box face, 5..13 = 3 * box axis + triangle edge
};

// Working arrays of a body for one step: 30 KiB, so they are kept instead of being made anew
struct Scratch
{
    WheelTriangles nearWheel[kRetailMaxWheels];
    RetailObstacle obstacles[kRetailMaxObstacles];
    Contact contacts[kRetailMaxContacts];
};

// A vehicle or, without wheels and parameters, a loose object
const float kNoParams[kRetailVehicleParamCount] = {};

class Stepper
{
public:
    Stepper(RetailVehicleDynamics& state, const RetailVehicleSetup& setup, const RetailVehicleInput& input,
            const RetailWheelSurface* surfaces, const RetailGround& ground, int vehicleId, Scratch* scratch)
        : s(state), p(setup.loose ? kNoParams : setup.params), geometry(setup.geometry), loose(setup.loose),
          riddenAstride(setup.riddenAstride),
          in(input), surface(surfaces), world(ground), id(vehicleId), nearWheel(scratch ? scratch->nearWheel : nullptr),
          obstacles(scratch ? scratch->obstacles : nullptr), contacts(scratch ? scratch->contacts : nullptr)
    {
        for (int w = 0; nearWheel && w < s.wheelCount; ++w)
            nearWheel[w].count = -1;
    }

    void GatherTriangles(double dt);
    void FindExtent(double margin);
    void Extent(float (&low)[3], float (&high)[3]) const
    {
        std::copy(extentLow, extentLow + 3, low);
        std::copy(extentHigh, extentHigh + 3, high);
    }
    bool Near(const RetailTriangle& t) const;
    void PreStep(double dt);
    static void Integrate(Stepper* group, int count, double dt);
    void PostStep(double dt);
    void PlaceMassAndHubs();
    void UpdateAxes();
    void UpdateMaterials();
    bool IsLoose() const { return loose != nullptr; }
    bool Dozes() const { return dozes; }
    void LieDown();
    static void Wake(Stepper* group, int count);

private:
    RetailVehicleDynamics& s;
    const float* p;
    const RetailVehicleGeometry& geometry;
    const RetailLooseShape* loose;
    const bool riddenAstride;
    const RetailVehicleInput& in;
    const RetailWheelSurface* surface;
    const RetailGround& world;
    const int id;

    // Lies still while others of its group move: neither moves nor looks at the world, the others meet it as a fixed body.
    bool dozes = false;
    bool disturbed = false; // Something in motion touched it
    double frameTime = 0.0;
    float extentLow[3], extentHigh[3]; // FindExtent
    size_t firstTriangle = 0u; // In triangleStore
    WheelTriangles* const nearWheel;
    int triangleCount = 0;
    const Triangle& Face(int i) const { return triangleStore[firstTriangle + static_cast<size_t>(i)]; }
    RetailObstacle* const obstacles;
    int obstacleCount = 0;
    Box hull[RetailLooseShape::kMaxBoxes]; // Against the world
    int hullCount = 1;
    Box outer; // Of a vehicle, against other bodies
    Ball balls[RetailLooseShape::kMaxSpheres];
    int ballCount = 0;
    const Box* Outer() const { return loose ? hull : &outer; }
    int OuterCount() const { return loose ? hullCount : 1; }
    Contact* const contacts;
    int contactCount = 0;
    // Of a loose object, with the world, from the substep before: TakeKeptContacts
    struct Kept
    {
        V3 arm, normal; // `arm` in the axes of the body
        V3 point;
        double depth;
        int obstacle;
    };
    static constexpr int kMostKept = 12;
    Kept kept[kMostKept];
    int keptCount = -1; // -1: none kept, look at the world
    V3 force = {0, 0, 0}, torque = {0, 0, 0};
    V3 spinDrag = {0, 0, 0}; // Of a loose object, already an acceleration

    // At the start of a substep
    struct Start
    {
        V3 velocity, angularVelocity, accel, angularAccel;
        double engineAccel;
        float orientation[4];
        float jointSpeed[kRetailMaxWheels], jointAccel[kRetailMaxWheels];
    } start;
    V3 before[2]; // Velocities before an iteration over the hard contacts
    uint32_t kicks = 1u, kicksBefore = 1u; // Changes of the velocities by impulses
    V3 speed, spin; // Kick
    uint8_t hard[kRetailMaxContacts]; // Those of the contacts that SolveHardContact is for
    int hardCount = 0;

    // Parameters come as front/rear pairs.
    double Axle(int param, int wheel) const { return p[param + (IsRear(wheel) ? 1 : 0)]; }
    bool Driven(int wheel) const { return Axle(kDrivenFront, wheel) > 0.5; }

    // Pilot input as the drivetrain sees it: in reverse the pedals swap.
    // Nobody drives a wreck; its brakes are on.
    bool Dead() const { return s.wrecked || s.flooded; }
    double DrivePedal() const { return Dead() || in.raceEnding ? 0.0 : Max(0.0, s.gear == -1 ? in.brake : in.throttle); }
    double BrakePedal() const { return s.wrecked || in.raceEnding ? 1.0 : Max(0.0, s.gear == -1 ? in.throttle : in.brake); }
    double Handbrake() const { return (in.handbrake && !Dead() && p[kHandbrakeTorque] >= 0.1f) ? 1.0 : 0.0; }
    double AnyBrake() const { return 1.0 - (1.0 - BrakePedal()) * (1.0 - Handbrake()); }
    double WheelBrake(int w) const { return IsRear(w) ? AnyBrake() : BrakePedal(); }
    double Throttle() const // 0x00524160
    {
        return s.shuntBrakeTime > 0.0f ? 0.0 : Clamp01(DrivePedal() - 2.0 * Clamp01(AnyBrake() - 0.5));
    }
    double Brake() const { return Dead() || s.shuntBrakeTime > 0.0f ? 1.0 : Max(s.standstillBrake, BrakePedal()); }       // 0x00523E90
    double Steer() const { return Dead() ? 0.0 : in.steer; }
    double Lean() const { return Dead() ? 0.0 : in.lean; }

    // Not merely settling (0x0070B5D0)
    bool InMotion() const { return !loose || s.unrest > 0.4f; }
    double InverseMass() const { return dozes ? 0.0 : s.inverseMass; }

    // Wheel contact queries
    bool Grounded(int w) const { return s.wheels[w].compression > kTinyLoad; }
    int GroundedCount() const;
    double SlipRatio(int w) const; // > 1 = sliding, 0x00523C50
    bool LostGrip(int w) const;    // Sliding or in the air, 0x00524290
    bool Sliding(int w) const;     // Sliding on the ground, 0x00524240
    bool FrontSliding(int w) const; // At or past the limit on the ground
    int LostFrontWheels() const;
    int FrontWheels() const { return s.wheelCount > 2 ? 2 : 1; }

    // Drivetrain
    double GearRatio(int gear) const;
    double GearEfficiency(int gear) const;
    double EngineTorque(double rpm) const;
    double DrivenRadius() const;
    double PullAtSpeed(double speed, int gear) const;
    double ShiftClutch() const;
    double BrakeClutch() const { return Clamp01(1.0 - 2.0 * Clamp01(AnyBrake() - 0.5)); }
    double Clutch() const { return Min(ShiftClutch(), BrakeClutch()); }
    double ClutchLoss() const;

    void UpdateSteerInput(double dt);
    int ChooseGear();
    void UpdateGearbox(double dt);
    void UpdateYawAssist(double dt);
    void UpdateSteering(double dt);
    void AimFrontWheels(const V3& axis, float (RetailWheelState::*out)[3]);
    void UpdateThrottle(double dt);
    void UpdateAbs(int wheel, double dt);
    void UpdateBumps(double dt);

    void AddTriangle(const V3& a, const V3& b, const V3& c, int obstacle);
    V3 OtherVelocity(const Contact& k) const;
    bool Touch(const Contact& k, bool counts);
    void Report(const Contact& k, const V3& motion, bool counts, double otherMass, int otherId);
    void NoteSlide(const Contact& k, const V3& motion, double massRatio);

    static void Substep(Stepper* group, int count, double dt);
    static void Derivatives(Stepper* group, int count);
    static void CollectContacts(Stepper* group, int count);
    void SaveStart();
    void PrepareTread();
    void PrepareContacts();
    Box BodyBox(const float (&centre)[3], const float (&half)[3]) const;
    void Move(double dt);
    void CollideWithWorld();
    void CollideWith(Stepper& other);
    void DropDoubleContacts();
    void ThinContacts(int from);
    bool KeepsContacts() const;
    void KeepContacts();
    void TakeKeptContacts();
    void AddWheelContacts(int w);
    void AddWaterContact(int w);
    void AddWheelContact(int w, const V3& toCentre, const V3& faceNormal, double depth, int obstacle, Stepper* other,
                         const Stepper* boxOwner = nullptr);
    void BendNormal(Contact& k) const;
    void AddHullContacts();
    void AddTrunkContact(const Box& box);
    void AddBallContacts();
    void AddHullContact(const V3& point, const V3& normal, double depth, int obstacle, Stepper* other = nullptr);
    void AddHullBoxContacts(const Box& box, const Box& own, int obstacle, Stepper* other);
    void ApplyContact(Contact& c);
    double ApplyTyreFriction(const Contact& c, const V3& tangential, double load, V3* accel);
    void VehicleForces();
    void LooseForces();
    void StormForce();
    void Rest(double dt);
    double SubstepLimit(double dt, double most);
    void FollowForces();
    void DrivetrainAccel();
    static void SolveHardContacts(Stepper* group, int count);
    bool PrepareHardContacts();
    void SolveHardContact(Contact& c);
    void Kick(const V3& change, const V3& spinChange);
    void CapKicked();
    void LimitDrivetrain();
    void ClampSpeeds();

    void SpreadDamage();
    void UpdateDirt(double dt);
    void UpdateWreck(double dt, bool landed, double timeOffWheels);
    void RollAssist(double dt);
    void AirControl(double dt);
    void ShiftRiderWeight();
    int DrivenSlots() const;
    double TachoTarget() const;
    void UpdateTacho(double dt);

    V3 PointVelocity(const V3& point) const
    {
        return Load(s.velocity) + Cross(Load(s.angularVelocity), point - Load(s.position));
    }
    V3 Pivot() const { return Load(s.position) + Rotate(s.orientation, {0.0, p[kImpactPivot], p[kImpactPivot + 1]}); }
    // Change of the rotation from a unit impulse with this lever
    V3 Spin(const V3& lever) const
    {
        if (dozes)
            return {0.0, 0.0, 0.0};
        if (!loose)
            return ApplyWorld(start.orientation, s.inverseImpactInertia, lever);
        return spinOf[0] * lever.x + spinOf[1] * lever.y + spinOf[2] * lever.z;
    }
    V3 spinOf[3]; // Of a loose object: Spin of the three axes, made once per substep
    void AddForce(const V3& f, const V3& point)
    {
        force = force + f;
        torque = torque + Cross(point - Load(s.position), f);
    }
    float Random01();
};

// Every new contact of a substep; the worst of the frame counts (0x0051EE90)
void NoteHit(RetailVehicleDynamics* state, const float* p, const V3& point, const V3& normal, const V3& motion, double massRatio)
{
    RetailVehicleDynamics& s = *state;
    const double approach = -Dot(motion, normal);
    if (approach < 0.0)
        return;
    const double fragile = 100.0 / p[kHitPoints];
    const double scrape = (Length(motion - normal * Dot(motion, normal)) - fragile * p[kScrapeSpeed]) * p[kScrapeDirt] * 20.0;
    s.scrape = static_cast<float>(Max(s.scrape, scrape));
    if (fabs(normal.y) >= 0.707f && approach <= 15.0)
        return;
    V3 dir = Normalised(point - Load(s.position));
    if (-normal.y < dir.y)
        dir = normal * -1.0;
    const double front = fabs(Dot(dir, Load(s.forward))), side = fabs(Dot(dir, Load(s.left)));
    const double top = fabs(Dot(dir, Load(s.up)));
    const double excess = (Max(Dot(motion, dir), 0.0) -
                           (p[kFrontHitSpeed] * front + p[kSideHitSpeed] * side + p[kTopHitSpeed] * top)) * massRatio;
    if (excess <= 0.0)
        return;
    const double damage = (p[kFrontHitDamage] * front + p[kSideHitDamage] * side + p[kTopHitDamage] * top) * excess *
                          fragile * 20.0;
    if (damage > s.hitDamage)
    {
        s.hitDamage = static_cast<float>(damage);
        Store(s.hitDirection, RotateInverse(s.orientation, dir));
    }
}

float Stepper::Random01()
{
    uint32_t x = s.randomState;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s.randomState = x;
    return static_cast<float>(x & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

int Stepper::GroundedCount() const
{
    int n = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        n += Grounded(w) ? 1 : 0;
    return n;
}

double Stepper::SlipRatio(int w) const
{
    const RetailWheelState& wheel = s.wheels[w];
    if (wheel.compression <= kTinyLoad)
        return 1.0e5;
    return (wheel.capacity >= kTinyLoad) ? static_cast<double>(wheel.demand) / wheel.capacity : 0.0;
}

bool Stepper::LostGrip(int w) const
{
    const RetailWheelState& wheel = s.wheels[w];
    return (wheel.capacity >= kTinyLoad && static_cast<double>(wheel.demand) / wheel.capacity > 1.0) ||
           wheel.compression <= 0.0f;
}

bool Stepper::Sliding(int w) const
{
    const RetailWheelState& wheel = s.wheels[w];
    return wheel.compression > 0.0f && wheel.capacity >= kTinyLoad &&
           static_cast<double>(wheel.demand) / wheel.capacity > 1.0;
}

bool Stepper::FrontSliding(int w) const
{
    const RetailWheelState& wheel = s.wheels[w];
    return wheel.compression > 0.0f && wheel.capacity >= kTinyLoad &&
           static_cast<double>(wheel.demand) / wheel.capacity >= 1.0;
}

int Stepper::LostFrontWheels() const
{
    int n = LostGrip(0) ? 1 : 0;
    if (s.wheelCount > 2 && LostGrip(2))
        ++n;
    return n;
}

void Stepper::UpdateAxes() // 0x00713B80
{
    Store(s.up, Rotate(s.orientation, {0.0, 1.0, 0.0}));
    Store(s.left, Rotate(s.orientation, {1.0, 0.0, 0.0}));
    Store(s.forward, Rotate(s.orientation, {0.0, 0.0, 1.0}));
}

// ---------------------------------------------------------------------------------------------------------
// Engine and gearbox
// ---------------------------------------------------------------------------------------------------------
double Stepper::GearRatio(int gear) const // 0x00524D00
{
    if (gear > 0)
        return static_cast<double>(p[kGearRatio + gear]) * p[kFinalDrive];
    return (gear == -1) ? static_cast<double>(p[kGearRatio]) * p[kFinalDrive] : 1.0;
}

double Stepper::GearEfficiency(int gear) const
{
    if (gear > 0)
        return p[kGearEfficiency + gear];
    return (gear == -1) ? p[kGearEfficiency] : 1.0;
}

double Stepper::EngineTorque(double rpm) const // 0x00524C70
{
    const double x = Clamp01(static_cast<float>(rpm / p[kEngineMaxRpm])) * 10.0;
    const int i = static_cast<int>(x);
    const int next = (i + 1 > 10) ? 10 : i + 1;
    return Lerp(p[kTorqueCurve + i], p[kTorqueCurve + next], x - i) * p[kEngineTorque];
}

double Stepper::DrivenRadius() const // 0x00525680
{
    double sum = 0.0;
    int n = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
        {
            sum += Axle(kRollRadiusFront, w);
            ++n;
        }
    return n ? sum / n : p[kRollRadiusRear];
}

double Stepper::PullAtSpeed(double speed, int gear) const // 0x00524D70
{
    const double ratio = GearRatio(gear);
    return EngineTorque(ratio * (speed * 60.0 / (DrivenRadius() * kPi2))) * GearEfficiency(gear) * ratio;
}

// 1 = engaged. Opens over `shiftOpen`, stays open for `shiftHold`, closes over `shiftClose` (0x00525580).
double Stepper::ShiftClutch() const
{
    const double t = s.shiftTimer;
    if (t < s.shiftOpen)
        return Clamp01(1.0 - t / s.shiftOpen);
    const double closing = static_cast<double>(s.shiftOpen) + s.shiftHold;
    if (t < closing)
        return 0.0;
    return s.shiftClose > 0.0f ? Clamp01((t - closing) / s.shiftClose) : 1.0;
}

int Stepper::ChooseGear() // 0x00525C50
{
    const int gear = s.gear;
    const V3 v = Load(s.velocity);
    int driven = 0, lost = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
        {
            ++driven;
            lost += LostGrip(w) ? 1 : 0;
        }
    const bool allSpinning = lost >= (driven > 2 ? 2 : driven);
    const bool holdGear = (gear == 1 && s.steerIdleTime < 5.0f && allSpinning && Dot(v, v) < 225.0) ||
                          GroundedCount() == 0;

    // While the front wheels slide the road speed decides, otherwise the engine speed does.
    double speed = 0.0;
    if (LostFrontWheels() < FrontWheels() || (gear < 2 && s.steerIdleTime >= 5.0f))
    {
        if (gear != 0)
            speed = s.engineRpm / GearRatio(gear) * DrivenRadius() * (kPi2 / 60.0);
    }
    else
    {
        speed = static_cast<double>(p[kSlipSpeedScale]) * s.speed;
    }
    speed = static_cast<float>(speed);

    const int gears = static_cast<int>(p[kGearCount]);
    const bool braking = Brake() > 0.01 && Throttle() < 0.01;
    const bool stoppedLongEnough = p[kReverseDelay] < s.slowTimer;

    if (gear >= 2)
    {
        if (p[kShiftGuardSame] < s.sinceDownshift && p[kShiftGuardOther] < s.sinceUpshift)
        {
            double best = PullAtSpeed(speed, gear);
            int bestGear = gear;
            for (int g = 1; g < gear; ++g)
            {
                const double pull = PullAtSpeed(speed, g) * s.shiftReluctance;
                if (pull > best)
                {
                    best = pull;
                    bestGear = g;
                }
            }
            if (bestGear != gear)
                return bestGear;
        }
        if (stoppedLongEnough && braking)
        {
            s.slowTimer = 0.0f;
            return 0;
        }
    }
    if (gear > 0)
    {
        if (gear < gears && !holdGear && BrakeClutch() > 0.5 && p[kShiftGuardSame] < s.sinceUpshift &&
            p[kShiftGuardOther] < s.sinceDownshift)
        {
            double best = PullAtSpeed(speed, gear);
            int bestGear = gear;
            for (int g = gear + 1; g <= gears; ++g)
            {
                const double pull = PullAtSpeed(speed, g) * s.shiftReluctance;
                if (pull > best)
                {
                    best = pull;
                    bestGear = g;
                }
            }
            if (bestGear != gear)
                return bestGear;
        }
        if (gear == 1 && stoppedLongEnough && braking)
        {
            s.slowTimer = 0.0f;
            return 0;
        }
    }
    if (gear == 0)
    {
        if (!in.raceEnding && stoppedLongEnough && BrakePedal() > 0.01 && DrivePedal() < 0.01)
        {
            s.slowTimer = 0.0f;
            return -1;
        }
        if (Throttle() > 0.01 && BrakeClutch() > 0.5)
            return 1;
    }
    return (gear == -1 && braking) ? 0 : gear;
}

void Stepper::UpdateGearbox(double dt) // 0x00526030
{
    s.sinceUpshift = static_cast<float>(s.sinceUpshift + dt);
    s.sinceDownshift = static_cast<float>(s.sinceDownshift + dt);
    s.shiftReluctance = static_cast<float>(Min(p[kShiftReluctanceRecovery] * dt + s.shiftReluctance, 0.99f));
    const V3 v = Load(s.velocity);
    s.slowTimer = (Dot(v, v) < 9.0) ? static_cast<float>(s.slowTimer + dt) : 0.0f;

    if (s.shiftTimer == 0.0f)
    {
        s.gearBeforeShift = s.gear;
        s.targetGear = ChooseGear();
        if (s.targetGear != s.gear)
        {
            s.shiftTimer = static_cast<float>(dt);
            s.shiftReluctance = 0.25f;
            s.steerIdleTime = 0.0f;
        }
        return;
    }

    const bool downshiftTimes = s.targetGear < s.gearBeforeShift || s.targetGear < 1 || Throttle() > 0.5;
    const float* times = &p[downshiftTimes ? kDownshiftTimes : kUpshiftTimes];
    s.shiftOpen = times[0];
    s.shiftHold = times[1];
    s.shiftClose = times[2];

    // Out of neutral there is nothing to open: engage straight away.
    if (s.gear == 0)
    {
        s.shiftTimer = static_cast<float>(Max(s.shiftTimer, static_cast<double>(s.shiftHold) + s.shiftOpen));
        s.gear = s.targetGear;
    }
    const double elapsed = s.shiftTimer + dt;
    s.shiftTimer = static_cast<float>(elapsed);
    if (elapsed > s.shiftOpen)
    {
        if (s.targetGear != s.gear)
        {
            if (s.gear < s.targetGear)
                s.sinceUpshift = 0.0f;
            else
                s.sinceDownshift = 0.0f;
            s.gear = s.targetGear;
        }
        if (elapsed > static_cast<double>(s.shiftClose) + s.shiftHold + s.shiftOpen)
            s.shiftTimer = 0.0f;
    }
}

void Stepper::UpdateThrottle(double dt) // 0x00525310
{
    double throttle = Throttle();
    if (throttle < 0.5)
        s.steerIdleTime = 0.0f;
    if (s.gear != 0)
    {
        const double clutch = ShiftClutch();
        if (clutch < 0.99f)
        {
            if (s.shiftTimer < s.shiftOpen)
                throttle = throttle * clutch * clutch;
            else if (s.shiftTimer <= static_cast<double>(s.shiftHold) + s.shiftOpen)
                throttle = 0.0;
            if (s.targetGear < s.gearBeforeShift)
                throttle = Max(throttle, p[kDownshiftBlip]);
        }
    }
    if (s.airTime > 0.5f)
        throttle *= Clamp01(1.0 - (s.airTime - 0.5));

    const double idle = Clamp01((static_cast<double>(p[kEngineIdleRpm]) - s.engineRpm) * p[kIdleGovernor] * 0.01);
    s.throttle = static_cast<float>(Clamp01((1.0 - s.standstillBrake) * idle + throttle));
    (void)dt;
}

void Stepper::UpdateAbs(int w, double dt) // 0x00520F40
{
    if (p[kHasAbs] <= 0.5f)
        return;
    float& release = s.wheels[w].brakeRelease;
    if (SlipRatio(w) <= 1.0)
        release = static_cast<float>(Min(p[kAbsRecover] * dt + release, 1.0));
    else
        release = static_cast<float>(Max(release - p[kAbsRelease] * dt, 0.0));
}

// Clutch friction falls off with the sideways component of the direction of travel.
double Stepper::ClutchLoss() const
{
    const double sideways = fabs(Normalised(RotateInverse(s.orientation, Load(s.velocity)), 1e-3).x);
    return Lerp(p[kClutchLossStraight], p[kClutchLossSideways], sideways);
}

void Stepper::DrivetrainAccel() // 0x005211E0
{
    s.engineAccel = 0.0f;
    for (int w = 0; w < s.wheelCount; ++w)
    {
        s.wheels[w].jointAccel = 0.0f;
        s.wheels[w].torqueAccel = 0.0f;
    }

    // Engine (0x00520560)
    const double ratio = GearRatio(s.gear);
    double drive = s.throttle;
    const int grounded = GroundedCount();
    if (grounded == s.wheelCount)
        drive *= Max(s.forward[1], 0.0) * p[kUphillTorque] + 1.0;
    if (!s.playerControlled)
        drive *= 1.25;
    const double engine = drive * EngineTorque(s.engineRpm) * GearEfficiency(s.gear) / p[kEngineInertia] -
                          (1.0 - s.throttle) * s.engineRpm * p[kEngineBraking];
    s.engineAccel = static_cast<float>(engine);
    if (s.gear != 0 && p[kRigidClutch] >= 0.5f)
        for (int w = 0; w < s.wheelCount; ++w)
            if (Driven(w))
                s.wheels[w].torqueAccel = static_cast<float>(
                    s.wheels[w].torqueAccel + Clutch() * p[kEngineReaction] * engine * ratio * 0.001f);

    // Clutch between engine and each driven wheel (0x00520B00)
    if (s.gear != 0)
    {
        const double clutch = Clutch();
        const double loss = ClutchLoss();
        for (int w = 0; w < s.wheelCount; ++w)
        {
            if (!Driven(w))
                continue;
            RetailWheelState& wheel = s.wheels[w];
            const double radius = Axle(kRollRadiusFront, w);
            const double slip = static_cast<float>(
                (wheel.jointSpeed * 60.0 / (radius * kPi2) - s.engineRpm / ratio) * 0.04f * clutch);
            s.engineAccel = static_cast<float>(
                s.engineAccel + p[kClutchStiffness] * slip / (p[kEngineInertia] * fabs(ratio)));
            const double pull = -(fabs(ratio) * (loss / Axle(kWheelInertiaFront, w)) * slip) * radius * (kPi2 / 60.0);
            wheel.jointAccel = static_cast<float>(wheel.jointAccel + pull);
            if (p[kRigidClutch] < 0.5f)
                wheel.torqueAccel = static_cast<float>(wheel.torqueAccel + pull);
        }
    }

    // Brakes and rolling drag (0x00520FD0)
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        const double inertia = Axle(kWheelInertiaFront, w);
        double brake = p[IsRear(w) ? kBrakeTorqueRear : kBrakeTorqueFront] / inertia;
        if (s.gear != 0)
            brake *= Brake();
        if (p[kHasAbs] > 0.5f)
            brake *= wheel.brakeRelease;
        if (IsRear(w))
            brake += Handbrake() * p[kHandbrakeTorque] / inertia;
        const double speed = wheel.jointSpeed;
        const double contact = Min(wheel.compression * 100.0, 1.0);
        const RetailWheelSurface& ground = surface[w];
        const double drag = (p[kRollingDrag] * (1.0 - ground.offRoad) + p[kRollingDrag + kOffRoad] * ground.offRoad) *
                            ground.drag * contact * speed;
        const double accel = -brake * Clamp(speed * 0.1f, -1.0, 1.0) - drag -
                             p[kBrakeDragCoast] * speed * fabs(speed) * contact;
        wheel.jointAccel = static_cast<float>(wheel.jointAccel + accel);
        wheel.torqueAccel = static_cast<float>(wheel.torqueAccel + accel);
    }

    // A gripping wheel rolls with the ground, a spinning one feels the tyre force (0x00520D40)
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        const V3 axis = Rotate(s.orientation, Load(wheel.rollAxis));
        if (SlipRatio(w) > 1.0 && Driven(w))
        {
            // The original forgets the second rear axle here
            const double reaction = p[kWheelReaction] / p[w == 1 || w == 3 ? kWheelInertiaRear : kWheelInertiaFront] *
                                    -(Dot(Load(wheel.frictionAccel), axis) * s.mass) *
                                    Min(wheel.compression * 100.0, 1.0) * 0.03f;
            wheel.jointAccel = static_cast<float>(
                (1.0 - 2.0 * Clamp01(WheelBrake(w) - 0.5)) * reaction + wheel.jointAccel);
        }
        else
        {
            wheel.jointAccel = 0.0f;
            wheel.jointSpeed = static_cast<float>(Dot(
                Load(s.velocity) + Cross(Load(s.angularVelocity), Rotate(s.orientation, Load(wheel.hub))), axis));
        }
    }
}

void Stepper::LimitDrivetrain() // 0x005212D0, 0x00520790
{
    s.engineRpm = static_cast<float>(Clamp(s.engineRpm, Max(500.0, p[kEngineIdleRpm]), p[kEngineMaxRpm]));
    for (int w = 0; w < s.wheelCount; ++w)
        s.wheels[w].jointSpeed = static_cast<float>(Clamp(s.wheels[w].jointSpeed, -kSpeedCap, kSpeedCap));

    // Closed rigid clutch: engine and driven wheels share one speed, weighted by inertia.
    if (s.gear == 0 || p[kRigidClutch] < 0.5f || Clutch() < 0.99f)
        return;
    double wheelRpm = 0.0, wheelInertia = 0.0;
    int n = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
        {
            wheelInertia += Axle(kWheelInertiaFront, w);
            wheelRpm += s.wheels[w].jointSpeed * 60.0 / (Axle(kRollRadiusFront, w) * kPi2);
            ++n;
        }
    if (n == 0)
        return;
    const double ratio = GearRatio(s.gear);
    wheelInertia *= p[kClutchStiffness];
    const double engineInertia = fabs(ratio) * p[kEngineInertia] * ClutchLoss() * 100.0;
    const double shared = static_cast<float>(
        (wheelInertia * (wheelRpm / n) + s.engineRpm / ratio * engineInertia) / (engineInertia + wheelInertia));
    s.engineRpm = static_cast<float>(shared * ratio);
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
            s.wheels[w].jointSpeed = static_cast<float>(Axle(kRollRadiusFront, w) * kPi2 * shared * (1.0 / 60.0));
}

// ---------------------------------------------------------------------------------------------------------
// Steering
// ---------------------------------------------------------------------------------------------------------

// Rate-limited, then smoothed approach of the squared stick position (0x0052E830).
void Stepper::UpdateSteerInput(double dt)
{
    const double stick = Steer();
    s.steerIdleTime = (fabs(stick) > 0.25) ? 0.0f : static_cast<float>(s.steerIdleTime + dt);

    const double target = stick * fabs(stick);
    const double smoothing = p[kSteerSmoothing] + 1.0;
    const auto approach = [&](float& value, int growRate, int returnRate, int oppositeRate)
    {
        double rate = p[growRate];
        if (value * target < 0.0)
            rate = p[oppositeRate];
        else if (fabs(target) < fabs(value))
            rate = p[returnRate];
        const double limited = static_cast<float>(value + Clamp(target - value, -rate * dt, rate * dt));
        value = static_cast<float>(Smooth(value, limited, smoothing, dt));
    };
    approach(s.steerYaw, kYawSteerRate, kYawSteerRateReturn, kYawSteerRateOpposite);
    approach(s.steerLinear, kSteerRate, kSteerRateReturn, kSteerRateOpposite);
    approach(s.steerYawAlt, kYawSteerAltRate, kYawSteerAltRateReturn, kYawSteerAltRateOpposite);
    approach(s.steerAlt, kSteerAltRate, kSteerAltRateReturn, kSteerAltRateOpposite);
}

void Stepper::UpdateSteering(double dt) // 0x00524710, 0x00526480
{
    const double visualSpeed = (s.airTime > 0.5f) ? 0.0 : s.speed;
    const double v = Max(visualSpeed, 0.01f);
    const double slowdown = static_cast<float>(1.0 / (sqrt(v) * v));

    double angle, rest;
    if (LostFrontWheels() >= FrontWheels())
    {
        angle = Min(p[kSteerGripAirborne] * slowdown, p[kSteerMaxAirborne]);
        rest = p[kSteerMaxAirborne] - angle;
    }
    else
    {
        const auto blend = [&](int coast, int brake, int throttle)
        {
            const double drive = Lerp(p[coast], p[throttle], Throttle());
            const double braked = Lerp(drive, p[brake], BrakePedal());
            return Lerp(braked, p[brake], Handbrake());
        };
        const double limit = blend(kSteerMaxCoast, kSteerMaxBrake, kSteerMaxThrottle);
        angle = Min(slowdown * blend(kSteerGripCoast, kSteerGripBrake, kSteerGripThrottle), limit);
        rest = limit - angle;
    }
    s.steerGripAngle = static_cast<float>(Smooth(s.steerGripAngle, static_cast<float>(angle), 1.1f, dt));
    const double alt = Min(rest, slowdown * p[kSteerAltGrip]) * s.steerAlt;

    const double steer = alt + s.steerGripAngle * Clamp(s.steerLinear, -1.0, 1.0);
    s.steerAngle = static_cast<float>(steer);
    const double visual = Lerp(p[kVisualSteerSlow], p[kVisualSteerFast], Clamp01(visualSpeed / p[kVisualSteerSpeed]));
    // The lean assist takes the angle back from the cosine, so its rounding matters: length and inverse are floats.
    const double side = static_cast<float>(-(alt + s.steerGripAngle * s.steerLinear) * visual);
    const double inverse = static_cast<float>(1.0 / static_cast<float>(sqrt(side * side + 1.0)));
    Store(s.bodySteerAxis, {side * inverse, 0.0, inverse});

    AimFrontWheels(Normalised({-steer, 0.0, 1.0}), &RetailWheelState::rollAxis);
    AimFrontWheels(Load(s.bodySteerAxis), &RetailWheelState::drawnAxis);
}

// Both front wheels turn about the point where the front axle normal meets the rear axle line (0x00526480).
void Stepper::AimFrontWheels(const V3& axis, float (RetailWheelState::*out)[3])
{
    if (s.wheelCount <= 2 || fabs(axis.x) < 0.001f)
    {
        Store(s.wheels[0].*out, axis);
        Store(s.wheels[2].*out, axis);
        return;
    }
    const V3 w0 = Load(s.wheels[0].hub), w1 = Load(s.wheels[1].hub);
    const V3 w2 = Load(s.wheels[2].hub), w3 = Load(s.wheels[3].hub);
    const double midX = (w0.x + w2.x) * 0.5, midZ = (w0.z + w2.z) * 0.5;
    const double reach = (midZ - (w1.z + w3.z) * 0.5) / axis.x;
    const double centreX = midX + reach * axis.z, centreZ = midZ - reach * axis.x;
    const double side = (axis.x > 0.0) ? -1.0 : 1.0;
    Store(s.wheels[0].*out, Normalised({-(w0.z - centreZ), 0.0, w0.x - centreX}) * side);
    Store(s.wheels[2].*out, Normalised({-(w2.z - centreZ), 0.0, w2.x - centreX}) * side);
}

// How hard the yaw assist pushes the axles sideways, from speed, pedals, surface and slope (0x00521F80).
void Stepper::UpdateYawAssist(double dt)
{
    const double counter = (s.speed > 0.001f && Steer() * s.angularVelocity[1] > 0.01f) ? 1.0 : 0.0;
    s.counterSteer = static_cast<float>(Smooth(s.counterSteer, counter, counter >= s.counterSteer ? 1.5 : 2.0, dt));

    double offRoad = 0.0;
    for (int w = 0; w < s.wheelCount; ++w)
        offRoad += surface[w].offRoad;
    offRoad /= s.wheelCount;
    const double throttle = Throttle(), brake = Brake(), hand = Handbrake();
    const double counterSteer = s.counterSteer;

    // Condition block: {normal, counter-steering} x {road x4, airborne, off-road x4}, stored as
    // road(4) off-road(4) airborne(1) at +0 and +9.
    const auto value = [&](int block, int condition)
    {
        const double normal = Lerp(p[block + condition], p[block + 4 + condition], offRoad);
        const double countered = Lerp(p[block + 9 + condition], p[block + 13 + condition], offRoad);
        return Lerp(normal, countered, counterSteer);
    };
    const double airBlend = (s.partialAirTime > 0.0f)
        ? Clamp01(s.partialAirTime / Max(p[kYawAirBlendTime], 0.5)) : 0.0;
    const auto condition = [&](int block)
    {
        double k = Lerp(value(block, kYawCoast), value(block, kYawThrottle), throttle);
        k = Lerp(k, value(block, kYawBrake), brake);
        k = Lerp(k, value(block, kYawHandbrake), hand);
        const double air = Lerp(p[block + 8], p[block + 17], counterSteer);
        return Lerp(k, air, airBlend);
    };

    const double fadeSpeed = Lerp(p[kYawFadeSpeed], p[kYawFadeSpeed + 3], offRoad);
    const double t = (fadeSpeed <= kTinyLoad) ? 1.0 : Clamp01(s.speed / fadeSpeed);
    const double grip = Lerp(condition(kYawGripSlow), condition(kYawGripFast), t * t);

    double rampSpeed = s.speed;
    if (p[kYawUsesWheelSpeed] > 0.5f)
        rampSpeed = Max(rampSpeed, s.drivenWheelSpeed);
    const double ramp = Clamp01(rampSpeed * Lerp(Lerp(p[kYawRampSpeed + 1], p[kYawRampSpeed], throttle),
                                                 Lerp(p[kYawRampSpeed + 4], p[kYawRampSpeed + 3], throttle), offRoad));

    // Without the handbrake or brake the assist only works while a front wheel slides or the vehicle hops.
    const bool frontSlides = FrontSliding(0) || (s.wheelCount > 2 && FrontSliding(2));
    const double steady = (frontSlides || s.partialAirTime > 0.0f) ? 1.0 : 0.0;
    int sliding = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        sliding += Sliding(w) ? 1 : 0;
    const double braked = (sliding >= FrontWheels() || s.partialAirTime > 0.0f) ? 1.0 : 0.0;

    double target = Lerp(steady, braked, Clamp01(brake + hand)) * Clamp01(s.up[1]) * ramp * grip * s.slopeGrip;
    if (target > 0.001f)
    {
        double scale = 0.0;
        for (int i = 0; i < kRetailSurfaceSlots; ++i)
        {
            double weight = 0.0;
            for (int w = 0; w < s.wheelCount; ++w)
                weight += surface[w].weights[i];
            scale += weight / s.wheelCount * p[kYawSurface + i];
        }
        target = scale * target / Max(static_cast<double>(p[kYawSpeedDivisor]) * s.speed, 1.0);
    }

    const double change = target - s.yawGrip;
    if (fabs(change) < kTinyLoad)
    {
        s.yawGrip = static_cast<float>(target);
    }
    else
    {
        double rate = p[kYawRateCoast] * (1.0 - throttle) + p[kYawRateThrottle] * throttle;
        rate = Lerp(rate, p[kYawRateBrake], brake);
        rate = Lerp(rate, p[kYawRateHandbrake], hand);
        s.yawGrip = static_cast<float>(SmoothFraction(rate, dt) * change + s.yawGrip);
    }

    const double steer = s.steerYawAlt * p[kYawSteerAltWeight] + p[kYawSteerWeight] * Clamp(s.steerYaw, -1.0, 1.0);
    double limit = 1.0;
    if (p[kCounterSteerRate] > 0.001f)
    {
        const double yawRate = Dot(Load(s.up), Load(s.angularVelocity));
        limit = Clamp01(steer <= 0.0 ? p[kCounterSteerRate] - yawRate : yawRate + p[kCounterSteerRate]);
    }
    s.yawCommand = static_cast<float>(steer * limit * s.yawGrip);
}

// ---------------------------------------------------------------------------------------------------------
// Pre-step (0x00526BD0)
// ---------------------------------------------------------------------------------------------------------
void Stepper::PreStep(double dt)
{
    const V3 velocity = Load(s.velocity);
    s.speed = static_cast<float>(Length(velocity));
    s.forwardSpeed = static_cast<float>(Dot(velocity, Load(s.forward)));

    double wheelSpeed = 0.0;
    int driven = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
        {
            if (fabs(s.wheels[w].jointSpeed) >= 0.05f)
                wheelSpeed += s.wheels[w].jointSpeed;
            ++driven;
        }
    s.drivenWheelSpeed = driven ? static_cast<float>(wheelSpeed / driven) : 0.0f;

    // Tyres let go on slopes steeper than the vehicle can hold.
    const double steepness = Clamp01(acos(Clamp01(s.smoothedGround[1])) / (p[kSlopeGripAngle] * kDegree));
    s.slopeGrip = static_cast<float>(Clamp01((1.0 - steepness) * 10.0) * 0.8f + 0.2f);

    s.standstillBrake = 0.0f;
    if (s.speed < p[kStandstillSpeed])
    {
        const double slow = static_cast<float>(1.0 - Clamp01(s.speed - (p[kStandstillSpeed] - 1.0)));
        s.standstillBrake = static_cast<float>((1.0 - Clamp01(s.lastDrivePedal * 4.0)) * slow);
    }

    UpdateSteerInput(dt);
    UpdateGearbox(dt);
    UpdateYawAssist(dt);
    UpdateSteering(dt);
    UpdateThrottle(dt);
    for (int w = 0; w < s.wheelCount; ++w)
        UpdateAbs(w, dt);
    UpdateBumps(dt);

    s.flooded = s.wheelCount > 0;
    for (int w = 0; w < s.wheelCount; ++w)
        s.flooded = s.flooded && s.waterDepth[w] >= p[kWaterDeepDepth];
}

// Random undulation of loose ground: each wheel rides a sine of random period and the body gets a small kick.
void Stepper::UpdateBumps(double dt)
{
    const double speedFade = Clamp01(s.speed * 0.1f);
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        const double contact = Clamp01(wheel.compression * 20.0);
        wheel.bumpTimer = static_cast<float>(wheel.bumpTimer + dt);
        for (int guard = 0; wheel.bumpTimer > wheel.bumpPeriod && guard < 8; ++guard)
        {
            wheel.bumpTimer -= wheel.bumpPeriod;
            wheel.bumpPeriod = static_cast<float>((Random01() + 1.0) * (1.0 / (s.speed + 1.0) + 0.1f));
        }
        const double wave = sin(static_cast<float>(wheel.bumpTimer / wheel.bumpPeriod * 6.28f));
        const double amplitude = surface[w].bumpAmplitude * contact * speedFade;
        wheel.bumpRough = static_cast<float>(p[kBumpHeight] * wave * 0.5 * (contact * surface[w].bumpHeight * speedFade));

        const V3 kick = Normalised(Cross(Rotate(s.orientation, Load(wheel.hub)), Load(s.up)), 1e-3);
        const double lift = (wave + 1.0) * 0.5;
        Accumulate(s.angularVelocity, kick * (lift * amplitude * p[kBumpKick]));
        wheel.bumpHeight = static_cast<float>(-((1.0 - lift) * p[kBumpDip] * amplitude));
    }
}

// ---------------------------------------------------------------------------------------------------------
// Contacts
// ---------------------------------------------------------------------------------------------------------

// The space the body can reach during this frame: much less than its sphere, pieces are often long and flat
void Stepper::FindExtent(double margin)
{
    V3 lo = {1e9, 1e9, 1e9}, hi = {-1e9, -1e9, -1e9};
    const auto grow = [&](const V3& at, const V3& reach)
    {
        lo = {Min(lo.x, at.x - reach.x), Min(lo.y, at.y - reach.y), Min(lo.z, at.z - reach.z)};
        hi = {Max(hi.x, at.x + reach.x), Max(hi.y, at.y + reach.y), Max(hi.z, at.z + reach.z)};
    };
    if (loose)
    {
        PrepareContacts();
        for (int b = 0; b < hullCount; ++b)
            grow(hull[b].centre, BoxReach(hull[b]));
        for (int b = 0; b < ballCount; ++b)
            grow(balls[b].centre, {balls[b].radius, balls[b].radius, balls[b].radius});
    }
    else
    {
        const Box body = BodyBox(geometry.hullCentre, geometry.hullHalfExtents);
        grow(body.centre, BoxReach(body));
        for (int w = 0; w < s.wheelCount; ++w)
        {
            const double r = s.wheels[w].radius > 0.0f ? s.wheels[w].radius : s.boundingRadius;
            grow(Load(s.position) + Rotate(s.orientation, Load(s.wheels[w].hub)), {r, r, r});
        }
    }
    Store(extentLow, lo - V3{margin, margin, margin});
    Store(extentHigh, hi + V3{margin, margin, margin});
}

bool Stepper::Near(const RetailTriangle& t) const
{
    for (int k = 0; k < 3; ++k)
        if ((t.a[k] < extentLow[k] && t.b[k] < extentLow[k] && t.c[k] < extentLow[k]) ||
            (t.a[k] > extentHigh[k] && t.b[k] > extentHigh[k] && t.c[k] > extentHigh[k]))
            return false;
    return true;
}

// The world geometry the vehicle can touch during this frame
void Stepper::GatherTriangles(double dt)
{
    frameTime = dt;
    if (dozes)
        return;
    firstTriangle = triangleStore.size();
    const float reach = static_cast<float>(s.boundingRadius + Length(Load(s.velocity)) * dt + 0.25);
    FindExtent((Length(Load(s.velocity)) + Length(Load(s.angularVelocity)) * s.boundingRadius) * dt + 0.25);
    if (world.triangles)
    {
        RetailTriangle raw[kRetailMaxGroundTriangles];
        const int n = world.triangles(world.user, s.position, reach, raw, kRetailMaxGroundTriangles);
        for (int i = 0; i < n; ++i)
            if (Near(raw[i]))
                AddTriangle(Load(raw[i].a), Load(raw[i].b), Load(raw[i].c), -1);
    }
    if (world.obstacles)
        obstacleCount = world.obstacles(world.user, s.position, reach, obstacles, kRetailMaxObstacles);
    for (int i = 0; i < obstacleCount; ++i)
        for (int k = 0; k < obstacles[i].faceCount; ++k)
        {
            const RetailTriangle& t = obstacles[i].faces[k];
            if (Near(t))
                AddTriangle(Load(t.a), Load(t.b), Load(t.c), i);
        }
}

void Stepper::AddTriangle(const V3& a, const V3& b, const V3& c, int obstacle)
{
    const V3 e0 = b - a, e1 = c - a, cross = Cross(e0, e1);
    const double area2 = Length(cross);
    if (area2 <= 1e-9)
        return;
    triangleStore.emplace_back();
    Triangle& t = triangleStore.back();
    t.a = a;
    t.b = b;
    t.c = c;
    t.e0 = e0;
    t.e1 = e1;
    t.e2 = c - b;
    t.cross = cross;
    t.area2 = area2;
    t.normal = cross * (1.0 / area2);
    t.low = {Min(Min(a.x, b.x), c.x), Min(Min(a.y, b.y), c.y), Min(Min(a.z, b.z), c.z)};
    t.high = {Max(Max(a.x, b.x), c.x), Max(Max(a.y, b.y), c.y), Max(Max(a.z, b.z), c.z)};
    t.obstacle = obstacle;
    t.hasInside = false;
    ++triangleCount;
}

V3 Stepper::OtherVelocity(const Contact& k) const
{
    if (k.other)
        return k.other->PointVelocity(k.point);
    return k.obstacle < 0 ? V3{0.0, 0.0, 0.0} : Load(obstacles[k.obstacle].velocity);
}

constexpr float kWakeSpeed = 0.5f; // m/s, Touch
constexpr double kSparkSlide = 10.0; // m/s, 0x00996494

// Keeps the hit that slides fastest, for the sound, and lets pieces fly off, at most once a second (0x0051E9E0)
void Stepper::NoteSlide(const Contact& k, const V3& motion, double massRatio)
{
    if (!s.playerControlled)
        return;
    if (k.wheel >= 0)
    {
        // Not for a tyre that has the ground below it
        const RetailWheelState& wheel = s.wheels[k.wheel];
        const V3 toHub = RotateInverse(s.orientation, Load(wheel.centre) - k.point);
        if (sqrt(toHub.x * toHub.x + toHub.z * toHub.z) < fabs(toHub.y) && wheel.slip[1] > -p[kWheelHitSlip])
            return;
    }
    const double approach = -Dot(motion, k.normal);
    const double slide = Length(motion + k.normal * approach) * massRatio;
    const V3 ground = Load(s.groundNormal);
    if (riddenAstride && Dot(Load(s.up), ground) > 0.3f && Dot(k.normal, ground) > 0.707f)
        return;
    const double speed = Length(motion);
    if (s.debrisWait < 0.0f && speed > 5.0)
    {
        s.debrisCount = static_cast<int>(Min(20.0, 0.5 * speed));
        s.debrisWait = 1.0f;
        Store(s.debrisPoint, k.point);
    }
    const double sparks = Length(motion + k.normal * approach);
    if (sparks >= kSparkSlide && sparks > s.sparkSlide)
    {
        s.sparkSlide = static_cast<float>(sparks);
        Store(s.sparkPoint, k.point);
        Store(s.sparkMotion, motion);
        ++s.sparkSerial;
    }
    if (slide <= s.hitSlide)
        return;
    s.hitSlide = static_cast<float>(slide);
    Store(s.hitVector, motion * (massRatio * approach));
}

// Damage and the report of a contact (0x0051F6C0). Both vehicles look at it with the motion and normal of the first,
// so the second rarely finds that something came towards it.
// False when the contact goes through something that is broken or breaks now (0x0051EDB0, 0x00531C00).
bool Stepper::Touch(const Contact& k, bool counts)
{
    const V3 motion = PointVelocity(k.point) - OtherVelocity(k);
    // What a loose body gathers for its sound (0x0070CE10, 0x00531C00): the speed at which a contact parts, with the
    // motion and normal of the first of the two. The bare ground is no object and does not count.
    if (k.obstacle >= 0 || k.other)
    {
        const float parting = static_cast<float>(Dot(motion + k.surfaceVelocity, k.normal));
        if (loose)
            s.hitSpeed = fmaxf(s.hitSpeed, parting);
        if (k.other && k.other->loose)
            k.other->s.hitSpeed = fmaxf(k.other->s.hitSpeed, parting);
    }
    if (s.frozen > 0.0f || (k.other && k.other->s.frozen > 0.0f)) // 0x0070CE10
    {
        const double speed = Length(motion + k.surfaceVelocity);
        if (s.frozen > 0.0f && speed > s.frozen)
            s.frozen = -1.0f;
        if (k.other && k.other->s.frozen > 0.0f && speed > k.other->s.frozen)
            k.other->s.frozen = -1.0f;
    }
    if (k.other && (dozes || k.other->dozes))
    {
        // `unrest` fades for seconds after a hit: with the saving one loose object wakes another only by the speed they meet at
        const bool saving = looseSaving && loose && k.other->loose;
        if (Length(motion) > (saving ? kWakeSpeed : 0.1f))
        {
            disturbed = disturbed || (dozes && (saving || k.other->InMotion()));
            k.other->disturbed = k.other->disturbed || (k.other->dozes && (saving || InMotion()));
        }
    }
    if (k.obstacle >= 0 && obstacles[k.obstacle].breaks)
    {
        const int id = obstacles[k.obstacle].id;
        const auto end = s.broken + s.brokenCount;
        if (std::find(s.broken, end, id) != end)
            return false;
        const double approach = -Dot(motion + k.surfaceVelocity, k.normal);
        // A loose object breaks something only while it moves away from it: the original has the sign wrong.
        if ((loose ? approach <= -5.0 : approach >= p[kBreakSpeed]) && s.brokenCount < kRetailMaxBreaks)
        {
            if (!loose && counts)
                NoteSlide(k, motion, 1.0);
            s.broken[s.brokenCount++] = id;
            return false;
        }
    }
    if (k.obstacle < 0 && !k.other && !counts)
        return true;
    if (k.other)
    {
        Report(k, motion, counts, k.other->s.mass, k.other->id);
        k.other->Report(k, motion, counts, s.mass, id);
    }
    else if (k.obstacle >= 0)
        Report(k, motion, counts, obstacles[k.obstacle].mass, obstacles[k.obstacle].id);
    else
        Report(k, motion, counts, 0.0, -1);
    return true;
}

void Stepper::Report(const Contact& k, const V3& motion, bool counts, double otherMass, int otherId)
{
    if (loose)
        return;
    if (counts)
    {
        const double massRatio = otherMass > 0.0 ? otherMass / (otherMass + s.mass) : 1.0; // 0x0051EE20
        NoteSlide(k, motion, massRatio);
        NoteHit(&s, p, k.point, k.normal, motion, massRatio);
    }
    if (otherId < 0 || (!counts && otherMass <= 0.0))
        return;
    const double approach = Max(-Dot(motion, k.normal), 0.0);
    int slot = 0;
    while (slot < s.touchCount && s.touches[slot].id != otherId)
        ++slot;
    if (slot == kRetailMaxTouches || (slot < s.touchCount && s.touches[slot].approach >= approach))
        return;
    s.touchCount = slot == s.touchCount ? slot + 1 : s.touchCount;
    RetailTouch& touch = s.touches[slot];
    touch.id = otherId;
    touch.approach = static_cast<float>(approach);
    Store(touch.point, k.point);
    Store(touch.normal, k.normal);
    Store(touch.motion, motion);
}

V3 ClosestPoint(const Triangle& t, const V3& p)
{
    const V3 ap = p - t.a, bp = p - t.b, cp = p - t.c;
    const double d1 = Dot(t.e0, ap), d2 = Dot(t.e1, ap);
    if (d1 <= 0.0 && d2 <= 0.0)
        return t.a;
    const double d3 = Dot(t.e0, bp), d4 = Dot(t.e1, bp);
    if (d3 >= 0.0 && d4 <= d3)
        return t.b;
    const double vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0 && d1 >= 0.0 && d3 <= 0.0)
        return t.a + t.e0 * (d1 / (d1 - d3));
    const double d5 = Dot(t.e0, cp), d6 = Dot(t.e1, cp);
    if (d6 >= 0.0 && d5 <= d6)
        return t.c;
    const double vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0 && d2 >= 0.0 && d6 <= 0.0)
        return t.a + t.e1 * (d2 / (d2 - d6));
    const double va = d3 * d6 - d5 * d4;
    if (va <= 0.0 && d4 - d3 >= 0.0 && d5 - d6 >= 0.0)
        return t.b + t.e2 * ((d4 - d3) / ((d4 - d3) + (d5 - d6)));
    const double k = 1.0 / (va + vb + vc);
    return t.a + t.e0 * (vb * k) + t.e1 * (vc * k);
}

// Turns the normal of a tilted contact towards the centre of mass at speed, so the vehicle deflects instead of digging
// in (0x0051F1E0)
void Stepper::BendNormal(Contact& k) const
{
    if (s.wrecked)
        return;
    const V3 normal = k.normal;
    V3 outward = RotateInverse(s.orientation, Load(s.position) - k.point);
    outward = Normalised(Rotate(s.orientation, {outward.x, outward.y * 0.25, outward.z * 0.1f}), 1e-6);
    const double level = fabs(Max(Dot(Load(s.up), normal), normal.y));
    const V3 bent = Normalised(outward * (1.0 - level) + normal, 1e-6);
    // The original fades only the horizontal part in with speed.
    const double fade = Clamp01((Length(Load(s.velocity)) - 5.0) * 0.1f);
    k.normal = Normalised({Lerp(normal.x, bent.x, fade), bent.y, Lerp(normal.z, bent.z, fade)}, 1e-6);
    k.depth = static_cast<float>(Max(Dot(normal, k.normal) * k.depth, 0.0));
}

// Tyre sphere against the ground (0x00723400, 0x00769560, 0x00722E60)
void Stepper::AddWheelContacts(int w)
{
    RetailWheelState& wheel = s.wheels[w];
    const RetailTyreMaterial& m = wheel.material;
    const V3 centre = Load(wheel.centre);
    WheelTriangles& near = nearWheel[w];
    if (near.count < 0 || fabs(centre.x - near.centre.x) > 1.0 || fabs(centre.y - near.centre.y) > 1.0 ||
        fabs(centre.z - near.centre.z) > 1.0)
    {
        const double reach = wheel.radius + 1.001;
        near.centre = centre;
        near.count = 0;
        for (int i = 0; i < triangleCount && near.count < static_cast<int>(std::size(near.index)); ++i)
            if (!Face(i).Clear(centre, {reach, reach, reach}))
                near.index[near.count++] = static_cast<uint16_t>(i);
    }
    for (int i = 0; i < near.count && contactCount < kRetailMaxContacts; ++i)
    {
        const Triangle& t = Face(near.index[i]);
        if (fabs(Dot(t.normal, centre - t.a)) >= wheel.radius ||
            t.Clear(centre, {wheel.radius, wheel.radius, wheel.radius}))
            continue;
        const V3 offset = centre - ClosestPoint(t, centre);
        const double distance = Length(offset);
        if (distance >= wheel.radius || distance <= 0.0)
            continue;
        const V3 sphereNormal = offset * (1.0 / distance);
        const double depth = wheel.radius - distance;
        const bool flat = depth > m.travel || Dot(t.normal, sphereNormal) > 0.3f;
        AddWheelContact(w, sphereNormal, flat ? t.normal : sphereNormal, depth, t.obstacle, nullptr);
    }
}

constexpr double kWaterGive = 0.2;     // A tyre sinks that far before the water carries it (0x009DBFA8)
constexpr double kWaterMaxSink = 1.5;  // 0x00995EE4

// The water carries the tyres of a vehicle with parameter 631 (0x0052DEF0, 0x00723400, 0x0074EE80 with 4)
void Stepper::AddWaterContact(int w)
{
    const RetailWheelState& wheel = s.wheels[w];
    float ground = 0.0f;
    const double deep = world.water(world.user, wheel.centre, &ground) - kWaterGive;
    const double sunk = wheel.radius - (wheel.centre[1] - (ground + deep));
    if (deep > 1e-6 && sunk > 1e-3)
        AddWheelContact(w, {0.0, 1.0, 0.0}, {0.0, 1.0, 0.0}, Min(sunk, kWaterMaxSink), -1, nullptr);
}

// `toCentre`: from the contact to the hub (0x00722E60)
void Stepper::AddWheelContact(int w, const V3& toCentre, const V3& faceNormal, double depth, int obstacle, Stepper* other,
                              const Stepper* boxOwner)
{
    if (contactCount >= kRetailMaxContacts)
        return;
    RetailWheelState& wheel = s.wheels[w];
    const RetailTyreMaterial& m = wheel.material;
    const V3 centre = Load(wheel.centre);
    // The original takes these two directions from the first vehicle of a pair, whoever owns the wheel (0x00724950).
    const RetailVehicleDynamics& frame = boxOwner ? boxOwner->s : s;
    // Contacts lie half their depth deep (0x0071A9E0), so a hub far inside a box has them on its other side.
    const V3 toHub = depth > 2.0 * wheel.radius && (obstacle >= 0 || other) ? toCentre * -1.0 : toCentre;
    const double lift = depth * Dot(toHub, Load(frame.groundNormal));
    Contact& k = contacts[contactCount++];
    k.Reset();
    k.wheel = w;
    k.obstacle = obstacle;
    k.other = other;
    // The tread runs along the contact plane rather than along the rolling axis.
    k.surfaceVelocity = Cross(toHub, Cross(Load(wheel.treadVelocity), Load(frame.up)));
    k.point = centre - faceNormal * (wheel.radius - depth);
    k.normal = Rotate(m.normalTilt, faceNormal);
    k.depth = Max(depth + m.heightOffset, 0.0);
    const bool bent = k.depth > m.travel;
    if (bent && !other && (obstacle < 0 || obstacles[obstacle].mass <= 0.0f))
        BendNormal(k);
    wheel.compression = static_cast<float>(Max(wheel.compression, Clamp(m.heightOffset + lift, 0.0, m.travel)));
    if (k.depth > 0.0 && !Touch(k, bent && k.depth >= m.travel))
        --contactCount;
}

// Sphere against box; `normal` points from the box to the sphere (0x0071A9E0)
bool SphereMeetsBox(const V3& centre, double radius, const Box& box, Overlap* out)
{
    const V3 d = centre - box.centre;
    const double at[3] = {Dot(d, box.axis[0]), Dot(d, box.axis[1]), Dot(d, box.axis[2])};
    double away[3], square = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        away[i] = at[i] - Clamp(at[i], -box.half[i], box.half[i]);
        square += away[i] * away[i];
    }
    if (square > radius * radius)
        return false;
    if (square > 1e-4)
    {
        const double distance = sqrt(square);
        out->depth = radius - distance;
        out->normal = (box.axis[0] * away[0] + box.axis[1] * away[1] + box.axis[2] * away[2]) * (1.0 / distance);
        return true;
    }
    int nearest = 0;
    for (int i = 1; i < 3; ++i)
        if (box.half[i] - fabs(at[i]) < box.half[nearest] - fabs(at[nearest]))
            nearest = i;
    out->depth = box.half[nearest] - fabs(at[nearest]) + radius;
    out->normal = box.axis[nearest] * (at[nearest] > 0.0 ? 1.0 : at[nearest] < 0.0 ? -1.0 : 0.0);
    return true;
}

// The part of a quadrilateral inside the rectangle +-half, all in the plane (0x00760A90). Up to 8 points.
int ClipToRectangle(const double (&half)[2], const double (&quad)[4][2], double (&out)[8][2])
{
    double other[8][2];
    memcpy(out, quad, sizeof(quad));
    double(*from)[2] = out, (*to)[2] = other;
    int count = 4;
    for (int axis = 0; axis < 2; ++axis)
        for (double sign = -1.0; sign <= 1.0; sign += 2.0)
        {
            int n = 0;
            const auto inside = [&](const double* q) { return sign * q[axis] < half[axis]; };
            for (int i = 0; i < count && n < 8; ++i)
            {
                const double* q = from[i];
                const double* next = from[i + 1 < count ? i + 1 : 0];
                if (inside(q))
                {
                    to[n][0] = q[0];
                    to[n++][1] = q[1];
                }
                if (n < 8 && inside(q) != inside(next))
                {
                    const double edge = sign * half[axis];
                    to[n][1 - axis] = q[1 - axis] + (next[1 - axis] - q[1 - axis]) / (next[axis] - q[axis]) * (edge - q[axis]);
                    to[n++][axis] = edge;
                }
            }
            std::swap(from, to);
            count = n;
            if (count == 8)
                axis = 2;
            if (count == 8)
                break;
        }
    if (from != out)
        memcpy(out, from, sizeof(out));
    return count;
}

// Box against box (0x00763890). `normal` points from a to b; every point has its own depth and lies half of it deep.
int BoxMeetsBox(const Box& a, const Box& b, V3* normal, V3 (&points)[8], double (&depths)[8])
{
    const V3 d = b.centre - a.centre;
    double r[3][3], q[3][3], onA[3], onB[3];
    for (int i = 0; i < 3; ++i)
    {
        onA[i] = Dot(d, a.axis[i]);
        onB[i] = Dot(d, b.axis[i]);
        for (int j = 0; j < 3; ++j)
        {
            r[i][j] = Dot(a.axis[i], b.axis[j]);
            q[i][j] = fabs(r[i][j]);
        }
    }
    constexpr double kTouching = 0.0010000000474974513;
    double best = -1e14;
    int code = -1; // 0..2 = face of a, 3..5 = face of b, 6.. = 3 * axis of a + axis of b
    bool flip = false;
    V3 n = {0, 0, 0};
    for (int i = 0; i < 6; ++i)
    {
        const bool ofA = i < 3;
        const int k = i % 3;
        const double at = ofA ? onA[k] : onB[k];
        const double gap = ofA ? fabs(at) - (a.half[k] + b.half[0] * q[k][0] + b.half[1] * q[k][1] + b.half[2] * q[k][2])
                               : fabs(at) - (b.half[k] + a.half[0] * q[0][k] + a.half[1] * q[1][k] + a.half[2] * q[2][k]);
        if (gap > kTouching)
            return 0;
        if (gap > best)
        {
            best = gap;
            code = i;
            flip = at < 0.0;
            n = ofA ? a.axis[k] : b.axis[k];
        }
    }
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
        {
            const int i1 = (i + 1) % 3, i2 = (i + 2) % 3, j1 = (j + 1) % 3, j2 = (j + 2) % 3;
            const double at = onA[i2] * r[i1][j] - onA[i1] * r[i2][j];
            double gap = fabs(at) - (a.half[i1] * q[i2][j] + a.half[i2] * q[i1][j] + b.half[j1] * q[i][j2] + b.half[j2] * q[i][j1]);
            if (gap > kTouching)
                return 0;
            const double length = sqrt(r[i1][j] * r[i1][j] + r[i2][j] * r[i2][j]);
            if (length <= 0.0)
                continue;
            gap /= length;
            if (gap * 1.05f <= best)
                continue;
            best = gap;
            code = 6 + 3 * i + j;
            flip = at < 0.0;
            n = a.axis[i1] * (-r[i2][j] / length) + a.axis[i2] * (r[i1][j] / length);
        }
    n = Rounded(flip ? n * -1.0 : n);
    *normal = n;

    if (code >= 6) // Edge against edge
    {
        V3 pa = a.centre, pb = b.centre;
        for (int k = 0; k < 3; ++k)
        {
            pa = pa + a.axis[k] * (Dot(n, a.axis[k]) > 0.0 ? a.half[k] : -a.half[k]);
            pb = pb + b.axis[k] * (Dot(n, b.axis[k]) > 0.0 ? -b.half[k] : b.half[k]);
        }
        const V3 ua = a.axis[(code - 6) / 3], ub = b.axis[(code - 6) % 3], between = pb - pa;
        const double c = Dot(ua, ub), q1 = Dot(ua, between), q2 = -Dot(ub, between), sine2 = 1.0 - c * c;
        const double alongA = sine2 <= 1e-4 ? 0.0 : (q1 + c * q2) / sine2;
        const double alongB = sine2 <= 1e-4 ? 0.0 : (c * q1 + q2) / sine2;
        depths[0] = -best;
        points[0] = (pa + ua * alongA + pb + ub * alongB) * 0.5 + n * (0.5 * depths[0]);
        return 1;
    }

    // Clip the facing side of the other box against the reference face
    const Box& ref = code < 3 ? a : b;
    const Box& inc = code < 3 ? b : a;
    const V3 out = code < 3 ? n : n * -1.0;
    double facing[3];
    for (int k = 0; k < 3; ++k)
        facing[k] = Dot(out, inc.axis[k]);
    const double x = fabs(facing[0]), y = fabs(facing[1]), z = fabs(facing[2]);
    const int side = (y <= x) ? (z < x ? 0 : 2) : (z < y ? 1 : 2);
    const int s1 = side == 0 ? 1 : 0, s2 = side == 2 ? 1 : 2;
    const V3 centre = inc.centre - ref.centre + inc.axis[side] * (facing[side] < 0.0 ? inc.half[side] : -inc.half[side]);
    const int face = code % 3, c1 = face == 0 ? 1 : 0, c2 = face == 2 ? 1 : 2;
    const double at[2] = {Dot(centre, ref.axis[c1]), Dot(centre, ref.axis[c2])};
    const double m11 = Dot(ref.axis[c1], inc.axis[s1]), m12 = Dot(ref.axis[c1], inc.axis[s2]);
    const double m21 = Dot(ref.axis[c2], inc.axis[s1]), m22 = Dot(ref.axis[c2], inc.axis[s2]);
    const double u[2] = {m11 * inc.half[s1], m21 * inc.half[s1]}, v[2] = {m12 * inc.half[s2], m22 * inc.half[s2]};
    const double quad[4][2] = {{at[0] - u[0] - v[0], at[1] - u[1] - v[1]}, {at[0] - u[0] + v[0], at[1] - u[1] + v[1]},
                               {at[0] + u[0] + v[0], at[1] + u[1] + v[1]}, {at[0] + u[0] - v[0], at[1] + u[1] - v[1]}};
    double clipped[8][2];
    const int count = ClipToRectangle({ref.half[c1], ref.half[c2]}, quad, clipped);
    const double scale = 1.0 / (m11 * m22 - m12 * m21);
    int kept = 0;
    for (int i = 0; i < count; ++i)
    {
        const double du = clipped[i][0] - at[0], dv = clipped[i][1] - at[1];
        const V3 point = centre + inc.axis[s1] * ((m22 * du - m12 * dv) * scale) + inc.axis[s2] * ((m11 * dv - m21 * du) * scale);
        const double depth = ref.half[face] - Dot(out, point);
        if (depth < 0.0)
            continue;
        depths[kept] = depth;
        points[kept++] = ref.centre + point + n * (0.5 * depth);
    }
    return kept;
}

Box ObstacleBox(const RetailObstacle& o)
{
    return {Load(o.centre), {Load(o.axis[0]), Load(o.axis[1]), Load(o.axis[2])}, {o.half[0], o.half[1], o.half[2]}};
}

constexpr double kSeparated = -9.999999439624929e-11;

// Overlap of the box and the triangle's projection [low, high] on a unit box axis (0x00765800)
bool TestFaceAxis(const V3& axis, double p0, double p1, double p2, double half, int feature, Separation* best)
{
    const double below = half - Min(Min(p0, p1), p2);
    const double above = half + Max(Max(p0, p1), p2);
    if (above * below < kSeparated)
        return false;
    const bool front = below <= above;
    const double depth = front ? below : above;
    if (depth < best->depth)
        *best = {depth, front ? axis : axis * -1.0, feature};
    return true;
}

// The same for the cross product of a box axis and a triangle edge, which has to win by a margin (0x00765920)
bool TestEdgeAxis(const V3& axis, double p0, double p1, double half, int feature, Separation* best)
{
    const double below = half - Min(p0, p1);
    const double above = half + Max(p0, p1);
    if (above * below < kSeparated)
        return false;
    const bool front = below <= above;
    const double shallow = front ? below : above, square = Dot(axis, axis);
    // Saves the root when the axis is far from winning
    if (shallow > 0.0 && shallow * shallow * 2.2499 > best->depth * best->depth * square)
        return true;
    const double length = sqrt(square);
    if (length <= 9.999999747378752e-06)
        return true;
    const double depth = shallow / length;
    if (depth * 1.5 < best->depth)
        *best = {depth, Rounded(Rounded(axis) * ((front ? 1.0 : -1.0) / length)), feature};
    return true;
}

// Separating-axis test of the box against one triangle (0x00765BC0). The ground is one-sided: a box that lies
// completely below a triangle still collides with it.
bool FindSeparation(const Box& box, const Triangle& t, Separation* best)
{
    const V3 d = t.a - box.centre;
    double n[3], e0[3], e1[3], e2[3], at[3], reach = 0.0;
    for (int i = 0; i < 3; ++i)
    {
        n[i] = Dot(t.cross, box.axis[i]);
        reach += fabs(n[i]) * box.half[i];
    }
    const double overlap = reach + Dot(t.cross, d);
    if (overlap < 0.0)
        return false;
    for (int i = 0; i < 3; ++i)
    {
        e0[i] = Dot(t.e0, box.axis[i]);
        e1[i] = Dot(t.e1, box.axis[i]);
        e2[i] = Dot(t.e2, box.axis[i]);
        at[i] = Dot(d, box.axis[i]);
    }
    *best = {overlap / t.area2, t.normal * -1.0, 1};

    for (int i = 0; i < 3; ++i)
        if (!TestFaceAxis(box.axis[i], at[i], at[i] + e0[i], at[i] + e1[i], box.half[i], 2 + i, best))
            return false;

    for (int i = 0; i < 3; ++i)
    {
        const int j = (i == 0) ? 1 : 0, k = (i == 2) ? 1 : 2;
        const V3 edges[3] = {t.e0, t.e1, t.e2};
        const double* along[3] = {e0, e1, e2};
        for (int e = 0; e < 3; ++e)
        {
            const V3 axis = Cross(box.axis[i], edges[e]);
            const double p0 = Dot(axis, d);
            const double half = fabs(along[e][k]) * box.half[j] + fabs(along[e][j]) * box.half[k];
            if (!TestEdgeAxis(axis, p0, (e == 0) ? p0 + n[i] : p0 - n[i], half, 5 + 3 * i + e, best))
                return false;
        }
    }
    return true;
}

constexpr int kMaxClipPoints = 16;

// Keeps the part of a polygon where dot(normal, v) + offset >= 0 (0x00765A50)
int ClipPolygon(const V3* in, int count, const V3& normal, double offset, V3* out)
{
    int n = 0;
    const V3* a = &in[count - 1];
    double da = Dot(*a, normal) + offset;
    for (int i = 0; i < count && n < kMaxClipPoints - 1; ++i)
    {
        const V3* const b = &in[i];
        const double db = Dot(*b, normal) + offset;
        if (da >= 0.0)
            out[n++] = *a;
        if (da * db < 0.0)
            out[n++] = *a + (*b - *a) * (da / (da - db));
        a = b;
        da = db;
    }
    return n;
}

// Contact points for the winning axis (0x007667E0). Returns their number; every point has its own depth.
int BuildManifold(const Box& box, const Triangle& t, const Separation& best, V3* points, double* depths)
{
    if (best.feature > 4) // Edge against edge
    {
        const int i = (best.feature - 5) / 3, e = (best.feature - 5) % 3;
        V3 corner = box.centre;
        for (int k = 0; k < 3; ++k)
            corner = corner + box.axis[k] * (Dot(best.normal, box.axis[k]) > 0.0 ? box.half[k] : -box.half[k]);
        const V3 start = (e == 2) ? t.c : t.a;
        const V3 edge = (e == 0) ? t.e0 : (e == 1) ? t.e1 : t.e2;
        const double length = Length(edge);
        const V3 direction = edge * (1.0 / length);
        const V3 w = start - corner;
        const double c = Dot(box.axis[i], direction);
        const double alongBox = Dot(box.axis[i], w), alongEdge = -Dot(direction, w);
        const double sine2 = 1.0 - c * c;
        double boxAt = 0.0, edgeAt = 0.0;
        if (sine2 > 0.0)
        {
            boxAt = (alongEdge * c + alongBox) / sine2;
            edgeAt = (alongEdge + alongBox * c) / sine2;
        }
        if (fabs(boxAt) > box.half[i] || edgeAt < 0.0 || edgeAt > length)
            return 0;
        points[0] = (start + direction * edgeAt + corner + box.axis[i] * boxAt) * 0.5;
        depths[0] = best.depth;
        return 1;
    }

    V3 a[kMaxClipPoints], b[kMaxClipPoints];
    if (best.feature == 1) // Box face against the triangle: clip the face, relative to t.a
    {
        double facing[3];
        for (int k = 0; k < 3; ++k)
            facing[k] = Dot(best.normal, box.axis[k]);
        const double x = fabs(facing[0]), y = fabs(facing[1]), z = fabs(facing[2]);
        const int i = (y <= x) ? (z < x ? 0 : 2) : (z < y ? 1 : 2);
        const int j = (i == 0) ? 1 : 0, k = (i == 2) ? 1 : 2;
        const V3 centre = box.centre - t.a + box.axis[i] * (facing[i] < 0.0 ? -box.half[i] : box.half[i]);
        const V3 u = box.axis[j] * box.half[j], v = box.axis[k] * box.half[k];
        // The corners are listed crosswise, as in the original.
        a[0] = centre + (u - v);
        a[1] = centre - (u - v);
        a[2] = centre - (u + v);
        a[3] = centre + (u + v);
        if (!t.hasInside)
        {
            t.hasInside = true;
            t.inside[0] = Normalised(Cross(t.normal, t.e0));
            t.inside[1] = Normalised(Cross(t.e1, t.normal));
            t.inside[2] = Normalised(Cross(t.normal, t.e2));
        }
        int n = ClipPolygon(a, 4, t.normal * -1.0, 0.0, b);
        n = n ? ClipPolygon(b, n, t.inside[0], 0.0, a) : 0;
        n = n ? ClipPolygon(a, n, t.inside[2], -Dot(t.inside[2], t.e0), b) : 0;
        n = n ? ClipPolygon(b, n, t.inside[1], 0.0, a) : 0;
        for (int m = 0; m < n; ++m)
        {
            points[m] = t.a + a[m];
            depths[m] = Max(Dot(a[m], best.normal), 0.0);
        }
        return n;
    }

    // Triangle against a box face: clip the triangle, relative to the box centre
    const int i = best.feature - 2, j = (i == 0) ? 1 : 0, k = (i == 2) ? 1 : 2;
    a[0] = t.a - box.centre;
    a[1] = t.b - box.centre;
    a[2] = t.c - box.centre;
    int n = ClipPolygon(a, 3, best.normal * -1.0, box.half[i], b);
    n = n ? ClipPolygon(b, n, box.axis[j], box.half[j], a) : 0;
    n = n ? ClipPolygon(a, n, box.axis[j] * -1.0, box.half[j], b) : 0;
    n = n ? ClipPolygon(b, n, box.axis[k], box.half[k], a) : 0;
    n = n ? ClipPolygon(a, n, box.axis[k] * -1.0, box.half[k], b) : 0;
    for (int m = 0; m < n; ++m)
    {
        points[m] = box.centre + b[m];
        depths[m] = -Min(Dot(best.normal, b[m]) - box.half[i], 0.0);
    }
    return n;
}

// Chassis box against the world (0x00724120)
void Stepper::AddHullContacts()
{
    for (int b = 0; b < hullCount; ++b)
        AddTrunkContact(hull[b]);
    for (int i = 0; i < obstacleCount; ++i)
        if (obstacles[i].shape == RetailShape::kBox && obstacles[i].mass <= 0.0f)
            for (int b = 0; b < hullCount; ++b)
                AddHullBoxContacts(ObstacleBox(obstacles[i]), hull[b], i, nullptr);

    const V3 centreOfMass = Load(s.position);
    V3 reach[RetailLooseShape::kMaxBoxes];
    for (int b = 0; b < hullCount; ++b)
        reach[b] = BoxReach(hull[b]);
    work.faceTests += hullCount > 0 ? static_cast<uint32_t>(triangleCount) : 0u;
    for (int i = 0; i < triangleCount && hullCount > 0; ++i)
    {
        const Triangle& t = Face(i);
        int first = 0;
        while (first < hullCount && t.Clear(hull[first].centre, reach[first]))
            ++first;
        if (first == hullCount ||
            fabs(Dot(t.normal, centreOfMass - t.a)) >= s.boundingRadius ||
            Length(centreOfMass - ClosestPoint(t, centreOfMass)) > s.boundingRadius)
            continue;
        for (int b = first; b < hullCount; ++b)
        {
            Separation best;
            if (b != first && t.Clear(hull[b].centre, reach[b]))
                continue;
            ++work.separations;
            if (!FindSeparation(hull[b], t, &best))
                continue;
            V3 points[kMaxClipPoints];
            double depths[kMaxClipPoints];
            const int n = BuildManifold(hull[b], t, best, points, depths);
            for (int k = 0; k < n; ++k)
                AddHullContact(points[k], t.normal, depths[k], t.obstacle);
        }
    }

    for (int i = 0; i < obstacleCount; ++i)
        for (int b = 0; b < hullCount && obstacles[i].shape == RetailShape::kSphere; ++b)
        {
            Overlap o;
            const V3 centre = Load(obstacles[i].centre);
            const double radius = obstacles[i].half[0];
            if (SphereMeetsBox(centre, radius, hull[b], &o))
                AddHullContact(centre - o.normal * (radius - 0.5 * o.depth), o.normal * -1.0, o.depth, i);
        }
}

// `centre` lies in the first of two spheres. The point is on the far side of it: the original adds where it should
// subtract (0x0071B1B0).
bool SphereMeetsSphere(const V3& centre, double radius, const V3& other, double otherRadius, Overlap* out, V3* point)
{
    const V3 apart = centre - other;
    const double square = Dot(apart, apart), reach = radius + otherRadius;
    if (square >= reach * reach || square <= 1e-6f)
        return false;
    const double distance = sqrt(square);
    out->normal = apart * (1.0 / distance);
    out->depth = reach - distance;
    *point = centre + out->normal * (radius - 0.5 * out->depth);
    return true;
}

// Spheres of a loose object against the world (0x00723B80)
void Stepper::AddBallContacts()
{
    Overlap o;
    for (int b = 0; b < ballCount; ++b)
        for (int i = 0; i < obstacleCount; ++i)
            if (obstacles[i].shape == RetailShape::kBox && obstacles[i].mass <= 0.0f &&
                SphereMeetsBox(balls[b].centre, balls[b].radius, ObstacleBox(obstacles[i]), &o))
                AddHullContact(balls[b].centre - o.normal * (balls[b].radius - 0.5 * o.depth), o.normal, o.depth, i);
    for (int i = 0; i < obstacleCount; ++i)
        for (int b = 0; b < ballCount && obstacles[i].shape == RetailShape::kSphere; ++b)
        {
            V3 point;
            if (SphereMeetsSphere(balls[b].centre, balls[b].radius, Load(obstacles[i].centre), obstacles[i].half[0], &o, &point))
                AddHullContact(point, o.normal, o.depth, i);
        }
    work.faceTests += static_cast<uint32_t>(triangleCount * ballCount);
    for (int i = 0; i < triangleCount && ballCount > 0; ++i)
        for (int b = 0; b < ballCount; ++b)
        {
            const Triangle& t = Face(i);
            const V3& centre = balls[b].centre;
            const double radius = balls[b].radius;
            if (fabs(Dot(t.normal, centre - t.a)) >= radius || t.Clear(centre, {radius, radius, radius}))
                continue;
            const V3 offset = centre - ClosestPoint(t, centre);
            const double distance = Length(offset);
            if (distance < radius && distance > 0.0)
                AddHullContact(centre - offset * (radius / distance), t.normal, radius - distance, t.obstacle);
        }
}

// The nearest tree and the nearest bush push the hull sideways (0x0074EAD0). Wheels pass through trunks.
void Stepper::AddTrunkContact(const Box& hull)
{
    const double radius = sqrt(hull.half[0] * hull.half[0] + hull.half[1] * hull.half[1] + hull.half[2] * hull.half[2]);
    V3 push = {0, 0, 0};
    int hit = -1;
    for (const RetailShape shape : {RetailShape::kTree, RetailShape::kBush})
    {
        int nearest = -1;
        double distance = radius + 2.0;
        for (int i = 0; i < obstacleCount; ++i)
        {
            const RetailObstacle& o = obstacles[i];
            if (o.shape != shape)
                continue;
            const double top = o.centre[1] + (shape == RetailShape::kTree ? 5.0 : 10.0);
            const double d = Length(hull.centre - V3{o.centre[0], Min(hull.centre.y, top), o.centre[2]});
            if (d < distance)
            {
                distance = d;
                nearest = i;
            }
        }
        if (nearest < 0 || distance >= radius + obstacles[nearest].half[0])
            continue;
        const RetailObstacle& o = obstacles[nearest];
        Overlap overlap;
        if (!SphereMeetsBox({o.centre[0], hull.centre.y, o.centre[2]}, o.half[0], hull, &overlap))
            continue;
        push = push - V3{overlap.normal.x, 0.0, overlap.normal.z} * overlap.depth;
        hit = nearest;
    }
    const double depth = Length(push);
    if (hit < 0 || depth <= 0.0010000000474974513)
        return;
    const V3 normal = push * (1.0 / depth);
    AddHullContact(hull.centre - normal * radius, normal, depth, hit);
}

void Stepper::AddHullBoxContacts(const Box& box, const Box& own, int obstacle, Stepper* other)
{
    V3 normal, points[8];
    double depths[8];
    const int n = BoxMeetsBox(box, own, &normal, points, depths);
    for (int k = 0; k < n; ++k)
        AddHullContact(points[k], normal, depths[k], obstacle, other);
}

void Stepper::AddHullContact(const V3& point, const V3& normal, double depth, int obstacle, Stepper* other)
{
    if (contactCount >= kRetailMaxContacts || depth < kTinyLoad)
        return;
    Contact& k = contacts[contactCount++];
    k.Reset();
    k.wheel = -1;
    k.point = point;
    k.obstacle = obstacle;
    k.other = other;
    k.normal = normal;
    k.depth = depth;
    if (loose || (other && other->loose))
    {
        // Loose objects have a friction of 1 and do not bounce. A vehicle slides off them and decides how it bounces.
        const Stepper* vehicle = !loose ? this : (other && !other->loose) ? other : nullptr;
        k.friction = vehicle ? 0.0 : 1.0;
        k.restitution = vehicle ? (1.0 - fabs(Dot(k.normal, Load(vehicle->s.up)))) * vehicle->p[vehicle->s.playerControlled ? kPlayerRestitution : kVehicleRestitution] : 0.0;
        k.push = vehicle ? 0.5 : 1.0;
        if (!Touch(k, true))
            --contactCount;
        return;
    }
    if (other || (obstacle >= 0 && obstacles[obstacle].mass > 0.0f))
    {
        // Vehicles slide off each other, and the second one decides how they bounce (0x0051F1E0, 0x0051F6C0).
        const Stepper& last = other ? *other : *this;
        Touch(k, true);
        k.restitution = (1.0 - fabs(Dot(k.normal, Load(last.s.up)))) * last.p[other && other->s.playerControlled ? kPlayerRestitution : kVehicleRestitution];
        k.friction = 0.0;
        return;
    }
    BendNormal(k);
    if (!Touch(k, true))
    {
        --contactCount;
        return;
    }
    const bool trunk = obstacle >= 0 && obstacles[obstacle].shape >= RetailShape::kTree;
    k.restitution = trunk ? p[kBodyRestitution] : (1.0 - fabs(Dot(k.normal, Load(s.up)))) * p[kBodyRestitutionSide];
    k.friction = s.hullFriction;
}

void Stepper::PrepareContacts()
{
    contactCount = 0;
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        Store(wheel.centre, Load(s.position) + Rotate(s.orientation, Load(wheel.hub)));
        wheel.compression = 0.0f;
    }
    if (loose)
    {
        const V3 com = Load(loose->centreOfMass);
        hullCount = loose->boxCount;
        for (int b = 0; b < hullCount; ++b)
        {
            const RetailLooseShape::Box& from = loose->boxes[b];
            hull[b].centre = Load(s.position) + Rotate(s.orientation, Load(from.centre) - com);
            for (int k = 0; k < 3; ++k)
                hull[b].axis[k] = Rounded(Rotate(s.orientation, Load(from.axis[k])));
            std::copy(from.half, from.half + 3, hull[b].half);
        }
        ballCount = loose->sphereCount;
        for (int b = 0; b < ballCount; ++b)
            balls[b] = {Load(s.position) + Rotate(s.orientation, Load(loose->spheres[b].centre) - com),
                        loose->spheres[b].radius};
        return;
    }
    hull[0] = BodyBox(geometry.hullCentre, geometry.hullHalfExtents);
    outer = BodyBox(geometry.outerCentre, geometry.outerHalfExtents);
}

// A box of the vehicle in the world
Box Stepper::BodyBox(const float (&centre)[3], const float (&half)[3]) const
{
    Box box;
    const V3 arm = {centre[0] - s.appliedCentreOfMass[0], centre[1] - s.appliedCentreOfMass[1] - p[kHullDrop],
                    centre[2] - s.appliedCentreOfMass[2]};
    box.centre = Load(s.position) + Rotate(s.orientation, arm);
    box.axis[0] = Rounded(Rotate(s.orientation, {1.0, 0.0, 0.0}));
    box.axis[1] = Rounded(Rotate(s.orientation, {0.0, 1.0, 0.0}));
    box.axis[2] = Rounded(Rotate(s.orientation, {0.0, 0.0, 1.0}));
    std::copy(half, half + 3, box.half);
    return box;
}

// Wheels pass through spheres, the original switches that test off like the one for trunks (0x00723400, 0x00530050).
void Stepper::CollideWithWorld()
{
    Overlap o;
    if (world.water && !loose && p[kDrivesOnWater] > 0.5f)
        for (int w = 0; w < s.wheelCount; ++w)
            AddWaterContact(w);
    for (int w = 0; w < s.wheelCount; ++w)
        for (int i = 0; i < obstacleCount; ++i)
            if (obstacles[i].shape == RetailShape::kBox && obstacles[i].mass <= 0.0f &&
                SphereMeetsBox(Load(s.wheels[w].centre), s.wheels[w].radius, ObstacleBox(obstacles[i]), &o))
                AddWheelContact(w, o.normal, o.normal, o.depth, i, nullptr);
    for (int w = 0; w < s.wheelCount; ++w)
        AddWheelContacts(w);
    if (ballCount > 0)
        AddBallContacts();
    AddHullContacts();

    // Vehicles that only move along behave like the second of a pair
    for (int i = 0; i < obstacleCount; ++i)
    {
        if (obstacles[i].mass <= 0.0f)
            continue;
        const Box box = ObstacleBox(obstacles[i]);
        for (int b = 0; b < OuterCount(); ++b)
            AddHullBoxContacts(box, Outer()[b], i, nullptr);
        for (int w = 0; w < s.wheelCount; ++w)
            if (SphereMeetsBox(Load(s.wheels[w].centre), s.wheels[w].radius, box, &o))
                AddWheelContact(w, o.normal, o.normal, o.depth, i, nullptr);
    }
}

// The outer boxes touch once, in the list of the first vehicle. Wheels belong to their own vehicle; those of the first
// run into the inner box of the second only (0x00725490, 0x00724950, 0x00724EB0).
void Stepper::CollideWith(Stepper& other)
{
    const V3 apart = Load(other.s.position) - Load(s.position);
    const double reach = static_cast<double>(s.boundingRadius) + other.s.boundingRadius;
    if (Dot(apart, apart) >= reach * reach)
        return;
    Overlap o;
    V3 point;
    const auto otherWheelMeets = [&](const Ball& ball, int w)
    {
        const RetailWheelState& wheel = other.s.wheels[w];
        if (SphereMeetsSphere(Load(wheel.centre), wheel.radius, ball.centre, ball.radius, &o, &point))
            other.AddWheelContact(w, o.normal, o.normal, o.depth, -1, this, this);
    };
    for (int b = 0; b < ballCount; ++b) // Spheres of a loose object (0x00725130)
        for (int c = 0; c < other.ballCount; ++c)
            if (SphereMeetsSphere(balls[b].centre, balls[b].radius, other.balls[c].centre, other.balls[c].radius, &o, &point))
                AddHullContact(point, o.normal, o.depth, -1, &other);
    for (int b = 0; b < ballCount; ++b)
        for (int w = 0; w < other.s.wheelCount; ++w)
            otherWheelMeets(balls[b], w);
    for (int b = 0; b < ballCount; ++b)
        for (int c = 0; c < other.OuterCount(); ++c)
            if (SphereMeetsBox(balls[b].centre, balls[b].radius, other.Outer()[c], &o))
                AddHullContact(balls[b].centre - o.normal * (balls[b].radius - 0.5 * o.depth), o.normal, o.depth, -1, &other);
    for (int b = 0; b < OuterCount(); ++b) // Boxes (0x00724950)
        for (int c = 0; c < other.ballCount; ++c)
        {
            const Ball& ball = other.balls[c];
            if (SphereMeetsBox(ball.centre, ball.radius, Outer()[b], &o))
                AddHullContact(ball.centre - o.normal * (ball.radius - 0.5 * o.depth), o.normal * -1.0, o.depth, -1, &other);
        }
    for (int b = 0; b < OuterCount(); ++b)
        for (int w = 0; w < other.s.wheelCount; ++w)
            if (SphereMeetsBox(Load(other.s.wheels[w].centre), other.s.wheels[w].radius, Outer()[b], &o))
                other.AddWheelContact(w, o.normal, o.normal, o.depth, -1, this, this);
    for (int c = 0; c < other.OuterCount(); ++c)
        for (int b = 0; b < OuterCount(); ++b)
            AddHullBoxContacts(other.Outer()[c], Outer()[b], -1, &other);
    for (int w = 0; w < s.wheelCount; ++w) // Wheels (0x00724EB0)
    {
        const V3 centre = Load(s.wheels[w].centre);
        for (int c = 0; c < other.ballCount; ++c)
            if (SphereMeetsSphere(centre, s.wheels[w].radius, other.balls[c].centre, other.balls[c].radius, &o, &point))
                AddWheelContact(w, o.normal, o.normal, o.depth, -1, &other);
        for (int c = 0; c < other.hullCount; ++c)
            if (SphereMeetsBox(centre, s.wheels[w].radius, other.hull[c], &o))
                AddWheelContact(w, o.normal, o.normal, o.depth, -1, &other);
    }
}

// Several contacts of one tyre: only the deepest of those facing the same way counts (0x0071B7E0).
// The list itself keeps its order, which the impulse iteration depends on.
void Stepper::DropDoubleContacts()
{
    // Wheel by wheel: contacts of different wheels have nothing to do with each other
    for (int w = 0; w < s.wheelCount; ++w)
    {
        int byDepth[kRetailMaxContacts], count = 0;
        for (int i = 0; i < contactCount; ++i)
        {
            if (contacts[i].wheel != w)
                continue;
            int at = count++;
            for (; at > 0 && contacts[byDepth[at - 1]].depth < contacts[i].depth; --at)
                byDepth[at] = byDepth[at - 1];
            byDepth[at] = i;
        }
        for (int i = 0; i < count; ++i)
            for (int j = i + 1; j < count; ++j)
                if (Dot(contacts[byDepth[i]].normal, contacts[byDepth[j]].normal) > 0.0)
                    contacts[byDepth[j]].depth = 0.0;
    }
}

// Not from the original: of the contacts of a loose object from `from` on, all with the world or all with one other loose object,
// four of each direction stay. A plate of 4 m on the ground touches up to 20 triangles and gets a point for every corner of each; the
// deepest and those farthest apart hold it as well as all of them. Contacts with a vehicle are left alone.
void Stepper::ThinContacts(int from)
{
    constexpr int kKept = 4;
    if (!looseSaving || !loose || contactCount - from <= kKept)
        return;
    uint8_t state[kRetailMaxContacts] = {}; // 1 = belongs to a direction that is done, 2 = stays
    for (int first = from; first < contactCount; ++first)
    {
        if (state[first] != 0u)
            continue;
        // All that point about the same way as the first left, and the deepest of them
        uint8_t same[kRetailMaxContacts];
        double apart[kRetailMaxContacts];
        int count = 0, next = 0;
        for (int i = first; i < contactCount; ++i)
            if (state[i] == 0u && Dot(contacts[i].normal, contacts[first].normal) > 0.95)
            {
                if (contacts[i].depth > contacts[count > 0 ? same[next] : i].depth)
                    next = count;
                apart[count] = 1e30;
                state[i] = 1u;
                same[count++] = static_cast<uint8_t>(i);
            }
        for (int kept = 0; kept < kKept && kept < count; ++kept)
        {
            const V3 at = contacts[same[next]].point;
            state[same[next]] = 2u;
            int farthest = next;
            double best = 0.0;
            for (int i = 0; i < count; ++i)
            {
                const V3 d = contacts[same[i]].point - at;
                apart[i] = Min(apart[i], Dot(d, d));
                if (apart[i] > best)
                {
                    best = apart[i];
                    farthest = i;
                }
            }
            if (best < 1e-4) // the rest lie on those that stay
                break;
            next = farthest;
        }
    }
    int count = from;
    for (int i = from; i < contactCount; ++i)
        if (state[i] == 2u)
        {
            if (count != i)
                contacts[count] = contacts[i];
            ++count;
        }
    contactCount = count;
}

// Not from the original: a loose object that is not fast looks at the world once in 1/60 s. In the second part of the step its
// contacts go along with it, each as deep as it has got since.
bool Stepper::KeepsContacts() const
{
    constexpr double kMost = 8.0; // m/s: 5 cm in the second part
    const V3 v = Load(s.velocity), w = Load(s.angularVelocity) * s.boundingRadius;
    return looseSaving && loose && Dot(v, v) + Dot(w, w) < kMost * kMost;
}

void Stepper::KeepContacts()
{
    keptCount = -1;
    if (contactCount > kMostKept || !KeepsContacts())
        return;
    keptCount = contactCount;
    for (int i = 0; i < contactCount; ++i)
        kept[i] = {RotateInverse(s.orientation, contacts[i].point - Load(s.position)), contacts[i].normal, contacts[i].point,
                   contacts[i].depth, contacts[i].obstacle};
}

void Stepper::TakeKeptContacts()
{
    for (int i = 0; i < keptCount; ++i)
    {
        const V3 point = Load(s.position) + Rotate(s.orientation, kept[i].arm);
        AddHullContact(point, kept[i].normal, kept[i].depth - Dot(point - kept[i].point, kept[i].normal), kept[i].obstacle);
    }
    keptCount = -1;
}

void Stepper::LieDown()
{
    dozes = true;
    Store(s.velocity, {0.0, 0.0, 0.0});
    Store(s.angularVelocity, {0.0, 0.0, 0.0});
    Store(s.accel, {0.0, 0.0, 0.0});
    Store(s.angularAccel, {0.0, 0.0, 0.0});
}

// Whoever is disturbed gets up, and with it all that may lie on it or lean on it.
void Stepper::Wake(Stepper* group, int count)
{
    for (int i = 0; i < count; ++i)
    {
        Stepper& up = group[i];
        if (!up.dozes || !up.disturbed)
            continue;
        up.dozes = false;
        up.s.restTime = 0.0f;
        up.GatherTriangles(up.frameTime);
        for (int j = 0; j < count; ++j)
        {
            const V3 apart = Load(group[j].s.position) - Load(up.s.position);
            const double reach = static_cast<double>(group[j].s.boundingRadius) + up.s.boundingRadius;
            if (group[j].dozes && Dot(apart, apart) < reach * reach)
                group[j].disturbed = true;
        }
        i = -1;
    }
}

void Stepper::CollectContacts(Stepper* group, int count) // 0x00722AC0
{
    for (int i = 0; i < count; ++i)
        group[i].PrepareContacts();
    for (int i = 0; i < count; ++i)
    {
        if (!group[i].dozes)
        {
            if (group[i].keptCount >= 0)
                group[i].TakeKeptContacts();
            else
            {
                group[i].CollideWithWorld();
                group[i].ThinContacts(0);
                group[i].KeepContacts();
            }
        }
        for (int j = i + 1; j < count; ++j)
            if (!group[i].dozes || !group[j].dozes)
            {
                const int from = group[i].contactCount;
                group[i].CollideWith(group[j]);
                if (group[j].loose)
                    group[i].ThinContacts(from);
            }
    }
    Wake(group, count);
    for (int i = 0; i < count; ++i)
    {
        group[i].DropDoubleContacts();
        work.contacts += static_cast<uint32_t>(group[i].contactCount);
    }
}

struct FrictionResult
{
    double force = 0.0;
    double demand = 0.0;   // Relative to the load
    double capacity = 0.0;
};

// Friction coefficient law: linear in slip speed up to the peak, then a smooth step down to sliding.
FrictionResult EvaluateFriction(const RetailFriction& f, double slip, double load)
{
    FrictionResult r;
    r.force = f.stiffness * slip;
    r.demand = static_cast<float>(r.force / load);
    r.capacity = static_cast<float>(static_cast<double>(f.fade) + f.peak);
    if (r.demand > f.peak)
    {
        double t = 1.0;
        if (f.fade > 0.001f)
        {
            const double y = Clamp01((r.demand - f.peak) / f.fade) * 2.0 - 1.0;
            t = 0.5 + (2.0 - fabs(y)) * y * 0.5;
        }
        const double sliding = Min(r.force, (sqrt(fabs((r.force - f.peak * load) * f.slideGain)) + f.slide) * load);
        r.force = Lerp(r.force, sliding, t);
    }
    return r;
}

// Friction circle split along the rolling axis (0x00720CC0). Returns the larger demand/capacity ratio.
double Stepper::ApplyTyreFriction(const Contact& c, const V3& tangential, double load, V3* accel)
{
    if (load <= 1e-5)
        return 0.0;
    RetailWheelState& wheel = s.wheels[c.wheel];
    const V3 axis = Normalised(Rotate(s.orientation, Load(wheel.rollAxis)));
    V3 slip = tangential;
    if (!wheel.spinning)
        slip = Load(wheel.slipVelocity) + (tangential - axis * Dot(axis, tangential));

    const V3 along = axis * Dot(slip, axis);
    const V3 across = slip - along;
    const auto apply = [&](const RetailFriction& curve, const V3& v, double minimum, FrictionResult* result)
    {
        const V3 dir = Normalised(v);
        const double speed = Dot(dir, v);
        if (speed <= minimum)
            return true;
        *result = EvaluateFriction(curve, speed, load);
        if (result->capacity < kTinyLoad)
            return false;
        const V3 f = dir * -result->force;
        *accel = *accel + f;
        Accumulate(wheel.frictionAccel, f);
        return true;
    };
    FrictionResult longitudinal, lateral;
    if (!apply(wheel.material.longitudinal, along, kTinyLoad, &longitudinal) || wheel.material.lateral.peak == 0.0f ||
        !apply(wheel.material.lateral, across, 0.0, &lateral))
        return 0.0;

    const double longRatio = longitudinal.capacity > 0.0 ? longitudinal.demand / longitudinal.capacity : 0.0;
    const double latRatio = lateral.capacity > 0.0 ? lateral.demand / lateral.capacity : 0.0;
    const FrictionResult& worst = (longRatio <= latRatio) ? lateral : longitudinal;
    wheel.demand = static_cast<float>(wheel.demand + worst.demand);
    wheel.capacity = static_cast<float>(wheel.capacity + worst.capacity);
    Accumulate(wheel.slip, tangential);
    return Max(longRatio, latRatio);
}

// Spring, damper and friction of one soft contact (0x00721D50)
void Stepper::ApplyContact(Contact& c)
{
    if (c.wheel < 0 || c.depth <= 0.0)
        return;
    const RetailWheelState& wheel = s.wheels[c.wheel];
    const RetailTyreMaterial& m = wheel.material;
    const double rawDepth = c.depth;

    // A tyre standing on its side carries less.
    const V3 up = Load(s.up);
    const double sideways = fabs(Normalised(RotateInverse(s.orientation, c.normal), 1e-9).x);
    double facing = (1.0 - sideways) * Dot(c.normal, up) + sideways;
    if (facing < 0.0)
    {
        c.normal = up;
        c.depth = Max(m.travel, c.depth);
        facing = -facing;
    }
    const double loadScale = static_cast<float>(facing * facing);

    const V3 v = PointVelocity(c.point) - OtherVelocity(c);
    const double closing = static_cast<float>(Dot(v, c.normal));
    const V3 sliding = v + c.surfaceVelocity;

    // At crawling speed the support is vertical, so parked vehicles do not creep down slopes.
    const RetailObstacle* hit = !c.other && c.obstacle >= 0 && obstacles[c.obstacle].mass > 0.0f ? &obstacles[c.obstacle] : nullptr;
    const double bodySpeed = Length(Load(s.velocity)) +
                             (c.other ? Length(Load(c.other->s.velocity)) : hit ? Length(Load(hit->velocity)) : 0.0);
    if (bodySpeed < 1.0 && fabs(c.normal.y) > 0.8f)
    {
        const double t = Max(2.0 * bodySpeed - 1.0, 0.0);
        const V3 vertical = {0.0, c.normal.y > 0.0 ? 1.0 : -1.0, 0.0};
        c.normal = Normalised(vertical + (c.normal - vertical) * t, 1e-9);
        const V3 under = Load(wheel.centre) - c.normal * (wheel.radius - c.depth);
        c.point = under + (c.point - under) * t;
    }

    const double spring = static_cast<float>((m.preload + rawDepth) * (1.0 / m.compliance - 1.0));
    const double rate = (c.depth >= m.travel) ? Max(closing, 0.0) : closing;
    double damper = 0.0;
    if (rawDepth > 1e-4)
    {
        const bool rebound = rate > 0.0;
        const auto coefficient = [](double x) { return 1.0 / Max(x, 0.01f) - 1.0; };
        const double linear = coefficient(rebound && m.reboundDamping < 1.0f ? m.reboundDamping : m.compressDamping);
        const double low = coefficient(rebound && m.reboundDampingLow < 1.0f ? m.reboundDampingLow : m.compressDampingLow);
        damper = -(linear * rate);
        if (rebound)
            damper -= Min(rate * rate, rate) * low;
        else
            damper += Min(rate * rate, -rate) * low;
    }
    const double support = static_cast<float>(Clamp(damper + spring, 0.0, m.maxAccel));

    V3 accel = c.normal * support;
    if (spring > 0.001f)
    {
        const double load = (m.referenceLoad != 0.0f)
            ? m.loadSensitivity * spring + (1.0 - m.loadSensitivity) * m.referenceLoad : spring;
        const V3 tangential = sliding - c.normal * Dot(c.normal, sliding);
        V3 friction = {0, 0, 0};
        ApplyTyreFriction(c, tangential, static_cast<float>(load * loadScale), &friction);
        accel = accel + friction - c.normal * Dot(friction, c.normal);
    }
    // Between two vehicles the lighter one sets the scale
    const double mass = c.other ? Min(s.mass, c.other->s.mass) : hit ? Min(s.mass, hit->mass) : s.mass;
    AddForce(accel * mass, c.point);
    if (c.other)
        c.other->AddForce(accel * -mass, c.point);
}

// ---------------------------------------------------------------------------------------------------------
// Forces on the body (0x00522830)
// ---------------------------------------------------------------------------------------------------------
void Stepper::VehicleForces()
{
    // Quadratic drag on motion and rotation, scaled per body axis (0x00530D20)
    const double size = kDragVolume * s.boundingRadius * s.boundingRadius;
    const bool allGrounded = GroundedCount() == s.wheelCount;
    const auto drag = [&](const V3& motion, const V3& axes, double limit, double coefficient)
    {
        const V3 local = RotateInverse(s.orientation, motion);
        const V3 v = Rotate(s.orientation, {local.x * axes.x, local.y * axes.y, local.z * axes.z});
        const double length = Length(v);
        if (length <= 1e-4)
            return V3{0, 0, 0};
        const double capped = Min(length, limit);
        return v * (-size / length * capped * capped * coefficient);
    };
    const double wreckDrag = s.wrecked ? 0.01f : 1.0;
    force = force + drag(Load(s.velocity), Load(&p[kDragAxes]), 100.0,
                         wreckDrag * p[allGrounded ? kDragGrounded : kDragAirborne]);
    const V3 spinAxes = {p[kSpinDragPitch],
                         Lerp(p[kSpinDragYaw], p[kSpinDragYawSteering], fabs(s.steerLinear)), p[kSpinDragRoll]};
    torque = torque + drag(Load(s.angularVelocity), spinAxes, 10.0,
                           wreckDrag * Lerp(p[kSpinDragSlow], p[kSpinDragFast], Clamp01(s.speed / p[kSpinDragSpeed])));

    // Gravity and downforce are both stronger or weaker in long jumps
    const bool jumping = s.airTime >= p[kGravityAirDelay];
    force.y += s.mass * p[jumping ? kGravityAirborne : kGravity] * -0.1019368 * -9.81f;
    if (s.wrecked && s.carried && in.storm)
        force.y += s.mass * p[kGravity] * -4.0;
    else
        StormForce();
    const V3 up = Load(s.up);
    force = force + up * -(Max(s.forwardSpeed, 0.0) * s.mass * p[jumping ? kDownforceAirborne : kDownforce]);

    // Anti-roll bars: press down the side that is higher (0x0052C900)
    // The bar of the second rear axle has the front rate and acts on the left at the hub of wheel 3.
    static constexpr struct { int left, right, leftHub, rate; } kBars[3] = {
        {0, 2, 0, kAntiRoll}, {1, 3, 1, kAntiRoll + 1}, {4, 5, 3, kAntiRoll}};
    for (int i = 0; i < s.wheelCount / 2 && s.wheelCount >= 4; ++i)
    {
        const auto& bar = kBars[i];
        const double a = s.wheels[bar.left].compression, b = s.wheels[bar.right].compression;
        const double difference = static_cast<float>(a - b);
        int lifted;
        double k = p[bar.rate] * difference;
        if (difference > 0.0 && a > 0.0)
            lifted = bar.leftHub;
        else if (b > 0.0)
        {
            lifted = bar.right;
            k = -k;
        }
        else
            continue;
        AddForce(up * (Min(k, 9.81f) * 0.1f * s.mass), Load(s.position) + Rotate(s.orientation, Load(s.wheels[lifted].hub)));
    }

    if (s.wrecked)
        return;

    // Wading: per wheel for the player's vehicle, for all others the first wheel stands for the whole
    for (int w = 0; w < (s.playerControlled ? s.wheelCount : 1); ++w)
    {
        const double depth = s.waterDepth[w];
        if (depth <= p[kWaterMinDepth])
            continue;
        // The original takes the hub in body axes here without turning it
        const V3 v = Load(s.velocity) + Cross(Load(s.angularVelocity), Load(s.wheels[w].hub));
        const double speed = Length(v);
        if (speed <= 0.001f)
            continue;
        const V3 drag = v * -(p[depth > p[kWaterDeepDepth] ? kWaterDragDeep : kWaterDrag] * 0.2f * s.mass / sqrt(speed));
        if (s.playerControlled)
            AddForce(drag, Load(s.wheels[w].centre));
        else
            force = force + drag * s.wheelCount;
    }

    if (s.flooded)
        return;

    // Yaw assist: opposite sideways pushes at the front and rear axle, in the ground plane
    if (fabs(s.yawCommand) > 1e-4)
    {
        const V3 ground = Load(s.smoothedGround);
        const double fast = Clamp01(s.speed * 0.03f);
        const V3 left = Load(s.left);
        const V3 side = left - ground * Dot(left, ground);
        const double sideLength = Length(side);
        for (int w = 0; w < s.wheelCount; ++w)
        {
            const double strength = Lerp(Axle(kYawForceSlow, w), Axle(kYawForceFast, w), fast);
            if (strength < 0.001f || sideLength <= 0.001f)
                continue;
            const V3 hub = Rotate(s.orientation, Load(s.wheels[w].hub));
            const V3 point = Load(s.position) + hub - ground * Dot(hub, ground);
            const double push = -(s.wheels[w].hub[2] * static_cast<double>(s.mass) * s.yawCommand *
                                  (s.gear < 0 ? -1.0 : 1.0) * strength);
            AddForce(side * (push / sideLength), point);
        }
    }

    if (s.following && GroundedCount() > 0)
        FollowForces();
}

void Stepper::StormForce()
{
    float push[3];
    if (in.storm && !s.stormProof && RetailStormForce(*in.storm, s.position, s.boundingRadius, s.mass, push))
        force = force + Load(push);
}

// Loose objects are slowed down by 1/s up to 10 m/s and 10 rad/s, and a little more (0x005315D0, 0x005321E0, 0x00713F90).
void Stepper::LooseForces()
{
    force.y += s.mass * -0.10193679 * -9.81f * -9.81f;
    StormForce();
    const V3 v = Load(s.velocity), w = Load(s.angularVelocity);
    const double speed = Length(v), spin = Length(w);
    if (speed > 0.0)
        force = force - v * (Min(speed, 10.0) / speed * s.mass * ((speed > 1e-4f ? 200.0 * 0.005f : 0.0) + 0.001f));
    if (spin > 0.0)
        torque = torque - w * (Min(spin, 10.0) / spin * s.mass * 0.001f);
    spinDrag = spin > 1e-4f ? w * -(Min(spin, 10.0) / spin * 200.0 * 0.005f) : V3{0.0, 0.0, 0.0};
}

// Pulls a computer-driven vehicle towards its target pose while it has a wheel on the ground (0x00522830).
void Stepper::FollowForces()
{
    const double help = 1.0 - s.shuntTime;
    if (help <= 0.0)
        return;
    const V3 offset = Load(s.followPosition) - Load(s.position);
    const double distance = static_cast<float>(sqrt(offset.x * offset.x + offset.z * offset.z));
    if (distance > 0.5)
    {
        const double pull = sqrt(distance) / distance;
        const V3 lag = Load(s.followVelocity) - Load(s.velocity);
        const double k = s.mass * help * 2.0;
        force = force + V3{offset.x * pull + lag.x * 0.05f, lag.y * 0.8f * 0.05f, offset.z * pull + lag.z * 0.05f} * k;
    }
    const V3 up = Load(s.up);
    const V3 turn = up * Dot(up, Cross(Load(s.forward), Rotate(s.followOrientation, {0, 0, 1})));
    const double angle = static_cast<float>(Length(turn));
    if (angle > 0.2f)
        torque = torque + turn * (s.mass / angle * sqrt(angle) * help * 5.0);
}

// ---------------------------------------------------------------------------------------------------------
// Rigid body integration (0x006837C0 and below)
// ---------------------------------------------------------------------------------------------------------
void Stepper::ClampSpeeds() // 0x00680DB0
{
    for (float* v : {s.velocity, s.angularVelocity})
    {
        const V3 a = Load(v);
        const double square = Dot(a, a);
        if (square < 0.999 * kSpeedCap * kSpeedCap) // Nearly always: saves the root after every impulse
            continue;
        const double length = sqrt(square);
        if (length > kSpeedCap)
            Store(v, a * (kSpeedCap / length));
    }
}

void Stepper::PrepareTread() // 0x005213C0
{
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        const V3 axis = Load(wheel.rollAxis);
        Store(wheel.treadVelocity, Rotate(s.orientation, axis * -static_cast<double>(wheel.jointSpeed)));
        Store(wheel.slipVelocity,
              Rotate(s.orientation, axis * (-static_cast<double>(wheel.torqueAccel) * p[kSlipPerTorque])));
        wheel.spinning = SlipRatio(w) > 1.0 && Driven(w);
    }
}

void Stepper::Derivatives(Stepper* group, int count) // 0x00683DE0
{
    for (int i = 0; i < count; ++i)
        group[i].PrepareTread();
    CollectContacts(group, count);
    for (int i = 0; i < count; ++i)
        group[i].force = group[i].torque = {0, 0, 0};
    for (int i = 0; i < count; ++i)
    {
        Stepper& v = group[i];
        for (int w = 0; w < v.s.wheelCount; ++w)
        {
            RetailWheelState& wheel = v.s.wheels[w];
            wheel.demand = wheel.capacity = 0.0f;
            Store(wheel.frictionAccel, {0, 0, 0});
            Store(wheel.slip, {0, 0, 0});
        }
        for (int k = 0; k < v.contactCount; ++k)
            v.ApplyContact(v.contacts[k]);
    }
    for (int i = 0; i < count; ++i)
    {
        Stepper& v = group[i];
        if (v.s.frozen > 0.0f || v.dozes) // 0x0070DC20
            continue;
        if (v.loose)
            v.LooseForces();
        else
            v.VehicleForces();
        Store(v.s.accel, v.force * v.s.inverseMass);
        Store(v.s.angularAccel, ApplyWorld(v.s.orientation, v.s.inverseInertia, v.torque) + v.spinDrag);
        if (!v.loose)
            v.DrivetrainAccel();
    }
}

constexpr double kMinimumChange = 0.001;

// Hull contacts and bottomed-out wheels (0x0070ED40)
bool Stepper::PrepareHardContacts()
{
    hardCount = 0;
    // The world inertia still belongs to the start of the substep. Impulses act about a point above the centre of mass, which makes hard landings upset the vehicle less.
    const V3 pivot = Pivot();
    for (int i = 0; i < contactCount; ++i)
    {
        Contact& c = contacts[i];
        if (c.wheel >= 0)
        {
            const double travel = s.wheels[c.wheel].material.travel;
            if (c.depth <= travel)
                continue;
            c.depth -= travel;
            c.restitution = c.friction = 0.0;
            if (Dot(c.normal, Load(s.up)) < 0.0)
                c.normal = Load(s.up);
        }
        hard[hardCount++] = static_cast<uint8_t>(i);
        c.arm = c.point - pivot;
        const V3 lever = Cross(c.arm, c.normal);
        c.angularResponse = Spin(lever);
        double softness = Dot(c.angularResponse, lever) + InverseMass();
        if (c.other)
        {
            c.otherArm = c.point - c.other->Pivot();
            const V3 otherLever = Cross(c.otherArm, c.normal);
            c.otherResponse = c.other->Spin(otherLever);
            softness += Dot(c.otherResponse, otherLever) + c.other->InverseMass();
        }
        c.effectiveMass = 1.0 / softness;
        c.bias = c.push * c.depth;
    }
    return hardCount > 0;
}

// While the hard contacts are solved, `speed` and `spin` stand for the velocities of the state. They hold what a float holds, so
// every impulse is rounded as if it had been stored; only the loads and conversions for each contact are saved.
void Stepper::Kick(const V3& change, const V3& spinChange)
{
    speed = Rounded(speed + change);
    spin = Rounded(spin + spinChange);
}

void Stepper::CapKicked() // ClampSpeeds
{
    for (V3* v : {&speed, &spin})
    {
        const double square = Dot(*v, *v);
        if (square < 0.999 * kSpeedCap * kSpeedCap)
            continue;
        const double length = sqrt(square);
        if (length > kSpeedCap)
            *v = Rounded(*v * (kSpeedCap / length));
    }
}

void Stepper::SolveHardContact(Contact& c)
{
    Stepper* const other = c.other;
    // As long as neither body has got an impulse since, the outcome is the same: none
    if (c.seen == kicks && (!other || c.otherSeen == other->kicks))
        return;
    ++work.impulses;
    const auto nothing = [&]()
    {
        c.seen = kicks;
        c.otherSeen = other ? other->kicks : 0u;
    };
    const bool world = !other && c.obstacle >= 0;
    const auto normalSpeed = [&]()
    {
        V3 v = speed + Cross(spin, c.arm);
        if (other)
            v = v - other->speed - Cross(other->spin, c.otherArm);
        else if (world)
            v = v - Load(obstacles[c.obstacle].velocity);
        return Dot(v, c.normal); // Hull contacts have no surface velocity, and that of wheels does not count
    };
    double vn = normalSpeed();
    const bool slides = c.friction > 0.0 && vn < 0.0 && -(c.restitution * vn) - vn > kMinimumChange;
    if (!slides && !(vn < c.bias && Max(-(c.restitution * vn), c.bias) - vn >= kMinimumChange))
        return nothing();
    bool changed = false;
    const auto kick = [&](const V3& direction, const V3& response, const V3& otherResponse, double impulse)
    {
        changed = true;
        Kick(direction * (impulse * InverseMass()), response * impulse);
        if (other)
            other->Kick(direction * (-impulse * other->InverseMass()), otherResponse * -impulse);
    };
    if (slides) // 0x007204D0
    {
        const double bounce = -(c.restitution * vn) - vn;
        const V3 there = other ? other->speed + Cross(other->spin, c.point - Load(other->s.position))
                       : world ? Load(obstacles[c.obstacle].velocity) : V3{0.0, 0.0, 0.0};
        const V3 v = speed + Cross(spin, c.point - Load(s.position)) - there;
        const V3 slide = v - c.normal * Dot(v, c.normal);
        const double slideSpeed = Length(slide);
        if (slideSpeed > kMinimumChange)
        {
            const V3 dir = slide * (1.0 / slideSpeed);
            const V3 lever = Cross(c.arm, dir);
            const V3 response = Spin(lever);
            double softness = Dot(response, lever) + InverseMass();
            V3 otherResponse = {0.0, 0.0, 0.0};
            if (other)
            {
                const V3 otherLever = Cross(c.otherArm, dir);
                otherResponse = other->Spin(otherLever);
                softness += Dot(otherResponse, otherLever) + other->InverseMass();
            }
            const double impulse = Min(slideSpeed / softness, c.friction * bounce * c.effectiveMass);
            if (impulse >= kMinimumChange)
            {
                kick(dir, response, otherResponse, -impulse);
                vn = normalSpeed();
            }
        }
    }
    if (vn < c.bias) // 0x00720B10
    {
        const double change = Max(-(c.restitution * vn), c.bias) - vn;
        if (change >= kMinimumChange)
        {
            s.hardestImpact = static_cast<float>(Max(s.hardestImpact, change));
            if (other)
                other->s.hardestImpact = static_cast<float>(Max(other->s.hardestImpact, change));
            kick(c.normal, c.angularResponse, c.otherResponse, change * c.effectiveMass);
        }
    }
    if (!changed)
        return nothing();
    ++kicks;
    CapKicked();
    if (other)
    {
        ++other->kicks;
        other->CapKicked();
    }
}

// Sequential impulses (0x00683EE0)
void Stepper::SolveHardContacts(Stepper* group, int count)
{
    bool any = false;
    for (int i = 0; i < count; ++i)
        any = group[i].PrepareHardContacts() || any;
    if (!any)
        return;
    for (int i = 0; i < count; ++i)
    {
        group[i].speed = Load(group[i].s.velocity);
        group[i].spin = Load(group[i].s.angularVelocity);
    }
    for (int iteration = 0; iteration <= 5; ++iteration)
    {
        for (int i = 0; i < count; ++i)
        {
            group[i].before[0] = group[i].speed;
            group[i].before[1] = group[i].spin;
            group[i].kicksBefore = group[i].kicks;
        }
        for (int i = 0; i < count; ++i)
            for (int k = 0; k < group[i].hardCount; ++k)
                group[i].SolveHardContact(group[i].contacts[group[i].hard[k]]);
        bool settled = true;
        for (int i = 0; i < count && settled; ++i)
        {
            if (group[i].kicks == group[i].kicksBefore)
                continue;
            const V3 change = (group[i].spin - group[i].before[1]) + (group[i].speed - group[i].before[0]) * group[i].s.boundingRadius;
            settled = Dot(change, change) <= kMinimumChange * kMinimumChange;
        }
        if (settled)
            break;
    }
    for (int i = 0; i < count; ++i)
    {
        Store(group[i].s.velocity, group[i].speed);
        Store(group[i].s.angularVelocity, group[i].spin);
    }
}

void Stepper::SaveStart()
{
    start.velocity = Load(s.velocity);
    start.angularVelocity = Load(s.angularVelocity);
    start.accel = Load(s.accel);
    start.angularAccel = Load(s.angularAccel);
    start.engineAccel = s.engineAccel;
    std::copy(s.orientation, s.orientation + 4, start.orientation);
    for (int w = 0; w < s.wheelCount; ++w)
    {
        start.jointSpeed[w] = s.wheels[w].jointSpeed;
        start.jointAccel[w] = s.wheels[w].jointAccel;
    }
}

void Stepper::Substep(Stepper* group, int count, double dt) // 0x00684A40
{
    for (int i = 0; i < count; ++i)
    {
        group[i].SaveStart();
        if (group[i].loose)
            for (int k = 0; k < 3; ++k)
                group[i].spinOf[k] = ApplyWorld(group[i].start.orientation, group[i].s.inverseImpactInertia,
                                                {k == 0 ? 1.0 : 0.0, k == 1 ? 1.0 : 0.0, k == 2 ? 1.0 : 0.0});
    }
    Derivatives(group, count);
    for (int i = 0; i < count; ++i)
        group[i].Move(dt);
    SolveHardContacts(group, count);
    for (int i = 0; i < count; ++i)
        group[i].LimitDrivetrain();
}

// From the averaged acceleration of this and the previous substep
void Stepper::Move(double dt)
{
    if (s.frozen > 0.0f || dozes)
        return;
    const double crawl = loose ? 0.0 : 0.0025f; // Slower than its root is no motion
    Store(s.accel, (Load(s.accel) + start.accel) * 0.5);
    Store(s.angularAccel, (Load(s.angularAccel) + start.angularAccel) * 0.5);
    s.engineAccel = static_cast<float>((s.engineAccel + start.engineAccel) * 0.5);
    Accumulate(s.velocity, Load(s.accel) * dt);
    Accumulate(s.angularVelocity, Load(s.angularAccel) * dt);
    s.engineRpm = static_cast<float>(s.engineRpm + s.engineAccel * dt);
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        wheel.jointAccel = static_cast<float>((static_cast<double>(wheel.jointAccel) + start.jointAccel[w]) * 0.5);
        wheel.jointSpeed = static_cast<float>(wheel.jointSpeed + wheel.jointAccel * dt);
    }
    ClampSpeeds();

    // Position from the mean velocity (0x00714D20); compensated summation keeps slow creep exact far from the origin.
    const V3 v = (Load(s.velocity) + start.velocity) * 0.5;
    if (Dot(v, v) > crawl)
    {
        const double step[3] = {v.x * dt, v.y * dt, v.z * dt};
        for (int i = 0; i < 3; ++i)
        {
            const float y = static_cast<float>(step[i] + s.positionError[i]);
            const float sum = static_cast<float>(static_cast<double>(s.position[i]) + y);
            s.positionError[i] = static_cast<float>(static_cast<double>(y) - (static_cast<double>(sum) - s.position[i]));
            s.position[i] = sum;
        }
    }
    const V3 w = (Load(s.angularVelocity) + start.angularVelocity) * 0.5;
    const double spin = Length(w);
    if (spin * spin > crawl)
    {
        const double half = spin * dt * 0.5;
        const V3 u = w * (sin(half) / spin);
        const double c = cos(half);
        const V3 q = {s.orientation[0], s.orientation[1], s.orientation[2]};
        const double qw = s.orientation[3];
        const V3 r = q * c + u * qw + Cross(u, q);
        const double rw = c * qw - Dot(u, q);
        const double norm = 1.0 / sqrt(Dot(r, r) + rw * rw);
        Store(s.orientation, r * norm);
        s.orientation[3] = static_cast<float>(rw * norm);
    }
    for (int i = 0; i < s.wheelCount; ++i)
    {
        RetailWheelState& wheel = s.wheels[i];
        const double mean = (static_cast<double>(wheel.jointSpeed) + start.jointSpeed[i]) * 0.5;
        if (fabs(mean) > 0.05f)
            wheel.jointAngle = static_cast<float>(fmod(wheel.jointAngle + mean * dt / Axle(kRollRadiusFront, i), kPi2));
    }
}

// Fast small objects take shorter steps (0x0070E5F0)
double Stepper::SubstepLimit(double dt, double most)
{
    if (!loose)
        return most;
    const double speed = Length(Load(s.velocity));
    double wanted = most;
    if (speed > 0.01f)
        wanted = Min(Max(Max(0.75 * s.boundingRadius, 0.05f) / speed, 0.005f), most);
    s.substep = static_cast<float>(wanted < s.substep ? wanted : Smooth(s.substep, wanted, 2.0, dt));
    return s.substep;
}

void Stepper::Integrate(Stepper* group, int count, double dt)
{
    for (int i = 0; i < count; ++i)
        group[i].s.hardestImpact = 0.0f;
    double remaining = static_cast<float>(dt);
    // Not from the original: loose objects with no vehicle near them go through 1/60 s at once instead of in two parts
    bool alone = looseSaving;
    for (int i = 0; i < count && alone; ++i)
        alone = group[i].loose != nullptr;
    const double most = alone ? Max(kSubstep, Min(dt, 0.017)) : kSubstep;
    double limit = most;
    for (int i = 0; i < count; ++i)
        limit = Min(limit, group[i].SubstepLimit(dt, most));
    while (remaining > 1e-4)
    {
        const double h = Min(remaining, limit);
        Substep(group, count, h);
        remaining = static_cast<float>(remaining - h);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Damage, dirt and wrecks
// ---------------------------------------------------------------------------------------------------------

// The hit of the frame damages the parts that face it (0x0051FD50).
void Stepper::SpreadDamage()
{
    constexpr double kDiagonal = 0.707f;
    static const V3 kParts[kRetailDamageParts] = {{kDiagonal, 0, kDiagonal},   {0, 0, 1},  {-kDiagonal, 0, kDiagonal}, {-1, 0, 0},
                                                  {-kDiagonal, 0, -kDiagonal}, {0, 0, -1}, {kDiagonal, 0, -kDiagonal}, {1, 0, 0},
                                                  {0, 1, 0},                   {0, 0, 0}};
    for (int i = 0; i < kRetailDamageParts; ++i)
    {
        const double facing = Clamp01(Dot(kParts[i], Load(s.hitDirection)));
        s.damage[i] = static_cast<float>(Clamp01(facing * s.hitDamage + s.damage[i]));
        s.dirt[i] = static_cast<float>(Clamp01(facing * s.scrape + s.dirt[i]));
    }
    s.frameDamage = static_cast<float>(s.frameDamage + s.hitDamage);
    s.hitDamage = s.scrape = 0.0f;
    Store(s.hitDirection, {0, 0, 0});
}

// Loose ground sticks at speed; time, water and rain take it off again (0x00529CE0).
void Stepper::UpdateDirt(double dt)
{
    const auto wash = [&](double amount)
    {
        for (float& part : s.dirt)
            if (part > 0.05f)
                part = static_cast<float>(Max(part - amount, 0.05f));
    };
    double deepest = 0.0;
    for (int w = 0; w < s.wheelCount; ++w)
        deepest = Max(deepest, s.waterDepth[w]);
    if (deepest > 0.0)
    {
        wash(p[kDirtWash] * dt);
        return;
    }
    if (in.rain >= 0.25f)
        wash(in.rain * p[kDirtRain] * dt);
    if (GroundedCount() == 0 || s.speed <= p[kDirtSpeed])
        return;
    double loose = 0.0;
    for (int w = 0; w < s.wheelCount; ++w)
        loose += surface[w].dirt;
    for (float& part : s.dirt)
        part = static_cast<float>(Clamp01(loose / s.wheelCount * p[kDirtRate] * (s.speed - p[kDirtSpeed]) * dt + part));
    wash(p[kDirtFade] * dt);
}

// Too much damage at once, a fall, a bad landing, a roll-over, and drowning end the drive (0x00528E40, 0x00528CF0).
// `timeOffWheels`: how long not all wheels had touched the ground when they all do again, else 0.
void Stepper::UpdateWreck(double dt, bool landed, double timeOffWheels)
{
    const bool grounded = GroundedCount() > 0;
    const auto destroy = [&]() { s.damage[kRetailDamageParts - 1] = 1.0f; s.frameDamage += 1.0f; };
    if (landed && static_cast<double>(s.takeOffHeight) - s.position[1] > 100.0)
        destroy();
    if (grounded)
        s.takeOffHeight = s.position[1];

    SpreadDamage();
    const double frameDamage = s.frameDamage;
    s.frameDamage = 0.0f;
    if (!s.wrecked)
    {
        double worst = 0.0;
        for (const float part : s.damage)
            worst = Max(worst, part);
        const double tilt = Dot(Load(s.up), Load(s.smoothedGround));
        s.wrecked = (worst >= 1.0 && frameDamage > p[kWreckDamage]) || tilt < -0.3f ||
                    (grounded && (fabs(Dot(Load(s.velocity), Load(s.left))) > p[kWreckSideSpeed] || tilt < p[kWreckTilt]));
        if (grounded && timeOffWheels > p[kWreckLandingTime])
            s.wrecked = s.wrecked || fabs(Dot(Load(s.forward), Load(s.smoothedGround))) > p[kWreckLandingPitch] ||
                        fabs(Dot(Load(s.left), Load(s.smoothedGround))) > p[kWreckLandingRoll];
    }

    // More than a second within the tornado: it takes the vehicle, which then counts as wrecked
    if (!s.wrecked)
    {
        s.carried = false;
        const RetailStorm* storm = in.storm;
        const double x = storm ? s.position[0] - storm->at[0] : 0.0, z = storm ? s.position[2] - storm->at[2] : 0.0;
        s.stormTime = storm && x * x + z * z < storm->radius * storm->radius ? static_cast<float>(s.stormTime + dt) : 0.0f;
        s.wrecked = s.carried = s.stormTime > 1.0f;
    }

    bool drowning = s.wheelCount > 0;
    for (int w = 0; w < s.wheelCount; ++w)
        drowning = drowning && s.waterDepth[w] >= p[kWaterDeepDepth];
    if (s.wrecked || !drowning)
    {
        s.drownTime = 0.0f;
        return;
    }
    s.drownTime = static_cast<float>(s.drownTime + dt);
    const double speed = sqrt(static_cast<double>(s.velocity[0]) * s.velocity[0] + static_cast<double>(s.velocity[2]) * s.velocity[2]);
    if (s.drownTime > 0.5f || speed < 5.0)
    {
        destroy();
        s.drownTime = 0.0f;
    }
}

// ---------------------------------------------------------------------------------------------------------
// Post-step (0x00529CE0)
// ---------------------------------------------------------------------------------------------------------

// Leans the body into turns by steering its roll rate towards a target tilt (0x0052BB60)
void Stepper::RollAssist(double dt)
{
    (void)dt;
    if (s.wrecked || p[kRollAssistGain] <= 0.0f)
        return;
    const double angle = static_cast<float>(acos(Clamp01(static_cast<double>(s.bodySteerAxis[2]))));
    const double tangent = static_cast<float>(sin(angle) / cos(angle));
    double lean = 0.0;
    if (tangent != 0.0)
    {
        const double wheelbase = Length(Load(s.wheels[0].hub) - Load(s.wheels[1].hub));
        double turn = static_cast<double>(s.forwardSpeed) * s.forwardSpeed / (wheelbase / tangent);
        if (s.steerAngle < 0.0f)
            turn = -turn;
        const V3 r = Load(s.left);
        const V3 flat = Normalised({r.x, 0.0, r.z});
        const double lateral = -Dot(flat, Load(s.frameAccel));
        lean = (turn > 0.0 ? Max(Min(lateral, turn), 0.0) : Min(Max(lateral, turn), 0.0)) * p[kLeanPerLateralAccel];
    }
    const double speedScale = Clamp01(static_cast<double>(p[kLeanSpeedScale]) * s.speed);
    lean = static_cast<float>(Clamp(s.steerLinear * speedScale * p[kLeanPerSteer] + speedScale * lean,
                                    -p[kLeanLimit], p[kLeanLimit]));

    const V3 left = Load(s.left), up = Load(s.up);
    const V3 target = Normalised(V3{0.0, 1.0, 0.0} - left * lean);
    const V3 ground = Load(s.smoothedGround);
    const V3 forward = Load(s.forward);
    const V3 axis = Normalised(forward - ground * Dot(ground, forward));

    int gain = kRollAssistGain;
    if (up.y > target.y)
        gain = kRollLiftGain;
    else
    {
        const V3 flat = Normalised({left.x, 0.0, left.z});
        const double side = Dot(target, flat);
        if (fabs(side) > 0.1f && Dot(flat, up) * side < 0.0)
            gain = kRollReturnGain;
    }
    const double limit = p[gain + 1];
    const double wanted = Clamp(Dot(axis, Cross(up, target)) * p[gain], -limit, limit);
    Accumulate(s.angularVelocity, axis * (wanted - Dot(Load(s.angularVelocity), axis)));
}

void Stepper::AirControl(double dt)
{
    if (s.wrecked)
        return;
    if (GroundedCount() > 0)
    {
        s.airControlTime = 0.0f;
        return;
    }
    const double airborne = s.airControlTime + dt;
    s.airControlTime = static_cast<float>(airborne);
    if (airborne <= p[kAirControlDelay])
        return;
    V3 spin = Load(s.angularVelocity);
    if (p[kAirSelfRighting] > 0.0f)
        spin = spin + Cross(Load(s.up), Load(s.smoothedGround)) * (p[kAirSelfRighting] * dt);
    spin = spin + Load(s.forward) * (Steer() * dt * 10.0 * p[kAirRoll]);
    spin = spin + Load(s.left) * (Lean() * dt * 10.0 * p[kAirPitch]);
    spin = spin - Load(s.up) * (Steer() * dt * 10.0 * p[kAirYaw]);
    spin = spin - spin * Min(2.0 * dt * p[kAirDamping], 0.9f);
    Store(s.angularVelocity, spin);
}

// The rider moves the centre of mass with the stick (0x0052B630)
void Stepper::ShiftRiderWeight()
{
    double slow = 1.0;
    if (p[kRiderShiftSpeed] > 1.0f)
        slow = 1.0 - Clamp01((s.speed / p[kRiderShiftSpeed] - 0.5) * 2.0);
    const double fast = Clamp01(s.speed * 0.2f);
    const double lean = Lean();
    double extreme = 0.0, pedal = Throttle();
    if (lean > 0.0)
    {
        extreme = lean >= 0.75 ? (lean - 0.75) * 4.0 : 0.0;
        pedal = Brake();
    }
    else if (lean <= -0.75)
    {
        extreme = (lean + 0.75) * 4.0;
    }
    const double forward = (lean * p[kRiderShiftRest] * (1.0 - fast) + pedal * extreme * p[kRiderShiftDrive] * fast) * slow;
    s.centreOfMass[0] = static_cast<float>(-(p[kRiderShiftSide] * Steer() * slow));
    s.centreOfMass[1] = p[kComHeight];
    s.centreOfMass[2] = static_cast<float>(forward + p[kComForward]);
    if (s.wrecked && s.wheelCount <= 2)
    {
        s.centreOfMass[1] = static_cast<float>(p[kComHeight] + 0.1f);
        s.centreOfMass[2] = p[kComForward];
    }

    const V3 shift = Load(s.centreOfMass) - Load(s.appliedCentreOfMass);
    if (Length(shift) > 0.01f)
    {
        Accumulate(s.position, Rotate(s.orientation, shift));
        PlaceMassAndHubs();
    }
}

void Stepper::PlaceMassAndHubs() // 0x0052E510, 0x00712DE0
{
    memcpy(s.appliedCentreOfMass, s.centreOfMass, sizeof(s.centreOfMass));
    const V3 com = Load(s.centreOfMass);
    s.mass = p[kMass];
    s.inverseMass = static_cast<float>(1.0 / p[kMass]);

    V3 lo = {1e9, 1e9, 1e9}, hi = {-1e9, -1e9, -1e9};
    const auto grow = [&](const V3& a, const V3& half)
    {
        lo = {Min(lo.x, a.x - half.x), Min(lo.y, a.y - half.y), Min(lo.z, a.z - half.z)};
        hi = {Max(hi.x, a.x + half.x), Max(hi.y, a.y + half.y), Max(hi.z, a.z + half.z)};
    };
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        const V3 hub = Load(geometry.wheelHub[w]) - com;
        Store(wheel.hub, hub);
        wheel.radius = static_cast<float>(geometry.wheelMeshRadius[w] + Axle(kTravelFront, w));
        const double r = wheel.radius;
        grow(hub, {r, r, r});
    }
    const V3 centre = Load(geometry.hullCentre) - com;
    const V3 half = Load(geometry.hullHalfExtents);
    grow(centre, half);
    const V3 middle = (lo + hi) * 0.5;
    double reach = 0.01f;
    for (int w = 0; w < s.wheelCount; ++w)
        reach = Max(reach, Length(Load(s.wheels[w].hub) - middle) + s.wheels[w].radius);
    for (int i = 0; i < 8; ++i)
        reach = Max(reach, Length(centre + Corner(i, half) - middle));
    s.boundingRadius = static_cast<float>(reach);

    // Solid box about the centre of mass
    const double m = p[kMass];
    const double xx = half.x * half.x / 3.0 + centre.x * centre.x;
    const double yy = half.y * half.y / 3.0 + centre.y * centre.y;
    const double zz = half.z * half.z / 3.0 + centre.z * centre.z;
    const double inertia[9] = {m * (yy + zz), -m * centre.x * centre.y, -m * centre.x * centre.z,
                               -m * centre.x * centre.y, m * (xx + zz), -m * centre.y * centre.z,
                               -m * centre.x * centre.z, -m * centre.y * centre.z, m * (xx + yy)};
    const auto invert = [&](int scale, float out[9])
    {
        double scaled[9];
        for (int i = 0; i < 9; ++i)
            scaled[i] = inertia[i] * p[scale + i / 3];
        Invert3x3(scaled, out);
    };
    invert(kInertiaScale, s.inverseInertia);
    invert(kImpactInertiaScale, s.inverseImpactInertia);
}

// Tyre and spring values for the coming frame from speed, pedals and the ground under each wheel (0x0052CCE0)
void Stepper::UpdateMaterials()
{
    const double kmh = 3.6f * s.speed;
    const double slowStiffness = Clamp01(1.0 - 0.05f * s.speed);
    const auto fade = [&](double fadeSpeed) { return Clamp01((s.speed - 0.75 * fadeSpeed) / (fadeSpeed - 0.75 * fadeSpeed)); };
    const double fastRoad = fade(p[kSlideGainSpeed]);
    const double fastOffRoad = fade(p[kSlideGainSpeed + kOffRoad]);
    const double loadBlend = p[kReferenceLoadSpeed] > kTinyLoad
        ? Clamp01(1.0 - 3.6f / p[kReferenceLoadSpeed] * s.speed) : 1.0;
    const double slowLoad = loadBlend * loadBlend;

    // Grip over speed: ten points at 0, 10, 20, 30, 40, 50, 75, 100, 150 and 200 km/h, blended towards the braking row
    // by the pedals and by loose sand.
    static const double kSpeedPoints[10] = {0, 10, 20, 30, 40, 50, 75, 100, 150, 200};
    int i = 0;
    while (i < 8 && kmh >= kSpeedPoints[i + 1])
        ++i;
    const double t = Clamp01((kmh - kSpeedPoints[i]) / (kSpeedPoints[i + 1] - kSpeedPoints[i]));
    double sand = 0.0;
    for (int w = 0; w < s.wheelCount; ++w)
        sand += surface[w].weights[0];
    const double braking = Clamp01(Handbrake() + sand / s.wheelCount + Brake());
    const auto speedGrip = [&](int normalRow, int brakeRow)
    {
        return static_cast<float>(Lerp(Lerp(p[normalRow + i], p[normalRow + i + 1], t),
                                       Lerp(p[brakeRow + i], p[brakeRow + i + 1], t), braking));
    };
    const double gripFront = speedGrip(kSpeedGripFront, kSpeedGripBrakeFront);
    const double gripRear = speedGrip(kSpeedGripRear, kSpeedGripBrakeRear);

    const double sinkFade = Clamp01(s.speed * 0.5);
    const double noiseFade = Clamp01(0.05f * s.speed);
    int slidingFront = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        slidingFront += !IsRear(w) && FrontSliding(w) ? 1 : 0;
    // The rear follows once the front slides, which keeps the vehicle from spinning.
    const double rearRelief = (slidingFront >= FrontWheels()) ? 0.5 : 1.0;
    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        RetailTyreMaterial& m = wheel.material;
        const RetailWheelSurface& ground = surface[w];
        const double off = ground.offRoad, road = 1.0 - off;

        // Sinking into loose ground, and the unevenness of bumpy ground: it lowers the ground by its height and tilts
        // the contact by its slope (0x0052D5F3).
        const double bumps = ground.bumpAmplitude * p[kGroundNoise] * noiseFade * noiseFade * wheel.groundTime;
        double sink = ground.sinkDepth * sinkFade;
        V3 slope = {0.0, 1.0, 0.0};
        if (bumps >= 0.001f)
        {
            if (world.noise)
            {
                const V3 hub = Load(s.position) + Rotate(s.orientation, Load(wheel.hub));
                const auto noise = [&](double dx, double dz)
                { return static_cast<double>(world.noise(world.user, static_cast<float>(hub.x + dx), static_cast<float>(hub.z + dz))); };
                const double diagonal = noise(0.1f, 0.1f) - noise(-0.1f, -0.1f);
                const double cross = noise(-0.1f, 0.1f) - noise(0.1f, -0.1f);
                slope = Normalised({(cross - diagonal) * bumps, 0.4f, -(cross + diagonal) * bumps});
                sink += noise(0.0, 0.0);
            }
            sink = -Min(sink * bumps, 0.25);
        }
        else
        {
            sink *= -wheel.groundTime;
        }
        RotationFromUp(slope, m.normalTilt);
        m.heightOffset = static_cast<float>(static_cast<double>(wheel.bumpHeight) * wheel.groundTime + sink);

        const double grip = IsRear(w) ? gripRear : gripFront;
        const auto tyre = [&](int row) { return Axle(row, w) * road + Axle(row + kOffRoad, w) * off; };
        const auto build = [&](RetailFriction& f, int peak, int fadeRow, int slide, int gainSlow, int gainFast)
        {
            f.peak = static_cast<float>(tyre(peak) * grip * static_cast<float>(ground.peakGrip * s.slopeGrip) *
                                        (IsRear(w) ? rearRelief : 1.0));
            f.fade = static_cast<float>(tyre(fadeRow) * grip * f.peak);
            f.slide = static_cast<float>(tyre(slide) * grip * static_cast<float>(ground.slideGrip * s.slopeGrip));
            const double gain = Lerp(Axle(gainSlow, w), Axle(gainFast, w), fastRoad) * road +
                                Lerp(Axle(gainSlow + kOffRoad, w), Axle(gainFast + kOffRoad, w), fastOffRoad) * off;
            f.slideGain = static_cast<float>(gain * grip * static_cast<float>(ground.slideGain * s.slopeGrip));
            f.stiffness = static_cast<float>(Lerp(Axle(kTyreStiffnessFast, w), Axle(kTyreStiffnessSlow, w), slowStiffness));
        };
        build(m.longitudinal, kGripPeakLong, kGripFadeLong, kGripSlideLong, kSlideGainLongSlow, kSlideGainLongFast);
        build(m.lateral, kGripPeakLat, kGripFadeLat, kGripSlideLat, kSlideGainLatSlow, kSlideGainLatFast);

        m.referenceLoad = static_cast<float>(Lerp(Axle(kReferenceLoadFast, w), Axle(kReferenceLoadSlow, w), slowLoad));
        m.loadSensitivity = static_cast<float>(Axle(kLoadSensitivity, w));
        m.travel = static_cast<float>(Axle(kSpringTravel, w));
        m.compliance = static_cast<float>(Axle(kSpringCompliance, w));
        m.preload = static_cast<float>(Axle(kSpringPreload, w));
        m.compressDamping = static_cast<float>(Axle(kSpringDampCompress, w));
        m.reboundDamping = static_cast<float>(Axle(kSpringDampRebound, w));
        m.compressDampingLow = static_cast<float>(Axle(kSpringDampCompressLow, w));
        m.reboundDampingLow = static_cast<float>(Axle(kSpringDampReboundLow, w));
        m.maxAccel = static_cast<float>(Axle(kSpringMaxAccel, w));
    }
}

// The slip averages of the tachometer (0x00523AE0, 0x00523B60) always look at four wheels, so the rear wheel of a bike
// counts half and a second rear axle does not count
int Stepper::DrivenSlots() const
{
    return (p[kDrivenFront] > 0.5f ? 2 : 0) + (p[kDrivenRear] > 0.5f ? 2 : 0);
}

// Engine speed as heard and shown (0x005259F0): follows the road speed while the tyres grip
double Stepper::TachoTarget() const
{
    const double idle = p[kEngineIdleRpm], range = p[kEngineMaxRpm] - idle;
    const double engine = s.engineRpm;
    if (s.gear == 0)
        return engine;
    if (s.gear < 0 && p[kSilentReverse] > 0.5f)
        return idle;

    double road = engine;
    if (GroundedCount() > 0)
        road = s.speed / (DrivenRadius() * (kPi2 / 60.0)) * GearRatio(s.gear);
    double spin = 0.0;
    int driven = 0;
    for (int w = 0; w < s.wheelCount; ++w)
        if (Driven(w))
        {
            spin += w < 4 ? SlipRatio(w) : 0.0;
            ++driven;
        }
    spin = driven ? Clamp01(spin / DrivenSlots()) : 0.0;
    const double fast = Clamp01((s.speed - 5.0) * 0.1f);
    const double free = engine * (1.0 - fast) + (road * 0.34f + engine * 0.66f) * fast;
    const double clutch = ShiftClutch();
    const double rpm = (1.0 - clutch) * engine + clutch * (spin * free + (1.0 - spin) * road);
    return pow(Max(rpm - idle, 0.0) / range, p[kTachoCurve]) * range + idle;
}

void Stepper::UpdateTacho(double dt)
{
    s.tachoLimited = false;
    double compression = 0.0, spin = 0.0;
    int driven = 0, sliding = 0;
    for (int w = 0; w < s.wheelCount; ++w)
    {
        if (!Driven(w))
            continue;
        const RetailWheelState& wheel = s.wheels[w];
        ++driven;
        sliding += Sliding(w) ? 1 : 0;
        spin += w >= 4 ? 0.0 : Grounded(w) ? SlipRatio(w) : 1.0;
        if (wheel.compression != 0.0f)
            compression += static_cast<double>(wheel.compression) + wheel.bumpRough;
    }
    if (driven == 0)
        return;

    const double target = TachoTarget();
    double rpm = s.tachoRpm;
    if (rpm <= target)
    {
        const bool spinning = sliding >= (driven > 2 ? 2 : driven);
        const double rise = Min(target - rpm, p[spinning ? kTachoRiseSpinning : kTachoRise] * dt);
        s.tachoLimited = spinning && rpm > p[kTachoLimiter] * p[kEngineMaxRpm];
        if (s.tachoLimited)
            rpm -= p[kTachoLimiterDrop];
        rpm += rise;
    }
    else
    {
        rpm = target;
    }
    s.tachoRpm = static_cast<float>(rpm);

    const double load = Clamp01((s.engineRpm - p[kEngineIdleRpm]) / (p[kEngineMaxRpm] - p[kEngineIdleRpm]));
    s.displayRpm = static_cast<float>(s.tachoRpm - p[kTachoCompression] * (compression / driven) +
                                      (1.0 - 1.0 / (spin / DrivenSlots() + 1.0)) * p[kTachoSpin] +
                                      (1.0 - load) * p[kTachoAtIdle] + load * p[kTachoAtMax]);
    if (p[kSilentReverse] > 0.5f && (s.gear < 0 || (s.gear == 0 && s.forwardSpeed < -0.5f)))
        s.displayRpm = p[kEngineIdleRpm];
}

void Stepper::Rest(double dt) // 0x0070B5D0, 0x0070FC40
{
    const double motion = Length(Load(s.velocity)) + Length(Load(s.angularVelocity));
    s.unrest = static_cast<float>(Smooth(s.unrest, motion, 1.1f, dt));
    const V3 moved = Load(s.position) - Load(s.restPoint);
    if (Dot(moved, moved) > 0.04f)
    {
        s.restTime = 0.0f;
        Store(s.restPoint, Load(s.position));
    }
    else
        s.restTime = s.unrest > 0.4f ? 0.0f : static_cast<float>(s.restTime + dt);
}

void Stepper::PostStep(double dt)
{
    if (dozes)
        return;
    UpdateAxes();
    if (loose)
    {
        s.speed = static_cast<float>(Length(Load(s.velocity)));
        Rest(dt);
        return;
    }
    const V3 velocity = Load(s.velocity);
    s.speed = static_cast<float>(Length(velocity));
    s.forwardSpeed = static_cast<float>(Dot(velocity, Load(s.forward)));

    float height = 0.0f, normal[3] = {0.0f, 1.0f, 0.0f};
    if (world.below && world.below(world.user, s.position, &height, normal))
    {
        s.groundHeight = height;
        memcpy(s.groundNormal, normal, sizeof(normal));
    }

    const int grounded = GroundedCount();
    const bool landed = grounded > 0 && s.airTime > 0.0f;
    s.airTime = grounded ? 0.0f : static_cast<float>(s.airTime + dt);
    const double timeOffWheels = (grounded == s.wheelCount) ? s.partialAirTime : 0.0f;
    s.partialAirTime = (grounded == s.wheelCount) ? 0.0f : static_cast<float>(s.partialAirTime + dt);
    s.shuntTime = static_cast<float>(Max(0.0, s.shuntTime - dt));
    s.shuntBrakeTime = static_cast<float>(Max(0.0, s.shuntBrakeTime - dt));
    s.debrisWait = static_cast<float>(s.debrisWait - dt);
    s.sparkSlide = 0.0f;
    UpdateDirt(dt);
    s.hullFriction = !s.wrecked ? p[kBodyFriction] : s.wheelCount > 2 ? 0.75f : 1.5f;
    UpdateWreck(dt, landed, timeOffWheels);

    V3 smoothed = Load(s.smoothedGround);
    const V3 change = Load(s.groundNormal) - smoothed;
    smoothed = (Dot(change, change) < kTinyLoad) ? Load(s.groundNormal) : smoothed + change * SmoothFraction(1.1f, dt);
    Store(s.smoothedGround, Normalised(smoothed));

    // On its roof: ask for a reset after one second at rest or two in any case.
    const bool upsideDown = !s.wrecked && Dot(Load(s.up), Load(s.smoothedGround)) < 0.25;
    s.upsideDownTime = upsideDown ? static_cast<float>(s.upsideDownTime + dt) : 0.0f;
    s.resetWanted = (s.upsideDownTime > 1.0f && s.speed < 2.0f) || s.upsideDownTime > 2.0f;

    if (grounded > 0)
        RollAssist(dt);
    AirControl(dt);
    ShiftRiderWeight();
    UpdateMaterials();

    for (int w = 0; w < s.wheelCount; ++w)
    {
        RetailWheelState& wheel = s.wheels[w];
        wheel.groundTime = Grounded(w) ? static_cast<float>(Clamp01(wheel.groundTime + dt)) : 0.0f;
        wheel.lastShownCompression = wheel.shownCompression;
        wheel.shownCompression = wheel.compression != 0.0f ? wheel.compression + wheel.bumpRough : 0.0f;
        memcpy(wheel.weights, surface[w].weights, sizeof(wheel.weights));
    }
    s.brakePedal = static_cast<float>(BrakePedal());

    UpdateTacho(dt);

    // Seen by the next frame
    Store(s.frameAccel, (Load(s.velocity) - Load(s.lastVelocity)) * (1.0 / dt));
    memcpy(s.lastVelocity, s.velocity, sizeof(s.velocity));
    s.lastDrivePedal = static_cast<float>(DrivePedal());
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// Surfaces
// ---------------------------------------------------------------------------------------------------------
RetailWheelSurface MixRetailSurface(const float weights[kRetailSurfaceSlots], float wetness)
{
    // Rows by SP_* slot; the wet set is the dry one scaled (0x008E8E40).
    struct Row { float peak, slide, gain, drag, offRoad, amplitude, height, sink, dirt; };
    static const Row kRows[kRetailSurfaceSlots] = {
        {1.00f, 0.80f, 1.00f, 0.010f, 0.00f, 0.000f, 0.000f, 0.00f, 0.00f},
        {0.70f, 0.55f, 1.00f, 0.012f, 0.25f, 0.000f, 0.080f, 0.00f, 0.10f},
        {0.70f, 0.55f, 1.00f, 0.012f, 0.25f, 0.030f, 0.120f, 0.02f, 0.25f},
        {0.60f, 0.48f, 0.60f, 0.020f, 0.50f, 0.040f, 0.080f, 0.01f, 0.35f},
        {0.60f, 0.48f, 0.50f, 0.450f, 0.50f, 0.070f, 0.120f, 0.03f, 0.55f},
        {0.90f, 0.72f, 0.90f, 0.040f, 0.50f, 0.070f, 0.080f, 0.02f, 0.15f},
        {0.90f, 0.72f, 0.80f, 0.200f, 0.50f, 0.100f, 0.120f, 0.05f, 0.25f},
        {0.70f, 0.56f, 0.70f, 0.150f, 0.50f, 0.080f, 0.080f, 0.04f, 0.25f},
        {0.50f, 0.56f, 0.60f, 0.450f, 0.50f, 0.135f, 0.135f, 0.02f, 0.30f},
        {0.70f, 0.56f, 0.80f, 0.400f, 0.50f, 0.025f, 0.025f, 0.10f, 0.15f},
        {0.70f, 0.56f, 0.70f, 0.150f, 1.00f, 0.070f, 0.120f, 0.07f, 0.25f},
        {0.40f, 0.32f, 1.00f, 0.090f, 1.00f, 0.060f, 0.080f, 0.01f, 0.20f},
        {0.75f, 0.88f, 1.00f, 0.340f, 1.00f, 0.120f, 0.120f, 0.02f, 0.35f},
        {0.30f, 0.16f, 1.00f, 0.020f, 1.00f, 0.000f, 0.000f, 0.00f, 0.10f},
        {0.30f, 0.24f, 1.00f, 0.200f, 1.00f, 0.025f, 0.120f, 0.00f, 0.10f},
        {0.30f, 0.24f, 1.00f, 0.050f, 1.00f, 0.000f, 0.000f, 0.05f, 0.10f},
        {0.30f, 0.24f, 1.00f, 0.300f, 1.00f, 0.015f, 0.120f, 0.05f, 0.10f},
        {0.50f, 0.45f, 0.45f, 0.450f, 1.00f, 0.000f, 0.000f, 0.10f, 0.10f},
    };
    RetailWheelSurface out;
    double sum = 0.0;
    for (int i = 0; i < kRetailSurfaceSlots; ++i)
        sum += weights[i] > 0.0f ? weights[i] : 0.0f;
    if (!(sum > 1e-6))
    {
        const float road[kRetailSurfaceSlots] = {1.0f};
        return MixRetailSurface(road, wetness);
    }
    const double wet = Clamp01(wetness);
    double mix[9] = {};
    for (int i = 0; i < kRetailSurfaceSlots; ++i)
    {
        const double w = (weights[i] > 0.0f ? weights[i] : 0.0f) / sum;
        out.weights[i] = static_cast<float>(w);
        const Row& r = kRows[i];
        const float values[9] = {r.peak, r.slide, r.gain, r.drag, r.offRoad, r.amplitude, r.height, r.sink, r.dirt};
        for (int k = 0; k < 9; ++k)
            mix[k] += values[k] * w;
    }
    out.peakGrip = static_cast<float>(mix[0] * (1.0 - 0.10 * wet));
    out.slideGrip = static_cast<float>(mix[1] * (1.0 - 0.05 * wet));
    out.slideGain = static_cast<float>(mix[2] * (1.0 - 0.05 * wet));
    out.drag = static_cast<float>(mix[3]);
    out.offRoad = static_cast<float>(mix[4]);
    out.bumpAmplitude = static_cast<float>(mix[5]);
    out.bumpHeight = static_cast<float>(mix[6]);
    out.sinkDepth = static_cast<float>(mix[7]);
    out.dirt = static_cast<float>(mix[8] * (1.0 + 0.50 * wet));
    return out;
}

// ---------------------------------------------------------------------------------------------------------
// Public entry points
// ---------------------------------------------------------------------------------------------------------
void InitRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const float origin[3], float yaw)
{
    *state = RetailVehicleDynamics();
    if (!setup.params)
        return;
    const float* p = setup.params;
    state->wheelCount = setup.geometry.wheelCount;
    state->orientation[1] = static_cast<float>(sin(yaw * 0.5));
    state->orientation[3] = static_cast<float>(cos(yaw * 0.5));
    state->centreOfMass[1] = p[kComHeight];
    state->centreOfMass[2] = p[kComForward];
    state->engineRpm = p[kEngineIdleRpm];
    state->tachoRpm = state->displayRpm = p[kEngineIdleRpm];
    state->shiftOpen = p[kDownshiftTimes];
    state->shiftHold = p[kDownshiftTimes + 1];
    state->shiftClose = p[kDownshiftTimes + 2];
    state->sinceUpshift = state->sinceDownshift = 10.0f;

    const RetailVehicleInput idle;
    RetailWheelSurface road[kRetailMaxWheels];
    const RetailGround none;
    Stepper stepper(*state, setup, idle, road, none, 0, nullptr);
    stepper.PlaceMassAndHubs();
    Store(state->position, Load(origin) + Rotate(state->orientation, Load(state->centreOfMass)));
    state->takeOffHeight = state->position[1];
    state->hullFriction = p[kBodyFriction];
    stepper.UpdateAxes();
    stepper.UpdateMaterials();
    state->groundHeight = origin[1];
    state->ready = true;
}

float RetailPlacementHeight(const RetailVehicleSetup& setup)
{
    const float* p = setup.params;
    const RetailVehicleGeometry& g = setup.geometry;
    if (!p || g.wheelCount <= 0)
        return 0.0f;
    double sum = 0.0;
    for (int w = 0; w < g.wheelCount; ++w)
    {
        const int side = IsRetailRearWheel(w) ? 0 : 1; // The original swaps front and rear here
        const double travel = p[kSpringTravel + side];
        sum += travel - p[kSpringPreload + side] + (p[kTravelFront + side] + p[kRollRadiusFront + side] - travel) * 0.4f -
               (g.wheelHub[w][1] - p[kComHeight]);
    }
    return static_cast<float>(sum / g.wheelCount);
}

void PlaceRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const float ground[3], const float normal[3],
                        float yaw)
{
    InitRetailVehicle(state, setup, ground, yaw);
    if (!state->ready)
        return;
    Store(state->position, Load(ground) + V3{0.0, RetailPlacementHeight(setup), 0.0});
    state->takeOffHeight = state->position[1];

    // First the heading, then the shortest turn from up to the normal
    const V3 n = Normalised(Load(normal));
    const double w = sqrt(Max(0.5 * (1.0 + n.y), 1.0e-6)), x = 0.5 * n.z / w, z = -0.5 * n.x / w;
    const double sy = sin(yaw * 0.5), cy = cos(yaw * 0.5);
    state->orientation[0] = static_cast<float>(x * cy - z * sy);
    state->orientation[1] = static_cast<float>(w * sy);
    state->orientation[2] = static_cast<float>(x * sy + z * cy);
    state->orientation[3] = static_cast<float>(w * cy);
    Store(state->groundNormal, n);
    Store(state->smoothedGround, n);
    const RetailVehicleInput idle;
    const RetailWheelSurface road[kRetailMaxWheels];
    const RetailGround none;
    Stepper(*state, setup, idle, road, none, 0, nullptr).UpdateAxes();
}

bool FinishRetailLooseShape(RetailLooseShape* shape)
{
    RetailLooseShape& b = *shape;
    V3 lo = {1e9, 1e9, 1e9}, hi = {-1e9, -1e9, -1e9};
    double volume = 1e-4;
    const auto grow = [&](const V3& a)
    {
        lo = {Min(lo.x, a.x), Min(lo.y, a.y), Min(lo.z, a.z)};
        hi = {Max(hi.x, a.x), Max(hi.y, a.y), Max(hi.z, a.z)};
    };
    const auto corner = [](const RetailLooseShape::Box& box, int i)
    {
        const V3 c = Corner(i, Load(box.half));
        return Load(box.centre) + Load(box.axis[0]) * c.x + Load(box.axis[1]) * c.y + Load(box.axis[2]) * c.z;
    };
    for (int i = 0; i < b.boxCount; ++i)
    {
        for (int k = 0; k < 8; ++k)
            grow(corner(b.boxes[i], k));
        volume += 8.0 * b.boxes[i].half[0] * b.boxes[i].half[1] * b.boxes[i].half[2];
    }
    for (int i = 0; i < b.sphereCount; ++i)
    {
        const double r = b.spheres[i].radius;
        grow(Load(b.spheres[i].centre) - V3{r, r, r});
        grow(Load(b.spheres[i].centre) + V3{r, r, r});
        volume += 4.1762f * r * r * r;
    }
    if (b.boxCount + b.sphereCount == 0)
        return false;
    const V3 middle = (lo + hi) * 0.5;
    const V3 com = Length(middle) > 0.01f ? middle : V3{0.0, 0.0, 0.0};
    Store(b.centreOfMass, com);
    b.mass = static_cast<float>(volume * (volume > 1.0 ? b.density : 5.0));
    const double density = b.mass / volume;

    double inertia[9] = {}, reach = 0.01f;
    const auto add = [&](double mass, const V3& at)
    {
        const double d[3] = {at.x, at.y, at.z}, square = Dot(at, at);
        for (int i = 0; i < 3; ++i)
            for (int k = 0; k < 3; ++k)
                inertia[3 * i + k] += mass * ((i == k ? square : 0.0) - d[i] * d[k]);
    };
    for (int i = 0; i < b.boxCount; ++i)
    {
        const RetailLooseShape::Box& box = b.boxes[i];
        const double hx = box.half[0], hy = box.half[1], hz = box.half[2], mass = 8.0 * hx * hy * hz * density;
        const double own[3] = {mass * (hy * hy + hz * hz) / 3.0, mass * (hx * hx + hz * hz) / 3.0, mass * (hx * hx + hy * hy) / 3.0};
        for (int a = 0; a < 3; ++a)
            for (int k = 0; k < 9; ++k)
                inertia[k] += own[a] * box.axis[a][k / 3] * box.axis[a][k % 3];
        add(mass, Load(box.centre) - com);
        for (int k = 0; k < 8; ++k)
            reach = Max(reach, Length(corner(box, k) - middle));
    }
    for (int i = 0; i < b.sphereCount; ++i)
    {
        const double r = b.spheres[i].radius, mass = 4.18879f * r * r * r * density;
        for (int k = 0; k < 3; ++k)
            inertia[4 * k] += 0.4 * mass * r * r;
        add(mass, Load(b.spheres[i].centre) - com);
        reach = Max(reach, Length(Load(b.spheres[i].centre) - middle) + r);
    }
    b.boundingRadius = static_cast<float>(reach);
    return Invert3x3(inertia, b.inverseInertia);
}

void InitRetailLoose(RetailVehicleDynamics* state, const RetailLooseShape& shape, const float origin[3],
                     const float orientation[4], bool spawned)
{
    *state = RetailVehicleDynamics();
    RetailVehicleDynamics& s = *state;
    s.playerControlled = false;
    std::copy(orientation, orientation + 4, s.orientation);
    std::copy(shape.centreOfMass, shape.centreOfMass + 3, s.centreOfMass);
    std::copy(shape.centreOfMass, shape.centreOfMass + 3, s.appliedCentreOfMass);
    std::copy(shape.inverseInertia, shape.inverseInertia + 9, s.inverseInertia);
    std::copy(shape.inverseInertia, shape.inverseInertia + 9, s.inverseImpactInertia);
    s.mass = shape.mass;
    s.inverseMass = 1.0f / shape.mass;
    s.boundingRadius = shape.boundingRadius;
    Store(s.position, Load(origin) + Rotate(s.orientation, Load(s.centreOfMass)));
    std::copy(s.position, s.position + 3, s.restPoint);
    s.frozen = 0.1f;
    s.restTime = spawned ? 0.0f : 1000.0f;
    const RetailVehicleInput idle;
    const RetailGround none;
    RetailVehicleSetup setup;
    setup.loose = &shape;
    Stepper(s, setup, idle, nullptr, none, 0, nullptr).UpdateAxes();
    s.ready = true;
}

void SetRetailLooseSaving(bool on)
{
    looseSaving = on;
}

bool RetailLooseSaving()
{
    return looseSaving;
}

const RetailStepWork& RetailWorkDone()
{
    return work;
}

bool RetailStormForce(const RetailStorm& storm, const float position[3], float bodyRadius, float mass, float out[3])
{
    const float x = position[0] - storm.at[0], y = position[1] - storm.at[1], z = position[2] - storm.at[2];
    const float reach = storm.radius + bodyRadius, flat = x * x + z * z;
    if (flat >= reach * reach)
        return false;
    const float length = std::sqrt(flat + y * y), scale = length > 1e-4f ? 1.0f / length : 0.0f;
    const float n[3] = {x * scale, y * scale, z * scale};
    const float low = std::min(std::max(1.0f - std::fabs(y) * 0.25f / storm.radius, 0.0f), 1.0f);
    const float away = 1.0f - 1.2f * low;
    const float share[3] = {away * n[0] - 0.25f * n[2], away * n[1] + 0.15f, away * n[2] + 0.25f * n[0]};
    const float size = std::sqrt(share[0] * share[0] + share[1] * share[1] + share[2] * share[2]) * storm.force;
    const float most = 150.0f * mass; // 0x00710E30
    const float force = size > most ? storm.force * most / size : storm.force;
    for (int k = 0; k < 3; ++k)
        out[k] = share[k] * force;
    return true;
}

bool RetailLooseSleeps(const RetailVehicleDynamics& state)
{
    // 2 s as in the original (0x0070B5D0); clearly calm, a piece need not wait that long
    return state.restTime >= 2.0f || (state.restTime >= 0.5f && state.unrest < 0.1f);
}

namespace
{

// Whether two vehicles can touch within `dt`
bool CanMeet(const RetailVehicleDynamics& a, const RetailVehicleDynamics& b, double dt)
{
    const double reach = a.boundingRadius + b.boundingRadius + (Length(Load(a.velocity)) + Length(Load(b.velocity))) * dt + 1.0;
    const V3 apart = Load(a.position) - Load(b.position);
    return Dot(apart, apart) < reach * reach;
}

} // namespace

void StepRetailVehicles(const RetailVehicleStep* steps, int count, float dt)
{
    if (!(dt > 0.0f))
        return;
    for (int i = 0; i < count; ++i)
        steps[i].state->touchCount = steps[i].state->brokenCount = 0;
    // Only vehicles near each other are solved together. The memory is taken once and kept.
    static std::vector<int> group;
    static std::vector<Stepper> together;
    static std::vector<std::unique_ptr<Scratch>> scratch;
    if (group.capacity() == 0u)
    {
        group.reserve(64u);
        together.reserve(64u);
        triangleStore.reserve(512u);
        scratch.reserve(64u);
        while (scratch.size() < 12u) // 27 KiB each; more only when a pile of pieces needs them, one by one
            scratch.push_back(std::make_unique<Scratch>());
    }
    group.resize(static_cast<size_t>(count));
    for (int i = 0; i < count; ++i)
        group[i] = i;
    // Not from the original: a loose object often is long and flat, and its sphere reaches vehicles and piles it cannot touch. So
    // upright boxes have to meet as well where one of the two is loose; that of a vehicle is the one around its sphere.
    struct Reach
    {
        float low[3], high[3];
    };
    static std::vector<Reach> reach;
    const auto boxesMeet = [&](int i, int k)
    {
        if (!looseSaving || !(steps[i].setup->loose || steps[k].setup->loose))
            return true;
        const Reach &a = reach[static_cast<size_t>(i)], &b = reach[static_cast<size_t>(k)];
        return a.low[0] < b.high[0] && b.low[0] < a.high[0] && a.low[1] < b.high[1] && b.low[1] < a.high[1] &&
               a.low[2] < b.high[2] && b.low[2] < a.high[2];
    };
    if (looseSaving)
    {
        reach.resize(static_cast<size_t>(count));
        for (int i = 0; i < count; ++i)
        {
            const RetailVehicleDynamics& s = *steps[i].state;
            Reach& box = reach[static_cast<size_t>(i)];
            const double way = Length(Load(s.velocity)) * dt + 0.1; // a little: what is pushed gets faster within the step
            if (steps[i].setup->loose && s.ready)
            {
                Stepper body(*steps[i].state, *steps[i].setup, steps[i].input, nullptr, *steps[i].ground, 0, nullptr);
                body.FindExtent(way + Length(Load(s.angularVelocity)) * s.boundingRadius * dt);
                body.Extent(box.low, box.high);
                continue;
            }
            const float size = static_cast<float>(s.boundingRadius + way);
            for (int k = 0; k < 3; ++k)
            {
                box.low[k] = s.position[k] - size;
                box.high[k] = s.position[k] + size;
            }
        }
    }
    for (int i = 0; i < count; ++i)
        for (int k = 0; k < i; ++k)
            if (group[i] != group[k] && steps[i].state->ready && steps[k].state->ready &&
                CanMeet(*steps[i].state, *steps[k].state, dt) && boxesMeet(i, k))
            {
                const int from = std::max(group[i], group[k]), to = std::min(group[i], group[k]);
                std::replace(group.begin(), group.end(), from, to);
            }

    for (int g = 0; g < count; ++g)
    {
        const size_t size = static_cast<size_t>(std::count(group.begin(), group.end(), g));
        bool awake = false;
        for (int i = g; i < count && !awake; ++i)
            awake = group[i] == g && !(steps[i].setup->loose && RetailLooseSleeps(*steps[i].state));
        if (!awake)
            continue;
        together.clear();
        triangleStore.clear();
        together.reserve(size);
        for (int i = g; i < count; ++i)
        {
            const RetailVehicleStep& step = steps[i];
            if (group[i] != g || !step.state->ready)
                continue;
            if (scratch.size() == together.size())
                scratch.push_back(std::make_unique<Scratch>());
            together.emplace_back(*step.state, *step.setup, step.input, step.surfaces, *step.ground, step.id,
                                  scratch[together.size()].get());
            if (step.setup->loose && step.state->frozen < 0.0f && RetailLooseSleeps(*step.state))
                together.back().LieDown();
        }
        for (Stepper& vehicle : together)
        {
            vehicle.GatherTriangles(dt);
            work.bodies += !vehicle.Dozes();
            work.loose += vehicle.IsLoose() && !vehicle.Dozes();
        }
        work.triangles += static_cast<uint32_t>(triangleStore.size());
        for (Stepper& vehicle : together)
            if (!vehicle.IsLoose())
                vehicle.PreStep(dt);
        Stepper::Integrate(together.data(), static_cast<int>(together.size()), dt);
        for (Stepper& vehicle : together)
            vehicle.PostStep(dt);
    }
}

void StepRetailVehicle(RetailVehicleDynamics* state, const RetailVehicleSetup& setup, const RetailVehicleInput& input,
                       const RetailWheelSurface* surfaces, const RetailGround& ground, float dt)
{
    const RetailVehicleStep step = {state, &setup, input, surfaces, &ground, 0};
    StepRetailVehicles(&step, 1, dt);
}

void RetailVehicleBox(const RetailVehicleSetup& setup, bool outer, const float origin[3], const float left[3],
                      const float up[3], const float forward[3], RetailObstacle* out)
{
    const float* box = outer ? setup.geometry.outerCentre : setup.geometry.hullCentre;
    const float* half = outer ? setup.geometry.outerHalfExtents : setup.geometry.hullHalfExtents;
    const V3 l = Load(left), u = Load(up), f = Load(forward);
    Store(out->centre, Load(origin) + l * box[0] + u * (static_cast<double>(box[1]) - setup.params[kHullDrop]) + f * box[2]);
    for (int k = 0; k < 3; ++k)
    {
        out->axis[0][k] = left[k];
        out->axis[1][k] = up[k];
        out->axis[2][k] = forward[k];
        out->half[k] = half[k];
    }
}

void ShuntRetailVehicle(RetailVehicleDynamics* state, const float contact[3], bool isTraffic)
{
    state->shuntTime = 2.0f;
    if (Dot(Load(contact) - Load(state->position), Load(state->forward)) <= 0.25)
        return;
    state->shuntBrakeTime = isTraffic ? 5.0f : 1.0f;
    if (isTraffic)
        state->shuntTime = 6.0f;
}

void ClearRetailHit(RetailVehicleDynamics* state)
{
    state->hitSlide = 0.0f;
    Store(state->hitVector, {0, 0, 0});
}

RetailVehicleInput FollowRetailTarget(RetailVehicleDynamics* state)
{
    RetailVehicleDynamics& s = *state;
    RetailVehicleInput in;
    if (!s.following)
    {
        s.followLastSpeed = s.followPedal = 0.0f;
        return in;
    }
    const V3 up = Load(s.up), velocity = Load(s.velocity);
    const V3 aim = Rotate(s.followOrientation, {0, 0, 1}), aimLeft = Rotate(s.followOrientation, {1, 0, 0});
    const V3 offset = Load(s.followPosition) - Load(s.position);
    in.steer = static_cast<float>(Clamp(10.0 * Dot(up, Cross(aim, Load(s.forward))) + 2.0 * Dot(up, Load(s.angularVelocity)) -
                                            (0.5 * Dot(aimLeft, offset) - 0.1f * Dot(aimLeft, velocity)),
                                        -1.0, 1.0));

    double turning = 0.0; // Mean tread speed (0x005257B0)
    for (int w = 0; w < s.wheelCount; ++w)
        if (fabs(s.wheels[w].jointSpeed) >= 0.05f)
            turning += s.wheels[w].jointSpeed;
    const float speed = static_cast<float>(turning / s.wheelCount);
    const double wanted = static_cast<float>(Dot(aim, Load(s.followVelocity)));
    const double error = (1.0 - fabs(in.steer) * 0.25) * wanted * 1.05f - speed;
    const double gained = static_cast<double>(speed) - s.followLastSpeed;
    double pedal = 0.0;
    if (error > 0.01f)
    {
        // Scale the last pedal by how much of the error it would have closed
        if (s.followPedal > 0.01f)
            pedal = (gained >= 0.01f) ? error / gained * s.followPedal : s.followPedal * 2.0;
        else
            pedal = 0.1f * error;
        pedal = Clamp01(pedal);
        in.throttle = static_cast<float>(pedal);
    }
    else if (error < -1.0)
    {
        if (s.followPedal < -0.01f)
            pedal = (gained < -0.01f) ? error / gained * s.followPedal : s.followPedal * 2.0;
        else
            pedal = error * 0.02f;
        pedal = Clamp(pedal, -1.0, 0.0);
        in.brake = static_cast<float>(-pedal);
    }
    s.followLastSpeed = speed;
    s.followPedal = static_cast<float>(pedal);
    return in;
}

void RetailVehicleOrigin(const RetailVehicleDynamics& state, float out[3])
{
    Store(out, Load(state.position) - Rotate(state.orientation, Load(state.appliedCentreOfMass)));
}

} // namespace fuelgx
