#pragma once
// Smoke of directbb=1. The original blends it in its HDR picture and applies the tone curve to the sum; sunlit smoke is several
// times brighter than white there and nearly transparent. Drawn straight to the display each quad goes through the curve first
// and is cut to white, so most of its light was lost. Here colour and alpha are chosen so that blending after the curve gives
// what blending before it gives. All colours are times the exposure: 1 is where the curve of the shaders ends.
#include <math.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{

// The curve of src/fast_shaders and its inverse
inline float DisplayCurve(float t)
{
    t = fminf(fmaxf(t, 0.0f), 1.0f);
    return t * (1.85f - 0.85f * t);
}
inline float InverseDisplayCurve(float y)
{
    y = fminf(fmaxf(y, 0.0f), 1.0f);
    return (1.85f - sqrtf(3.4225f - 3.4f * y)) / 1.7f;
}

// Smoke in the shade of a hill (scat_part.phl): a tenth of the sun is left, the sky stays. By what the colour of a quad is multiplied;
// `lit` as FarShade::Lit.
inline Vec3f LightLeftInShade(const Vec3f& sky, const Vec3f& sun, float lit)
{
    const float gone = 0.9f * (1.0f - fminf(fmaxf(lit, 0.0f), 1.0f));
    const auto left = [gone](float ofSky, float ofSun) { return ofSun > 0.0f ? 1.0f - gone * ofSun / (ofSky + ofSun) : 1.0f; };
    return {left(sky.x, sun.x), left(sky.y, sun.y), left(sky.z, sun.z)};
}

struct TonedSmoke
{
    Vec3f colour; // before the curve, 0 to 1
    float alpha;
};

// Backgrounds it is fitted to, and their weights. The last is a bright sky: without it red flames in front of one become opaque.
constexpr int kSmokeBacks = 4;
constexpr float kSmokeBack[kSmokeBacks] = {0.05f, 0.25f, 0.7f, 1.2f}, kSmokeBackWeight[kSmokeBacks] = {1.0f, 2.0f, 1.0f, 1.0f};

// The same for every quad: the backgrounds after the curve, their mean, and how far they spread round it and below white.
struct SmokeBacks
{
    float shown[kSmokeBacks], weights = 0.0f, mean = 0.0f, spread = 0.0f, belowWhite = 0.0f;
    SmokeBacks()
    {
        for (int b = 0; b < kSmokeBacks; ++b)
        {
            shown[b] = DisplayCurve(kSmokeBack[b]);
            weights += kSmokeBackWeight[b];
            mean += kSmokeBackWeight[b] * shown[b];
        }
        mean /= weights;
        for (int b = 0; b < kSmokeBacks; ++b)
        {
            spread += kSmokeBackWeight[b] * (shown[b] - mean) * (shown[b] - mean);
            belowWhite += kSmokeBackWeight[b] * (1.0f - shown[b]) * (1.0f - shown[b]);
        }
    }
};
inline const SmokeBacks kSmokeBacksShown;

// `lit`: what the quad shows, `alpha`: how much of what lies behind it covers, `layers`: as many such quads lie over each other in
// the cloud. One quad with one alpha for three channels cannot hit every background, and what fits a single quad makes a pile of
// them opaque and orange: so the pile is fitted and shared out to its quads. Nothing changes for smoke that is not brighter than
// white; between 1 and 1.25 it comes in gradually.
//
// The fit is the least square error over the backgrounds. With the best colour for a given alpha it is a parabola in 1 - alpha, so
// no search is needed; a channel whose best colour would be brighter than white is held at white and has a parabola of its own.
inline TonedSmoke ToneSmoke(const Vec3f& lit, float alpha, float layers)
{
    const float brightest = fmaxf(lit.x, fmaxf(lit.y, lit.z));
    if (!(brightest > 1.0f) || !(alpha > 0.0f) || alpha >= 1.0f)
        return {lit, alpha};
    layers = fmaxf(layers, 1.0f);
    const SmokeBacks& back = kSmokeBacksShown;
    const float x[3] = {lit.x, lit.y, lit.z}, seen[3] = {0.3f, 0.59f, 0.11f};
    const float left = powf(1.0f - alpha, layers), pile = 1.0f - left; // of the background, through all of them
    float mean[3], slope[3], slopeWhite[3];
    for (int c = 0; c < 3; ++c)
    {
        float sum = 0.0f;
        slope[c] = slopeWhite[c] = 0.0f;
        for (int b = 0; b < kSmokeBacks; ++b)
        {
            const float wanted = DisplayCurve(pile * x[c] + left * kSmokeBack[b]);
            sum += kSmokeBackWeight[b] * wanted;
            slope[c] += kSmokeBackWeight[b] * wanted * (back.shown[b] - back.mean);
            slopeWhite[c] += kSmokeBackWeight[b] * (1.0f - wanted) * (1.0f - back.shown[b]);
        }
        mean[c] = sum / back.weights;
    }
    float through = left; // what the toned pile lets through
    bool white[3] = {};
    for (int round = 0; round < 3; ++round)
    {
        float up = 0.0f, down = 0.0f;
        for (int c = 0; c < 3; ++c)
        {
            up += seen[c] * (white[c] ? slopeWhite[c] : slope[c]);
            down += seen[c] * (white[c] ? back.belowWhite : back.spread);
        }
        through = fminf(fmaxf(up / down, 0.02f), left);
        bool more = false;
        for (int c = 0; c < 3; ++c)
            if (!white[c] && mean[c] - through * back.mean > 1.0f - through)
                white[c] = more = true;
        if (!more)
            break;
    }
    const float in = fminf(4.0f * (brightest - 1.0f), 1.0f);
    float t[3];
    for (int c = 0; c < 3; ++c)
        t[c] = fminf(x[c], 1.0f) + in * (InverseDisplayCurve((mean[c] - through * back.mean) / (1.0f - through)) - fminf(x[c], 1.0f));
    const float each = 1.0f - powf(through, 1.0f / layers);
    return {{t[0], t[1], t[2]}, alpha + in * (fmaxf(each, alpha) - alpha)};
}

// Glows only add light. The shader gives every quad this share of its light, right for a bright pile.
constexpr float kGlowShaderShare = 0.55f;
constexpr float kGlowBack = 0.25f; // what usually lies behind it, before the curve

// How much brighter a glow has to be than the shader makes it, so that a pile of quads which add up to `pile` (times the
// exposure, in the brightest colour) shows what the original gets by adding before the curve. Never below 1: a bright pile stays as it is.
inline float GlowGain(float pile)
{
    const float slope = 1.85f - 1.7f * kGlowBack; // of the curve at the background
    const float room = 1.0f - kGlowBack;
    if (!(pile > 1.0e-4f))
        return slope / kGlowShaderShare;
    const float added = pile < room ? pile * (slope - 0.85f * pile) : 1.0f - DisplayCurve(kGlowBack);
    return fmaxf(added / (kGlowShaderShare * pile), 1.0f);
}

// ---------------------------------------------------------------------------------------------------------------------------------
// `smoketone` 2 and `glowtone` 2: BlendMode::Smoke shows light x (1 - picture) + picture x (1 - cover). So a colour lets through
// 1 - cover - light of its own background: bright red smoke hides the blue sky's red, and keeps its blue. With one alpha for the
// three (above) smoke bright enough in red was too strong in blue. The same blending adds a glow without cutting it at white.

struct ScreenedSmoke
{
    Vec3f light; // of the quad on the display, alpha and curve in it
    float cover;
};

// What usually lies behind the smoke of one emitter: from things in the shade up to the sky there (`sky`, times the exposure).
struct SmokeBehind
{
    static constexpr int kBacks = 4;
    float back[3][kBacks], shown[3][kBacks];
    float square[3], share[3], lean[3][kBacks], leans = 0.0f, weight[3]; // of the least square fit

    // `bright`: the sky counts as bright as it is. Dark smoke in front of one brighter than white takes less from it than its
    // alpha says, because what is left may still be white; cut at white first, it came out as a grey patch.
    explicit SmokeBehind(const Vec3f& sky, bool bright = false)
    {
        static constexpr float kShare[kBacks] = {0.05f, 0.35f, 0.7f, 1.0f}, kSeen[3] = {0.3f, 0.59f, 0.11f};
        const float of[3] = {sky.x, sky.y, sky.z};
        float sum = 0.0f;
        for (int c = 0; c < 3; ++c)
        {
            const float light = fminf(fmaxf(of[c], 0.03f), 1.0f);
            float mixed = 0.0f;
            square[c] = 0.0f;
            for (int b = 0; b < kBacks; ++b)
            {
                back[c][b] = bright && b == kBacks - 1 ? fmaxf(of[c], 0.03f) : fmaxf(kShare[b] * light, 0.03f);
                shown[c][b] = DisplayCurve(back[c][b]);
                square[c] += (1.0f - shown[c][b]) * (1.0f - shown[c][b]);
                mixed += (1.0f - shown[c][b]) * shown[c][b];
            }
            square[c] = fmaxf(square[c], 1.0e-3f);
            share[c] = mixed / square[c];
            for (int b = 0; b < kBacks; ++b)
            {
                lean[c][b] = share[c] * (1.0f - shown[c][b]) - shown[c][b];
                leans += kSeen[c] * lean[c][b] * lean[c][b];
            }
            weight[c] = kSeen[c] * light;
            sum += weight[c];
        }
        leans = fmaxf(leans, 1.0e-6f);
        for (float& w : weight)
            w /= sum;
    }
};

// `lit`, `alpha`, `layers` as for ToneSmoke. `full`: 0 fits what plain alpha blending after the curve shows, 1 what the original
// shows by blending before it; in between for smoke that is hardly brighter than white, so that the two blendings meet there.
// As above the pile is fitted (least squares, linear in light and cover) and shared out to its quads.
inline ScreenedSmoke ScreenSmoke(const Vec3f& lit, float alpha, float layers, const SmokeBehind& behind, float full)
{
    constexpr int kBacks = SmokeBehind::kBacks;
    constexpr float kSeen[3] = {0.3f, 0.59f, 0.11f}, kLeast = 0.02f; // so much always comes through a pile
    if (!(alpha > 0.0f))
        return {{0.0f, 0.0f, 0.0f}, 0.0f};
    layers = fmaxf(layers, 1.0f);
    const float x[3] = {fmaxf(lit.x, 0.0f), fmaxf(lit.y, 0.0f), fmaxf(lit.z, 0.0f)};
    const float left = powf(1.0f - fminf(alpha, 0.99f), layers), pile = 1.0f - left;
    float light[3], up = 0.0f;
    for (int c = 0; c < 3; ++c)
    {
        const float plain = pile * DisplayCurve(x[c]);
        float more[kBacks], sum = 0.0f;
        for (int b = 0; b < kBacks; ++b)
        {
            const float old = plain + left * behind.shown[c][b];
            more[b] = old + full * (DisplayCurve(pile * x[c] + left * behind.back[c][b]) - old) - behind.shown[c][b];
            sum += (1.0f - behind.shown[c][b]) * more[b];
        }
        light[c] = sum / behind.square[c];
        for (int b = 0; b < kBacks; ++b)
            up += kSeen[c] * behind.lean[c][b] * (more[b] - light[c] * (1.0f - behind.shown[c][b]));
    }
    const float cover = fminf(fmaxf(up / behind.leans, 0.0f), 1.0f - 2.0f * kLeast);
    ScreenedSmoke quad = {{0.0f, 0.0f, 0.0f}, 0.0f};
    float each[3];
    for (int c = 0; c < 3; ++c)
    {
        light[c] = fminf(fmaxf(light[c] + behind.share[c] * cover, 0.0f), 1.0f - cover - kLeast);
        const float gone = cover + light[c]; // of the background, through the pile
        const float one = 1.0f - powf(1.0f - gone, 1.0f / layers);
        each[c] = gone > 1.0e-5f ? light[c] / gone * one : 0.0f;
        quad.cover += behind.weight[c] * (one - each[c]);
    }
    quad.light = {each[0], each[1], each[2]};
    return quad;
}

// A pile of glow quads that adds up to `pile` (one colour, times the exposure) in front of something dim: what one quad that adds
// `light` of it has to be with BlendMode::Smoke and no cover, so that the pile shows the curve of the sum.
inline float GlowRate(float pile)
{
    constexpr float kBack = 0.1f, kMost = 0.8f; // beyond that the picture is white
    pile = fminf(fmaxf(pile, 1.0e-3f), kMost);
    return logf((1.0f - DisplayCurve(kBack)) / (1.0f - DisplayCurve(kBack + pile))) / pile;
}
inline float ScreenGlow(float light, float rate)
{
    const float x = fmaxf(light, 0.0f) * rate;
    return x < 3.0f ? x / (1.0f + x * (0.5f + x * (1.0f / 12.0f))) : fminf(0.923f + 0.02f * (x - 3.0f), 1.0f); // 1 - exp(-x)
}

// `suntone` 2: what smoke that lets `through` of the light behind it pass leaves of the sun's disc. On the PC the camp smoke of
// Sand Dunes at 21:00 (about 0.7 comes through) colours the sky as here, but the disc is as pale as without smoke. Why is not
// known: the original draws the sun before the smoke like everything else. So thin smoke takes nothing, thick smoke hides it.
// `greenToRed`: of the sunlight behind its way through the air, .23 at 21:00, .15 at 21:18, .05 from 21:42 on. The redder the sun,
// the more of the smoke's own colour the disc keeps: without any it is a flat pure yellow when it sinks (21:36).
inline float SunThroughThinSmoke(float through, float greenToRed)
{
    const float pale = fminf(fmaxf((greenToRed - 0.05f) / 0.18f, 0.0f), 1.0f);
    return fminf((1.15f + 0.35f * pale) * fmaxf(through, 0.0f), 0.9999f);
}

constexpr float kSmokeCoverUnit = 8.0f; // cover / alpha times this fraction of a register is added to the corner's (parts_vp.inc)
inline float PackSmokeCover(float cover, float alpha)
{
    return alpha > 1.0e-5f ? fminf(fmaxf(cover / alpha, 0.0f), 3.9f) / kSmokeCoverUnit : 0.0f;
}

} // namespace fuelgx
