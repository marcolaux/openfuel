// Host unit tests for post-FX kernel generators (0x007A9150, 0x00657450, 0x006575F0, 0x00657690) and
// gSampleOffsetWeight (ps+0x264) uniform gathering + Vec3PerElement packing.
// Build and run: tools/run_host_tests.sh
#include <cmath>
#include <initializer_list>
#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fuelgx/layout.h"
#include "fuelgx/menu_blur.h"
#include "uniform_layout.h"

using namespace fuelgx;
using namespace fuelgx::uniform;

static int g_checks = 0, g_fails = 0;

#define CHECK(cond)                                                            \
    do                                                                         \
    {                                                                          \
        ++g_checks;                                                            \
        if (!(cond))                                                           \
        {                                                                      \
            ++g_fails;                                                         \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);             \
        }                                                                      \
    } while (0)

#define CHECK_NEAR(a, b, tol)                                                  \
    do                                                                         \
    {                                                                          \
        ++g_checks;                                                            \
        const double va = (a), vb = (b);                                       \
        if (fabs(va - vb) > (tol))                                             \
        {                                                                      \
            ++g_fails;                                                         \
            printf("FAIL %s:%d: %s = %.8g, expected %.8g (tol %g)\n",          \
                   __FILE__, __LINE__, #a, va, vb, (double)(tol));             \
        }                                                                      \
    } while (0)

static int FieldOffsetByRec(uint16_t rec)
{
    for (int i = 0; i < kFragmentFieldCount; ++i)
        if (kFragmentFields[i].recordOffset == rec)
            return FragmentFieldPackedOffset(i);
    return -1;
}

static void TestComputeGaussianWeights()
{
    // 0x007A9150: invalid / edge inputs
    float w[32];
    CHECK(ComputeGaussianWeights(nullptr, 16, 1.0f) == 0);
    CHECK(ComputeGaussianWeights(w, 0, 1.0f) == 0);
    CHECK(ComputeGaussianWeights(w, 16, 0.0f) == 0);
    CHECK(ComputeGaussianWeights(w, 16, -2.5f) == 0);

    // sigma = 1.75 -> n = ceil(7.0) = 7, monotonically decreasing, normalised to sum 1.
    const int n1 = ComputeGaussianWeights(w, 32, 1.75f);
    CHECK(n1 == 7);
    double sum1 = 0.0;
    for (int i = 0; i < n1; ++i)
    {
        CHECK(w[i] > 0.0f);
        if (i > 0)
            CHECK(w[i] < w[i - 1]);
        sum1 += w[i];
    }
    CHECK_NEAR(sum1, 1.0, 1e-5);
    // Ratio w[1]/w[0] == exp(-1 / (2 * 1.75^2))
    CHECK_NEAR(w[1] / w[0], exp(-1.0 / (2.0 * 1.75 * 1.75)), 1e-5);
    CHECK_NEAR(w[3] / w[0], exp(-9.0 / (2.0 * 1.75 * 1.75)), 1e-5);

    // sigma = 1.1 -> n = ceil(4.4) = 5, normalised to sum 1.
    const int n2 = ComputeGaussianWeights(w, 32, 1.1f);
    CHECK(n2 == 5);
    double sum2 = 0.0;
    for (int i = 0; i < n2; ++i)
        sum2 += w[i];
    CHECK_NEAR(sum2, 1.0, 1e-5);
    CHECK_NEAR(w[2] / w[0], exp(-4.0 / (2.0 * 1.1 * 1.1)), 1e-5);

    // Clamping to maxCount still normalises the written subset to 1.
    const int nClamp = ComputeGaussianWeights(w, 4, 2.0f);
    CHECK(nClamp == 4);
    double sumC = 0.0;
    for (int i = 0; i < nClamp; ++i)
        sumC += w[i];
    CHECK_NEAR(sumC, 1.0, 1e-5);
}

static void TestBlurKernel00657450()
{
    // Test scale = 1.75f and scale = 1.1f (the two values passed by 0x008562C0).
    float offA[16][4], wtA[16];
    float offB[16][4], wtB[16];
    CHECK(ComputeBlurKernel11(offA, wtA, 0.0f) == 0);
    CHECK(ComputeBlurKernel11(offA, wtA, -1.0f) == 0);
    CHECK(ComputeBlurKernel11(offA, wtA, 1.75f) == 11);
    CHECK(ComputeBlurKernel11(offB, wtB, 1.1f) == 11);

    // Offsets: (k - 6.5) / 128 for k = 0..10; 0 for k = 11..15.
    double sumA = 0.0, sumB = 0.0;
    for (int k = 0; k < 11; ++k)
    {
        const double expectOff = ((double)k - 6.5) / 128.0;
        CHECK_NEAR(offA[k][0], expectOff, 1e-7);
        CHECK_NEAR(offB[k][0], expectOff, 1e-7);
        CHECK_NEAR(offA[k][1], 0.0, 1e-7);
        CHECK_NEAR(offA[k][2], 0.0, 1e-7);
        CHECK_NEAR(offA[k][3], 0.0, 1e-7);
        // Scale cancels upon normalisation (0x00657450): wtA == wtB.
        CHECK_NEAR(wtA[k], wtB[k], 1e-6);
        sumA += wtA[k];
        sumB += wtB[k];
    }
    CHECK_NEAR(sumA, 1.0, 1e-5);
    CHECK_NEAR(sumB, 1.0, 1e-5);

    // Symmetry around tap 5: weights[5 - i] == weights[5 + i], ratio exp(-i*i / 18).
    for (int i = 1; i <= 5; ++i)
    {
        CHECK_NEAR(wtA[5 - i], wtA[5 + i], 1e-7);
        CHECK_NEAR(wtA[5 + i] / wtA[5], exp(-(double)(i * i) / 18.0), 1e-6);
    }
    for (int k = 11; k < 16; ++k)
    {
        CHECK_NEAR(offA[k][0], 0.0, 1e-7);
        CHECK_NEAR(wtA[k], 0.0, 1e-7);
    }

    // Packing into 16x4 renderer block for horizontal, vertical, diagonal, anti-diagonal passes.
    float blk[16][4];
    BuildGaussianSampleBlock(blk, BlurPassDir::Horizontal);
    for (int k = 0; k < 11; ++k)
    {
        CHECK_NEAR(blk[k][0], ((double)k - 6.5) / 128.0, 1e-7);
        CHECK_NEAR(blk[k][1], 0.0, 1e-7);
        CHECK_NEAR(blk[k][2], wtA[k], 1e-7);
        CHECK_NEAR(blk[k][3], 0.0, 1e-7);
    }
    for (int k = 11; k < 16; ++k)
        for (int j = 0; j < 4; ++j)
            CHECK_NEAR(blk[k][j], 0.0, 1e-7);

    BuildGaussianSampleBlock(blk, BlurPassDir::Vertical);
    for (int k = 0; k < 11; ++k)
    {
        CHECK_NEAR(blk[k][0], 0.0, 1e-7);
        CHECK_NEAR(blk[k][1], ((double)k - 6.5) / 128.0, 1e-7);
        CHECK_NEAR(blk[k][2], wtA[k], 1e-7);
    }

    BuildGaussianSampleBlock(blk, BlurPassDir::Diag3);
    CHECK_NEAR(blk[0][0], (-6.5 / 128.0) * 3.0, 1e-6);
    CHECK_NEAR(blk[0][1], (-6.5 / 128.0) * 3.0, 1e-6);
    CHECK_NEAR(blk[5][2], wtB[5], 1e-7);

    BuildGaussianSampleBlock(blk, BlurPassDir::Diag6);
    CHECK_NEAR(blk[10][0], (3.5 / 128.0) * 6.0, 1e-6);
    CHECK_NEAR(blk[10][1], (3.5 / 128.0) * 6.0, 1e-6);

    BuildGaussianSampleBlock(blk, BlurPassDir::AntiDiag3);
    CHECK_NEAR(blk[0][0], (-6.5 / 128.0) * -3.0, 1e-6);
    CHECK_NEAR(blk[0][1], (-6.5 / 128.0) * 3.0, 1e-6);

    BuildGaussianSampleBlock(blk, BlurPassDir::AntiDiag6);
    CHECK_NEAR(blk[0][0], (-6.5 / 128.0) * -6.0, 1e-6);
    CHECK_NEAR(blk[0][1], (-6.5 / 128.0) * 6.0, 1e-6);
}

static void TestTexelSize006575F0()
{
    float blk[16][4];
    // 960 x 544 (Vita native)
    BuildTexelSizeSampleBlock(blk, 960, 544);
    const double u960 = 1.0 / 960.0, v544 = 1.0 / 544.0;
    CHECK_NEAR(blk[0][0], -0.5 * u960, 1e-7);
    CHECK_NEAR(blk[0][1], -0.5 * v544, 1e-7);
    CHECK_NEAR(blk[0][2], 0.25, 1e-7);
    CHECK_NEAR(blk[1][0],  0.5 * u960, 1e-7);
    CHECK_NEAR(blk[1][1], -0.5 * v544, 1e-7);
    CHECK_NEAR(blk[1][2], 0.25, 1e-7);
    CHECK_NEAR(blk[2][0], -0.5 * u960, 1e-7);
    CHECK_NEAR(blk[2][1],  0.5 * v544, 1e-7);
    CHECK_NEAR(blk[2][2], 0.25, 1e-7);
    CHECK_NEAR(blk[3][0],  0.5 * u960, 1e-7);
    CHECK_NEAR(blk[3][1],  0.5 * v544, 1e-7);
    CHECK_NEAR(blk[3][2], 0.25, 1e-7);
    for (int k = 4; k < 16; ++k)
        for (int j = 0; j < 4; ++j)
            CHECK_NEAR(blk[k][j], 0.0, 1e-7);

    // 480 x 272 (half-res shrunk copy / bloom)
    BuildTexelSizeSampleBlock(blk, 480, 272);
    const double u480 = 1.0 / 480.0, v272 = 1.0 / 272.0;
    CHECK_NEAR(blk[0][0], -0.5 * u480, 1e-7);
    CHECK_NEAR(blk[0][1], -0.5 * v272, 1e-7);
    CHECK_NEAR(blk[3][0],  0.5 * u480, 1e-7);
    CHECK_NEAR(blk[3][1],  0.5 * v272, 1e-7);
    double wSum = blk[0][2] + blk[1][2] + blk[2][2] + blk[3][2];
    CHECK_NEAR(wSum, 1.0, 1e-7);

    // Zero dimension yields all zero
    BuildTexelSizeSampleBlock(blk, 0, 272);
    for (int k = 0; k < 16; ++k)
        for (int j = 0; j < 4; ++j)
            CHECK_NEAR(blk[k][j], 0.0, 1e-7);
}

static void TestMotionBlur00657690()
{
    float blk[16][4];
    // Default decay 0.95 (renderer +0x3CBC4)
    BuildMotionBlurSampleBlock(blk, 0.95f);
    double expectedSum = 0.0;
    double p = 1.0;
    for (int k = 0; k < 8; ++k)
    {
        expectedSum += p;
        p *= 0.95;
    }
    double sum = 0.0;
    p = 1.0;
    for (int k = 0; k < 8; ++k)
    {
        CHECK_NEAR(blk[k][0], 0.0, 1e-7);
        CHECK_NEAR(blk[k][1], 0.0, 1e-7);
        CHECK_NEAR(blk[k][2], p / expectedSum, 1e-6);
        CHECK_NEAR(blk[k][3], 0.0, 1e-7);
        sum += blk[k][2];
        p *= 0.95;
    }
    CHECK_NEAR(sum, 1.0, 1e-6);
    for (int k = 8; k < 16; ++k)
        for (int j = 0; j < 4; ++j)
            CHECK_NEAR(blk[k][j], 0.0, 1e-7);

    // Decay = 0.5: geometric series 1 + 1/2 + ... + 1/128 = 255/128.
    BuildMotionBlurSampleBlock(blk, 0.5f);
    CHECK_NEAR(blk[0][2], 128.0 / 255.0, 1e-6);
    CHECK_NEAR(blk[1][2], 64.0 / 255.0, 1e-6);
    CHECK_NEAR(blk[7][2], 1.0 / 255.0, 1e-6);

    // Decay = 0.0: tap 0 gets weight 1, rest 0.
    BuildMotionBlurSampleBlock(blk, 0.0f);
    CHECK_NEAR(blk[0][2], 1.0, 1e-7);
    for (int k = 1; k < 8; ++k)
        CHECK_NEAR(blk[k][2], 0.0, 1e-7);
}

// The blur behind a menu: four reads with the weight and the centre of the eight, tiles that cover the screen once.
static void TestMenuBlur()
{
    float blk[16][4], taps[8], at[4], weight[4];
    BuildMotionBlurSampleBlock(blk, 0.9f);
    double sum = 0.0, centre = 0.0, sum4 = 0.0, centre4 = 0.0;
    for (int i = 0; i < 8; ++i)
    {
        taps[i] = blk[i][2];
        sum += taps[i];
        centre += taps[i] * i;
    }
    fuelgx::menublur::PairTaps(taps, at, weight);
    for (int i = 0; i < 4; ++i)
    {
        CHECK(at[i] >= 2.0f * i && at[i] <= 2.0f * i + 1.0f);
        sum4 += weight[i];
        centre4 += weight[i] * at[i];
    }
    CHECK_NEAR(sum4, sum, 1e-6);
    CHECK_NEAR(centre4, centre, 1e-5);
    const float none[8] = {};
    fuelgx::menublur::PairTaps(none, at, weight);
    CHECK(at[3] == 6.0f && weight[3] == 0.0f);

    int drawn[17][30] = {};
    const auto mark = [&](const fuelgx::menublur::Tiles& t) {
        for (int y = t.y0; y <= t.y1; ++y)
            for (int x = t.x0; x <= t.x1; ++x)
                ++drawn[y][x];
    };
    mark(fuelgx::menublur::kSharp);
    for (const auto& t : fuelgx::menublur::kBlurred)
        mark(t);
    bool once = true;
    for (const auto& row : drawn)
        for (int n : row)
            once = once && n == 1;
    CHECK(once);
    // What the original's blur does at the corners of the part that stays sharp: seven steps of .005 in the picture's height
    for (float x : {fuelgx::menublur::kSharp.x0 * 32.0f, (fuelgx::menublur::kSharp.x1 + 1) * 32.0f})
    {
        const float u = x / 960.0f * 2.0f - 1.0f, y = (fuelgx::menublur::kSharp.y1 + 1) * 32.0f / 544.0f, v = y * 2.0f - 1.0f;
        const float len2 = u * u + v * v, way = 7.0f * 0.005f * len2 * len2 * y;
        CHECK(way * std::sqrt((u * u * 960.0f * 960.0f + v * v * 544.0f * 544.0f) / len2) < 4.5f);
    }
}

static void TestGatherAndPackAt0x264()
{
    const int d264 = FieldOffsetByRec(0x264);
    CHECK(d264 >= 0);

    StateBlockSet sb;
    FragmentExtras ex;
    BuildGaussianSampleBlock(ex.rendererBlock, BlurPassDir::Horizontal);
    // Put sentinel non-zero values in .w to prove Vec3PerElement drops .w cleanly.
    for (int k = 0; k < 16; ++k)
        ex.rendererBlock[k][3] = 99.0f;

    float dense[kFragmentBlockVec4 * 4] = {};
    GatherFragmentUniforms(sb, ex, dense);

    const float* at264 = dense + 4 * d264;
    for (int k = 0; k < 16; ++k)
        for (int j = 0; j < 4; ++j)
            CHECK_NEAR(at264[4 * k + j], ex.rendererBlock[k][j], 1e-7);

    // PackGameUniform(Vec3PerElement): 16 x float3 = 48 floats tightly packed.
    float packed[48] = {};
    const uint32_t written = PackVec3PerElement(at264, 16, 16, packed, 48);
    CHECK(written == 48);
    double wSum = 0.0;
    for (int k = 0; k < 16; ++k)
    {
        CHECK_NEAR(packed[3 * k + 0], ex.rendererBlock[k][0], 1e-7);
        CHECK_NEAR(packed[3 * k + 1], ex.rendererBlock[k][1], 1e-7);
        CHECK_NEAR(packed[3 * k + 2], ex.rendererBlock[k][2], 1e-7);
        wSum += packed[3 * k + 2];
    }
    CHECK_NEAR(wSum, 1.0, 1e-5);

    // Also verify slot 32 (ThreadViewportConstant_Z) fields 0x268..0x27C gather cleanly.
    uint8_t* b32 = sb.Acquire(32);
    const float tone[4] = {0.18f, 1.0f, 0.25f, 4.0f};
    const float blue[4] = {0.1f, 0.2f, 1.0f, 0.5f};
    const float bloom[4] = {1.0f, 0.5f, 0.25f, 2.0f};
    const float hdr[4] = {0.02f, 0.3f, 0.0f, 1.0f};
    const float tint[4] = {0.9f, 0.1f, 0.2f, 0.75f};
    const float wet = 0.4f;
    memcpy(b32 + 0x10, tone, 16);
    memcpy(b32 + 0x20, blue, 16);
    memcpy(b32 + 0x30, bloom, 16);
    memcpy(b32 + 0x40, hdr, 16);
    memcpy(b32 + 0x50, tint, 16);
    memcpy(b32 + 0x60, &wet, 4);
    GatherFragmentUniforms(sb, ex, dense);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x268) + 0], 0.18, 1e-6);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x26C) + 1], 0.3, 1e-6);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x270) + 3], 2.0, 1e-6);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x274) + 2], 1.0, 1e-6);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x278) + 3], 0.75, 1e-6);
    CHECK_NEAR(dense[4 * FieldOffsetByRec(0x27C) + 0], 0.4, 1e-6);
}

int main()
{
    TestComputeGaussianWeights();
    TestBlurKernel00657450();
    TestTexelSize006575F0();
    TestMotionBlur00657690();
    TestMenuBlur();
    TestGatherAndPackAt0x264();
    printf("postfx_kernel_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
