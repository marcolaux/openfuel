// Shadow slices against the matrices of the retail trace (gShadowMatrices of four frames).
#include <math.h>
#include <algorithm>
#include <stdio.h>

#include "fuelgx/retail_shadow.h"
#include "fuelgx/world_lod.h"

using namespace fuelgx;

namespace
{
int g_checks = 0, g_failures = 0;
#define CHECK(c)                                                       \
    do                                                                 \
    {                                                                  \
        ++g_checks;                                                    \
        if (!(c))                                                      \
        {                                                              \
            ++g_failures;                                              \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);        \
        }                                                              \
    } while (0)

struct Frame
{
    const char* name;
    float axes[9]; // camera right, up, forward
    float proj[2];
    float slices[4][12]; // three rows of each matrix
};
const Frame kFrames[] = {
    {"spawn",
     {-0.2197836f, -1.868612e-09f, 0.9755487f, 0.2663853f, 0.9619965f, 0.06001456f, 0.9384743f, -0.2730621f, 0.211431f},
     {1.088499f, 1.676046f},
     {{-0.03011475f, 0.001517011f, 0.005344424f, 0.4069787f, 0.001208092f, -0.007451377f, 0.008922421f, -0.003236588f, 1.490892e-05f, 7.688029e-05f, 6.218635e-05f, 7.660547e-06f},
      {-0.006476291f, 0.0003262389f, 0.001149339f, 0.4114097f, 0.0002705592f, -0.001668779f, 0.001998228f, 0.2428797f, 1.490892e-05f, 7.688029e-05f, 6.218635e-05f, -3.568467e-05f},
      {-0.001593445f, 8.015153e-05f, 0.0002823736f, 0.4115421f, 6.679486e-05f, -0.0004127694f, 0.0004940902f, 0.4916247f, 1.488983e-05f, 7.686921e-05f, 6.220463e-05f, -0.000196083f},
      {-0.0003137025f, 1.579101e-05f, 5.563168e-05f, 0.4114777f, 1.300274e-05f, -8.027602e-05f, 9.610771e-05f, 0.7446506f, 1.489937e-05f, 7.687475e-05f, 6.21955e-05f, -0.000821679f}}},
    {"south",
     {-0.9999999f, 3.656482e-09f, 1.029749e-09f, 3.798715e-09f, 0.9625574f, 0.2710781f, 6.502297e-17f, -0.2710781f, 0.9625574f},
     {1.088469f, 1.676f},
     {{-0.02600091f, -0.007850087f, -0.02787448f, 0.9883097f, -0.004678682f, -0.004767296f, 0.005706785f, 0.02524872f, -5.196699e-05f, 8.153915e-05f, 2.551076e-05f, 0.001250547f},
      {-0.005590756f, -0.00168948f, -0.00599909f, 0.9654216f, -0.001006082f, -0.001025358f, 0.001226366f, 0.2800797f, -5.199897e-05f, 8.152174e-05f, 2.550121e-05f, 0.005505831f},
      {-0.001375599f, -0.0004155184f, -0.001475443f, 0.9652539f, -0.0002475379f, -0.0002522554f, 0.0003018276f, 0.5300461f, -5.198411e-05f, 8.152983e-05f, 2.550564e-05f, 0.02234316f},
      {-0.0002708428f, -8.177174e-05f, -0.0002903591f, 0.9650633f, -4.873627e-05f, -4.965933e-05f, 5.944568e-05f, 0.7800091f, -5.196699e-05f, 8.153915e-05f, 2.551076e-05f, 0.1134238f}}},
    {"north",
     {0.9999995f, -4.251945e-09f, -0.001033591f, -0.0001831376f, 0.9841767f, -0.1771898f, -0.001017236f, -0.1771899f, -0.9841762f},
     {1.08849f, 1.676032f},
     {{0.0234164f, 0.005862731f, 0.03256373f, -0.007040682f, 0.004010017f, -0.005797124f, -0.001839875f, 0.1573229f, 6.027395e-05f, 5.880935e-05f, -5.393062e-05f, 0.002537005f},
      {0.005147706f, 0.001290201f, 0.007166245f, -0.004871315f, 0.000862335f, -0.001246746f, -0.0003949761f, 0.4057355f, 6.031042e-05f, 5.879303e-05f, -5.390762e-05f, 0.01120075f},
      {0.001270322f, 0.0003182255f, 0.001767539f, -0.007524252f, 0.0002121659f, -0.0003067329f, -9.725879e-05f, 0.655759f, 6.029291e-05f, 5.880086e-05f, -5.391866e-05f, 0.0454942f},
      {0.0002485107f, 6.221927e-05f, 0.0003455884f, -0.0009515312f, 4.177101e-05f, -6.038671e-05f, -1.916536e-05f, 0.9057866f, 6.027395e-05f, 5.880935e-05f, -5.393062e-05f, 0.2310388f}}},
    {"west",
     {-2.743837e-10f, 1.073232e-09f, -0.9999999f, -0.2476944f, 0.9688382f, 1.107751e-09f, -0.9688382f, -0.2476944f, 2.851372e-18f},
     {1.088471f, 1.676003f},
     {{0.02820141f, -0.004461895f, -0.01745237f, 0.805904f, -0.002989524f, -0.007368246f, -0.002947018f, 0.1766957f, -4.068129e-05f, 4.767275e-05f, -7.792524e-05f, 0.002525679f},
      {0.006065121f, -0.0009590819f, -0.003751378f, 0.7912158f, -0.0006426533f, -0.001584962f, -0.0006338102f, 0.4242432f, -4.06708e-05f, 4.765804e-05f, -7.793971e-05f, 0.01115004f},
      {0.001492138f, -0.0002360791f, -0.0009234059f, 0.7913637f, -0.0001581759f, -0.0003898543f, -0.0001559269f, 0.6742396f, -4.068129e-05f, 4.767275e-05f, -7.792524e-05f, 0.04528972f},
      {0.0002937974f, -4.642769e-05f, -0.0001815985f, 0.791046f, -3.111326e-05f, -7.679509e-05f, -3.070276e-05f, 0.9242465f, -4.065784e-05f, 4.763987e-05f, -7.795757e-05f, 0.229987f}}},
};

Mat4 CameraOf(const Frame& f, const Vec3f& eye)
{
    Mat4 m = {};
    for (int r = 0; r < 3; ++r)
        for (int c = 0; c < 3; ++c)
            m.m[r * 4 + c] = f.axes[r * 3 + c];
    m.m[12] = eye.x;
    m.m[13] = eye.y;
    m.m[14] = eye.z;
    m.m[15] = 1.0f;
    return m;
}

Mat4 ProjectionOf(const Frame& f)
{
    Mat4 p = {};
    p.m[0] = f.proj[0];
    p.m[5] = f.proj[1];
    return p;
}

void TestTrace()
{
    for (const Frame& f : kFrames)
    {
        const Mat4 camera = CameraOf(f, {100.0f, 20.0f, -30.0f});
        for (uint32_t n = 0u; n < kShadowSliceCount; ++n)
        {
            const float* want = f.slices[n];
            // The depth row is 1e-4 x the light direction in camera space.
            Vec3f l = {0.0f, 0.0f, 0.0f};
            for (int k = 0; k < 3; ++k)
            {
                l.x += want[8 + k] * 1e4f * f.axes[k * 3];
                l.y += want[8 + k] * 1e4f * f.axes[k * 3 + 1];
                l.z += want[8 + k] * 1e4f * f.axes[k * 3 + 2];
            }
            RetailShadowSlice s;
            FitRetailShadowSlice(n, camera, ProjectionOf(f), l, &s);
            float rows[3][4];
            RetailShadowViewToAtlas(s, n, camera, rows);
            // Direct3D 9 puts texel centres on whole pixels: half a texel of 1024 x 4096 is added there, not here.
            rows[0][3] += 0.5f / 1024.0f;
            rows[1][3] += 0.5f / 4096.0f;
            const float reach = kShadowSplits[n + 1u];
            for (int i = 0; i < 3; ++i)
                for (int k = 0; k < 4; ++k)
                {
                    const float err = fabsf(rows[i][k] - want[i * 4 + k]) * (k < 3 ? reach : 1.0f);
                    const float limit = (i == 0) ? 1e-3f : (i == 1) ? 3e-4f : 1e-4f * (0.01f + 1e-3f * reach);
                    if (err > limit)
                        printf("%s slice %u row %d col %d: %g, trace %g\n", f.name, n, i, k, rows[i][k], want[i * 4 + k]);
                    CHECK(err <= limit);
                }
        }
    }
}

// The caster camera and the receiver matrix must agree, also after the main camera has moved on.
void TestCasterMatchesReceiver()
{
    const Frame& f = kFrames[0];
    RetailShadows shadows;
    const Vec3f l = {0.42f, 0.80f, -0.428f};
    const Mat4 first = CameraOf(f, {100.0f, 20.0f, -30.0f});
    CHECK(StepRetailShadows(&shadows, first, ProjectionOf(f), l) == 0xFu);
    const Mat4 moved = CameraOf(kFrames[1], {103.0f, 20.5f, -28.0f});
    for (uint32_t n = 0u; n < kShadowSliceCount; ++n)
    {
        const RetailShadowSlice& s = shadows.slices[n];
        Mat4 cam, proj;
        RetailShadowCamera(s, &cam, &proj);
        const Vec3f p = {106.0f, 19.0f, -27.0f};
        const float d[3] = {p.x - cam.m[12], p.y - cam.m[13], p.z - cam.m[14]};
        float v[3];
        for (int i = 0; i < 3; ++i)
            v[i] = d[0] * cam.m[i * 4] + d[1] * cam.m[i * 4 + 1] + d[2] * cam.m[i * 4 + 2];
        const float u = 0.5f + 0.5f * v[0] * proj.m[0];
        const float w = (0.5f - 0.5f * v[1] * proj.m[5] + static_cast<float>(n)) / 4.0f;
        const float stored = 2.0f * (v[2] * proj.m[10] + proj.m[14]) - 1.0f; // clip fix-up z' = 2z - w
        float rows[3][4];
        RetailShadowViewToAtlas(s, n, moved, rows);
        const float e[3] = {p.x - moved.m[12], p.y - moved.m[13], p.z - moved.m[14]};
        float c[3];
        for (int i = 0; i < 3; ++i)
            c[i] = e[0] * moved.m[i * 4] + e[1] * moved.m[i * 4 + 1] + e[2] * moved.m[i * 4 + 2];
        float got[3];
        for (int i = 0; i < 3; ++i)
            got[i] = rows[i][0] * c[0] + rows[i][1] * c[1] + rows[i][2] * c[2] + rows[i][3];
        CHECK(fabsf(got[0] - u) < 2e-4f);
        CHECK(fabsf(got[1] - w) < 1e-4f);
        CHECK(fabsf(got[2] - stored) < 1e-6f);
        CHECK(stored > 0.0f && stored < 1.0f);
    }
}

void TestRotation()
{
    const Mat4 cam = CameraOf(kFrames[0], {0.0f, 0.0f, 0.0f});
    const Mat4 proj = ProjectionOf(kFrames[0]);
    RetailShadows s;
    CHECK(StepRetailShadows(&s, cam, proj, {0.0f, 1.0f, 0.2f}) == 0xFu);
    CHECK(StepRetailShadows(&s, cam, proj, {0.0f, 1.0f, 0.2f}) == 0x5u);
    CHECK(StepRetailShadows(&s, cam, proj, {0.0f, 1.0f, 0.2f}) == 0x9u);
    CHECK(StepRetailShadows(&s, cam, proj, {0.0f, 1.0f, 0.2f}) == 0x3u);
}

void TestRange()
{
    const Mat4 cam = CameraOf(kFrames[0], {0.0f, 0.0f, 0.0f});
    const Mat4 proj = ProjectionOf(kFrames[0]);
    const Vec3f l = {0.0f, 1.0f, 0.2f};
    RetailShadows s;
    CHECK(StepRetailShadows(&s, cam, proj, l, 3u) == 0x7u);
    CHECK(!s.slices[3].valid);
    CHECK(StepRetailShadows(&s, cam, proj, l, 3u) == 0x5u);
    CHECK(StepRetailShadows(&s, cam, proj, l, 3u) == 0x3u);
    CHECK(StepRetailShadows(&s, cam, proj, l, 1u) == 0x1u);
    CHECK(!s.slices[1].valid);
    CHECK((StepRetailShadows(&s, cam, proj, l, 4u) & 0xFu) == 0xFu); // the others come back at once

    RetailShadows seldom;
    CHECK(StepRetailShadows(&seldom, cam, proj, l, 4u, 3u) == 0xFu);
    CHECK(StepRetailShadows(&seldom, cam, proj, l, 4u, 3u) == 0x1u);
    CHECK(StepRetailShadows(&seldom, cam, proj, l, 4u, 3u) == 0x1u);
    CHECK(StepRetailShadows(&seldom, cam, proj, l, 4u, 3u) == 0x5u);
    CHECK(StepRetailShadows(&seldom, cam, proj, l, 4u, 3u) == 0x1u);

    float d[4];
    RetailShadowSliceDistances(4u, d);
    CHECK(d[0] == 17.5f && d[1] == 77.5f && d[2] == 315.0f && d[3] == 1600.0f);
    CHECK(ShadowSlicesWithLand(0xFu, true, false) == 0xFu);  // plants and ground cast in every slice
    CHECK(ShadowSlicesWithLand(0x3u, false, false) == 0x2u); // ground in the cheaper presets (`landnear` 1): not in the nearest
    CHECK(ShadowSlicesWithLand(0x3u, true, true) == 0x1u);   // the far slice of `farslice` is for objects
    CHECK(ShadowSlicesWithLand(0x3u, false, true) == 0u);
    for (uint32_t count = 1u; count < kShadowSliceCount; ++count)
    {
        RetailShadowSliceDistances(count, d);
        CHECK(d[3] == kShadowSplits[count]);                     // shadows end at the range
        CHECK(fabsf(d[2] + 0.5f * (d[3] - d[2]) - 0.75f * d[3]) < 1e-3f); // and fade over its last quarter
        CHECK(d[0] == 17.5f && d[1] == 77.5f);
    }
}

// Slice 0 on its grid: covers what the fitted one covers, and a point of the ground keeps its place within a texel pair while
// the camera drives and turns and the light creeps on with the clock.
void TestGrid(uint32_t maxRows)
{
    Mat4 proj = {}; // the port's picture, 960 x 544
    proj.m[0] = 1.0f / 0.597f;
    proj.m[5] = 1.0f / 0.338f;
    for (const float height : {0.9f, 0.6f, 0.42f, 0.29f}) // sine of the sun's height
    {
        RetailShadowGrid grid;
        const float flat = sqrtf(1.0f - height * height);
        float lastX = 0.0f, lastY = 0.0f, lastTexelX = 0.0f, lastTexelY = 0.0f, worst = 0.0f;
        uint32_t resized = 0u, fewest = 9999u, most = 0u;
        const Vec3f p = {-41000.0f, 700.0f, 32000.0f}; // far from the origin, as the maps are
        for (int i = 0; i < 600; ++i)
        {
            const float yaw = 0.004f * static_cast<float>(i), at = 0.1f * static_cast<float>(i), sun = 1.0f + 2e-6f * static_cast<float>(i);
            Mat4 cam = {};
            const float c = cosf(yaw), s = sinf(yaw), rows[4][3] = {{c, 0.0f, -s}, {0.0f, 1.0f, 0.0f}, {s, 0.0f, c}, {p.x + at, p.y + 2.0f, p.z - 0.5f * at}};
            for (int r = 0; r < 4; ++r)
                for (int k = 0; k < 3; ++k)
                    cam.m[r * 4 + k] = rows[r][k];
            cam.m[15] = 1.0f;
            RetailShadowSlice fitted;
            FitRetailShadowSlice(0u, cam, proj, {flat * cosf(sun), height, flat * sinf(sun)}, &fitted);
            RetailShadowSlice laid = fitted;
            SnapRetailShadowSlice(&laid, &grid, 0.042f, maxRows);
            CHECK(laid.minX <= fitted.minX && laid.minX + laid.width >= fitted.minX + fitted.width);
            CHECK(laid.maxY >= fitted.maxY && laid.maxY - laid.height <= fitted.maxY - fitted.height);
            CHECK(laid.rows <= maxRows && laid.rows % 16u == 0u && laid.minDepth == fitted.minDepth);
            // A point 5.2 m under the camera, 6 m ahead and 2 m to the side lies on the floor plane.
            {
                float full[3][4], floorPlane[8];
                RetailShadowViewToAtlas(laid, 0u, cam, full);
                const float* w = cam.m;
                const Vec3f under = {w[12] - 2.2f * w[4] + 5.0f * w[8], w[13] - 2.2f * w[5] + 5.0f * w[9], w[14] - 2.2f * w[6] + 5.0f * w[10]};
                RetailShadowFloor(laid, under, {w[4], w[5], w[6]}, floorPlane);
                float at3[3];
                for (int k = 0; k < 3; ++k)
                    at3[k] = full[k][0] * 2.0f - full[k][1] * 5.2f + full[k][2] * 6.0f + full[k][3];
                CHECK(fabsf(floorPlane[0] * at3[0] + floorPlane[1] * 2.0f * at3[1] + floorPlane[2] - at3[2]) < 2e-6f);
                float atCar[2];
                for (int k = 0; k < 2; ++k)
                    atCar[k] = -full[k][1] * 2.2f + full[k][2] * 5.0f + full[k][3];
                CHECK(fabsf(floorPlane[4] - atCar[0]) < 1e-4f && fabsf(floorPlane[5] - 2.0f * atCar[1]) < 1e-4f);
                float soft[4];
                RetailShadowSoftRow(full, floorPlane, soft); // 2.2 m under the camera is 0
                CHECK(fabsf(soft[0] * 2.0f - soft[1] * 2.2f + soft[2] * 6.0f + soft[3]) < 0.02f);
            }
            fewest = std::min(fewest, laid.rows);
            most = std::max(most, laid.rows);
            // Where a point near the camera lies, in pairs of texels
            float m[3][4];
            RetailShadowViewToAtlas(laid, 0u, cam, m);
            const Vec3f d = {p.x + 30.0f - cam.m[12], p.y - cam.m[13], p.z - 15.0f - cam.m[14]};
            float view[3];
            for (int k = 0; k < 3; ++k)
                view[k] = d.x * cam.m[k * 4] + d.y * cam.m[k * 4 + 1] + d.z * cam.m[k * 4 + 2];
            const float x = 256.0f * (m[0][0] * view[0] + m[0][1] * view[1] + m[0][2] * view[2] + m[0][3]),
                        y = 1024.0f * (m[1][0] * view[0] + m[1][1] * view[1] + m[1][2] * view[2] + m[1][3]);
            const bool same = fabsf(grid.texelX - lastTexelX) < 1e-4f * grid.texelX && fabsf(grid.texelY - lastTexelY) < 1e-4f * grid.texelY;
            if (i > 0 && same)
                worst = fmaxf(worst, fmaxf(fabsf(x - lastX - roundf(x - lastX)), fabsf(y - lastY - roundf(y - lastY))));
            resized += i > 0 && !same ? 1u : 0u;
            lastX = x;
            lastY = y;
            lastTexelX = grid.texelX;
            lastTexelY = grid.texelY;
        }
        printf("sun %.2f: texel %.1f x %.1f cm of ground, rows %u to %u, moves by %.3f of a pair, resized %u\n", static_cast<double>(height),
               static_cast<double>(100.0f * grid.texelX), static_cast<double>(100.0f * grid.texelY / height), fewest, most,
               static_cast<double>(worst), resized);
        CHECK(worst < 0.1f);
        CHECK(resized <= 6u); // only while the first turns under a low sun ask for more
    }
}

// Every point the camera sees up to the end of the slice lies inside the outline, two texels and more from its edge.
void TestOutline()
{
    Mat4 proj = {};
    proj.m[0] = 1.0f / 0.97f; // the wide view at speed
    proj.m[5] = 1.0f / 0.55f;
    float least = 1.0f, most = 0.0f, sum = 0.0f;
    uint32_t views = 0u, corners = 0u;
    for (const float height : {0.95f, 0.6f, 0.3f})
        for (int i = 0; i < 72; ++i, ++views)
        {
            const float yaw = 0.0873f * static_cast<float>(i), pitch = 0.02f * static_cast<float>(i % 30) - 0.3f;
            const float c = cosf(yaw), s = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch), flat = sqrtf(1.0f - height * height);
            const float rows[4][3] = {{c, 0.0f, -s}, {-s * sp, cp, -c * sp}, {s * cp, sp, c * cp}, {-41000.0f, 700.0f, 32000.0f}};
            Mat4 cam = {};
            for (int r = 0; r < 4; ++r)
                for (int k = 0; k < 3; ++k)
                    cam.m[r * 4 + k] = rows[r][k];
            cam.m[15] = 1.0f;
            RetailShadowSlice slice;
            RetailShadowGrid grid;
            FitRetailShadowSlice(0u, cam, proj, {flat, height, 0.0f}, &slice);
            SnapRetailShadowSlice(&slice, &grid, 0.042f, 512u);
            float at[kMaxShadowOutline][2], m[3][4];
            const uint32_t n = RetailShadowOutline(slice, cam, proj, at);
            CHECK(n >= 4u && n < kMaxShadowOutline);
            corners = std::max(corners, n);
            const float used = static_cast<float>(slice.rows) / 1024.0f;
            float area = 0.0f;
            for (uint32_t k = 0u; k < n; ++k)
            {
                const float *a = at[k], *b = at[(k + 1u) % n];
                // The eye itself may lie outside: the slice begins a metre before it.
                CHECK(a[0] >= -0.08f && a[0] <= 1.08f && a[1] >= -0.08f && a[1] <= used + 0.08f);
                area += 0.5f * (a[0] * b[1] - b[0] * a[1]);
            }
            area = fabsf(area) / used;
            least = fminf(least, area);
            most = fmaxf(most, area);
            sum += area;
            RetailShadowViewToAtlas(slice, 0u, cam, m);
            for (int p = 0; p < 200; ++p)
            {
                const float z = 1.0f + 16.5f * static_cast<float>(p % 8) / 7.0f, x = 0.97f * z * (static_cast<float>(p % 5) * 0.5f - 1.0f),
                            y = 0.55f * z * (static_cast<float>(p / 40) * 0.5f - 1.0f);
                const float u = m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3], v = 2.0f * (m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3]);
                for (uint32_t k = 0u; k < n; ++k)
                {
                    const float *a = at[k], *b = at[(k + 1u) % n], dx = 512.0f * (b[0] - a[0]), dy = 1024.0f * (b[1] - a[1]);
                    const float inside = (dx * 1024.0f * (v - a[1]) - dy * 512.0f * (u - a[0])) / sqrtf(dx * dx + dy * dy);
                    CHECK(inside > 2.0f);
                }
            }
        }
    printf("outline of the view: %.2f of the slice (%.2f to %.2f), up to %u corners\n", static_cast<double>(sum / static_cast<float>(views)),
           static_cast<double>(least), static_cast<double>(most), corners);
}

// Inside the mask lies the shadow of every point that the camera sees up to the end of the slice above the lowest ground, and no caster that
// throws a shadow on such a point is left out.
void TestMask()
{
    Mat4 proj = {};
    proj.m[0] = 1.0f / 0.97f;
    proj.m[5] = 1.0f / 0.55f;
    proj.m[10] = proj.m[11] = 1.0f;
    float whole = 0.0f, above = 0.0f;
    uint32_t views = 0u, corners = 0u, points = 0u, out = 0u, others = 0u;
    for (const float height : {0.95f, 0.6f, 0.4f, 0.3f})
        for (int i = 0; i < 72; ++i, ++views)
        {
            const float yaw = 0.0873f * static_cast<float>(i), pitch = 0.02f * static_cast<float>(i % 30) - 0.4f;
            const float c = cosf(yaw), s = sinf(yaw), cp = cosf(pitch), sp = sinf(pitch), flat = sqrtf(1.0f - height * height);
            const float rows[4][3] = {{c, 0.0f, -s}, {-s * sp, cp, -c * sp}, {s * cp, sp, c * cp}, {-41000.0f, 700.0f, 32000.0f}};
            Mat4 cam = {};
            for (int r = 0; r < 4; ++r)
                for (int k = 0; k < 3; ++k)
                    cam.m[r * 4 + k] = rows[r][k];
            cam.m[15] = 1.0f;
            RetailShadowSlice slice;
            RetailShadowGrid grid;
            const Vec3f toLight = {flat, height, 0.0f};
            FitRetailShadowSlice(0u, cam, proj, toLight, &slice);
            SnapRetailShadowSlice(&slice, &grid, 0.042f, 512u);
            float at[kMaxShadowMask][2], all[kMaxShadowMask][2], m[3][4];
            const float lowest = 700.0f - 3.0f;
            const uint32_t n = RetailShadowMask(slice, cam, proj, lowest, at);
            CHECK(n >= 4u);
            corners = std::max(corners, n);
            const auto area = [](const float (*p)[2], uint32_t count) {
                float sum = 0.0f;
                for (uint32_t k = 0u; k < count; ++k)
                    sum += 0.5f * (p[k][0] * p[(k + 1u) % count][1] - p[(k + 1u) % count][0] * p[k][1]);
                return fabsf(sum);
            };
            const uint32_t nAll = RetailShadowMask(slice, cam, proj, -INFINITY, all);
            whole += area(all, nAll);
            above += area(at, n);
            const WorldCullView mainView = MakeWorldCullView(cam, proj, 544.0f);
            WorldCullView view = {};
            SetShadowReceivers(&view, mainView, toLight, 0.0f, 17.5f, 1.0f);
            WorldCullView before = view;
            AddShadowMaskPlanes(slice, at, n, &view);
            CHECK(view.receiverCount >= before.receiverCount + 4u);
            RetailShadowViewToAtlas(slice, 0u, cam, m);
            for (int p = 0; p < 200; ++p)
            {
                const float z = 1.0f + 16.5f * static_cast<float>(p % 8) / 7.0f, x = 0.97f * z * (static_cast<float>(p % 5) * 0.5f - 1.0f),
                            y = 0.55f * z * (static_cast<float>(p / 40) * 0.5f - 1.0f);
                const Vec3f w = {rows[3][0] + rows[0][0] * x + rows[1][0] * y + rows[2][0] * z, rows[3][1] + rows[1][1] * y + rows[2][1] * z,
                                 rows[3][2] + rows[0][2] * x + rows[1][2] * y + rows[2][2] * z};
                const Vec3f caster = {w.x + toLight.x * 60.0f, w.y + toLight.y * 60.0f, w.z};
                if (w.y < lowest)
                    continue;
                ++points;
                CHECK(ShadowReaches(view, caster, 0.05f));
                const float u = m[0][0] * x + m[0][1] * y + m[0][2] * z + m[0][3], v = 2.0f * (m[1][0] * x + m[1][1] * y + m[1][2] * z + m[1][3]);
                for (uint32_t k = 0u; k < n; ++k)
                {
                    const float *a = at[k], *b = at[(k + 1u) % n], dx = 512.0f * (b[0] - a[0]), dy = 1024.0f * (b[1] - a[1]);
                    const float inside = (dx * 1024.0f * (v - a[1]) - dy * 512.0f * (u - a[0])) / sqrtf(dx * dx + dy * dy);
                    CHECK(inside > 6.0f);
                }
            }
            // Trees round about: some that reach the view's volume only below the ground are left out
            for (int t = 0; t < 400; ++t)
            {
                const Vec3f tree = {rows[3][0] + 10.0f * static_cast<float>(t % 20) - 100.0f, 698.0f, rows[3][2] + 10.0f * static_cast<float>(t / 20) - 100.0f};
                const bool now = ShadowReaches(view, tree, 5.0f), was = ShadowReaches(before, tree, 5.0f);
                CHECK(was || !now);
                others += was ? 1u : 0u;
                out += was && !now ? 1u : 0u;
            }
        }
    printf("mask: %.2f of the whole view's, up to %u corners, %u points inside, %u of %u trees left out\n", static_cast<double>(above / whole),
           corners, points, out, others);
    CHECK(above < 0.9f * whole);
    CHECK(points > 10000u && out > 0u);
}
} // namespace

int main()
{
    TestTrace();
    TestCasterMatchesReceiver();
    TestRotation();
    TestRange();
    for (const uint32_t rows : {2u * kShadowSliceTexels, kShadowSliceTexels})
        TestGrid(rows);
    TestOutline();
    TestMask();
    printf("retail_shadow_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
