// src/vehicle_loose.cpp, see include/fuelgx/vehicle_loose.h
#include "fuelgx/vehicle_loose.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/vehicle_rig.h"

namespace fuelgx
{
namespace
{

constexpr float kLoosens = 1.6f;    // 0x009DC470
constexpr float kFallsOff = 30.0f;  // LDYN, the default of 0x006A2930; no vehicle sets another
constexpr float kNewDamage = 0.01f; // 0x0099614C
constexpr float kJump = 5.0f;       // A vehicle that moves so far in a step was put there
// The fallen body (ours; the original makes it one of its loose objects)
constexpr float kFall = 9.81f, kBounce = 0.25f, kGrip = 0.6f, kSleepSpeed = 0.15f, kSleepAfter = 0.5f;
constexpr float kMostSpin = 15.0f;
constexpr float kPi = 3.14159265f;
constexpr float kShakeDefault = 0.020943953f; // 0x009DD3CC, 1.2 degrees: RPM without a number, or with one that cannot be read
constexpr float kShakePhase = 0.01f;          // 0x0099614C, radians per second and rpm
constexpr float kFanTurn = 0.002f;            // 0x009DC014

Vec3f Add(const Vec3f& a, const Vec3f& b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
Vec3f Sub(const Vec3f& a, const Vec3f& b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
Vec3f Mul(const Vec3f& a, float s) { return {a.x * s, a.y * s, a.z * s}; }
float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
Vec3f Cross(const Vec3f& a, const Vec3f& b)
{
    return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x};
}
float Length(const Vec3f& a) { return std::sqrt(Dot(a, a)); }
Vec3f Turn(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8], v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9],
            v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10]};
}
Vec3f TurnBack(const Vec3f& v, const Mat4& m)
{
    return {v.x * m.m[0] + v.y * m.m[1] + v.z * m.m[2], v.x * m.m[4] + v.y * m.m[5] + v.z * m.m[6],
            v.x * m.m[8] + v.y * m.m[9] + v.z * m.m[10]};
}
Vec3f Origin(const Mat4& m) { return {m.m[12], m.m[13], m.m[14]}; }
Vec3f Place(const Vec3f& v, const Mat4& m) { return Add(Turn(v, m), Origin(m)); }

Vec3f InBox(const LooseBox& b, const Vec3f& p)
{
    const Vec3f d = Sub(p, b.center);
    return {Dot(d, b.axes[0]), Dot(d, b.axes[1]), Dot(d, b.axes[2])};
}

// The share of a hit in this ball that shakes the part: its radius over the distance, 0 out of reach (0x0075FD20).
float HitShare(const LooseBox& box, const DamageBall& ball)
{
    const Vec3f p = InBox(box, ball.center);
    const Vec3f out = {std::max(0.0f, std::fabs(p.x) - box.half.x), std::max(0.0f, std::fabs(p.y) - box.half.y),
                       std::max(0.0f, std::fabs(p.z) - box.half.z)};
    const float distance = Length(out);
    if (!(ball.radius > 0.0f) || distance > ball.radius)
        return 0.0f;
    if (distance > 0.003f)
        return ball.radius / distance;
    const float depth = std::min({box.half.x - std::fabs(p.x), box.half.y - std::fabs(p.y), box.half.z - std::fabs(p.z)});
    return ball.radius / (ball.radius + std::max(0.0f, depth));
}

// Right-handed turn about axis 0..2, row vectors
Mat4 AxisTurn(uint32_t axis, float angle)
{
    Mat4 r = {};
    r.m[15] = 1.0f;
    const uint32_t a = (axis + 1u) % 3u, b = (axis + 2u) % 3u;
    r.m[axis * 5u] = 1.0f;
    r.m[a * 5u] = r.m[b * 5u] = std::cos(angle);
    r.m[a * 4u + b] = std::sin(angle);
    r.m[b * 4u + a] = -r.m[a * 4u + b];
    return r;
}

void TurnBy(Mat4* m, const Vec3f& spin, float dt)
{
    const float rate = Length(spin);
    if (rate * dt < 1.0e-6f)
        return;
    const Vec3f k = Mul(spin, 1.0f / rate);
    const float c = std::cos(rate * dt), s = std::sin(rate * dt);
    for (int row = 0; row < 3; ++row)
    {
        float* const v = m->m + 4 * row;
        const Vec3f a = {v[0], v[1], v[2]};
        Vec3f r = Add(Add(Mul(a, c), Mul(Cross(k, a), s)), Mul(k, Dot(k, a) * (1.0f - c)));
        r = Mul(r, 1.0f / std::max(1.0e-6f, Length(r)));
        v[0] = r.x;
        v[1] = r.y;
        v[2] = r.z;
    }
}

void StepFallen(const VehicleLoosePart& p, LooseGroundFn ground, void* user, float dt, LoosePartState* s)
{
    if (s->still >= kSleepAfter)
        return;
    s->velocity.y -= kFall * dt;
    Vec3f center = Add(Place(p.bodyCenter, s->world), Mul(s->velocity, dt));
    TurnBy(&s->world, s->spin, dt);
    const float round = std::max(0.02f, Dot(p.bodyHalf, p.bodyHalf) / 3.0f); // inertia of a unit mass
    float deepest = 0.0f;
    bool touches = false;
    for (uint32_t k = 0u; k < 8u; ++k)
    {
        const Vec3f arm = Turn({(k & 1u) ? p.bodyHalf.x : -p.bodyHalf.x, (k & 2u) ? p.bodyHalf.y : -p.bodyHalf.y,
                                (k & 4u) ? p.bodyHalf.z : -p.bodyHalf.z}, s->world);
        const Vec3f at = Add(center, arm);
        const float depth = ground(user, at.x, at.z) - at.y;
        if (!(depth > 0.0f))
            continue;
        touches = true;
        deepest = std::max(deepest, depth);
        const Vec3f up = {0.0f, 1.0f, 0.0f};
        const Vec3f speed = Add(s->velocity, Cross(s->spin, arm));
        if (speed.y >= 0.0f)
            continue;
        const auto give = [&](const Vec3f& way) { const Vec3f t = Cross(arm, way); return 1.0f + Dot(t, t) / round; };
        const float push = -(speed.y < -1.0f ? 1.0f + kBounce : 1.0f) * speed.y / give(up);
        Vec3f impulse = Mul(up, push);
        const Vec3f slide = {speed.x, 0.0f, speed.z};
        const float pace = Length(slide);
        if (pace > 1.0e-4f)
        {
            const Vec3f way = Mul(slide, -1.0f / pace);
            impulse = Add(impulse, Mul(way, std::min(kGrip * push, pace / give(way))));
        }
        s->velocity = Add(s->velocity, impulse);
        s->spin = Add(s->spin, Mul(Cross(arm, impulse), 1.0f / round));
    }
    center.y += deepest;
    const float rate = Length(s->spin);
    if (rate > kMostSpin)
        s->spin = Mul(s->spin, kMostSpin / rate);
    if (touches)
        s->spin = Mul(s->spin, std::max(0.0f, 1.0f - 2.0f * dt));
    s->still = touches && Length(s->velocity) + rate * std::sqrt(round) < kSleepSpeed + kFall * dt ? s->still + dt : 0.0f;
    const Vec3f origin = Sub(center, Turn(p.bodyCenter, s->world));
    s->world.m[12] = origin.x;
    s->world.m[13] = origin.y;
    s->world.m[14] = origin.z;
}

void Swing(const VehicleLoosePart& p, const Mat4& before, const Mat4& chassis, float dt, LoosePartState* s)
{
    // In the world the point stays behind while the chassis moves on
    const Vec3f moved = Sub(Place(s->point, chassis), Place(s->point, before));
    s->point = Sub(s->point, TurnBack(moved, chassis));
    s->velocity.y -= p.rule.gravity * dt;
    s->velocity = Sub(s->velocity, Mul(s->velocity, std::min(1.0f, p.rule.damping * dt)));
    s->velocity = Add(s->velocity, Mul(Turn(Sub(p.rest, s->point), chassis), p.rule.spring * dt));
    const Vec3f from = s->point;
    s->point = Add(s->point, Mul(TurnBack(s->velocity, chassis), dt));
    const Vec3f q = InBox(p.limit, s->point), h = p.limit.half;
    const Vec3f held = {std::clamp(q.x, -h.x, h.x), std::clamp(q.y, -h.y, h.y), std::clamp(q.z, -h.z, h.z)};
    if (held.x == q.x && held.y == q.y && held.z == q.z)
        return;
    s->point = Add(p.limit.center, Add(Mul(p.limit.axes[0], held.x), Add(Mul(p.limit.axes[1], held.y), Mul(p.limit.axes[2], held.z))));
    s->velocity = Mul(Turn(Sub(s->point, from), chassis), 1.0f / dt);
}

std::string Value(const std::string& text, const char* key)
{
    const size_t at = text.find(key);
    if (at == std::string::npos)
        return std::string();
    const size_t from = at + std::char_traits<char>::length(key);
    return text.substr(from, text.find_first_of("+\"", from) - from);
}

// `RPM`, `RPM=0.5`: false without the word, NAN without a number that can be read ("0,3" is none).
// The axis that may follow is the long one in all of the game's lines.
bool ReadAmount(const std::string& line, const char* key, float* out)
{
    const size_t quote = line.rfind('"');
    const size_t at = line.find(key, quote == std::string::npos ? 0u : quote);
    if (at == std::string::npos)
        return false;
    *out = NAN;
    const char* const text = line.c_str() + at + 3u;
    if (*text != '=')
        return true;
    char* end = nullptr;
    const float value = std::strtof(text + 1, &end);
    if (end != text + 1 && (*end == '\0' || std::strchr(" \t\r\n;", *end)))
        *out = value;
    return true;
}

} // namespace

uint8_t ParseVehicleLooseNumber(const std::string& line)
{
    const size_t quote = line.rfind('"'); // names in quotes may contain it too
    const size_t at = line.find("DYN:", quote == std::string::npos ? 0u : quote);
    const int n = at == std::string::npos ? 0 : std::atoi(line.c_str() + at + 4u);
    return static_cast<uint8_t>(n > 0 && n < 256 ? n : 0);
}

bool ParseVehicleLooseRule(const std::string& line, VehicleLooseRule* out)
{
    const size_t start = line.find("V:DYN:");
    if (start == std::string::npos || line.find("LIMB=") != std::string::npos)
        return false;
    const int number = std::atoi(line.c_str() + start + 6u);
    if (number <= 0 || number > 255)
        return false;
    VehicleLooseRule r;
    r.number = static_cast<uint8_t>(number);
    if (ReadAmount(line, "RPM", &r.amount))
    {
        r.motion = LooseMotion::Shake;
        r.amount = std::isnan(r.amount) ? kShakeDefault : r.amount * kPi / 180.0f;
        *out = r;
        return r.amount != 0.0f;
    }
    if (ReadAmount(line, "TPM", &r.amount))
    {
        r.motion = LooseMotion::Turn;
        r.amount = std::isnan(r.amount) ? 1.0f : r.amount;
        *out = r;
        return r.amount != 0.0f;
    }
    const std::string point = Value(line, "POINT="), box = Value(line, "BOX=");
    const size_t axes = line.find("Axe", line.rfind('"') + 1u);
    if (point.empty() || box.empty() || axes == std::string::npos)
        return false;
    for (size_t i = axes + 3u; i < line.size() && line[i] >= 'X' && line[i] <= 'Z'; ++i)
        r.axes |= static_cast<uint8_t>(1u << (line[i] - 'X'));
    r.fromStart = line.find("AUTOSTART") != std::string::npos;
    r.pointCrc = DpcNameId(point.c_str());
    r.boxCrc = DpcNameId(box.c_str());
    r.gravity = std::strtof(Value(line, "GRAVITY=").c_str(), nullptr);
    r.spring = std::strtof(Value(line, "SPRING=").c_str(), nullptr);
    r.damping = std::strtof(Value(line, "DAMPING=").c_str(), nullptr);
    *out = r;
    return r.axes != 0u;
}

void ResetVehicleLoose(VehicleLoose* s)
{
    *s = VehicleLoose();
}

void ShakeVehicleLoose(const std::vector<VehicleLoosePart>& parts, const DamageBall& ball, float strength, VehicleLoose* s)
{
    const size_t count = std::min<size_t>(parts.size(), kMaxLooseParts);
    for (size_t k = 0u; k < count; ++k)
    {
        LoosePartState& p = s->parts[k];
        if (!parts[k].canBeHit || p.mode == LoosePartState::kOff)
            continue;
        const float share = HitShare(parts[k].hit, ball);
        const float shake = (parts[k].dented && share > 0.0f ? 1.0f : share) * strength;
        p.shaken += shake;
        p.total += shake;
        if (p.shaken <= kLoosens)
            continue;
        p.shaken = 0.0f;
        if (p.mode == LoosePartState::kFast)
        {
            p.mode = LoosePartState::kLoose;
            p.point = parts[k].rest;
        }
    }
}

void StepVehicleEngineParts(const std::vector<VehicleLoosePart>& parts, float rpm, float throttle, bool reverse, float dt,
                            VehicleLoose* s)
{
    constexpr float kFull = 2.0f * kPi;
    s->enginePhase = std::fmod(s->enginePhase + rpm * kShakePhase * dt, kFull);
    const float swing = 2.0f * std::cos(s->enginePhase) * (0.25f + 0.75f * std::clamp(throttle, 0.0f, 1.0f));
    const size_t count = std::min<size_t>(parts.size(), kMaxLooseParts);
    for (size_t k = 0u; k < count; ++k)
    {
        const VehicleLooseRule& rule = parts[k].rule;
        float& angle = s->parts[k].angle;
        if (rule.motion == LooseMotion::Shake)
            angle = swing * rule.amount;
        else if (rule.motion == LooseMotion::Turn)
            angle = std::fmod(angle + (reverse ? 1.0f : -1.0f) * rpm * rule.amount * kFanTurn * dt, kFull);
    }
}

bool LoosePartMoves(const LoosePartState& state)
{
    return state.mode != LoosePartState::kFast || state.angle != 0.0f;
}

void HitVehicleLoose(const std::vector<VehicleLoosePart>& parts, const Vec3f& bodyCenter, const Vec3f& bodyHalf,
                     const float (&damage)[kDamageParts], VehicleLoose* s)
{
    bool news = false, repaired = false;
    for (uint32_t i = 0u; i < kDamageParts; ++i)
    {
        news = news || std::fabs(damage[i] - s->seen[i]) > kNewDamage;
        repaired = repaired || damage[i] < s->seen[i] - kNewDamage;
    }
    if (repaired)
        ResetVehicleLoose(s);
    if (!news)
        return;
    for (uint32_t i = 0u; i < kDamageParts; ++i)
    {
        s->seen[i] = damage[i];
        if (!(damage[i] > 0.0f))
            continue;
        const DamageBall ball = MakeDamageBall(bodyCenter, bodyHalf, i, damage[i]);
        ShakeVehicleLoose(parts, ball, damage[i], s);
    }
}

void StepVehicleLoose(const std::vector<VehicleLoosePart>& parts, const Mat4& chassis, LooseGroundFn ground, void* user,
                      float dt, VehicleLoose* s)
{
    if (!(dt > 0.0f))
        return;
    const bool jumped = !s->ready || Length(Sub(Origin(chassis), Origin(s->chassis))) > kJump;
    const size_t count = std::min<size_t>(parts.size(), kMaxLooseParts);
    for (size_t k = 0u; k < count; ++k)
    {
        const VehicleLoosePart& p = parts[k];
        LoosePartState& state = s->parts[k];
        if (p.rule.motion != LooseMotion::Swing)
            continue;
        if (state.mode == LoosePartState::kFast && p.rule.fromStart)
        {
            state.mode = LoosePartState::kLoose;
            state.point = p.rest;
        }
        if (state.mode == LoosePartState::kOff)
            StepFallen(p, ground, user, dt, &state);
        if (state.mode != LoosePartState::kLoose)
            continue;
        if (jumped)
        {
            state.point = p.rest;
            state.velocity = {0.0f, 0.0f, 0.0f};
        }
        else
            Swing(p, s->chassis, chassis, dt, &state);
        if (state.total > kFallsOff && !jumped)
        {
            // It keeps the speed of its place on the vehicle and turns the way it swung
            const Vec3f arm = Sub(Place(p.rest, chassis), Place(p.pivot, chassis));
            const Vec3f ride = Mul(Sub(Place(p.rest, chassis), Place(p.rest, s->chassis)), 1.0f / dt);
            state.spin = Mul(Cross(arm, Sub(state.velocity, ride)), 1.0f / std::max(0.05f, Dot(arm, arm)));
            const float rate = Length(state.spin);
            if (rate > 0.5f * kMostSpin)
                state.spin = Mul(state.spin, 0.5f * kMostSpin / rate);
            state.velocity = ride;
            state.world = MultiplyAffine(LoosePartSwing(p, state), chassis);
            state.mode = LoosePartState::kOff;
        }
    }
    s->chassis = chassis;
    s->ready = true;
}

Mat4 LoosePartSwing(const VehicleLoosePart& part, const LoosePartState& state)
{
    const Vec3f at = Sub(state.point, part.pivot), rest = Sub(part.rest, part.pivot);
    Mat4 turn = {};
    turn.m[0] = turn.m[5] = turn.m[10] = turn.m[15] = 1.0f;
    const float now[3] = {std::atan2(at.z, at.y), std::atan2(at.x, at.z), std::atan2(at.y, at.x)};
    const float then[3] = {std::atan2(rest.z, rest.y), std::atan2(rest.x, rest.z), std::atan2(rest.y, rest.x)};
    if (part.rule.motion != LooseMotion::Swing)
        turn = AxisTurn(2u, state.angle);
    for (uint32_t axis = 0u; axis < 3u; ++axis)
        if (part.rule.axes & (1u << axis))
            turn = MultiplyAffine(turn, AxisTurn(axis, now[axis] - then[axis]));
    const Vec3f shift = Sub(part.pivot, Turn(part.pivot, turn));
    turn.m[12] = shift.x;
    turn.m[13] = shift.y;
    turn.m[14] = shift.z;
    return turn;
}

} // namespace fuelgx
