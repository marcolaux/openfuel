// The F14 that crosses the view (world_flyby.h).
#include "fuelgx/world_flyby.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

static int g_failures = 0;
#define CHECK(cond, ...)                                          \
    do                                                            \
    {                                                             \
        if (!(cond))                                              \
        {                                                         \
            ++g_failures;                                         \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);           \
            printf(__VA_ARGS__);                                  \
            printf("\n");                                         \
        }                                                         \
    } while (0)

// Flat at 100 m, with a hill 60 m higher from x = 0 on
static float Ground(void*, float x, float) { return x < 0.0f ? 100.0f : 160.0f; }

int main()
{
    constexpr float dt = 1.0f / 60.0f;
    const Vec3f eye = {0.0f, 110.0f, 0.0f}, forward = {0.0f, -0.6f, 0.8f};
    WorldFlyby f;
    float t = 0.0f;
    for (; !f.flying && t < 100.0f; t += dt)
        StepWorldFlyby(&f, eye, forward, dt, &Ground, nullptr);
    CHECK(fabsf(t - 45.0f) < 0.1f, "first flight after %.2f s", t);
    CHECK(fabsf(hypotf(f.at.x, f.at.z - 300.0f) - 1200.0f) < 5.0f, "starts 1200 m from the point 300 m ahead");

    float seconds = 0.0f, nearest = 1e9f, lowest = 1e9f, highest = 0.0f;
    bool faces = true, turns = true;
    while (f.flying && seconds < 60.0f)
    {
        const Vec3f before = f.at;
        StepWorldFlyby(&f, {1e4f, 0.0f, 1e4f}, forward, dt, &Ground, nullptr); // the path does not follow the camera
        seconds += dt;
        const Vec3f move = {f.at.x - before.x, f.at.y - before.y, f.at.z - before.z};
        const float length = sqrtf(move.x * move.x + move.y * move.y + move.z * move.z);
        const float* m = f.world.m;
        faces = faces && fabsf(m[8] - move.x / length) < 0.01f && fabsf(m[9] - move.y / length) < 0.01f &&
                fabsf(m[10] - move.z / length) < 0.01f && m[12] == f.at.x && m[13] == f.at.y && m[14] == f.at.z;
        const float crossX = m[1] * m[6] - m[2] * m[5]; // x cross y = z
        turns = turns && fabsf(crossX - m[8]) < 1e-3f && fabsf(m[0] * m[0] + m[1] * m[1] + m[2] * m[2] - 1.0f) < 1e-3f;
        nearest = fminf(nearest, hypotf(f.at.x, f.at.z - 300.0f));
        lowest = fminf(lowest, f.at.y);
        highest = fmaxf(highest, f.at.y);
    }
    CHECK(fabsf(seconds - 9.6f) < 0.1f, "2400 m at 250 m/s, %.2f s", seconds);
    CHECK(nearest < 5.0f, "over the point ahead, %.1f m", nearest);
    CHECK(faces && turns, "looks where it flies");
    CHECK(lowest > 179.0f && highest > 235.0f && highest < 240.1f, "80 m above the ground: %.1f to %.1f", lowest, highest);

    t = 0.0f;
    for (; !f.flying && t < 2000.0f; t += 0.5f)
        StepWorldFlyby(&f, eye, forward, 0.5f, &Ground, nullptr);
    CHECK(fabsf(t - 900.0f) < 1.0f, "next flight after %.1f s", t);

    printf("world_flyby_test: %s\n", g_failures ? "FAILED" : "ok");
    return g_failures ? 1 : 0;
}
