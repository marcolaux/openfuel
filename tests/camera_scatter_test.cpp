// Host test of src/camera_scatter.* (no framework, no GXM / Vita SDK). Build and run: tools/run_host_tests.sh
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "camera_scatter.h"
#include "uniform_layout.h"

using namespace fuelgx;
using namespace fuelgx::camera;
using namespace fuelgx::uniform;

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)
#define CHECK_NEAR(a, b, eps)                                                \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        const double va = (a), vb = (b);                                     \
        if (fabs(va - vb) > (eps))                                           \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s = %.8g, expected %.8g (eps %g)\n",        \
                   __FILE__, __LINE__, #a, va, vb, (double)(eps));           \
        }                                                                    \
    } while (0)

static void PutF32(void* base, uint32_t off, float v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

static void PutI32(void* base, uint32_t off, int32_t v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

static void PutU32(void* base, uint32_t off, uint32_t v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

static float GetF32(const void* base, uint32_t off)
{
    float v = 0.0f;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

static int32_t GetI32(const void* base, uint32_t off)
{
    int32_t v = 0;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

static uint32_t GetU32(const void* base, uint32_t off)
{
    uint32_t v = 0;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

static const float* FindFragmentField(const float* packed, uint16_t recordOffset)
{
    for (int i = 0; i < kFragmentFieldCount; ++i)
        if (kFragmentFields[i].recordOffset == recordOffset)
            return packed + 4 * FragmentFieldPackedOffset(i);
    return nullptr;
}

// 0x00781000: 13-scalar getter across all indices + null/default handling.
static void TestCameraStateScalar()
{
    CHECK(CameraStateScalar(nullptr, 0) == 0.0f);

    uint8_t cs[kCameraStateBytes] = {};
    PutF32(cs, 0x0C, 0.45f);   // idx 4
    PutF32(cs, 0x10, 2.5f);    // idx 2 factor B
    PutF32(cs, 0x14, 3.25f);   // idx 3
    PutF32(cs, 0x18, 12.0f);   // idx 0 (and default)
    PutF32(cs, 0x1C, 800.0f);  // idx 1
    PutF32(cs, 0x20, 4.0f);    // idx 2 factor A -> 4.0 * 2.5 = 10.0
    PutF32(cs, 0x24, 500.0f);  // idx 5
    PutF32(cs, 0x28, 0.002f);  // idx 6
    PutF32(cs, 0x2C, 1200.0f); // idx 7
    PutF32(cs, 0x30, 0.001f);  // idx 8
    PutF32(cs, 0x34, 0.77f);   // idx 12
    PutF32(cs, 0x3C, 0.015f);  // idx 9
    PutF32(cs, 0x40, 25.0f);   // idx 10
    PutF32(cs, 0x44, 150.0f);  // idx 11

    CHECK_NEAR(CameraStateScalar(cs, 0), 12.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 1), 800.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 2), 10.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 3), 3.25f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 4), 0.45f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 5), 500.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 6), 0.002f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 7), 1200.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 8), 0.001f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 9), 0.015f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 10), 25.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 11), 150.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 12), 0.77f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, -1), 12.0f, 1e-6);
    CHECK_NEAR(CameraStateScalar(cs, 99), 12.0f, 1e-6);
}

static void TestSaturationCurveAndNormalize()
{
    CHECK_NEAR(SaturationCurve(0.0), 0.0, 1e-12);
    CHECK_NEAR(SaturationCurve(1.0), 1.0, 1e-12);
    CHECK_NEAR(SaturationCurve(-1.0), -1.0, 1e-12);
    CHECK_NEAR(SaturationCurve(0.5), 1.0 - 1.0 / 256.0, 1e-12);
    CHECK_NEAR(SaturationCurve(-0.5), -(1.0 - 1.0 / 256.0), 1e-12);
    CHECK_NEAR(SaturationCurve(0.25), -SaturationCurve(-0.25), 1e-12);

    CHECK(!NormalizeVec3ToLength(nullptr, 1.0f));
    Vec3f tiny = {5e-4f, 0.0f, 0.0f}; // lenSq = 2.5e-7 < 1e-6
    CHECK(!NormalizeVec3ToLength(&tiny, 2.0f));
    CHECK_NEAR(tiny.x, 5e-4f, 1e-9);

    Vec3f v = {3.0f, 4.0f, 12.0f}; // |v| = 13
    CHECK(NormalizeVec3ToLength(&v, 2.6f));
    CHECK_NEAR(v.x, 0.6f, 1e-6);
    CHECK_NEAR(v.y, 0.8f, 1e-6);
    CHECK_NEAR(v.z, 2.4f, 1e-6);
}

// 0x007813D0: optical depth integral (shallow kc == 0 vs steep upward kc in (0, 1] and height-band clip [s10, s11]).
static void TestCameraOpticalDepth()
{
    CHECK(CameraOpticalDepth(nullptr, {0, 0, 0}, {1, 1, 1}) == 0.0f);

    uint8_t cs[kCameraStateBytes] = {};
    PutF32(cs, 0x24, 100.0f); // s5: layer-1 ceiling
    PutF32(cs, 0x28, 0.02f);  // s6: layer-1 density
    PutF32(cs, 0x2C, 200.0f); // s7: layer-2 ceiling
    PutF32(cs, 0x30, 0.01f);  // s8: layer-2 density
    PutF32(cs, 0x3C, 0.05f);  // s9: vertical haze density
    PutF32(cs, 0x40, 40.0f);  // s10: haze band floor
    PutF32(cs, 0x44, 100.0f); // s11: haze band ceiling

    // Shallow segment: a=(0, 20, 0) -> b=(100, 40, 0). dy = 20, len = sqrt(10400) = 101.98039, ny = 0.196116 < 0.5 -> kc = 0.
    // hi = 40, lo = 20 -> n4 = 0.4, n8 = 0.2 (both < 1, d1 = 0.2 > inv5 = 0.01 -> f = 1, t = 1 - 0.3 = 0.7).
    // y0 = 0.2, y1 = 0.1 (d2 = 0.1 > inv5 = 0.01 -> g = 1, v = 1 - 0.15 = 0.85).
    // a1 = 0.02 * 0.7 = 0.014, a2 = 0.01 * 0.85 = 0.0085 -> w = 0.0225 * len.
    const Vec3f a = {0.0f, 20.0f, 0.0f};
    const Vec3f b = {100.0f, 40.0f, 0.0f};
    const float lenShallow = sqrtf(100.0f * 100.0f + 20.0f * 20.0f);
    const float odShallow = CameraOpticalDepth(cs, a, b);
    CHECK_NEAR(odShallow, 0.0225f * lenShallow, 1e-5);
    // Reversing (b -> a) gives dy = -20 -> ny < 0 -> kc still 0, same hi/lo/len -> identical optical depth.
    CHECK_NEAR(CameraOpticalDepth(cs, b, a), odShallow, 1e-5);

    // Pure vertical upward segment: p0=(0, 20, 0) -> p1=(0, 120, 0).
    // len = 100, ny = 1.0 -> k = 0.5 * 4.83091736 = 2.4154587 -> clamped kc = 1.0.
    // Band [40, 100] inside [20, 120]: z1 = 100, z2 = 40 -> len2 = ((100 - 40) / 100) * 100 = 60.
    // Layer 1 (s5 = 100): n4 = 1.2 (clamped m14 = 1.0), n8 = 0.2 -> f = (1.0 - 0.2) / (1.2 - 0.2) = 0.8,
    //   t = 1.0 - (0.2 + 1.0) * 0.5 = 0.4 -> a1 = 0.02 * 0.4 * 0.8 = 0.0064.
    // Layer 2 (s7 = 200): y0 = 0.6, y1 = 0.1 -> g = 1.0, v = 1.0 - 0.35 = 0.65 -> a2 = 0.01 * 0.65 = 0.0065.
    // w = (0.0064 + 0.0065) * 100 = 1.29; haze = 0.05 * 1.0 * 60 = 3.0 -> total = 4.29.
    const float odUp = CameraOpticalDepth(cs, {0.0f, 20.0f, 0.0f}, {0.0f, 120.0f, 0.0f});
    CHECK_NEAR(odUp, 4.29f, 1e-4);
    // Downward along same vertical segment has ny = -1 -> kc = 0 -> total = w = 1.29.
    const float odDown = CameraOpticalDepth(cs, {0.0f, 120.0f, 0.0f}, {0.0f, 20.0f, 0.0f});
    CHECK_NEAR(odDown, 1.29f, 1e-4);
}

// 0x007816C0 + 0x0077A0F0: 11-vec4 ScatterConstant_Z packing into slot 4 (c6..c16) and fragment field 0x23C.
static void FillSampleCameraState(uint8_t cs[kCameraStateBytes])
{
    memset(cs, 0, kCameraStateBytes);
    PutF32(cs, 0x00, 10.0f);  // camOrigin.x
    PutF32(cs, 0x04, 50.0f);  // camOrigin.y
    PutF32(cs, 0x08, -30.0f); // camOrigin.z
    PutF32(cs, 0x0C, 0.3f);   // s4
    PutF32(cs, 0x10, 2.0f);   // s2 factor B
    PutF32(cs, 0x14, 1.5f);   // s3
    PutF32(cs, 0x18, 0.5f);   // s0 (nearScale)
    PutF32(cs, 0x1C, 100.0f); // s1 (farScale)
    PutF32(cs, 0x20, 3.5f);   // s2 factor A -> s2 = 7.0
    PutF32(cs, 0x24, 200.0f); // s5
    PutF32(cs, 0x28, 0.01f);  // s6
    PutF32(cs, 0x2C, 400.0f); // s7
    PutF32(cs, 0x30, 0.005f); // s8
    PutF32(cs, 0x34, 0.85f);  // s12
    PutF32(cs, 0x3C, 0.02f);  // s9
    PutF32(cs, 0x40, 10.0f);  // s10
    PutF32(cs, 0x44, 300.0f); // s11

    // 4 frustum rays at +0x48..+0x74 (2 near-group, 2 far-group).
    const float rays[12] = {
        -1.0f,  1.0f, 1.0f, // +0x48..+0x50 (scaled by s0 = 0.5 -> -0.5, 0.5, 0.5)
         1.0f,  1.0f, 1.0f, // +0x54..+0x5C (scaled by s0 = 0.5 ->  0.5, 0.5, 0.5)
         0.2f,  0.3f, 1.0f, // +0x60..+0x68 (scaled by s1 = 100 -> 20.0, 30.0, 100.0)
        -0.2f, -0.3f, 1.0f, // +0x6C..+0x74 (scaled by s1 = 100 -> -20.0, -30.0, 100.0)
    };
    memcpy(cs + 0x48, rays, sizeof(rays));
}

static void TestScatterUpdateAndSlot4()
{
    CHECK(UpdateCameraScatterState(nullptr, {0, 0, 0}) == nullptr);

    uint8_t orig[kCameraStateBytes];
    FillSampleCameraState(orig);
    uint8_t mut[kCameraStateBytes];
    memcpy(mut, orig, sizeof(orig));

    const Vec3f pos = {7.0f, 10.0f, -6.0f}; // camOrigin - pos = (3, 40, -24)
    float* ret = UpdateCameraScatterState(mut, pos);
    CHECK(ret == reinterpret_cast<float*>(mut + 0x78));

    const float log2e = static_cast<float>(1.0 / log(2.0));
    // Near/far scaled vectors (+0xA8..+0xE4).
    CHECK_NEAR(GetF32(mut, 0xA8), -0.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xAC), 0.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xB0), 0.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xB4), 1.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xC8), 20.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xCC), 0.3f * 100.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xD0), 100.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xD4), 1.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xD8), -20.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xDC), -0.3f * 100.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xE0), 100.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xE4), 1.0f, 1e-6);

    // Sums (+0xE8..+0xF4) and reciprocals (+0xF8..+0x104): e8 = 19.5, ec = 30.5, f0 = 100.5, f4 = 2.0.
    CHECK_NEAR(GetF32(mut, 0xE8), 19.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xEC), 0.3f * 100.0f + 0.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xF0), 100.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xF4), 2.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xF8), 1.0f / 19.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xFC), 1.0f / 30.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x100), 1.0f / 100.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x104), 100000.0f, 1e-3);

    // Phase constants (+0x108..+0x114) for s4 = 0.3, s9 = 0.02.
    CHECK_NEAR(GetF32(mut, 0x108), 0.91f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x10C), 1.3f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x110), 0.6f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x114), 0.02f, 1e-6);

    // Header vec4s (+0x78..+0xA4) and direction (+0x118..+0x124).
    const float u = GetF32(mut, 0x78);
    CHECK(u >= 0.1f && u <= 1.0f);
    CHECK_NEAR(GetF32(mut, 0x7C), 10.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x80), u * 4.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x84), 0.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x88), log2e, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x8C), 0.01f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x90), 0.005f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x94), 1.0f / 400.0f, 1e-7);
    CHECK_NEAR(GetF32(mut, 0x98), 1.5f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x9C), 7.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xA0), 300.0f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xA4), 1.0f / 200.0f, 1e-7);

    const float dirLen = sqrtf(3.0f * 3.0f + 40.0f * 40.0f + 24.0f * 24.0f);
    CHECK_NEAR(GetF32(mut, 0x118), 3.0f / dirLen, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x11C), 40.0f / dirLen, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x120), -24.0f / dirLen, 1e-6);
    CHECK_NEAR(GetF32(mut, 0x124), 0.85f, 1e-6);

    // BuildScatterStateBlock: leaves `orig` untouched, populates slot 4 (+0x10..+0xBF = c6..c16) and feeds 0x23C.
    uint8_t origBackup[kCameraStateBytes];
    memcpy(origBackup, orig, sizeof(orig));
    StateBlockSet sb;
    uint8_t* b4 = sb.Acquire(4);
    BuildScatterStateBlock(orig, pos, b4);
    CHECK(memcmp(orig, origBackup, sizeof(orig)) == 0);
    CHECK(memcmp(b4 + 0x10, mut + 0x78, kScatterCopyBytes) == 0);

    RegisterFile rf;
    sb.Flush(rf);
    // Slot 4 maps to vertex registers c6..c16 (11 vec4s).
    CHECK_NEAR(rf.Reg(6)[0], u, 1e-6);
    CHECK_NEAR(rf.Reg(6)[2], u * 4.0f, 1e-6);
    CHECK_NEAR(rf.Reg(7)[0], log2e, 1e-6);
    CHECK_NEAR(rf.Reg(16)[0], 3.0f / dirLen, 1e-6);
    CHECK_NEAR(rf.Reg(16)[3], 0.85f, 1e-6);

    // Fragment field 0x23C (gDSunColor) = slot 14 (+0x40..+0x48) * slot 4 (+0x18 == u * 4), w = 1.
    uint8_t* b14 = sb.Acquire(14);
    memset(b14, 0, BlockBytes(14));
    PutF32(b14, 0x40, 2.0f);
    PutF32(b14, 0x44, 0.5f);
    PutF32(b14, 0x48, 0.25f);
    FragmentExtras ex;
    float frag[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, frag);
    const float* sun = FindFragmentField(frag, 0x23C);
    CHECK(sun != nullptr);
    CHECK_NEAR(sun[0], 2.0f * (u * 4.0f), 1e-5);
    CHECK_NEAR(sun[1], 0.5f * (u * 4.0f), 1e-5);
    CHECK_NEAR(sun[2], 0.25f * (u * 4.0f), 1e-5);
    CHECK_NEAR(sun[3], 1.0f, 1e-6);

    // Huge optical depth clamps u to 0.1f; negative e8 (while keeping e8 + ec + f0 > 0) exercises <= 1e-6f fallback.
    PutF32(mut, 0x48, -40.5f); // nearScale * -40.5 + farScale * 0.2 = -20.25 + 20.0 = -0.25 <= 1e-6
    PutF32(mut, 0x28, 50.0f);  // dense layer -> huge optical depth -> p ~ 0 -> u clamped to 0.1f
    UpdateCameraScatterState(mut, {1000.0f, 5.0f, 1000.0f});
    CHECK_NEAR(GetF32(mut, 0x78), 0.1f, 1e-6);
    CHECK_NEAR(GetF32(mut, 0xF8), -0.25f, 1e-6);
}

// 0x00843100: projection, near-plane clamp, orthonormal basis (both explicit +0x798 and auto-inverted +0x758), slot 0.
static void TestCameraProjectionAndBasis()
{
    // 1. No-camera fallback (W5.cpp:240-250).
    CameraSetupResult noCam;
    EvaluateEngineCamera(nullptr, 1.5f, 1.0f, &noCam);
    CHECK(!noCam.hasCamera);
    CHECK_NEAR(noCam.nearZ, 0.049f, 1e-6);
    CHECK_NEAR(noCam.nearGlobal, 0.05f, 1e-6);
    CHECK_NEAR(noCam.projection.m[0], 1.0f, 1e-6);
    CHECK_NEAR(noCam.projection.m[5], 1.0f, 1e-6);
    CHECK_NEAR(noCam.projection.m[10], 1.00049019f, 1e-6);
    CHECK_NEAR(noCam.projection.m[11], 1.0f, 1e-6);
    CHECK_NEAR(noCam.projection.m[14], -0.0490240231f, 1e-6);

    // 2. Yawed + pitched camera with rawNear < 0.05f (clamped to 0.05f -> nearZ = 0.049f, nearGlobal = 0.05f).
    uint8_t camDataExplicit[0x840] = {};
    PutF32(camDataExplicit, kCamDataOffNear, 0.01f);
    PutF32(camDataExplicit, kCamDataOffFar, 500.0f);
    PutF32(camDataExplicit, kCamDataOffPos + 0, -12.5f);
    PutF32(camDataExplicit, kCamDataOffPos + 4, 8.25f);
    PutF32(camDataExplicit, kCamDataOffPos + 8, 34.0f);

    // Retail camera world matrix (right = forward x up, det = -1): yaw 36.87 deg (cos=0.8, sin=0.6), pitch -16.26 deg (cos=0.96, sin=-0.28).
    const float cy = 0.8f, sy = 0.6f;
    const float cp = 0.96f, sp = -0.28f;
    // Row 0 (right) = (-cy, 0, sy), Row 1 (up) = (-sy*sp, cp, -cy*sp), Row 2 (forward) = (sy*cp, sp, cy*cp).
    const float worldMat[16] = {
        -cy,      0.0f, sy,       0.0f,
        -sy * sp, cp,   -cy * sp, 0.0f,
        sy * cp,  sp,    cy * cp, 0.0f,
        -12.5f,   8.25f, 34.0f,   1.0f,
    };
    float viewMat[16];
    CHECK(Inverse4(worldMat, viewMat));
    memcpy(camDataExplicit + kCamDataOffWorldMat, worldMat, sizeof(worldMat));
    memcpy(camDataExplicit + kCamDataOffViewMat, viewMat, sizeof(viewMat));

    CameraSetupResult resExplicit;
    EvaluateEngineCamera(camDataExplicit, 1.25f, 0.8f, &resExplicit);
    CHECK(resExplicit.hasCamera);
    CHECK_NEAR(resExplicit.nearZ, 0.049f, 1e-6);
    CHECK_NEAR(resExplicit.nearGlobal, 0.05f, 1e-6);
    CHECK_NEAR(resExplicit.farZ, 500.0f, 1e-6);
    CHECK_NEAR(resExplicit.projection.m[0], 0.8f, 1e-6);  // 1 / 1.25
    CHECK_NEAR(resExplicit.projection.m[5], 1.25f, 1e-6); // 1 / 0.8
    const float expectQ = 500.0f / (500.0f - 0.049f);
    CHECK_NEAR(resExplicit.projection.m[10], expectQ, 1e-6);
    CHECK_NEAR(resExplicit.projection.m[11], 1.0f, 1e-6);
    CHECK_NEAR(resExplicit.projection.m[14], -expectQ * 0.049f, 1e-6);

    // Orthonormality of (right = -slot0NegRight, up = slot0Up, forward = {sy*cp, sp, cy*cp}).
    const float fx = sy * cp, fy = sp, fz = cy * cp;
    const float rx = -resExplicit.slot0NegRight.x;
    const float ry = -resExplicit.slot0NegRight.y;
    const float rz = -resExplicit.slot0NegRight.z;
    const float ux = resExplicit.slot0Up.x;
    const float uy = resExplicit.slot0Up.y;
    const float uz = resExplicit.slot0Up.z;
    CHECK_NEAR(rx * rx + ry * ry + rz * rz, 1.0f, 1e-5);
    CHECK_NEAR(ux * ux + uy * uy + uz * uz, 1.0f, 1e-5);
    CHECK_NEAR(rx * fx + ry * fy + rz * fz, 0.0f, 1e-5);
    CHECK_NEAR(ux * fx + uy * fy + uz * fz, 0.0f, 1e-5);
    CHECK_NEAR(rx * ux + ry * uy + rz * uz, 0.0f, 1e-5);
    CHECK_NEAR(resExplicit.slot0Pos.x, -12.5f, 1e-6);
    CHECK_NEAR(resExplicit.slot0Pos.y, 8.25f, 1e-6);
    CHECK_NEAR(resExplicit.slot0Pos.z, 34.0f, 1e-6);
    CHECK_NEAR(resExplicit.slot0Pos.w, 1.0f, 1e-6);
    CHECK_NEAR(resExplicit.slot0Up.w, 1.0f, 1e-6);
    CHECK_NEAR(resExplicit.slot0NegRight.w, 1.0f, 1e-6);

    // 3. Synthetic camera record without cached +0x798 view matrix: auto-inverts +0x758 and matches identically.
    uint8_t camDataNoView[0x840];
    memcpy(camDataNoView, camDataExplicit, sizeof(camDataExplicit));
    memset(camDataNoView + kCamDataOffViewMat, 0, sizeof(viewMat));
    PutF32(camDataNoView, kCamDataOffNear, 0.5f); // >= 0.05 -> nearZ = 0.499, nearGlobal = 0.5
    CameraSetupResult resAuto;
    EvaluateEngineCamera(camDataNoView, 1.25f, 0.8f, &resAuto);
    CHECK(resAuto.hasCamera);
    CHECK_NEAR(resAuto.nearZ, 0.499f, 1e-6);
    CHECK_NEAR(resAuto.nearGlobal, 0.5f, 1e-6);
    CHECK_NEAR(resAuto.slot0Up.x, resExplicit.slot0Up.x, 1e-5);
    CHECK_NEAR(resAuto.slot0Up.y, resExplicit.slot0Up.y, 1e-5);
    CHECK_NEAR(resAuto.slot0Up.z, resExplicit.slot0Up.z, 1e-5);
    CHECK_NEAR(resAuto.slot0NegRight.x, resExplicit.slot0NegRight.x, 1e-5);
    CHECK_NEAR(resAuto.slot0NegRight.y, resExplicit.slot0NegRight.y, 1e-5);
    CHECK_NEAR(resAuto.slot0NegRight.z, resExplicit.slot0NegRight.z, 1e-5);

    // 4. Slot 0 basis write -> vertex registers c3..c5 and fragment field 0x22C (gCamera).
    StateBlockSet sb;
    uint8_t* b0 = sb.Acquire(0);
    memset(b0, 0, BlockBytes(0));
    WriteCameraBasisToSlot0(b0, resAuto);
    RegisterFile rf;
    sb.Flush(rf);
    // Slot 0 starts at c1 (+0x10->c1, +0x20->c2, +0x30->c3, +0x40->c4, +0x50->c5).
    CHECK_NEAR(rf.Reg(3)[0], -12.5f, 1e-6);
    CHECK_NEAR(rf.Reg(3)[1], 8.25f, 1e-6);
    CHECK_NEAR(rf.Reg(3)[2], 34.0f, 1e-6);
    CHECK_NEAR(rf.Reg(3)[3], 1.0f, 1e-6);
    CHECK_NEAR(rf.Reg(4)[1], resAuto.slot0Up.y, 1e-5);
    CHECK_NEAR(rf.Reg(5)[0], resAuto.slot0NegRight.x, 1e-5);

    FragmentExtras ex;
    float frag[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, frag);
    const float* gCam = FindFragmentField(frag, 0x22C);
    CHECK(gCam != nullptr);
    CHECK_NEAR(gCam[0], -12.5f, 1e-6);
    CHECK_NEAR(gCam[1], 8.25f, 1e-6);
    CHECK_NEAR(gCam[2], 34.0f, 1e-6);
    CHECK_NEAR(gCam[3], 1.0f, 1e-6);
}

// ViewportRecordFromEngine (0x22C-byte W5Viewport) + WriteThreadViewportBlock (slot 32 -> fragment fields 0x268..0x27C).
static void TestThreadViewportAndUnpack()
{
    uint8_t rawVp[kEngineViewportBytes] = {};
    PutI32(rawVp, 0x04, 16);
    PutI32(rawVp, 0x08, 32);
    PutI32(rawVp, 0x0C, 640);
    PutI32(rawVp, 0x10, 368);
    PutU32(rawVp, 0x14, 0x12345u);
    PutU32(rawVp, 0x20, 0x00000A11u); // targetHandle
    PutU32(rawVp, 0x28, 0x00000B22u); // renderedHandle
    PutF32(rawVp, 0x3C, 1.333333f);   // projX
    PutF32(rawVp, 0x40, 0.75f);       // projY
    PutF32(rawVp, 0x4C, 1.1f);        // frustumParams[0]
    PutF32(rawVp, 0x50, 2.2f);        // frustumParams[1]
    PutF32(rawVp, 0x54, 0.15f);       // frustumParams[2]
    PutF32(rawVp, 0x58, 950.0f);      // frustumParams[3]
    FillSampleCameraState(rawVp + 0x60);

    // +0x188: block188[0..7] -> slot 32 +0x30 (gBloom) & +0x40 (gHDRSettings, with +0x40 overwritten by pow(0.94, dt*30)).
    for (uint32_t i = 0; i < 8; ++i)
        PutF32(rawVp, 0x188u + 4u * i, 10.0f + static_cast<float>(i));
    // +0x1A8: block1A8[0..3] -> slot 32 +0x50 (gTintLerp).
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(rawVp, 0x1A8u + 4u * i, 20.0f + static_cast<float>(i));
    // +0x1B8: block1B8[0..3] -> slot 32 +0x10 (gToneMapping).
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(rawVp, 0x1B8u + 4u * i, 30.0f + static_cast<float>(i));
    // +0x1C8: block1C8[0..3] -> slot 32 +0x20 (gBlueShift).
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(rawVp, 0x1C8u + 4u * i, 40.0f + static_cast<float>(i));
    PutF32(rawVp, 0x1D8, 0.625f); // field1D8 -> slot 32 +0x60 (gGlobalWetness)
    PutF32(rawVp, 0x1DC, 4.5f);   // field1DC -> motion-blur camera scalar d

    ViewportRecord rec;
    ViewportRecordFromEngine(rawVp, &rec);
    CHECK(rec.hasEngineViewport);
    CHECK(rec.x == 16 && rec.y == 32 && rec.w == 640 && rec.h == 368);
    CHECK(rec.flags == 0x12345u);
    CHECK(rec.targetHandle == 0x00000A11u && rec.renderedHandle == 0x00000B22u);
    CHECK_NEAR(rec.projX, 1.333333f, 1e-6);
    CHECK_NEAR(rec.projY, 0.75f, 1e-6);
    CHECK_NEAR(rec.frustumParams[0], 1.1f, 1e-6);
    CHECK_NEAR(rec.frustumParams[1], 2.2f, 1e-6);
    CHECK_NEAR(rec.frustumParams[2], 0.15f, 1e-6);
    CHECK_NEAR(rec.frustumParams[3], 950.0f, 1e-6);
    CHECK(memcmp(rec.cameraState, rawVp + 0x60, kCameraStateBytes) == 0);
    CHECK_NEAR(rec.field1D8, 0.625f, 1e-6);
    CHECK_NEAR(rec.field1DC, 4.5f, 1e-6);

    StateBlockSet sb;
    uint8_t* b32 = sb.Acquire(32);
    memset(b32, 0, BlockBytes(32));
    int dummyRendered = 42;
    const float dt = 2.0f / 30.0f; // dt * 30 = 2 -> pow(0.94, 2) = 0.8836
    WriteThreadViewportBlock(b32, rec, rec.x, rec.y, rec.w, rec.h, dt, &dummyRendered);

    CHECK(GetI32(b32, 0x70) == 16);
    CHECK(GetI32(b32, 0x74) == 32);
    CHECK(GetI32(b32, 0x78) == 640);
    CHECK(GetI32(b32, 0x7C) == 368);
    CHECK(GetU32(b32, 0x80) == 0x12345u);
    const void* storedPtr = nullptr;
    memcpy(&storedPtr, b32 + 0x8C, sizeof(storedPtr));
    CHECK(storedPtr == &dummyRendered);

    FragmentExtras ex;
    ViewportDerivedConstants(kDefaultViewportA, kDefaultViewportB, kDefaultViewportC, rec.field1DC, kDefaultViewportE,
                             ex.rendererConst[1], ex.rendererConst[2]);
    float frag[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, frag);

    const float* tone = FindFragmentField(frag, 0x268); // gToneMapping: slot 32 +0x10 (block1B8)
    const float* hdr = FindFragmentField(frag, 0x26C);  // gHDRSettings: slot 32 +0x40 (pow(0.94,2), block188[5..7])
    const float* bloom = FindFragmentField(frag, 0x270); // gBloom: slot 32 +0x30 (block188[0..3])
    const float* blue = FindFragmentField(frag, 0x274); // gBlueShift: slot 32 +0x20 (block1C8)
    const float* tint = FindFragmentField(frag, 0x278); // gTintLerp: slot 32 +0x50 (block1A8)
    const float* wet = FindFragmentField(frag, 0x27C);  // gGlobalWetness: {slot 32 +0x60, 0, 0, 0}
    const float* mb0 = FindFragmentField(frag, 0x284);  // gMotionBlurSettings0

    CHECK(tone && hdr && bloom && blue && tint && wet && mb0);
    CHECK_NEAR(tone[0], 30.0f, 1e-6);
    CHECK_NEAR(tone[3], 33.0f, 1e-6);
    CHECK_NEAR(blue[0], 40.0f, 1e-6);
    CHECK_NEAR(blue[3], 43.0f, 1e-6);
    CHECK_NEAR(bloom[0], 10.0f, 1e-6);
    CHECK_NEAR(bloom[3], 13.0f, 1e-6);
    CHECK_NEAR(hdr[0], powf(0.94f, 2.0f), 1e-6);
    CHECK_NEAR(hdr[1], 15.0f, 1e-6);
    CHECK_NEAR(hdr[2], 16.0f, 1e-6);
    CHECK_NEAR(hdr[3], 17.0f, 1e-6);
    CHECK_NEAR(tint[0], 20.0f, 1e-6);
    CHECK_NEAR(tint[3], 23.0f, 1e-6);
    CHECK_NEAR(wet[0], 0.625f, 1e-6);
    CHECK_NEAR(wet[1], 0.0f, 1e-6);
    CHECK_NEAR(mb0[3], 4.5f, 1e-6);
}

int main()
{
    TestCameraStateScalar();
    TestSaturationCurveAndNormalize();
    TestCameraOpticalDepth();
    TestScatterUpdateAndSlot4();
    TestCameraProjectionAndBasis();
    TestThreadViewportAndUnpack();
    printf("camera_scatter_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
