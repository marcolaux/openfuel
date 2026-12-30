#pragma once

// The camera of the original while it counts "3, 2, 1" (camera mode 8 of `CameraMove_G::Update`, 0x0040AE0C..0x0040B3A1):
// one low or high shot per number, each sliding sideways, with a short swing into the next one and a radial blur that
// grows with the swing. See docs/MENUS.md, "Race start".

#include "fuelgx/world_scene.h"

namespace fuelgx {

struct RaceCountShot
{
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    Vec3f target = {0.0f, 0.0f, 0.0f};
    float rollRad = 0.0f;
    float fov43Deg = 77.0f; // horizontal angle of a 4:3 picture (RetailVerticalFovDeg)
    float blur = 0.0f;      // length of the radial blur
};

// `at` is the player's centre of mass, `forward` and `left` the vehicle's axes, `time` the seconds counted (0..3).
RaceCountShot EvaluateRaceCountCamera(const Vec3f& at, const Vec3f& forward, const Vec3f& left, float time);

} // namespace fuelgx
