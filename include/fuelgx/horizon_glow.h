// The geometry of the horizon glow of directbb=1 (docs/LIGHTING.md, "Horizon glow"): where the horizon lies on the screen, the
// band around it, and when the picture before has nothing to do with this one. Portable; tests/horizon_glow_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>

namespace fuelgx
{
namespace glow
{

// Signed distance from the middle of the band over its half height, at (u, v) of the screen: a u + b v + c, plus below.
struct Band
{
    float a = 0.0f, b = 0.0f, c = 0.0f;
};

// `view`, `proj`: row-major 4 x 4 matrices of row vectors. `forward`: where the camera looks, y up. `halfHeight`, `drop`
// (middle of the band below the horizon): pixels of a width x height screen. `slope`: height of the skyline over its distance, 0
// level with the eye. False: no horizon in sight.
inline bool HorizonBand(const float* view, const float* proj, float fx, float fz, float width, float height, float halfHeight,
                        float drop, Band* out, float slope = 0.0f)
{
    const float flat = std::sqrt(fx * fx + fz * fz);
    if (!(flat > 0.2f) || !(halfHeight > 0.0f))
        return false;
    fx /= flat;
    fz /= flat;
    float px[2], py[2];
    for (int i = 0; i < 2; ++i)
    {
        // Two points at infinity on the skyline, left and right of where the camera looks.
        const float side = i == 0 ? -0.5f : 0.5f;
        const float dx = fx + side * fz, dz = fz - side * fx;
        const float x = dx * view[0] + slope * view[4] + dz * view[8], y = dx * view[1] + slope * view[5] + dz * view[9],
                    z = dx * view[2] + slope * view[6] + dz * view[10];
        const float w = x * proj[3] + y * proj[7] + z * proj[11];
        if (!(w > 0.05f))
            return false;
        px[i] = width * (0.5f + 0.5f * (x * proj[0] + y * proj[4] + z * proj[8]) / w);
        py[i] = height * (0.5f - 0.5f * (x * proj[1] + y * proj[5] + z * proj[9]) / w);
    }
    float nx = py[0] - py[1], ny = px[1] - px[0];
    const float length = std::sqrt(nx * nx + ny * ny);
    if (!(length > 1.0f))
        return false;
    nx /= length;
    ny /= length;
    if (ny < 0.0f) // towards the ground of an upright picture
    {
        nx = -nx;
        ny = -ny;
    }
    out->a = nx * width / halfHeight;
    out->b = ny * height / halfHeight;
    out->c = -(nx * px[0] + ny * py[0] + drop) / halfHeight;
    return true;
}

// How much of the glow a pixel `below` pixels under the horizon (negative: above it) gets: full in the inner half of the reach
// `up` above and `spill` below, nothing from those on. The shader computes the same.
inline float SpillWeight(float below, float up, float spill)
{
    return std::min(std::max(2.0f - 2.0f * std::max(below / spill, -below / up), 0.0f), 1.0f);
}

// The brightest channel of the spill on the ground, from that of the glow: unchanged to half of `most`, then ever closer to
// `most` without reaching it. The shader computes the same.
inline float SpillLimit(float brightest, float most)
{
    return brightest < 0.5f * most ? brightest : most - 0.25f * most * most / brightest;
}

// Where a direction lies on the screen, (0..1, may lie outside). False: behind the camera or far off to the side.
inline bool OnScreen(const float* view, const float* proj, const float* d, float* u, float* v)
{
    const float x = d[0] * view[0] + d[1] * view[4] + d[2] * view[8], y = d[0] * view[1] + d[1] * view[5] + d[2] * view[9],
                z = d[0] * view[2] + d[1] * view[6] + d[2] * view[10];
    const float w = x * proj[3] + y * proj[7] + z * proj[11];
    if (!(w > 0.3f))
        return false;
    *u = 0.5f + 0.5f * (x * proj[0] + y * proj[4] + z * proj[8]) / w;
    *v = 0.5f - 0.5f * (x * proj[1] + y * proj[5] + z * proj[9]) / w;
    return true;
}

// 1 with the sun low (y of the direction to it up to 0.25), 0 from 0.45 on: by day the thick air stays away.
inline float LowSun(float sunY)
{
    return std::min(std::max((0.45f - sunY) * 5.0f, 0.0f), 1.0f);
}

// How much of a low sun's height the ground before it takes: 0 over a plain, 1 with the sun on the edge of a hill, more behind it.
// `height(x, z, &y)`: false where there is no ground. 24 places up to about 3 km away.
template <typename Height>
inline float SunBehindGround(const float* eye, const float* sun, const Height& height)
{
    const float flat = std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]);
    if (!(flat > 0.01f))
        return 0.0f;
    float steepest = 0.0f, distance = 15.0f;
    for (int i = 0; i < 24; ++i, distance *= 1.26f)
    {
        float y = 0.0f;
        if (height(eye[0] + sun[0] / flat * distance, eye[2] + sun[2] / flat * distance, &y))
            steepest = std::max(steepest, (y - eye[1]) / distance);
    }
    return steepest / std::max(sun[1] / flat, 0.03f); // a setting sun has the plain's small waves before it
}

// SunBehindGround a few places a picture, for ground that costs more than the map: all 24 only at first and after a jump of the camera.
// What it knows of the other places is older by up to 24 / `places` pictures.
struct GroundBeforeSun
{
    static constexpr int kPlaces = 24;
    float steep[kPlaces] = {}, eye[3] = {};
    int next = 0;
    bool have = false;

    template <typename Height>
    float Share(const float* from, const float* sun, int places, const Height& height)
    {
        const float flat = std::sqrt(sun[0] * sun[0] + sun[2] * sun[2]);
        if (!(flat > 0.01f))
            return 0.0f;
        const float dx = from[0] - eye[0], dy = from[1] - eye[1], dz = from[2] - eye[2];
        if (!have || dx * dx + dy * dy + dz * dz > 15.0f * 15.0f)
            places = kPlaces;
        for (int i = 0; i < 3; ++i)
            eye[i] = from[i];
        have = true;
        for (int i = 0; i < std::min(places, kPlaces); ++i, next = (next + 1) % kPlaces)
        {
            const float distance = 15.0f * std::pow(1.26f, static_cast<float>(next));
            float y = 0.0f;
            steep[next] = height(from[0] + sun[0] / flat * distance, from[2] + sun[2] / flat * distance, &y) ? (y - from[1]) / distance : 0.0f;
        }
        float steepest = 0.0f;
        for (const float s : steep)
            steepest = std::max(steepest, s);
        return steepest / std::max(sun[1] / flat, 0.03f);
    }
};

// Height of the skyline over its distance in the direction (fx, fz), where it lies lower than the eye: from a hilltop the sky begins
// below the level horizon. 0 where ground stands higher; at most .3 down. `height` as above.
template <typename Height>
inline float Skyline(const float* eye, float fx, float fz, const Height& height)
{
    const float flat = std::sqrt(fx * fx + fz * fz);
    if (!(flat > 0.01f))
        return 0.0f;
    float steepest = -0.3f, distance = 15.0f;
    bool ground = false;
    for (int i = 0; i < 24; ++i, distance *= 1.26f)
    {
        float y = 0.0f;
        if (!height(eye[0] + fx / flat * distance, eye[2] + fz / flat * distance, &y))
            continue;
        ground = true;
        steepest = std::max(steepest, (y - eye[1]) / distance);
    }
    return ground ? std::min(steepest, 0.0f) : 0.0f;
}

// The bloom that the original takes from a channel of light `t` = colour x exposure (ph_hdrbloominit with the gBloom of 0x005B89E0:
// 4 x 3.0 x .3, threshold 5, scale .2): none up to 1.39, which is 231 of 255 on the screen, all from 2.78 on.
inline float OriginalBloom(float t)
{
    return std::min(std::max((3.6f * t - 5.0f) * 0.2f, 0.0f), 1.0f);
}

// How much of the full glow such a bloom is worth, by its brightness: the golden sky of CR1 is all of it.
inline float BloomShare(float r, float g, float b)
{
    return std::min((0.3f * r + 0.59f * g + 0.11f * b) / 0.5f, 1.0f);
}

// The original's bloom by day is a lobe round the sun: it falls off with (1 - (d / radius)^2)^2, d in heights of the screen from the place of
// the sun, as the bright pass of the glow has it. `gain`: what makes the original's bloom out of that pass, for each channel; `share`:
// BloomShare of the brightest place in view.
struct SunLobe
{
    float gain[3] = {}, radius = 1.0f, share = 0.0f;
    float sky = 1.0f; // what the open sky keeps of the glow laid over the picture, see SkyRoom
};

// The tone curve of the original (ph_tonemapping) for light x exposure, bloom included.
inline float OriginalCurve(float x)
{
    const float x2 = x * x, v = (x + x2) * (1.0f + x2);
    return v / (1.0f + v);
}

// The original adds the bloom to the light, then come its curve and the vignette: a white sky stays as it is, and in the dark corners
// too. The glow is screened over the finished picture, which has room for it there. `light`: colour x exposure of the sky;
// `shown`: the same as the picture has it before the vignette; `bloom`: OriginalBloom, of which the star passes make 1.4; `leaves`: what the
// vignette leaves. Adds to `wanted` what is missing to the original's picture and to `laid` what the glow would add.
inline void SkyRoom(const float* light, const float* shown, const float* bloom, float leaves, float* wanted, float* laid)
{
    for (int i = 0; i < 3; ++i)
    {
        const float more = 1.4f * bloom[i];
        *wanted += leaves * (OriginalCurve(light[i] + more) - shown[i]);
        *laid += std::min(more, 1.0f) * leaves * (1.0f - leaves * shown[i]);
    }
}

// The direction (not normalized) that lies at (u, v) of the screen; the reverse of OnScreen.
inline void Direction(const float* view, const float* proj, float u, float v, float* d)
{
    const float x = (2.0f * u - 1.0f) / proj[0], y = (1.0f - 2.0f * v) / proj[5], z = 1.0f / proj[11];
    for (int i = 0; i < 3; ++i)
        d[i] = x * view[4 * i] + y * view[4 * i + 1] + z * view[4 * i + 2];
}

// What the bright pass (kHdrGlowBright) makes of a pixel in its lobe: the eighth power of each channel, for warm light, from `level` on.
inline void LobeSource(const float* shown, float level, float* out)
{
    constexpr float kWarm[3] = {1.0f, 0.7f, 0.35f};
    const float lum = 0.3f * shown[0] + 0.59f * shown[1] + 0.11f * shown[2];
    const float gate = std::min(std::max((lum - level) / (1.0f - level), 0.0f), 1.0f);
    for (int i = 0; i < 3; ++i)
    {
        const float two = shown[i] * shown[i], four = two * two;
        out[i] = four * four * kWarm[i] * gate;
    }
}

// How much of a source of the glow such a sky is, 0 to 1, by the bright pass: `shown`: its colour in the picture, `level`: from where it glows.
inline float SkySource(const float* shown, float level)
{
    const float lum = 0.3f * shown[0] + 0.59f * shown[1] + 0.11f * shown[2];
    return std::min(std::max((lum - level) / (1.0f - level), 0.0f), 1.0f) * std::min(std::max(shown[0], std::max(shown[1], shown[2])), 1.0f);
}

// Whether the glow can be seen at all, or its passes would lay nothing over the picture (tunable hglowleast): away from the sun by day its strength
// is about a tenth and the sky mostly too dark for a source. Goes by the strength and the brightest sky in view, not by where the sun is.
struct Worth
{
    static constexpr float kThings = 0.2f; // with more strength bright things before the sky would show too: always worth it
    static constexpr float kAgain = 1.5f;  // it comes back a little later than it goes, or it would come and go at the limit
    static constexpr uint32_t kLook = 5u;  // pictures until the whole sky in view was looked at (SkySources)
    uint32_t looked = 0u;
    bool away = false;

    // Another place or view: drawn until the sky was looked at.
    void Restart() { *this = Worth(); }
    // `least`: levels of 255 that it has to add somewhere at most; 0: always worth it.
    bool Step(float strength, float source, float least)
    {
        looked = std::min(looked + 1u, kLook);
        away = least > 0.0f && looked >= kLook && strength < kThings && 255.0f * strength * source < least * (away ? kAgain : 1.0f);
        return !away;
    }
};

// The brightest source in the sky before the camera, a column of it at a time.
class SkySources
{
public:
    static constexpr uint32_t kColumns = Worth::kLook;
    uint32_t column() const { return m_next; }
    static float Turn(uint32_t column) { return 0.45f * (static_cast<float>(column) - 2.0f); } // sideways per metre ahead
    float Take(float source)
    {
        m_most[m_next] = source;
        m_next = (m_next + 1u) % kColumns;
        return *std::max_element(m_most, m_most + kColumns);
    }

private:
    float m_most[kColumns] = {1.0f, 1.0f, 1.0f, 1.0f, 1.0f};
    uint32_t m_next = 0u;
};

// Without hglowskymark the bright pass takes the whole glow out of the picture before, for the things in it have the whole; the open sky got
// only `share` of it (SkyRoom) and comes out darker than it is, so a strong glow is followed by a weak one: with a bright sky at the edge of
// the picture (CR57) it jumped to and fro by 88 of 255. This is what the pass finds there; with a share of 1 the sky itself. `most`: the glow's limit.
// Half: trees and the HUD hide a part of the source, so a third to a half of the bloom arrives (measured at the first camp and at CR13).
inline void LessGlow(const float* shown, const float* bloom, float most, float share, float leaves, float* out)
{
    for (int i = 0; i < 3; ++i)
    {
        const float g = 0.5f * std::min(1.4f * bloom[i], most);
        out[i] = std::max(shown[i] + share * g * (1.0f - leaves * shown[i]) - g, 0.0f) / (1.0f - leaves * g);
    }
}

// `sky(direction, u, v, bloom, source, wanted, laid)`: OriginalBloom of the sky there, LobeSource of it as the picture shows it before the
// vignette, and SkyRoom. Looks at 5 x 3 places
// of the screen above the horizon, takes the radius that fits the bloom best and the gains that give as much of it over all places.
// False: the sun is not before the camera, or no sky is in view.
template <typename Sky>
inline bool FitSunLobe(const float* view, const float* proj, const float* sun, const Sky& sky, SunLobe* out)
{
    float sunU = 0.0f, sunV = 0.0f, far[15], light[15], source[15][3], sum[3] = {};
    if (!OnScreen(view, proj, sun, &sunU, &sunV))
        return false;
    int count = 0;
    float most = 0.0f, wanted = 0.0f, laid = 0.0f;
    for (const float v : {0.04f, 0.16f, 0.28f})
        for (const float u : {0.1f, 0.3f, 0.5f, 0.7f, 0.9f})
        {
            float d[3], bloom[3];
            Direction(view, proj, u, v, d);
            if (!(d[1] > 0.02f * std::sqrt(d[0] * d[0] + d[2] * d[2])))
                continue;
            sky(d, u, v, bloom, source[count], &wanted, &laid);
            const float x = (u - sunU) * 1.765f, y = v - sunV;
            far[count] = x * x + y * y;
            light[count] = 0.3f * bloom[0] + 0.59f * bloom[1] + 0.11f * bloom[2];
            most = std::max(most, light[count]);
            for (int i = 0; i < 3; ++i)
                sum[i] += bloom[i];
            ++count;
        }
    if (count == 0)
        return false;
    out->share = std::min(most / 0.5f, 1.0f);
    out->sky = laid > 0.0f ? std::min(std::max(wanted / laid, 0.0f), 1.0f) : 1.0f;
    if (!(most > 0.0f))
        return true;
    const auto near = [&](int place, float radius) {
        const float n = std::max(1.0f - far[place] / (radius * radius), 0.0f);
        return n * n;
    };
    float best = 1.0e30f;
    for (float radius = 0.4f; radius < 3.0f; radius *= 1.15f)
    {
        float error = 0.0f;
        for (int i = 0; i < count; ++i)
        {
            const float e = near(i, radius) - light[i] / most;
            error += e * e;
        }
        if (error < best)
        {
            best = error;
            out->radius = radius;
        }
    }
    for (int c = 0; c < 3; ++c)
    {
        float have = 0.0f;
        for (int i = 0; i < count; ++i)
            have += near(i, out->radius) * source[i][c];
        out->gain[c] = have > 0.05f ? std::min(sum[c] / have, 6.0f) : 0.0f;
    }
    return true;
}

// The gains of FitSunLobe fit the sky of the original's formulas, which is yellow near the sun. The sky in the picture has clouds and haze, whiter
// and greener than that, and the eighth power makes a green light of it. So what a white source gives (kWarm of LobeSource x gain) gets at
// most `most` x as much green as red, as bright as before. `bloom`: the original's own bloom ahead; one that is itself nearly as green as
// red (CR13 at 10:41) lifts the limit.
inline void NoGreener(const float* bloom, float most, float* gain)
{
    const float red = gain[0], green = 0.7f * gain[1], blue = 0.35f * gain[2];
    if (!(red > 0.0f) || !(bloom[0] > 0.0f))
        return;
    const float lifted = std::min(std::max((bloom[1] / bloom[0] - 0.9f) / 0.1f, 0.0f), 1.0f);
    const float less = std::min(most * red / std::max(green, 0.001f), 1.0f), keep = less + (1.0f - less) * lifted;
    const float before = 0.3f * red + 0.59f * green + 0.11f * blue, after = 0.3f * red + 0.59f * green * keep + 0.11f * blue;
    gain[1] *= keep;
    for (int i = 0; i < 3; ++i)
        gain[i] *= before / after;
}

// How much of hglowthings holds: all with the sun in open sky, none with it at the edge of a hill.
inline float OpenSun(float behindGround)
{
    const float t = std::min(std::max((0.8f - behindGround) / 0.4f, 0.0f), 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

// The part of the screen's height that holds the band. False: none of it is on the screen.
inline bool BandRows(const Band& band, float* v0, float* v1)
{
    float low = 0.0f, high = 1.0f;
    if (std::fabs(band.b) > 0.01f)
    {
        low = 1.0f;
        high = 0.0f;
        for (const float u : {0.0f, 1.0f})
            for (const float s : {-1.0f, 1.0f})
            {
                const float v = (s - band.c - band.a * u) / band.b;
                low = std::min(low, v);
                high = std::max(high, v);
            }
    }
    *v0 = std::max(low, 0.0f);
    *v1 = std::min(high, 1.0f);
    return *v0 < *v1;
}

// A jump of the camera: the picture before is of another place or looks elsewhere. `eye`, `forward`: 3 floats, unit forward.
inline bool Cut(const float* eyeBefore, const float* eye, const float* forwardBefore, const float* forward)
{
    float moved = 0.0f, turn = 0.0f;
    for (int i = 0; i < 3; ++i)
    {
        moved += (eye[i] - eyeBefore[i]) * (eye[i] - eyeBefore[i]);
        turn += forward[i] * forwardBefore[i];
    }
    return moved > 15.0f * 15.0f || turn < 0.9f;
}

// Which cells of the screen (30 x 30 pixels) the shapes of the HUD cover. A cell counts from an eighth of its area on, all its
// shapes together: the compass has a thin line in every cell of the top rows, and with those the whole sky of a race was no source.
constexpr uint32_t kCoverColumns = 32u, kCoverRows = 18u;
struct Cover
{
    float area[kCoverRows][kCoverColumns] = {}; // shares of the cells
    void Clear() { *this = Cover(); }
    // Corners in cells, x0 < x1 and y0 < y1
    void Add(float x0, float y0, float x1, float y1)
    {
        x0 = std::max(x0, 0.0f);
        y0 = std::max(y0, 0.0f);
        x1 = std::min(x1, static_cast<float>(kCoverColumns));
        y1 = std::min(y1, static_cast<float>(kCoverRows));
        for (uint32_t row = static_cast<uint32_t>(y0); static_cast<float>(row) < y1; ++row)
            for (uint32_t column = static_cast<uint32_t>(x0); static_cast<float>(column) < x1; ++column)
                area[row][column] += std::max(std::min(x1, column + 1.0f) - std::max(x0, column + 0.0f), 0.0f) *
                                     std::max(std::min(y1, row + 1.0f) - std::max(y0, row + 0.0f), 0.0f);
    }
    uint32_t Row(uint32_t row) const
    {
        uint32_t bits = 0u;
        for (uint32_t column = 0u; column < kCoverColumns; ++column)
            bits |= area[row][column] > 0.125f ? 1u << column : 0u;
        return bits;
    }
};

// How much of the strength the hour of the day keeps: none with the sun below the horizon. `sunY`: y of the direction to it.
inline float Daylight(float sunY)
{
    return std::min(std::max(8.0f * sunY, 0.0f), 1.0f);
}

// With the sun high the glow is hardly to be seen: none from `high` on (y of the direction to the sun), faded out over the
// .07 before. `high` 0: no such limit.
inline float BelowHigh(float sunY, float high)
{
    return high > 0.0f ? std::min(std::max((high - sunY) / 0.07f, 0.0f), 1.0f) : 1.0f;
}

// The safety net (hglowauto): the glow leaves when the program cannot hold 30 pictures a second and nothing else can give,
// and comes back when hardly a picture is late any more. `Step` once per picture; it returns how much of the strength is left.
struct Relief
{
    static constexpr float kLateMs = 35.0f;    // a picture that took longer than two blanks, where the display does not tell
    static constexpr float kBusyMs = 32.0f;    // a late one counts only if the GPU or the CPU needed this much: else a hitch
    static constexpr float kGapMs = 400.0f;    // longer is a load or a menu: the net starts over
    static constexpr float kSettleMs = 5000.0f; // after a start, the stutter of loading does not count
    static constexpr float kLateShare = 0.1f;  // of the pictures of the last three seconds or so: the glow leaves
    static constexpr float kBackShare = 0.02f; // of the pictures of the time below: the glow comes back when no more are late
    static constexpr float kHoldMs = 6000.0f, kHoldMostMs = 48000.0f; // that time ...
    static constexpr float kAgainMs = 30000.0f; // ... twice as long after it had to leave again within this time
    static constexpr float kOutMs = 1000.0f, kInMs = 2000.0f; // the fades
    float share = 0.0f, calm = 0.0f, late = 0.0f, settle = 0.0f;
    float loads[4] = {}; // of the last pictures: the display tells of a late one up to three pictures after it was drawn
    uint32_t at = 0u;
    float hold = kHoldMs, sinceBack = kHoldMostMs, fade = 1.0f;
    bool out = false;

    // A race starts, the camera is elsewhere, a load ended: the glow is in and the first seconds are not judged.
    void Restart()
    {
        *this = Relief();
        settle = kSettleMs;
    }

    // `interval`: since the picture before; `load`: what the busier of GPU and CPU needed for it, 0 if not known; `helpless`: a smaller picture cannot help (smallest already, sizes fixed, or
    // the GPU is on time and the CPU is not).
    // `shownLate`: whether a picture came to the display late since the last step, as the display itself counts it; -1: not known. The time
    // between two pictures cannot tell: it swings by 5 ms and more on the console while every picture is shown on time.
    // `drawn`: false for a picture without the passes of the glow (Worth): a late one is not its fault, and it leaving would not help.
    float Step(float interval, float load, bool helpless, int shownLate = -1, bool drawn = true)
    {
        if (interval <= 0.0f)
            return fade;
        if (interval > kGapMs)
            Restart();
        if (settle > 0.0f)
        {
            settle -= std::min(interval, kGapMs);
            return fade;
        }
        sinceBack = std::min(sinceBack + interval, kHoldMostMs);
        loads[at++ % 4u] = load;
        if (shownLate >= 0)
            load = std::max(std::max(loads[0], loads[1]), std::max(loads[2], loads[3]));
        const bool tooLate = (shownLate >= 0 ? shownLate > 0 : interval > kLateMs) && (load <= 0.0f || load >= kBusyMs);
        if (!out)
        {
            if (drawn)
                share += ((tooLate ? 1.0f : 0.0f) - share) * std::min(interval / 3000.0f, 1.0f);
            if (drawn && share > kLateShare && helpless)
            {
                out = true;
                hold = sinceBack < kAgainMs ? std::min(2.0f * hold, kHoldMostMs) : kHoldMs;
                calm = late = 0.0f;
            }
        }
        else
        {
            calm += interval;
            late += tooLate ? 1.0f : 0.0f;
            if (late > kBackShare * hold / 33.4f) // too many: the time starts again
                calm = late = 0.0f;
            else if (calm >= hold)
            {
                out = false;
                share = sinceBack = 0.0f;
            }
        }
        fade = out ? std::max(0.0f, fade - interval / kOutMs) : std::min(1.0f, fade + interval / kInMs);
        return fade;
    }
};

// A pixel of the picture (8-bit R, G, B, A from the low byte) without the glow screened over it. `added`: the glow's texel,
// stored B, G, R, A.
inline uint32_t Without(uint32_t pixel, uint32_t added)
{
    uint32_t out = pixel & 0xFF000000u;
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        const uint32_t p = pixel >> (8u * c) & 0xFFu, g = std::min(added >> (8u * (2u - c)) & 0xFFu, 250u);
        // A screened pixel is never darker than what was added: one that is, by more than rounding, did not get it. Taken for
        // black it counts far more in the mean of logarithms than any other error.
        const uint32_t v = p > g ? ((p - g) * 255u + (255u - g) / 2u) / (255u - g) : (p + 2u < g ? p : 0u);
        out |= std::min(v, 255u) << (8u * c);
    }
    return out;
}

// Whether a pixel above the horizon is open sky by day: brighter than what stands before it. `leaves`: what the vignette leaves there.
inline bool LooksLikeSky(uint32_t pixel, float leaves)
{
    const float sum = static_cast<float>((pixel & 0xFFu) + (pixel >> 8 & 0xFFu) + (pixel >> 16 & 0xFFu));
    return sum > 0.65f * 765.0f * leaves;
}

// A texel of the glow of which only `share` was laid over the picture.
inline uint32_t ShareOf(uint32_t added, float share)
{
    uint32_t out = added & 0xFF000000u;
    for (uint32_t c = 0u; c < 3u; ++c)
        out |= static_cast<uint32_t>(static_cast<float>(added >> (8u * c) & 0xFFu) * share + 0.5f) << (8u * c);
    return out;
}

// The same where the spill on the ground was withheld from near pixels: the alpha of the glow's texel is the share of it
// that is spill. `near`: the pixel is taken to be nearer than the limit. A pixel darker than all of the glow is too.
inline uint32_t WithoutSpillApart(uint32_t pixel, uint32_t added, bool near)
{
    const uint32_t a = added >> 24;
    for (uint32_t c = 0u; c < 3u && !near; ++c)
        near = (pixel >> (8u * c) & 0xFFu) + 2u < (added >> (8u * (2u - c)) & 0xFFu);
    if (near)
    {
        uint32_t rest = 0u;
        for (uint32_t c = 0u; c < 3u; ++c)
            rest |= ((added >> (8u * c) & 0xFFu) * (255u - a) / 255u) << (8u * c);
        added = rest;
    }
    return Without(pixel, added);
}

} // namespace glow
} // namespace fuelgx
