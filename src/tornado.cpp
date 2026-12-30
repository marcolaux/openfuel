// The tornado's way, sway and shape, see tornado.h.
#include "fuelgx/tornado.h"

#include <algorithm>
#include <cmath>

#include "fuelgx/retail_vehicle_dynamics.h"
#include "fuelgx/world_axes.h"
#include "vehicle_effects_math.h"

namespace fuelgx::tornado
{
namespace
{

constexpr float kPi = 3.14159265f;
// The set of 0x005E6860 for the big one; "Param" is a line of pp001.tsc
constexpr float kTopRadius = 400.0f, kFootRadius = 60.0f;                                    // Param 5210, 5211
constexpr float kSway = 200.0f, kSwaySpeed = 0.05f;                                          // Radians per second
constexpr float kStraight = 2.0f * kSway;                                                    // Length of the tangents
constexpr float kBendSpeed = 0.2f;                                                           // A new bend every 5 s
constexpr float kRepeat = 0.7f;                                                              // 5214
constexpr float kAboveCamera = 200.0f, kAboveFoot = 600.0f, kIntoClouds = 250.0f, kFollow = 0.1f;
constexpr uint32_t kFadeRings = 5u;
constexpr float kFadeInSeconds = 2.0f;                                                       // 5216
constexpr float kSmokeSize = 50.0f, kSmokeRise = 20.0f, kSmokeSpread = 1.5f, kSmokeAlpha = 0.4f; // 5221, 5223, 5225, 5227
constexpr float kSmokeTurnSlow = 0.02f, kSmokeTurnFast = 0.04f;                              // 5255, 5256
constexpr float kAround = 75.0f;
constexpr float kDiscHeight[kDiscs] = {500.0f, 200.0f}, kDiscTurn[kDiscs] = {0.2f, 0.3f};    // 5253

float Between(float a, float b, uint32_t* seed) { return Lerp(a, b, Random01(seed)); }

Vec3f NewBend(uint32_t* seed)
{
    return {Between(-0.5f, 0.5f, seed) * kStraight, kStraight, Between(-0.5f, 0.5f, seed) * kStraight};
}

float CloudsAt(const State& t, float cameraY) { return std::max(cameraY + kAboveCamera, t.foot.y + kAboveFoot); }

// One of the four places in every step
void LookAround(State* t, Ground ground, void* user)
{
    static constexpr float kX[4] = {kAround, 0.0f, -kAround, 0.0f}, kZ[4] = {0.0f, kAround, 0.0f, -kAround};
    const uint32_t i = t->nextAround;
    t->around[i] = ground ? ground(t->foot.x + kX[i], t->foot.z + kZ[i], user) : t->foot.y;
    t->nextAround = (i + 1u) & 3u;
}

void NewSmoke(Smoke* s, uint32_t* seed, float age)
{
    s->bright = Between(0.7f, 1.3f, seed);
    s->age = age;
    s->ageing = Between(0.03f, 0.06f, seed);
    s->angle = Between(0.0f, 2.0f * kPi, seed);
    s->turning = Between(kSmokeTurnSlow, kSmokeTurnFast, seed);
    s->roll = Between(-kPi, kPi, seed);
    s->rolling = Between(0.04f, 0.08f, seed);
}

} // namespace

const float kDiscHalfSize[kDiscs] = {6000.0f, 2000.0f};
const float kDiscAlpha[kDiscs] = {1.0f, 0.5f};

Path PathOfRace(const Vec3f& start, float startYaw, const Vec3f& finish)
{
    constexpr float kAhead = 300.0f, kAside = 100.0f;
    const Vec3f ahead = {std::sin(startYaw), 0.0f, std::cos(startYaw)};
    const Vec3f way = axes::NormalizeOr({finish.x - start.x, 0.0f, finish.z - start.z}, ahead);
    Vec3f side = {way.z, 0.0f, -way.x};
    if (ahead.z * way.x - ahead.x * way.z < 0.0f)
        side = {-side.x, 0.0f, -side.z};
    return {{start.x + ahead.x * kAhead + side.x * kAside, start.y, start.z + ahead.z * kAhead + side.z * kAside},
            {finish.x + way.x * kAhead + side.x * kAside, finish.y, finish.z + way.z * kAhead + side.z * kAside}};
}

void Start(State* t, const Path& path, float cameraY, Ground ground, void* user)
{
    *t = State();
    t->seed = 0x51F15EEDu;
    t->foot = path.from;
    t->to = path.to;
    if (ground)
        t->foot.y = ground(t->foot.x, t->foot.z, user);
    for (uint32_t i = 0u; i < 4u; ++i)
        LookAround(t, ground, user);
    t->topY = CloudsAt(*t, cameraY);
    t->bendFrom = NewBend(&t->seed);
    t->bendTo = NewBend(&t->seed);
    for (Smoke& s : t->smoke)
        NewSmoke(&s, &t->seed, Random01(&t->seed));
}

void Step(State* t, float cameraY, Ground ground, void* user, float dt)
{
    if (t->seed == 0u || !(dt > 0.0f))
        return;
    t->time += dt;
    const float x = t->to.x - t->foot.x, z = t->to.z - t->foot.z, left = std::hypot(x, z);
    if (left > 0.01f)
    {
        const float share = std::min(kSpeed * dt / left, 1.0f);
        t->foot.x += x * share;
        t->foot.z += z * share;
        if (ground)
            t->foot.y = ground(t->foot.x, t->foot.z, user);
    }
    LookAround(t, ground, user);
    t->topY += (CloudsAt(*t, cameraY) - t->topY) * std::min(kFollow * dt, 1.0f);
    t->sway = std::fmod(t->sway + kSwaySpeed * dt, 2.0f * kPi);
    t->bend += kBendSpeed * dt;
    if (t->bend >= 1.0f)
    {
        t->bend = 0.0f;
        t->bendFrom = t->bendTo;
        t->bendTo = NewBend(&t->seed);
    }
    for (Smoke& s : t->smoke)
    {
        s.age -= s.ageing * dt;
        s.angle = std::fmod(s.angle - s.turning * dt, 2.0f * kPi);
        s.roll += s.rolling * dt;
        if (s.age <= 0.0f)
            NewSmoke(&s, &t->seed, 1.0f);
    }
}

float Alpha(const State& t) { return Clamp(t.time / kFadeInSeconds, 0.0f, 1.0f); }

Vec3f TopOffset(const State& t)
{
    const float s = std::sin(t.sway), c = std::cos(t.sway);
    return {(c - s) * kSway, t.topY - t.foot.y + kIntoClouds, (s + c) * kSway};
}

namespace
{

// A cubic curve from the foot to the top, upright at the foot
struct Curve
{
    Vec3f top, end;
    explicit Curve(const State& t)
        : top(TopOffset(t)), end{Lerp(t.bendFrom.x, t.bendTo.x, t.bend) * 3.0f, Lerp(t.bendFrom.y, t.bendTo.y, t.bend) * 3.0f,
                                 Lerp(t.bendFrom.z, t.bendTo.z, t.bend) * 3.0f}
    {
    }
    Vec3f At(float s) const
    {
        const float s2 = s * s, s3 = s2 * s, p = 3.0f * s2 - 2.0f * s3, a = s3 - 2.0f * s2 + s, b = s3 - s2;
        return {p * top.x + b * end.x, p * top.y + a * (1.5f * kStraight) + b * end.y, p * top.z + b * end.z};
    }
};

} // namespace

Vec3f CentreAt(const State& t, float share) { return Curve(t).At(share); }

float RadiusAt(float share)
{
    const float s2 = share * share;
    return kFootRadius + kTopRadius * s2 * s2;
}

namespace
{

// Height of the ground `distance` from the foot towards (x, z), relative to the foot
float GroundTowards(const State& t, float x, float z, float distance)
{
    const float share = distance / kAround;
    return ((t.around[x > 0.0f ? 0 : 2] - t.foot.y) * std::fabs(x) + (t.around[z > 0.0f ? 1 : 3] - t.foot.y) * std::fabs(z)) * share;
}

} // namespace

void BuildFunnel(const State& t, float edge, Vertex out[kFunnelVertices])
{
    float cosines[kColumns], sines[kColumns];
    for (uint32_t c = 0u; c < kColumns; ++c)
    {
        const float angle = 2.0f * kPi * static_cast<float>(c % (kColumns - 1u)) / static_cast<float>(kColumns - 1u);
        cosines[c] = std::cos(angle);
        sines[c] = std::sin(angle);
    }
    const Curve curve(t);
    const float shown = Alpha(t);
    Vec3f centre = curve.At(0.0f);
    for (uint32_t r = 0u; r < kRings; ++r)
    {
        const float share = static_cast<float>(r) / static_cast<float>(kRings);
        const Vec3f next = curve.At(static_cast<float>(r + 1u) / static_cast<float>(kRings));
        const Vec3f axis = axes::NormalizeOr({next.x - centre.x, next.y - centre.y, next.z - centre.z}, {0.0f, 1.0f, 0.0f});
        const Vec3f u = axes::NormalizeOr({axis.y, -axis.x, 0.0f}, {1.0f, 0.0f, 0.0f}), v = axes::Cross(u, axis); // columns from +x to +z, clockwise from above
        const float radius = RadiusAt(share);
        const float up = static_cast<float>(r) / static_cast<float>(kRings - 1u), up4 = up * up * up * up;
        const float flat = 1.0f - up4 * up4 * up4; // the light comes from the side at the top too
        float fade = 1.0f;
        if (r + kFadeRings >= kRings)
        {
            const float x = 1.0f - static_cast<float>(r + kFadeRings - kRings) / static_cast<float>(kFadeRings - 1u);
            fade = x * (2.0f - x);
        }
        const float texV = kRepeat * (1.0f - share) * (2.0f - share), alpha = fade * shown;
        const float chord = 2.0f * std::sin(kPi / static_cast<float>(kColumns - 1u));
        const float middle = kPi / static_cast<float>(kColumns - 1u); // half a column on
        const float cm = std::cos(middle) * chord, sm = std::sin(middle) * chord;
        for (uint32_t c = 0u; c < kColumns; ++c)
        {
            const float ca = cosines[c], sa = sines[c];
            const Vec3f n = {u.x * ca + v.x * sa, u.y * ca + v.y * sa, u.z * ca + v.z * sa};
            // This point minus the next one, in units of the radius
            const float cs = sa * cm + ca * sm, ss = sa * sm - ca * cm;
            const Vec3f tangent = {u.x * cs + v.x * ss, u.y * cs + v.y * ss, u.z * cs + v.z * ss};
            const Vec3f normal = {n.x, n.y * flat, n.z};
            float there = 1.0f;
            const float beside = std::hypot(centre.x + n.x * radius, centre.z + n.z * radius);
            if (edge > 0.0f && r < 8u && beside > 1.0f)
            {
                const float x = (centre.x + n.x * radius) / beside, z = (centre.z + n.z * radius) / beside;
                there = Clamp((centre.y + n.y * radius - GroundTowards(t, x, z, beside)) / edge, 0.0f, 1.0f) * 0.7f + 0.3f; // not quite gone, or it hovers
            }
            const Vec3f binormal = axes::Cross(normal, tangent);
            *out++ = {{centre.x + n.x * radius, centre.y + n.y * radius, centre.z + n.z * radius},
                      {normal.x, normal.y, normal.z},
                      {static_cast<float>(c) / static_cast<float>(kColumns - 1u), texV, alpha * there, 0.0f},
                      {tangent.x, tangent.y, tangent.z},
                      {binormal.x, binormal.y, binormal.z}};
        }
        centre = next;
    }
}

namespace
{

void Grid(uint16_t* out, uint32_t rows, uint32_t columns, bool turned)
{
    for (uint32_t r = 0u; r + 1u < rows; ++r)
        for (uint32_t c = 0u; c + 1u < columns; ++c)
        {
            const uint16_t a = static_cast<uint16_t>(r * columns + c), b = static_cast<uint16_t>(a + 1u);
            const uint16_t d = static_cast<uint16_t>(a + columns), e = static_cast<uint16_t>(d + 1u);
            const uint16_t order[2][6] = {{a, d, b, b, d, e}, {a, b, d, b, e, d}};
            for (const uint16_t i : order[turned ? 1 : 0])
                *out++ = i;
        }
}

} // namespace

void BuildFunnelIndices(uint16_t out[kFunnelIndices]) { Grid(out, kRings, kColumns, true); }
void BuildDiscIndices(uint16_t out[kDiscIndices]) { Grid(out, kDiscSide, kDiscSide, false); }

void BuildDisc(float halfSize, float alpha, Vertex out[kDiscVertices])
{
    for (uint32_t r = 0u; r < kDiscSide; ++r)
        for (uint32_t c = 0u; c < kDiscSide; ++c)
        {
            const float u = static_cast<float>(c) / static_cast<float>(kDiscSide - 1u);
            const float v = static_cast<float>(r) / static_cast<float>(kDiscSide - 1u);
            *out++ = {{(2.0f * u - 1.0f) * halfSize, 0.0f, (2.0f * v - 1.0f) * halfSize},
                      {0.0f, -1.0f, 0.0f},
                      {1.0f - u, v, alpha, 0.0f},
                      {1.0f, 0.0f, 0.0f},
                      {0.0f, 0.0f, 1.0f}};
        }
}

DiscPlace DiscAt(const State& t, uint32_t disc)
{
    const Vec3f top = TopOffset(t);
    return {{t.foot.x + top.x, t.topY + kDiscHeight[disc], t.foot.z + top.z}, std::fmod(-t.time * kDiscTurn[disc], 2.0f * kPi)};
}

void BuildSmoke(const State& t, uint32_t quads, const Vec3f& eye, float edge, SmokeVertex* out)
{
    const float shown = Alpha(t), standsFor = static_cast<float>(kOriginalSmoke) / static_cast<float>(std::max(quads, 1u));
    const uint16_t dim = Half(0.05f);
    for (uint32_t i = 0u; i < quads; ++i)
    {
        const Smoke& s = t.smoke[i];
        const float old = 1.0f - s.age, old2 = old * old, old4 = old2 * old2, rise = old4 * old4;
        const float dense = Clamp((1.0f - rise) * old * s.bright * kSmokeAlpha, 0.0f, 1.0f);
        const float alpha = shown * (1.0f - std::pow(1.0f - dense, standsFor));
        const float y = 0.05f * kSmokeSize + rise * kSmokeRise, distance = (kSmokeSpread * s.age + 0.5f) * kFootRadius;
        const float size = (0.75f * s.age + 0.25f) * kSmokeSize;

        // As tornado.vhl: the quad faces the camera, turned by its roll, and is smaller the less its side of the ring does
        const float nx = -std::cos(s.angle), nz = std::sin(s.angle);
        const Vec3f sight = axes::NormalizeOr({t.foot.x + nx * distance - eye.x, t.foot.y + y - eye.y, t.foot.z + nz * distance - eye.z},
                                              {0.0f, 0.0f, 1.0f});
        const float facing = std::pow(Clamp(-(sight.x * nx + sight.z * nz), 0.0f, 1.0f), 0.7f);
        const float half = std::max(facing * size, 0.01f);
        const float rc = std::cos(s.roll), rs = std::sin(s.roll), ac = std::fabs(rc), as = std::fabs(rs);
        // In units of `half` above the middle: its corners, the ground, and where it is all there
        const float top = ac + as, mid = std::fabs(ac - as);
        float ground = -top, whole = -top;
        if (edge > 0.0f)
        {
            ground = (GroundTowards(t, nx, nz, distance) - y) / half;
            whole = ground + edge / half;
        }
        const float low = Clamp(ground, -top, top);
        float level[kSmokeLevels] = {-top, -mid, mid, top, ground, whole};
        for (float& l : level)
            l = Clamp(l, low, top);
        std::sort(level, level + kSmokeLevels);
        for (const float up : level)
        {
            float from = -2.0f, to = 2.0f;
            if (ac > 1e-3f)
            {
                from = std::max(from, (-rs * up) / rc - 1.0f / ac);
                to = std::min(to, (-rs * up) / rc + 1.0f / ac);
            }
            if (as > 1e-3f)
            {
                from = std::max(from, (rc * up) / rs - 1.0f / as);
                to = std::min(to, (rc * up) / rs + 1.0f / as);
            }
            if (from > to)
                from = to = 0.5f * (from + to);
            const float there = whole > ground ? Clamp((up - ground) / (whole - ground), 0.0f, 1.0f) : 1.0f;
            for (const float side : {from, to})
                *out++ = {{0.0f, y, 0.0f},
                          {-1.0f, 0.0f, 0.0f},
                          {Half(Clamp(0.5f + 0.5f * (side * rc + up * rs), 0.0f, 1.0f)),
                           Half(Clamp(0.5f + 0.5f * (up * rc - side * rs), 0.0f, 1.0f)), dim, Half(alpha * there)},
                          {0.0f, 1.0f, 0.0f},
                          {s.roll, distance, s.angle, size}};
        }
    }
}

void BuildSmokeIndices(uint16_t* out)
{
    for (uint32_t q = 0u; q < kMaxSmoke; ++q)
        for (uint32_t l = 0u; l + 1u < kSmokeLevels; ++l)
        {
            const uint32_t a = q * kSmokeVertices + 2u * l;
            for (const uint32_t i : {a, a + 2u, a + 1u, a + 1u, a + 2u, a + 3u})
                *out++ = static_cast<uint16_t>(i);
        }
}

const WreckageModel kWreckageModel[kWreckageModels] = {
    {"IT_DYN_PierreG", 1u, true},      {"IT_DYN_PierreM", 0u, false},     {"IT_DYN_PierreP", 0u, false},
    {"IT_DYN_PlaqueBoisG", 1u, true},  {"IT_DYN_PlaqueBoisM", 0u, true},  {"IT_DYN_PlaqueBoisP", 0u, false},
    {"IT_DYN_BarreBoisG", 1u, true},   {"IT_DYN_BarreBoisM", 0u, true},   {"IT_DYN_BarreBoisP", 0u, false},
    {"IT_Arbre01", 1u, true},          {"IT_Arbre02", 1u, true},          {"IT_Arbre03", 1u, true},
    {"IT_Arbre04", 1u, true},          {"IT_Arbre05", 1u, true},          {"IT_Arbre06", 1u, true},
    {"IT_DYN_VoitureThrow", 2u, true}, {"RemorqueCheval02", 3u, true}};

namespace
{

constexpr float kGravity = 9.81f;

float Length(const Vec3f& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }
Vec3f Sum(const Vec3f& a, const Vec3f& b, float times) { return {a.x + b.x * times, a.y + b.y * times, a.z + b.z * times}; }

uint32_t ChooseModel(const Woods& woods, uint32_t* seed)
{
    if (woods.near)
        return kFirstTree + static_cast<uint32_t>(Random01(seed) * 5.9f);
    static constexpr uint8_t kWooded[11] = {0u, 1u, 2u, 9u, 10u, 11u, 12u, 13u, 14u, 15u, 16u};
    static constexpr uint8_t kOpen[11] = {0u, 1u, 2u, 3u, 4u, 5u, 6u, 7u, 8u, 15u, 16u};
    const uint32_t i = static_cast<uint32_t>(Random01(seed) * 10.9f);
    return woods.density > 0.5f ? kWooded[i] : kOpen[i];
}

// True: a solid one
bool Throw(Wreckage* w, const State& t, const Watcher& player, uint32_t model, Flying* out)
{
    const Vec3f up = {0.0f, 1.0f, 0.0f}, away = Sum(player.at, t.foot, -1.0f);
    const float distance = Length(away);
    const uint32_t kind = kWreckageModel[model].kind;
    Flying& p = *out;
    p = Flying();
    p.flies = true;
    bool solid = kind != 0u;
    Vec3f dir = axes::NormalizeOr(away, {0.0f, 0.0f, 1.0f});
    if (kind == 1u)
    {
        const float flat = std::hypot(away.x, away.z);
        dir = axes::NormalizeOr({away.x, 0.1f * flat, away.z}, {0.0f, 0.0f, 1.0f});
        const Vec3f side = axes::NormalizeOr(axes::Cross(dir, up), {1.0f, 0.0f, 0.0f});
        p.at = Sum(Sum(t.foot, dir, 10.0f), side, 5.0f * (Random01(&w->seed) - 0.5f));
        p.velocity = {20.0f * dir.x, 20.0f * dir.y, 20.0f * dir.z};
        solid = distance < 250.0f;
    }
    else if (kind == 0u)
    {
        const Vec3f side = axes::Cross(dir, up);
        const float r1 = Random01(&w->seed), r2 = Random01(&w->seed), r3 = Random01(&w->seed);
        const Vec3f h = {dir.x * r1 + side.x * (r2 - 0.5f), dir.y * r1 + side.y * (r2 - 0.5f), dir.z * r1 + side.z * (r2 - 0.5f)};
        p.at = Sum(Sum(t.foot, axes::NormalizeOr(h, dir), 50.0f), up, 2.0f);
        p.velocity = {5.0f * h.x, 5.0f * (h.y + 4.0f * (0.25f + 0.75f * r3)), 5.0f * h.z};
        p.pulled = true;
    }
    else
    {
        const bool falls = kind == 2u;
        const Vec3f side = axes::NormalizeOr(axes::Cross(player.forward, up), {1.0f, 0.0f, 0.0f});
        p.at = Sum(Sum(player.at, player.velocity, 2.0f), player.forward, falls ? 150.0f : 50.0f);
        p.velocity = falls ? Vec3f{-75.0f * player.forward.x, -75.0f * player.forward.y, -75.0f * player.forward.z}
                           : Vec3f{-50.0f * side.x, -50.0f * side.y, -50.0f * side.z};
        if (!falls)
            p.at = Sum(p.at, side, 50.0f);
        p.at.y += falls ? 50.0f : 20.0f;
        p.velocity.y -= falls ? 50.0f : 15.0f;
        dir = axes::NormalizeOr({away.x, 0.25f * distance, away.z}, {0.0f, 0.0f, 1.0f});
    }
    const Vec3f across = axes::Cross(dir, up);
    p.spin = {3.0f * (across.x + dir.x), 3.0f * (across.y + dir.y), 3.0f * (across.z + dir.z)};
    const float yaw = 0.5f * std::atan2(p.velocity.x, p.velocity.z);
    p.turn[1] = std::sin(yaw);
    p.turn[3] = std::cos(yaw);
    ++w->thrown;
    return solid;
}

} // namespace

float WreckageLife(float life, bool large, float distance)
{
    if (large && distance < 100.0f)
        return 30.0f;
    return std::min(life, 5.0f * (2.0f - Clamp((distance - 100.0f) * 0.01f, 0.0f, 1.0f)));
}

int StepWreckage(Wreckage* w, const State& t, const Watcher& player, const Woods& woods, uint32_t most, uint32_t solid,
                 uint32_t models, Ground ground, void* user, float dt, Flying* thrown)
{
    if (t.seed == 0u || !(dt > 0.0f))
        return -1;
    int result = -1;
    const float x = player.at.x - t.foot.x, y = player.at.y - t.foot.y, z = player.at.z - t.foot.z;
    if (x * x + z * z < 1000.0f * 1000.0f && (w->wait -= dt) <= 0.0f)
    {
        w->wait = 1.0f + Random01(&w->seed);
        if (x * x + y * y + z * z < 500.0f * 500.0f && w->flying + solid < most)
        {
            const uint32_t model = ChooseModel(woods, &w->seed);
            if ((models >> model & 1u) != 0u && !w->pieces[model].flies)
            {
                Flying piece;
                if (Throw(w, t, player, model, &piece))
                {
                    *thrown = piece;
                    result = static_cast<int>(model);
                }
                else
                {
                    w->pieces[model] = piece;
                    ++w->flying;
                }
            }
        }
    }
    RetailStorm storm;
    storm.at[0] = t.foot.x;
    storm.at[1] = t.foot.y;
    storm.at[2] = t.foot.z;
    for (uint32_t i = 0u; i < kWreckageModels && w->flying != 0u; ++i)
    {
        Flying& p = w->pieces[i];
        if (!p.flies)
            continue;
        const float seconds = std::floor(p.age);
        p.age += dt;
        const float at[3] = {p.at.x, p.at.y, p.at.z};
        float push[3];
        if (p.pulled && RetailStormForce(storm, at, 0.0f, 1.0e6f, push)) // 0x00710F20: 100 m/s^2 whatever it weighs
            p.velocity = Sum(p.velocity, axes::NormalizeOr({push[0], push[1], push[2]}, {0.0f, 1.0f, 0.0f}), 100.0f * dt);
        p.velocity.y -= kGravity * dt;
        p.at = Sum(p.at, p.velocity, dt);
        const float turned = Length(p.spin) * dt;
        if (turned > 0.0f)
        {
            const float s = std::sin(0.5f * turned) * dt / turned, c = std::cos(0.5f * turned);
            const float ax = p.spin.x * s, ay = p.spin.y * s, az = p.spin.z * s;
            const float qx = p.turn[0], qy = p.turn[1], qz = p.turn[2], qw = p.turn[3];
            p.turn[0] = c * qx + ax * qw + ay * qz - az * qy;
            p.turn[1] = c * qy + ay * qw + az * qx - ax * qz;
            p.turn[2] = c * qz + az * qw + ax * qy - ay * qx;
            p.turn[3] = c * qw - ax * qx - ay * qy - az * qz;
            const float length = std::sqrt(p.turn[0] * p.turn[0] + p.turn[1] * p.turn[1] + p.turn[2] * p.turn[2] + p.turn[3] * p.turn[3]);
            for (float& q : p.turn)
                q /= length;
        }
        const float land = ground ? ground(p.at.x, p.at.z, user) : t.foot.y;
        if (p.at.y < land)
        {
            p.at.y = land;
            p.velocity = {0.8f * p.velocity.x, -0.3f * p.velocity.y, 0.8f * p.velocity.z};
            p.spin = {0.8f * p.spin.x, 0.8f * p.spin.y, 0.8f * p.spin.z};
        }
        const float px = player.at.x - p.at.x, py = player.at.y - p.at.y, pz = player.at.z - p.at.z;
        if (std::floor(p.age) != seconds)
            p.life = WreckageLife(p.life, kWreckageModel[i].large, std::sqrt(px * px + py * py + pz * pz));
        if (p.age > p.life)
        {
            p.flies = false;
            --w->flying;
        }
    }
    return result;
}

Mat4 WreckageMatrix(const Flying& piece)
{
    const float x = piece.turn[0], y = piece.turn[1], z = piece.turn[2], w = piece.turn[3];
    Mat4 m = Mat4();
    const float r[3][3] = {{1.0f - 2.0f * (y * y + z * z), 2.0f * (x * y + w * z), 2.0f * (x * z - w * y)},
                           {2.0f * (x * y - w * z), 1.0f - 2.0f * (x * x + z * z), 2.0f * (y * z + w * x)},
                           {2.0f * (x * z + w * y), 2.0f * (y * z - w * x), 1.0f - 2.0f * (x * x + y * y)}};
    for (int i = 0; i < 3; ++i)
        for (int k = 0; k < 4; ++k)
            m.m[4 * i + k] = k < 3 ? r[i][k] : 0.0f;
    m.m[12] = piece.at.x;
    m.m[13] = piece.at.y;
    m.m[14] = piece.at.z;
    m.m[15] = 1.0f;
    return m;
}

} // namespace fuelgx::tornado
