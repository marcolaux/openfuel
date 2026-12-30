// fuelgx/picture_exposure.h: a picture made with a known light gives that light and the exposure of the original back.
#include "fuelgx/picture_exposure.h"

#include <cstdio>

using namespace fuelgx::exposure;

namespace
{
int g_failures = 0;
void Check(bool ok, const char* what)
{
    if (!ok)
    {
        printf("FAIL: %s\n", what);
        ++g_failures;
    }
}

uint32_t Show(const float light[3], const Shown& shown, float vignette)
{
    uint32_t pixel = 0xFF000000u;
    for (uint32_t c = 0u; c < 3u; ++c)
    {
        const float t = std::min(light[c] * shown.exposure, 1.0f);
        const float value = std::min(ToneCurve(t) * shown.factor[c] * (1.0f - vignette), 1.0f);
        pixel |= static_cast<uint32_t>(value * 255.0f + 0.5f) << (8u * c);
    }
    return pixel;
}
} // namespace

int main()
{
    for (float t = 0.0f; t <= 1.0f; t += 0.01f)
        Check(std::fabs(ToneCurveInverse(ToneCurve(t)) - t) < 0.002f, "inverse of the curve");
    // The curve is near the one of the original, x + x^2 + x^3 + x^4 over 1 + the same, for t = 0.6 x
    for (float x = 0.05f; x < 3.0f; x += 0.05f)
    {
        const float p = x + x * x + x * x * x + x * x * x * x;
        Check(std::fabs(ToneCurve(std::min(kDirectScale * x, 1.0f)) - p / (1.0f + p)) < 0.065f, "curve of the original");
    }

    Shown shown;
    shown.exposure = 0.2f * kDirectScale;
    shown.factor[0] = 0.8f;
    const float light[3] = {1.5f, 1.2f, 0.7f};
    const float expected = std::log(0.30f * light[0] + 0.59f * light[1] + 0.11f * light[2]);
    for (float a = 0.0f; a < 0.6f; a += 0.1f)
        Check(std::fabs(LogLuminance(Show(light, shown, a), shown, a) - expected) < 0.06f, "light of a pixel");

    // Whatever exposure the picture was shown with, the same one follows
    for (float e = 0.1f; e < 0.45f; e += 0.1f)
    {
        shown.exposure = e * kDirectScale;
        const float log = LogLuminance(Show(light, shown, 0.0f), shown, 0.0f);
        Check(std::fabs(Adapt(log, 0.45f, 0.15f, 9.0f, 0.0f, 0.94f) - 0.45f / (1.5f * std::exp(expected))) < 0.02f, "exposure");
    }
    // The night shift: as the original's on the light, and taken out again
    for (float bright = 0.2f; bright < 6.0f; bright *= 1.5f)
    {
        const float shift[4] = {0.4f, 0.5f, 1.0f, 0.5f}, e = 0.0375f;
        const float scene[3] = {bright, 0.5f * bright, 0.3f * bright};
        const float l = kNightWeights[0] * scene[0] + kNightWeights[1] * scene[1] + kNightWeights[2] * scene[2];
        const float b = 1.0f - std::min(1.0f, shift[3] * l);
        const float k[4] = {shift[0], shift[1], shift[2], NightWeight(shift[3], e)};
        float p[3], before[3];
        for (int c = 0; c < 3; ++c)
            before[c] = p[c] = ToneCurve(scene[c] * e);
        Night(k, p);
        for (int c = 0; c < 3; ++c)
            Check(std::fabs(p[c] - ToneCurve((scene[c] + (shift[c] * l - scene[c]) * b * b) * e)) < 1.5f / 255.0f, "night shift");
        WithoutNight(k, p);
        for (int c = 0; c < 3; ++c)
            Check(std::fabs(p[c] - before[c]) < 0.03f * before[0] + 1e-4f, "night shift taken out");
    }
    // The same as far as blending can do it: red-brown dark places at 22:00 (the light of retail_light.cpp)
    {
        const float sun[3] = {3.253f, 0.722f, 0.107f}, sky[3] = {0.725f, 0.5f, 1.638f}, k[4] = {0.4f, 0.5f, 1.0f, NightWeight(0.5f, 0.0299f)};
        float hue[3], less[3];
        NightHue(sun, sky, hue);
        NightLess(k, hue, less);
        Check(less[0] > 3.0f / 255.0f && less[0] < 5.0f / 255.0f && less[1] > 0.5f / 255.0f && less[1] < 1.5f / 255.0f && less[2] == 0.0f, "mostly red is taken away");
        const float moon[3] = {1.022f, 0.901f, 3.259f}, night[3] = {0.406f, 0.458f, 2.394f};
        NightHue(moon, night, hue);
        NightLess(k, hue, less);
        Check(less[2] > 3.0f * less[0] && less[2] > 3.0f * less[1], "at 1:00 mostly blue");
        Shown lit;
        lit.exposure = 0.0299f;
        const float before = LogLuminance(0xFF20283Cu, lit, 0.0f);
        std::copy(less, less + 3, lit.less);
        uint32_t pixel = 0xFF000000u;
        for (int c = 0; c < 3; ++c)
        {
            const float value = static_cast<float>(0x20283Cu >> (8 * c) & 0xFFu) / 255.0f;
            pixel |= static_cast<uint32_t>((value - less[c] * (1.0f - value)) * 255.0f + 0.5f) << (8 * c);
        }
        Check(std::fabs(LogLuminance(pixel, lit, 0.0f) - before) < 0.03f, "and the meter puts it back");
        const float day[4] = {0.4f, 0.5f, 1.0f, 0.0f};
        NightLess(day, hue, less);
        Check(less[0] + less[1] + less[2] == 0.0f, "nothing without a shift");
    }
    // White stands for more light than the curve reaches it with
    shown.factor[0] = 1.0f;
    shown.exposure = 1.0f;
    Check(std::fabs(LogLuminance(0xFFFFFFFFu, shown, 0.0f) - std::log(kClippedLight)) < 1e-4f, "a white pixel");
    // Beside a channel that is not white it stands for little more than white; with 6 for `partly` as it was before
    Check(std::fabs(LogLuminance(0xFF0000FFu, shown, 0.0f) - std::log(0.30f * kPartlyClippedLight)) < 0.01f, "one white channel");
    Check(std::fabs(LogLuminance(0xFF00FFFFu, shown, 0.0f, kClippedLight) - std::log(0.89f * kClippedLight)) < 0.01f, "two, as before");
    Check(LogLuminance(0xFFFFFFFFu, shown, 0.0f, 1.0f) == LogLuminance(0xFFFFFFFFu, shown, 0.0f), "all white: whatever `partly` is");
    Check(Adapt(-9.0f, 0.45f, 0.15f, 9.0f, 0.0f, 0.0f) == 9.0f && Adapt(5.0f, 0.45f, 0.15f, 9.0f, 0.0f, 0.0f) == 0.15f, "limits");
    Check(std::fabs(Adapt(0.0f, 0.45f, 0.15f, 9.0f, 0.6f, 1.0f) - 0.6f) < 1e-4f, "time stands still");
    Check(std::fabs(Adapt(0.0f, 0.45f, 0.15f, 9.0f, 1.2f, 0.5f) - 0.6f) < 1e-4f, "half way, in logarithms");

    // The places are spread over the picture
    int cells[4][4] = {};
    for (uint32_t i = 1000u; i < 1640u; ++i)
    {
        float u = 0.0f, v = 0.0f;
        Place(i, &u, &v);
        Check(u >= 0.0f && u < 1.0f && v >= 0.0f && v < 1.0f, "inside");
        ++cells[static_cast<int>(v * 4.0f)][static_cast<int>(u * 4.0f)];
    }
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            Check(cells[y][x] >= 28 && cells[y][x] <= 52, "spread");

    // DXT5: end points, the six values between them, and the mode with 0 and 255
    const uint8_t block[16] = {240, 30, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA};
    const uint32_t between[8] = {240, 30, 210, 180, 150, 120, 90, 60};
    for (uint32_t i = 0u; i < 16u; ++i)
        Check(Dxt5Alpha(block, 4u, i % 4u, i / 4u) == between[i % 8u], "DXT5 alpha");
    const uint8_t other[16] = {0, 250, 0x88, 0xC6, 0xFA, 0x88, 0xC6, 0xFA};
    Check(Dxt5Alpha(other, 4u, 2u, 0u) == 50u && Dxt5Alpha(other, 4u, 2u, 1u) == 0u && Dxt5Alpha(other, 4u, 3u, 1u) == 255u,
          "DXT5 alpha with 0 and 255");

    Vignette vignette;
    for (uint32_t x = 0u; x < Vignette::kColumns; ++x)
        for (uint32_t y = 0u; y < Vignette::kRows; ++y)
            vignette.alpha[y][x] = static_cast<uint8_t>(10u * x);
    Check(std::fabs(vignette.At(0.5f, 0.5f) - 55.0f / 255.0f) < 1e-4f && vignette.At(0.0f, 0.0f) == 0.0f, "vignette between its points");

    // Dark in the corners like the game's: the fit undoes it, and does nothing to a picture without one.
    const auto inner = [](uint32_t i, uint32_t n) { const float t = (2.0f * static_cast<float>(i) + 1.0f) / static_cast<float>(n) - 1.0f; return t * t; };
    for (uint32_t y = 0u; y < Vignette::kRows; ++y)
        for (uint32_t x = 0u; x < Vignette::kColumns; ++x)
        {
            const float a = inner(x, Vignette::kColumns), b = inner(y, Vignette::kRows);
            vignette.alpha[y][x] = static_cast<uint8_t>(255.0f * std::min(0.2f * a * a * a * a + 0.15f * b * b + 0.3f * a * b, 0.55f));
        }
    float undo[4], worst = 0.0f;
    UndoVignette(vignette, undo);
    for (uint32_t y = 0u; y < Vignette::kRows; ++y)
        for (uint32_t x = 0u; x < Vignette::kColumns; ++x)
        {
            const float a = inner(x, Vignette::kColumns), b = inner(y, Vignette::kRows), a4 = a * a * a * a, b2 = b * b;
            const float back = 1.0f + undo[0] * a4 + undo[1] * b2 + undo[2] * a4 * b2 + undo[3] * a * b;
            worst = std::max(worst, std::fabs(back * (1.0f - static_cast<float>(vignette.alpha[y][x]) / 255.0f) - 1.0f));
        }
    Check(worst < 0.06f, "the vignette is undone");
    UndoVignette(Vignette(), undo);
    Check(undo[0] == 0.0f && undo[1] == 0.0f && undo[2] == 0.0f && undo[3] == 0.0f, "no vignette, nothing to undo");

    printf("picture_exposure_test: %s\n", g_failures ? "FAILED" : "OK");
    return g_failures ? 1 : 0;
}
