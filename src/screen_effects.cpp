// src/screen_effects.cpp
#include "fuelgx/screen_effects.h"

#include <algorithm>
#include <cmath>

#include "vehicle_effects_math.h"

namespace fuelgx
{

namespace
{

constexpr float kSplatLife = 4.0f;
constexpr float kMinSpeed = 3.0f;       // m/s, for mud and splashes
constexpr float kMinDepth = 0.01f;      // Metres
constexpr float kMinWetness = 0.05f;
constexpr float kMinDirt = 0.1f;        // Below it the edges are clean
constexpr float kPi = 3.14159265f;

ScreenSplat* NewSplat(ScreenEffects* fx, ScreenSplatKind kind)
{
    if (fx->count == kMaxScreenSplats)
        return nullptr;
    ScreenSplat& s = fx->splats[fx->count++];
    s = ScreenSplat();
    s.kind = kind;
    return &s;
}

float Between(ScreenEffects* fx, float lo, float hi)
{
    return Lerp(lo, hi, Random01(&fx->random));
}

uint32_t Pick(ScreenEffects* fx, uint32_t count)
{
    return std::min(static_cast<uint32_t>(Random01(&fx->random) * static_cast<float>(count)), count - 1u);
}

// Low in the middle of the screen, up to the upper edge at the sides
void PlaceLow(ScreenEffects* fx, ScreenSplat* s)
{
    s->x = Between(fx, -1.0f, 1.0f);
    s->y = (0.7f * std::fabs(s->x) + 0.3f) * Random01(&fx->random) - 1.0f;
}

// 0x00600A40
void AddDrop(ScreenEffects* fx)
{
    ScreenSplat* s = NewSplat(fx, ScreenSplatKind::Drop);
    if (!s)
        return;
    s->sizeX = s->sizeY = Between(fx, 0.01f, 0.03f);
    const float x = std::sqrt(Random01(&fx->random)), y = std::sqrt(Random01(&fx->random)); // More at the edges
    s->x = Random01(&fx->random) < 0.5f ? x : -x;
    s->y = Random01(&fx->random) < 0.5f ? y : -y;
    s->turn = Between(fx, -kPi, kPi);
    const uint32_t cell = Pick(fx, 4u);
    const float u = (cell & 1u) ? 0.5f : 0.0f, v = (cell & 2u) ? 0.5f : 0.0f;
    s->uv[0] = u;
    s->uv[1] = v + 0.5f;
    s->uv[2] = u + 0.5f;
    s->uv[3] = v;
}

// 0x00600D10. The first two wheels splash to the left, the others to the right.
void AddSplash(ScreenEffects* fx, bool left, bool right)
{
    ScreenSplat* s = NewSplat(fx, ScreenSplatKind::Splash);
    if (!s)
        return;
    s->sizeX = s->sizeY = Between(fx, 0.3f, 0.6f);
    PlaceLow(fx, s);
    if (!left)
        s->x = std::fabs(s->x);
    if (!right)
        s->x = -std::fabs(s->x);
    s->age = kSplatLife / 256.0f;
}

// 0x005FFF30
void AddMud(ScreenEffects* fx)
{
    ScreenSplat* s = NewSplat(fx, ScreenSplatKind::Mud);
    if (!s)
        return;
    s->sizeX = s->sizeY = Between(fx, 0.3f, 0.5f);
    PlaceLow(fx, s);
    s->turn = Between(fx, -kPi, kPi);
    s->picture = static_cast<uint8_t>(Pick(fx, 3u));
}

// 0x005FFA70
void AddDirt(ScreenEffects* fx)
{
    struct Strip
    {
        float sizeX, sizeY, x, y, uv[4];
    };
    static constexpr float kWide = 16.0f / 9.0f;
    static constexpr Strip kStrips[4] = {
        {kWide, 0.05f, 0.0f, 0.95f, {0.0f, 0.05f, 1.0f, 0.0f}},
        {kWide, 0.25f, 0.0f, -0.75f, {0.0f, 1.0f, 1.0f, 0.75f}},
        {0.1f * kWide, 0.7f, -0.9f, 0.2f, {0.0f, 0.75f, 0.1f, 0.05f}},
        {0.1f * kWide, 0.7f, 0.9f, 0.2f, {0.9f, 0.75f, 1.0f, 0.05f}},
    };
    for (const Strip& strip : kStrips)
        if (ScreenSplat* s = NewSplat(fx, ScreenSplatKind::Dirt))
        {
            s->sizeX = strip.sizeX;
            s->sizeY = strip.sizeY;
            s->x = strip.x;
            s->y = strip.y;
            std::copy(std::begin(strip.uv), std::end(strip.uv), s->uv);
        }
}

// 0x00600F70: the wind of driving pushes water outwards and up, on a standing vehicle it runs down.
void MoveWater(ScreenSplat* s, float push, float dt)
{
    float x = s->x, y = s->y;
    const float square = x * x + y * y;
    if (square > 1.0e-6f)
    {
        const float scale = 0.05f * push / std::sqrt(square);
        x *= scale;
        y *= scale;
    }
    s->x += push * x * dt;
    s->y += ((y + 0.05f) * push - 0.05f) * dt;
}

} // namespace

void ResetScreenEffects(ScreenEffects* fx)
{
    const uint32_t random = fx->random;
    *fx = ScreenEffects();
    fx->random = random;
}

void StepScreenEffects(ScreenEffects* fx, const ScreenEffectInput& in, float dt)
{
    if (!(dt > 0.0f))
        return;
    bool smokes = false;
    for (uint32_t w = 0u; in.wheels && w < kRetailMaxWheels; ++w)
    {
        const WheelSubEmitter& smoke = in.wheels[w].parts[kPartSmoke];
        if (!smoke.on)
            continue;
        smokes = true;
        const float* c = smoke.next.rgba; // 0x005EEFC0, per frame and not per second
        fx->dirtColour = {Lerp(fx->dirtColour.x, c[0], 0.1f), Lerp(fx->dirtColour.y, c[1], 0.1f),
                          Lerp(fx->dirtColour.z, c[2], 0.1f)};
    }
    // Old ones go first; the original also ages them before it adds new ones
    uint32_t kept = 0u;
    const bool dirty = in.frontDirt > kMinDirt, wasDirty = fx->dirt > kMinDirt;
    for (uint32_t i = 0u; i < fx->count; ++i)
    {
        ScreenSplat& s = fx->splats[i];
        s.age += dt;
        if (s.kind == ScreenSplatKind::Dirt ? dirty : s.age <= kSplatLife)
            fx->splats[kept++] = s;
    }
    fx->count = kept;
    fx->dirt = in.frontDirt;
    if (dirty && !wasDirty)
        AddDirt(fx);

    // 0x005FD390
    if (in.wetness > kMinWetness)
    {
        fx->dropTimer -= dt;
        if (fx->dropTimer <= 0.0f)
        {
            fx->dropTimer = Between(fx, 0.0f, 0.05f * (15.0f * (1.0f - in.wetness) + 1.0f));
            AddDrop(fx);
        }
    }
    fx->splashTimer -= dt;
    if (fx->splashTimer <= 0.0f && in.speed >= kMinSpeed && in.waterDepth)
    {
        const bool left = in.waterDepth[0] > kMinDepth || in.waterDepth[1] > kMinDepth;
        const bool right = in.waterDepth[2] > kMinDepth || in.waterDepth[3] > kMinDepth;
        if (left || right)
        {
            fx->splashTimer = Between(fx, 0.1f, 0.5f);
            AddSplash(fx, left, right);
        }
    }
    // 0x005FD270
    fx->mudTimer -= dt;
    if (fx->mudTimer <= 0.0f && in.speed >= kMinSpeed && smokes)
    {
        fx->mudTimer = Between(fx, 0.7f, 1.0f);
        AddMud(fx);
    }

    const float push = Clamp(0.5f * in.speed, 0.0f, 1.0f);
    for (uint32_t i = 0u; i < fx->count; ++i)
        if (fx->splats[i].kind == ScreenSplatKind::Splash || fx->splats[i].kind == ScreenSplatKind::Drop)
            MoveWater(&fx->splats[i], push, dt);
}

uint32_t PackScreenSplats(const ScreenEffects& fx, ScreenSplatKind kind, uint32_t picture, SpecialEffectsVertex* out,
                          bool mudPlace)
{
    uint32_t quads = 0u;
    for (uint32_t i = 0u; i < fx.count; ++i)
    {
        const ScreenSplat& s = fx.splats[i];
        if (s.kind != kind || s.picture != picture)
            continue;
        float rgba[4] = {0.5f, 0.5f, 0.5f, 1.0f - s.age / kSplatLife};
        if (kind == ScreenSplatKind::Dirt) // 0x005FF8B0; above 1 the shader goes on to the dirtier channel
        {
            rgba[0] = 3.0f * fx.dirtColour.x;
            rgba[1] = 3.0f * fx.dirtColour.y;
            rgba[2] = 3.0f * fx.dirtColour.z;
            rgba[3] = 2.0f * fx.dirt;
        }
        const float cosine = std::cos(s.turn), sine = std::sin(s.turn);
        for (uint32_t k = 0u; k < 4u; ++k, ++out) // 0x005FBDD0
        {
            const bool right = (k & 2u) != 0u, up = (k & 1u) != 0u;
            if (mudPlace && kind == ScreenSplatKind::Mud) // as in vh_screendirt
            {
                constexpr float kAspect = 960.0f / 544.0f;
                const float sx = right ? s.sizeX : -s.sizeX, sy = up ? s.sizeY : -s.sizeY;
                rgba[0] = 0.5f + 0.5f * (s.x + (sx * cosine - sy * sine) / kAspect);
                rgba[1] = 0.5f - 0.5f * (s.y + sx * sine + sy * cosine);
            }
            out->positionRotation[0] = s.x;
            out->positionRotation[1] = s.y;
            out->positionRotation[2] = 0.0f;
            out->positionRotation[3] = s.turn;
            out->uvscale[0] = Half(s.uv[right ? 2 : 0]);
            out->uvscale[1] = Half(s.uv[up ? 3 : 1]);
            out->uvscale[2] = Half(right ? s.sizeX : -s.sizeX);
            out->uvscale[3] = Half(up ? s.sizeY : -s.sizeY);
            for (uint32_t c = 0u; c < 4u; ++c)
                out->rgba[c] = Half(rgba[c]);
        }
        ++quads;
    }
    return quads;
}

} // namespace fuelgx
