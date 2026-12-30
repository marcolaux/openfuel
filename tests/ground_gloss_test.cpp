// fuelgx/ground_gloss.h: shown towards the sun, gone with a low sun behind the camera, and no jump while the camera turns.
#include "fuelgx/ground_gloss.h"

#include <cstdio>

using namespace fuelgx::gloss;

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
constexpr float kDegree = 3.14159265f / 180.0f;

float At(float turn, float sunHeight, float levels = 200.0f)
{
    const float pitch = -6.0f * kDegree;
    const float ahead[3] = {std::sin(turn * kDegree) * std::cos(pitch), std::sin(pitch), std::cos(turn * kDegree) * std::cos(pitch)};
    const float sun[3] = {0.0f, std::sin(sunHeight * kDegree), std::cos(sunHeight * kDegree)};
    return Shown(ahead, 0.7f, 0.4f, sun, levels);
}

// The original's term on ground that leans by up to 35 degrees any way, the greatest over the view.
float Mirrored(float turn, float sunHeight)
{
    const float sun[3] = {0.0f, std::sin(sunHeight * kDegree), std::cos(sunHeight * kDegree)};
    float best = 0.0f;
    for (float x = -34.0f; x <= 34.0f; x += 4.0f)
        for (float y = -27.0f; y <= 0.0f; y += 3.0f)
        {
            const float a = (turn + x) * kDegree, b = y * kDegree;
            const float ray[3] = {std::sin(a) * std::cos(b), std::sin(b), std::cos(a) * std::cos(b)};
            for (float lean = 0.0f; lean <= 35.0f; lean += 5.0f)
                for (float to = 0.0f; to < 360.0f; to += 15.0f)
                {
                    const float n[3] = {std::sin(lean * kDegree) * std::sin(to * kDegree), std::cos(lean * kDegree),
                                        std::sin(lean * kDegree) * std::cos(to * kDegree)};
                    const float d = ray[0] * n[0] + ray[1] * n[1] + ray[2] * n[2];
                    if (d >= 0.0f)
                        continue; // turned away
                    float s = 0.0f;
                    for (int i = 0; i < 3; ++i)
                        s += (ray[i] - 2.0f * d * n[i]) * sun[i];
                    best = std::max(best, std::pow(std::max(s, 0.0001f), 15.0f));
                }
        }
    return best;
}
} // namespace

int main()
{
    Check(At(0.0f, 10.0f) == 1.0f && At(0.0f, 45.0f) == 1.0f, "in full towards the sun");
    Check(At(180.0f, 10.0f) == 0.0f, "none with a low sun behind the camera");
    Check(At(0.0f, -1.0f) == 0.0f && At(0.0f, 0.2f) < 0.2f, "none without a sun, little at its rise");
    Check(At(0.0f, 30.0f, 0.5f) == 0.0f && At(0.0f, 30.0f, 2.0f) < 0.3f, "none in light too weak to see");
    for (float height = 5.0f; height <= 60.0f; height += 5.0f)
        for (float turn = 0.0f; turn < 180.0f; turn += 1.0f)
        {
            Check(std::fabs(At(turn + 1.0f, height) - At(turn, height)) < 0.25f, "no jump in a turn");
            if (static_cast<int>(turn) % 15 == 0 && At(turn, height) == 0.0f)
                Check(Mirrored(turn, height) < 0.03f, "nothing is lost where the plain programs draw");
        }
    printf(g_failures ? "ground_gloss_test: %d failures\n" : "ground_gloss_test: ok\n", g_failures);
    return g_failures ? 1 : 0;
}
