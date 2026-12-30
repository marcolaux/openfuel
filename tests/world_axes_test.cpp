// tests/world_axes_test.cpp
//
// Host test of the one handedness convention (include/fuelgx/world_axes.h, docs/CONVENTIONS_CHECK.md section 10 "World handedness")
// and of its consumers: chase camera, steering sign, wheel sides, minimap and front-face winding.

#include <cmath>
#include <cstdio>
#include <vector>

#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/world_axes.h"
#include "retail_test_vehicle.h"

using namespace fuelgx;

namespace
{

const fuelgx::VehicleSpecEntry kCar = retail_test::CarSpec();

int g_failures = 0;

void Check(bool cond, const char* expr, int line)
{
    if (!cond)
    {
        std::fprintf(stderr, "FAIL [line %d]: %s\n", line, expr);
        ++g_failures;
    }
}

#define CHECK(expr) Check((expr), #expr, __LINE__)


bool Near(float a, float b, float eps = 1.0e-4f)
{
    return std::fabs(a - b) <= eps;
}

bool NearV(const Vec3f& a, const Vec3f& b, float eps = 1.0e-4f)
{
    return Near(a.x, b.x, eps) && Near(a.y, b.y, eps) && Near(a.z, b.z, eps);
}

// Row-vector transform to normalized device coordinates (+x right, +y up on screen).
Vec3f ToNdc(const Mat4& view, const Mat4& proj, const Vec3f& p, float* outW)
{
    float v[4];
    float c[4];
    for (int i = 0; i < 4; ++i)
        v[i] = p.x * view.m[i] + p.y * view.m[4 + i] + p.z * view.m[8 + i] + view.m[12 + i];
    for (int i = 0; i < 4; ++i)
        c[i] = v[0] * proj.m[i] + v[1] * proj.m[4 + i] + v[2] * proj.m[8 + i] + v[3] * proj.m[12 + i];
    *outW = c[3];
    return {c[0] / c[3], c[1] / c[3], c[2] / c[3]};
}

// D3DCULL_CCW keeps triangles that are clockwise on screen, i.e. negative signed area with +y up.
bool IsFrontFacing(const Mat4& view, const Mat4& proj, const Vec3f& a, const Vec3f& b, const Vec3f& c)
{
    float w = 0.0f;
    const Vec3f pa = ToNdc(view, proj, a, &w);
    const Vec3f pb = ToNdc(view, proj, b, &w);
    const Vec3f pc = ToNdc(view, proj, c, &w);
    return (pb.x - pa.x) * (pc.y - pa.y) - (pb.y - pa.y) * (pc.x - pa.x) < 0.0f;
}

void TestBasisMatchesRetailTrace()
{
    // First camp of the retail game (Direct3D trace): camera-to-world rows sent to SetViewMatrix.
    const axes::CameraBasis b = axes::MakeCameraBasis({0.9756307f, 0.0f, 0.219419f});
    CHECK(NearV(b.right, {-0.219419f, 0.0f, 0.9756307f}));
    CHECK(NearV(b.up, {0.0f, 1.0f, 0.0f}));
    // det(right, up, forward) = -1.
    CHECK(Near(axes::Dot(axes::Cross(b.right, b.up), b.forward), -1.0f));
}

void TestChaseCamera()
{
    const Vec3f eye = {100.0f, 20.0f, -50.0f};
    ChaseCameraState cam;
    SetFixedChaseCamera(&cam, eye, {eye.x, eye.y, eye.z + 10.0f}, 60.0f); // looks south
    float w = 0.0f;

    const Vec3f east = ToNdc(cam.viewMatrix, cam.projMatrix, {eye.x + 5.0f, eye.y, eye.z + 20.0f}, &w);
    CHECK(w > 0.0f && east.x < -0.05f); // east is left of centre when looking south
    const Vec3f west = ToNdc(cam.viewMatrix, cam.projMatrix, {eye.x - 5.0f, eye.y, eye.z + 20.0f}, &w);
    CHECK(w > 0.0f && west.x > 0.05f);
    const Vec3f above = ToNdc(cam.viewMatrix, cam.projMatrix, {eye.x, eye.y + 5.0f, eye.z + 20.0f}, &w);
    CHECK(above.y > 0.05f);

    SetFixedChaseCamera(&cam, eye, {eye.x, eye.y, eye.z - 10.0f}, 60.0f); // looks north
    const Vec3f eastN = ToNdc(cam.viewMatrix, cam.projMatrix, {eye.x + 5.0f, eye.y, eye.z - 20.0f}, &w);
    CHECK(w > 0.0f && eastN.x > 0.05f);

    // An upward ground triangle is front-facing when cross(b - a, c - a) points down, and only from above.
    SetFixedChaseCamera(&cam, eye, {eye.x + 3.0f, eye.y - 10.0f, eye.z + 10.0f}, 60.0f);
    const Vec3f a = {eye.x, 0.0f, eye.z + 15.0f};
    const Vec3f b = {eye.x + 4.0f, 0.0f, eye.z + 15.0f};
    const Vec3f c = {eye.x + 4.0f, 0.0f, eye.z + 19.0f};
    CHECK(axes::Cross({4.0f, 0.0f, 0.0f}, {4.0f, 0.0f, 4.0f}).y < 0.0f);
    CHECK(IsFrontFacing(cam.viewMatrix, cam.projMatrix, a, b, c));
    CHECK(!IsFrontFacing(cam.viewMatrix, cam.projMatrix, a, c, b));
}

void TestSteeringAndSides()
{
    platform::PadState pad;
    pad.held = platform::kPadR1 | platform::kPadRight;
    const VehicleInput right = BuildVehicleInputFromPad(pad);

    VehicleState st;
    InitVehicleState(&st, nullptr, {0.0f, 0.0f, 0.0f}, 0.0f, nullptr, nullptr); // faces south
    CHECK(NearV(st.left, {1.0f, 0.0f, 0.0f}));                                  // left of south = east
    for (int f = 0; f < 120; ++f)
        StepVehiclePhysicsWithSpec(&st, nullptr, &kCar, right, 1.0f / 60.0f, nullptr, nullptr);
    CHECK(st.headingRad < -0.1f);  // a right turn decreases the yaw
    CHECK(st.position.x < -0.5f);  // and goes west, which is right on screen
}

void TestMinimap()
{
    // Heading-up map: +x right, +y down on screen; the heading is the compass azimuth (north 0, east +pi/2).
    const float south = HudCompassAzimuth(0.0f, 1.0f);
    const float north = HudCompassAzimuth(0.0f, -1.0f);
    CHECK(HudRadarOffset(60.0f, 0.0f, south, 1.0f).x < -55.0f); // facing south: east is on the left
    CHECK(HudRadarOffset(60.0f, 0.0f, north, 1.0f).x > 55.0f);
    CHECK(HudRadarOffset(0.0f, -60.0f, south, 1.0f).y > 55.0f); // north is behind
    CHECK(HudRadarOffset(0.0f, -60.0f, north, 1.0f).y < -55.0f);
}

} // namespace

int main()
{
    TestBasisMatchesRetailTrace();
    TestChaseCamera();
    TestSteeringAndSides();
    TestMinimap();
    if (g_failures)
    {
        std::fprintf(stderr, "world_axes_test: %d failure(s)\n", g_failures);
        return 1;
    }
    std::printf("world_axes_test: all passed\n");
    return 0;
}
