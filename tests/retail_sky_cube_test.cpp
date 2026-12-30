// The computed reflection cube: which way its texels look, and dark ground below a bright sky.
#include <cmath>
#include <cstdio>

#include "fuelgx/retail_sky_cube.h"

using namespace fuelgx;

namespace
{
int g_checks = 0, g_failed = 0;
#define CHECK(c)                                              \
    do                                                        \
    {                                                         \
        ++g_checks;                                           \
        if (!(c))                                             \
        {                                                     \
            ++g_failed;                                       \
            std::printf("FAIL line %d: %s\n", __LINE__, #c);  \
        }                                                     \
    } while (false)

float Luma(const Vec3f& v) { return 0.299f * v.x + 0.587f * v.y + 0.114f * v.z; }
} // namespace

int main()
{
    const uint32_t mid = kSkyCubeSize / 2u;
    CHECK(SkyCubeDirection(0u, mid, mid).x > 0.9f);
    CHECK(SkyCubeDirection(1u, mid, mid).x < -0.9f);
    CHECK(SkyCubeDirection(2u, mid, mid).y > 0.9f);
    CHECK(SkyCubeDirection(3u, mid, mid).y < -0.9f);
    CHECK(SkyCubeDirection(4u, mid, 0u).y > 0.9f); // the first row of a side looks up
    CHECK(SkyCubeDirection(5u, mid, mid).z < -0.9f);

    RetailLightInputs inputs;
    inputs.hour = 10.0f;
    RetailLight light;
    EvaluateRetailLight(inputs, &light);
    const Vec3f eye = {0.0f, 2.0f, 0.0f};
    const Vec3f ground = SkyCubeRadiance(light, eye, 0.0f, {1.0f, -0.5f, 0.0f});
    const Vec3f sky = SkyCubeRadiance(light, eye, 0.0f, {1.0f, 0.05f, 0.0f});
    CHECK(Luma(ground) > 0.0f && Luma(ground) < 0.8f * Luma(sky));
    std::printf("retail_sky_cube_test: %d checks, %d failed (ground %.2f, sky %.2f)\n", g_checks, g_failed, Luma(ground),
                Luma(sky));
    return g_failed ? 1 : 0;
}
