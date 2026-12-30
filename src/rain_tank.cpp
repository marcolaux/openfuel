#include "fuelgx/rain_tank.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/vehicle_effects.h"

namespace fuelgx
{
namespace
{

// The drops
constexpr float kDropGrey = 2.0f;                        // Param 5040
constexpr float kLeanMax = 5.0f, kLeanVehicle = -0.1f;   // 5042, 5043
constexpr float kLeanWind = 0.3f, kVehicleShare = 0.25f; // of the wind; of the way to the vehicle's velocity in a step
constexpr float kWidthFar = 0.04f, kWidthNear = 0.03f;   // half a drop, metres
constexpr float kLength = 3.0f, kOwnLean = 0.3f;         // half a drop, metres; share of a drop's own lean
constexpr float kDropAlpha = 0.1f;
constexpr float kAhead = 40.0f; // 5049, metres
constexpr float kFall = -3.0f;  // 5058, half boxes a second

// The splashes
constexpr float kSplashGrey = 4.0f, kSplashAlpha = 0.08f; // 5030..5033
constexpr float kSplashSize = 0.08f;                      // half a side, metres
constexpr float kSplashAbove = 0.2f;                      // the ground, metres
constexpr float kSplashPictures = 16.0f;
constexpr uint32_t kSplashesPerStep = 32u;

// The mist
constexpr float kMistGrey = 2.0f, kMistAlpha = 0.3f;            // Param 5054 to 5057
constexpr float kMistSizeLo = 40.0f, kMistSizeHi = 45.0f;       // 5050, 5051
constexpr float kMistLifeLo = 1.0f, kMistLifeHi = 1.8f;         // 5052, 5053
constexpr float kMistWaitLo = 0.2f, kMistWaitHi = 3.0f;         // 5059, 5060
constexpr float kMistAwayLo = 20.0f, kMistAwayHi = 30.0f;       // 5061, 5062; both axes get it, so 28 to 42 m
constexpr float kMistBox = 4.0f, kMistAbove = 25.0f;            // 5063
constexpr float kMistRollLo = 0.2f, kMistRollHi = 0.5f;         // rad/s

constexpr uint16_t kCorner[2] = {0xBC00u, 0x3C00u}; // -1 and 1 as FLOAT16

float Next(uint32_t* seed) // 0..1
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return static_cast<float>(*seed >> 8) * (1.0f / 16777216.0f);
}

// 0 and what a drop or a splash needs, all of them 0..1 and without a remainder
uint16_t Half(float v)
{
    uint32_t bits;
    std::memcpy(&bits, &v, 4u);
    return bits == 0u ? 0u : static_cast<uint16_t>((((bits >> 23) - 112u) << 10) | ((bits >> 13) & 0x3FFu));
}

} // namespace

void StepRainTank(RainTank* tank, float amount, const Vec3f& vehicle, const Vec3f& wind, float dt)
{
    if (!tank || !(amount > 0.0f) || !(dt > 0.0f))
        return;
    Vec3f& v = tank->vehicle;
    v.x += kVehicleShare * (vehicle.x - v.x);
    v.y += kVehicleShare * (vehicle.y - v.y);
    v.z += kVehicleShare * (vehicle.z - v.z);
    Vec3f a = {kLeanVehicle * v.x + kLeanWind * wind.x, kLeanVehicle * v.y + kLeanWind * wind.y, kLeanVehicle * v.z + kLeanWind * wind.z};
    const float length = std::sqrt(a.x * a.x + a.y * a.y + a.z * a.z);
    if (length > kLeanMax)
    {
        const float f = kLeanMax / length;
        a = {a.x * f, a.y * f, a.z * f};
    }
    tank->lean = a;
    // vh_rain repeats itself after a way of 2; small numbers stay exact
    tank->fallen.x = std::fmod(tank->fallen.x + dt * 0.5f * a.x, 2.0f);
    tank->fallen.y = std::fmod(tank->fallen.y + dt * (a.y + kFall), 2.0f);
    tank->fallen.z = std::fmod(tank->fallen.z + dt * 0.5f * a.z, 2.0f);
}

void StepRainMist(RainMist* mist, float amount, const Vec3f& vehicle, const Vec3f& wind, uint32_t puffs, float dt)
{
    if (!mist || !(dt > 0.0f))
        return;
    for (uint32_t i = 0u; i < mist->count;)
    {
        RainMist::Puff& p = mist->puffs[i];
        p.age += dt;
        if (p.age > p.life)
        {
            p = mist->puffs[--mist->count];
            continue;
        }
        p.at = {p.at.x + p.velocity.x * dt, p.at.y + p.velocity.y * dt, p.at.z + p.velocity.z * dt};
        p.roll += p.rollSpeed * dt;
        ++i;
    }
    mist->wait -= dt;
    if (!(amount >= 1.0f) || puffs == 0u || mist->wait > 0.0f)
        return;
    const auto between = [mist](float lo, float hi) { return lo + Next(&mist->random) * (hi - lo); };
    mist->wait = between(kMistWaitLo, kMistWaitHi);
    const float first = between(-3.14159265f, 3.14159265f), away = between(kMistAwayLo, kMistAwayHi);
    for (uint32_t i = 0u; i < puffs && mist->count < kMaxRainMist; ++i)
    {
        const float angle = first + static_cast<float>(i) * (6.28318531f / static_cast<float>(puffs)), c = std::cos(angle), s = std::sin(angle);
        RainMist::Puff& p = mist->puffs[mist->count++];
        p = RainMist::Puff();
        p.at = {vehicle.x + (c - s) * away + between(-kMistBox, kMistBox),
                vehicle.y + kMistAbove + between(-0.5f * kMistBox, 0.5f * kMistBox),
                vehicle.z + (s + c) * away + between(-kMistBox, kMistBox)};
        p.velocity = {between(0.8f * wind.x, wind.x), between(0.8f * wind.y - 12.0f, wind.y - 16.0f), between(0.8f * wind.z, wind.z)};
        p.life = between(kMistLifeLo, kMistLifeHi);
        p.size = between(kMistSizeLo, kMistSizeHi);
        p.rollSpeed = between(kMistRollLo, kMistRollHi);
    }
}

uint32_t FillRainMist(const RainMist& mist, const Vec3f& eye, const Vec3f& forward, SpecialEffectsVertex* out)
{
    uint32_t quads = 0u;
    for (uint32_t i = 0u; i < mist.count; ++i)
    {
        const RainMist::Puff& p = mist.puffs[i];
        const float u = p.age / p.life, size = p.size * (0.75f * u + 0.25f), alpha = kMistAlpha * std::sin(3.14159265f * u);
        const float depth = (p.at.x - eye.x) * forward.x + (p.at.y - eye.y) * forward.y + (p.at.z - eye.z) * forward.z;
        if (!(alpha > 0.004f) || depth < 0.3f) // the quad stands upright to the view
            continue;
        for (uint32_t c = 0u; c < 4u; ++c, ++out)
        {
            // Picture 0x2E of FX_ATLAS_0, that of the axle dust
            const float place[4] = {p.at.x, p.at.y, p.at.z, p.roll};
            std::memcpy(out->positionRotation, place, sizeof(place));
            out->uvscale[0] = Half((c >> 1) != 0u ? 1.0f : 0.75f);
            out->uvscale[1] = Half((c & 1u) != 0u ? 0.5f : 0.75f);
            out->uvscale[2] = static_cast<uint16_t>(Half(size) | ((c >> 1) != 0u ? 0u : 0x8000u));
            out->uvscale[3] = static_cast<uint16_t>(Half(size) | ((c & 1u) != 0u ? 0u : 0x8000u));
            out->rgba[0] = out->rgba[1] = out->rgba[2] = Half(kMistGrey);
            out->rgba[3] = Half(alpha);
        }
        ++quads;
    }
    return quads;
}

uint32_t RainCount(float amount, uint32_t full)
{
    return static_cast<uint32_t>(std::clamp(amount, 0.0f, 1.0f) * static_cast<float>(full));
}

float SplashStart(uint32_t i)
{
    // The original's go down evenly over all 1024, so that those of light rain are all at the same picture. Here every number of them is spread.
    uint32_t turned = 0u;
    for (uint32_t bit = 0u; bit < 10u; ++bit)
        turned |= ((i >> bit) & 1u) << (9u - bit);
    return static_cast<float>(turned) * (kSplashSeconds / static_cast<float>(kRainSplashes));
}

void StepRainSplashes(RainSplashes* s, float amount, const Vec3f& vehiclePosition, SplashGround ground, void* user, float dt)
{
    const uint32_t count = RainCount(amount, kRainSplashes);
    if (!s || !ground || count == 0u || !(dt > 0.0f))
        return;
    if (s->seed == 0u)
    {
        s->seed = 0x5241494Eu;
        for (uint32_t i = 0u; i < kRainSplashes; ++i)
            s->splashes[i].age = SplashStart(i);
    }
    ++s->steps;
    s->time = std::fmod(s->time + dt, kSplashSeconds);
    for (RainSplashes::Splash& p : s->splashes)
        p.age += dt;
    if (s->next >= count)
        s->next = 0u;
    uint32_t moved = 0u;
    for (uint32_t looked = 0u; looked < count && moved < kSplashesPerStep; ++looked)
    {
        RainSplashes::Splash& p = s->splashes[s->next];
        s->next = s->next + 1u < count ? s->next + 1u : 0u;
        if (p.age <= kSplashSeconds)
            continue;
        const uint32_t at = s->nextPlace;
        s->nextPlace = at + 1u < kSplashPlaces ? at + 1u : 0u;
        Vec3f& place = s->places[at];
        const float dx = place.x - vehiclePosition.x, dy = place.y - vehiclePosition.y, dz = place.z - vehiclePosition.z;
        if (!s->known[at] || dx * dx + dy * dy + dz * dz > kSplashRange * kSplashRange)
        {
            place.x = vehiclePosition.x + kSplashRange * (2.0f * Next(&s->seed) - 1.0f);
            place.z = vehiclePosition.z + kSplashRange * (2.0f * Next(&s->seed) - 1.0f);
            place.y = ground(place.x, place.z, user) + kSplashAbove;
            s->known[at] = true;
        }
        p.place = place;
        p.mirrored = !p.mirrored;
        p.age = std::fmod(p.age, kSplashSeconds);
        p.changed = s->steps;
        ++moved;
    }
}

uint32_t FillRainDrops(SpecialEffectsVertex* out, uint32_t drops, uint32_t seed)
{
    // Picture 50 of FX_ATLAS_0, 1/32 of it from .8125, .875 on, holds four drops side by side: the middle half of one's quarter.
    constexpr float kU = 0.8125f, kSide = 0.03125f;
    const uint16_t v[2] = {Half(0.875f + kSide), Half(0.875f)};
    for (uint32_t i = 0u; i < drops; ++i)
    {
        // The whole part of the last number leans the drop in x, the fraction in z
        float place[4];
        for (uint32_t k = 0u; k < 3u; ++k)
            place[k] = 2.0f * Next(&seed) - 1.0f;
        place[3] = 1.0f + std::floor(999.0f * Next(&seed));
        place[3] += Next(&seed);
        const float u0 = kU + kSide / 16.0f + kSide / 4.0f * std::floor(4.0f * Next(&seed));
        const uint16_t u[2] = {Half(u0), Half(u0 + kSide / 8.0f)};
        for (uint32_t c = 0u; c < 4u; ++c, ++out)
        {
            std::memcpy(out->positionRotation, place, sizeof(place));
            out->uvscale[0] = u[c >> 1];
            out->uvscale[1] = v[c & 1u];
            out->uvscale[2] = kCorner[c >> 1];
            out->uvscale[3] = kCorner[c & 1u];
            std::memset(out->rgba, 0, sizeof(out->rgba)); // not read
        }
    }
    return seed;
}

uint32_t FillRainSplashes(const RainSplashes& s, uint32_t since, SpecialEffectsVertex* out, uint32_t count)
{
    const uint16_t u[2] = {0u, Half(1.0f / kSplashPictures)}, v[2] = {Half(1.0f), 0u};
    uint32_t written = 0u;
    for (uint32_t i = 0u; i < std::min(count, kRainSplashes); ++i)
    {
        const RainSplashes::Splash& p = s.splashes[i];
        if (p.changed <= since)
            continue;
        ++written;
        SpecialEffectsVertex* q = out + i * 4u;
        for (uint32_t c = 0u; c < 4u; ++c, ++q)
        {
            const float place[4] = {p.place.x, p.place.y, p.place.z, SplashStart(i)};
            std::memcpy(q->positionRotation, place, sizeof(place));
            q->uvscale[0] = u[(c >> 1) ^ (p.mirrored ? 1u : 0u)];
            q->uvscale[1] = v[c & 1u];
            q->uvscale[2] = kCorner[c >> 1];
            q->uvscale[3] = kCorner[c & 1u];
            std::memset(q->rgba, 0, sizeof(q->rgba)); // not read
        }
    }
    return written;
}

void RainConstants(const RainTank& tank, const Vec3f& eye, const Vec3f& right, const Vec3f& up, const Vec3f& forward,
                   float out[kRainConstantVectors][4])
{
    // 0x005E1CB0 turns the way of a second into the camera's axes as if it were already in them
    const Vec3f& a = tank.lean;
    const float x = 0.5f * a.x, y = 0.5f * (a.y + kFall), z = 0.5f * a.z + kAhead;
    const float c[kRainConstantVectors][4] = {
        {kDropGrey, kDropGrey, kDropGrey, 0.0f}, // the vertex program puts the alpha
        {a.x, a.y + kFall, a.z, kRainBoxHalf},
        {kWidthFar, kWidthNear, kLength, kOwnLean},
        {kDropAlpha, kDropAlpha, 0.0f, 0.0f},
        {eye.x + right.x * x + up.x * y + forward.x * z, eye.y + right.y * x + up.y * y + forward.y * z,
         eye.z + right.z * x + up.z * y + forward.z * z, 0.0f},
        {tank.fallen.x, tank.fallen.y, tank.fallen.z, 1.0f},
        {0.0f, 0.0f, 0.0f, 0.0f}, // a box without rain, of no size
        {0.0f, 0.0f, 0.0f, 0.0f},
    };
    std::memcpy(out, c, sizeof(c));
}

void SplashConstants(const RainSplashes& s, float out[kSplashConstantVectors][4])
{
    const float c[kSplashConstantVectors][4] = {
        {kSplashGrey, kSplashGrey, kSplashGrey, kSplashAlpha},
        {0.0f, 0.0f, 0.0f, kSplashRange},
        {kSplashSize, kSplashSize, 0.1f, 0.0f},
        {0.0f, 0.0f, 1.0f / kSplashPictures, 0.0f},
        {s.time, kSplashSeconds, kSplashPictures, 0.0f},
    };
    std::memcpy(out, c, sizeof(c));
}

} // namespace fuelgx
