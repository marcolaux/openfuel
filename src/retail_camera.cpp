// The player camera of retail FUEL. Addresses are those of the original functions; see include/fuelgx/retail_camera.h.
//
// Double intermediates and float storage, like the original x87 code.
#include "fuelgx/retail_camera.h"

#include <math.h>

#include <algorithm>

namespace fuelgx
{
namespace
{

constexpr double kPi = 3.14159265358979323846;
constexpr double kDegToRad = 0.0174533;
constexpr double kTiny = 1e-6;
constexpr double kScale = 1.5; // Size of a vehicle for this camera; a person has 1

struct V3
{
    double x = 0.0, y = 0.0, z = 0.0;
};

struct Quat
{
    double x = 0.0, y = 0.0, z = 0.0, w = 1.0;
};

V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator-(const V3& a) { return {-a.x, -a.y, -a.z}; }
V3 operator*(const V3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
double Length(const V3& a) { return sqrt(Dot(a, a)); }
double Clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }

V3 Load(const float v[3]) { return {v[0], v[1], v[2]}; }
void Store(float out[3], const V3& v)
{
    out[0] = static_cast<float>(v.x);
    out[1] = static_cast<float>(v.y);
    out[2] = static_cast<float>(v.z);
}

constexpr V3 kUp = {0.0, 1.0, 0.0};

// 0x00410050; false and unchanged for a zero vector.
bool Normalize(V3* v)
{
    const double lengthSq = Dot(*v, *v);
    if (lengthSq < kTiny)
        return false;
    *v = *v * (1.0 / sqrt(lengthSq));
    return true;
}

V3 Normalized(V3 v)
{
    Normalize(&v);
    return v;
}

// Horizontal unit vector (0x0040FC80).
V3 Flat(const V3& v)
{
    const double lengthSq = v.x * v.x + v.z * v.z;
    if (lengthSq < kTiny)
        return v;
    const double s = 1.0 / sqrt(lengthSq);
    return {v.x * s, 0.0, v.z * s};
}

// The part of `v` perpendicular to `axis` (0x00402130).
V3 Perpendicular(const V3& v, V3 axis)
{
    return Normalize(&axis) ? v - axis * Dot(axis, v) : v;
}

// Removes the part of `v` that points against `push` (0x00402080).
V3 WithoutOpposing(const V3& v, V3 push)
{
    if (!Normalize(&push))
        return v;
    const double along = Dot(push, v);
    return along < 0.0 ? v - push * along : v;
}

V3 Rotate(const Quat& q, const V3& v)
{
    const V3 u = {q.x, q.y, q.z};
    const V3 t = Cross(u, v) * 2.0;
    return v + t * q.w + Cross(u, t);
}

Quat AxisAngle(const V3& axis, double angle)
{
    const V3 v = axis * sin(angle * 0.5);
    return {v.x, v.y, v.z, cos(angle * 0.5)};
}

// Shortest rotation from `from` to `to` (0x006443A0).
Quat RotationBetween(V3 from, V3 to)
{
    if (Length(from) < kTiny || Length(to) < kTiny)
        return {};
    from = from * (1.0 / Length(from));
    to = to * (1.0 / Length(to));
    const double cosine = Dot(from, to);
    V3 half = Normalized(from + to);
    if (cosine < -0.999999)
        half = Normalized(Cross(from, fabs(from.x) < 0.7 ? V3{1.0, 0.0, 0.0} : V3{0.0, 0.0, 1.0}));
    const V3 v = Cross(from, half);
    const double lengthSq = Dot(v, v);
    if (lengthSq < kTiny)
        return {};
    return {v.x, v.y, v.z, sqrt(Clamp(1.0 - lengthSq, 0.0, 1.0))};
}

// Part `t` of a rotation (0x00644E00).
Quat PartialRotation(const Quat& q, double t)
{
    if (q.w * q.w >= 0.999999)
        return q;
    const double half = acos(Clamp(q.w, -1.0, 1.0)) * t;
    const double s = sin(half) / sqrt(1.0 - q.w * q.w);
    return {q.x * s, q.y * s, q.z * s, cos(half)};
}

double SmoothFactor(double rate, double dt)
{
    return 1.0 - 1.0 / pow(rate, dt * 30.30303);
}

// 0x004100B0: closes the gap to `target` by 1 - rate^(-30.3 dt).
float Smooth(float current, double target, double rate, double dt)
{
    const double gap = target - current;
    if (fabs(gap) < kTiny)
        return static_cast<float>(target);
    return static_cast<float>(current + gap * SmoothFactor(rate, dt));
}

// 0x0040FB70
void Smooth(float current[3], const V3& target, double rate, double dt)
{
    const V3 from = Load(current);
    const V3 gap = target - from;
    Store(current, Dot(gap, gap) < kTiny ? target : from + gap * SmoothFactor(rate, dt));
}

// One value of a view's block; the order is documented in docs/RETAIL_CAMERA.md.
enum Tuning : int
{
    kDistance = 0,     // Hood: forward offset of the eye
    kPivotForward = 1,
    kSide = 2,
    kHeight = 3,
    kPivotBack = 4, // Against the tilt of the vehicle
    kPitchDeg = 5,
    kFovRest = 6,
    kFovFast = 7,
    kFovBoost = 8,
    kNear = 9,
    kShakeGain = 10, // Hood: gain of the spring; others: share of the ground clearance term
    kPullGrip = 11,
    kPullSlide = 12,
    kRollIn = 13, kRollOut = 14, kRollGain = 15,
    kForeIn = 16, kForeOut = 17, kForeGainAccel = 18, kForeGainBrake = 19,
    kUpIn = 20, kUpOut = 21, kUpGainUp = 22, kUpGainDown = 23,
    kSideIn = 24, kSideOut = 25, kSideGain = 26,
    kPitchIn = 27, kPitchOut = 28, kPitchGainBrake = 29, kPitchGainAccel = 30,
};

class Stepper
{
public:
    Stepper(RetailCameraState& state, const float* params, const RetailCameraVehicle& vehicle,
            const RetailCameraWorld& world, double dt)
        : s(state), p(params), car(vehicle), w(world), dt(dt)
    {
    }

    void Run(double lookX, double lookY);

private:
    double View(Tuning t) const { return p[407 + 33 * (static_cast<int>(s.view) - 1) + t]; }
    bool Chase() const { return s.view != RetailCameraView::Hood; }
    double Ground(const V3& relative, bool* onObject = nullptr) const
    {
        float at[3];
        Store(at, relative + base);
        bool object = false;
        const double height = w.groundHeight ? w.groundHeight(w.user, at, &object) : -10000.0;
        if (onObject)
            *onObject = object;
        return height;
    }
    double Random()
    {
        uint32_t x = s.randomState;
        x ^= x << 13;
        x ^= x >> 17;
        x ^= x << 5;
        s.randomState = x;
        return (x & 0xFFFFFFu) / 16777216.0;
    }

    void ReadVehicle();
    void LookAlongSlope();
    V3 Pivot();
    V3 Arm(const V3& pivot, double lookX, double lookY);
    V3 StickLook(V3 arm, double lookX, double lookY);
    V3 PullBehind(const V3& arm);
    V3 TrailVelocity(const V3& arm);
    V3 HoldLength(const V3& arm);
    V3 Collide(const V3& pivot, const V3& arm);
    bool PushOut(V3* centre, double sphereRadius);
    V3 Lean(V3 pivot, const V3& arm);
    void Lag(float* value, double input, Tuning in, Tuning out, double scale = 1.0);
    void Landing(const V3& base);
    void HoodView();
    void HoodSpring();
    void SurfaceShake();

    RetailCameraState& s;
    const float* p;
    const RetailCameraVehicle& car;
    const RetailCameraWorld& w;
    const double dt;

    bool snap = false;
    bool turned = false;                     // Changed between forward and reverse in this frame
    Quat rotation;
    V3 base;                                 // Centre of mass; all other points are relative to it
    V3 velocity, up;
    V3 bodyForward, bodySide;                // As built
    V3 forward, side, flatForward, flatSide; // Turned round in reverse
    Quat headingChange;
    double speed = 0.0;
    double radius = 0.0;                     // Length of the arm
    double pitch = 0.0;                      // Its elevation
    V3 behind;                               // Where the arm wants to point
    V3 eye, target;
    double roll = 0.0;
};

// 0x00402930
void Stepper::ReadVehicle()
{
    rotation = {car.orientation[0], car.orientation[1], car.orientation[2], car.orientation[3]};
    base = Load(car.position);
    velocity = Load(car.velocity);
    speed = Length(velocity);
    bodyForward = Rotate(rotation, {0.0, 0.0, 1.0});
    bodySide = Rotate(rotation, {1.0, 0.0, 0.0});
    up = Rotate(rotation, kUp);

    if (snap)
        s.forward = true;
    if (Chase())
    {
        const double along = Dot(bodyForward, velocity);
        turned = s.forward ? (car.gear < 0 && along < 0.0) : (car.gear > 0 && along > 0.0);
        if (turned)
            s.forward = !s.forward;
    }

    const double turn = Chase() && !s.forward ? -1.0 : 1.0;
    forward = bodyForward * turn;
    side = bodySide * turn;
    flatForward = Flat(forward);
    flatSide = Flat(side);

    if (!snap && !turned)
        headingChange = RotationBetween(Load(s.lastFlatForward), flatForward);
    Store(s.lastFlatForward, flatForward);

    if (Chase() && !turned)
        LookAlongSlope();

    radius = (View(kDistance) + View(kPivotForward) - 0.33) * kScale;
    pitch = Clamp(asin(Clamp(forward.y, -1.0, 1.0)) + View(kPitchDeg) * kDegToRad, -1.0, 1.0);
    behind = Normalized(-forward);
}

// Tilts the view towards the mean slope of the next 60 m, on terrain only.
void Stepper::LookAlongSlope()
{
    const V3 start = bodyForward * View(kPivotForward) + kUp;
    bool onObject = false;
    const double here = Ground(start, &onObject);
    if (onObject)
        return;
    double slope = 0.0;
    for (const double distance : {15.0, 30.0, 60.0})
        slope += (Ground(start + forward * distance) - here) / distance;
    slope = std::max(slope * 0.333, -2.0);
    const V3 flat = Flat(forward);
    forward = Normalized(forward + Normalized({flat.x, slope, flat.z}));
}

// 0x00404B10
V3 Stepper::Pivot()
{
    const V3 upright = Normalized(up - flatSide * Dot(up, flatSide));
    const V3 offset = upright * ((View(kHeight) + 1.0) * kScale);
    if (snap)
        Store(s.upOffset, offset);
    else
        Smooth(s.upOffset, offset, 1.05, dt);
    const double back = Clamp(up.y, 0.0, 1.0) * View(kPivotBack);
    return Load(s.upOffset) + bodyForward * View(kPivotForward) - V3{up.x, 0.0, up.z} * back;
}

// 0x00404C90
V3 Stepper::StickLook(V3 arm, double lookX, double lookY)
{
    if (snap)
    {
        s.stick[0] = s.stick[1] = 0.0f;
        s.limitUp = s.limitDown = 0.0f;
        s.holdTime = 0.0f;
        Store(s.smoothPush, {});
    }
    else
    {
        double x = -lookX, y = -lookY;
        if (s.limitDown > 0.0f)
            y = std::max(y, 0.0);
        if (s.limitUp > 0.0f)
            y = std::min(y, 0.0);
        s.limitDown = static_cast<float>(s.limitDown - dt);
        s.limitUp = static_cast<float>(s.limitUp - dt);
        s.stick[0] = Smooth(s.stick[0], x, 2.0, dt);
        s.stick[1] = Smooth(s.stick[1], y, 2.0, dt);
    }

    const V3 direction = Normalized(arm);
    const V3 across = Normalized(Cross(direction, kUp));
    const V3 down = Normalized(Cross(direction, across));
    const double step = Length(arm) * (15.0 * kScale * dt) / radius;
    V3 move = across * (-cos(fabs(direction.y)) * s.stick[0] * step);
    if (s.stick[1] > 0.0f ? direction.y > -0.9 : direction.y < 0.9)
        move = move + down * (s.stick[1] * step);
    move = Perpendicular(WithoutOpposing(move, Load(s.smoothPush)), arm);
    arm = arm + move;

    if (fabs(s.stick[0]) > 0.01 || fabs(s.stick[1]) > 0.01)
        s.holdTime = 1e13f;
    if (s.holdTime > 0.0f && speed > 1.0)
        s.holdTime = std::min(s.holdTime, 1.0f); // Swings back a second after the stick is released
    s.follow = s.holdTime > 0.0f ? 0.0f : 1.0f;
    s.holdTime = s.holdTime > 0.0f ? static_cast<float>(s.holdTime - dt) : static_cast<float>(-dt);
    return arm;
}

// Swings the arm behind the vehicle in proportion to the angle (0x00405440).
V3 Stepper::PullBehind(const V3& arm)
{
    const V3 wanted = behind * Length(arm);
    V3 gap = Perpendicular(wanted - arm, arm) * 2.0;
    const double limit = 5.0 * kScale;
    if (Length(gap) > limit)
        gap = Normalized(gap) * limit;
    if (Dot(arm, wanted) < 0.0)
    {
        const V3 n = Normalized(Cross(wanted, kUp));
        const double sign = Dot(arm, n) > 0.0 ? kScale : -kScale;
        gap = Perpendicular({gap.x + sign * n.x, 0.0, gap.z + sign * n.z}, arm);
        if (Length(gap) < limit)
            gap = Normalized(gap) * limit;
    }
    const double strength = Clamp((speed - 2.0) * 0.1, 0.0, 1.0) * View(car.sliding ? kPullSlide : kPullGrip) * s.follow;
    s.pull = strength > s.pull ? Smooth(s.pull, strength, 1.1, dt) : static_cast<float>(strength);
    const V3 vertical = Normalized(Cross(Cross(arm, kUp), arm));
    const V3 climb = vertical * Dot(gap, vertical);
    return arm + (climb + (gap - climb) * 5.0) * (s.pull * dt);
}

// The eye stays behind while the pivot moves on (0x004091E0).
V3 Stepper::TrailVelocity(const V3& arm)
{
    s.trail = Smooth(s.trail, 0.33 * s.follow, 1.05, dt);
    if (snap || pitch == 0.0)
        s.pitchFollow = true;
    else if (s.follow < 0.5f)
        s.pitchFollow = false;

    V3 move;
    if (speed > kTiny)
        move = V3{velocity.x, 0.0, velocity.z} * (std::max(speed - 0.1, 0.0) / speed * dt * s.trail);
    if (Dot(move, arm) < 0.0 && pitch != 0.0 && s.pitchFollow && Length(move) < 0.1)
        move = move + Normalized({-arm.x, 0.0, -arm.z}) * (2.0 * dt * s.trail);
    if (Dot(move, arm) > 0.0)
    {
        // Driving towards the eye: pass it on the side.
        const double length = Length(move);
        const V3 sideways = Perpendicular(move, arm);
        move = (Length(sideways) > 1e-4 ? Flat(sideways) : bodySide) * length;
    }
    else
    {
        const V3 axis = Normalized(Cross(kUp, arm));
        move = Perpendicular(Rotate(AxisAngle(axis, pitch), move), arm);
    }
    return arm - move;
}

// 0x00405800
V3 Stepper::HoldLength(const V3& arm)
{
    if (snap)
        s.keepLength = false;
    const double length = Length(arm);
    double wanted = radius;
    if (arm.y < 0.0)
        wanted *= length / std::max(sqrt(arm.x * arm.x + arm.z * arm.z), kTiny);
    V3 result = arm;
    if (length > kTiny && (s.keepLength || radius < length))
        result = arm + WithoutOpposing(arm * (wanted / length - 1.0), Load(s.smoothPush));
    if (speed > kScale || fabs(s.stick[0]) + fabs(s.stick[1]) > 0.01)
        s.keepLength = true;
    return result;
}

// Moves `centre` out of the objects it touches and stores the direction in +0x187C; false without contact.
bool Stepper::PushOut(V3* centre, double sphereRadius)
{
    RetailCameraContact contacts[16];
    float at[3];
    Store(at, *centre);
    const int count = w.contacts ? w.contacts(w.user, at, static_cast<float>(sphereRadius), contacts, 16) : 0;
    if (count <= 0)
        return false;
    const V3 start = *centre;
    for (int i = 0; i < count; ++i)
    {
        V3 d = Load(contacts[i].point) - *centre;
        Normalize(&d);
        const double facing = Dot(d, Load(contacts[i].normal));
        const double depth = sphereRadius - contacts[i].distance;
        if (facing < 0.0 && depth > 0.0)
            *centre = *centre + d * (facing * depth);
    }
    V3 push = *centre - start;
    const double length = Length(push);
    Store(s.push, length > 1e-7 ? push * (1.0 / length) : V3{});
    return true;
}

// Moves a sphere of 1.2 m along with the eye and keeps it out of solid objects (0x00406490).
V3 Stepper::Collide(const V3& pivot, const V3& arm)
{
    const double sphereRadius = 0.8 * kScale;
    const V3 origin = base + pivot + kUp * (0.5 * kScale);
    const V3 goal = origin + arm;
    if (snap)
    {
        Store(s.sphere, goal);
        s.sphereTime = 100.0f;
    }
    const V3 step = goal - Load(s.sphere);
    const double distance = Length(step);
    const int count = distance < 10.0 * sphereRadius ? std::min(5, static_cast<int>(distance / (sphereRadius * 0.5)) + 1) : 1;
    V3 centre = Load(s.sphere);
    bool pushed = false;
    for (int i = 0; i < count; ++i)
    {
        centre = centre + step * (1.0 / count);
        for (int k = 0; k < 10; ++k)
        {
            const V3 before = centre;
            if (!PushOut(&centre, sphereRadius))
                break;
            const double moved = Length(centre - before);
            pushed = pushed || moved > 0.0;
            if (moved <= 0.02)
                break;
        }
    }
    Store(s.sphere, centre);

    s.sphereTime = static_cast<float>(s.sphereTime + dt);
    if (s.sphereTime > 0.05f)
    {
        s.sphereTime = 0.0f;
        Store(s.push, {});
        V3 probe = centre;
        if (PushOut(&probe, sphereRadius * 1.1))
            s.keepLength = false;
    }
    const V3 push = Load(s.push);
    if (Length(push) <= 0.1)
        Store(s.smoothPush, push);
    else
        Smooth(s.smoothPush, push, 1.5, dt);
    if (push.y < -0.707)
        s.limitDown = 0.33f;
    if (push.y > 0.707)
    {
        s.limitUp = 0.33f;
        s.hardArm = true;
    }
    if (Dot(Normalized(arm), push) > 0.33)
        s.hardArm = true;
    return pushed ? centre - origin : arm;
}

// 0x00409870
V3 Stepper::Arm(const V3& pivot, double lookX, double lookY)
{
    V3 arm = Load(s.arm);
    if (snap)
    {
        const V3 axis = Normalized(Cross(forward, up));
        arm = Rotate(AxisAngle(axis, pitch), behind * radius);
        s.trail = s.follow = s.pull = 1.0f;
    }
    arm = StickLook(arm, lookX, lookY);
    arm = PullBehind(arm);
    arm = TrailVelocity(arm);
    arm = Rotate(PartialRotation(headingChange, Clamp(1.0 - s.trail / 0.33, 0.0, 1.0)), arm);
    arm = HoldLength(arm);

    // 0x00409630
    const double length = Length(arm);
    const double elevation = asin(Clamp(arm.y / std::max(length, kTiny), -1.0, 1.0));
    const double limited = Clamp(elevation, -1.0, 0.95);
    if (limited != elevation)
        arm = Flat(arm) * (cos(limited) * length) + kUp * (sin(limited) * length);

    arm = Collide(pivot, arm);

    // 0x00405A20
    const double stretched = Length(arm);
    if (stretched > 2.0 * radius)
        arm = arm * (2.0 * radius / stretched);
    if (stretched > 1.25 * radius)
        s.limitUp = 0.5f;

    arm.y = std::max(arm.y, Ground(pivot + arm) - (base.y + pivot.y) + 0.5);
    Store(s.arm, arm);
    return arm + kUp * (0.5 * kScale);
}

// Follows `input` with one rate while it builds up and another while it falls back.
void Stepper::Lag(float* value, double input, Tuning in, Tuning out, double scale)
{
    const double rate = fabs(input) > fabs(*value) ? View(in) : View(out);
    *value = Smooth(*value, input, 1.0 + rate * scale, dt);
}

// Sway of the pivot from the vehicle's acceleration (0x00404290).
V3 Stepper::Lean(V3 pivot, const V3& arm)
{
    if (snap)
        s.leanRoll = s.leanPitch = s.leanSide = s.leanUp = s.leanFore = s.yawLag = 0.0f;
    V3 across = Cross(arm, kUp);
    if (!Normalize(&across))
        across = {1.0, 0.0, 0.0};
    const V3 accel = Load(car.frameAccel);
    const double fore = Dot(accel, bodyForward);

    Lag(&s.leanRoll, -Dot(accel, bodySide), kRollIn, kRollOut);
    roll += s.leanRoll * View(kRollGain);
    Lag(&s.leanFore, fore, kForeIn, kForeOut);
    Lag(&s.leanUp, accel.y, kUpIn, kUpOut);
    s.yawLag = Smooth(s.yawLag, car.angularVelocity[1], 1.1, dt);
    const double swing = s.yawLag * Clamp((speed - 5.0) * 0.05, 0.0, 1.0) * 500.0;
    Lag(&s.leanSide, copysign(sqrt(fabs(swing)), swing), kSideIn, kSideOut, 0.5);
    Lag(&s.leanPitch, -fore, kPitchIn, kPitchOut);

    const V3 offset = bodyForward * (s.leanFore * View(s.leanFore > 0.0f ? kForeGainAccel : kForeGainBrake)) +
                      kUp * (s.leanUp * View(s.leanUp > 0.0f ? kUpGainUp : kUpGainDown)) +
                      across * (s.leanSide * View(kSideGain));
    if (Length(offset) > 1e-4)
        pivot = pivot + offset;
    return Rotate(AxisAngle(across, s.leanPitch * View(s.leanPitch > 0.0f ? kPitchGainBrake : kPitchGainAccel)), pivot);
}

// The view dips after a jump.
void Stepper::Landing(const V3& from)
{
    if (car.airTime > 0.1f)
    {
        s.landingHeight = std::max(s.landingHeight, car.height);
        s.airborne = true;
    }
    else if (s.airborne)
    {
        s.airborne = false;
        s.landing = true;
        s.landingDip = static_cast<float>(Clamp(s.landingHeight * p[406], 0.0, 1.0) * p[404]);
    }
    if (!s.landing)
        return;
    if (s.landingDip * 2.25 <= s.landingTime)
    {
        s.landing = false;
        s.landingHeight = s.landingTime = 0.0f;
        return;
    }
    const bool down = s.landingDip > s.landingTime;
    s.landingTime = static_cast<float>(s.landingTime + (down ? 1.0 : 0.5) * p[405] * dt * s.landingDip);
    target.y = from.y + (down ? s.landingTime : 2.0 * s.landingDip - s.landingTime);
}

void Stepper::HoodView()
{
    eye = bodyForward * (View(kDistance) + View(kPivotForward)) + bodySide * View(kSide) + up * View(kHeight);
    target = eye + bodyForward * 100.0;
    const V3 level = Flat(bodySide);
    const V3 normal = Normalized(Cross(bodyForward, bodySide));
    roll += atan2(Dot(level, normal), normal.y);
    HoodSpring();
}

// 0x00408D30
void Stepper::HoodSpring()
{
    const V3 arm = up * 0.33;
    const V3 foot = eye - arm;
    if (snap)
    {
        Store(s.hoodUp, arm);
        Store(s.hoodOffset, {});
        Store(s.hoodVelocity, {});
    }
    V3 v = Load(s.hoodVelocity) + (arm - Load(s.hoodUp)) * 10.0;
    v = v - Load(s.hoodOffset) * (50.0 * dt);
    v = v - v * (5.0 * dt);
    Store(s.hoodUp, arm);
    Store(s.hoodVelocity, v);
    Store(s.hoodOffset, Load(s.hoodOffset) + v * dt);
    const V3 bent = arm + Load(s.hoodOffset) * View(kShakeGain);
    const Quat q = RotationBetween(arm, bent);
    eye = foot + Rotate(q, eye - foot);
    target = foot + Rotate(q, target - foot);
    roll += asin(Clamp(Dot(Cross(Normalized(bent), Normalized(arm)), bodyForward), -1.0, 1.0));
}

// 0x00408940
void Stepper::SurfaceShake()
{
    if (snap)
    {
        s.shakeTimer = 0.2f;
        Store(s.shake, {});
        Store(s.shakeVelocity, {});
    }
    if (car.surfaceBump <= 0.0f || !car.wheelContact)
        return;
    V3 v = Load(s.shakeVelocity);
    s.shakeTimer = static_cast<float>(s.shakeTimer - dt);
    if (s.shakeTimer < 0.0f)
    {
        s.shakeTimer = static_cast<float>(s.shakeTimer + (Random() + 1.0) * 0.1);
        const double strength = sqrt(std::max(speed - 5.0, 0.0)) * 1.5 * car.surfaceBump;
        V3 kick;
        kick.x = (Random() - 0.5) * strength;
        kick.y = (Random() - 0.5) * strength;
        kick.z = (Random() - 0.5) * strength;
        kick = Perpendicular(kick, target - eye);
        v.x += kick.x * v.x > 0.0 ? -kick.x : kick.x;
        v.y += kick.y * v.y > 0.0 ? -kick.y : kick.y;
        v.z += kick.z * v.z > 0.0 ? -kick.z : kick.z;
    }
    v = v - Load(s.shake) * (50.0 * dt);
    v = v - v * (5.0 * dt);
    Store(s.shakeVelocity, v);
    Store(s.shake, Load(s.shake) + v * dt);
    eye = eye - Load(s.shake) * 0.5;
    target = target + Load(s.shake) * 0.5;
}

// 0x0040A160
void Stepper::Run(double lookX, double lookY)
{
    if (s.view != s.lastView)
        s.snap = true;
    s.lastView = s.view;
    snap = s.snap;
    s.snap = false;

    ReadVehicle();
    V3 pivot = Pivot();
    V3 arm = Arm(pivot, lookX, lookY);
    pivot = Lean(pivot, arm);
    if (arm.y < 0.0)
        arm = Flat(arm) * Length(arm) + kUp * arm.y;

    // 0x00409D10
    if (snap || s.hardArm)
        Store(s.relArm, arm);
    else
        Smooth(s.relArm, arm, 2.0, dt);
    s.hardArm = false;
    target = pivot;
    eye = pivot + Load(s.relArm);

    const double ground = Ground(eye);
    const double clearance = eye.y + base.y - ground;
    s.clearance = s.hasClearance ? Smooth(s.clearance, clearance, 1.025, dt) : static_cast<float>(clearance);
    s.hasClearance = true;
    // The original compares a clearance with a height above sea level here, so this is -0.1 on all high ground.
    const double lift = Clamp(s.clearance - ground, -0.1, 0.1) * View(kShakeGain);
    eye.y += lift;
    target.y += lift;

    Landing(target);
    if (Chase())
        eye.y = std::max(eye.y, ground - base.y + 0.5);
    else
        HoodView();
    // The hood itself is the nearest ground in the hood view.
    s.nearZ = Chase() ? static_cast<float>(std::min<double>(View(kNear), std::max(0.25, eye.y + base.y - ground - 0.1))) : 0.25f;
    SurfaceShake();

    double fov = View(kFovRest) + (View(kFovFast) - View(kFovRest)) * Clamp(speed * 0.03, 0.0, 1.0);
    if (car.boost)
        fov += (View(kFovBoost) - fov) * Clamp(speed * 0.1, 0.0, 1.0);
    s.fov43Deg = snap ? static_cast<float>(fov) : Smooth(s.fov43Deg, fov, 1.05, dt);

    Store(s.eye, eye + base);
    Store(s.target, target + base);
    s.rollRad = static_cast<float>(roll);
}

} // namespace

RetailCameraView NextRetailCameraView(RetailCameraView view)
{
    switch (view)
    {
    case RetailCameraView::Hood: return RetailCameraView::Far;
    case RetailCameraView::Far: return RetailCameraView::Near;
    default: return RetailCameraView::Hood;
    }
}

float RetailVerticalFovDeg(float horizontalFov43Deg)
{
    return static_cast<float>(2.0 * atan(0.75 * tan(horizontalFov43Deg * kPi / 360.0)) * 180.0 / kPi);
}

float RetailLookAxis(float stick)
{
    if (!(fabsf(stick) > 0.5f)) // Also not a number
        return 0.0f;
    return static_cast<float>(Clamp(stick > 0.0f ? stick - 0.5 : stick + 0.5, -0.5, 0.5));
}

void StepRetailCamera(RetailCameraState* state, const float* params, const RetailCameraVehicle& vehicle,
                      const RetailCameraWorld& world, float lookX, float lookY, float dt)
{
    if (!state || !params || dt <= 0.0f)
        return;
    Stepper(*state, params, vehicle, world, dt).Run(lookX, lookY);
}

} // namespace fuelgx
