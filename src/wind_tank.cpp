#include "fuelgx/wind_tank.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/vehicle_effects.h"
#include "fuelgx/weather_wind.h"

namespace fuelgx
{
namespace
{

// Leaves: Param 5270 to 5276
constexpr float kLeafWave = 5.0f, kLeafFrequency = 3.0f, kLeafSize = 0.3f, kLeafFarScale = 0.6f;
constexpr float kLeafSpeedLo = 0.3f, kLeafSpeedHi = 2.0f;
// Debris: Param 5500 to 5506
constexpr float kDebrisWave = 40.0f, kDebrisFrequency = 10.0f, kDebrisSize = 0.5f, kDebrisFarScale = 2.0f;
constexpr float kDebrisSpeedLo = 10.0f, kDebrisSpeedHi = 20.0f;
constexpr float kWayShare = 0.3f; // 0x009DBFA4, of both speeds, in half boxes a second
// Dust: Param 5400 to 5419, by how far the wind is between kDustWind and full
constexpr float kDustWind = 10.0f;                      // 5404
constexpr float kDustSeconds = 2.0f;                    // 5400, 5401
constexpr float kDustSize = 12.0f;                      // 5402, 5403
constexpr float kDustPaceWeak = 2.0f, kDustPaceFull = 1.0f; // 5419, 5405: times the wind
constexpr float kDustFastest = 50.0f;                   // 5406
constexpr float kDustAhead = 10.0f;                     // 5407
constexpr float kDustAlphaWeak = 0.1f, kDustAlphaFull = 0.2f; // 5410, 5409
constexpr float kDustRollSpeed = 0.5f;                  // 5411
constexpr float kDustWaitWeak = 1.5f, kDustWaitFull = 0.8f;   // 5413, 5412
constexpr float kDustAside = 30.0f;                     // 5414
constexpr float kDustManyWeak = 6.0f, kDustManyFull = 12.0f;  // 5417, 5416
constexpr float kDustSpread = 0.4f;                     // 5418: how much smaller, thinner, fewer and later one may be
constexpr float kDustGoneAt = 1.25f; // from the eye; C_USER1.y of vh_billboard_soft
constexpr float kDustView = 1.3f;    // half the width of what is drawn, for each metre ahead: more than any camera shows
constexpr float kDustBehind[kWindDustRows] = {0.0f, 5.0f, 18.0f, kWindDustSoft};
constexpr float kDustGround[kWindDustRows] = {2.0f, 4.0f, 8.0f, 16.0f}; // metres between the heights asked for there

float Next(uint32_t* seed) // 0..1
{
    *seed ^= *seed << 13;
    *seed ^= *seed >> 17;
    *seed ^= *seed << 5;
    return static_cast<float>(*seed >> 8) * (1.0f / 16777216.0f);
}

uint16_t Half(float v) // 0 and what FLOAT16 holds as a normal number
{
    uint32_t bits;
    std::memcpy(&bits, &v, sizeof(bits));
    const uint32_t sign = (bits >> 16) & 0x8000u, magnitude = bits & 0x7FFFFFFFu;
    return static_cast<uint16_t>(magnitude < 0x38800000u ? sign : sign | ((magnitude - 0x38000000u + 0x1000u) >> 13));
}

float Length(const Vec3f& v) { return std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z); }

// From a wide lattice at fixed places: the next picture and the other puffs ask for the same heights, which are kept (retail_ground.h).
float GroundAt(WindGroundFn ground, void* user, float x, float z, float step)
{
    const float cx = std::floor(x / step), cz = std::floor(z / step), fx = x / step - cx, fz = z / step - cz;
    const float x0 = cx * step, z0 = cz * step, x1 = x0 + step, z1 = z0 + step;
    const float a = ground(x0, z0, user), b = ground(x1, z0, user), c = ground(x0, z1, user), d = ground(x1, z1, user);
    return (a + (b - a) * fx) * (1.0f - fz) + (c + (d - c) * fx) * fz;
}

void Go(Vec3f* way, const Vec3f& wind, float metres, float speed, float dt)
{
    const float f = speed * kWayShare * dt / metres;
    *way = {way->x + wind.x * f, way->y + wind.y * f, way->z + wind.z * f};
}

} // namespace

WindShares WindSharesAt(float mps)
{
    WindShares out;
    const float x = std::clamp(mps / wind::kFull, 0.0f, 1.0f);
    if (x < 0.3f)
        out.leaves = x / 0.3f;
    else if (x < 0.6f)
    {
        out.debris = (x - 0.3f) * (1.0f / 0.7f);
        out.leaves = 1.0f - out.debris;
    }
    else // it begins again at 0, as in the original
        out.debris = (x - 0.6f) * 2.5f;
    return out;
}

uint32_t WindLeafCount(float share, float metresAboveGround, uint32_t leaves)
{
    const float high = std::clamp(std::fabs(metresAboveGround) / (0.5f * kWindBoxHalf) - 1.0f, 0.0f, 1.0f);
    return static_cast<uint32_t>(std::clamp(share, 0.0f, 1.0f) * static_cast<float>(leaves) * (1.0f - high));
}

void StepWindTank(WindTank* tank, const Vec3f& wind, float vehicleSpeed, float dt)
{
    const float mps = Length(wind);
    if (!tank || !(mps > 0.001f) || !(dt > 0.0f))
        return;
    Go(&tank->leaves, wind, mps, std::clamp(vehicleSpeed, kLeafSpeedLo, kLeafSpeedHi), dt);
    Go(&tank->debris, wind, mps, std::clamp(vehicleSpeed, kDebrisSpeedLo, kDebrisSpeedHi), dt);
}

void StepWindDust(WindDust* dust, const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, uint32_t one, float dt)
{
    if (!dust || !(dt > 0.0f))
        return;
    for (uint32_t i = 0u; i < dust->count;)
    {
        WindDust::Puff& p = dust->puffs[i];
        p.age += dt;
        if (p.age > kDustSeconds)
        {
            p = dust->puffs[--dust->count];
            continue;
        }
        p.at = {p.at.x + p.velocity.x * dt, p.at.y + p.velocity.y * dt, p.at.z + p.velocity.z * dt};
        p.roll += kDustRollSpeed * dt;
        ++i;
    }
    const float mps = Length(wind);
    if (!(mps > kDustWind) || one == 0u)
        return;
    dust->wait -= dt;
    if (dust->wait > 0.0f)
        return;
    const auto between = [dust](float lo, float hi) { return lo + Next(&dust->random) * (hi - lo); };
    const float t = std::clamp((mps - kDustWind) / (wind::kFull - kDustWind), 0.0f, 1.0f);
    const auto at = [t](float weak, float full) { return weak + t * (full - weak); };
    const float wait = at(kDustWaitWeak, kDustWaitFull), alpha = at(kDustAlphaWeak, kDustAlphaFull);
    const float pace = std::min(at(kDustPaceWeak, kDustPaceFull), kDustFastest / mps), many = std::floor(at(kDustManyWeak, kDustManyFull));
    dust->wait = between(wait, (2.0f - kDustSpread) * wait);
    const Vec3f velocity = {wind.x * pace, wind.y * pace, wind.z * pace};
    // Half their life before the point ahead of the camera, spread across the wind
    const float back = 0.5f * kDustSeconds;
    const Vec3f middle = {eye.x + forward.x * kDustAhead - velocity.x * back, eye.y + forward.y * kDustAhead - velocity.y * back,
                          eye.z + forward.z * kDustAhead - velocity.z * back};
    const uint32_t now = (static_cast<uint32_t>(between((1.0f - kDustSpread) * many, many)) + one - 1u) / one;
    for (uint32_t i = 0u; i < now && dust->count < kMaxWindDust; ++i)
    {
        WindDust::Puff& p = dust->puffs[dust->count++];
        p = WindDust::Puff();
        const float aside = between(-kDustAside, kDustAside) / mps;
        p.at = {middle.x + wind.z * aside, middle.y, middle.z - wind.x * aside};
        p.velocity = velocity;
        p.size = between((1.0f - kDustSpread) * kDustSize, kDustSize);
        p.roll = between(-3.14159265f, 3.14159265f);
        p.alpha = between((1.0f - kDustSpread) * alpha, alpha);
    }
}

void FillWindPieces(SpecialEffectsVertex* out, uint32_t pieces, uint32_t seed)
{
    constexpr uint16_t kCorner[2] = {0xBC00u, 0x3C00u}; // -1, 1
    for (uint32_t i = 0u; i < pieces; ++i)
    {
        float place[4];
        for (float& p : place)
            p = 2.0f * Next(&seed) - 1.0f;
        const float u = 0.25f * std::floor(3.99f * Next(&seed));
        for (uint32_t c = 0u; c < 4u; ++c, ++out)
        {
            std::memcpy(out->positionRotation, place, sizeof(place));
            out->uvscale[0] = Half(u + ((c >> 1) != 0u ? 0.25f : 0.0f));
            out->uvscale[1] = Half((c & 1u) != 0u ? 0.0f : 1.0f);
            out->uvscale[2] = kCorner[c >> 1];
            out->uvscale[3] = kCorner[c & 1u];
            for (uint16_t& channel : out->rgba)
                channel = 0x3C00u;
        }
    }
}

uint32_t FillWindDust(const WindDust& dust, const Vec3f& eye, const Vec3f& forward, uint32_t one, WindGroundFn ground, void* user,
                      SpecialEffectsVertex* out, uint32_t maxQuads)
{
    // The view: `side` is level, `up` upright to it and to `forward`. `rise` and `level` are the sine and cosine of its pitch.
    const float level = std::sqrt(forward.x * forward.x + forward.z * forward.z), rise = forward.y;
    if (!ground || !out || level < 0.2f) // straight up or down there is no ground line
        return 0u;
    const Vec3f ahead = {forward.x / level, 0.0f, forward.z / level}, side = {ahead.z, 0.0f, -ahead.x};
    const Vec3f up = {-ahead.x * rise, level, -ahead.z * rise};
    const float below = eye.y - GroundAt(ground, user, eye.x, eye.z, kDustGround[0]);
    uint32_t quads = 0u;
    for (uint32_t i = 0u; i < dust.count; ++i)
    {
        const WindDust::Puff& p = dust.puffs[i];
        const float thin = p.alpha * std::max(std::sin(3.14159265f * p.age / kDustSeconds), 0.0f); // 0x005E2A80
        const float alpha = one > 1u ? 1.0f - std::pow(1.0f - thin, static_cast<float>(one)) : thin;
        const Vec3f to = {p.at.x - eye.x, p.at.y - eye.y, p.at.z - eye.z};
        const float depth = to.x * forward.x + to.y * forward.y + to.z * forward.z; // the puff stands upright to the view
        if (!(alpha > 0.01f) || depth < 0.3f || Length(to) <= kDustGoneAt)
            continue;

        // Its outline from the middle, turned by its roll: the square without its corners, where the picture is empty
        const float across = to.x * side.x + to.z * side.z, high = to.x * up.x + to.y * up.y + to.z * up.z;
        const float sine = std::sin(p.roll), cosine = std::cos(p.roll);
        float ox[8], oy[8], left = 1e9f, right = -1e9f;
        for (uint32_t k = 0u; k < 8u; ++k)
        {
            static constexpr float kX[8] = {-1.0f, -1.0f, -0.5f, 0.5f, 1.0f, 1.0f, 0.5f, -0.5f};
            const float x = kX[k] * p.size, y = kX[(k + 6u) & 7u] * p.size;
            ox[k] = across + x * cosine - y * sine;
            oy[k] = high + x * sine + y * cosine;
            left = std::min(left, ox[k]);
            right = std::max(right, ox[k]);
        }
        left = std::max(left, -kDustView * depth);
        right = std::min(right, kDustView * depth);
        if (!(left < right))
            continue;

        struct Row
        {
            float y, fade;
        };
        Row row[2][kWindDustRows + 1u];
        float at[2] = {};
        for (uint32_t c = 0u; c <= kWindDustColumns; ++c)
        {
            const uint32_t now = c & 1u;
            const float x = left + (right - left) * static_cast<float>(c) / static_cast<float>(kWindDustColumns);
            at[now] = x;
            float low = 1e9f, top = -1e9f;
            for (uint32_t k = 0u; k < 8u; ++k)
            {
                const uint32_t n = (k + 1u) & 7u;
                const float a = ox[k], b = ox[n], slack = 1e-3f;
                if (x < std::min(a, b) - slack || x > std::max(a, b) + slack)
                    continue;
                const float t = std::fabs(b - a) > slack ? std::clamp((x - a) / (b - a), 0.0f, 1.0f) : 0.0f;
                const float y0 = oy[k] + t * (oy[n] - oy[k]), y1 = std::fabs(b - a) > slack ? y0 : oy[n];
                low = std::min({low, y0, y1});
                top = std::max({top, y0, y1});
            }
            // Where the eye sees ground through the puff that lies kDustBehind metres behind it, from the line in which the two meet on
            Row edge[kWindDustRows];
            for (uint32_t k = 0u; k < kWindDustRows; ++k)
            {
                const float z = depth + kDustBehind[k], on = std::max((z + below * rise) / level, 0.0f), beside = x * z / depth;
                const float h = GroundAt(ground, user, eye.x + ahead.x * on + side.x * beside, eye.z + ahead.z * on + side.z * beside, kDustGround[k]) - eye.y;
                const float seen = std::max(on * level + h * rise, 0.1f);
                edge[k] = {(h * level - on * rise) * depth / seen, std::clamp((seen - depth) / kWindDustSoft, 0.0f, 1.0f)};
                if (k == 0u)
                    edge[k].fade = 0.0f;
                else
                    edge[k] = {std::max(edge[k].y, edge[k - 1u].y), std::max(edge[k].fade, edge[k - 1u].fade)};
            }
            edge[kWindDustRows - 1u].fade = 1.0f;
            for (uint32_t k = 0u; k <= kWindDustRows; ++k)
            {
                Row& r = row[now][k];
                r.y = std::max(std::min(k < kWindDustRows ? std::max(edge[k].y, low) : top, top), std::min(edge[0].y, top));
                r.fade = r.y <= edge[0].y ? 0.0f : 1.0f;
                for (uint32_t n = 1u; n < kWindDustRows; ++n)
                    if (r.y > edge[n - 1u].y && r.y <= edge[n].y)
                        r.fade = edge[n - 1u].fade + (edge[n].fade - edge[n - 1u].fade) * (r.y - edge[n - 1u].y) / (edge[n].y - edge[n - 1u].y);
            }
            if (c == 0u)
                continue;
            const uint32_t before = now ^ 1u;
            for (uint32_t k = 0u; k < kWindDustRows; ++k)
            {
                const Row* const corner[4] = {&row[before][k], &row[before][k + 1u], &row[now][k], &row[now][k + 1u]};
                const float most = std::max({corner[0]->fade, corner[1]->fade, corner[2]->fade, corner[3]->fade});
                if (most * alpha < 1.0f / 255.0f || (corner[1]->y - corner[0]->y < 0.01f && corner[3]->y - corner[2]->y < 0.01f))
                    continue;
                if (quads == maxQuads)
                    return quads;
                ++quads;
                for (uint32_t n = 0u; n < 4u; ++n, ++out)
                {
                    const float sx = at[n < 2u ? before : now], sy = corner[n]->y;
                    // The places are those of the corners themselves, so the program has nothing to turn or to widen
                    const float place[4] = {eye.x + forward.x * depth + side.x * sx + up.x * sy, eye.y + forward.y * depth + up.y * sy,
                                            eye.z + forward.z * depth + side.z * sx + up.z * sy, 0.0f};
                    std::memcpy(out->positionRotation, place, sizeof(place));
                    // Picture 0x2F of FX_ATLAS_0
                    const float dx = (sx - across) / p.size, dy = (sy - high) / p.size;
                    out->uvscale[0] = Half(0.625f + 0.125f * std::clamp(dx * cosine + dy * sine, -1.0f, 1.0f));
                    out->uvscale[1] = Half(0.875f - 0.125f * std::clamp(dy * cosine - dx * sine, -1.0f, 1.0f));
                    out->uvscale[2] = out->uvscale[3] = 0u;
                    out->rgba[0] = out->rgba[1] = out->rgba[2] = 0x3C00u;
                    out->rgba[3] = Half(alpha * corner[n]->fade);
                }
            }
        }
    }
    return quads;
}

void WindLeafConstants(const WindTank& tank, const Vec3f& eye, const Vec3f& forward, float out[kWindConstantVectors][4])
{
    const float c[kWindConstantVectors][4] = {
        {eye.x + kWindBoxHalf * forward.x, eye.y + kWindBoxHalf * forward.y, eye.z + kWindBoxHalf * forward.z, 0.0f},
        {tank.leaves.x, tank.leaves.y, tank.leaves.z, kWindBoxHalf},
        {kLeafSize, kLeafFrequency, kLeafWave, kLeafFarScale},
    };
    std::memcpy(out, c, sizeof(c));
}

void WindDebrisConstants(const WindTank& tank, const Vec3f& eye, const Vec3f& forward, float out[kWindConstantVectors][4])
{
    const float c[kWindConstantVectors][4] = {
        {eye.x + kWindBoxHalf * forward.x, eye.y + kWindBoxHalf * forward.y, eye.z + kWindBoxHalf * forward.z, 1.0f},
        {tank.debris.x, tank.debris.y, tank.debris.z, kWindBoxHalf},
        {kDebrisSize, kDebrisFrequency, kDebrisWave, kDebrisFarScale},
    };
    std::memcpy(out, c, sizeof(c));
}

} // namespace fuelgx
