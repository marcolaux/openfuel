// src/vehicle_sparks.cpp, see include/fuelgx/vehicle_sparks.h
#include "fuelgx/vehicle_sparks.h"

#include <algorithm>
#include <cmath>

#include "vehicle_effects_math.h"

namespace fuelgx
{
namespace
{

constexpr float kFrame = 1.0f / 60.0f;       // The original emits once a frame
constexpr float kSegments = 3.0f;            // Of a streak, four points

struct SparkKind
{
    float lifeLo, lifeHi;
    float halfWidthLo, halfWidthHi; // Metres
    float segmentLo, segmentHi;     // Between two points
    float fall;                     // m/s2
    float lift;                     // They start this far above or below
    float colour[3];
};
constexpr SparkKind kContact = {0.1f, 0.3f, 0.025f, 0.025f, 0.05f, 0.15f, -5.0f, 0.3f, {15.0f, 15.0f, 8.0f}};    // 0x005D07F0
constexpr SparkKind kPipe = {0.7f, 1.0f, 0.003f, 0.005f, 0.02f, 0.035f, -9.81f, 0.0f, {10.0f, 10.0f, 4.0f}};     // 0x005FC500, +0x14
constexpr float kSpeed = 10.0f;              // m/s
constexpr float kPipeSpeed = 1.5f, kPipeSpread = 5.0f;
constexpr float kPipeThrottle = 0.4f, kPipeTopSpeed = 0.95f;
constexpr float kPipeRange = 60.0f;          // Of the camera; ours, a streak is far below a pixel there
constexpr int kPpTopSpeed = 619;

Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }
Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
Vec3f Load(const float v[3]) { return {v[0], v[1], v[2]}; }

// `from`, `to`: the ends between which one random number picks the velocity
void Throw(VehicleSparks* s, const SparkKind& kind, const Vec3f& at, const Vec3f& from, const Vec3f& to, bool rides, uint32_t count,
           uint32_t most)
{
    for (; count > 0u && s->count < most; --count)
    {
        Spark& p = s->sparks[s->count++];
        p.origin = {at.x, at.y + Lerp(-kind.lift, kind.lift, Random01(&s->random)), at.z};
        const float mix = Random01(&s->random);
        p.velocity = Add(from, Mul(Sub(to, from), mix));
        p.age = 0.0f;
        p.life = Lerp(kind.lifeLo, kind.lifeHi, Random01(&s->random));
        p.length = kSegments * Lerp(kind.segmentLo, kind.segmentHi, Random01(&s->random));
        p.halfWidth = Lerp(kind.halfWidthLo, kind.halfWidthHi, Random01(&s->random));
        p.pipe = &kind == &kPipe;
        p.rides = rides;
    }
}

} // namespace

void ResetVehicleSparks(VehicleSparks* s)
{
    s->count = 0u;
    s->owed = 0.0f;
    std::fill(s->gears, s->gears + kMaxEffectVehicles, static_cast<int8_t>(0));
}

void StepVehicleSparks(VehicleSparks* s, const EffectVehicle* vehicles, uint32_t count, const EffectFrame& frame,
                       uint32_t perBurst, uint32_t most)
{
    if (!(frame.dt > 0.0f))
        return;
    most = std::min(most, kMaxSparks);
    Vec3f moved = {0.0f, 0.0f, 0.0f};
    for (uint32_t i = 0u; i < count; ++i)
        if (vehicles[i].slot == 0u && vehicles[i].state)
            moved = Mul(Load(vehicles[i].state->retail.velocity), frame.dt);
    for (uint32_t i = 0u; i < s->count;)
    {
        Spark& p = s->sparks[i];
        p.age += frame.dt;
        if (p.age > p.life)
        {
            p = s->sparks[--s->count];
            continue;
        }
        if (p.rides)
            p.origin = Add(p.origin, moved);
        ++i;
    }
    for (uint32_t i = 0u; i < count; ++i)
    {
        const EffectVehicle& v = vehicles[i];
        if (!v.state || !v.params || !v.state->retail.ready || v.slot >= kMaxEffectVehicles)
            continue;
        const RetailVehicleDynamics& d = v.state->retail;
        if (v.slot == 0u)
        {
            const bool slides = d.sparkSerial != s->seenContact;
            s->seenContact = d.sparkSerial;
            s->owed = slides ? s->owed + static_cast<float>(perBurst) * std::min(frame.dt / kFrame, 3.0f) : 0.0f;
            const uint32_t now = static_cast<uint32_t>(s->owed);
            s->owed -= static_cast<float>(now);
            Vec3f along = Mul(Load(d.forward), -kSpeed); // Against the way the vehicle slides
            if (Dot(along, Load(d.sparkMotion)) > 0.0f)
                along = Mul(along, -1.0f);
            Throw(s, kContact, Load(d.sparkPoint), along, Mul(Load(d.up), kSpeed), true, now, most);
        }

        const int8_t gear = static_cast<int8_t>(d.gear);
        const bool shifted = gear != s->gears[v.slot] && d.throttle > kPipeThrottle;
        s->gears[v.slot] = gear;
        const float top = v.params[kPpTopSpeed] * 0.869565f * 0.277778f;
        const bool fast = top > 0.0f && Length(Load(d.velocity)) > kPipeTopSpeed * top;
        if ((!shifted && !fast) || !v.exhausts || v.exhaustCount == 0u ||
            Length(Sub(v.state->position, frame.eye)) > kPipeRange)
            continue;
        const float* m = v.chassis.m;
        const uint32_t pipes = std::min(v.exhaustCount, kMaxExhausts);
        const float chance = std::min(1.0f, frame.dt / (kFrame * 16.0f * static_cast<float>(pipes)));
        for (uint32_t k = 0u; k < pipes; ++k)
        {
            if (!shifted && Random01(&s->random) >= chance)
                continue;
            const auto turn = [m](const Vec3f& a) {
                return Vec3f{a.x * m[0] + a.y * m[4] + a.z * m[8], a.x * m[1] + a.y * m[5] + a.z * m[9],
                             a.x * m[2] + a.y * m[6] + a.z * m[10]};
            };
            const Vec3f jet = Mul(turn(v.exhausts[k].direction), kPipeSpeed);
            const Vec3f spread = {kPipeSpread, kPipeSpread, kPipeSpread};
            Throw(s, kPipe, Add(turn(v.exhausts[k].position), {m[12], m[13], m[14]}), Add(jet, spread), Sub(jet, spread),
                  v.slot == 0u, perBurst > 0u ? 1u : 0u, most);
        }
    }
    s->peak = std::max(s->peak, s->count);
}

uint32_t PackVehicleSparks(const VehicleSparks& s, const Vec3f& eye, const Vec3f& view, SpecialEffectsVertex* out,
                           bool doubled)
{
    uint32_t quads = 0u;
    for (uint32_t i = 0u; i < s.count; ++i)
    {
        const Spark& p = s.sparks[i];
        const SparkKind& kind = p.pipe ? kPipe : kContact;
        const float t = p.age;
        if (!(t > 0.0f)) // Its streak has no length yet
            continue;
        const Vec3f head = Add(p.origin, Add(Mul(p.velocity, t), {0.0f, 0.5f * kind.fall * t * t, 0.0f}));
        const Vec3f to = Sub(head, eye);
        if (Dot(to, view) < 0.3f)
            continue;
        const Vec3f speed = Add(p.velocity, {0.0f, kind.fall * t, 0.0f});
        const float pace = Length(speed);
        const Vec3f side = Cross(speed, to);
        const float width = Length(side);
        if (pace < 1.0e-3f || width < 1.0e-4f)
            continue;
        const Vec3f half = Mul(side, p.halfWidth / width);
        const Vec3f tail = Sub(head, Mul(speed, std::min(p.length, pace * t) / pace)); // Not longer than its way so far
        const uint16_t rgba[4] = {Half(kind.colour[0]), Half(kind.colour[1]), Half(kind.colour[2]),
                                  Half(std::sqrt(std::sqrt(std::max(0.0f, 1.0f - t / p.life))))};
        // The order of a quad, and of an octagon with every corner twice
        static constexpr uint8_t kQuad[4] = {0u, 1u, 2u, 3u}, kRound[8] = {0u, 0u, 1u, 1u, 3u, 3u, 2u, 2u};
        for (uint32_t n = 0u; n < (doubled ? 8u : 4u); ++n)
        {
            const uint32_t k = doubled ? kRound[n] : kQuad[n];
            const Vec3f at = Add(k >= 2u ? tail : head, Mul(half, (k & 1u) ? 1.0f : -1.0f));
            *out = SpecialEffectsVertex();
            out->positionRotation[0] = at.x;
            out->positionRotation[1] = at.y;
            out->positionRotation[2] = at.z;
            out->uvscale[0] = Half(k >= 2u ? 1.0f : 0.0f);
            out->uvscale[1] = Half((k & 1u) ? 1.0f : 0.0f);
            for (int c = 0; c < 4; ++c)
                out->rgba[c] = rgba[c];
            ++out;
        }
        ++quads;
    }
    return quads;
}

} // namespace fuelgx
