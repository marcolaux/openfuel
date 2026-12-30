// weather_daylight.cpp
//
// Strictly zero retail game asset bytes or strings embedded.

#include "fuelgx/weather_daylight.h"
#include "fuelgx/tunable.h"
#include "fuelgx/world_axes.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>

#ifdef __vita__
#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/picture_exposure.h"
#include "fuelgx/sky_patches.h"
#include "fuelgx/world_lod.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{
namespace
{

constexpr float kPi = 3.14159265358979323846f;
constexpr float kParticleBoxHalfExtent = 28.0f;
constexpr float kParticleBoxSize = kParticleBoxHalfExtent * 2.0f;
constexpr float kParticleForwardOffset = 14.0f;

tune::Tunable gHazeScale("hazescale", 100); // percent of atmospheric scattering/haze density (100 = retail)
tune::Tunable gSkySectors("skysectors", 0); // 1: only the patches of the sky dome in view are drawn (sky_patches.h)

inline float Clampf(float x, float lo, float hi)
{
    if (x < lo) return lo;
    if (x > hi) return hi;
    return x;
}

inline float Lerpf(float a, float b, float t)
{
    return a + (b - a) * t;
}

inline Vec3f LerpVec3(const Vec3f& a, const Vec3f& b, float t)
{
    return {Lerpf(a.x, b.x, t), Lerpf(a.y, b.y, t), Lerpf(a.z, b.z, t)};
}

inline float Smoothstep01(float t)
{
    const float c = Clampf(t, 0.0f, 1.0f);
    return c * c * (3.0f - 2.0f * c);
}

inline float WrapHours24(float h)
{
    if (!std::isfinite(h))
        return 13.5f;
    float r = std::fmod(h, 24.0f);
    if (r < 0.0f)
        r += 24.0f;
    if (r >= 24.0f)
        r = 0.0f;
    return r;
}

inline Vec3f NormalizeVec3Safe(const Vec3f& v, const Vec3f& fallback)
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!std::isfinite(lenSq) || lenSq < 1e-8f)
        return fallback;
    const float invLen = 1.0f / std::sqrt(lenSq);
    return {v.x * invLen, v.y * invLen, v.z * invLen};
}

inline WeatherPreset SanitizePreset(WeatherPreset p)
{
    const uint32_t idx = static_cast<uint32_t>(p);
    if (idx >= static_cast<uint32_t>(WeatherPreset::Count))
        return WeatherPreset::Clear;
    return p;
}

// ---------------------------------------------------------------------------------------------------------
// Weather presets
// ---------------------------------------------------------------------------------------------------------

// For Options > WEATHER and the race editor; everywhere else the amounts come from the races and the maps of the world (race_weather.h).
// The presets below stand for typical results. Clear is the weather of the seven traced frames. The rest is game play.
struct WeatherPresetParams
{
    RetailWeather retail;
    float wetness;
    float dustIntensity;
    float rainIntensity;
    float roadGripMultiplier;
};

const WeatherPresetParams& GetPresetParams(WeatherPreset preset)
{
    static constexpr WeatherPresetParams kTable[static_cast<size_t>(WeatherPreset::Count)] = {
        //  cloud  fog    rain   snow     wet    dust   rain   grip
        {{0.00f, 0.00f, 0.00f, 0.00f}, 0.00f, 0.00f, 0.00f, 1.00f}, // Clear
        {{0.35f, 0.00f, 0.00f, 0.00f}, 0.00f, 0.00f, 0.00f, 1.00f}, // PartlyCloudy
        {{0.85f, 0.15f, 0.00f, 0.00f}, 0.15f, 0.00f, 0.00f, 0.96f}, // Overcast
        {{0.50f, 0.80f, 0.00f, 0.00f}, 0.00f, 1.00f, 0.00f, 0.90f}, // DustStorm
        {{1.00f, 0.40f, 1.00f, 0.00f}, 1.00f, 0.00f, 1.00f, 0.84f}, // RainStorm
        {{0.10f, 0.10f, 0.00f, 0.00f}, 0.00f, 0.12f, 0.00f, 1.00f}, // SunsetHaze
        {{0.00f, 0.00f, 0.00f, 0.00f}, 0.00f, 0.00f, 0.00f, 1.00f}, // NightClear
    };
    return kTable[static_cast<size_t>(SanitizePreset(preset))];
}

// The rain is the wetness of the ground (0x005B9668 writes it to what gGlobalWetness reads). How it falls and takes grip is that of
// RainStorm in proportion, our own: it was not followed to the tyres.
WeatherPresetParams ParamsOfAmounts(const WeatherAmounts& a)
{
    WeatherPresetParams out = {};
    out.retail = {a.cloud, a.fog, a.rain, a.snow};
    out.wetness = a.rain;
    out.rainIntensity = a.rain;
    out.roadGripMultiplier = Lerpf(1.0f, 0.84f, a.rain);
    return out;
}

WeatherPresetParams BlendPresetParams(const WeatherPresetParams& a, const WeatherPresetParams& b, float t)
{
    WeatherPresetParams out;
    out.retail.cloud = Lerpf(a.retail.cloud, b.retail.cloud, t);
    out.retail.fog = Lerpf(a.retail.fog, b.retail.fog, t);
    out.retail.rain = Lerpf(a.retail.rain, b.retail.rain, t);
    out.retail.snow = Lerpf(a.retail.snow, b.retail.snow, t);
    out.wetness = Lerpf(a.wetness, b.wetness, t);
    out.dustIntensity = Lerpf(a.dustIntensity, b.dustIntensity, t);
    out.rainIntensity = Lerpf(a.rainIntensity, b.rainIntensity, t);
    out.roadGripMultiplier = Lerpf(a.roadGripMultiplier, b.roadGripMultiplier, t);
    return out;
}

// ---------------------------------------------------------------------------------------------------------
// Deterministic RNG & wrapping helpers for WeatherParticleSystem
// ---------------------------------------------------------------------------------------------------------

uint32_t NextRngU32(uint32_t* state)
{
    uint32_t x = *state;
    if (x == 0u)
        x = 0xF0E12009u;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

float NextRngFloat01(uint32_t* state)
{
    return static_cast<float>(NextRngU32(state) & 0x00FFFFFFu) * (1.0f / 16777216.0f);
}

float WrapCoord(float coord, float center, float halfExtent, float fullSize)
{
    float d = coord - center;
    if (d < -halfExtent || d > halfExtent)
    {
        d = std::fmod(d + halfExtent, fullSize);
        if (d < 0.0f)
            d += fullSize;
        d -= halfExtent;
    }
    return center + d;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. Public Daylight & Weather API
// ---------------------------------------------------------------------------------------------------------

const char* WeatherPresetName(WeatherPreset p)
{
    switch (SanitizePreset(p))
    {
        case WeatherPreset::Clear:        return "CLEAR";
        case WeatherPreset::PartlyCloudy: return "CLOUDY";
        case WeatherPreset::Overcast:     return "OVERCAST";
        case WeatherPreset::DustStorm:    return "DUST STORM";
        case WeatherPreset::RainStorm:    return "RAIN STORM";
        case WeatherPreset::SunsetHaze:   return "GOLDEN HOUR";
        case WeatherPreset::NightClear:   return "NIGHT";
        default:                          return "CLEAR";
    }
}

float SuggestedHourForPreset(WeatherPreset preset)
{
    switch (SanitizePreset(preset))
    {
        case WeatherPreset::Clear:        return 13.5f;
        case WeatherPreset::PartlyCloudy: return 10.0f;
        case WeatherPreset::Overcast:     return 15.0f;
        case WeatherPreset::DustStorm:    return 16.5f;
        case WeatherPreset::RainStorm:    return 14.0f;
        case WeatherPreset::SunsetHaze:   return 21.0f; // the retail sun sets at 22:00
        case WeatherPreset::NightClear:   return 22.5f;
        default:                          return 13.5f;
    }
}

void InitWeatherDaylight(WeatherDaylightState* state, WeatherPreset preset, float hour)
{
    if (!state)
        return;
    const WeatherPreset clean = SanitizePreset(preset);
    const wind::State wind = state->wind; // goes on blowing
    *state = WeatherDaylightState();
    state->wind = wind;
    state->currentPreset = clean;
    state->targetPreset = clean;
    state->timeOfDayHours = WrapHours24(hour);
    state->transitionAlpha = 1.0f;
}

void SetWeatherAmounts(WeatherDaylightState* state, const WeatherAmounts& amounts)
{
    if (!state)
        return;
    state->given = amounts;
    state->hasAmounts = true;
    const WeatherAmounts a = CloseAmounts(amounts, state->map, state->mapY);
    state->amounts = a;
    state->windVelocity = wind::Now(state->wind, wind::kFull * a.wind);
    state->currentPreset = state->targetPreset = a.rain >= 0.3f    ? WeatherPreset::RainStorm
                                                 : a.cloud >= 0.6f ? WeatherPreset::Overcast
                                                 : a.cloud >= 0.2f ? WeatherPreset::PartlyCloudy
                                                                   : WeatherPreset::Clear;
    state->transitionAlpha = 1.0f;
}

void SetWeatherMap(WeatherDaylightState* state, const WeatherMapSample& map, float eyeY)
{
    if (!state || !state->hasAmounts)
        return;
    state->map = map;
    state->mapY = eyeY;
    SetWeatherAmounts(state, WeatherAmounts(state->given));
}

void SetWeatherPreset(WeatherDaylightState* state,
                      WeatherPreset preset,
                      float transitionSec,
                      bool applySuggestedHour)
{
    if (!state)
        return;
    if (state->hasAmounts)
    {
        state->hasAmounts = false;
        state->windVelocity = WeatherDaylightState().windVelocity;
    }
    const WeatherPreset target = SanitizePreset(preset);
    if (applySuggestedHour)
        state->timeOfDayHours = WrapHours24(SuggestedHourForPreset(target));

    if (!std::isfinite(transitionSec) || transitionSec <= 1e-4f || target == state->targetPreset)
    {
        if (transitionSec <= 1e-4f)
        {
            state->currentPreset = target;
            state->targetPreset = target;
            state->transitionAlpha = 1.0f;
            state->transitionDurationSec = 0.0f;
        }
        return;
    }

    if (state->transitionAlpha >= 0.5f)
        state->currentPreset = state->targetPreset;
    state->targetPreset = target;
    state->transitionDurationSec = transitionSec;
    state->transitionAlpha = 0.0f;
}

void CycleWeatherPreset(WeatherDaylightState* state,
                        int delta,
                        float transitionSec,
                        bool applySuggestedHour)
{
    if (!state)
        return;
    constexpr int kCount = static_cast<int>(WeatherPreset::Count);
    const int base = static_cast<int>(SanitizePreset(state->targetPreset));
    int next = (base + delta) % kCount;
    if (next < 0)
        next += kCount;
    SetWeatherPreset(state, static_cast<WeatherPreset>(next), transitionSec, applySuggestedHour);
}

void AdvanceTimeOfDayHours(WeatherDaylightState* state, float deltaHours)
{
    if (!state || !std::isfinite(deltaHours))
        return;
    state->timeOfDayHours = WrapHours24(state->timeOfDayHours + deltaHours);
}

void StepWeatherDaylight(WeatherDaylightState* state, float dt)
{
    if (!state || !std::isfinite(dt) || dt <= 0.0f)
        return;

    if (state->dynamicCycleEnabled && std::isfinite(state->timeScaleHoursPerSec) &&
        state->timeScaleHoursPerSec != 0.0f)
    {
        state->timeOfDayHours = WrapHours24(state->timeOfDayHours + state->timeScaleHoursPerSec * dt);
    }

    if (state->transitionAlpha < 1.0f)
    {
        if (std::isfinite(state->transitionDurationSec) && state->transitionDurationSec > 1e-4f)
            state->transitionAlpha += dt / state->transitionDurationSec;
        else
            state->transitionAlpha = 1.0f;

        if (state->transitionAlpha >= 1.0f)
        {
            state->transitionAlpha = 1.0f;
            state->currentPreset = SanitizePreset(state->targetPreset);
        }
    }
}

void EvaluateWeatherDaylight(const WeatherDaylightState& state, const WeatherView& view, WeatherFrameOutput* out)
{
    if (!out)
        return;

    WeatherFrameOutput res;
    const float hour = WrapHours24(state.timeOfDayHours);
    const WeatherPresetParams p = state.hasAmounts
        ? ParamsOfAmounts(state.amounts)
        : BlendPresetParams(GetPresetParams(state.currentPreset), GetPresetParams(state.targetPreset), Smoothstep01(state.transitionAlpha));

    RetailLightInputs in;
    in.hour = hour;
    in.weather = p.retail;
    in.weather.fog = std::max(in.weather.fog, view.leastFog);
    in.eye = view.eye;
    in.minGroundY = view.minGroundY;
    in.humidity = HazeHumidity(view.humidity, p.retail);
    const int hazePct = gHazeScale.get();
    in.hazeScale = hazePct == 100 ? 1.0f : Clampf(static_cast<float>(hazePct), 25.0f, 800.0f) * 0.01f;
    in.rootFog = view.rootFog;
    const RetailWeather shown = in.weather;
    if (!view.rootFog)
        in.weather.fog = HazeFog(in.weather);
    EvaluateRetailLight(in, &res.light);
    if (view.rootFog && view.stormAmount > 0.0f && view.stormAmount < 1.0f)
    {
        // By the root the sun is nine tenths gone in very thin fog already: near a storm it goes evenly instead
        RetailLight outside, inside;
        RetailLightInputs at = in;
        at.weather = p.retail;
        EvaluateRetailLight(at, &outside);
        at.weather.fog = 1.0f;
        EvaluateRetailLight(at, &inside);
        for (int i : {0, 2}) // C_SCATTERCONSTANTS1.x and .z
            res.light.scatter[0][i] = Lerpf(outside.scatter[0][i], inside.scatter[0][i], view.stormAmount);
    }
    SetCurrentRetailLight(res.light);

    res.retail = shown;
    res.lighting.sunDir = res.light.lightDir;
    res.lighting.sunColor = res.light.sunColor;
    res.lighting.ambientColor = res.light.ambient;
    res.lighting.skyDir = res.light.skyDir;
    res.lighting.skyColor = res.light.skyColor;
    res.lighting.skyAmbient = {0.0f, 0.0f, 0.0f};
    res.lighting.fogEnabled = false;

    res.sunElevationDeg = std::asin(Clampf(res.light.sunDir.y, -1.0f, 1.0f)) * (180.0f / kPi);
    res.wetness = p.wetness;
    res.dustIntensity = p.dustIntensity;
    res.rainIntensity = p.rainIntensity;
    res.roadGripMultiplier = p.roadGripMultiplier;

    const int totalMinutes = static_cast<int>(hour * 60.0f + 0.5f) % (24 * 60);
    std::snprintf(res.clockString, sizeof(res.clockString), "%02d:%02d", totalMinutes / 60, totalMinutes % 60);

    *out = res;
}

WeatherPostFxParams ComputeWeatherPostFxParams(const WeatherFrameOutput& out, float speedKmh, float dt, bool menu,
                                               bool enableBloom, bool enableTonemap, bool enableMotionBlur)
{
    WeatherPostFxParams p;
    p.toneMapping = out.light.toneMapping;
    p.blueShift = out.light.blueShift;
    exposure::NightHue(&out.light.sunColor.x, &out.light.ambient.x, &p.nightHue.x);
    p.bloom = out.light.bloom;
    p.screenLum = out.light.screenLum;
    {
        // Analytical exposure approximating kHdrExposure's clamp(screenLum / (1.5 * avgLum), minExp, maxExp) for directbb=1,
        // accounting for sun elevation N.L on horizontal ground and scaled for the 2-op shoulder t*(1.85 - 0.85*t) (no sky clip).
        const float sunL = 0.30f * out.light.sunColor.x + 0.59f * out.light.sunColor.y + 0.11f * out.light.sunColor.z;
        const float ambL = 0.30f * out.light.ambient.x + 0.59f * out.light.ambient.y + 0.11f * out.light.ambient.z;
        const float skyL = 0.30f * out.light.skyColor.x + 0.59f * out.light.skyColor.y + 0.11f * out.light.skyColor.z;
        const float sunY = Clampf(out.light.sunDir.y, 0.0f, 1.0f);
        const float estAvgLum = std::fmax((0.25f + 0.65f * sunY) * sunL + 0.25f * ambL + 0.15f * skyL, 0.04f);
        const float hdrExp = Clampf(p.screenLum / (1.5f * estAvgLum), p.toneMapping.z, p.toneMapping.w);
        p.directExposure = hdrExp * 0.60f;
        p.averageLum = estAvgLum;
    }
    const float safeDt = std::isfinite(dt) ? Clampf(dt, 0.0f, 0.5f) : 0.0f;
    p.oldWeight = std::pow(0.94f, safeDt * 30.0f);
    p.tint = {2.0f, 0.8f, 0.0f, menu ? 0.7f : 0.0f};
    p.menu = menu;
    p.wetness = out.wetness;

    const float absSpeed = std::isfinite(speedKmh) ? std::fabs(speedKmh) : 0.0f;
    // gMotionBlurSettings0.w of the trace: .00132 at 75.6 km/h, .005 in the menu. The line through zero is an assumption,
    // the retail code that writes the value was not found. Below 6 km/h the pass is skipped.
    const float blur = std::fmin(0.005f, 0.001321f / 75.6f * absSpeed);
    p.motionBlurScale = !enableMotionBlur ? 0.0f : menu ? 0.005f : absSpeed > 6.0f ? blur : 0.0f;

    p.bloomEnabled = enableBloom;
    p.toneMappingEnabled = enableTonemap;
    p.motionBlurEnabled = p.motionBlurScale > 0.0f;
    return p;
}

// ---------------------------------------------------------------------------------------------------------
// 3. Dust motes around the camera (the rain: rain_tank.h)
// ---------------------------------------------------------------------------------------------------------

void InitWeatherParticles(WeatherParticleSystem* sys, uint32_t seed)
{
    if (!sys)
        return;
    sys->rngState = (seed != 0u) ? seed : 0xF0E12009u;
    for (uint32_t i = 0u; i < kMaxWeatherParticles; ++i)
    {
        WeatherParticle& pt = sys->particles[i];
        pt.pos.x = (NextRngFloat01(&sys->rngState) * 2.0f - 1.0f) * kParticleBoxHalfExtent;
        pt.pos.y = (NextRngFloat01(&sys->rngState) * 2.0f - 1.0f) * kParticleBoxHalfExtent;
        pt.pos.z = (NextRngFloat01(&sys->rngState) * 2.0f - 1.0f) * kParticleBoxHalfExtent;
        pt.vel = {0.0f, 0.0f, 0.0f};
        pt.alpha = 0.30f + 0.32f * NextRngFloat01(&sys->rngState);
        pt.size = 0.35f + 0.65f * NextRngFloat01(&sys->rngState);
    }
    sys->initialized = true;
}

void StepWeatherParticles(WeatherParticleSystem* sys,
                          const WeatherFrameOutput& weather,
                          const Vec3f& camEye,
                          const Vec3f& camForward,
                          float dt)
{
    if (!sys)
        return;
    if (!sys->initialized)
        InitWeatherParticles(sys, sys->rngState);

    const float intensity = weather.dustIntensity;
    if (intensity < 0.05f)
        return;

    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? Clampf(dt, 0.0f, 0.1f) : 0.0f;
    const Vec3f fwd = NormalizeVec3Safe(camForward, {0.0f, 0.0f, 1.0f});
    const Vec3f center = {
        camEye.x + fwd.x * kParticleForwardOffset,
        camEye.y + fwd.y * kParticleForwardOffset,
        camEye.z + fwd.z * kParticleForwardOffset,
    };

    const uint32_t activeCount = static_cast<uint32_t>(
        Clampf(intensity, 0.0f, 1.0f) * static_cast<float>(kMaxWeatherParticles) + 0.5f);

    for (uint32_t i = 0u; i < activeCount && i < kMaxWeatherParticles; ++i)
    {
        WeatherParticle& pt = sys->particles[i];
        const float lane = static_cast<float>(i % 11u) * (1.0f / 10.0f) - 0.5f;
        const float phase = static_cast<float>(i % 7u) * (1.0f / 6.0f);

        pt.vel = {
            6.5f + lane * 5.0f,
            -0.6f + (phase - 0.5f) * 2.2f,
            3.0f + lane * 3.5f,
        };

        pt.pos.x = WrapCoord(pt.pos.x + pt.vel.x * safeDt, center.x, kParticleBoxHalfExtent, kParticleBoxSize);
        pt.pos.y = WrapCoord(pt.pos.y + pt.vel.y * safeDt, center.y, kParticleBoxHalfExtent, kParticleBoxSize);
        pt.pos.z = WrapCoord(pt.pos.z + pt.vel.z * safeDt, center.z, kParticleBoxHalfExtent, kParticleBoxSize);
    }
}

uint32_t ProjectWeatherParticlesToScreen(const WeatherParticleSystem& sys,
                                         const WeatherFrameOutput& weather,
                                         const Mat4& viewMatrix,
                                         const Mat4& projMatrix,
                                         int32_t screenW,
                                         int32_t screenH,
                                         WeatherScreenQuad* outQuads,
                                         uint32_t maxQuads)
{
    if (!outQuads || maxQuads == 0u || screenW <= 0 || screenH <= 0 || !sys.initialized)
        return 0u;

    const float intensity = weather.dustIntensity;
    if (intensity < 0.05f)
        return 0u;

    const uint32_t activeCount = static_cast<uint32_t>(
        Clampf(intensity, 0.0f, 1.0f) * static_cast<float>(kMaxWeatherParticles) + 0.5f);

    const float fw = static_cast<float>(screenW);
    const float fh = static_cast<float>(screenH);

    uint32_t written = 0u;
    for (uint32_t i = 0u; i < activeCount && i < kMaxWeatherParticles && written < maxQuads; ++i)
    {
        const WeatherParticle& pt = sys.particles[i];
        const float vx = pt.pos.x * viewMatrix.m[0] + pt.pos.y * viewMatrix.m[4] + pt.pos.z * viewMatrix.m[8]  + viewMatrix.m[12];
        const float vy = pt.pos.x * viewMatrix.m[1] + pt.pos.y * viewMatrix.m[5] + pt.pos.z * viewMatrix.m[9]  + viewMatrix.m[13];
        const float vz = pt.pos.x * viewMatrix.m[2] + pt.pos.y * viewMatrix.m[6] + pt.pos.z * viewMatrix.m[10] + viewMatrix.m[14];
        if (vz <= 0.6f || vz >= 48.0f)
            continue;

        const float clipX = vx * projMatrix.m[0] + vy * projMatrix.m[4] + vz * projMatrix.m[8]  + projMatrix.m[12];
        const float clipY = vx * projMatrix.m[1] + vy * projMatrix.m[5] + vz * projMatrix.m[9]  + projMatrix.m[13];
        const float clipW = vx * projMatrix.m[3] + vy * projMatrix.m[7] + vz * projMatrix.m[11] + projMatrix.m[15];
        if (clipW <= 0.1f)
            continue;

        const float ndcX = clipX / clipW;
        const float ndcY = clipY / clipW;
        const float sx = (ndcX * 0.5f + 0.5f) * fw;
        const float sy = (0.5f - ndcY * 0.5f) * fh;

        const float invZ = 14.0f / vz;
        const float halfW = Clampf(2.8f * invZ * (0.7f + pt.size), 1.8f, 9.0f);
        const float halfH = Clampf(2.0f * invZ * (0.7f + pt.size), 1.4f, 6.5f);
        const float a = Clampf(pt.alpha * intensity * 0.75f, 0.06f, 0.62f);
        // RGB scaled by 0.5f because fuelgx_gxm 2D UI shaders multiply vColor * tex * 2.0.
        const Vec4f colTop = {0.44f, 0.33f, 0.21f, a};
        const Vec4f colBot = {0.38f, 0.28f, 0.17f, a * 0.65f};

        const float x0 = sx - halfW;
        const float y0 = sy - halfH;
        const float x1 = sx + halfW;
        const float y1 = sy + halfH;
        if (x1 < 0.0f || x0 > fw || y1 < 0.0f || y0 > fh)
            continue;

        WeatherScreenQuad& q = outQuads[written++];
        q.p0 = {x0, y0};
        q.p1 = {x1, y1};
        q.colorTop = colTop;
        q.colorBottom = colBot;
        q.depth = 0.30f;
    }

    return written;
}

// ---------------------------------------------------------------------------------------------------------
// 3b. Stage R2a: Portable CascadedShadowRig, Special-Race Disasters
// ---------------------------------------------------------------------------------------------------------

namespace
{

inline char AsciiLower(char c)
{
    return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
}

bool ContainsCaseInsensitive(const char* haystack, const char* needle)
{
    if (!haystack || !needle || needle[0] == '\0')
        return false;
    const size_t nLen = std::strlen(needle);
    for (const char* p = haystack; *p != '\0'; ++p)
    {
        size_t k = 0u;
        while (k < nLen && p[k] != '\0' && AsciiLower(p[k]) == AsciiLower(needle[k]))
            ++k;
        if (k == nLen)
            return true;
    }
    return false;
}

} // namespace

SpecialRaceDisasterKind ClassifySpecialRaceDisaster(const char* eventName,
                                                    bool tornado,
                                                    WeatherPreset preset,
                                                    bool asOriginal)
{
    if (tornado)
        return SpecialRaceDisasterKind::Tornado;
    if (asOriginal && eventName &&
        (ContainsCaseInsensitive(eventName, "CR9-Isla-SR") || ContainsCaseInsensitive(eventName, "CR72-Mora-SR") ||
         ContainsCaseInsensitive(eventName, "tornado")))
        return SpecialRaceDisasterKind::None;

    if (eventName && eventName[0] != '\0')
    {
        if (ContainsCaseInsensitive(eventName, "tornado") ||
            ContainsCaseInsensitive(eventName, "CR9-Isla-SR") ||
            ContainsCaseInsensitive(eventName, "CR21-Val1-SR") ||
            ContainsCaseInsensitive(eventName, "CR36-Grac-SR") ||
            ContainsCaseInsensitive(eventName, "CR72-Mora-SR"))
        {
            return SpecialRaceDisasterKind::Tornado;
        }
        if (ContainsCaseInsensitive(eventName, "CR54-Sadu-SR") ||
            ContainsCaseInsensitive(eventName, "sandstorm"))
        {
            return SpecialRaceDisasterKind::SandStorm;
        }
    }

    if (preset == WeatherPreset::DustStorm)
        return SpecialRaceDisasterKind::SandStorm;
    if (preset == WeatherPreset::RainStorm)
        return SpecialRaceDisasterKind::SuperCell;
    return SpecialRaceDisasterKind::None;
}

void InitDisasterAnimState(DisasterAnimState* state,
                           SpecialRaceDisasterKind kind,
                           const Vec3f& initialWorldPos)
{
    if (!state)
        return;
    *state = DisasterAnimState();
    state->kind = kind;
    state->worldPos = initialWorldPos;
    state->intensity = (kind != SpecialRaceDisasterKind::None) ? 1.0f : 0.0f;
}

void StepDisasterAnimState(DisasterAnimState* state,
                           const Vec3f& anchorWorldPos,
                           const Vec3f& anchorForward,
                           float dt)
{
    if (!state || state->kind == SpecialRaceDisasterKind::None)
        return;

    const float safeDt = (std::isfinite(dt) && dt > 0.0f) ? Clampf(dt, 0.0f, 0.10f) : 0.0f;
    state->timeSec += safeDt;
    state->orbitAngleRad = std::fmod(state->orbitAngleRad + safeDt * 0.22f, 2.0f * kPi);

    const Vec3f fwd = NormalizeVec3Safe({anchorForward.x, 0.0f, anchorForward.z}, {0.0f, 0.0f, 1.0f});
    const Vec3f right = axes::RightOfForwardXZ(fwd);

    if (state->kind == SpecialRaceDisasterKind::Tornado)
    {
        // Dramatic sweeping tornado path ahead & slightly flanking the race corridor (115..165 m away).
        const float aheadDist = 140.0f + 22.0f * std::cos(state->orbitAngleRad * 0.7f);
        const float sideOff   = 55.0f * std::sin(state->orbitAngleRad);
        const Vec3f target = {
            anchorWorldPos.x + fwd.x * aheadDist + right.x * sideOff,
            anchorWorldPos.y - 2.0f,
            anchorWorldPos.z + fwd.z * aheadDist + right.z * sideOff,
        };
        const float k = 1.0f - std::exp(-1.5f * safeDt);
        state->worldPos = LerpVec3(state->worldPos, target, safeDt > 0.0f ? k : 1.0f);
    }
    else if (state->kind == SpecialRaceDisasterKind::SandStorm)
    {
        state->worldPos = {
            anchorWorldPos.x + fwd.x * 260.0f,
            anchorWorldPos.y - 4.0f,
            anchorWorldPos.z + fwd.z * 260.0f,
        };
    }
    else if (state->kind == SpecialRaceDisasterKind::SuperCell)
    {
        state->worldPos = {
            anchorWorldPos.x + fwd.x * 380.0f + right.x * 80.0f,
            anchorWorldPos.y + 120.0f,
            anchorWorldPos.z + fwd.z * 380.0f + right.z * 80.0f,
        };
    }
}

// ---------------------------------------------------------------------------------------------------------
// 4. PS Vita GXM Integration
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

namespace
{

inline void WriteBlockVec4(uint8_t* blockBase, uint32_t byteOff, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    std::memcpy(blockBase + byteOff, v, sizeof(v));
}

} // namespace

uint32_t EnqueueWeatherParticles2D(Renderer* r,
                                   const WeatherParticleSystem& sys,
                                   const WeatherFrameOutput& weather,
                                   const ChaseCameraState& cam,
                                   const EngineMaterial* solidWhiteUiMat,
                                   int32_t screenW,
                                   int32_t screenH)
{
    if (!r || !solidWhiteUiMat || screenW <= 0 || screenH <= 0)
        return 0u;

    WeatherScreenQuad quads[kMaxWeatherParticles];
    const uint32_t count = ProjectWeatherParticlesToScreen(
        sys, weather, cam.viewMatrix, cam.projMatrix, screenW, screenH, quads, kMaxWeatherParticles);
    if (count == 0u)
        return 0u;

    r->SetMaterial(solidWhiteUiMat);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const WeatherScreenQuad& q = quads[i];
        r->DrawQuadRect(&q.p0, &q.p1, nullptr, nullptr, &q.colorTop, &q.colorBottom, q.depth, 0u);
    }
    return count;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Sky dome, sun and post effects
// ---------------------------------------------------------------------------------------------------------

namespace
{

constexpr size_t   kMaxLiveSkyDomes = 8u;

GxmSkyDomePack* g_liveSkyDomes[kMaxLiveSkyDomes] = {};
GxmDisasterRenderPack* g_liveDisasters[kMaxLiveSkyDomes] = {};
GxmSandStorm* g_liveSandStorms[kMaxLiveSkyDomes] = {};

template <typename T>
void RegisterLivePack(T** table, T* pack)
{
    if (!pack)
        return;
    for (size_t i = 0u; i < kMaxLiveSkyDomes; ++i)
        if (table[i] == pack)
            return;
    for (size_t i = 0u; i < kMaxLiveSkyDomes; ++i)
    {
        if (!table[i])
        {
            table[i] = pack;
            return;
        }
    }
}

template <typename T>
void UnregisterLivePack(T** table, T* pack)
{
    if (!pack)
        return;
    for (size_t i = 0u; i < kMaxLiveSkyDomes; ++i)
    {
        if (table[i] == pack)
            table[i] = nullptr;
    }
}

void RegisterSkyDomePack(GxmSkyDomePack* pack) { RegisterLivePack(g_liveSkyDomes, pack); }
void UnregisterSkyDomePack(GxmSkyDomePack* pack) { UnregisterLivePack(g_liveSkyDomes, pack); }

inline uint16_t FloatToHalfU16W(float v)
{
    uint32_t bits = 0u;
    std::memcpy(&bits, &v, 4u);
    const uint32_t sign = (bits >> 16) & 0x8000u;
    const int32_t exp = static_cast<int32_t>((bits >> 23) & 0xFFu) - 127;
    uint32_t mant = bits & 0x007FFFFFu;
    if (exp > 15)
        return static_cast<uint16_t>(sign | 0x7BFFu);
    if (exp < -14)
        return static_cast<uint16_t>(sign);
    return static_cast<uint16_t>(sign | (static_cast<uint32_t>(exp + 15) << 10) | (mant >> 13));
}

void InitWeatherBitmapRec(uint8_t rec[0x34], const uint32_t* pixels, uint32_t dim, uint32_t nameHash)
{
    std::memset(rec, 0, 0x34u);
    const uint32_t dataAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(pixels));
    const int16_t initSlot = -1;
    const uint16_t kind2D = bitmap::kKind2D;
    const int32_t w = static_cast<int32_t>(dim);
    const int32_t h = static_cast<int32_t>(dim);
    const int32_t sz = static_cast<int32_t>(dim * dim * 4u);
    const float lodBias = 0.0f;
    std::memcpy(rec + bitmap::kOffNameHash, &nameHash, 4u);
    std::memcpy(rec + bitmap::kOffData, &dataAddr, 4u);
    std::memcpy(rec + bitmap::kOffSlot, &initSlot, 2u);
    std::memcpy(rec + bitmap::kOffKind, &kind2D, 2u);
    std::memcpy(rec + bitmap::kOffWidth, &w, 4u);
    std::memcpy(rec + bitmap::kOffHeight, &h, 4u);
    std::memcpy(rec + bitmap::kOffDataSize, &sz, 4u);
    rec[bitmap::kOffFilterFlags] = 4u;
    std::memcpy(rec + bitmap::kOffLodBias, &lodBias, 4u);
    rec[bitmap::kOffMipsMinusOne] = 0u;
    rec[bitmap::kOffFormat] = 12u; // A8R8G8B8
}

void InitWeatherMaterialRec(uint8_t rec[0xC4],
                            const Vec3f& diffuse,
                            const Vec3f& emissive,
                            uint32_t matFlags,
                            uint32_t diffuseHandle,
                            uint32_t normalHandle = 0u)
{
    std::memset(rec, 0, 0xC4u);
    const float diff[3] = {diffuse.x, diffuse.y, diffuse.z};
    const float emis[3] = {emissive.x, emissive.y, emissive.z};
    const float one = 1.0f;
    const uint16_t bits = 1u;
    std::memcpy(rec + 0x0Cu, diff, sizeof(diff));
    std::memcpy(rec + 0x18u, &one, 4u);
    std::memcpy(rec + 0x1Cu, emis, sizeof(emis));
    std::memcpy(rec + 0x2Cu, &one, 4u);
    std::memcpy(rec + 0x40u, &one, 4u);
    std::memcpy(rec + 0x44u, &bits, 2u);
    std::memcpy(rec + bitmap::kMatOffFlags, &matFlags, 4u);
    std::memcpy(rec + bitmap::kMatOffTextureHandle0, &diffuseHandle, 4u);
    if (normalHandle != 0u)
        std::memcpy(rec + bitmap::kMatOffTextureHandle0 + 12u, &normalHandle, 4u); // slot 3 = sNormal
}

inline uint8_t FloatToU8Sky(float v)
{
    const float c = Clampf(v, 0.0f, 1.0f) * 255.0f + 0.5f;
    return static_cast<uint8_t>(c > 255.0f ? 255.0f : c);
}

uint32_t HashPeriodic2D(int x, int y, int periodX, int periodY, uint32_t seed)
{
    int wx = x % periodX;
    if (wx < 0) wx += periodX;
    int wy = y % periodY;
    if (wy < 0) wy += periodY;
    uint32_t h = seed ^ (static_cast<uint32_t>(wx) * 0x9E3779B1u) ^ (static_cast<uint32_t>(wy) * 0x85EBCA77u);
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    h *= 0x846CA68Bu;
    h ^= h >> 16;
    return h;
}

float PeriodicValueNoise2D(float u, float v, int periodX, int periodY, uint32_t seed)
{
    const float gx = u * static_cast<float>(periodX);
    const float gy = v * static_cast<float>(periodY);
    const int x0 = static_cast<int>(std::floor(gx));
    const int y0 = static_cast<int>(std::floor(gy));
    const float fx = Smoothstep01(gx - static_cast<float>(x0));
    const float fy = Smoothstep01(gy - static_cast<float>(y0));

    auto sample = [&](int ix, int iy) -> float {
        return static_cast<float>(HashPeriodic2D(ix, iy, periodX, periodY, seed) & 0x00FFFFFFu) * (1.0f / 16777215.0f);
    };
    const float c00 = sample(x0, y0);
    const float c10 = sample(x0 + 1, y0);
    const float c01 = sample(x0, y0 + 1);
    const float c11 = sample(x0 + 1, y0 + 1);
    return Lerpf(Lerpf(c00, c10, fx), Lerpf(c01, c11, fx), fy);
}

constexpr uint32_t kSkyStride = 24u;         // declaration 12: float3 position, 3 x half2 texture coordinates

void PutSkyVertex(uint8_t* dst, const Vec3f& pos, float u, float v)
{
    std::memcpy(dst, &pos, 12u);
    const uint16_t uv[6] = {FloatToHalfU16W(u), FloatToHalfU16W(v), 0u, 0u, 0u, 0u};
    std::memcpy(dst + 12u, uv, sizeof(uv));
}

} // namespace

void* ResolveSkyDomeBitmapHandle(uint32_t handle)
{
    if (handle == 0u)
        return nullptr;
    for (size_t i = 0u; i < kMaxLiveSkyDomes; ++i)
    {
        GxmSkyDomePack* p = g_liveSkyDomes[i];
        if (p && p->hasSun && handle == kSkySunBitmapHandle)
            return p->bitmapRec;
    }
    for (size_t i = 0u; i < kMaxLiveSkyDomes; ++i)
    {
        GxmDisasterRenderPack* p = g_liveDisasters[i];
        if (!p || !p->built)
            continue;
        if (p->tornadoDiffHandle == handle)
            return p->tornadoDiffBmpRec;
        if (p->tornadoNormHandle == handle)
            return p->tornadoNormBmpRec;
        if (p->sandStormDiffHandle == handle)
            return p->sandStormDiffBmpRec;
        if (p->superCellDiffHandle == handle)
            return p->superCellDiffBmpRec;
    }
    for (GxmSandStorm* storm : g_liveSandStorms)
        if (storm && handle >= kSandStormBitmapHandle && handle < kSandStormBitmapHandle + 2u)
            return storm->bitmapRec[handle - kSandStormBitmapHandle];
    return nullptr;
}

uint16_t CreateBitmapTexture(const DpcBitmap& bmp, exposure::Vignette* strength)
{
    uint8_t rec[0x34] = {};
    const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bmp.pixels.data()));
    const int16_t noSlot = -1;
    std::memcpy(rec + bitmap::kOffData, &data, 4u);
    std::memcpy(rec + bitmap::kOffSlot, &noSlot, 2u);
    std::memcpy(rec + 0x12u, bmp.rawHeader28, sizeof(bmp.rawHeader28));
    bitmap::BitmapView view;
    bitmap::ReadBitmapView(rec, &view);
    bitmap::TexturePlan plan;
    const char* why = nullptr;
    if (bmp.pixels.empty() ||
        !bitmap::PlanTexture(view, bmp.pixels.data(), static_cast<uint32_t>(bmp.pixels.size()), &plan, &why))
        return kNoTextureSlot;
    plan.desc.pixels = bmp.pixels.data() + plan.pixelOffset;
    if (strength && plan.desc.engineFormat == 16u) // DXT5
        for (uint32_t y = 0u; y < exposure::Vignette::kRows; ++y)
            for (uint32_t x = 0u; x < exposure::Vignette::kColumns; ++x)
                strength->alpha[y][x] = exposure::Dxt5Alpha(bmp.pixels.data() + plan.pixelOffset, plan.desc.width,
                                                            (2u * x + 1u) * plan.desc.width / (2u * exposure::Vignette::kColumns),
                                                            (2u * y + 1u) * plan.desc.height / (2u * exposure::Vignette::kRows));
    return CreateTextureSlot(plan.desc);
}

bool BuildGxmSkyDome(Renderer* r, GxmSkyDomePack* out, const DpcBitmap* sunBitmap)
{
    if (!r || !out)
        return false;
    ReleaseGxmSkyDome(r, out);

    constexpr uint32_t kCols = kSkySlices + 1u;
    constexpr uint32_t kDomeVerts = kCols * (kSkyRings + 1u);
    static_assert(kDomeVerts + 4u < 65536u, "16-bit indices");
    out->vb = r->CreateVertexBuffer((kDomeVerts + 4u) * kSkyStride, BufferPoolManaged | BufferWriteOnly);
    out->ib = r->CreateIndexBuffer(2u * kSkyDomeIndices + 6u, BufferPoolManaged | BufferWriteOnly);
    uint16_t* idx = out->ib ? static_cast<uint16_t*>(gxm::LockIndexBuffer(out->ib, 0u, 0u, 0u)) : nullptr;
    uint8_t* v = out->vb ? static_cast<uint8_t*>(gxm::LockVertexBuffer(out->vb, 0u, 0u, 0u)) : nullptr;
    if (!idx || !v)
    {
        if (idx)
            gxm::UnlockIndexBuffer(out->ib);
        ReleaseGxmSkyDome(r, out);
        return false;
    }
    for (uint32_t ring = 0u; ring <= kSkyRings; ++ring)
    {
        const float e = SkyRingElevation(ring);
        for (uint32_t s = 0u; s < kCols; ++s, v += kSkyStride)
        {
            const float az = 2.0f * kPi * static_cast<float>(s) / static_cast<float>(kSkySlices);
            const float h = std::cos(e) * kSkyDomeRadiusMeters;
            PutSkyVertex(v, {h * std::cos(az), std::sin(e) * kSkyDomeRadiusMeters, h * std::sin(az)}, 0.0f, 0.0f);
        }
    }
    for (uint32_t i = 0u; i < 4u; ++i, v += kSkyStride)
    {
        const float x = static_cast<float>(i & 1u), y = static_cast<float>(i >> 1);
        PutSkyVertex(v, {x - 0.5f, 0.5f - y, 0.0f}, x, y);
    }
    gxm::UnlockVertexBuffer(out->vb);
    for (uint32_t ring = 0u; ring < kSkyRings; ++ring)
        for (uint32_t s = 0u; s < kSkySlices; ++s, idx += 6)
            PutSkyQuad(idx, ring, s);
    FillSkyPatchIndices(idx);
    idx += kSkyDomeIndices;
    const uint16_t sunQuad[6] = {0u, 1u, 2u, 2u, 1u, 3u};
    std::memcpy(idx, sunQuad, sizeof(sunQuad));
    gxm::UnlockIndexBuffer(out->ib);

    out->dome = EngineMesh();
    out->dome.stream0 = out->vb;
    out->dome.indices = out->ib;
    out->dome.primType = PrimitiveTriangleList;
    out->dome.shaderId = 30u; // warp.vhl#vh_sky
    out->dome.numVertices = kDomeVerts;
    out->dome.primCount = kSkyDomeIndices / 3u;
    out->dome.stride = static_cast<uint16_t>(kSkyStride);
    out->sun = out->dome;
    out->sun.shaderId = 31u; // warp.vhl#vh_skysun
    out->sun.baseVertexIndex = static_cast<int32_t>(kDomeVerts);
    out->sun.numVertices = 4u;
    out->sun.startIndex = 2u * kSkyDomeIndices;
    out->sun.primCount = 2u;

    if (sunBitmap && sunBitmap->bodyLoaded && !sunBitmap->pixels.empty())
    {
        out->sunBitmap = *sunBitmap;
        const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out->sunBitmap.pixels.data()));
        const int16_t noSlot = -1;
        std::memcpy(out->bitmapRec + bitmap::kOffNameHash, &out->sunBitmap.nameCrc, 4u);
        std::memcpy(out->bitmapRec + bitmap::kOffData, &data, 4u);
        std::memcpy(out->bitmapRec + bitmap::kOffSlot, &noSlot, 2u);
        std::memcpy(out->bitmapRec + 0x12u, out->sunBitmap.rawHeader28, sizeof(out->sunBitmap.rawHeader28));
        out->hasSun = true;
    }
    InitWeatherMaterialRec(out->materialRec, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 0u,
                           out->hasSun ? kSkySunBitmapHandle : 0u);
    out->built = true;
    RegisterSkyDomePack(out);
    return true;
}

namespace
{

// By day the sun, by night the moon on the opposite side: the direction of the scattering (skysun WORLD_MAT).
Mat4 SunMatrix(const RetailLight& light, const Vec3f& eye)
{
    const Vec3f d = {light.scatter[10][0], light.scatter[10][1], light.scatter[10][2]};
    const axes::CameraBasis basis = axes::MakeCameraBasis(d);
    const Vec3f& right = basis.right;
    const Vec3f& up = basis.up;
    Mat4 m = {};
    m.m[0] = right.x * kSunSideMeters;
    m.m[1] = right.y * kSunSideMeters;
    m.m[2] = right.z * kSunSideMeters;
    m.m[4] = up.x * kSunSideMeters;
    m.m[5] = up.y * kSunSideMeters;
    m.m[6] = up.z * kSunSideMeters;
    m.m[8] = d.x;
    m.m[9] = d.y;
    m.m[10] = d.z;
    m.m[12] = eye.x + d.x * kSunDistanceMeters;
    m.m[13] = eye.y + d.y * kSunDistanceMeters;
    m.m[14] = eye.z + d.z * kSunDistanceMeters;
    m.m[15] = 1.0f;
    return m;
}

// The sky lies far behind the far plane of the scene: constant depth just before it.
Mat4 SkyProjection(const Mat4& proj)
{
    Mat4 p = proj;
    p.m[10] = p.m[11] * 0.9999f;
    p.m[14] = 0.0f;
    return p;
}

} // namespace

bool EnqueueSkyDome(Renderer* r, GxmSkyDomePack* pack, const RetailLight& light, const Mat4& cameraWorld, const Mat4& proj,
                    const TargetDescriptor* cubeFace)
{
    const Vec3f eye = {cameraWorld.m[12], cameraWorld.m[13], cameraWorld.m[14]};
    if (!r || !pack || !pack->built)
        return false;

    UploadRetailLight(r, light);
    r->SetProjectionMatrix(SkyProjection(proj));
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->materialRec));

    QueueItem& cur = CurrentQueueItem();
    const QueueItem saved = cur;
    cur.setKind(1u);
    cur.setVariant(6u);
    cur.setSort(0u, 0u, 0u);
    cur.setDepthKey(65500.0f); // before every other sortA 0 item
    cur.setFeatureMaskOr(0u);
    cur.setFeatureMaskAnd(0xFFFFu);
    cur.setTargetDescriptor(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(cubeFace)));
    cur.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kAlphaTestOff));

    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    m.m[12] = eye.x;
    m.m[13] = eye.y;
    m.m[14] = eye.z;
    r->SetObjectMatrix(m);
    bool ok = true;
    if (gSkySectors.get() > 0)
    {
        SkyRun runs[kMaxSkyRuns];
        const uint32_t count = SkyRunsInView(MakeWorldCullView(cameraWorld, proj, 1.0f).planes, runs);
        for (uint32_t i = 0u; i < count; ++i)
        {
            EngineMesh& part = pack->parts[pack->nextPart++ % kSkyParts]; // the queue keeps its address until it is drawn
            part = pack->dome;
            part.startIndex = kSkyDomeIndices + runs[i].startIndex;
            part.primCount = runs[i].triangles;
            ok = r->EnqueueDrawItem(&part, 0u) >= 0 && ok;
        }
    }
    else
    {
        ok = r->EnqueueDrawItem(&pack->dome, 0u) >= 0;
    }

    if (pack->hasSun && !cubeFace)
    {
        m = SunMatrix(light, eye);
        r->SetObjectMatrix(m);
        cur.setDepthKey(65400.0f);
        cur.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kAlphaTestOff |
                                                 flag::kBlend));
        ok = r->EnqueueDrawItem(&pack->sun, 0u) >= 0 && ok;
    }

    cur.setKind(saved.kind());
    cur.setSort(saved.sortA(), saved.sortB(), saved.sortC());
    cur.setVariant(saved.variant());
    cur.setRenderFlags(saved.renderFlags());
    cur.setFeatureMaskOr(saved.featureMaskOr());
    cur.setFeatureMaskAnd(saved.featureMaskAnd());
    cur.setDepthKey(saved.depthKey());
    cur.setTargetDescriptor(saved.targetDescriptor());
    r->SetProjectionMatrix(proj);
    return ok;
}

bool EnqueueSunThroughSmoke(Renderer* r, GxmSkyDomePack* pack, const RetailLight& light, const Vec3f& eye, const Mat4& proj,
                            float through, const Vec3f& smoke, float depthKey, bool withAir, bool asSeen)
{
    RetailLight behind = light;
    if (!r || !pack || !pack->built || !pack->hasSun || !(through < 1.0f) ||
        !SunColorThroughSmoke(light, eye, through, smoke, postfx::ShownExposure(), &behind.sunColor, withAir, asSeen))
        return false;
    UploadRetailLight(r, behind);
    r->SetProjectionMatrix(SkyProjection(proj));
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->materialRec));
    r->SetObjectMatrix(SunMatrix(light, eye));

    QueueItem& cur = CurrentQueueItem();
    const QueueItem saved = cur;
    cur.setKind(1u);
    cur.setVariant(6u);
    cur.setSort(2u, 0u, 0u); // among the smoke
    cur.setDepthKey(depthKey);
    cur.setFeatureMaskOr(0u);
    cur.setFeatureMaskAnd(0xFFFFu);
    cur.setTargetDescriptor(0u);
    cur.setRenderFlags(static_cast<uint16_t>(flag::kDepthTest | flag::kColorRGB | flag::kColorAlpha | flag::kAlphaTestOff |
                                             flag::kBlend));
    const bool ok = r->EnqueueDrawItem(&pack->sun, 0u) >= 0;

    cur.setKind(saved.kind());
    cur.setSort(saved.sortA(), saved.sortB(), saved.sortC());
    cur.setVariant(saved.variant());
    cur.setRenderFlags(saved.renderFlags());
    cur.setFeatureMaskOr(saved.featureMaskOr());
    cur.setFeatureMaskAnd(saved.featureMaskAnd());
    cur.setDepthKey(saved.depthKey());
    cur.setTargetDescriptor(saved.targetDescriptor());
    r->SetProjectionMatrix(proj);
    UploadRetailLight(r, light);
    return ok;
}

void ReleaseGxmSkyDome(Renderer* r, GxmSkyDomePack* pack)
{
    if (!pack)
        return;
    UnregisterSkyDomePack(pack);
    if (r)
    {
        int16_t texSlot = -1;
        std::memcpy(&texSlot, pack->bitmapRec + bitmap::kOffSlot, 2u);
        if (pack->hasSun && texSlot >= 0)
            r->ReleaseTextureSlot(static_cast<uint32_t>(static_cast<uint16_t>(texSlot)));
        if (pack->vb)
            r->DestroyVertexBuffer(pack->vb);
        if (pack->ib)
            r->DestroyIndexBuffer(pack->ib);
    }
    *pack = GxmSkyDomePack();
}

void ConfigureWeatherPostFx(Renderer* r, const WeatherPostFxParams& p, uint16_t vignetteSlot)
{
    postfx::Config cfg = postfx::GetConfig();
    cfg.sceneCopyEnabled = p.toneMappingEnabled;
    cfg.bloomEnabled = p.bloomEnabled;
    cfg.toneMappingEnabled = p.toneMappingEnabled;
    cfg.motionBlurEnabled = p.motionBlurEnabled;
    cfg.motionBlurDecay = 0.9f;
    cfg.hdr.toneMapping = p.toneMapping;
    cfg.hdr.screenLum = p.screenLum;
    cfg.hdr.oldWeight = p.oldWeight;
    cfg.hdr.bloom = p.bloom;
    cfg.hdr.blueShift = p.blueShift;
    cfg.hdr.nightHue = p.nightHue;
    cfg.hdr.tint = p.tint;
    cfg.hdr.menu = p.menu;
    cfg.hdr.radialBlur = {1.0f, 0.0f, 6.0f, p.motionBlurScale};
    cfg.hdr.averageLum = p.averageLum;
    cfg.hdr.vignetteSlot = vignetteSlot;
    postfx::SetConfig(cfg);

    if (!r)
        return;
    postfx::WriteDefaultThreadViewport(r);
    if (uint8_t* b = static_cast<uint8_t*>(r->AcquireStateBlock(32u)))
    {
        WriteBlockVec4(b, 0x10u, p.toneMapping.x, p.toneMapping.y, p.toneMapping.z, p.toneMapping.w);
        WriteBlockVec4(b, 0x20u, p.blueShift.x, p.blueShift.y, p.blueShift.z, p.blueShift.w);
        WriteBlockVec4(b, 0x30u, p.bloom.x, p.bloom.y, p.bloom.z, p.bloom.w);
        WriteBlockVec4(b, 0x40u, p.oldWeight, p.screenLum, postfx::DirectExposure(cfg.hdr, p.directExposure), 2.0f);
        WriteBlockVec4(b, 0x50u, p.tint.x, p.tint.y, p.tint.z, p.tint.w);
        WriteBlockVec4(b, 0x60u, p.wetness, 0.0f, 0.0f, 0.0f);
    }
}

// ---------------------------------------------------------------------------------------------------------
// 6. Stage R2a: Vita GXM Cascaded Shadow Pass Helpers, Disasters
// ---------------------------------------------------------------------------------------------------------

namespace
{

void SynthesizeDisasterTextures(uint32_t tornadoDiff[kDisasterTexDim * kDisasterTexDim],
                                uint32_t tornadoNorm[kDisasterTexDim * kDisasterTexDim],
                                uint32_t sandWallDiff[kDisasterTexDim * kDisasterTexDim],
                                uint32_t superCellDiff[kDisasterTexDim * kDisasterTexDim])
{
    constexpr float kInvDim = 1.0f / static_cast<float>(kDisasterTexDim);
    for (uint32_t y = 0u; y < kDisasterTexDim; ++y)
    {
        const float v = (static_cast<float>(y) + 0.5f) * kInvDim;
        const float ny = v * 2.0f - 1.0f;
        for (uint32_t x = 0u; x < kDisasterTexDim; ++x)
        {
            const float u = (static_cast<float>(x) + 0.5f) * kInvDim;
            const float nx = u * 2.0f - 1.0f;

            // Diagonal swirling vortex bands for Tornado diffuse & compressed normal map.
            const float swirlU = u + v * 0.5f;
            const float f0 = PeriodicValueNoise2D(swirlU, v, 4, 8, 0x544F5231u);
            const float f1 = PeriodicValueNoise2D(swirlU, v, 8, 16, 0x544F5232u);
            const float fbm = 0.62f * f0 + 0.38f * f1;
            const float fU = 0.62f * PeriodicValueNoise2D(swirlU + kInvDim, v, 4, 8, 0x544F5231u) +
                             0.38f * PeriodicValueNoise2D(swirlU + kInvDim, v, 8, 16, 0x544F5232u);
            const float fV = 0.62f * PeriodicValueNoise2D(swirlU, v + kInvDim, 4, 8, 0x544F5231u) +
                             0.38f * PeriodicValueNoise2D(swirlU, v + kInvDim, 8, 16, 0x544F5232u);

            // Tornado diffuse: moody grey-ochre storm debris funnel.
            const float tdL = 0.24f + 0.36f * fbm;
            tornadoDiff[y * kDisasterTexDim + x] =
                (static_cast<uint32_t>(FloatToU8Sky(0.75f + 0.25f * fbm)) << 24) |
                (static_cast<uint32_t>(FloatToU8Sky(tdL * 1.08f)) << 16) |
                (static_cast<uint32_t>(FloatToU8Sky(tdL * 0.96f)) << 8) |
                static_cast<uint32_t>(FloatToU8Sky(tdL * 0.84f));

            // Tornado & SandStorm compressed normal map (.w = X, .y = Y).
            const float dX = Clampf((fU - fbm) * 4.5f, -0.8f, 0.8f);
            const float dY = Clampf((fV - fbm) * 4.5f, -0.8f, 0.8f);
            tornadoNorm[y * kDisasterTexDim + x] =
                (static_cast<uint32_t>(FloatToU8Sky(dX * 0.5f + 0.5f)) << 24) |
                (128u << 16) |
                (static_cast<uint32_t>(FloatToU8Sky(dY * 0.5f + 0.5f)) << 8) |
                255u;

            // SandStorm haboob wall: billowing ochre-amber dust wall fading softly at top edge.
            const float sFbm = 0.58f * PeriodicValueNoise2D(u, v, 4, 4, 0x534E4431u) +
                               0.42f * PeriodicValueNoise2D(u, v, 8, 8, 0x534E4432u);
            const float topFade = 1.0f - Smoothstep01((v - 0.65f) / 0.35f);
            const float sr = 0.58f + 0.28f * sFbm;
            const float sg = 0.40f + 0.22f * sFbm;
            const float sb = 0.22f + 0.14f * sFbm;
            sandWallDiff[y * kDisasterTexDim + x] =
                (static_cast<uint32_t>(FloatToU8Sky(Clampf((0.65f + 0.35f * sFbm) * topFade, 0.0f, 1.0f))) << 24) |
                (static_cast<uint32_t>(FloatToU8Sky(sr)) << 16) |
                (static_cast<uint32_t>(FloatToU8Sky(sg)) << 8) |
                static_cast<uint32_t>(FloatToU8Sky(sb));

            // SuperCell anvil billboard: dark slate-indigo storm head with radial feathered cloud mask.
            const float rr = std::sqrt(nx * nx + ny * ny);
            const float cFbm = 0.60f * PeriodicValueNoise2D(u, v, 3, 3, 0x53504331u) +
                               0.40f * PeriodicValueNoise2D(u, v, 6, 6, 0x53504332u);
            const float cloudMask = (rr < 0.96f)
                ? Clampf((1.0f - Smoothstep01((rr + (cFbm - 0.5f) * 0.35f) / 0.88f)), 0.0f, 1.0f)
                : 0.0f;
            const float shade = 0.16f + 0.22f * cFbm + 0.12f * (1.0f - v);
            superCellDiff[y * kDisasterTexDim + x] =
                (static_cast<uint32_t>(FloatToU8Sky(cloudMask * 0.88f)) << 24) |
                (static_cast<uint32_t>(FloatToU8Sky(shade * 0.90f)) << 16) |
                (static_cast<uint32_t>(FloatToU8Sky(shade * 0.94f)) << 8) |
                static_cast<uint32_t>(FloatToU8Sky(shade * 1.08f));
        }
    }
}

struct PackedTornadoVertex
{
    float pos[3];        // POSITION0
    float normal[3];     // TEXCOORD0
    float uvAlphaAdd[4]; // TEXCOORD1
    float tangent[3];    // TEXCOORD2
    float binormal[3];   // TEXCOORD3
};
static_assert(sizeof(PackedTornadoVertex) == 64u, "TornadoVertex_Z stride");

struct PackedTornadoSmokeVertex
{
    float pos[3];           // POSITION0
    float normal[3];        // TEXCOORD0
    uint16_t uvBrightA[4];  // TEXCOORD1 (u, v, brightness, alpha)
    float axis[3];          // TEXCOORD2
    float rotDiamAngSc[4];  // TEXCOORD3 (rot, diameter, angle, scale)
};
static_assert(sizeof(PackedTornadoSmokeVertex) == 60u, "TornadoSmokeVertex_Z stride");

struct PackedSandStormVertex
{
    float pos[4];        // POSITION0
    float normalU[4];    // TEXCOORD0
    float tangentV[4];   // TEXCOORD1
    float diffuse[4];    // TEXCOORD2
    float binormal[3];   // TEXCOORD3
};
static_assert(sizeof(PackedSandStormVertex) == 76u, "SandStormVertex_Z stride");

struct PackedSuperCellVertex
{
    float posScale[4];   // POSITION0 (relX, relY, relZ, billboardRadius)
    float color[4];      // COLOR0
    float uv[2];         // TEXCOORD0
};
static_assert(sizeof(PackedSuperCellVertex) == 40u, "Vertex3D_Z stride");

} // namespace

// ---- Special-Race Disasters (tornado.vhl/phl, sand.vhl/phl, supercell.vhl/phl) ---------------------------

bool BuildGxmDisasterRenderPack(Renderer* r, GxmDisasterRenderPack* out)
{
    if (!r || !out)
        return false;

    ReleaseGxmDisasterRenderPack(r, out);
    out->tornadoDiffHandle   = kTornadoDiffuseBmpHandle;
    out->tornadoNormHandle   = kTornadoNormalBmpHandle;
    out->sandStormDiffHandle = kSandStormDiffuseBmpHandle;
    out->superCellDiffHandle = kSuperCellDiffuseBmpHandle;

    SynthesizeDisasterTextures(out->tornadoDiffPixels, out->tornadoNormPixels,
                               out->sandStormDiffPixels, out->superCellDiffPixels);
    InitWeatherBitmapRec(out->tornadoDiffBmpRec,   out->tornadoDiffPixels,   kDisasterTexDim, 0x544F5244u);
    InitWeatherBitmapRec(out->tornadoNormBmpRec,   out->tornadoNormPixels,   kDisasterTexDim, 0x544F524Eu);
    InitWeatherBitmapRec(out->sandStormDiffBmpRec, out->sandStormDiffPixels, kDisasterTexDim, 0x534E4444u);
    InitWeatherBitmapRec(out->superCellDiffBmpRec, out->superCellDiffPixels, kDisasterTexDim, 0x53504344u);

    constexpr uint32_t kWrapAlphaFlags  = 0x0020u; // Wrap UV, SrcAlphaInvSrcAlpha, flg = 0
    constexpr uint32_t kClampAlphaFlags = bitmap::kMatFlagClampU | bitmap::kMatFlagClampV | 0x0020u;
    InitWeatherMaterialRec(out->tornadoMatRec,      {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f},
                           kWrapAlphaFlags,  out->tornadoDiffHandle, out->tornadoNormHandle);
    InitWeatherMaterialRec(out->tornadoSmokeMatRec, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f},
                           kClampAlphaFlags | 0x1000u, out->superCellDiffHandle, 0u);
    InitWeatherMaterialRec(out->sandStormMatRec,    {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f},
                           kWrapAlphaFlags,  out->sandStormDiffHandle, out->tornadoNormHandle);
    InitWeatherMaterialRec(out->superCellMatRec,    {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f},
                           kClampAlphaFlags, out->superCellDiffHandle, 0u);

    auto fillGridIndices = [](uint16_t* dst, uint32_t cols, uint32_t rows) {
        uint32_t idx = 0u;
        const uint32_t stride = cols + 1u;
        for (uint32_t ry = 0u; ry < rows; ++ry)
        {
            for (uint32_t sx = 0u; sx < cols; ++sx)
            {
                const uint16_t a = static_cast<uint16_t>(ry * stride + sx);
                const uint16_t b = static_cast<uint16_t>(a + 1u);
                const uint16_t c = static_cast<uint16_t>(a + stride);
                const uint16_t d = static_cast<uint16_t>(c + 1u);
                dst[idx++] = a; dst[idx++] = b; dst[idx++] = c;
                dst[idx++] = c; dst[idx++] = b; dst[idx++] = d;
            }
        }
    };

    // 1. Tornado vortex funnel mesh (decl = 30, TornadoVertex_Z, passKind = 35).
    const uint32_t fVerts = (kTornadoRadialSlices + 1u) * (kTornadoHeightRings + 1u);
    const uint32_t fIdxs  = kTornadoRadialSlices * kTornadoHeightRings * 6u;
    out->funnelVb = r->CreateVertexBuffer(fVerts * sizeof(PackedTornadoVertex), BufferPoolManaged | BufferWriteOnly);
    out->funnelIb = r->CreateIndexBuffer(fIdxs, BufferPoolManaged | BufferWriteOnly);

    // 2. Tornado upper cloud collar (decl = 30, TornadoVertex_Z, passKind = 38).
    const uint32_t cVerts = (kTornadoRadialSlices + 1u) * (kTornadoCollarRings + 1u);
    const uint32_t cIdxs  = kTornadoRadialSlices * kTornadoCollarRings * 6u;
    out->collarVb = r->CreateVertexBuffer(cVerts * sizeof(PackedTornadoVertex), BufferPoolManaged | BufferWriteOnly);
    out->collarIb = r->CreateIndexBuffer(cIdxs, BufferPoolManaged | BufferWriteOnly);

    // 3. Swirling base dust smoke ring (decl = 31, TornadoSmokeVertex_Z, passKind = 36).
    const uint32_t bsVerts = kTornadoBaseSmokeQuads * 4u;
    const uint32_t bsIdxs  = kTornadoBaseSmokeQuads * 6u;
    for (VertexBuffer*& vb : out->baseSmokeVb)
        vb = r->CreateVertexBuffer(bsVerts * sizeof(PackedTornadoSmokeVertex), BufferPoolManaged | BufferDynamic | BufferWriteOnly);
    out->baseSmokeIb    = r->CreateIndexBuffer(bsIdxs, BufferPoolManaged | BufferWriteOnly);

    // 4. SandStorm curved wall (decl = 29, SandStormVertex_Z, passKind = 20).
    const uint32_t sVerts = (kSandStormSlices + 1u) * (kSandStormRings + 1u);
    const uint32_t sIdxs  = kSandStormSlices * kSandStormRings * 6u;
    out->sandWallVb = r->CreateVertexBuffer(sVerts * sizeof(PackedSandStormVertex), BufferPoolManaged | BufferWriteOnly);
    out->sandWallIb = r->CreateIndexBuffer(sIdxs, BufferPoolManaged | BufferWriteOnly);

    // 5. SuperCell distant storm anvil billboards (decl = 7, Vertex3D_Z, passKind = 24).
    const uint32_t scVerts = kSuperCellBillboards * 4u;
    const uint32_t scIdxs  = kSuperCellBillboards * 6u;
    for (VertexBuffer*& vb : out->superCellVb)
        vb = r->CreateVertexBuffer(scVerts * sizeof(PackedSuperCellVertex), BufferPoolManaged | BufferDynamic | BufferWriteOnly);
    out->superCellIb    = r->CreateIndexBuffer(scIdxs, BufferPoolManaged | BufferWriteOnly);

    if (!out->funnelVb || !out->funnelIb || !out->collarVb || !out->collarIb ||
        std::count(out->baseSmokeVb, out->baseSmokeVb + kFrameSets, nullptr) != 0 || !out->baseSmokeIb ||
        !out->sandWallVb || !out->sandWallIb ||
        std::count(out->superCellVb, out->superCellVb + kFrameSets, nullptr) != 0 || !out->superCellIb)
    {
        ReleaseGxmDisasterRenderPack(r, out);
        return false;
    }

    // Populate funnel geometry.
    if (PackedTornadoVertex* vdst = static_cast<PackedTornadoVertex*>(gxm::LockVertexBuffer(out->funnelVb, 0u, 0u, 0u)))
    {
        for (uint32_t ry = 0u; ry <= kTornadoHeightRings; ++ry)
        {
            const float t = static_cast<float>(ry) / static_cast<float>(kTornadoHeightRings);
            const float y = t * 175.0f;
            const float radius = 8.5f + 56.0f * std::pow(t, 1.65f);
            const float bendX = 14.0f * std::sin(t * kPi * 1.15f);
            const float bendZ = 8.0f * std::sin(t * kPi * 2.0f);
            const float alpha = Smoothstep01(t / 0.10f) * (1.0f - Smoothstep01((t - 0.85f) / 0.15f));
            for (uint32_t sx = 0u; sx <= kTornadoRadialSlices; ++sx)
            {
                const float u = static_cast<float>(sx) / static_cast<float>(kTornadoRadialSlices);
                const float ang = u * (2.0f * kPi);
                const float ca = std::cos(ang), sa = std::sin(ang);
                PackedTornadoVertex& v = vdst[ry * (kTornadoRadialSlices + 1u) + sx];
                v.pos[0] = bendX + radius * ca;
                v.pos[1] = y;
                v.pos[2] = bendZ + radius * sa;
                const Vec3f nrm = NormalizeVec3Safe({ca, -0.25f * t, sa}, {ca, 0.0f, sa});
                const Vec3f tan = {-sa, 0.0f, ca};
                const Vec3f bin = NormalizeVec3Safe(axes::Cross(nrm, tan), {0.0f, 1.0f, 0.0f});
                v.normal[0] = nrm.x; v.normal[1] = nrm.y; v.normal[2] = nrm.z;
                v.uvAlphaAdd[0] = u * 2.0f; v.uvAlphaAdd[1] = t * 3.0f;
                v.uvAlphaAdd[2] = Clampf(alpha, 0.15f, 0.95f); v.uvAlphaAdd[3] = 1.0f;
                v.tangent[0] = tan.x; v.tangent[1] = tan.y; v.tangent[2] = tan.z;
                v.binormal[0] = bin.x; v.binormal[1] = bin.y; v.binormal[2] = bin.z;
            }
        }
        gxm::UnlockVertexBuffer(out->funnelVb);
    }
    if (uint16_t* idst = static_cast<uint16_t*>(gxm::LockIndexBuffer(out->funnelIb, 0u, 0u, 0u)))
    {
        fillGridIndices(idst, kTornadoRadialSlices, kTornadoHeightRings);
        gxm::UnlockIndexBuffer(out->funnelIb);
    }

    // Populate upper storm collar.
    if (PackedTornadoVertex* vdst = static_cast<PackedTornadoVertex*>(gxm::LockVertexBuffer(out->collarVb, 0u, 0u, 0u)))
    {
        for (uint32_t ry = 0u; ry <= kTornadoCollarRings; ++ry)
        {
            const float t = static_cast<float>(ry) / static_cast<float>(kTornadoCollarRings);
            const float y = 148.0f + 56.0f * t;
            const float radius = 48.0f + 135.0f * t;
            for (uint32_t sx = 0u; sx <= kTornadoRadialSlices; ++sx)
            {
                const float u = static_cast<float>(sx) / static_cast<float>(kTornadoRadialSlices);
                const float ang = u * (2.0f * kPi);
                const float ca = std::cos(ang), sa = std::sin(ang);
                PackedTornadoVertex& v = vdst[ry * (kTornadoRadialSlices + 1u) + sx];
                v.pos[0] = radius * ca; v.pos[1] = y; v.pos[2] = radius * sa;
                const Vec3f nrm = NormalizeVec3Safe({ca * 0.3f, -0.95f, sa * 0.3f}, {0.0f, -1.0f, 0.0f});
                const Vec3f tan = {-sa, 0.0f, ca};
                const Vec3f bin = NormalizeVec3Safe(axes::Cross(nrm, tan), {ca, 0.0f, sa});
                v.normal[0] = nrm.x; v.normal[1] = nrm.y; v.normal[2] = nrm.z;
                v.uvAlphaAdd[0] = u; v.uvAlphaAdd[1] = t;
                v.uvAlphaAdd[2] = 1.0f - t * 0.7f; v.uvAlphaAdd[3] = 1.0f;
                v.tangent[0] = tan.x; v.tangent[1] = tan.y; v.tangent[2] = tan.z;
                v.binormal[0] = bin.x; v.binormal[1] = bin.y; v.binormal[2] = bin.z;
            }
        }
        gxm::UnlockVertexBuffer(out->collarVb);
    }
    if (uint16_t* idst = static_cast<uint16_t*>(gxm::LockIndexBuffer(out->collarIb, 0u, 0u, 0u)))
    {
        fillGridIndices(idst, kTornadoRadialSlices, kTornadoCollarRings);
        gxm::UnlockIndexBuffer(out->collarIb);
    }

    // Populate base-smoke & supercell quad indices.
    auto fillQuadIndices = [](IndexBuffer* ib, uint32_t qCount) {
        if (uint16_t* idst = static_cast<uint16_t*>(gxm::LockIndexBuffer(ib, 0u, 0u, 0u)))
        {
            for (uint32_t q = 0u; q < qCount; ++q)
            {
                const uint16_t b = static_cast<uint16_t>(q * 4u);
                idst[q * 6u + 0u] = b;
                idst[q * 6u + 1u] = static_cast<uint16_t>(b + 1u);
                idst[q * 6u + 2u] = static_cast<uint16_t>(b + 2u);
                idst[q * 6u + 3u] = static_cast<uint16_t>(b + 2u);
                idst[q * 6u + 4u] = static_cast<uint16_t>(b + 1u);
                idst[q * 6u + 5u] = static_cast<uint16_t>(b + 3u);
            }
            gxm::UnlockIndexBuffer(ib);
        }
    };
    fillQuadIndices(out->baseSmokeIb, kTornadoBaseSmokeQuads);
    fillQuadIndices(out->superCellIb, kSuperCellBillboards);

    // Populate SandStorm wall (curved 420 m wide x 155 m tall haboob curtain).
    if (PackedSandStormVertex* vdst = static_cast<PackedSandStormVertex*>(gxm::LockVertexBuffer(out->sandWallVb, 0u, 0u, 0u)))
    {
        for (uint32_t ry = 0u; ry <= kSandStormRings; ++ry)
        {
            const float tv = static_cast<float>(ry) / static_cast<float>(kSandStormRings);
            const float y = tv * 155.0f;
            for (uint32_t sx = 0u; sx <= kSandStormSlices; ++sx)
            {
                const float tu = static_cast<float>(sx) / static_cast<float>(kSandStormSlices);
                const float arc = (tu - 0.5f) * 1.45f; // gentle concave arc facing camera
                const float x = std::sin(arc) * 260.0f;
                const float z = (1.0f - std::cos(arc)) * 120.0f;
                const Vec3f nrm = NormalizeVec3Safe({-std::sin(arc), 0.12f, -std::cos(arc)}, {0.0f, 0.0f, -1.0f});
                const Vec3f tan = {std::cos(arc), 0.0f, -std::sin(arc)};
                const Vec3f bin = NormalizeVec3Safe(axes::Cross(nrm, tan), {0.0f, 1.0f, 0.0f});
                PackedSandStormVertex& v = vdst[ry * (kSandStormSlices + 1u) + sx];
                v.pos[0] = x; v.pos[1] = y; v.pos[2] = z; v.pos[3] = 1.0f;
                v.normalU[0]  = nrm.x; v.normalU[1]  = nrm.y; v.normalU[2]  = nrm.z; v.normalU[3]  = tu;
                v.tangentV[0] = tan.x; v.tangentV[1] = tan.y; v.tangentV[2] = tan.z; v.tangentV[3] = tv;
                v.diffuse[0]  = 0.85f; v.diffuse[1]  = 0.64f; v.diffuse[2]  = 0.40f; v.diffuse[3]  = 1.0f;
                v.binormal[0] = bin.x; v.binormal[1] = bin.y; v.binormal[2] = bin.z;
            }
        }
        gxm::UnlockVertexBuffer(out->sandWallVb);
    }
    if (uint16_t* idst = static_cast<uint16_t*>(gxm::LockIndexBuffer(out->sandWallIb, 0u, 0u, 0u)))
    {
        fillGridIndices(idst, kSandStormSlices, kSandStormRings);
        gxm::UnlockIndexBuffer(out->sandWallIb);
    }

    // Persistent EngineMesh descriptors.
    out->funnelMesh = EngineMesh();
    out->funnelMesh.stream0 = out->funnelVb; out->funnelMesh.indices = out->funnelIb;
    out->funnelMesh.primType = PrimitiveTriangleList; out->funnelMesh.shaderId = 0x0Fu;
    out->funnelMesh.numVertices = fVerts; out->funnelMesh.primCount = fIdxs / 3u;
    out->funnelMesh.stride = static_cast<uint16_t>(sizeof(PackedTornadoVertex));

    out->collarMesh = EngineMesh();
    out->collarMesh.stream0 = out->collarVb; out->collarMesh.indices = out->collarIb;
    out->collarMesh.primType = PrimitiveTriangleList; out->collarMesh.shaderId = 0x0Fu;
    out->collarMesh.numVertices = cVerts; out->collarMesh.primCount = cIdxs / 3u;
    out->collarMesh.stride = static_cast<uint16_t>(sizeof(PackedTornadoVertex));

    out->sandWallMesh = EngineMesh();
    out->sandWallMesh.stream0 = out->sandWallVb; out->sandWallMesh.indices = out->sandWallIb;
    out->sandWallMesh.primType = PrimitiveTriangleList; out->sandWallMesh.shaderId = 0x0Fu;
    out->sandWallMesh.numVertices = sVerts; out->sandWallMesh.primCount = sIdxs / 3u;
    out->sandWallMesh.stride = static_cast<uint16_t>(sizeof(PackedSandStormVertex));

    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        out->baseSmokeMesh[b] = EngineMesh();
        out->baseSmokeMesh[b].stream0 = out->baseSmokeVb[b]; out->baseSmokeMesh[b].indices = out->baseSmokeIb;
        out->baseSmokeMesh[b].primType = PrimitiveTriangleList; out->baseSmokeMesh[b].shaderId = 0x0Fu;
        out->baseSmokeMesh[b].numVertices = bsVerts; out->baseSmokeMesh[b].primCount = kTornadoBaseSmokeQuads * 2u;
        out->baseSmokeMesh[b].stride = static_cast<uint16_t>(sizeof(PackedTornadoSmokeVertex));

        out->superCellMesh[b] = EngineMesh();
        out->superCellMesh[b].stream0 = out->superCellVb[b]; out->superCellMesh[b].indices = out->superCellIb;
        out->superCellMesh[b].primType = PrimitiveTriangleList; out->superCellMesh[b].shaderId = 0x0Fu;
        out->superCellMesh[b].numVertices = scVerts; out->superCellMesh[b].primCount = kSuperCellBillboards * 2u;
        out->superCellMesh[b].stride = static_cast<uint16_t>(sizeof(PackedSuperCellVertex));
    }

    out->built = true;
    RegisterLivePack(g_liveDisasters, out);
    return true;
}

uint32_t UpdateAndEnqueueDisasterFx(Renderer* r,
                                    GxmDisasterRenderPack* pack,
                                    const DisasterAnimState& state,
                                    const WeatherFrameOutput& weather,
                                    const Vec3f& camEye)
{
    (void)weather;
    if (!r || !pack || !pack->built || state.kind == SpecialRaceDisasterKind::None || state.intensity <= 0.01f)
        return 0u;

    const uint32_t bufIdx = gxm::FrameSet();
    uint32_t submitted = 0u;

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind = cur.kind(), savedSortA = cur.sortA(), savedSortB = cur.sortB(),
                  savedSortC = cur.sortC(), savedVar = cur.variant();
    const uint16_t savedFlags = cur.renderFlags(), savedOr = cur.featureMaskOr(), savedAnd = cur.featureMaskAnd();
    const float savedDepth = cur.depthKey();
    const uint32_t savedTd = cur.targetDescriptor();

    constexpr uint16_t kDisasterFlags = static_cast<uint16_t>(
        flag::kColorRGB | flag::kColorAlpha | flag::kDepthTest | flag::kBlend | flag::kAlphaTestOff);

    const float dx = state.worldPos.x - camEye.x;
    const float dy = state.worldPos.y - camEye.y;
    const float dz = state.worldPos.z - camEye.z;
    const float camDist = std::sqrt(dx * dx + dy * dy + dz * dz);

    Mat4 objWorld = {};
    objWorld.m[0]  = 1.0f; objWorld.m[5]  = 1.0f; objWorld.m[10] = 1.0f; objWorld.m[15] = 1.0f;
    objWorld.m[12] = state.worldPos.x;
    objWorld.m[13] = state.worldPos.y;
    objWorld.m[14] = state.worldPos.z;

    if (state.kind == SpecialRaceDisasterKind::Tornado)
    {
        r->SetObjectMatrix(objWorld);
        // VS Slot 9 (UserConstant_Z): C_USER0.yz scrolls funnel UVs, C_USER7.xyz = camEye.
        if (uint8_t* blk9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u)))
        {
            WriteBlockVec4(blk9, 0x10u, 0.0f, -state.timeSec * 0.55f, state.timeSec * 0.22f, 0.0f);
            WriteBlockVec4(blk9, 0x80u, camEye.x, camEye.y, camEye.z, 1.0f);
        }
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->tornadoMatRec));

        cur.setKind(1u);
        cur.setSort(2u, 180u, 0u);
        cur.setVariant(1u);
        cur.setFeatureMaskOr(1u);
        cur.setFeatureMaskAnd(1u);
        cur.setDepthKey(camDist);
        cur.setTargetDescriptor(0u);
        cur.setRenderFlags(kDisasterFlags);

        if (r->EnqueueDrawItem(&pack->funnelMesh, 35u) >= 0)
            ++submitted;
        if (r->EnqueueDrawItem(&pack->collarMesh, 38u) >= 0)
            ++submitted;

        // Swirling base dust smoke ring (decl = 31, passKind = 36).
        if (PackedTornadoSmokeVertex* vdst = static_cast<PackedTornadoSmokeVertex*>(
                gxm::LockVertexBuffer(pack->baseSmokeVb[bufIdx], 0u, 0u, gxm::kLockDiscard)))
        {
            static constexpr float kQuadUvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
            for (uint32_t q = 0u; q < kTornadoBaseSmokeQuads; ++q)
            {
                const float frac = static_cast<float>(q) / static_cast<float>(kTornadoBaseSmokeQuads);
                const float baseAng = frac * (2.0f * kPi);
                const float swirlAng = baseAng + state.timeSec * 1.85f;
                const float diam = 12.0f + 16.0f * (0.5f + 0.5f * std::sin(frac * 12.56f));
                const float yOff = 4.0f + 14.0f * (q % 4u) * 0.33f;
                for (uint32_t c = 0u; c < 4u; ++c)
                {
                    PackedTornadoSmokeVertex& v = vdst[q * 4u + c];
                    v.pos[0] = 0.0f; v.pos[1] = yOff; v.pos[2] = 0.0f;
                    v.normal[0] = std::cos(baseAng); v.normal[1] = 0.0f; v.normal[2] = std::sin(baseAng);
                    v.uvBrightA[0] = FloatToHalfU16W(kQuadUvs[c][0]);
                    v.uvBrightA[1] = FloatToHalfU16W(kQuadUvs[c][1]);
                    v.uvBrightA[2] = FloatToHalfU16W(0.28f);
                    v.uvBrightA[3] = FloatToHalfU16W(0.42f * state.intensity);
                    v.axis[0] = 0.0f; v.axis[1] = 1.0f; v.axis[2] = 0.0f;
                    v.rotDiamAngSc[0] = swirlAng * 0.4f;
                    v.rotDiamAngSc[1] = diam;
                    v.rotDiamAngSc[2] = swirlAng;
                    v.rotDiamAngSc[3] = 11.5f;
                }
            }
            gxm::UnlockVertexBuffer(pack->baseSmokeVb[bufIdx]);
        }
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->tornadoSmokeMatRec));
        cur.setSort(2u, 182u, 0u);
        if (r->EnqueueDrawItem(&pack->baseSmokeMesh[bufIdx], 36u) >= 0)
            ++submitted;
    }
    else if (state.kind == SpecialRaceDisasterKind::SandStorm)
    {
        r->SetObjectMatrix(objWorld);
        if (uint8_t* blk9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u)))
        {
            WriteBlockVec4(blk9, 0x10u, 3.0f, 1.0f, state.timeSec * 0.07f, 0.0f);
            WriteBlockVec4(blk9, 0x20u, 4.0f, 2.0f, state.timeSec * 0.12f, state.timeSec * 0.05f);
            WriteBlockVec4(blk9, 0x30u, 2.0f, 1.5f, 0.65f, 0.0f);
            WriteBlockVec4(blk9, 0x40u, Clampf(0.85f * state.intensity, 0.0f, 1.0f), 0.0f, 0.0f, 0.0f);
            WriteBlockVec4(blk9, 0x80u, camEye.x, camEye.y, camEye.z, 1.0f);
        }
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->sandStormMatRec));
        cur.setKind(1u);
        cur.setSort(2u, 175u, 0u);
        cur.setVariant(1u);
        cur.setFeatureMaskOr(1u);
        cur.setFeatureMaskAnd(1u);
        cur.setDepthKey(camDist);
        cur.setTargetDescriptor(0u);
        cur.setRenderFlags(kDisasterFlags);
        if (r->EnqueueDrawItem(&pack->sandWallMesh, 20u) >= 0)
            ++submitted;
    }

    // SuperCell towering storm anvil billboards (shown for SuperCell, Tornado, and SandStorm).
    if (PackedSuperCellVertex* vdst = static_cast<PackedSuperCellVertex*>(
            gxm::LockVertexBuffer(pack->superCellVb[bufIdx], 0u, 0u, gxm::kLockDiscard)))
    {
        static constexpr float kScOffsets[kSuperCellBillboards][4] = {
            {   0.0f, 170.0f,   0.0f, 140.0f },
            { -95.0f, 155.0f,  25.0f, 115.0f },
            {  95.0f, 160.0f,  20.0f, 120.0f },
            { -45.0f, 195.0f, -15.0f, 105.0f },
            {  50.0f, 190.0f, -10.0f, 110.0f },
            {   0.0f, 220.0f,  15.0f,  95.0f },
        };
        static constexpr float kQuadUvs[4][2] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}, {1.0f, 1.0f}};
        const float relBaseX = state.worldPos.x - camEye.x;
        const float relBaseY = state.worldPos.y - camEye.y;
        const float relBaseZ = state.worldPos.z - camEye.z;
        for (uint32_t q = 0u; q < kSuperCellBillboards; ++q)
        {
            const float sway = 8.0f * std::sin(state.timeSec * 0.35f + static_cast<float>(q));
            for (uint32_t c = 0u; c < 4u; ++c)
            {
                PackedSuperCellVertex& v = vdst[q * 4u + c];
                v.posScale[0] = relBaseX + kScOffsets[q][0] + sway;
                v.posScale[1] = relBaseY + kScOffsets[q][1];
                v.posScale[2] = relBaseZ + kScOffsets[q][2];
                v.posScale[3] = kScOffsets[q][3];
                v.color[0] = 0.42f; v.color[1] = 0.44f; v.color[2] = 0.50f;
                v.color[3] = 0.65f * state.intensity;
                v.uv[0] = kQuadUvs[c][0];
                v.uv[1] = kQuadUvs[c][1];
            }
        }
        gxm::UnlockVertexBuffer(pack->superCellVb[bufIdx]);
    }
    r->SetObjectMatrix(objWorld);
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->superCellMatRec));
    cur.setKind(1u);
    cur.setSort(2u, 170u, 0u);
    cur.setVariant(1u);
    cur.setFeatureMaskOr(1u);
    cur.setFeatureMaskAnd(1u);
    cur.setDepthKey(camDist + 100.0f);
    cur.setTargetDescriptor(0u);
    cur.setRenderFlags(kDisasterFlags);
    if (r->EnqueueDrawItem(&pack->superCellMesh[bufIdx], 24u) >= 0)
        ++submitted;

    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVar);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedOr);
    cur.setFeatureMaskAnd(savedAnd);
    cur.setDepthKey(savedDepth);
    cur.setTargetDescriptor(savedTd);
    return submitted;
}

void ReleaseGxmDisasterRenderPack(Renderer* r, GxmDisasterRenderPack* pack)
{
    if (!pack)
        return;
    UnregisterLivePack(g_liveDisasters, pack);
    if (r)
    {
        if (pack->built)
        {
            uint8_t* bmps[4] = {pack->tornadoDiffBmpRec, pack->tornadoNormBmpRec,
                                pack->sandStormDiffBmpRec, pack->superCellDiffBmpRec};
            for (int i = 0; i < 4; ++i)
            {
                int16_t slot = -1;
                std::memcpy(&slot, bmps[i] + bitmap::kOffSlot, 2u);
                if (slot >= 0)
                    r->ReleaseTextureSlot(static_cast<uint32_t>(static_cast<uint16_t>(slot)));
            }
        }
        if (pack->funnelVb) r->DestroyVertexBuffer(pack->funnelVb);
        if (pack->funnelIb) r->DestroyIndexBuffer(pack->funnelIb);
        if (pack->collarVb) r->DestroyVertexBuffer(pack->collarVb);
        if (pack->collarIb) r->DestroyIndexBuffer(pack->collarIb);
        for (uint32_t b = 0u; b < kFrameSets; ++b)
        {
            if (pack->baseSmokeVb[b]) r->DestroyVertexBuffer(pack->baseSmokeVb[b]);
            if (pack->superCellVb[b]) r->DestroyVertexBuffer(pack->superCellVb[b]);
        }
        if (pack->baseSmokeIb) r->DestroyIndexBuffer(pack->baseSmokeIb);
        if (pack->sandWallVb)  r->DestroyVertexBuffer(pack->sandWallVb);
        if (pack->sandWallIb)  r->DestroyIndexBuffer(pack->sandWallIb);
        if (pack->superCellIb) r->DestroyIndexBuffer(pack->superCellIb);
    }
    *pack = GxmDisasterRenderPack();
    const int16_t initSlot = -1;
    std::memcpy(pack->tornadoDiffBmpRec   + bitmap::kOffSlot, &initSlot, 2u);
    std::memcpy(pack->tornadoNormBmpRec   + bitmap::kOffSlot, &initSlot, 2u);
    std::memcpy(pack->sandStormDiffBmpRec + bitmap::kOffSlot, &initSlot, 2u);
    std::memcpy(pack->superCellDiffBmpRec + bitmap::kOffSlot, &initSlot, 2u);
}

// ---- The sand storm of the original (sand_storm.h) ------------------------------------------------------

bool BuildGxmSandStorm(Renderer* r, GxmSandStorm* out, const std::vector<SandStormPlace>& places, const DpcBitmap bitmaps[2],
                       const std::function<float(float, float, Vec3f*)>& ground)
{
    if (!r || !out)
        return false;
    ReleaseGxmSandStorm(r, out);
    if (places.empty() || places.size() * sandstorm::kVertices > 0xFFFFu || bitmaps[0].pixels.empty() || bitmaps[1].pixels.empty())
        return false;
    out->vb = r->CreateVertexBuffer(static_cast<uint32_t>(places.size()) * sandstorm::kVertices * sizeof(sandstorm::Vertex),
                                    BufferPoolManaged | BufferWriteOnly);
    out->ib = r->CreateIndexBuffer(sandstorm::kIndices, BufferPoolManaged | BufferWriteOnly);
    auto* index = out->ib ? static_cast<uint16_t*>(gxm::LockIndexBuffer(out->ib, 0u, 0u, 0u)) : nullptr;
    if (index)
    {
        sandstorm::BuildIndices(index);
        gxm::UnlockIndexBuffer(out->ib);
    }
    auto* vertex = index && out->vb ? static_cast<sandstorm::Vertex*>(gxm::LockVertexBuffer(out->vb, 0u, 0u, 0u)) : nullptr;
    if (!vertex)
    {
        ReleaseGxmSandStorm(r, out);
        return false;
    }
    for (const SandStormPlace& place : places)
    {
        GxmSandStorm::Wall wall;
        wall.place = place;
        float foot[sandstorm::kColumns];
        Vec3f colour = {0.0f, 0.0f, 0.0f};
        for (uint32_t c = 0u; c < sandstorm::kColumns; ++c)
        {
            const Vec2f o = sandstorm::OutlineAt(c, 0.0f, place.halfX, place.halfZ);
            // The colour takes much longer to work out than the height: 12 points are enough for the mean
            constexpr uint32_t kColourEvery = 5u;
            Vec3f there = {0.0f, 0.0f, 0.0f};
            foot[c] = ground(place.centre.x + o.x, place.centre.z + o.y, c % kColourEvery == 0u ? &there : nullptr);
            wall.baseY += foot[c] / static_cast<float>(sandstorm::kColumns);
            // One colour all round: the original mixes the ground colours of the whole foot
            colour.x += there.x * kColourEvery / sandstorm::kColumns;
            colour.y += there.y * kColourEvery / sandstorm::kColumns;
            colour.z += there.z * kColourEvery / sandstorm::kColumns;
        }
        sandstorm::BuildWall(place.halfX, place.halfZ, foot, colour, wall.baseY,
                             vertex + out->walls.size() * sandstorm::kVertices);
        wall.mesh.stream0 = out->vb;
        wall.mesh.indices = out->ib;
        wall.mesh.primType = PrimitiveTriangleList;
        wall.mesh.shaderId = 0x0Fu;
        wall.mesh.baseVertexIndex = static_cast<int32_t>(out->walls.size() * sandstorm::kVertices);
        wall.mesh.numVertices = sandstorm::kVertices;
        wall.mesh.primCount = sandstorm::kIndices / 3u;
        wall.mesh.stride = static_cast<uint16_t>(sizeof(sandstorm::Vertex));
        out->walls.push_back(wall);
    }
    gxm::UnlockVertexBuffer(out->vb);

    bool textures = true;
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        uint8_t* rec = out->bitmapRec[i];
        const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bitmaps[i].pixels.data())), gone = 0u;
        const int16_t noSlot = -1;
        std::memcpy(rec + bitmap::kOffNameHash, &bitmaps[i].nameCrc, 4u);
        std::memcpy(rec + bitmap::kOffData, &data, 4u);
        std::memcpy(rec + bitmap::kOffSlot, &noSlot, 2u);
        std::memcpy(rec + 0x12u, bitmaps[i].rawHeader28, sizeof(bitmaps[i].rawHeader28));
        // Now, not at the first draw in the middle of the race; the caller's pixels are not needed after it
        textures = gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(rec), nullptr) != kNoTextureSlot && textures;
        std::memcpy(rec + bitmap::kOffData, &gone, 4u);
    }
    InitWeatherMaterialRec(out->materialRec, {1.0f, 1.0f, 1.0f}, {0.0f, 0.0f, 0.0f}, 0x0020u, kSandStormBitmapHandle,
                           kSandStormBitmapHandle + 1u);
    out->built = true;
    RegisterLivePack(g_liveSandStorms, out);
    if (!textures)
        ReleaseGxmSandStorm(r, out);
    return out->built;
}

uint32_t DrawSandStorm(Renderer* r, GxmSandStorm* storm, const Vec3f& vehicle, const Vec3f& camEye, float dt, bool all)
{
    if (!r || !storm || !storm->built)
        return 0u;
    storm->timeSec += dt;
    float nearest = 1e30f;
    for (GxmSandStorm::Wall& wall : storm->walls)
    {
        const SandStormPlace& place = wall.place;
        wall.begun = wall.begun || all || !place.hasStartBox || PointInPlacedBox(place.startBox, vehicle);
        if (!wall.begun)
            continue;
        wall.age = all ? sandstorm::kFadeInSeconds : wall.age + dt;
        nearest = std::min(nearest, sandstorm::DistanceToWall(place.halfX, place.halfZ, camEye.x - place.centre.x,
                                                              camEye.z - place.centre.z));
    }
    storm->nearestMeters = nearest;
    const float alpha = sandstorm::WallAlpha(nearest); // of the nearest, for all walls
    if (nearest > sandstorm::kDrawRange || alpha <= 0.0f)
        return 0u;

    QueueItem& cur = CurrentQueueItem();
    const QueueItem saved = cur;
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(storm->materialRec));
    cur.setKind(1u);
    cur.setSort(2u, 175u, 0u);
    cur.setVariant(1u);
    cur.setFeatureMaskOr(1u);
    cur.setFeatureMaskAnd(1u);
    cur.setTargetDescriptor(0u);
    // 0x9D without the alpha test: only the side towards the camera, no depth of its own
    cur.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kDepthTest | flag::kBlend |
                                             flag::kCullCCW | flag::kAlphaTestOff));
    uint32_t draws = 0u;
    for (GxmSandStorm::Wall& wall : storm->walls)
    {
        const float fadeIn = wall.begun ? sandstorm::FadeIn(wall.age) : 0.0f;
        if (fadeIn <= 0.0f)
            continue;
        if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(9u))) // each wall its own alpha
        {
            WriteBlockVec4(block, 0x10u, 5.0f, 1.1f, std::fmod(storm->timeSec * 0.01f, 1.0f), 0.0f); // PP 5384 to 5386
            WriteBlockVec4(block, 0x20u, 4.0f, 0.6f, 0.0f, storm->timeSec * -0.05f);                 // PP 5394 to 5396
            WriteBlockVec4(block, 0x30u, 2.0f, 0.3f, 0.02f, 0.0f);
            WriteBlockVec4(block, 0x40u, alpha * fadeIn, 0.0f, 0.0f, 0.0f);
            WriteBlockVec4(block, 0x80u, camEye.x, camEye.y, camEye.z, 1.0f);
        }
        Mat4 world = {};
        world.m[0] = world.m[5] = world.m[10] = world.m[15] = 1.0f;
        world.m[12] = wall.place.centre.x;
        world.m[13] = wall.baseY;
        world.m[14] = wall.place.centre.z;
        r->SetObjectMatrix(world);
        cur.setDepthKey(sandstorm::DistanceToWall(wall.place.halfX, wall.place.halfZ, camEye.x - wall.place.centre.x,
                                                  camEye.z - wall.place.centre.z));
        if (r->EnqueueDrawItem(&wall.mesh, 20u) >= 0)
            ++draws;
    }
    cur = saved;
    return draws;
}

void ReleaseGxmSandStorm(Renderer* r, GxmSandStorm* storm)
{
    if (!storm)
        return;
    UnregisterLivePack(g_liveSandStorms, storm);
    if (r)
    {
        for (uint8_t* rec : storm->bitmapRec)
            if (gxm::BitmapHasTexture(rec))
            {
                int16_t slot = -1;
                std::memcpy(&slot, rec + bitmap::kOffSlot, 2u);
                r->ReleaseTextureSlot(static_cast<uint32_t>(slot));
            }
        if (storm->vb)
            r->DestroyVertexBuffer(storm->vb);
        if (storm->ib)
            r->DestroyIndexBuffer(storm->ib);
    }
    *storm = GxmSandStorm();
}

#endif // __vita__

} // namespace fuelgx
