#include "fuelgx/retail_vehicle_sound.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

namespace fuelgx
{

namespace
{

// VehiclePP numbers
enum
{
    kMaxRpm = 324,
    kIdleRpm = kVehicleSoundIdleRpm,
    kSkidThreshold = 634,
    kSkidSpeed = 635,
    kLayerRpm = 636, // ..642
    kLayerSpread = 644,
    kPopInterval = 645,
    kPopRpmDrop = 646,
    kRevsBendUp = 647,
    kRevsBendDown = 648,
    kEngineVolume = 649,
    kRevRollVolume = 650,
    kBumpSpeed = 651,
    kBumpGain = 652,
    kPopThrottle = 653,
    kPopRevs = 654,
};

// Track ranges
enum
{
    kTrackEngine = 0,   // keys 2..7 and 9..13; slot 6 (key 8) stays empty
    kTrackSkid = 12,    // 14..30
    kTrackRoll = 29,    // 32..65
    kTrackImpact = 63,  // 66..75
    kTrackBump = 73,    // 84..89 per wheel, 90
    kTrackPop = 80,     // 94..97
    kTrackEvent = 84,   // 91..93
    kTrackSpare = 87,   // 98
    kTrackGravel = 88,  // 76..83
};
constexpr int kSkidKeys = 17, kRollKeys = 34, kImpactKeys = 10, kBumpKeys = 7, kPopKeys = 4, kEventKeys = 3,
              kGravelKeys = 8;

// Impact group, relative to kTrackImpact
enum
{
    kImpactFrontSoft = 0,   // 66
    kImpactFrontHard = 1,   // 67
    kImpactFrontHeavy = 2,  // 68
    kImpactSideSoft = 3,    // 69, also with the hard front
    kImpactSideHeavy = 4,   // 70
    kImpactRub = 5,         // 71
    kImpactVertical = 6,    // 72
    kImpactWater = 9,       // 75
};

// The numbers of a set in Param/pp001.tsc, from its first one on
struct MixNumber
{
    int offset;
    float VehicleSoundMix::*value;
};
constexpr MixNumber kMixNumbers[] = {
    {0, &VehicleSoundMix::all},     {1, &VehicleSoundMix::engine},  {2, &VehicleSoundMix::pops},
    {3, &VehicleSoundMix::rolling}, {4, &VehicleSoundMix::skid},    {5, &VehicleSoundMix::impacts},
    {6, &VehicleSoundMix::limiter}, {7, &VehicleSoundMix::bumps},   {14, &VehicleSoundMix::gravel},
};
constexpr int kMixFirst[kVehicleSoundViews] = {2020, 2050, 2080};
constexpr float kMixGlide = 2.0f;
constexpr float kOtherVehicleVolume = 0.8f;
constexpr float kPerTopSpeed = 1.0f / 35.0f; // 0x009DCAFC

struct SurfaceSounds
{
    int8_t slow, fast, skid; // Keys, -1 = none
    float gravel;
    float maxPitch;
};
// 0x00A06160
constexpr SurfaceSounds kSurfaceSounds[kVehicleSoundSurfaces] = {
    {32, 33, 14, 0.0f, 1.5f}, {44, 45, 16, 0.0f, 0.5f}, {46, 47, 17, 0.3f, 0.5f}, {34, 35, 15, 0.1f, 0.5f},
    {48, 49, 18, 0.5f, 0.5f}, {50, 51, 19, 0.6f, 0.5f}, {52, 53, 20, 0.8f, 0.5f}, {54, 55, 21, 0.5f, 1.1f},
    {56, 57, 22, 0.8f, 1.1f}, {41, -1, 26, 0.0f, 1.1f}, {41, -1, 26, 0.0f, 1.1f}, {39, 40, 25, 0.0f, 1.1f},
    {39, 40, 25, 0.0f, 1.1f}, {38, -1, 24, 0.0f, 1.1f}, {38, -1, 24, 0.0f, 1.1f}, {38, -1, 24, 0.0f, 1.1f},
    {38, -1, 24, 0.0f, 1.1f}, {38, -1, 24, 0.0f, 1.1f},
};

float Clamp(float v, float lo, float hi) { return v < lo ? lo : (v > hi ? hi : v); }
float Clamp01(float v) { return v > 0.0f ? (v < 1.0f ? v : 1.0f) : 0.0f; }
float Dot(const float a[3], const float b[3]) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }
float Size(const float v[3]) { return sqrtf(Dot(v, v)); }

// 0x004E9850
float Approach(float value, float target, float step)
{
    if (target < value)
        return value - step > target ? value - step : target;
    return value + step < target ? value + step : target;
}

float Random01(VehicleSoundDriver* d)
{
    if (d->fixedRandom >= 0.0f)
        return d->fixedRandom;
    d->randomState ^= d->randomState << 13;
    d->randomState ^= d->randomState >> 17;
    d->randomState ^= d->randomState << 5;
    return static_cast<float>(d->randomState >> 8) * (1.0f / 16777216.0f);
}

void SetTarget(VehicleSoundDriver* d, int track, float volume) { d->tracks[track].target = Clamp01(volume); }

// Pitch and volume of the six engine loops over the revs (0x005DBED0)
void BuildEngineCurves(VehicleSoundDriver* d)
{
    const float* p = d->params;
    const float* rpm = p + kLayerRpm;
    for (float(&layer)[kVehicleEngineSteps] : d->enginePitch)
        for (float& pitch : layer)
            pitch = 1.0f;
    for (int j = 0; j < 15; ++j)
    {
        const float f = static_cast<float>(j) / 15.0f;
        d->enginePitch[0][j] = 1.0f + f * (rpm[1] / rpm[0] - 1.0f);
        d->engineVolume[0][j] = 1.0f - f;
    }
    // In double like the original: some limits lie a hair below a whole step, and the layers then end one step earlier
    const double width = (static_cast<double>(p[kLayerSpread]) - 0.1f) * 0.2f;
    for (int i = 1; i < kVehicleEngineLayers; ++i)
    {
        const double centre = (i - 1) * width + 0.1f;
        const float low = rpm[i - 1] / rpm[i], high = rpm[i + 1] / rpm[i];
        const int start = static_cast<int>((centre - 0.5 * width) * 100.0);
        const int end = static_cast<int>((centre + 1.5 * width) * 100.0);
        for (int j = start > 0 ? start : 0; j < end && j < kVehicleEngineSteps; ++j)
        {
            const float f = static_cast<float>(j - start) / static_cast<float>(end - start);
            d->enginePitch[i][j] = f < 0.5f ? low + 2.0f * f * (1.0f - low) : 1.0f + 2.0f * (f - 0.5f) * (high - 1.0f);
            if (i == 1 && f < 0.5f)
                d->engineVolume[i][j] = f < 0.25f ? 8.0f * f : 2.0f;
            else
                d->engineVolume[i][j] = 0.5f * (cosf(3.14159265f * (1.0f + 2.0f * f)) + 1.0f);
        }
    }
    for (int j = 0; j < kVehicleEngineSteps; ++j)
    {
        float sum = 0.0f;
        for (int i = 0; i < kVehicleEngineLayers; ++i)
            sum += d->engineVolume[i][j];
        if (sum > 0.0f)
            for (int i = 0; i < kVehicleEngineLayers; ++i)
                d->engineVolume[i][j] *= p[kEngineVolume] / sum;
    }
}

// 0x005D9CA0
float BendRevs(const float* p, float x)
{
    if (p[kRevsBendUp] > 0.0f)
        return (p[kRevsBendUp] + 1.0f) * x / (x + p[kRevsBendUp]);
    if (p[kRevsBendDown] > 0.0f)
        return x / (x - p[kRevsBendDown] * (x - 1.0f));
    return x;
}

// 0x005D9740
float CurvePitch(const float* curve, float x)
{
    const int i = static_cast<int>(static_cast<double>(x) * 100.0);
    if (i > kVehicleEngineSteps - 2)
        return curve[kVehicleEngineSteps - 1];
    const float f = (x - static_cast<float>(i) * 0.01f) * 100.0f;
    return (1.0f - f) * curve[i] + f * curve[i + 1];
}

// 0x005D98C0
void StepEngine(VehicleSoundDriver* d, const VehicleSoundInput& in, float speed, float volume, float dt)
{
    const float* p = d->params;
    d->load = Approach(d->load, 1.1f * in.throttle / (in.throttle + 0.1f), 5.0f * dt);
    d->wobblePhase += dt;
    if (d->wobblePhase > 6.28319f)
        d->wobblePhase -= 6.28319f;
    const float wobble = cosf(6.0f * d->wobblePhase) * sinf(21.0f * d->wobblePhase) * cosf(d->wobblePhase);
    d->revs = Clamp((in.rpm - p[kIdleRpm]) / (p[kMaxRpm] - p[kIdleRpm]) * (wobble * 0.66f + 30.0f) * 0.0322581f, 0.001f, 0.99f);
    const float x = BendRevs(p, d->revs);
    volume *= Clamp(1.0f - speed * kPerTopSpeed, 0.75f, 1.0f);

    const int step = static_cast<int>(static_cast<double>(x) * 100.0); // x is within 0.001..0.99
    for (int i = 0; i < kVehicleEngineLayers; ++i)
    {
        VehicleSoundTrack& off = d->tracks[kTrackEngine + i];
        const float level = d->engineVolume[i][step] * volume;
        off.pitch = CurvePitch(d->enginePitch[i], x);
        if (i == 0)
        {
            off.target = Clamp(level, 0.0f, 1.0f);
            continue;
        }
        VehicleSoundTrack& on = d->tracks[kTrackEngine + 6 + i];
        off.target = Clamp01((1.0f - d->load) * level);
        on.target = Clamp01(d->load * level);
        on.pitch = off.pitch;
    }
}

// Exhaust pops when the revs fall quickly with the throttle closed (0x005D9D60)
void StepPops(VehicleSoundDriver* d, const VehicleSoundInput& in, const VehicleSoundVoices& voices, float volume, float dt)
{
    const float* p = d->params;
    d->popTimer -= dt;
    const float drop = (in.rpm - d->lastRpm) / dt;
    d->lastRpm = in.rpm;
    if (in.throttle > p[kPopThrottle] || (in.rpm - p[kIdleRpm]) / (p[kMaxRpm] - p[kIdleRpm]) < p[kPopRevs] ||
        drop >= p[kPopRpmDrop] || d->popTimer >= 0.0f)
        return;
    d->popTimer = (0.5f * Random01(d) + 1.0f) * p[kPopInterval];
    const float strength = Clamp01((drop - p[kPopRpmDrop]) / p[kPopRpmDrop]);
    for (int attempt = 0; attempt < 8; ++attempt)
    {
        const int track = kTrackPop + static_cast<int>(Random01(d) * 3.9999f);
        if (voices.playing(voices.user, track))
            continue;
        SetTarget(d, track, strength * volume);
        return;
    }
}

int MainSurface(const float* weights)
{
    int best = -1;
    float most = 0.0f;
    for (int i = 0; weights && i < kVehicleSoundSurfaces; ++i)
    {
        if (weights[i] > most)
        {
            most = weights[i];
            best = i;
        }
    }
    return best;
}

// 0x005DAD60
void StepRolling(VehicleSoundDriver* d, const VehicleSoundInput& in, float speed, float volume)
{
    float level[kRollKeys] = {};
    level[64 - 32] = Clamp01(speed * kPerTopSpeed);
    level[65 - 32] = d->params[kRevRollVolume] * d->revs * volume;
    const float share = 1.0f / static_cast<float>(d->wheelCount);
    for (int w = 0; w < d->wheelCount; ++w)
    {
        const VehicleSoundWheel& wheel = in.wheels[w];
        if (wheel.compression <= 0.01f)
            continue;
        if (wheel.waterDepth > 0.0f)
        {
            float slow = 0.0f, fast = 0.0f;
            if (speed < 2.0f)
                slow = 0.5f * speed;
            else if (speed <= 20.0f)
            {
                slow = 1.0f - (speed - 2.0f) / 18.0f;
                fast = 1.0f - slow;
            }
            else
                fast = 1.0f;
            level[36 - 32] += 0.25f * slow;
            level[37 - 32] += 0.25f * fast;
            continue;
        }
        const int surface = MainSurface(wheel.surfaces);
        if (surface < 0)
            continue;
        const SurfaceSounds& sounds = kSurfaceSounds[surface];
        float slow = 0.0f, fast = 0.0f;
        if (speed <= 4.0f)
            slow = 0.25f * speed;
        else if (speed <= 40.0f)
        {
            slow = 1.0f - (speed - 4.0f) / 36.0f;
            fast = 1.0f - slow;
        }
        else
            fast = 1.0f;
        if (sounds.fast < 0 && fast > 0.0f)
        {
            slow = 1.0f;
            fast = 0.0f;
        }
        level[sounds.slow - 32] += share * slow;
        if (sounds.fast >= 0)
            level[sounds.fast - 32] += share * fast;
    }
    for (int i = 0; i < kRollKeys; ++i)
        SetTarget(d, kTrackRoll + i, Clamp01(level[i]) * volume);
    d->tracks[kTrackRoll + 65 - 32].pitch = 1.0f + 0.5f * d->revs;
}

// 0x005DA7C0
void StepSkid(VehicleSoundDriver* d, const VehicleSoundInput& in, float speed, float volume)
{
    float level[kSkidKeys] = {}, raise[kSkidKeys] = {};
    const float threshold = d->params[kSkidThreshold];
    const float brake = speed < 2.0f ? 0.0f : in.brake;
    const float wheels = static_cast<float>(d->wheelCount);
    for (int w = 0; w < d->wheelCount; ++w)
    {
        const VehicleSoundWheel& wheel = in.wheels[w];
        if (wheel.waterDepth > 0.0f || wheel.compression <= 0.01f)
            continue;
        const float slip = 2.0f * brake * threshold + wheel.grip - threshold; // 0x005DA710
        const int surface = slip > 0.0f ? MainSurface(wheel.surfaces) : -1;
        if (surface < 0)
            continue;
        const SurfaceSounds& sounds = kSurfaceSounds[surface];
        const int k = sounds.skid - 14;
        level[k] += slip / wheels;
        const float over = wheel.slipSpeed - d->params[kSkidSpeed];
        raise[k] += (over > 0.0f ? over : 0.0f) / (wheels * 5.0f);
        if (raise[k] > sounds.maxPitch - 1.0f)
            raise[k] = sounds.maxPitch - 1.0f;
        d->gravel += slip * sounds.gravel;
    }
    float sum = 0.0f;
    for (int i = 0; i < kSkidKeys; ++i)
    {
        const float v = Clamp01(level[i]);
        sum += v;
        SetTarget(d, kTrackSkid + i, v * volume);
        d->tracks[kTrackSkid + i].pitch = Clamp(1.0f + raise[i], 1.0f, 1.3f);
    }
    d->duck.skidTarget = 1.0f - 0.2f * Clamp01(sum);
}

// Stones thrown up by skidding wheels (0x005DAC50)
void StepGravel(VehicleSoundDriver* d, const VehicleSoundVoices& voices, float volume, float dt)
{
    if (d->gravel > 0.0f)
    {
        d->gravel /= static_cast<float>(d->wheelCount);
        d->gravelTime += d->gravel * dt;
        if (d->gravelTime > d->gravelNext)
        {
            const int track = kTrackGravel + static_cast<int>(Random01(d) * 7.9999f);
            if (!voices.playing(voices.user, track))
            {
                SetTarget(d, track, Clamp01(d->gravel) * volume);
                d->gravelTime = 0.0f;
                d->gravelNext = 1.0f - 0.2f * Random01(d);
            }
        }
    }
    d->gravel = 0.0f;
}

// 0x005D9F70
void StepImpacts(VehicleSoundDriver* d, const VehicleSoundInput& in, float speed, float volume, float dt)
{
    d->sinceImpact += dt;
    const float size = Size(in.contact);
    float rub = 0.0f;
    if (size > 0.2f && speed > 0.0f && fabsf(Dot(in.contact, in.velocity)) > 0.707f * size * speed)
    {
        const float* a = in.contact;
        const float* b = in.velocity;
        const float cross[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
        rub = Clamp01(0.1f * Size(cross)) * volume;
    }
    SetTarget(d, kTrackImpact + kImpactRub, rub);

    const float last = d->lastContactSize;
    if (size < last && last > 1.0f)
    {
        const float x = Dot(d->lastContact, in.axes[0]), y = fabsf(Dot(d->lastContact, in.axes[1])),
                    z = Dot(d->lastContact, in.axes[2]);
        const float level = sqrtf(x * x + z * z);
        if (level <= y)
        {
            d->duck.impactTarget = 0.3f;
            SetTarget(d, kTrackImpact + kImpactVertical, Clamp01(0.1f * y) * volume);
        }
        else if (d->sinceImpact > 0.25f)
        {
            d->sinceImpact = 0.0f;
            const float side = fabsf(x) / level * volume, front = fabsf(z) / level * volume;
            const bool heavy = last >= 100.0f;
            SetTarget(d, kTrackImpact + (heavy ? kImpactFrontHeavy : last >= 8.0f ? kImpactFrontHard : kImpactFrontSoft), front);
            SetTarget(d, kTrackImpact + (heavy ? kImpactSideHeavy : kImpactSideSoft), side);
            d->duck.impactTarget = 0.3f;
        }
    }

    if (d->inWater)
    {
        d->inWater = false;
        for (int w = 0; w < d->wheelCount; ++w)
            d->inWater = d->inWater || in.wheels[w].waterDepth > 0.01f;
    }
    if (!d->inWater && in.velocity[1] < -1.0f && speed > 10.0f)
    {
        for (int w = 0; w < d->wheelCount; ++w)
        {
            if (in.wheels[w].waterDepth <= 1.0f)
                continue;
            SetTarget(d, kTrackImpact + kImpactWater, volume);
            d->inWater = true;
        }
    }
    d->lastContactSize = size;
    for (int i = 0; i < 3; ++i)
        d->lastContact[i] = in.contact[i];
}

// 0x005D9800
void StepLimiter(VehicleSoundDriver* d, const VehicleSoundInput& in, const VehicleSoundVoices& voices, float volume)
{
    if (!in.limiterHit)
        return;
    const int track = kTrackEvent + 2;
    if (voices.playing(voices.user, track))
        voices.stop(voices.user, track);
    d->tracks[track].current = 0.0f;
    SetTarget(d, track, volume);
}

// Springs reaching their turning point (0x005DB350)
void StepBumps(VehicleSoundDriver* d, const VehicleSoundInput& in, float volume, float dt)
{
    const float* p = d->params;
    const float share = 1.0f / static_cast<float>(d->wheelCount);
    bool any = false;
    for (int w = 0; w < d->wheelCount; ++w)
    {
        d->sinceBump[w] += dt;
        const float speed = (in.wheels[w].compression - d->lastCompression[w]) / dt;
        const float last = d->lastCompressionSpeed[w];
        if (last > 0.0f && fabsf(speed) < last && d->sinceBump[w] > 1.0f)
        {
            const float strength = (last - p[kBumpSpeed]) * 0.1f * p[kBumpGain];
            if (strength > 0.0f)
            {
                SetTarget(d, kTrackBump + w, 4.0f * share * Clamp01(strength) * volume);
                any = true;
                d->sinceBump[w] = 0.0f;
            }
        }
        d->lastCompressionSpeed[w] = speed;
    }
    float sum = 0.0f;
    for (int w = 0; any && w < d->wheelCount; ++w)
        sum += d->tracks[kTrackBump + w].target;
    SetTarget(d, kTrackBump + 6, sum > 0.25f ? volume : 0.0f);
}

// 0x005DDFC0
void StepTracks(VehicleSoundDriver* d, int first, int count, const VehicleSoundVoices& voices, float dt)
{
    for (int i = first; i < first + count; ++i)
    {
        VehicleSoundTrack& t = d->tracks[i];
        if (t.key == 0u || !t.present)
            continue;
        const float before = t.current;
        if (before != t.target)
        {
            const float rate = t.target > before ? t.up : t.down;
            t.current = rate > 0.0f ? Approach(before, t.target, rate * dt) : t.target;
        }
        if (before <= 0.0f && t.current <= 0.0f)
            continue;
        const bool playing = voices.playing(voices.user, i);
        if (t.current <= 0.0f)
        {
            if (playing)
            {
                t.current = t.target = 0.0f;
                voices.stop(voices.user, i);
            }
            continue;
        }
        if (!playing)
        {
            if (before != 0.0f && !t.looping)
            {
                t.current = t.target = 0.0f; // One-shot at its end
                continue;
            }
            voices.start(voices.user, i);
        }
        voices.set(voices.user, i, t.current, t.pitch);
    }
}

// 0x004EAF00 with the rates of 0x004EAA30: the engine gives way to an impact at once and comes back within a second
void StepDuck(VehicleSoundDuck* duck, float dt)
{
    duck->impact = duck->impactTarget < duck->impact ? duck->impactTarget : Approach(duck->impact, duck->impactTarget, dt);
    duck->skid = Approach(duck->skid, duck->skidTarget, (duck->skidTarget < duck->skid ? 0.5f : 0.25f) * dt);
    duck->air = Approach(duck->air, duck->airTarget, (duck->airTarget < duck->air ? 0.5f : 0.25f) * dt);
}

} // namespace

void InitVehicleSound(VehicleSoundDriver* driver, const float* params, bool player, int wheelCount,
                      const bool present[kVehicleSoundKeys], const bool looping[kVehicleSoundKeys])
{
    VehicleSoundDriver& d = *driver;
    d = VehicleSoundDriver();
    if (!params || wheelCount <= 0 || wheelCount > kVehicleSoundMaxWheels)
        return;
    d.params = params;
    d.player = player;
    d.wheelCount = wheelCount;
    d.lastRpm = params[kIdleRpm];

    // 0x005D8A40
    const auto group = [&](int track, int count, int key, float up, float down) {
        for (int i = 0; i < count; ++i)
        {
            VehicleSoundTrack& t = d.tracks[track + i];
            t.key = static_cast<uint8_t>(key + i);
            t.up = up;
            t.down = down;
        }
    };
    group(kTrackEngine, 6, 2, 0.0f, 0.0f);
    group(kTrackEngine + 7, 5, 9, 0.0f, 0.0f);
    group(kTrackSkid, kSkidKeys, 14, 1.0f, 1.0f);
    group(kTrackRoll, kRollKeys, 32, 1.0f, 2.0f);
    d.tracks[kTrackRoll + 65 - 32].down = 0.3f;
    group(kTrackImpact, kImpactKeys, 66, 10.0f, 3.0f);
    d.tracks[kTrackImpact + kImpactRub].down = 2.5f;
    group(kTrackBump, wheelCount, 84, 10.0f, 0.0f);
    for (int w = 0; w < wheelCount; ++w)
    {
        d.tracks[kTrackBump + w].place = VehicleSoundPlace::Wheel;
        d.tracks[kTrackBump + w].index = static_cast<uint8_t>(w);
    }
    group(kTrackBump + 6, 1, 90, 100.0f, 0.5f);
    group(kTrackPop, kPopKeys, 94, 0.0f, 0.0f);
    for (int i = 0; i < kPopKeys; ++i)
        d.tracks[kTrackPop + i].place = VehicleSoundPlace::Exhaust;
    group(kTrackEvent, kEventKeys, 91, 0.0f, 0.0f);
    group(kTrackSpare, 1, 98, 0.0f, 0.0f);
    group(kTrackGravel, kGravelKeys, 76, 0.0f, 0.0f);
    for (VehicleSoundTrack& t : d.tracks)
    {
        t.present = t.key != 0u && present[t.key];
        t.looping = t.key != 0u && looping[t.key];
    }
    BuildEngineCurves(&d);
    d.ready = true;
}

bool ParseVehicleSoundMixes(const char* text, size_t size, VehicleSoundMix out[kVehicleSoundViews])
{
    bool any = false;
    for (const char *p = text, *end = text + size; p < end;)
    {
        const char* line = p;
        while (p < end && *p != '\n')
            ++p;
        size_t length = static_cast<size_t>(p - line);
        ++p;
        char buf[64];
        length = length < sizeof(buf) - 1 ? length : sizeof(buf) - 1;
        memcpy(buf, line, length);
        buf[length] = '\0';
        if (strncmp(buf, "PP ", 3) != 0)
            continue;
        char* rest = nullptr;
        const long number = strtol(buf + 3, &rest, 10);
        char* after = nullptr;
        const float value = strtof(rest, &after);
        // "PC", "PS3" or "X360" follows: the file has all three
        while (*after == ' ' || *after == '\t')
            ++after;
        if (after == rest || !isfinite(value) || (*after != '\0' && *after != '\r' && strncmp(after, "PC", 2) != 0))
            continue;
        for (int view = 0; view < kVehicleSoundViews; ++view)
            for (const MixNumber& n : kMixNumbers)
                if (number == kMixFirst[view] + n.offset)
                {
                    out[view].*n.value = value;
                    any = true;
                }
    }
    return any;
}

void GlideVehicleSoundMix(VehicleSoundMix* current, const VehicleSoundMix& target, float dt)
{
    for (const MixNumber& n : kMixNumbers)
        current->*n.value = Approach(current->*n.value, target.*n.value, kMixGlide * dt);
}

void StepVehicleSound(VehicleSoundDriver* driver, const VehicleSoundInput& input, const VehicleSoundVoices& voices,
                      float dt, const VehicleSoundMix& mix)
{
    VehicleSoundDriver& d = *driver;
    if (!d.ready || !(dt > 0.0f))
        return;
    const float speed = Size(input.velocity);
    if (d.player)
        StepDuck(&d.duck, dt);

    float engine = mix.all * mix.engine;
    if (d.player)
        engine *= fminf(1.0f, fminf(d.duck.impact, fminf(d.duck.skid, d.duck.air))); // 0x004EB580
    else
        engine *= kOtherVehicleVolume;
    StepEngine(&d, input, speed, engine, dt);
    StepTracks(&d, kTrackEngine, 12, voices, dt);
    if (!d.player)
        return;

    bool grounded = false;
    for (int w = 0; w < d.wheelCount; ++w)
        grounded = grounded || input.wheels[w].compression > 0.0f;
    d.duck.impactTarget = 1.0f;
    d.duck.airTarget = grounded ? 1.0f : 0.65f;

    StepPops(&d, input, voices, mix.all * mix.pops, dt);
    StepTracks(&d, kTrackPop, kPopKeys, voices, dt);
    StepRolling(&d, input, speed, mix.all * mix.rolling);
    StepTracks(&d, kTrackRoll, kRollKeys, voices, dt);
    StepSkid(&d, input, speed, mix.all * mix.skid);
    StepTracks(&d, kTrackSkid, kSkidKeys, voices, dt);
    StepGravel(&d, voices, mix.all * mix.gravel, dt);
    StepTracks(&d, kTrackGravel, kGravelKeys, voices, dt);
    StepImpacts(&d, input, speed, mix.all * mix.impacts, dt);
    StepTracks(&d, kTrackImpact, kImpactKeys, voices, dt);
    // The limiter takes the volume of the engine group
    StepLimiter(&d, input, voices, mix.all * mix.engine * mix.limiter);
    StepTracks(&d, kTrackEvent, kEventKeys, voices, dt);
    StepBumps(&d, input, mix.all * mix.bumps, dt);
    StepTracks(&d, kTrackBump, kBumpKeys, voices, dt);
    for (int w = 0; w < d.wheelCount; ++w)
        d.lastCompression[w] = input.wheels[w].compression;
}

void SilenceVehicleSound(VehicleSoundDriver* driver, const VehicleSoundVoices& voices)
{
    for (int i = 0; i < kVehicleSoundTracks; ++i)
    {
        VehicleSoundTrack& t = driver->tracks[i];
        if (t.current > 0.0f && voices.playing(voices.user, i))
            voices.stop(voices.user, i);
        t.current = t.target = 0.0f;
    }
}

float VehicleSoundDistanceGain(float distance, float fullRange, float range)
{
    if (distance <= fullRange)
        return 1.0f;
    if (distance >= range)
        return 0.0f;
    const float line = 1.0f - (distance - fullRange) / (range - fullRange);
    const float inverse = fmaxf(0.05f * range, fullRange) / distance;
    return fminf(line, inverse);
}

} // namespace fuelgx
