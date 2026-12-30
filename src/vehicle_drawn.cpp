#include "fuelgx/vehicle_drawn.h"

#include <cmath>
#include <cstring>

namespace fuelgx
{
namespace
{

enum : int // VehiclePP
{
    kBodyDrop = 10,         // The drawn body sits this much below the simulated one
    kLeanRate = 29,         // <= 1: the body is drawn as simulated (everything but bikes)
    kLeanRateReturn = 30,
    kLeanOwnGain = 31,      // Weight of the simulated roll, together with kLeanShare
    kLeanPerSteer = 656, kLeanSpeedScale = 657, kLeanPerSideSpeed = 658, kLeanSideLimit = 659,
    kLeanGroundMargin = 660, // Smallest angle between body and ground
    kLeanShare = 661,        // 1 = the simulated roll does not count
};

constexpr double kTiny = 1.0e-6f;
constexpr double kMaxLean = 1.04f;
constexpr double kHalfPi = 1.5707964f;

struct V3
{
    double x, y, z;
};

V3 Load(const float v[3]) { return {v[0], v[1], v[2]}; }
void Store(float out[3], const V3& v)
{
    out[0] = static_cast<float>(v.x);
    out[1] = static_cast<float>(v.y);
    out[2] = static_cast<float>(v.z);
}
V3 operator+(const V3& a, const V3& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
V3 operator-(const V3& a, const V3& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
V3 operator*(const V3& a, double s) { return {a.x * s, a.y * s, a.z * s}; }
double Dot(const V3& a, const V3& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
V3 Cross(const V3& a, const V3& b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
V3 Normalised(const V3& a)
{
    const double square = Dot(a, a);
    return square > kTiny ? a * (1.0 / std::sqrt(square)) : a;
}
double Clamp(double v, double lo, double hi) { return v < lo ? lo : (v > hi ? hi : v); }
double Clamp01(double v) { return Clamp(v, 0.0, 1.0); }

// Covers (1 - 1/rate) of the distance every 33 ms (0x004100B0, 0x0040FB70)
double SmoothFraction(double rate, double dt) { return 1.0 - 1.0 / std::pow(rate, dt * 30.303030f); }
float Smooth(float current, double target, double rate, double dt)
{
    const double gap = target - current;
    return static_cast<float>(std::fabs(gap) < kTiny ? target : current + gap * SmoothFraction(rate, dt));
}

bool Dead(const RetailVehicleDynamics& d) { return d.wrecked || d.flooded; }

// Roll about the forward axis, > 0 lowers the right side (0x006447E0)
double RollOf(const RetailVehicleDynamics& d)
{
    const V3 up = Load(d.up), flat = Normalised({d.left[0], 0.0, d.left[2]});
    const double angle = std::acos(Clamp(Dot(Cross(Load(d.forward), flat), up), -1.0, 1.0));
    return Dot(flat, up) > 0.0 ? -angle : angle;
}

double WantedLean(const RetailVehicleDynamics& d, const float* p)
{
    bool grounded = false;
    for (int w = 0; w < d.wheelCount; ++w)
        grounded = grounded || d.wheels[w].compression > static_cast<float>(kTiny);
    const V3 left = Load(d.left), velocity = Load(d.velocity);
    const double speed = std::sqrt(Dot(velocity, velocity));
    double lean = Clamp01(speed * p[kLeanSpeedScale]) * d.steerLinear * p[kLeanPerSteer];
    if (grounded)
    {
        lean += Clamp(Dot(left, velocity) * p[kLeanPerSideSpeed], -p[kLeanSideLimit], p[kLeanSideLimit]);
        const V3 ground = Load(d.smoothedGround);
        const double room = std::fmax(0.0, kHalfPi - (std::acos(Clamp01(ground.y)) + p[kLeanGroundMargin]));
        lean = Dot(left, ground) > 0.0 ? std::fmin(lean, room) : std::fmax(lean, -room);
    }
    return lean * p[kLeanShare] + RollOf(d) * (1.0 - p[kLeanShare]);
}

void StepBody(DrawnVehicle* drawn, const RetailVehicleDynamics& d, const float* p, double dt)
{
    V3 left = Load(d.left), up = Load(d.up);
    V3 forward = Load(d.forward);
    if (p[kLeanRate] > 1.0f && !d.wrecked)
    {
        const double wanted = WantedLean(d, p);
        if (drawn->leaning)
        {
            const bool further = std::fabs(wanted) >= std::fabs(drawn->lean);
            drawn->lean = Smooth(drawn->lean, wanted, p[further ? kLeanRate : kLeanRateReturn], dt);
        }
        else
        {
            drawn->lean = static_cast<float>(wanted);
        }
        drawn->leaning = true;
        const double share = p[kLeanShare];
        const double lean = Clamp(drawn->lean * ((1.0 - share) * p[kLeanOwnGain] + share), -kMaxLean, kMaxLean);

        // The original builds the body from heading, pitch and lean (0x00644920, 0x00644740), leaving out a pitch
        // below 0.002 rad (0x006443A0). Below up.y = 1/3 the simulated pose takes over (0x00431010).
        const double take = Clamp01(d.up[1] * 3.0), flat = std::sqrt(forward.x * forward.x + forward.z * forward.z);
        const bool level = 0.5 * (1.0 - flat / std::sqrt(flat * flat + forward.y * forward.y)) < kTiny;
        const V3 ahead = level ? Normalised({forward.x, 0.0, forward.z}) : forward;
        const V3 left0 = Normalised({ahead.z, 0.0, -ahead.x}), up0 = Cross(ahead, left0);
        const V3 leaned = left0 * std::cos(lean) + up0 * std::sin(lean);
        const double turn = std::atan2(Dot(leaned, up), Dot(leaned, left)) * take;
        const double c = std::cos(turn), s = std::sin(turn);
        const V3 l = left * c + up * s;
        up = up * c - left * s;
        left = l;
        if (level)
        {
            // Turn the three axes so that `forward` comes down to the heading
            const V3 to = Normalised({forward.x / flat, forward.y * (1.0 - take), forward.z / flat});
            const V3 axis = Cross(forward, to);
            const auto apply = [&](const V3& v) { return v + Cross(axis, v) + Cross(axis, Cross(axis, v)) * 0.5; };
            left = apply(left);
            up = apply(up);
            forward = apply(forward);
        }
    }
    Store(drawn->left, left);
    Store(drawn->up, up);
    Store(drawn->forward, forward);
    Store(drawn->originShift, (Load(d.up) - up) * p[kBodyDrop]);
}

// While the vehicle slides the front wheels turn towards where it goes, unless the driver steers hard.
void StepFrontWheel(DrawnVehicle* drawn, const RetailVehicleDynamics& d, int side, double steer, double dt)
{
    const double freeStick = 1.0 - 2.0 * Clamp01(std::fabs(steer) - 0.5);
    const double follow = Clamp01(Clamp01(d.speed * 0.05f) - Clamp01(-d.forwardSpeed)) * freeStick;

    const V3 left = Load(d.left), forward = Load(d.forward), velocity = Load(d.velocity);
    V3 way = Normalised({Dot(velocity, left), 0.0, Dot(velocity, forward)});
    way = Normalised({Clamp(way.x, -0.5, 0.5), 0.0, std::fmax(way.z, 0.707f)});
    const double lead = Dot(Load(d.angularVelocity), Load(d.up)) * 0.3f;
    const double c = std::cos(lead), s = std::sin(lead);
    way = {way.x * c + way.z * s, 0.0, way.z * c - way.x * s};

    float* axis = drawn->wheelAxis[side];
    const V3 now = Load(axis), wanted = way * follow + Load(d.wheels[2 * side].drawnAxis) * (1.0 - follow);
    const V3 gap = wanted - now;
    Store(axis, Dot(gap, gap) < kTiny ? wanted : now + gap * SmoothFraction(1.3f, dt));
}

void StoreSteer(DrawnVehicle* drawn)
{
    for (int side = 0; side < 2; ++side)
        drawn->steerRad[side] = std::atan2(drawn->wheelAxis[side][0], drawn->wheelAxis[side][2]);
}

} // namespace

void StepDrawnVehicle(DrawnVehicle* drawn, const RetailVehicleDynamics& d, const float* params, float steer, float dt)
{
    StepBody(drawn, d, params, dt);
    for (int side = 0; side < 2 && 2 * side < d.wheelCount; ++side)
        StepFrontWheel(drawn, d, side, Dead(d) ? 0.0 : steer, dt);
    if (d.wheelCount <= 2)
        memcpy(drawn->wheelAxis[1], drawn->wheelAxis[0], sizeof(drawn->wheelAxis[0]));
    StoreSteer(drawn);
    for (int w = 0; w < d.wheelCount; ++w)
        drawn->compression[w] = Smooth(drawn->compression[w], d.wheels[w].shownCompression, 2.0, dt);
    drawn->ready = true;
}

void PlaceDrawnVehicle(DrawnVehicle* drawn, const RetailVehicleDynamics& d, const float* params)
{
    *drawn = DrawnVehicle();
    StepBody(drawn, d, params, 0.0);
    drawn->leaning = false;
    for (int side = 0; side < 2 && 2 * side < d.wheelCount; ++side)
        memcpy(drawn->wheelAxis[side], d.wheels[2 * side].drawnAxis, sizeof(drawn->wheelAxis[side]));
    StoreSteer(drawn);
    for (int w = 0; w < d.wheelCount; ++w)
        drawn->compression[w] = d.wheels[w].shownCompression;
    drawn->ready = true;
}

} // namespace fuelgx
