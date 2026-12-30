// fuelgx/weather_wind.h
//
// Where the wind of the weather blows (0x005B8330) and its gusts (0x005B8680). Everything that flies in the weather takes this one wind:
// rain, snow, mist and the placed effects with kParticleWind. Portable.
#pragma once

#include <math.h>
#include <stdint.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{
namespace wind
{

constexpr float kFull = 27.0f;             // Param 5460, m/s; no gust makes more
constexpr float kGustLeast = 0.5f, kGustMost = 1.8f;    // 5461, 5462: times the wind
constexpr float kGustShort = 1.0f, kGustLong = 5.0f;    // 5463, 5464: seconds
constexpr float kGustEdge = 0.15f;                      // 5465: how steeply it sets in
constexpr float kGustChance = 0.004f;                   // of a step of 1/60 s while none blows (5466: one at a time)
constexpr float kCell = 1000.0f;                        // metres: every corner of this grid has a direction of its own
constexpr float kTornadoReach = 3000.0f, kTornadoShare = 0.1f;

struct State
{
    Vec3f way = {0.8944f, 0.0f, 0.4472f}; // unit; this until the first step
    Vec3f round = {0.0f, 0.0f, 0.0f};     // unit, around a tornado
    float tornadoMps = -1.0f;             // the speed around it here; below 0: there is none
    float gust = 1.0f;                    // times the wind, now
    float gustSize = 0.0f, gustSeconds = 0.0f, gustAge = 0.0f; // seconds 0: none blows
    uint32_t random = 0x57494E44u;
};

// The angle at a corner of the grid: rand() of Microsoft's library after srand(product of the two numbers).
inline float CornerAngle(int32_t x, int32_t z)
{
    const uint32_t seed = static_cast<uint32_t>(x) * static_cast<uint32_t>(z) * 214013u + 2531011u;
    const float r = static_cast<float>(((seed >> 16) & 0x7FFFu) % 1000u) * 0.001f;
    return (2.0f * r - 1.0f) * 3.14159265f;
}

// The original cuts the place to whole numbers towards 0, which makes the wind jump at the borders of cells west and north of the
// middle of the world; here it is rounded down everywhere.
inline Vec3f WayAt(float x, float z)
{
    const float u = x / kCell, v = z / kCell, fu = floorf(u), fv = floorf(v), tu = u - fu, tv = v - fv;
    const int32_t i = static_cast<int32_t>(fu), k = static_cast<int32_t>(fv);
    const float a0 = CornerAngle(i, k), a1 = CornerAngle(i + 1, k), b0 = CornerAngle(i, k + 1), b1 = CornerAngle(i + 1, k + 1);
    const float a = a0 + (a1 - a0) * tu, b = b0 + (b1 - b0) * tu, angle = a + (b - a) * tv;
    const float c = cosf(angle), s = sinf(angle);
    return {(c - s) * 0.70710678f, 0.0f, (s + c) * 0.70710678f};
}

// One step at the place of the vehicle. `tornado`: where it stands, or null.
inline void Step(State* s, const Vec3f& at, const Vec3f* tornado, float dt)
{
    const auto next = [s] {
        s->random = s->random * 1664525u + 1013904223u;
        return static_cast<float>(s->random >> 8) * (1.0f / 16777216.0f);
    };
    s->way = WayAt(at.x, at.z);
    s->tornadoMps = -1.0f;
    if (tornado)
    {
        const float x = tornado->x - at.x, z = tornado->z - at.z, d = sqrtf(x * x + z * z);
        s->round = d > 0.01f ? Vec3f{z / d, 0.0f, -x / d} : Vec3f{0.0f, 0.0f, 0.0f};
        s->tornadoMps = fmaxf((kTornadoReach - d) / kTornadoReach, 0.0f) * kFull;
    }
    s->gustAge += dt;
    if (s->gustSeconds > 0.0f && s->gustAge >= s->gustSeconds)
        s->gustSeconds = 0.0f;
    if (s->gustSeconds <= 0.0f && next() < kGustChance * 60.0f * dt)
    {
        s->gustSize = kGustLeast + next() * (kGustMost - kGustLeast);
        s->gustSeconds = kGustShort + next() * (kGustLong - kGustShort);
        s->gustAge = 0.0f;
    }
    s->gust = s->gustSeconds > 0.0f ? s->gustSize * powf(fmaxf(sinf(3.14159265f * s->gustAge / s->gustSeconds), 0.0f), kGustEdge) : 1.0f;
}

// The wind in m/s where the weather gives `mps`.
inline Vec3f Now(const State& s, float mps)
{
    Vec3f w = {s.way.x * mps, 0.0f, s.way.z * mps};
    if (s.tornadoMps >= 0.0f)
    {
        const float round = fmaxf(s.tornadoMps, mps);
        w.x += (s.round.x * round - w.x) * kTornadoShare;
        w.z += (s.round.z * round - w.z) * kTornadoShare;
    }
    const float length = sqrtf(w.x * w.x + w.z * w.z);
    if (!(length > 0.001f))
        return {0.0f, 0.0f, 0.0f};
    const float f = fminf(fmaxf(length * s.gust, 0.0f), kFull) / length;
    return {w.x * f, 0.0f, w.z * f};
}

// What it does to a placed effect with kParticleWind (0x007D2FA0): from 2 m/s on it bends the way of new particles and makes them faster.
struct OnParticles
{
    Vec3f push = {0.0f, 0.0f, 0.0f}; // added to the unit direction
    float faster = 1.0f;             // where the factor of the speed goes, about 3 times a second
};
inline OnParticles Bend(const Vec3f& w, float random01)
{
    OnParticles out;
    const float speed = sqrtf(w.x * w.x + w.y * w.y + w.z * w.z);
    if (!(speed > 0.001f))
        return out;
    const float push = (random01 + 0.3f) * (fminf(fmaxf(speed, 2.0f), 16.0f) - 2.0f);
    out.push = {w.x / speed * push, w.y / speed * push, w.z / speed * push};
    out.faster = 1.0f + push / 9.0f;
    return out;
}
inline float Approach(float now, float target, float dt) // 0x00412320 with 1.1
{
    const float k = 3.0303f * dt, share = k * (1.0f - 0.5f * k);
    return 0.5f * k > 1.0f || share > 1.0f ? target : now + (target - now) * share;
}

} // namespace wind
} // namespace fuelgx
