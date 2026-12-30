#include "fuelgx/world_flyby.h"

#include <cmath>

namespace fuelgx {
namespace {

constexpr float kAhead = 300.0f;      // the path crosses this point in front of the camera
constexpr float kHalfPath = 1200.0f;
constexpr float kLookAhead = 0.5f;    // seconds: the ground it climbs for

// Row-major rotation that turns +z to `dir` on the shortest way (0x006443A0), at `at`.
Mat4 Facing(const Vec3f& dir, const Vec3f& at)
{
    const float length = std::sqrt(dir.x * dir.x + dir.y * dir.y + dir.z * dir.z);
    const float x = dir.x / length, y = dir.y / length, z = dir.z / length;
    Mat4 m = {};
    m.m[15] = 1.0f;
    m.m[12] = at.x;
    m.m[13] = at.y;
    m.m[14] = at.z;
    m.m[8] = x;
    m.m[9] = y;
    m.m[10] = z;
    if (z < -0.99999f) // half a turn: about the vertical axis
    {
        m.m[0] = -1.0f;
        m.m[5] = 1.0f;
        return m;
    }
    const float k = 1.0f / (1.0f + z);
    m.m[0] = 1.0f - k * x * x;
    m.m[1] = -k * x * y;
    m.m[2] = -x;
    m.m[4] = -k * x * y;
    m.m[5] = 1.0f - k * y * y;
    m.m[6] = -y;
    return m;
}

void Start(WorldFlyby* f, const Vec3f& eye, const Vec3f& forward, FlybyGroundFn ground, void* user)
{
    f->random = f->random * 1664525u + 1013904223u;
    const float angle = static_cast<float>(f->random >> 8) * (6.2831853f / 16777216.0f);
    const float flat = std::hypot(forward.x, forward.z);
    const float ahead = flat > 1e-4f ? kAhead / flat : 0.0f;
    const Vec3f centre = {eye.x + forward.x * ahead, 0.0f, eye.z + forward.z * ahead};
    const Vec3f dir = {std::sin(angle), 0.0f, std::cos(angle)};
    f->velocity = {dir.x * kFlybySpeed, 0.0f, dir.z * kFlybySpeed};
    f->at = {centre.x - dir.x * kHalfPath, 0.0f, centre.z - dir.z * kHalfPath};
    f->end = {centre.x + dir.x * kHalfPath, 0.0f, centre.z + dir.z * kHalfPath};
    f->at.y = ground(user, f->at.x, f->at.z) + kFlybyHeight;
    f->flying = true;
}

} // namespace

void StepWorldFlyby(WorldFlyby* f, const Vec3f& eye, const Vec3f& forward, float dt, FlybyGroundFn ground, void* user)
{
    if (dt <= 0.0f)
        return;
    if (!f->flying)
    {
        f->waited += dt;
        if (f->waited < kFlybyInterval)
            return;
        Start(f, eye, forward, ground, user);
    }

    const Vec3f from = f->at;
    f->at.x += f->velocity.x * dt;
    f->at.z += f->velocity.z * dt;
    const float target =
        ground(user, f->at.x + f->velocity.x * kLookAhead, f->at.z + f->velocity.z * kLookAhead) + kFlybyHeight;
    f->at.y += (target - f->at.y) * (1.0f - 1.0f / std::pow(1.05f, dt * 30.303f)); // 0x004100B0
    f->world = Facing({f->at.x - from.x, f->at.y - from.y, f->at.z - from.z}, f->at);
    if ((f->end.x - f->at.x) * f->velocity.x + (f->end.z - f->at.z) * f->velocity.z < 0.0f)
    {
        f->flying = false;
        f->waited = 0.0f;
    }
}

} // namespace fuelgx
