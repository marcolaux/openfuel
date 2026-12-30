// src/vehicle_patches.cpp
#include "fuelgx/vehicle_patches.h"

#include <algorithm>
#include <cmath>

#include "vehicle_effects_math.h"

namespace fuelgx
{

namespace
{

constexpr float kFadeRate = 3.0f;      // A second
constexpr float kLift = 0.01f;         // Along the normal (0x00509C00)
constexpr int kTyreRadius = 49, kTyreWidth = 51; // VehiclePP, front; the rear follows

float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

Vec3f Along(const Vec3f& a, const Vec3f& b, float s)
{
    return {a.x + b.x * s, a.y + b.y * s, a.z + b.z * s};
}

// Lies on the ground: `along` is the vehicle's direction in it, `across` its left.
struct Plane
{
    Vec3f up, across, along;
};

Plane PlaneOf(const VehicleState& s)
{
    Plane p;
    p.up = s.groundNormal;
    if (Dot3(p.up, s.up) < 0.5f) // Not on this ground, or none known
        p.up = s.up;
    p.along = Along(s.forward, p.up, -Dot3(s.forward, p.up));
    const float length = std::sqrt(std::max(1.0e-6f, Dot3(p.along, p.along)));
    p.along = {p.along.x / length, p.along.y / length, p.along.z / length};
    p.across = {p.up.y * p.along.z - p.up.z * p.along.y, p.up.z * p.along.x - p.up.x * p.along.z,
                p.up.x * p.along.y - p.up.y * p.along.x};
    return p;
}

void Write(const Vec3f& centre, const Plane& plane, float halfAcross, float halfAlong, float opacity, const Vec3f& eye,
           SkidTrailVertex* out)
{
    for (int i = 0; i < 4; ++i)
    {
        const float a = (i & 2) ? 1.0f : -1.0f, b = (i & 1) ? 1.0f : -1.0f;
        Vec3f p = Along(Along(centre, plane.across, a * halfAcross), plane.along, b * halfAlong);
        // Towards the eye, more at a flat view, so that uneven ground does not cover it (0x005095B0)
        const Vec3f d = {eye.x - p.x, eye.y - p.y, eye.z - p.z};
        const float length = std::sqrt(Dot3(d, d));
        if (length > 1.0f)
        {
            const float flat = 1.0f - std::fabs(d.y) / length;
            p = Along(p, d, (0.05f + 0.15f * flat * flat) / length);
        }
        SkidTrailVertex& v = out[i];
        v = SkidTrailVertex();
        v.positionTangent[0] = p.x;
        v.positionTangent[1] = p.y;
        v.positionTangent[2] = p.z;
        v.positionTangent[3] = plane.across.z;
        v.uvTangent[0] = Half(0.5f + 0.5f * a);
        v.uvTangent[1] = Half(0.5f + 0.5f * b);
        v.uvTangent[2] = Half(plane.across.x);
        v.uvTangent[3] = Half(plane.across.y);
        v.rgba[3] = Half(opacity); // The picture is black, and so is the colour
        v.normalLift[0] = plane.up.x;
        v.normalLift[1] = plane.up.y;
        v.normalLift[2] = plane.up.z;
        v.normalLift[3] = kLift;
    }
}

} // namespace

uint32_t PackVehiclePatches(VehiclePatches* patches, const PatchVehicle* vehicles, uint32_t count, const PatchFrame& frame,
                            SkidTrailVertex* out)
{
    const float clear = std::min(1.0f, std::max(0.2f, 1.0f - frame.fog));
    const float step = frame.dt * kFadeRate;
    uint32_t quads = 0u;
    bool there[kMaxPatchVehicles] = {};
    const auto distanceOf = [&](const VehicleState& s) {
        const Vec3f d = {s.position.x - frame.eye.x, s.position.y - frame.eye.y, s.position.z - frame.eye.z};
        return std::sqrt(Dot3(d, d));
    };
    const auto seen = [&](const VehicleState& s) {
        const Vec3f d = {s.position.x - frame.eye.x, s.position.y - frame.eye.y, s.position.z - frame.eye.z};
        return Dot3(d, frame.view) > -6.0f;
    };
    for (uint32_t i = 0u; i < count; ++i)
    {
        const PatchVehicle& v = vehicles[i];
        if (v.slot >= kMaxPatchVehicles || !v.state || !v.model)
            continue;
        const VehicleState& s = *v.state;
        const VehicleModel& m = *v.model;
        there[v.slot] = true;
        float& shown = patches->whole[v.slot];
        // Its first two wheels are both on the left
        const bool ground = !v.simulated || s.wheelGrounded[kWheelFrontLeft] || s.wheelGrounded[kWheelRearLeft];
        if (!ground || distanceOf(s) > std::min(frame.reach, kPatchReach))
        {
            shown = 0.0f;
            continue;
        }
        shown = std::min(1.0f, shown + step);
        if (!seen(s) || quads >= kMaxPatchQuads)
            continue;
        const Plane plane = PlaneOf(s);
        const Vec3f& a = m.wheelHubRestPos[kWheelFrontLeft];
        const Vec3f& b = m.wheelHubRestPos[kWheelRearLeft];
        Vec3f centre = Along(s.position, plane.along, 0.5f * (a.z + b.z));
        centre.y += 0.1f;
        // Two wheels give no width: three quarters of the body
        const float across = m.isTwoWheeler ? 0.75f * std::min(m.dimensions.x, m.dimensions.z) : m.trackWidth;
        Write(centre, plane, 0.8f * across, (m.isTwoWheeler ? 0.5f : 0.8f) * m.wheelbase,
              shown * clear * (m.isTwoWheeler ? 0.6f : 1.0f), frame.eye, out + 4u * quads);
        ++quads;
    }
    for (uint32_t i = 0u; i < count; ++i)
    {
        const PatchVehicle& v = vehicles[i];
        if (v.slot >= kMaxPatchVehicles || !v.state || !v.model || !v.params)
            continue;
        const VehicleState& s = *v.state;
        const bool near = distanceOf(s) <= std::min(frame.reach, kWheelPatchReach);
        const bool visible = near && seen(s);
        const Plane plane = visible ? PlaneOf(s) : Plane();
        for (uint32_t w = 0u; w < kPatchWheels; ++w)
        {
            float& shown = patches->wheel[v.slot][w];
            const bool same = v.model->isTwoWheeler && (w == kWheelFrontRight || w == kWheelRearRight);
            if (!near || same || (v.simulated && !s.wheelGrounded[w]))
            {
                shown = 0.0f;
                continue;
            }
            shown = std::min(1.0f, shown + step);
            if (!visible || quads >= kMaxPatchQuads)
                continue;
            const int rear = w >= kWheelRearLeft ? 1 : 0;
            const Vec3f& hub = v.model->wheelHubRestPos[w];
            Vec3f at = Along(Along(s.position, plane.across, hub.x), plane.along, hub.z);
            at.y += 0.02f;
            Write(at, plane, v.params[kTyreWidth + rear], 1.6f * v.params[kTyreRadius + rear], 0.5f * shown * clear, frame.eye,
                  out + 4u * quads);
            ++quads;
        }
    }
    for (uint32_t i = 0u; i < kMaxPatchVehicles; ++i)
        if (!there[i])
        {
            patches->whole[i] = 0.0f;
            std::fill(patches->wheel[i], patches->wheel[i] + kPatchWheels, 0.0f);
        }
    return quads;
}

} // namespace fuelgx
