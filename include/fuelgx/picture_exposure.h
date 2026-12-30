// The exposure of the original (docs/LIGHTING.md) without its passes, for directbb=1: from single pixels of a finished picture, with the
// tone curve, the vignette and the tint taken out again. Portable; tests/picture_exposure_test.cpp.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>

namespace fuelgx
{
namespace exposure
{

constexpr float kDirectScale = 0.60f; // t = colour x exposure x this, see ToneCurve
// At night too: ToneCurve starts steeper than the curve of the original and leaves the dark parts a little lighter, which the night
// shift (kNightShiftFrom) covers. With 0.55 and the shift the whole picture was darker than the PC's (docs/LIGHTING.md).
// Without the shift 0.60 stays the better one as well: 0.55 darkens the picture and leaves the dark parts as red.
// The meter on the pictures of eight views and races (in Vita3K) gave 0.9 to 1.5 times the estimate from the light, geometric
// mean 1.28. The console's logs have 0.5 to 3.5, at 22:00 0.6 to 1.2 depending on the place: no constant replaces the picture, for
// comparisons in Vita3K there is tools/emulator_exposure.py.
constexpr float kMeanToEstimate = 1.28f;
// A channel at white stands for any light above it. Counted as this much (t, see ToneCurve), the exposure is near the one of the
// original (docs/LIGHTING.md); counted as 1 it came out too high wherever sky, mist or markings are white.
constexpr float kClippedLight = 6.0f;
// That holds where all three channels are white: sun, sky, lamps. Beside a channel that is not white the light is only a little above
// white: in unclipped pictures of races and camps the geometric mean of such channels is 1.1 to 2.9. Counted as 6 too, yellow light on
// grass and orange sky took up to a tenth of the exposure.
constexpr float kPartlyClippedLight = 1.5f;
constexpr float kWhite = 0.985f; // of a channel with the grading taken out

// The curve of src/fast_shaders and of the inline tone mapping: near x + x^2 + x^3 + x^4 over 1 + the same.
inline float ToneCurve(float t) { return t * (1.85f - 0.85f * t); }
inline float ToneCurveInverse(float shown)
{
    return (1.85f - std::sqrt(std::max(0.0f, 1.85f * 1.85f - 3.4f * std::min(std::max(shown, 0.0f), 1.0f)))) / 1.7f;
}

// Strength of the vignette (its alpha), 12 x 7 points over the picture
struct Vignette
{
    static constexpr uint32_t kColumns = 12u, kRows = 7u;
    uint8_t alpha[kRows][kColumns] = {};
    float At(float u, float v) const
    {
        const float x = std::min(std::max(u * kColumns - 0.5f, 0.0f), kColumns - 1.0f);
        const float y = std::min(std::max(v * kRows - 0.5f, 0.0f), kRows - 1.0f);
        const uint32_t x0 = static_cast<uint32_t>(x), y0 = static_cast<uint32_t>(y);
        const uint32_t x1 = std::min(x0 + 1u, kColumns - 1u), y1 = std::min(y0 + 1u, kRows - 1u);
        const float fx = x - static_cast<float>(x0), fy = y - static_cast<float>(y0);
        const float top = alpha[y0][x0] * (1.0f - fx) + alpha[y0][x1] * fx, low = alpha[y1][x0] * (1.0f - fx) + alpha[y1][x1] * fx;
        return (top * (1.0f - fy) + low * fy) / 255.0f;
    }
};

// What undoes the vignette: 1 + dot(k, {x^8, y^4, x^8 y^4, x^2 y^2}) with x and y from -1 to 1 over the picture, the least squares fit
// over the points of the vignette (the game's own: 1 to 2.24 in the corners, off by 0.05 at most). A pass that looks for bright light in the finished picture multiplies by it.
inline void UndoVignette(const Vignette& vignette, float k[4])
{
    double m[4][5] = {};
    for (uint32_t row = 0u; row < Vignette::kRows; ++row)
        for (uint32_t column = 0u; column < Vignette::kColumns; ++column)
        {
            const double x = (2.0 * column + 1.0) / Vignette::kColumns - 1.0, y = (2.0 * row + 1.0) / Vignette::kRows - 1.0;
            const double x8 = std::pow(x, 8.0), y4 = std::pow(y, 4.0);
            const double b[5] = {x8, y4, x8 * y4, x * x * y * y,
                                 1.0 / std::max(1.0 - vignette.alpha[row][column] / 255.0, 0.25) - 1.0};
            for (int i = 0; i < 4; ++i)
                for (int j = 0; j < 5; ++j)
                    m[i][j] += b[i] * b[j];
        }
    for (int i = 0; i < 4; ++i)
        for (int j = 0; j < 4; ++j)
            if (j != i)
            {
                const double f = m[j][i] / m[i][i];
                for (int c = i; c < 5; ++c)
                    m[j][c] -= f * m[i][c];
            }
    for (int i = 0; i < 4; ++i)
        k[i] = static_cast<float>(m[i][4] / m[i][i]);
}

// Alpha of one pixel of a DXT5 picture
inline uint8_t Dxt5Alpha(const uint8_t* blocks, uint32_t width, uint32_t x, uint32_t y)
{
    const uint8_t* b = blocks + 16u * ((y / 4u) * ((width + 3u) / 4u) + x / 4u);
    uint64_t bits = 0u;
    for (int i = 5; i >= 0; --i)
        bits = bits << 8 | b[2 + i];
    const uint32_t code = static_cast<uint32_t>(bits >> (3u * (4u * (y % 4u) + x % 4u))) & 7u, a = b[0], c = b[1];
    if (code < 2u)
        return static_cast<uint8_t>(code ? c : a);
    if (a > c)
        return static_cast<uint8_t>(((8u - code) * a + (code - 1u) * c) / 7u);
    return static_cast<uint8_t>(code == 6u ? 0u : code == 7u ? 255u : ((6u - code) * a + (code - 1u) * c) / 5u);
}

// What was done to the light on the way to the pixel
struct Shown
{
    float exposure = 0.0f;                   // gHDRSettings.z of the picture, 0: none
    float factor[3] = {1.0f, 1.0f, 1.0f};    // of the grading, without the vignette
    bool vignette = false;
    float night[4] = {}; // night shift of every pixel, see NightWeight; .w 0: none
    float less[3] = {};  // NightLess of the picture
};

// The night shift of the original (fx.phl, ph_tonemapping): a pixel of luminance l goes towards l x gBlueShift.xyz by
// (1 - min(1, gBlueShift.w x l))^2. .w is 10 by day, where nothing is that dark, and 0.5 at night: all below 2 changes.
constexpr float kNightShiftFrom = 5.0f; // gBlueShift.w below which it is drawn
constexpr float kNightWeights[3] = {0.2125f, 0.7154f, 0.0721f};
// gBlueShift.w for the shown value in place of the light: near black the curve is 1.85 x light x exposure.
inline float NightWeight(float shift, float exposure) { return shift / (1.85f * exposure); }
inline void Night(const float k[4], float p[3])
{
    const float l = kNightWeights[0] * p[0] + kNightWeights[1] * p[1] + kNightWeights[2] * p[2];
    const float b = 1.0f - std::min(1.0f, k[3] * l), a = b * b;
    for (int c = 0; c < 3; ++c)
        p[c] += (k[c] * l - p[c]) * a;
}
// The pixel before Night
inline void WithoutNight(const float k[4], float p[3])
{
    const float shown = kNightWeights[0] * p[0] + kNightWeights[1] * p[1] + kNightWeights[2] * p[2];
    const float grey = kNightWeights[0] * k[0] + kNightWeights[1] * k[1] + kNightWeights[2] * k[2];
    float l = shown, a = 0.0f;
    for (int i = 0; i < 12; ++i)
    {
        const float b = 1.0f - std::min(1.0f, k[3] * l);
        a = b * b;
        l = shown / (1.0f - a * (1.0f - grey));
    }
    for (int c = 0; c < 3; ++c)
        p[c] = a < 0.9f ? std::max((p[c] - a * k[c] * l) / (1.0f - a), 0.0f) : l;
}

// The night shift without reading the picture (nightless): near black it changes a pixel of luminance l by l (1 - w l)^2 (k - hue), much the same
// for all l below 1 / w, and nothing above. So one colour is taken away from every pixel, p - less (1 - p): blending can do that. What the
// shift adds (a little blue at 22:00) cannot be had this way. .11 / w fits nine views at 22:00, 1:00 and 4:00 as well as the best colour for each.
// `hue`: colour of what is dark, any brightness.
inline void NightLess(const float k[4], const float hue[3], float less[3])
{
    const float l = kNightWeights[0] * hue[0] + kNightWeights[1] * hue[1] + kNightWeights[2] * hue[2];
    for (int c = 0; c < 3; ++c)
        less[c] = l > 0.0f && k[3] > 0.0f ? std::max(0.11f / k[3] * (hue[c] / l - k[c]), 0.0f) : 0.0f;
}
// Colour of the dark places in the light of sun (or moon) and sky, fitted to pictures of three camps at 22:00 and at 1:00.
inline void NightHue(const float sun[3], const float ambient[3], float hue[3])
{
    constexpr float kSun[3] = {0.07f, 0.2f, 0.47f}, kSky[3] = {1.42f, 1.0f, 0.21f};
    for (int c = 0; c < 3; ++c)
        hue[c] = kSun[c] * sun[c] + kSky[c] * ambient[c];
}

// Logarithm of the luminance of the light, as ph_lumlog
// `partly`: what a white channel counts beside one that is not white
inline float LogLuminance(uint32_t abgr, const Shown& shown, float vignetteAlpha, float partly = kPartlyClippedLight)
{
    const float weight[3] = {0.30f, 0.59f, 0.11f};
    float sum = 0.0f, toned[3];
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        const float value = std::max(static_cast<float>(abgr >> (8u * c) & 0xFFu), 0.25f) / 255.0f; // 0 is below half a step
        toned[c] = (value / std::max(shown.factor[c] * (1.0f - vignetteAlpha), 0.05f) + shown.less[c]) / (1.0f + shown.less[c]);
    }
    if (shown.night[3] > 0.0f)
        WithoutNight(shown.night, toned);
    const float white = std::min(std::min(toned[0], toned[1]), toned[2]) >= kWhite ? kClippedLight : partly;
    for (uint32_t c = 0u; c < 3u; ++c)
        sum += weight[c] * (toned[c] >= kWhite ? white : ToneCurveInverse(toned[c]));
    return std::log(std::max(sum / shown.exposure, 0.001f));
}

// Any run of numbers `i` is spread evenly over the picture. The compass, the map and the dials count too: what lies under them
// is the bright sky and the markings, and without it the exposure came out up to a third too high.
inline void Place(uint32_t i, float* u, float* v)
{
    *u = std::min(static_cast<float>(i * 3242174889u) * (1.0f / 4294967296.0f), 0.9999f); // the two dimensional golden ratio
    *v = std::min(static_cast<float>(i * 2447445414u) * (1.0f / 4294967296.0f), 0.9999f);
}

// The exposure of the next picture (ph_lumadaptation). `before` 0: no old one.
inline float Adapt(float meanLog, float screenLum, float lowest, float highest, float before, float oldWeight)
{
    const float target = std::min(std::max(screenLum / (1.5f * std::exp(meanLog)), lowest), highest);
    if (!(before > 0.0f))
        return target;
    const float e = std::exp(std::log(target) + (std::log(std::max(before, 0.0001f)) - std::log(target)) * oldWeight);
    return e > 0.01f && e < 100.0f ? e : target;
}

} // namespace exposure
} // namespace fuelgx
