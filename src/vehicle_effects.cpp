// src/vehicle_effects.cpp
//
// Emitters of the wheels and trails on the ground, see include/fuelgx/vehicle_effects.h. The numbers of the emitters
// are the defaults the game registers for its "ParticlesData" script values (block 0x00A6749C); no file changes them.
#include "fuelgx/vehicle_effects.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/ingame_vehicle.h"
#include "vehicle_effects_math.h"

namespace fuelgx
{

namespace
{

constexpr float kPi = 3.14159265f;
constexpr float kEffectRange = 200.0f;      // Of the camera
constexpr float kMaxFadingSize = 2.5f;      // Half the edge, metres, before it grows
constexpr float kFocalPixels = 440.0f;      // Of the chase camera on a 544 line picture, for the area of a piece
constexpr float kThinFrom = 8.0f, kThinPer = 16.0f, kThinMost = 3.0f; // Metres; see EffectFrame::cheap
constexpr float kBitsTo = 25.0f;            // Stones and spray of other vehicles are not seen beyond this
constexpr float kBehindFrom = 12.0f;        // Behind the camera and farther than this: no new pieces
constexpr float kOthersLeast = 0.4f;        // Screens the other vehicles keep when the player's effects take all
constexpr float kFadeScreens = 0.3f;        // Over this much area beyond the budget a piece fades out
constexpr float kFullEffectSpeed = 35.0f;   // m/s, also rad/s of a wheel
constexpr float kSlipping = 1.5f;
constexpr float kMovedDistance = 0.05f;     // In one frame
constexpr float kSlipIntervalMin = 0.03f, kSlipIntervalMax = 0.08f; // Seconds, wheel spinning on the spot
constexpr float kAnchorJump = 20.0f;
constexpr float kRestingTread = 0.05f; // m/s
constexpr float kDrawnSpringRate = 1.0f / 0.033f; // Halvings of the distance per second, 0x004100B0
constexpr float kDrawnSteerRate = 30.3f; // 1/s, to the base of 1.3 (0x0040FB70)

constexpr float kExhaustSmokeSpeed = 15.0f;  // m/s, no smoke above

constexpr float kTrailSpacing = 0.5f, kTrailGap = 4.0f, kTrailWidthShare = 0.8f, kTrailVPerMetre = 0.3f;
// Marks of a wheel that spins on the spot (ours, not in the original)
constexpr float kTrailHeapReach = 2.5f, kTrailHeapDistance = 2.0f;
constexpr uint32_t kTrailHeapKept = 2u; // With the one that has just ended
constexpr float kTrailLift = 0.0625f, kTrailFadeSeconds = 5.0f;

// VehiclePP numbers
constexpr int kPpRadius = 49, kPpTyreWidth = 51; // Front; rear = next
constexpr int kPpBodyDrop = 10, kPpWheelRest = 64, kPpWheelRestAll = 65; // 64 = front, 63 = rear
constexpr int kPpWaterEffects = 631, kPpSlipLimit = 634, kPpNoEffectWheels = 670;
constexpr int kPpExhaustSmoke = 52, kPpMaxRpm = 324, kPpIdleRpm = 325, kPpTopSpeed = 619;
constexpr int kPpBackfireWait = 645, kPpBackfireFall = 646, kPpBackfireThrottle = 653, kPpBackfireRpm = 654;
constexpr int kPpSmokeSize = 671, kPpGrassSize = 672, kPpStonesSize = 673, kPpWaterSize = 674;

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

struct Hsv
{
    float h, s, v;
};

Hsv ToHsv(const Vec3f& c) // 0x005F4BE0
{
    const float hi = std::max(c.x, std::max(c.y, c.z)), lo = std::min(c.x, std::min(c.y, c.z)), d = hi - lo;
    Hsv out = {0.0f, hi > 0.0f ? d / hi : 0.0f, hi};
    if (out.s <= 0.0f)
        return out;
    if (hi == c.x)
        out.h = (c.y - c.z) / d;
    else if (hi == c.y)
        out.h = (c.z - c.x) / d + 2.0f;
    else
        out.h = (c.x - c.y) / d + 4.0f;
    if (out.h < 0.0f)
        out.h += 6.0f;
    return out;
}

Vec3f FromHsv(const Hsv& c) // 0x005F4A90
{
    if (c.s <= 0.0f)
        return {c.v, c.v, c.v};
    const float h = c.h >= 6.0f ? 0.0f : c.h;
    const int sector = static_cast<int>(h);
    const float f = h - static_cast<float>(sector);
    const float p = (1.0f - c.s) * c.v, q = (1.0f - c.s * f) * c.v, t = (1.0f - (1.0f - f) * c.s) * c.v;
    switch (sector)
    {
    case 0: return {c.v, t, p};
    case 1: return {q, c.v, p};
    case 2: return {p, c.v, t};
    case 3: return {p, q, c.v};
    case 4: return {t, p, c.v};
    default: return {c.v, p, q};
    }
}

struct Range
{
    float lo = 0.0f, hi = 0.0f;
};

// Properties the original draws anew in every frame. All others change their range at once, but the next particle keeps
// what was drawn when the one before it was born.
enum Fresh : uint32_t
{
    kFreshInterval = 1u << 0,
    kFreshStep = 1u << 1,
    kFreshLife = 1u << 2,
    kFreshSize = 1u << 3,
    kFreshRoll = 1u << 4,
    kFreshRollSpeed = 1u << 5,
    kFreshColour = 1u << 6,
    kFreshVelocity = 1u << 7,
    kFreshAccel = 1u << 8,
    kFreshOffset = 1u << 9,
    kFreshAll = (1u << 10) - 1u,
};

// Everything a particle may be born with
struct Setup
{
    EffectCell cell = EffectCell::Smoke;
    EffectCurve alphaCurve = EffectCurve::One, sizeCurve = EffectCurve::One;
    Range step, life, size, roll, rollSpeed;
    Vec3f velocityLo = {0.0f, 0.0f, 0.0f}, velocityHi = velocityLo, accel = velocityLo, offset = velocityLo;
    float colourLo[4] = {}, colourHi[4] = {};
    bool anchored = false;
    bool mirrors = true;    // Every other picture
    bool oneColour = false; // All particles of a frame share it
    uint32_t fresh = kFreshAll;

    void Velocity(const Vec3f& v) { velocityLo = velocityHi = v; }
    void Colour(float (&out)[4], const Vec3f& c, float alpha) const
    {
        out[0] = c.x;
        out[1] = c.y;
        out[2] = c.z;
        out[3] = alpha;
    }
    void ColourRange(const Hsv& c, Range value, Range alpha)
    {
        Colour(colourLo, FromHsv({c.h, c.s, value.lo}), alpha.lo);
        Colour(colourHi, FromHsv({c.h, c.s, value.hi}), alpha.hi);
    }
};

// One wheel, or the rear axle, in this frame
struct Contact
{
    Vec3f position;           // Where things come off the ground
    Vec3f velocity;           // Of the vehicle there
    Vec3f forward, up;        // Rolling direction of the wheel, up of the vehicle
    float radius = 0.35f, width = 0.2f;
    float spin = 0.0f;        // rad/s, > 0 forward
    float slip = 0.0f;
    float compression = 0.0f; // Metres
    float waterDepth = 0.0f;
    float cameraDistance = 0.0f;
    float thin = 1.0f; // Performance: one piece stands for this many
    float speedShare = 0.0f;  // 1 = kFullEffectSpeed
    const float* weights = nullptr; // SP_*
    Vec3f colour;             // Of the ground
    float sizes[kPartCount] = {1.0f, 1.0f, 1.0f, 1.0f};
    bool player = false;
    int8_t anchor = -1;
};

WheelMotion MotionOf(const WheelEmitter& e, const Contact& c)
{
    const bool slips = c.slip > kSlipping || (Length(c.velocity) < 0.1f && std::fabs(c.spin) > 5.0f);
    const bool moved = !e.placed || Length(Sub(c.position, e.position)) > kMovedDistance;
    return moved ? (slips ? WheelMotion::Slipping : WheelMotion::Rolling) : (slips ? WheelMotion::SpinningInPlace : WheelMotion::Standing);
}

void Switch(WheelSubEmitter* part, bool on)
{
    if (on && !part->on)
        part->lastEmit = part->position;
    part->on = on;
}

// Which parts the ground lets run (0x005F29D0). Some grounds leave a part as it was; all run when a wheel touches down.
struct Parts
{
    bool on[kPartCount];
    bool trail;
};
void SwitchWheelParts(const float* w, float depth, float wetness, WheelMotion motion, Parts* p)
{
    const bool slips = motion == WheelMotion::Slipping || motion == WheelMotion::SpinningInPlace;
    const bool tarmac = w[SP_TARMAC] > 0.5f;
    const float grass = w[SP_FLATGRASS] + w[SP_ROUGHGRASS];
    if (depth <= 0.0f && wetness <= 0.1f)
    {
        p->on[kPartWater] = false;
        if (grass > 0.5f) // 0x005F2BC0
        {
            p->on[kPartSmoke] = p->on[kPartStones] = p->trail = false;
            p->on[kPartGrass] = true;
            return;
        }
        p->on[kPartGrass] = p->on[kPartStones] = false;
        if (tarmac) // 0x005F2D30
        {
            p->on[kPartSmoke] = slips;
            p->trail = motion == WheelMotion::Slipping;
        }
        else if (w[SP_ROUGHDIRTROAD] + w[SP_FLATROCK] + w[SP_ROUGHROCK] + w[SP_SMALLSTONES] > 0.5f) // 0x005F2E30
        {
            p->on[kPartSmoke] = false;
            p->on[kPartStones] = true;
        }
        else
        {
            const bool loose = w[SP_BIGSTONES] + w[SP_FLATSAND] + w[SP_ROUGHSAND] > 0.5f || // 0x005F2C10
                               w[SP_FLATHARDSNOW] + w[SP_ROUGHHARDSNOW] + w[SP_SOFTSNOW] > 0.5f; // 0x005F2CA0
            p->on[kPartSmoke] = motion != WheelMotion::Standing;
            p->trail = !loose || motion != WheelMotion::Standing; // Any other ground: 0x005F2E80
        }
        return;
    }
    if (depth <= 0.0f) // 0x005F2F10
    {
        p->on[kPartSmoke] = p->on[kPartGrass] = false;
        if (tarmac)
        {
            p->trail = p->on[kPartStones] = false;
            p->on[kPartWater] = true;
        }
        else if (grass >= 0.5f)
            p->trail = false;
        else
            p->trail = p->on[kPartWater] = true;
        if (wetness <= 0.5f)
            return;
    }
    p->on[kPartSmoke] = p->on[kPartStones] = p->on[kPartGrass] = p->trail = false; // 0x005F2DE0
    p->on[kPartWater] = true;
}

void SwitchAxleParts(const float* w, float depth, float wetness, WheelMotion motion, bool* smoke, bool* water)
{
    Parts p = {{*smoke, *water, false, false}, false};
    SwitchWheelParts(w, depth, wetness, motion, &p);
    *water = p.on[kPartWater];
    *smoke = p.on[kPartSmoke] || p.on[kPartStones]; // The same calls start its smoke
}

Vec3f Fling(const Contact& c, float speed) // Off the tread of a wheel that spins on the spot
{
    return Mul(c.forward, c.spin > 0.0f ? -speed : c.spin < 0.0f ? speed : 0.0f);
}

// ---- Wheels of the player, 0x005EEFC0 -----------------------------------------------------------------------------

void SetupPlayerPart(uint32_t part, const Contact& c, WheelMotion motion, float t, float wetness, Setup* s)
{
    const bool inPlace = motion == WheelMotion::SpinningInPlace;
    const bool tarmac = c.weights[SP_TARMAC] > 0.5f;
    const float drive = (inPlace || motion == WheelMotion::Slipping) ? std::max(c.speedShare, t) : c.speedShare;
    const Hsv ground = ToHsv(c.colour);
    s->anchored = s->oneColour = true;
    s->alphaCurve = EffectCurve::Bell;
    const auto both = [](float v) { return Range{v, v}; };
    switch (part)
    {
    case kPartSmoke:
        s->cell = EffectCell::Smoke;
        s->fresh = kFreshAll & ~kFreshLife;
        s->life = both(0.5f);
        s->step = both(Lerp(1.5f, 1.0f, drive));
        s->Velocity(inPlace ? Fling(c, 3.0f) : Mul(c.velocity, -Lerp(0.3f, 0.2f, drive)));
        s->accel = {0.0f, 2.0f, 0.0f};
        s->size = both(Lerp(0.3f, 0.6f, drive));
        s->roll = {-0.6f, 0.6f};
        s->rollSpeed = {-0.3f, 0.3f};
        s->ColourRange(tarmac && inPlace ? Hsv{0.0f, 0.0f, 1.0f} : ground,
                       tarmac && inPlace ? both(1.0f) : Range{0.22f, 0.52f}, both(Lerp(0.6f, 0.7f, drive)));
        break;
    case kPartWater:
    {
        const bool clear = tarmac || c.waterDepth > 0.1f;
        s->cell = EffectCell::Water;
        s->sizeCurve = EffectCurve::Grow;
        s->fresh = kFreshAll & ~(kFreshInterval | kFreshOffset | kFreshColour);
        s->oneColour = false;
        s->life = both(Lerp(0.4f, 0.6f, t));
        s->step = both(Lerp(1.5f, 1.0f, t));
        s->Velocity(inPlace ? Fling(c, 4.5f) : Mul(c.velocity, -0.15f));
        s->accel = {0.0f, Lerp(-0.5f, -2.0f, t), 0.0f};
        s->offset = Mul(c.forward, c.radius / std::max(1.0e-6f, Length(c.forward)));
        s->size = both((tarmac ? 0.75f : 1.0f) * (c.waterDepth <= 0.0f ? 0.25f * (wetness + 1.0f) : 1.0f));
        s->roll = {-3.15f, 3.15f};
        s->rollSpeed = {-1.5f, 1.5f};
        s->Colour(s->colourLo, clear ? Vec3f{0.5f, 0.5f, 0.5f} : Mul(c.colour, 0.8f), clear ? 0.6f : 0.8f);
        std::memcpy(s->colourHi, s->colourLo, sizeof(s->colourHi));
        break;
    }
    case kPartStones:
        s->cell = EffectCell::Stones;
        s->life = both(Lerp(0.8f, 0.4f, t));
        s->step = both(2.0f);
        s->Velocity(inPlace ? Fling(c, 4.5f) : Mul(c.velocity, -Lerp(0.3f, 0.2f, t)));
        s->accel = {0.0f, Lerp(-5.0f, -9.0f, t), 0.0f};
        s->size = both(Lerp(0.3f, 0.6f, t));
        s->roll = {-1.0f, 1.0f};
        s->rollSpeed = {0.6f, 0.3f};
        s->ColourRange({ground.h, ground.s * 0.7f, 0.0f}, {ground.v * 1.3f - 0.1f, ground.v * 1.3f + 0.1f}, both(1.0f));
        break;
    default:
        s->cell = EffectCell::Grass;
        s->fresh = kFreshAll & ~kFreshInterval;
        s->life = both(Lerp(0.8f, 0.4f, t));
        s->step = both(Lerp(1.0f, 0.6f, t));
        s->Velocity(inPlace ? Fling(c, 4.5f) : Mul(c.velocity, -Lerp(0.3f, 0.2f, t)));
        s->accel = {0.0f, Lerp(-5.0f, -9.0f, t), 0.0f};
        s->size = both(Lerp(0.3f, 0.6f, t));
        s->roll = {-kPi, kPi};
        s->rollSpeed = {0.4f, 0.2f};
        s->ColourRange({ground.h, ground.s * 0.7f, 0.0f}, {0.6f, 1.0f}, both(Lerp(0.8f, 0.9f, drive)));
        break;
    }
}

// ---- Wheels of all other vehicles, 0x005F0EF0 ---------------------------------------------------------------------

void SetupPart(uint32_t part, const Contact& c, WheelMotion motion, float t, float wetness, float time, Setup* s)
{
    const bool inPlace = motion == WheelMotion::SpinningInPlace;
    const bool tarmac = c.weights[SP_TARMAC] > 0.5f;
    const Hsv ground = ToHsv(c.colour);
    const auto both = [](float v) { return Range{v, v}; };
    // Slows down to `keep` of its speed within `seconds`
    const auto braking = [](const Vec3f& v, float keep, float seconds, float lift) {
        const Vec3f a = Mul(v, -2.0f * (1.0f - keep) / seconds);
        return Vec3f{a.x, a.y + lift, a.z};
    };
    switch (part)
    {
    case kPartSmoke:
    {
        const Vec3f v = inPlace ? Fling(c, 3.0f) : Mul(c.velocity, 0.2f);
        s->cell = EffectCell::Smoke;
        s->fresh = kFreshInterval | kFreshColour | kFreshVelocity;
        s->alphaCurve = EffectCurve::FallSquared;
        s->sizeCurve = EffectCurve::GrowRoot;
        s->life = both(0.5f);
        s->step = both(Lerp(0.5f, 1.0f, t));
        s->Velocity(v);
        s->accel = braking(v, 0.5f, 2.0f, Lerp(0.3f, 0.2f, t));
        s->offset = Mul(c.forward, c.radius / std::max(1.0e-6f, Length(c.forward)));
        s->size = both(1.0f);
        s->roll = {-0.3f, 0.3f};
        s->rollSpeed = {0.1f, 0.3f};
        if (tarmac && inPlace)
            s->ColourRange({0.0f, 0.0f, 1.0f}, both(1.0f), both(0.3f));
        else
            s->ColourRange(ground, {0.22f, 0.52f}, {0.3f, 0.6f});
        break;
    }
    case kPartWater:
    {
        const bool clear = tarmac || c.waterDepth > 0.1f;
        const Vec3f v = Mul(c.velocity, 0.9f);
        const float scale = (tarmac ? 0.75f : 1.0f) * (c.waterDepth <= 0.0f ? 0.5f * (wetness + 1.0f) : 1.0f) *
                            (1.0f + 0.2f * std::sin(time));
        s->cell = EffectCell::Water;
        s->fresh = inPlace ? kFreshVelocity : 0u;
        s->alphaCurve = EffectCurve::FallSquared;
        s->sizeCurve = EffectCurve::Grow;
        s->life = both(0.2f);
        s->step = both(0.2f);
        s->Velocity(inPlace ? Fling(c, 4.5f) : v);
        s->accel = braking(v, 0.5f, 0.2f, 0.0f);
        s->offset = Mul(c.forward, c.radius / std::max(1.0e-6f, Length(c.forward)));
        s->size = {std::max(0.1f, scale), std::max(0.1f, 1.5f * scale)};
        s->roll = {-kPi, kPi};
        s->rollSpeed = {2.0f, 4.0f};
        s->Colour(s->colourLo, clear ? Vec3f{0.5f, 0.5f, 0.5f} : Mul(c.colour, 0.8f), clear ? 0.6f : 0.8f);
        std::memcpy(s->colourHi, s->colourLo, sizeof(s->colourHi));
        break;
    }
    case kPartStones:
    {
        const Vec3f v = Mul(c.velocity, 0.2f);
        s->cell = EffectCell::Stones;
        s->fresh = kFreshInterval | kFreshColour | kFreshSize | kFreshVelocity;
        s->life = {0.7f, 1.2f};
        s->step = {0.6f, 1.2f};
        s->Velocity(inPlace ? Fling(c, 4.5f) : v);
        s->accel = braking(v, 0.5f, 0.7f, -2.0f);
        s->size = {Clamp(0.1f * t - 0.7f, 0.1f, 0.5f), Clamp(0.1f * t + 0.7f, 0.1f, 0.5f)};
        s->rollSpeed = {0.1f, 1.0f};
        s->ColourRange({ground.h, ground.s * 0.7f, 0.0f}, {ground.v * 1.3f - 0.1f, ground.v * 1.3f + 0.1f}, both(1.0f));
        break;
    }
    default:
        s->cell = EffectCell::Grass;
        s->fresh = kFreshColour | kFreshSize | kFreshVelocity;
        s->alphaCurve = EffectCurve::Fall;
        s->sizeCurve = EffectCurve::GrowRoot;
        s->life = {0.7f, 1.2f};
        s->step = both(2.5f);
        s->velocityLo = {-0.2f * t, 1.0f, -0.2f * t};
        s->velocityHi = {0.2f * t, 1.0f, 0.2f * t};
        if (inPlace)
            s->Velocity(Fling(c, 4.5f));
        s->accel = {0.0f, -15.0f, 0.0f};
        s->size = {Clamp(0.4f * t - 0.5f, 1.0f, 2.0f), Clamp(0.4f * t + 0.5f, 1.0f, 2.0f)};
        s->roll = {-kPi, kPi};
        s->rollSpeed = {0.1f, 2.0f};
        s->ColourRange({ground.h, ground.s * 0.7f, 0.0f}, {0.6f, 1.0f}, both(1.0f));
        break;
    }
}

// ---- Rear axle of every vehicle with four wheels, 0x005F0EF0 with +0x3C set ---------------------------------------

void SetupAxlePart(uint32_t part, const Contact& c, WheelMotion motion, float t, Setup* s)
{
    const float distant = Clamp(c.cameraDistance * c.cameraDistance * 0.0004f, 0.0f, 1.0f);
    const float longer = 0.5f * (distant + 1.0f), wider = 1.0f + 0.8f * (1.0f - distant);
    const Hsv ground = ToHsv(c.colour);
    const auto both = [](float v) { return Range{v, v}; };
    s->cell = EffectCell::AxleDust;
    s->mirrors = false;
    if (part == kPartSmoke)
    {
        s->fresh = kFreshInterval | (motion == WheelMotion::SpinningInPlace ? kFreshVelocity : 0u);
        s->alphaCurve = EffectCurve::FallSquared;
        s->sizeCurve = EffectCurve::Grow;
        s->life = {0.5f * longer, 2.0f * longer};
        s->step = {0.5f * wider, 0.9f * wider};
        s->size = {2.0f, 3.5f};
        s->Velocity(motion == WheelMotion::SpinningInPlace ? Fling(c, 2.25f) : Vec3f{0.0f, 0.1f, 0.0f});
        s->accel = {0.0f, 0.18f, 0.0f};
        s->ColourRange(ground, both(0.5f), {0.4f, 0.7f});
        return;
    }
    const Vec3f v = Mul(c.velocity, 0.3f);
    s->fresh = 0u;
    s->alphaCurve = EffectCurve::Fall;
    s->sizeCurve = EffectCurve::Root;
    s->life = both(Lerp(0.5f, 0.8f, t) * longer);
    s->step = both(Lerp(0.3f, 0.5f, t) * wider);
    s->size = both(std::max(0.5f, 3.5f * t));
    s->Velocity(v);
    s->accel = Mul(v, -2.0f * 0.7f / 0.5f);
    s->offset = Mul(c.forward, c.radius / std::max(1.0e-6f, Length(c.forward)));
    s->roll = s->rollSpeed = {-3.0f, 3.0f};
    s->Colour(s->colourLo, Mul(c.weights[SP_TARMAC] > 0.5f ? Vec3f{1.0f, 1.0f, 1.0f} : c.colour, 2.0f), 0.1f);
    std::memcpy(s->colourHi, s->colourLo, sizeof(s->colourHi));
}

// ---- Particles ----------------------------------------------------------------------------------------------------

void Draw(NextParticle* n, const Setup& s, uint32_t which, uint32_t* rng)
{
    const auto in = [rng](Range r) { return Lerp(r.lo, r.hi, Random01(rng)); };
    if (which & kFreshInterval)
        n->interval = n->bySlip ? in({kSlipIntervalMin, kSlipIntervalMax}) : 1.0f;
    if (which & kFreshStep)
        n->step = in(s.step);
    if (which & kFreshLife)
        n->life = in(s.life);
    if (which & kFreshSize)
        n->size = in(s.size);
    if (which & kFreshRoll)
        n->roll = in(s.roll);
    if (which & kFreshRollSpeed)
        n->rollSpeed = in(s.rollSpeed);
    if (which & kFreshColour)
    {
        const float mix = Random01(rng);
        for (int i = 0; i < 4; ++i)
            n->rgba[i] = Lerp(s.colourLo[i], s.colourHi[i], mix);
    }
    if (which & kFreshVelocity)
        n->velocity = {in({s.velocityLo.x, s.velocityHi.x}), in({s.velocityLo.y, s.velocityHi.y}),
                       in({s.velocityLo.z, s.velocityHi.z})};
    if (which & kFreshAccel)
        n->accel = s.accel;
    if (which & kFreshOffset)
        n->offset = s.offset;
}

// 0x004C5A90
void Spawn(VehicleEffects* fx, const Setup& s, const NextParticle& n, const Vec3f& position, int8_t anchor, bool player)
{
    uint32_t index = fx->particleCount;
    if (index < kMaxEffectParticles)
    {
        ++fx->particleCount;
    }
    else
    {
        // Full: the player's wheels take the place of somebody else's, all others go without
        ++fx->dropped;
        if (!player)
            return;
        index = fx->random % kMaxEffectParticles;
        for (uint32_t tries = 0u; tries < 16u && fx->particles[index].player; ++tries)
            index = (index + 1u) % kMaxEffectParticles;
    }
    EffectParticle& p = fx->particles[index];
    p = EffectParticle();
    p.origin = Add(position, n.offset);
    p.velocity = n.velocity;
    p.accel = n.accel;
    p.life = n.life;
    p.size = n.size;
    p.roll = n.roll;
    p.rollSpeed = n.rollSpeed;
    std::memcpy(p.rgba, n.rgba, sizeof(p.rgba));
    p.cell = s.cell;
    p.alphaCurve = s.alphaCurve;
    p.sizeCurve = s.sizeCurve;
    p.mirrored = s.mirrors && Random01(&fx->random) >= 0.5f;
    p.anchor = s.anchored ? anchor : static_cast<int8_t>(-1);
    p.fades = !s.anchored && s.cell != EffectCell::Exhaust;
    p.player = player;
}

// 0x004C53B0
void Emit(VehicleEffects* fx, WheelSubEmitter* part, const Setup& setup, const Contact& c, bool byTime, float dt)
{
    Setup s = setup;
    if (c.thin > 1.0f)
    {
        s.step = {s.step.lo * c.thin, s.step.hi * c.thin};
        const float larger = std::sqrt(c.thin);
        s.size = {s.size.lo * larger, s.size.hi * larger};
    }
    NextParticle& next = part->next;
    const Vec3f position = part->position;
    next.bySlip = next.bySlip || byTime;
    Draw(&next, s, byTime ? s.fresh : s.fresh & ~kFreshInterval, &fx->random);
    const uint32_t again = kFreshAll & ~(kFreshStep | (s.oneColour ? kFreshColour : 0u));
    const auto spawn = [&](const Vec3f& at) {
        Spawn(fx, s, next, at, c.anchor, c.player);
        Draw(&next, s, again, &fx->random);
    };
    if (byTime)
    {
        part->timer += dt;
        if (part->timer > next.interval * c.thin)
        {
            part->timer = 0.0f;
            spawn(position);
            part->lastEmit = position;
        }
        return;
    }
    const Vec3f back = Sub(part->lastEmit, position);
    float left = Length(back);
    if (left > 10.0f * s.step.hi) // Put somewhere else
    {
        part->lastEmit = position;
        return;
    }
    if (!(next.step <= left))
        return;
    Vec3f at = position;
    do
    {
        spawn(at);
        if (left > 1.0e-6f)
            at = Add(at, Mul(back, next.step / left));
        left -= next.step;
        Draw(&next, s, kFreshStep, &fx->random);
    } while (next.step <= left);
    part->lastEmit = position;
}

void StepParticles(VehicleEffects* fx, const Vec3f* anchorMoves, float dt)
{
    for (uint32_t i = 0u; i < fx->particleCount;)
    {
        EffectParticle& p = fx->particles[i];
        p.age += dt;
        if (p.age > p.life)
        {
            p = fx->particles[--fx->particleCount];
            continue;
        }
        if (p.anchor >= 0)
            p.origin = Add(p.origin, anchorMoves[p.anchor]);
        p.roll += p.rollSpeed * dt;
        ++i;
    }
}

// ---- Trails -------------------------------------------------------------------------------------------------------

void WriteTrailAlpha(SkidTrailVertex* v, float alpha)
{
    v[0].rgba[3] = v[1].rgba[3] = Half(alpha);
}

// Point `index`, whose place in `points` is `at`; its side comes from the way to the next point.
void WriteTrailPosition(SkidTrail* trail, SkidTrailVertex* vertices, uint32_t index, int at, float halfWidth)
{
    const Vec3f& p = trail->points[at];
    if (at < 2)
    {
        const Vec3f along = Sub(trail->points[at + 1], p);
        const Vec3f side = Cross(trail->normals[at], along);
        const float length = Length(side);
        if (length > 1.0e-4f)
            trail->side = Mul(side, 1.0f / length);
    }
    SkidTrailVertex* v = vertices + index * 2u;
    for (int i = 0; i < 2; ++i)
    {
        const float s = i == 0 ? halfWidth : -halfWidth;
        v[i].positionTangent[0] = p.x + trail->side.x * s;
        v[i].positionTangent[1] = p.y + trail->side.y * s;
        v[i].positionTangent[2] = p.z + trail->side.z * s;
    }
}

// Along each edge, from vertex `from` to the next one of that edge
void WriteTrailTangent(SkidTrailVertex* vertices, uint32_t index, uint32_t from)
{
    for (uint32_t side = 0u; side < 2u; ++side)
    {
        const SkidTrailVertex& a = vertices[from * 2u + side];
        const SkidTrailVertex& b = vertices[from * 2u + 2u + side];
        SkidTrailVertex& v = vertices[index * 2u + side];
        v.positionTangent[3] = a.positionTangent[2] - b.positionTangent[2];
        v.uvTangent[2] = Half(a.positionTangent[0] - b.positionTangent[0]);
        v.uvTangent[3] = Half(a.positionTangent[1] - b.positionTangent[1]);
    }
}

void WriteTrailV(SkidTrailVertex* vertices, uint32_t index, float v)
{
    vertices[index * 2u].uvTangent[1] = vertices[index * 2u + 1u].uvTangent[1] = Half(v);
}

void PushTrailPoint(SkidTrail* trail, SkidTrailVertex* vertices, const Contact& c)
{
    for (int i = 0; i < 2; ++i)
    {
        trail->points[i] = trail->points[i + 1];
        trail->normals[i] = trail->normals[i + 1];
    }
    trail->points[2] = c.position;
    trail->normals[2] = c.up;
    trail->tarmac |= c.weights[SP_TARMAC] > 0.0f;
    SkidTrailVertex* v = vertices + trail->count * 2u;
    for (int i = 0; i < 2; ++i)
    {
        SkidTrailVertex& o = v[i];
        o.uvTangent[0] = i == 0 ? 0u : 0x3C00u;
        o.rgba[0] = Half(c.colour.x);
        o.rgba[1] = Half(c.colour.y);
        o.rgba[2] = Half(c.colour.z);
        o.normalLift[0] = c.up.x;
        o.normalLift[1] = c.up.y;
        o.normalLift[2] = c.up.z;
        o.normalLift[3] = kTrailLift;
        o.deepnessTarmac[0] = c.compression;
        o.deepnessTarmac[1] = c.weights[SP_TARMAC];
    }
    WriteTrailAlpha(v, 0.0f);
    ++trail->count;
}

// Rewrites the end of the trail, which moves with the wheel (0x005DF2C0).
void WriteTrailEnd(SkidTrail* trail, SkidTrailVertex* vertices, float halfWidth)
{
    const uint32_t last = trail->count - 1u;
    const uint32_t first = last >= 2u ? last - 2u : 0u;
    for (uint32_t i = first; i <= last; ++i)
        WriteTrailPosition(trail, vertices, i, 2 - static_cast<int>(last - i), halfWidth);
    WriteTrailTangent(vertices, last, last - 1u);
    if (last >= 2u)
    {
        WriteTrailTangent(vertices, last - 1u, last - 2u);
        WriteTrailTangent(vertices, last - 2u, last - 2u);
    }
    if (last <= 3u)
        WriteTrailTangent(vertices, 0u, last == 3u ? 1u : 0u);
    WriteTrailV(vertices, last - 1u, trail->lastV);
    WriteTrailV(vertices, last, trail->lastV + kTrailVPerMetre * Length(Sub(trail->points[2], trail->points[1])));
}

int NewTrail(SkidTrails* skids, uint8_t wheel)
{
    // A free place, else the oldest one of somebody else, else the oldest
    int best = -1, oldest = -1, oldestOwn = -1;
    uint32_t own = 0u;
    for (int i = 0; i < static_cast<int>(kMaxSkidTrails); ++i)
    {
        const SkidTrail& t = skids->trails[i];
        if (t.state == SkidTrail::State::Free)
        {
            best = i;
            continue;
        }
        if (t.state == SkidTrail::State::Growing)
            continue;
        const auto older = [&](int other) {
            if (other < 0)
                return true;
            const SkidTrail& o = skids->trails[other];
            const bool playerT = t.wheel < kRetailMaxWheels, playerO = o.wheel < kRetailMaxWheels;
            return playerT != playerO ? playerO : t.serial < o.serial;
        };
        if (older(oldest))
            oldest = i;
        if (t.wheel == wheel && t.state == SkidTrail::State::Finished)
        {
            ++own;
            if (oldestOwn < 0 || t.serial < skids->trails[oldestOwn].serial)
                oldestOwn = i;
        }
    }
    if (own >= kMaxSkidTrailsPerWheel)
        skids->trails[oldestOwn].state = SkidTrail::State::Fading;
    if (best < 0)
        best = oldest;
    if (best < 0)
        return -1;
    SkidTrail& t = skids->trails[best];
    t = SkidTrail();
    t.state = SkidTrail::State::Growing;
    t.wheel = wheel;
    t.serial = skids->nextSerial++;
    return best;
}

// A wheel that spins on the spot lays mark over mark, up to 30 on a few square metres: nothing new to see, but every one
// is blended over the whole patch. Only the newest of such a heap stay, the others fade as old marks do. A mark of normal
// driving reaches further or lies somewhere else.
void ThinTrailHeap(SkidTrails* skids, const SkidTrail& newest)
{
    if (newest.reach > kTrailHeapReach)
        return;
    const auto inHeap = [&](const SkidTrail& t) {
        return &t != &newest && t.wheel == newest.wheel && t.state == SkidTrail::State::Finished &&
               t.reach <= kTrailHeapReach && Length(Sub(t.middle, newest.middle)) <= kTrailHeapDistance;
    };
    for (SkidTrail& t : skids->trails)
    {
        if (!inHeap(t))
            continue;
        uint32_t newer = 1u;
        for (const SkidTrail& o : skids->trails)
            newer += inHeap(o) && o.serial > t.serial;
        if (newer >= kTrailHeapKept)
            t.state = SkidTrail::State::Fading;
    }
}

void FinishTrail(SkidTrails* skids, WheelEmitter* e)
{
    if (e->trail >= 0)
    {
        SkidTrail& t = skids->trails[e->trail];
        t.state = t.count < 2u ? SkidTrail::State::Free : SkidTrail::State::Finished;
        if (t.state == SkidTrail::State::Finished)
            ThinTrailHeap(skids, t);
    }
    e->trail = -1;
}

// 0x005EEC30. A new mark gets its first point one frame after it was made.
void GrowTrail(SkidTrails* skids, WheelEmitter* e, uint8_t wheel, const Contact& c)
{
    if (!skids->vertices)
        return;
    const float halfWidth = kTrailWidthShare * c.width;
    float startV = 0.0f;
    if (e->trail >= 0)
    {
        SkidTrail& t = skids->trails[e->trail];
        SkidTrailVertex* vertices = skids->vertices + static_cast<uint32_t>(e->trail) * kSkidTrailVertices;
        if (t.count == 0u)
        {
            t.middle = c.position;
            t.side = {1.0f, 0.0f, 0.0f};
            PushTrailPoint(&t, vertices, c);
            PushTrailPoint(&t, vertices, c);
            WriteTrailEnd(&t, vertices, halfWidth);
            return;
        }
        float gap = Length(Sub(c.position, t.points[1]));
        const uint32_t before = t.count;
        const bool near = gap < kTrailGap && before < kSkidTrailPoints;
        while (near && gap > kTrailSpacing && t.count < kSkidTrailPoints)
        {
            const Vec3f from = t.points[1];
            t.points[2] = Add(from, Mul(Sub(c.position, from), kTrailSpacing / gap));
            WriteTrailEnd(&t, vertices, halfWidth);
            // The second point only shows once there are more
            if (t.count >= 3u)
                WriteTrailAlpha(vertices + (t.count - 1u) * 2u, 1.0f);
            if (t.count == 3u)
                WriteTrailAlpha(vertices + 2u, 1.0f);
            t.lastV += kTrailVPerMetre * Length(Sub(t.points[2], from));
            PushTrailPoint(&t, vertices, c);
            gap = Length(Sub(c.position, t.points[1])) - kTrailSpacing; // So in the original
        }
        if (near)
        {
            t.points[2] = c.position;
            WriteTrailEnd(&t, vertices, halfWidth);
            const Vec3f out = Sub(c.position, t.middle);
            const float away = Length(out);
            if (away > t.reach)
            {
                const float grown = 0.5f * (away - t.reach);
                t.middle = Add(t.middle, Mul(out, grown / away));
                t.reach += grown;
            }
            if (before + 1u < kSkidTrailPoints || t.count == before)
                return;
        }
        // The next one goes on with the picture; whole repeats are left out to keep the precision
        // (the original adds the whole length to the value three points before the end, 0x005DF240)
        startV = 2.0f * t.lastV + kTrailVPerMetre * (Length(Sub(t.points[2], t.points[1])) - 2.0f * kTrailSpacing) - t.firstV;
        startV -= std::floor(startV);
        FinishTrail(skids, e);
    }
    const int index = NewTrail(skids, wheel);
    if (index < 0)
        return;
    e->trail = static_cast<int16_t>(index);
    skids->trails[index].firstV = skids->trails[index].lastV = startV;
}

void StepTrails(SkidTrails* skids, const Vec3f& eye, float dt)
{
    skids->liveCount = 0u;
    for (uint32_t i = 0u; i < kMaxSkidTrails; ++i)
    {
        SkidTrail& t = skids->trails[i];
        if (t.state == SkidTrail::State::Finished && Length(Sub(t.middle, eye)) > kEffectRange)
            t.state = SkidTrail::State::Fading;
        if (t.state == SkidTrail::State::Fading) // 0x005EEBA0
        {
            t.fade -= dt / kTrailFadeSeconds;
            if (t.fade <= 0.0f)
                t.state = SkidTrail::State::Free;
            else if (skids->vertices)
                for (uint32_t p = 1u; p + 1u < t.count; ++p)
                    WriteTrailAlpha(skids->vertices + i * kSkidTrailVertices + p * 2u, t.fade);
        }
        if (t.state != SkidTrail::State::Free)
            ++skids->liveCount;
    }
}

// ---- Vehicles -----------------------------------------------------------------------------------------------------

void StopEmitter(VehicleEffects* fx, WheelEmitter* e)
{
    e->active = e->trailOn = false;
    for (WheelSubEmitter& part : e->parts)
        part.on = false;
    FinishTrail(&fx->skids, e);
}

// What a new emitter starts with; its first particle still has some of it (0x005EFC00).
void MakeWheelEmitter(WheelEmitter* e, uint32_t* rng)
{
    e->made = true;
    for (uint32_t i = 0u; i < kPartCount; ++i)
    {
        NextParticle& n = e->parts[i].next;
        n = NextParticle();
        if (i == kPartWater)
        {
            n.step = n.life = 0.0f;
            n.rgba[0] = n.rgba[1] = n.rgba[2] = 0.5f;
            continue;
        }
        const float roll = i == kPartSmoke ? 0.3f : kPi;
        n.step = Lerp(0.5f, i == kPartStones ? 0.7f : 1.0f, Random01(rng));
        n.life = i == kPartStones ? Lerp(1.3f, 0.1f, Random01(rng)) : Lerp(2.0f, 0.5f, Random01(rng));
        n.size = Lerp(1.6f, 2.5f, Random01(rng));
        n.roll = Lerp(-roll, roll, Random01(rng));
    }
}

// The way to the first particle begins where the emitter was in the frame before.
void StartEmitter(WheelEmitter* e)
{
    if (e->active)
        return;
    e->active = e->trailOn = true;
    for (WheelSubEmitter& part : e->parts)
        Switch(&part, true);
}

// 0x005F0C20. Emitters that are off move along too.
void MoveEmitter(WheelEmitter* e, const Vec3f& position, bool lifted)
{
    for (uint32_t i = 0u; i < kPartCount; ++i)
    {
        WheelSubEmitter& part = e->parts[i];
        part.position = position;
        if (lifted)
            part.position.y += part.next.size * (i == kPartSmoke ? 0.5f : 0.4f);
    }
}

void StepWheelEmitter(VehicleEffects* fx, WheelEmitter* e, uint8_t wheel, const Contact& c, float wetness, float dt)
{
    if (!e->made)
        MakeWheelEmitter(e, &fx->random);
    StartEmitter(e);
    MoveEmitter(e, c.position, true);
    const WheelMotion motion = MotionOf(*e, c);
    const float t = std::min(1.0f, std::fabs(c.spin) / kFullEffectSpeed);

    Parts parts = {{}, e->trailOn};
    for (uint32_t i = 0u; i < kPartCount; ++i)
        parts.on[i] = e->parts[i].on;
    SwitchWheelParts(c.weights, c.waterDepth, wetness, e->motion, &parts); // Goes by the frame before
    e->motion = motion;
    if (t < 0.15f)
        parts.on[kPartGrass] = false;

    for (uint32_t i = 0u; i < kPartCount; ++i)
    {
        WheelSubEmitter& part = e->parts[i];
        Switch(&part, parts.on[i]);
        if (!part.on)
            continue;
        Setup s;
        if (c.player)
            SetupPlayerPart(i, c, motion, t, wetness, &s);
        else
            SetupPart(i, c, motion, t, wetness, e->time, &s);
        s.size = {s.size.lo * c.sizes[i], s.size.hi * c.sizes[i]};
        Emit(fx, &part, s, c, motion == WheelMotion::SpinningInPlace, dt);
    }

    if (e->trailOn && !parts.trail)
        FinishTrail(&fx->skids, e);
    e->trailOn = parts.trail;
    if (e->trailOn)
        GrowTrail(&fx->skids, e, wheel, c);
    e->position = c.position;
    e->time += 4.0f * dt; // 0x005F0B50
    e->placed = true;
}

void StepAxleEmitter(VehicleEffects* fx, WheelEmitter* e, const Contact& c, float wetness, float dt)
{
    StartEmitter(e);
    MoveEmitter(e, c.position, false);
    e->trailOn = false;
    const WheelMotion motion = MotionOf(*e, c);
    const float t = std::min(1.0f, std::fabs(c.spin) / kFullEffectSpeed);
    bool smoke = e->parts[kPartSmoke].on, water = e->parts[kPartWater].on;
    SwitchAxleParts(c.weights, c.waterDepth, wetness, e->motion, &smoke, &water);
    e->motion = motion;
    const bool on[2] = {smoke, water};
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        WheelSubEmitter& part = e->parts[i];
        Switch(&part, on[i]);
        if (!part.on)
            continue;
        Setup s;
        SetupAxlePart(i, c, motion, t, &s);
        // Its water keeps throwing by distance
        Emit(fx, &part, s, c, i == kPartSmoke && motion == WheelMotion::SpinningInPlace, dt);
    }
    e->position = c.position;
    e->placed = true;
}

float CameraDistance(const EffectFrame& frame, const Vec3f& position)
{
    const Vec3f to = Sub(position, frame.eye);
    return Length(to) * (Dot(to, frame.view) < 0.0f ? 3.0f : 1.0f);
}

Vec3f GroundColour(const EffectFrame& frame, const Vec3f& position)
{
    RetailSurfaceBlend blend;
    if (frame.surfaces && frame.surfaces->sample)
        frame.surfaces->sample(frame.surfaces->user, position, &blend);
    return blend.colour;
}

// Where the drawn wheel meets the ground, and the point behind it that emits (0x005CAF40).
void PlaceContact(const RetailVehicleDynamics& d, const float* params, int w, const WheelEmitter& e, Vec3f* ground,
                  Contact* c)
{
    const RetailWheelState& wheel = d.wheels[w];
    const Vec3f left = Load(d.left), forward = Load(d.forward);
    const auto turn = [&](const float v[3]) {
        return Add(Add(Mul(left, v[0]), Mul(c->up, v[1])), Mul(forward, v[2]));
    };
    c->up = Load(d.up);
    c->radius = params[kPpRadius + (w & 1)];
    c->width = params[kPpTyreWidth + (w & 1)];
    c->forward = turn(&e.drawnAxis.x);
    // Not RetailWheelState::centre: that one is from before the vehicle moved
    const float shift = e.drawnCompression + params[kPpWheelRest - (w & 1)] + params[kPpWheelRestAll] - params[kPpBodyDrop];
    const Vec3f arm = Add(turn(wheel.hub), Mul(c->up, shift - c->radius));
    *ground = Add(Load(d.position), arm);
    c->position = Sub(*ground, Mul(forward, 0.5f * c->radius));
    // The original subtracts the part of the rotation (0x005CC370), and so do we; it counts from the origin of the body
    c->velocity = Sub(Load(d.velocity), Cross(Load(d.angularVelocity), Add(arm, turn(d.centreOfMass))));
    // Slower than kRestingTread counts as standing (0x00520510)
    c->spin = c->radius > 0.0f && std::fabs(wheel.jointSpeed) >= kRestingTread ? wheel.jointSpeed / c->radius : 0.0f;
    c->slip = WheelEffectSlip(d, params, w);
    c->compression = wheel.shownCompression;
    c->waterDepth = d.waterDepth[w];
    c->weights = wheel.weights;
}

void StepVehicle(VehicleEffects* fx, const EffectVehicle& vehicle, const EffectFrame& frame, const Contact* placed,
                 const Vec3f* grounds, float cameraDistance)
{
    const RetailVehicleDynamics& d = vehicle.state->retail;
    const float* params = vehicle.params;
    const bool player = vehicle.slot == 0u;
    WheelEmitter* emitters = fx->wheels[vehicle.slot];
    WheelEmitter* axle = &fx->axles[vehicle.slot];
    bool near = cameraDistance <= kEffectRange;
    float thin = 1.0f;
    if (frame.cheap && !player)
    {
        thin = Clamp(1.0f + (cameraDistance - kThinFrom) / kThinPer, 1.0f, kThinMost);
        near = near && (cameraDistance <= kBehindFrom || Dot(Sub(vehicle.state->position, frame.eye), frame.view) > 0.0f);
    }

    auto& ground = fx->ground[vehicle.slot];
    if (!player && near)
    {
        const Vec3f moved = Sub(vehicle.state->position, ground.at);
        if (moved.x * moved.x + moved.z * moved.z > 25.0f)
        {
            ground.colour = GroundColour(frame, vehicle.state->position);
            ground.at = vehicle.state->position;
        }
    }

    const uint32_t without = static_cast<uint32_t>(std::max(0.0f, params[kPpNoEffectWheels]));
    Contact contacts[kRetailMaxWheels];
    for (int w = 0; w < kRetailMaxWheels; ++w)
    {
        WheelEmitter* e = &emitters[w];
        if (w >= d.wheelCount || ((without >> w) & 1u) != 0u)
        {
            StopEmitter(fx, e);
            continue;
        }
        Contact& c = contacts[w];
        c = placed[w];
        c.player = player;
        c.anchor = player ? static_cast<int8_t>(w) : static_cast<int8_t>(-1);
        c.cameraDistance = cameraDistance;
        c.speedShare = Clamp(Length(Load(d.velocity)) / kFullEffectSpeed, 0.0f, 1.0f);
        c.sizes[kPartSmoke] = params[kPpSmokeSize];
        c.sizes[kPartWater] = params[kPpWaterSize];
        c.sizes[kPartStones] = params[kPpStonesSize];
        c.sizes[kPartGrass] = params[kPpGrassSize];
        c.thin = thin;
        if (frame.cheap && !player && cameraDistance > kBitsTo)
            c.sizes[kPartWater] = c.sizes[kPartStones] = c.sizes[kPartGrass] = 0.0f;
        c.colour = ground.colour;
        const bool touches = d.wheels[w].compression > 0.0f || (params[kPpWaterEffects] > 0.0f && c.waterDepth > 0.0f);
        const bool active = near && c.compression > 0.01f && touches;
        if (near && player && (active || (w & 1) != 0))
            c.colour = GroundColour(frame, grounds[w]);
        if (!active)
        {
            StopEmitter(fx, e);
            if (e->made)
                MoveEmitter(e, c.position, true);
            e->position = c.position;
            e->placed = true;
            continue;
        }
        StepWheelEmitter(fx, e, static_cast<uint8_t>(vehicle.slot * kRetailMaxWheels + static_cast<uint32_t>(w)), c, frame.wetness,
                         frame.dt);
    }

    if (!near || d.wheelCount < 4)
    {
        StopEmitter(fx, axle);
        return;
    }
    // 0x005CE530
    Contact c = contacts[1];
    const Contact& o = contacts[3];
    const auto mean = [](const Vec3f& a, const Vec3f& b) { return Mul(Add(a, b), 0.5f); };
    c.position = Add(mean(c.position, o.position), Mul(c.up, 0.5f * c.radius));
    c.velocity = mean(c.velocity, o.velocity);
    c.forward = mean(c.forward, o.forward);
    c.spin = 0.5f * (c.spin + o.spin);
    c.slip = 0.5f * (c.slip + o.slip);
    c.waterDepth = 0.5f * (c.waterDepth + o.waterDepth);
    c.anchor = -1;
    StepAxleEmitter(fx, axle, c, frame.wetness, frame.dt);
}

// ---- Exhaust pipes ------------------------------------------------------------------------------------------------

// 0x005D9D60: the throttle closes and the engine slows down quickly from high speed.
void StepBackfire(ExhaustState* e, const RetailVehicleDynamics& d, const float* params, uint32_t* random, float dt)
{
    e->backfire = std::max(0.0f, e->backfire - 2.0f * dt);
    e->backfireWait -= dt;
    const float change = (d.displayRpm - e->lastRpm) / dt;
    e->lastRpm = d.displayRpm;
    const float range = params[kPpMaxRpm] - params[kPpIdleRpm];
    if (d.throttle > params[kPpBackfireThrottle] || !(range > 0.0f) ||
        (d.displayRpm - params[kPpIdleRpm]) / range < params[kPpBackfireRpm] || change >= params[kPpBackfireFall] ||
        e->backfireWait >= 0.0f)
        return;
    e->backfireWait = (0.5f * Random01(random) + 1.0f) * params[kPpBackfireWait];
    e->backfire = 1.0f;
}

// 0x005D00C0
ExhaustState NewExhaust(uint32_t* random)
{
    ExhaustState e;
    for (float& interval : e.smokeInterval)
        interval = Lerp(0.03f, 0.08f, Random01(random)); // .05 to .1 s after the first
    return e;
}

float TopSpeedShare(const EffectVehicle& v)
{
    const float top = v.params[kPpTopSpeed] * 0.869565f * 0.277778f;
    return top > 0.0f ? Length(Load(v.state->retail.velocity)) / top : 0.0f;
}

// 0x005CF2D0. The original asks how fast the player is (0x00423380), also for the flames of all others.
void StepExhausts(VehicleEffects* fx, const EffectVehicle& vehicle, float playerShare, const EffectFrame& frame)
{
    const RetailVehicleDynamics& d = vehicle.state->retail;
    const float* params = vehicle.params;
    ExhaustState& e = fx->exhausts[vehicle.slot];
    StepBackfire(&e, d, params, &fx->random, frame.dt);
    const float reach = CameraDistance(frame, vehicle.state->position);
    if (!vehicle.exhausts || reach > kEffectRange ||
        Dot(Sub(vehicle.state->position, frame.eye), frame.view) < -5.0f) // Only vehicles that are seen
        return;

    const Vec3f velocity = Load(d.velocity);
    const float speed = Length(velocity), throttle = Clamp(d.throttle, 0.0f, 1.0f);
    const float share = TopSpeedShare(vehicle);
    const float load = Clamp(50.0f * d.wheels[0].shownCompression, 0.0f, 1.0f);
    const float strength = std::max(e.backfire, Clamp(20.0f * (playerShare - 0.9f), 0.0f, 1.0f) * load);
    const float flame = strength * strength;
    const bool smokes = speed < kExhaustSmokeSpeed;
    if (!smokes && flame < 0.01f)
        return;

    Setup s;
    if (smokes)
    {
        const float size = 1.0f + 1.5f * params[kPpExhaustSmoke] * throttle;
        const float alpha = 0.6f * (1.0f - speed / kExhaustSmokeSpeed);
        s.cell = EffectCell::Exhaust;
        s.mirrors = false;
        s.alphaCurve = EffectCurve::Fall;
        s.sizeCurve = EffectCurve::Grow;
        s.life = {0.5f, 1.0f};
        s.size = {0.15f * size, 0.3f * size};
        s.roll = {-kPi, kPi};
        s.rollSpeed = {-1.0f, 1.0f};
        s.Colour(s.colourLo, {0.0f, 0.0f, 0.0f}, alpha);
        s.Colour(s.colourHi, {0.1f, 0.1f, 0.1f}, alpha);
    }
    for (uint32_t i = 0u; i < std::min(vehicle.exhaustCount, kMaxExhausts); ++i)
    {
        const VehicleExhaust& pipe = vehicle.exhausts[i];
        const float* m = vehicle.chassis.m;
        const auto turn = [m](const Vec3f& v) {
            return Vec3f{v.x * m[0] + v.y * m[4] + v.z * m[8], v.x * m[1] + v.y * m[5] + v.z * m[9],
                         v.x * m[2] + v.y * m[6] + v.z * m[10]};
        };
        const Vec3f position = Add(turn(pipe.position), {m[12], m[13], m[14]}), direction = turn(pipe.direction);
        if (flame >= 0.01f && fx->flameCount < kMaxExhaustFlames)
            fx->flames[fx->flameCount++] = {position, direction, 0.4f * flame, 0.5f * flame, share > 0.95f};
        if (!smokes)
            continue;
        e.smokeTimer[i] += frame.dt;
        if (e.smokeTimer[i] <= e.smokeInterval[i])
            continue;
        e.smokeTimer[i] = 0.0f;
        e.smokeInterval[i] = Lerp(0.05f, 0.1f, Random01(&fx->random));
        s.Velocity(Add(direction, Mul(velocity, -0.12f)));
        s.accel = Mul(direction, -1.0f);
        Spawn(fx, s, e.smoke[i], position, -1, vehicle.slot == 0u);
        Draw(&e.smoke[i], s, kFreshAll, &fx->random); // For the next one
    }
}

// Corners of the three quads of a flame (0x005EDB20): across, then the two along the jet.
void FlameCorners(const ExhaustFlame& f, float time, Vec3f (&out)[3][4])
{
    const Vec3f& d = f.direction;
    const auto unit = [](const Vec3f& v, float length) {
        const float l = Length(v);
        return Mul(v, l > 1.0e-6f ? length / l : 0.0f);
    };
    const Vec3f s = unit(Cross(d, Cross({1.0f, 0.0f, 0.0f}, d)), 1.0f), t = unit(Cross(s, d), 1.0f);
    const Vec3f sides[2] = {unit(Sub(s, t), f.reach), unit(Add(s, t), f.reach)};
    const Vec3f front = Add(f.position, Mul(d, 0.05f)), back = Sub(f.position, Mul(d, 0.05f));
    const Vec3f jet = Mul(d, f.length * (1.0f + 0.1f * std::sin(8.0f * time)));
    out[0][0] = Add(front, sides[0]);
    out[0][1] = Sub(front, sides[1]);
    out[0][2] = Add(front, sides[1]);
    out[0][3] = Sub(front, sides[0]);
    for (int q = 0; q < 2; ++q)
    {
        out[1 + q][0] = Add(back, sides[q]);
        out[1 + q][1] = Sub(back, sides[q]);
        out[1 + q][2] = Add(out[1 + q][0], jet);
        out[1 + q][3] = Add(out[1 + q][1], jet);
    }
}

} // namespace

float EvalEffectCurve(EffectCurve curve, float u)
{
    switch (curve)
    {
    case EffectCurve::One: return 1.0f;
    case EffectCurve::Fall: return 1.0f - u;
    case EffectCurve::FallSquared: return (1.0f - u) * (1.0f - u);
    case EffectCurve::Bell:
    {
        const float l = std::log(2.35f * u + 0.38f);
        return 1.0f - l * l;
    }
    case EffectCurve::Grow: return 0.75f * u + 0.25f;
    case EffectCurve::GrowRoot: return std::sqrt(0.75f * u + 0.25f);
    case EffectCurve::Root: return std::sqrt(u);
    }
    return 1.0f;
}

void ResetVehicleEffects(VehicleEffects* fx)
{
    SkidTrailVertex* const vertices = fx->skids.vertices;
    fx->particleCount = 0u;
    for (uint32_t v = 0u; v < kMaxEffectVehicles; ++v)
    {
        for (WheelEmitter& e : fx->wheels[v])
            e = WheelEmitter();
        fx->axles[v] = WheelEmitter();
        fx->ground[v].at = {1.0e9f, 0.0f, 0.0f};
        fx->exhausts[v] = NewExhaust(&fx->random);
    }
    fx->flameCount = 0u;
    for (SkidTrail& t : fx->skids.trails)
        t = SkidTrail();
    fx->skids.liveCount = 0u;
    fx->skids.vertices = vertices;
}

float WheelEffectSlip(const RetailVehicleDynamics& d, const float* params, int wheel)
{
    const RetailWheelState& w = d.wheels[wheel];
    if (!(w.shownCompression > 0.01f))
        return 0.0f;
    const float limit = params[kPpSlipLimit];
    const float used = w.capacity > 0.0f ? w.demand / w.capacity : 0.0f;
    const float brake = Length(Load(d.velocity)) >= 2.0f ? d.brakePedal : 0.0f;
    return std::max(0.0f, used + 2.0f * limit * brake - limit);
}

void StepVehicleEffects(VehicleEffects* fx, const EffectVehicle* vehicles, uint32_t count, const EffectFrame& frame)
{
    if (!(frame.dt > 0.0f))
        return;
    uint32_t listed = 0u;
    float playerShare = 0.0f;
    Contact placed[kMaxEffectVehicles][kRetailMaxWheels];
    Vec3f grounds[kMaxEffectVehicles][kRetailMaxWheels];
    Vec3f anchorMoves[kRetailMaxWheels] = {};
    const auto usable = [](const EffectVehicle& v) {
        return v.slot < kMaxEffectVehicles && v.state && v.params && v.state->retail.ready;
    };
    count = std::min(count, kMaxEffectVehicles);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const EffectVehicle& v = vehicles[i];
        if (!usable(v))
            continue;
        if (v.slot == 0u)
            playerShare = TopSpeedShare(v);
        for (int w = 0; w < v.state->retail.wheelCount; ++w)
        {
            WheelEmitter& e = fx->wheels[v.slot][w];
            const float target = v.state->retail.wheels[w].shownCompression;
            const Vec3f axis = Load(v.state->retail.wheels[w].drawnAxis);
            const bool fresh = e.drawnCompression < 0.0f;
            e.drawnCompression =
                fresh ? target : Lerp(target, e.drawnCompression, std::exp2(-frame.dt * kDrawnSpringRate));
            e.drawnAxis = fresh || (w & 1) != 0
                              ? axis
                              : Add(axis, Mul(Sub(e.drawnAxis, axis), std::pow(1.3f, -frame.dt * kDrawnSteerRate)));
            PlaceContact(v.state->retail, v.params, w, e, &grounds[i][w], &placed[i][w]);
            if (v.slot == 0u && e.placed)
            {
                anchorMoves[w] = Sub(placed[i][w].position, e.position);
                if (Length(anchorMoves[w]) > kAnchorJump)
                    anchorMoves[w] = {0.0f, 0.0f, 0.0f};
            }
        }
    }
    StepParticles(fx, anchorMoves, frame.dt);
    fx->flameCount = 0u;
    fx->time = std::fmod(fx->time + frame.dt, 2.0f * kPi); // A whole number of flickers
    for (uint32_t i = 0u; i < count; ++i)
    {
        const EffectVehicle& v = vehicles[i];
        if (!usable(v))
            continue;
        listed |= 1u << v.slot;
        StepVehicle(fx, v, frame, placed[i], grounds[i], CameraDistance(frame, v.state->position));
        StepExhausts(fx, v, playerShare, frame);
    }
    for (uint32_t s = 0u; s < kMaxEffectVehicles; ++s)
    {
        if ((listed >> s) & 1u)
            continue;
        for (WheelEmitter& e : fx->wheels[s])
            StopEmitter(fx, &e);
        StopEmitter(fx, &fx->axles[s]);
        fx->exhausts[s] = NewExhaust(&fx->random);
    }
    StepTrails(&fx->skids, frame.eye, frame.dt);
    fx->peakParticles = std::max(fx->peakParticles, fx->particleCount);
}

uint32_t PackEffectParticles(const VehicleEffects& fx, const Vec3f& eye, const Vec3f& view, SpecialEffectsVertex* out,
                             uint32_t* outExhaust, const EffectDrawLimits& limits)
{
    static constexpr float kCells[7][4] = {
        {0.0f, 0.0f, 0.5f, 0.5f}, {0.5f, 0.0f, 0.5f, 0.5f}, {0.0f, 0.5f, 0.5f, 0.5f}, {0.75f, 0.5f, 0.25f, 0.25f},
        {0.5f, 0.75f, 0.25f, 0.25f}, {0.75f, 0.75f, 0.25f, 0.125f}, {0.0f, 0.0f, 1.0f, 1.0f},
    };
    struct Visible
    {
        float depth;
        uint16_t index; // From kMaxEffectParticles on: quads of the flames
        bool exhaust;
        Vec3f position;
        float size, alpha;
        float area; // In screens; 0: not limited
        bool player;
    };
    static Visible visible[kMaxEffectQuads]; // Only the thread that draws comes here
    static Vec3f flames[kMaxExhaustFlames][3][4];
    uint32_t count = 0u, exhaust = 0u;
    const float level = std::max(1.0e-6f, std::sqrt(view.x * view.x + view.z * view.z));
    const Vec3f right = {view.z / level, 0.0f, -view.x / level};
    const Vec3f up = Cross(view, right);
    for (uint32_t i = 0u; i < fx.particleCount; ++i)
    {
        const EffectParticle& p = fx.particles[i];
        if (!(p.age > 0.0f)) // Shows from its second frame on
            continue;
        const float u = p.age / p.life;
        Visible& o = visible[count];
        o.position = Add(p.origin, Add(Mul(p.velocity, p.age), Mul(p.accel, 0.5f * p.age * p.age)));
        o.size = (p.fades ? std::min(p.size, kMaxFadingSize) : p.size) * EvalEffectCurve(p.sizeCurve, u);
        o.alpha = p.rgba[3] * EvalEffectCurve(p.alphaCurve, u);
        if (p.fades)
        {
            // sfx.vhl:vh_bboard_soft_static: goes in front of the camera and in the last fifth of its life
            const float near = Clamp((Length(Sub(o.position, eye)) - 1.25f) / 0.75f, 0.0f, 1.0f);
            o.alpha *= near * (1.0f - Clamp((u - 0.8f) / 0.1f, 0.0f, 1.0f));
            if (o.alpha <= 0.01f)
                continue;
        }
        o.depth = Dot(Sub(o.position, eye), view);
        o.index = static_cast<uint16_t>(i);
        o.exhaust = p.cell == EffectCell::Exhaust;
        o.player = p.player;
        o.area = 0.0f;
        if (o.depth > 0.3f)
        {
            const float pixels = kFocalPixels / o.depth;
            if (limits.halfPixels > 0.0f && p.fades)
                o.size = std::min(o.size, limits.halfPixels / pixels);
            if (limits.screens > 0.0f)
            {
                const Vec3f d = Sub(o.position, eye);
                const float x = 480.0f + pixels * Dot(d, right), y = 272.0f + pixels * Dot(d, up), h = pixels * o.size;
                const float w = std::min(960.0f, x + h) - std::max(0.0f, x - h);
                const float t = std::min(544.0f, y + h) - std::max(0.0f, y - h);
                o.area = w > 0.0f && t > 0.0f ? w * t / (960.0f * 544.0f) : 0.0f;
            }
        }
        if (o.alpha > 0.0f && o.depth > -1.5f * o.size)
        {
            ++count;
            exhaust += o.exhaust;
        }
    }
    for (uint32_t i = 0u; i < fx.flameCount; ++i)
    {
        FlameCorners(fx.flames[i], fx.time, flames[i]);
        for (uint32_t q = 0u; q < 3u; ++q)
        {
            const Vec3f(&c)[4] = flames[i][q];
            Visible& o = visible[count];
            o.position = Mul(Add(Add(c[0], c[1]), Add(c[2], c[3])), 0.25f);
            o.depth = Dot(Sub(o.position, eye), view);
            o.index = static_cast<uint16_t>(kMaxEffectParticles + 3u * i + q);
            o.exhaust = false;
            o.player = true;
            o.area = 0.0f;
            count += o.depth > -1.0f;
        }
    }
    if (limits.screens > 0.0f)
    {
        // Nearest first: the player's pieces count but stay whole, the others share the rest and fade beyond it
        std::sort(visible, visible + count, [](const Visible& a, const Visible& b) {
            return a.player != b.player ? a.player : a.depth < b.depth;
        });
        float used = 0.0f, others = 0.0f;
        uint32_t kept = 0u;
        for (uint32_t i = 0u; i < count; ++i)
        {
            Visible o = visible[i];
            if (o.player)
                used += o.area;
            else if (o.area > 0.0f)
            {
                const float room = std::max(limits.screens - used, kOthersLeast);
                const float share = Clamp((room - others) / kFadeScreens, 0.0f, 1.0f);
                others += o.area;
                o.alpha *= share;
                if (!(o.alpha > 0.004f))
                {
                    exhaust -= o.exhaust;
                    continue;
                }
            }
            visible[kept++] = o;
        }
        count = kept;
    }
    std::sort(visible, visible + count, [](const Visible& a, const Visible& b) {
        return a.exhaust != b.exhaust ? a.exhaust : a.depth > b.depth;
    });
    const auto write = [&out](const Vec3f& at, float roll, float u, float v, float x, float y, const uint16_t rgba[4]) {
        out->positionRotation[0] = at.x;
        out->positionRotation[1] = at.y;
        out->positionRotation[2] = at.z;
        out->positionRotation[3] = roll;
        out->uvscale[0] = Half(u);
        out->uvscale[1] = Half(v);
        out->uvscale[2] = Half(x);
        out->uvscale[3] = Half(y);
        std::memcpy(out->rgba, rgba, 8u);
        ++out;
    };
    for (uint32_t i = 0u; i < count; ++i)
    {
        const Visible& o = visible[i];
        if (o.index >= kMaxEffectParticles)
        {
            // The jet uses the left half of the picture, the quad across the right one
            static constexpr float kFlame[4] = {2.0f, 1.6f, 0.4f, 1.0f}, kTopSpeedFlame[4] = {1.2f, 1.2f, 3.0f, 1.0f};
            const uint32_t f = (o.index - kMaxEffectParticles) / 3u, q = (o.index - kMaxEffectParticles) % 3u;
            const float* cell = kCells[static_cast<uint32_t>(EffectCell::Flame)];
            const float* c = fx.flames[f].topSpeed ? kTopSpeedFlame : kFlame;
            const uint16_t rgba[4] = {Half(c[0]), Half(c[1]), Half(c[2]), Half(c[3])};
            const float half = 0.5f * cell[2], left = cell[0] + (q == 0u ? half : 0.0f);
            // As an octagon: the same square with every corner twice, from corner 1 on, which keeps its diagonal
            static constexpr uint8_t kRound[8] = {1u, 1u, 3u, 3u, 2u, 2u, 0u, 0u};
            for (uint32_t n = 0u; n < (limits.corner > 0.0f ? 8u : 4u); ++n)
            {
                const uint32_t k = limits.corner > 0.0f ? kRound[n] : n;
                const bool low = (q == 0u) == (k >= 2u);
                write(flames[f][q][k], 0.0f, left + ((k & 1u) ? half : 0.0f), cell[1] + (low ? cell[3] : 0.0f), 0.0f,
                      0.0f, rgba);
            }
            continue;
        }
        const EffectParticle& p = fx.particles[o.index];
        const float* cell = kCells[static_cast<uint32_t>(p.cell)];
        const uint16_t rgba[4] = {Half(p.rgba[0]), Half(p.rgba[1]), Half(p.rgba[2]), Half(o.alpha)};
        // x, y: -1..1 across the quad
        const auto corner = [&](float x, float y) {
            const float u = 0.5f + (p.mirrored ? -0.5f : 0.5f) * x;
            write(o.position, p.roll, cell[0] + u * cell[2], cell[1] + (0.5f - 0.5f * y) * cell[3], x * o.size,
                  y * o.size, rgba);
        };
        if (limits.corner > 0.0f)
        {
            // Only the round puffs lose their corners, the others repeat them
            const bool puff = p.cell == EffectCell::Smoke || p.cell == EffectCell::AxleDust;
            const float a = puff ? limits.corner : 1.0f;
            corner(-1.0f, -a);
            corner(-1.0f, a);
            corner(-a, 1.0f);
            corner(a, 1.0f);
            corner(1.0f, a);
            corner(1.0f, -a);
            corner(a, -1.0f);
            corner(-a, -1.0f);
        }
        else
        {
            for (uint32_t k = 0u; k < 4u; ++k)
                corner((k >> 1u) != 0u ? 1.0f : -1.0f, (k & 1u) != 0u ? 1.0f : -1.0f);
        }
    }
    if (outExhaust)
        *outExhaust = exhaust;
    return count;
}

uint32_t PackSkidTrailIndices(const SkidTrails& skids, const Vec3f& eye, const Vec3f& view, uint16_t* out,
                              SkidTrailSet set)
{
    uint16_t* const start = out;
    for (uint32_t i = 0u; i < kMaxSkidTrails; ++i)
    {
        const SkidTrail& t = skids.trails[i];
        if (t.state == SkidTrail::State::Free || t.count < 2u ||
            Dot(Sub(t.middle, eye), view) < -(t.reach + 1.0f))
            continue;
        const bool flat = t.wheel >= kRetailMaxWheels && !t.tarmac; // the first vehicle is the player's
        if (set != SkidTrailSet::All && flat != (set == SkidTrailSet::Flat))
            continue;
        for (uint32_t p = 0u; p + 1u < t.count; ++p, out += 6)
        {
            const uint16_t base = static_cast<uint16_t>(i * kSkidTrailVertices + p * 2u);
            out[0] = base;
            out[1] = static_cast<uint16_t>(base + 1u);
            out[2] = static_cast<uint16_t>(base + 2u);
            out[3] = static_cast<uint16_t>(base + 2u);
            out[4] = static_cast<uint16_t>(base + 1u);
            out[5] = static_cast<uint16_t>(base + 3u);
        }
    }
    return static_cast<uint32_t>(out - start);
}

} // namespace fuelgx
