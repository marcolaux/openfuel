// The places where the generator of the props makes nothing: those of the last 128 objects that something hit (0x00531F20,
// 0x00531F90). A circle ends when 128 newer ones are there, all of them when the player is set down far away.
#pragma once

#include <stddef.h>

#include <algorithm>
#include <vector>

#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr size_t kPropCircles = 128u;
constexpr float kPropCircleMeters = 1.0f;
constexpr float kPropCirclesEndMeters = 400.0f; // 0x0057E650
constexpr float kPropTouchedMeters = 500.0f;    // farther from the camera a prop that was hit is taken away (0x00531660)

inline bool InPropCircle(const std::vector<Vec2f>& circles, float x, float z)
{
    return std::any_of(circles.begin(), circles.end(), [&](const Vec2f& at) {
        const float dx = x - at.x, dz = z - at.y;
        return dx * dx + dz * dz < kPropCircleMeters * kPropCircleMeters;
    });
}

// The same for circles in the order of their x.
inline bool InSortedPropCircle(const std::vector<Vec2f>& circles, float x, float z)
{
    for (auto it = std::lower_bound(circles.begin(), circles.end(), x - kPropCircleMeters,
                                    [](const Vec2f& at, float left) { return at.x < left; });
         it != circles.end() && it->x <= x + kPropCircleMeters; ++it)
    {
        const float dx = x - it->x, dz = z - it->y;
        if (dx * dx + dz * dz < kPropCircleMeters * kPropCircleMeters)
            return true;
    }
    return false;
}

inline void AddPropCircle(std::vector<Vec2f>* circles, float x, float z)
{
    if (InPropCircle(*circles, x, z))
        return;
    circles->push_back({x, z});
    if (circles->size() > kPropCircles)
        circles->erase(circles->begin());
}

} // namespace fuelgx
