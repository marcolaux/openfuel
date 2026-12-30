#include "fuelgx/race_count_camera.h"

#include <algorithm>
#include <cmath>

namespace fuelgx {
namespace {

// Metres ahead of the player, to the left and above, and the angle of the lens.
struct Shot
{
    float ahead, left, up, fov43Deg;
};

// The shot of number `shot` (0 = "3") after `time` seconds of the count. It goes on moving during the swing into it.
Shot ShotAt(int shot, float time)
{
    const float side = 5.0f - 3.0f * (time - static_cast<float>(shot));
    if (shot == 0) // far ahead and low, looking back over the grid
        return {50.0f, -side, 1.0f, 30.0f};
    if (shot == 1) // high behind the player
        return {-10.0f, -side, 3.5f, 40.0f};
    return {5.0f, side, 0.5f, 50.0f}; // close ahead, near the ground
}

} // namespace

RaceCountShot EvaluateRaceCountCamera(const Vec3f& at, const Vec3f& forward, const Vec3f& left, float time)
{
    const float t = std::min(std::max(time, 0.0f), 3.0f);
    const int number = t < 1.0f ? 0 : t < 2.0f ? 1 : 2;
    Shot s = ShotAt(number, t);
    float blend = 0.0f;
    const float x = (t - static_cast<float>(number) - 0.8f) / 0.2f; // the last 0.2 s of a number
    if (number < 2 && x > 0.0f)
    {
        blend = x < 0.5f ? 2.0f * x * x : 1.0f - 2.0f * (1.0f - x) * (1.0f - x);
        const Shot next = ShotAt(number + 1, t);
        const auto mix = [blend](float a, float b) { return a + (b - a) * blend; };
        s = {mix(s.ahead, next.ahead), mix(s.left, next.left), mix(s.up, next.up), mix(s.fov43Deg, next.fov43Deg)};
    }

    RaceCountShot out;
    out.eye = {at.x + forward.x * s.ahead + left.x * s.left, at.y + forward.y * s.ahead + left.y * s.left + s.up,
               at.z + forward.z * s.ahead + left.z * s.left};
    out.target = {at.x + forward.x * 2.0f, at.y + forward.y * 2.0f + 0.5f, at.z + forward.z * 2.0f};
    out.rollRad = -0.3f;
    out.fov43Deg = s.fov43Deg;
    out.blur = 0.05f + 0.1f * std::sin(3.14159265f * blend);
    return out;
}

} // namespace fuelgx
