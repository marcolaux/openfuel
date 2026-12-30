// The single definition of the handedness used by every camera, billboard, side axis and steering sign.
// Evidence and the derived rules: docs/CONVENTIONS_CHECK.md, section "World handedness".
//
// Retail world: right-handed, +X = east, +Y = up, +Z = south. Heading: forward = (sin yaw, 0, cos yaw).
// Retail camera (0x006639D0 -> look-at 0x006386E0 -> Camera_Z +0x758 -> SetViewMatrix 0x0084FA20): rows of
// camera-to-world are
//   right = forward x up, up, forward (det = -1: +Z looks into the screen while the world is right-handed).
// The projection (0x00843100) contains no flip, so meshes keep their winding and D3DCULL_CCW (flag 0x0080)
// removes back faces. Consequences:
//   - level camera: right = (-cos yaw, 0, sin yaw). Looking south, east is on the LEFT of the screen.
//   - object / vehicle matrices stay proper rotations (det = +1), so the local +X axis of anything that faces
//     local +Z is its LEFT side (retail WheelFLRelPosX = +0.6279, WheelFRRelPosX = -0.6279).
//   - a right turn decreases the yaw.
//   - front faces have cross(b - a, c - a) pointing AWAY from the side they are visible from.
#pragma once

#include <cmath>

#include "fuelgx/renderer.h"

namespace fuelgx
{
namespace axes
{

inline float Dot(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}

inline Vec3f NormalizeOr(const Vec3f& v, const Vec3f& fallback)
{
    const float lenSq = Dot(v, v);
    if (!(lenSq > 1.0e-12f) || !std::isfinite(lenSq))
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

// Side axes of a horizontal direction (length is kept): what is to the right / left when looking along `fwd`.
inline Vec3f RightOfForwardXZ(const Vec3f& fwd)
{
    return {-fwd.z, 0.0f, fwd.x};
}

inline Vec3f LeftOfForwardXZ(const Vec3f& fwd)
{
    return {fwd.z, 0.0f, -fwd.x};
}

struct CameraBasis
{
    Vec3f right;
    Vec3f up;
    Vec3f forward;
};

// right = forward x up, up = right x forward. `refUp` must not be parallel to `forward`.
inline CameraBasis MakeCameraBasis(const Vec3f& forward, const Vec3f& refUp)
{
    CameraBasis b;
    b.forward = NormalizeOr(forward, {0.0f, 0.0f, 1.0f});
    b.right   = NormalizeOr(Cross(b.forward, refUp), {-1.0f, 0.0f, 0.0f});
    b.up      = NormalizeOr(Cross(b.right, b.forward), {0.0f, 1.0f, 0.0f});
    return b;
}

// Camera roll of 0x006639D0 (Camera_Z +0x81C): right' = cos * right + sin * up, up' = cos * up - sin * right.
inline CameraBasis RollCamera(const CameraBasis& b, float rollRad)
{
    const float c = std::cos(rollRad);
    const float s = std::sin(rollRad);
    CameraBasis out = b;
    out.right = {b.right.x * c + b.up.x * s, b.right.y * c + b.up.y * s, b.right.z * c + b.up.z * s};
    out.up    = {b.up.x * c - b.right.x * s, b.up.y * c - b.right.y * s, b.up.z * c - b.right.z * s};
    return out;
}

// World up, or world +Z when looking straight up / down.
inline CameraBasis MakeCameraBasis(const Vec3f& forward)
{
    const Vec3f f = NormalizeOr(forward, {0.0f, 0.0f, 1.0f});
    return MakeCameraBasis(f, (std::fabs(f.y) > 0.995f) ? Vec3f{0.0f, 0.0f, 1.0f} : Vec3f{0.0f, 1.0f, 0.0f});
}

// Row-major camera-to-world matrix, the argument of SetViewMatrix.
inline Mat4 CameraToWorld(const CameraBasis& b, const Vec3f& eye)
{
    return {{b.right.x,   b.right.y,   b.right.z,   0.0f,
             b.up.x,      b.up.y,      b.up.z,      0.0f,
             b.forward.x, b.forward.y, b.forward.z, 0.0f,
             eye.x,       eye.y,       eye.z,       1.0f}};
}

// Row-major world-to-camera matrix (Camera_Z +0x798); the inverse of CameraToWorld.
inline Mat4 WorldToCamera(const CameraBasis& b, const Vec3f& eye)
{
    return {{b.right.x, b.up.x, b.forward.x, 0.0f,
             b.right.y, b.up.y, b.forward.y, 0.0f,
             b.right.z, b.up.z, b.forward.z, 0.0f,
             -Dot(eye, b.right), -Dot(eye, b.up), -Dot(eye, b.forward), 1.0f}};
}

// Row-major projection of 0x00843100: +Z into the screen, depth 0..1, P34 = +1, no axis flip.
inline Mat4 PerspectiveProjection(float tanHalfX, float tanHalfY, float nearZ, float farZ)
{
    const float n = ((nearZ < 0.05f) ? 0.05f : nearZ) - 0.001f;
    const float f = (farZ > n + 1.0f) ? farZ : (n + 1000.0f);
    const float q = f / (f - n);
    return {{1.0f / tanHalfX, 0.0f, 0.0f, 0.0f,
             0.0f, 1.0f / tanHalfY, 0.0f, 0.0f,
             0.0f, 0.0f, q, 1.0f,
             0.0f, 0.0f, -(q * n), 0.0f}};
}

} // namespace axes
} // namespace fuelgx
