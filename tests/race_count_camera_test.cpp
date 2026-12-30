#include "fuelgx/race_count_camera.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

static int g_checks = 0, g_failed = 0;
#define CHECK(c)                                                  \
    do {                                                          \
        ++g_checks;                                               \
        if (!(c)) { ++g_failed; std::printf("FAIL %d: %s\n", __LINE__, #c); } \
    } while (0)

static bool Near(const Vec3f& a, float x, float y, float z)
{
    return std::fabs(a.x - x) < 0.01f && std::fabs(a.y - y) < 0.01f && std::fabs(a.z - z) < 0.01f;
}

int main()
{
    // Facing south: forward +Z, the vehicle's left is +X.
    const Vec3f at = {100.0f, 10.0f, 200.0f}, fwd = {0.0f, 0.0f, 1.0f}, left = {1.0f, 0.0f, 0.0f};
    const auto shot = [&](float t) { return EvaluateRaceCountCamera(at, fwd, left, t); };

    RaceCountShot s = shot(0.0f); // "3": 50 m ahead, 5 m to the right, 1 m up
    CHECK(Near(s.eye, 95.0f, 11.0f, 250.0f));
    CHECK(Near(s.target, 100.0f, 10.5f, 202.0f));
    CHECK(s.fov43Deg == 30.0f);
    CHECK(std::fabs(s.rollRad + 0.3f) < 1e-6f);
    CHECK(std::fabs(s.blur - 0.05f) < 1e-6f);
    CHECK(Near(shot(0.5f).eye, 96.5f, 11.0f, 250.0f)); // sliding inwards

    s = shot(1.5f); // "2": high behind, right
    CHECK(Near(s.eye, 96.5f, 13.5f, 190.0f));
    CHECK(s.fov43Deg == 40.0f);
    s = shot(2.5f); // "1": low ahead, left
    CHECK(Near(s.eye, 103.5f, 10.5f, 205.0f));
    CHECK(s.fov43Deg == 50.0f);

    // Half way through the swing from "3" to "2": half of each, and the strongest blur.
    s = shot(0.9f);
    CHECK(std::fabs(s.fov43Deg - 35.0f) < 0.01f);
    CHECK(std::fabs(s.eye.z - 220.0f) < 0.01f);
    CHECK(std::fabs(s.blur - 0.15f) < 0.001f);
    // No jumps where one number hands over to the next.
    for (const float edge : {0.8f, 1.0f, 1.8f, 2.0f})
    {
        const RaceCountShot a = shot(edge - 0.0001f), b = shot(edge + 0.0001f);
        CHECK(std::fabs(a.eye.x - b.eye.x) < 0.05f && std::fabs(a.eye.z - b.eye.z) < 0.1f);
        CHECK(std::fabs(a.fov43Deg - b.fov43Deg) < 0.02f);
    }
    CHECK(Near(shot(-1.0f).eye, 95.0f, 11.0f, 250.0f));
    CHECK(Near(shot(9.0f).eye, shot(3.0f).eye.x, shot(3.0f).eye.y, shot(3.0f).eye.z));

    std::printf("race_count_camera_test: %d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
