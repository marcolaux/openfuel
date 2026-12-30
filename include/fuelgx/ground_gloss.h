// The sun mirrored in the ground (docs/LIGHTING.md, "Roads by day"): whether a picture can show any of it. The
// programs that draw it cost more per pixel, so a view without it takes the plain ones.
#pragma once

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace gloss
{
// The original's term is pow(dot(mirrored ray, sun), 15). Below the first value it is under a hundredth, from the second on (0.06)
// it is shown in full. Ground is taken to lean by up to 35 degrees any way.
constexpr float kNone = 0.7356f, kFull = 0.829f;
constexpr float kLeanSin = 0.5736f, kLeanCos = 0.8192f;

// The greatest dot(mirrored ray, sun) over the rays of a view at and below the horizon and over the ways the ground may lean.
// `ahead`: unit vector of the camera; `side`, `up`: tangents of half the view's width and height; `sun`: unit vector towards it.
inline float Greatest(const float ahead[3], float side, float up, const float sun[3])
{
    // Upright, then sixteen ways round: with eight, steep ground between two of them was missed.
    static constexpr float kC[5] = {0.0f, 0.3827f, 0.7071f, 0.9239f, 1.0f};
    const auto wave = [](int way) { // sine of way x 22.5 degrees
        way &= 15;
        const float s = kC[(way & 7) <= 4 ? (way & 7) : 8 - (way & 7)];
        return way < 8 ? s : -s;
    };
    const float flat = std::max(std::hypot(ahead[0], ahead[2]), 0.001f);
    const float right[3] = {ahead[2] / flat, 0.0f, -ahead[0] / flat};
    const float above[3] = {-ahead[0] * ahead[1] / flat, flat, -ahead[2] * ahead[1] / flat};
    float best = 0.0f;
    for (int row = 0; row <= 2; ++row)
        for (int column = -2; column <= 2; ++column)
        {
            const float x = side * 0.5f * static_cast<float>(column), y = up * (0.2f - 0.6f * static_cast<float>(row));
            float ray[3];
            for (int i = 0; i < 3; ++i)
                ray[i] = ahead[i] + x * right[i] + y * above[i];
            ray[1] = std::min(ray[1], 0.0f);
            const float length = std::max(std::sqrt(ray[0] * ray[0] + ray[1] * ray[1] + ray[2] * ray[2]), 0.001f);
            const float along = (ray[0] * sun[0] + ray[1] * sun[1] + ray[2] * sun[2]) / length;
            for (int way = -1; way < 16; ++way)
            {
                const float n[3] = {way < 0 ? 0.0f : kLeanSin * wave(way), way < 0 ? 1.0f : kLeanCos, way < 0 ? 0.0f : kLeanSin * wave(way + 4)};
                const float d = (ray[0] * n[0] + ray[1] * n[1] + ray[2] * n[2]) / length;
                if (d <= 0.0f) // not turned away
                    best = std::max(best, along - 2.0f * d * (sun[0] * n[0] + sun[1] * n[1] + sun[2] * n[2]));
            }
        }
    return best;
}

// The share of the gloss that is drawn, 0: the plain programs. `levels`: what the sun's light alone gives on the display, of 255,
// where it is weak (night, thick cloud). Every way to 0 is a slope, so that nothing jumps where the programs change.
inline float Shown(const float ahead[3], float side, float up, const float sun[3], float levels)
{
    if (sun[1] <= 0.0f || levels <= 1.0f)
        return 0.0f;
    const auto ramp = [](float t) { return std::min(std::max(t, 0.0f), 1.0f); };
    return ramp((Greatest(ahead, side, up, sun) - kNone) / (kFull - kNone)) * ramp((levels - 1.0f) / 4.0f) * ramp(sun[1] / 0.02f);
}
} // namespace gloss
} // namespace fuelgx
