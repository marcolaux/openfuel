// The headlights against the constants of the original's two omni.phl draws (D3D9 trace of 01:00, camp spawn pose,
// looking west): from the world positions and directions of the lamps and the camera, our gDOmni* have to be its.
#include <cmath>
#include <cstdio>

#include "fuelgx/headlights.h"

using namespace fuelgx;

namespace
{
int gFails = 0;
int gChecks = 0;
#define CHECK(cond, ...)                                                                                               \
    do                                                                                                                 \
    {                                                                                                                  \
        ++gChecks;                                                                                                     \
        if (!(cond))                                                                                                   \
        {                                                                                                              \
            ++gFails;                                                                                                  \
            printf("FAIL %d: ", __LINE__);                                                                             \
            printf(__VA_ARGS__);                                                                                       \
            printf("\n");                                                                                              \
        }                                                                                                              \
    } while (0)

bool Near(float a, float b, float tolerance) { return std::fabs(a - b) <= tolerance; }
} // namespace

int main()
{
    // Camera of the frame: eye and forward; it has no roll. The view's right is up x forward mirrored, as the trace's.
    const Vec3f eye = {-51228.2f, 755.7153f, -30271.92f};
    const Vec3f forward = {-0.9702851f, -0.2419643f, 0.0004414399f};
    const float flat = std::sqrt(forward.x * forward.x + forward.z * forward.z);
    const Vec3f right = {forward.z / flat, 0.0f, -forward.x / flat};
    const Vec3f rightTraced = right.z < 0.0f ? right : Vec3f{-right.x, 0.0f, -right.z};
    const Vec3f up = {forward.y * rightTraced.z - forward.z * rightTraced.y,
                      forward.z * rightTraced.x - forward.x * rightTraced.z,
                      forward.x * rightTraced.y - forward.y * rightTraced.x};
    const Vec3f upright = up.y > 0.0f ? up : Vec3f{-up.x, -up.y, -up.z};
    Mat4 camera = {};
    const float rows[16] = {rightTraced.x, rightTraced.y, rightTraced.z, 0.0f, upright.x, upright.y, upright.z, 0.0f,
                            forward.x,     forward.y,     forward.z,     0.0f, eye.x,     eye.y,     eye.z,     1.0f};
    for (int i = 0; i < 16; ++i)
        camera.m[i] = rows[i];

    // The two lamps: world position, and the beam built from a car that looks towards -x and stands level.
    const Vec3f lamp[2] = {{-51234.13f, 754.4176f, -30272.41f}, {-51234.13f, 754.4234f, -30271.43f}};
    const HeadlightLamps lamps = AimHeadlights(lamp, {0.0f, 1.0f, 0.0f}, {-1.0f, 0.0f, 0.0f});
    const float beam[2][3] = {{-0.9422706f, -0.2907737f, -0.166063f}, {-0.9422678f, -0.2907858f, 0.1660578f}};
    for (int i = 0; i < 2; ++i) // the car of the trace is not quite level: 0.01
        CHECK(Near(lamps.beam[i].x, beam[i][0], 0.01f) && Near(lamps.beam[i].y, beam[i][1], 0.01f) &&
                  Near(lamps.beam[i].z, beam[i][2], 0.01f),
              "beam %d %.4f %.4f %.4f", i, lamps.beam[i].x, lamps.beam[i].y, lamps.beam[i].z);

    HeadlightConstants c = {};
    MakeHeadlightConstants(lamps, camera, 1.0f, &c);
    const float pos[2][3] = {{0.4933175f, 0.1752219f, 6.065893f}, {-0.4891043f, 0.1810153f, 6.064909f}};
    const float dir[2][3] = {{-0.1664917f, 0.05415587f, -0.9845546f}, {0.1656291f, 0.05413176f, -0.9847014f}};
    for (int i = 0; i < 2; ++i)
        for (int k = 0; k < 3; ++k)
        {
            CHECK(Near(c.pos[i][k], pos[i][k], 0.02f), "gDOmniPos[%d][%d] %.4f, trace %.4f", i, k, c.pos[i][k], pos[i][k]);
            CHECK(Near(c.dir[i][k], dir[i][k], 0.012f), "gDOmniDir[%d][%d] %.4f, trace %.4f", i, k, c.dir[i][k], dir[i][k]);
        }
    CHECK(Near(c.value[0], 25.0f, 1.0e-4f) && Near(c.value[1], 1.60064e-05f, 1.0e-9f) &&
              Near(c.value[2], -3.863703f, 1.0e-4f) && Near(c.value[3], 3.73205f, 1.0e-4f),
          "gDOmniValue %.4f %.9f %.6f %.6f", c.value[0], c.value[1], c.value[2], c.value[3]);
    CHECK(Near(c.color[0], 20.0f, 1.0e-4f) && Near(c.color[1], 17.2549f, 1.0e-4f) && Near(c.color[2], 9.80392f, 1.0e-4f) &&
              c.pos[0][3] == 1.0f,
          "gDOmniColor %.4f %.4f %.4f", c.color[0], c.color[1], c.color[2]);

    // omni.phl on a lamp at the origin whose beam is +z (dir back along it).
    HeadlightConstants one = c;
    const float origin[4] = {0.0f, 0.0f, 0.0f, 1.0f}, back[4] = {0.0f, 0.0f, -1.0f, 0.0f};
    for (int k = 0; k < 4; ++k)
    {
        one.pos[0][k] = origin[k];
        one.dir[0][k] = back[k];
    }
    const Vec3f towardsLamp = {0.0f, 0.0f, -1.0f};
    CHECK(Near(EvalHeadlight(one, 0, {0.0f, 0.0f, 3.0f}, towardsLamp), 1.0f, 1.0e-4f), "full within 5 m on the axis");
    CHECK(EvalHeadlight(one, 0, {0.0f, 0.0f, 250.5f}, towardsLamp) == 0.0f, "nothing beyond 250 m");
    CHECK(EvalHeadlight(one, 0, {0.0f, 4.0f, 3.0f}, towardsLamp) == 0.0f, "nothing 53 degrees off the axis");
    CHECK(EvalHeadlight(one, 0, {0.0f, 0.0f, -3.0f}, {0.0f, 0.0f, 1.0f}) == 0.0f, "nothing behind the lamp");
    const float range = HeadlightRange();
    CHECK(range > 150.0f && range < 250.0f, "range %.1f", range);
    CHECK(EvalHeadlight(one, 0, {0.0f, 0.0f, range}, towardsLamp) * kHeadlightColor[0] < 1.0f / 63.0f, "dim at the range");

    const HeadlightLamps merged = MergeHeadlights(lamps);
    CHECK(merged.count == 1u && Near(merged.pos[0].z, -30271.92f, 0.01f) &&
              Near(merged.beam[0].z, 0.0f, 1.0e-4f),
          "merged lamp between the two, straight ahead");

    // The cull view holds what a beam reaches and nothing behind the car.
    const WorldCullView view = MakeHeadlightCullView(lamps, 100.0f, 544.0f);
    const auto inside = [&](const Vec3f& p) {
        for (const Vec4f& plane : view.planes)
            if (plane.x * p.x + plane.y * p.y + plane.z * p.z + plane.w < 0.0f)
                return false;
        return true;
    };
    for (int i = 0; i < 2; ++i)
    {
        CHECK(inside(lamps.pos[i]), "lamp %d in the view", i);
        const Vec3f far = {lamps.pos[i].x + 50.0f * lamps.beam[i].x, lamps.pos[i].y + 50.0f * lamps.beam[i].y,
                           lamps.pos[i].z + 50.0f * lamps.beam[i].z};
        CHECK(inside(far), "beam %d in the view", i);
    }
    CHECK(!inside({-51222.0f, 754.0f, -30271.92f}), "12 m behind the lamps is not drawn again");

    // The block of the fast shaders: its view space position from the clip position, mirrored or not, and the cone's
    // constants are those of omni.phl.
    Mat4 proj = {};
    proj.m[0] = 1.3f;
    proj.m[5] = 2.3f;
    proj.m[8] = 0.01f;
    proj.m[9] = -0.02f;
    for (int flip = 0; flip < 2; ++flip)
    {
        float rows[kHeadlightVertexRows][4] = {};
        MakeHeadlightVertexConstants(merged, camera, proj, flip != 0, 0.7f, {0.4f, 0.4f, 0.5f}, {1.0f, 1.0f, 1.0f}, 80.0f, rows);
        const float sign = flip ? -1.0f : 1.0f;
        const float view[3] = {2.0f, -1.5f, 20.0f};
        const float clipX = view[0] * proj.m[0] + view[2] * proj.m[8];
        const float clipY = sign * (view[1] * proj.m[5] + view[2] * proj.m[9]);
        CHECK(Near(clipX * rows[0][0] + view[2] * rows[0][2], view[0], 1.0e-4f) &&
                  Near(clipY * rows[0][1] + view[2] * rows[0][3], view[1], 1.0e-4f),
              "view position from clip, flip %d", flip);
        CHECK(Near(rows[3][0], -merged.beam[0].x, 1.0e-6f) && Near(rows[3][1], -merged.beam[0].y, 1.0e-6f) &&
                  rows[1][3] == c.value[0] && rows[2][3] == c.value[1] && rows[3][3] == c.value[2] && rows[4][0] == c.value[3] && rows[4][1] == 0.7f,
              "axis and falloff of the vertex block");
    }

    CHECK(Near(HeadlightHourShare(true, 0.25f, 0.3f), 0.3f, 1.0e-6f) && HeadlightHourShare(false, -0.2f, 0.3f) == 1.0f &&
              HeadlightHourShare(true, 0.035f, 0.3f) == 1.0f && HeadlightHourShare(true, 0.073f, 0.0f) == 0.0f &&
              Near(HeadlightHourShare(true, 0.054f, 0.0f), 0.5f, 1.0e-3f) && HeadlightHourShare(true, 0.5f, 1.0f) == 1.0f,
          "share of the lamps by the sun");

    printf("headlights_test: %d checks, %d failures\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
