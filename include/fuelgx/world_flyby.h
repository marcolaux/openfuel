// The F14 of the free world (agent F14Move_G, 0x00519DD0 to 0x0051A6D8): now and then it crosses the view.
#pragma once

#include "fuelgx/dpc_mesh.h"

#include <cstdint>

namespace fuelgx {

// Script parameters PP80 to PP82 (Param/pp001.tsc)
constexpr float kFlybyInterval = 900.0f; // seconds between two flights
constexpr float kFlybySpeed = 250.0f;    // m/s
constexpr float kFlybyHeight = 80.0f;    // above the ground

struct WorldFlyby
{
    float waited = kFlybyInterval - 45.0f; // the first flight comes 45 s after loading
    bool flying = false;
    Vec3f at = {0.0f, 0.0f, 0.0f};
    Vec3f velocity = {0.0f, 0.0f, 0.0f};
    Vec3f end = {0.0f, 0.0f, 0.0f};
    Mat4 world = {}; // of the node, valid while flying
    uint32_t random = 1u;
};

using FlybyGroundFn = float (*)(void* user, float x, float z);

// `eye`, `forward`: the camera.
void StepWorldFlyby(WorldFlyby* flyby, const Vec3f& eye, const Vec3f& forward, float dt, FlybyGroundFn ground, void* user);

} // namespace fuelgx
