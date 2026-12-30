// src/renderer_z_base.cpp
//
// Portable C++17 implementation of Zouna's `Renderer_Z` (0x3200 bytes) constructor defaults, viewport /
// frustum math, and ~35 base-class methods decompiled from libfuel.obj (0x0064FAF0..0x00658F60 and
// 0x007731B0..0x00773530). Compiles cleanly on both 64-bit host tests and 32-bit PS Vita ARMv7-A.

#include "fuelgx/renderer_z_base.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace fuelgx
{
namespace
{

float BitsToFloat(uint32_t bits)
{
    float out;
    std::memcpy(&out, &bits, sizeof(out));
    return out;
}

void* ResolveViaHooks(const RendererZHooks* hooks, uint32_t handle)
{
    if (!hooks || !hooks->resolveHandle || handle == 0u)
        return nullptr;
    return hooks->resolveHandle(handle);
}

// 0x00663790: LOD tangent ratio helper called by Viewport_Z::UpdateFrustum (0x006663C0).
float ComputeLodTanScale(float fovRadians, float lodParam0, float lodParam1)
{
    const float half = lodParam1 * 0.5f;
    if (half > 0.0f)
    {
        const float scaledHalf = half * fovRadians;
        const float num = std::sin(scaledHalf) / std::cos(scaledHalf);
        const float den = std::sin(lodParam1) / std::cos(scaledHalf);
        return (den != 0.0f) ? (num / den) : 0.0f;
    }
    const float a0 = half * lodParam0;
    const float a1 = half * lodParam1;
    const float num = std::sin(a1) / std::cos(a1);
    const float den = std::sin(a0) / std::cos(a1);
    return (den != 0.0f) ? (num / den) : 0.0f;
}

// 0x00780E10: atmospheric Rayleigh / Mie wavelength scattering coefficients at cameraState +0x48..+0x77.
void InitCameraScatterCoefficients(float cameraState[74], float wlR, float wlG, float wlB)
{
    const float r2 = wlR * wlR;
    const float r4 = r2 * r2;
    const float g2 = wlG * wlG;
    const float g4 = g2 * g2;
    const float b2 = wlB * wlB;
    const float b4 = b2 * b2;

    const float kRayleigh0 = BitsToFloat(0x111DC115u);
    const float kRayleigh1 = BitsToFloat(0x0F16A4E9u);
    const float kMie0 = BitsToFloat(0x26226CD2u);
    const float kMie1 = BitsToFloat(0x277F2301u);

    // +0x48..+0x5F (indices 18..23)
    cameraState[18] = r4 * kRayleigh0;
    cameraState[19] = g4 * kRayleigh0;
    cameraState[20] = b4 * kRayleigh0;
    cameraState[21] = r4 * kRayleigh1;
    cameraState[22] = g4 * kRayleigh1;
    cameraState[23] = b4 * kRayleigh1;

    // +0x6C..+0x77 (indices 27..29)
    cameraState[27] = r2 * kMie0;
    cameraState[28] = g2 * kMie0;
    cameraState[29] = b2 * kMie0;

    // +0x60..+0x6B (indices 24..26)
    cameraState[24] = (r2 * 0.685f) * kMie1;
    cameraState[25] = (g2 * 0.679f) * kMie1;
    cameraState[26] = (b2 * 0.670f) * kMie1;
}

// 0x007A9150: one-sided normalized Gaussian weights w[i] = exp(-i^2 / (2 * sigma^2)), i = 0..ceil(4*sigma)-1.
void BuildGaussianWeights(float* weights, float sigma)
{
    if (!(sigma > 0.0f))
        return;
    const int n = static_cast<int>(std::ceil(sigma * 4.0f));
    if (n <= 0)
        return;
    double sum = 0.0;
    const double twoSigmaSq = static_cast<double>(sigma * sigma + sigma * sigma);
    for (int i = 0; i < n; ++i)
    {
        const double e = std::exp(-(static_cast<double>(i) * static_cast<double>(i)) / twoSigmaSq);
        weights[i] = static_cast<float>(e);
        sum += e;
    }
    if (sum <= 0.0)
        return;
    const double inv = 1.0 / sum;
    for (int i = 0; i < n; ++i)
        weights[i] = static_cast<float>(static_cast<double>(weights[i]) * inv);
}

// Portable backing storage for slots 64..67 (0x007731B0..0x007732B0).
// On 32-bit Vita, `arrayToken` IS the 32-bit `BaseCpuBuffer**` pointer directly (matching +0x31F0 / +0x31F8).
// On 64-bit host tests, a small token table maps the 32-bit `arrayToken` stored in `RendererZState` to the
// 64-bit `BaseCpuBuffer**` heap array so `sizeof(RendererZState) == 0x3200` and DynArray_Z semantics both hold.
#if UINTPTR_MAX == 0xFFFFFFFFu

BaseCpuBuffer** LookupBufferArray(uint32_t token)
{
    return reinterpret_cast<BaseCpuBuffer**>(static_cast<uintptr_t>(token));
}

uint32_t StoreBufferArray(uint32_t /*existingToken*/, BaseCpuBuffer** arr)
{
    return static_cast<uint32_t>(reinterpret_cast<uintptr_t>(arr));
}

void ReleaseBufferArrayToken(uint32_t /*token*/) {}

#else

struct HostBufferArraySlot
{
    bool used = false;
    BaseCpuBuffer** ptr = nullptr;
};
constexpr uint32_t kMaxHostBufferArrays = 64u;
HostBufferArraySlot g_hostBufferArrays[kMaxHostBufferArrays];

BaseCpuBuffer** LookupBufferArray(uint32_t token)
{
    if (token == 0u || token > kMaxHostBufferArrays || !g_hostBufferArrays[token - 1u].used)
        return nullptr;
    return g_hostBufferArrays[token - 1u].ptr;
}

uint32_t StoreBufferArray(uint32_t existingToken, BaseCpuBuffer** arr)
{
    if (!arr)
    {
        if (existingToken >= 1u && existingToken <= kMaxHostBufferArrays)
            g_hostBufferArrays[existingToken - 1u] = HostBufferArraySlot{};
        return 0u;
    }
    if (existingToken >= 1u && existingToken <= kMaxHostBufferArrays && g_hostBufferArrays[existingToken - 1u].used)
    {
        g_hostBufferArrays[existingToken - 1u].ptr = arr;
        return existingToken;
    }
    for (uint32_t i = 0; i < kMaxHostBufferArrays; ++i)
    {
        if (!g_hostBufferArrays[i].used)
        {
            g_hostBufferArrays[i].used = true;
            g_hostBufferArrays[i].ptr = arr;
            return i + 1u;
        }
    }
    return 0u;
}

void ReleaseBufferArrayToken(uint32_t token)
{
    if (token >= 1u && token <= kMaxHostBufferArrays)
        g_hostBufferArrays[token - 1u] = HostBufferArraySlot{};
}

#endif

// 0x00773620 / 0x00773720: appends `buf` to a DynArray_Z (`packed = (count << 14) | spare`, grow step = 8).
bool DynArrayPushBuffer(uint32_t& packed, uint32_t& ptrToken, BaseCpuBuffer* buf)
{
    uint32_t count = packed >> 14;
    uint32_t spare = packed & 0x3FFFu;
    BaseCpuBuffer** arr = LookupBufferArray(ptrToken);
    if (spare == 0u)
    {
        spare = 8u;
        const uint32_t newCap = count + spare;
        auto** resized = static_cast<BaseCpuBuffer**>(std::realloc(arr, static_cast<size_t>(newCap) * sizeof(BaseCpuBuffer*)));
        if (!resized)
            return false;
        arr = resized;
        ptrToken = StoreBufferArray(ptrToken, arr);
        if (ptrToken == 0u)
        {
            std::free(resized);
            return false;
        }
    }
    arr[count] = buf;
    ++count;
    --spare;
    packed = (count << 14) | (spare & 0x3FFFu);
    return true;
}

// 0x007735A0 / 0x007736A0: removes `buf` from a DynArray_Z and destroys its payload.
bool DynArrayRemoveBuffer(uint32_t& packed, uint32_t& ptrToken, BaseCpuBuffer* buf)
{
    if (!buf)
        return false;
    uint32_t count = packed >> 14;
    uint32_t spare = packed & 0x3FFFu;
    BaseCpuBuffer** arr = LookupBufferArray(ptrToken);
    if (!arr || count == 0u)
        return false;
    uint32_t idx = count;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (arr[i] == buf)
        {
            idx = i;
            break;
        }
    }
    if (idx == count)
        return false;

    if (idx + 1u < count)
    {
        std::memmove(&arr[idx], &arr[idx + 1u], static_cast<size_t>(count - idx - 1u) * sizeof(BaseCpuBuffer*));
    }
    --count;
    spare = (spare + 1u) & 0x3FFFu;
    if (count == 0u)
    {
        std::free(arr);
        ReleaseBufferArrayToken(ptrToken);
        ptrToken = 0u;
        packed = 0u;
    }
    else if (spare == 0x3FFFu)
    {
        auto** shrunk = static_cast<BaseCpuBuffer**>(std::realloc(arr, static_cast<size_t>(count) * sizeof(BaseCpuBuffer*)));
        if (shrunk)
            ptrToken = StoreBufferArray(ptrToken, shrunk);
        packed = count << 14;
    }
    else
    {
        packed = (count << 14) | spare;
    }

    std::free(buf->data);
    std::free(buf);
    return true;
}

void DynArrayFreeAllBuffers(uint32_t& packed, uint32_t& ptrToken)
{
    const uint32_t count = packed >> 14;
    BaseCpuBuffer** arr = LookupBufferArray(ptrToken);
    if (arr)
    {
        for (uint32_t i = 0; i < count; ++i)
        {
            if (arr[i])
            {
                std::free(arr[i]->data);
                std::free(arr[i]);
            }
        }
        std::free(arr);
    }
    ReleaseBufferArrayToken(ptrToken);
    ptrToken = 0u;
    packed = 0u;
}

// 0x00652966..0x00652A9E: trims one World_Z per-frame DynArray_Z header `{ u32 packed, u32 dataPtr }` on 32-bit.
// When spare + count <= 0x3FFF, folds count back into spare (`packed = (count + spare) & 0x3FFF`, count = 0).
void TrimGuestDynArrayHeader(uint8_t* headerAddr, bool canFree32BitGuestPtr)
{
    uint32_t packed = 0;
    std::memcpy(&packed, headerAddr, sizeof(packed));
    const uint32_t count = packed >> 14;
    if (count == 0u)
        return;
    const uint32_t spare = packed & 0x3FFFu;
    if (spare + count <= 0x3FFFu)
    {
        const uint32_t resetPacked = (spare + count) & 0x3FFFu;
        std::memcpy(headerAddr, &resetPacked, sizeof(resetPacked));
    }
    else
    {
        uint32_t ptr32 = 0;
        std::memcpy(&ptr32, headerAddr + 4, sizeof(ptr32));
#if UINTPTR_MAX == 0xFFFFFFFFu
        if (canFree32BitGuestPtr && ptr32 != 0u)
            std::free(reinterpret_cast<void*>(static_cast<uintptr_t>(ptr32)));
#else
        (void)canFree32BitGuestPtr;
        (void)ptr32;
#endif
        const uint32_t zero = 0u;
        std::memcpy(headerAddr, &zero, sizeof(zero));
        std::memcpy(headerAddr + 4, &zero, sizeof(zero));
    }
}

int Wrap8(int v)
{
    return v & 7;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// Standalone helpers
// ---------------------------------------------------------------------------------------------------------

float SmoothExponentialZ(float current, float target, float factor, float dt)
{
    if (!(factor > 0.0f))
        return target;
    // 0x00412320: second-order Taylor approximation to 1 - exp(-rate * dt) with 30.30303f (0x41F26C9B = 1 / 0.033f).
    const float kInvRefDt = BitsToFloat(0x41F26C9Bu);
    const float oneMinusInv = 1.0f - (1.0f / factor);
    const float k = factor * kInvRefDt;
    const float rate = k * oneMinusInv;
    const float halfStep = (rate * dt) * 0.5f;
    float alpha = 1.0f;
    if (halfStep <= 1.0f)
    {
        alpha = dt * (oneMinusInv * (k * (1.0f - halfStep)));
        if (alpha > 1.0f)
            alpha = 1.0f;
    }
    return current + (target - current) * alpha;
}

int32_t ComputeGaussianPyramidTable(int32_t width, int32_t height, GaussianLevelEntry outTable[16])
{
    if (!outTable)
        return 0;
    std::memset(outTable, 0, sizeof(GaussianLevelEntry) * 16u);

    constexpr int kTaps = 15; // ceil(3.75 * 4)
    float weights[16] = {};
    BuildGaussianWeights(weights, 3.75f);

    const int32_t minDim = (width < height) ? width : height;
    if ((minDim & ~1) < 16)
        return 0;

    int32_t shift = 1;
    int32_t levels = 0;
    int32_t reduced = 0;
    do
    {
        ++shift;
        reduced = minDim >> shift;
        ++levels;
    } while (reduced >= 8);

    if (levels <= 0 || levels >= 16)
        return 0;

    float accumLevel[17] = {};
    float prev = 0.0f;
    for (int32_t k = levels; k >= 0; --k)
    {
        const int32_t n = 1 << k;
        const int32_t hi = (n < kTaps) ? n : kTaps;
        const int32_t lo = ((n >> 1) < kTaps) ? (n >> 1) : kTaps;
        float acc = 0.0f;
        for (int32_t j = lo; j < hi; ++j)
            acc += weights[j];
        const float avg = (hi > lo) ? (acc / static_cast<float>(hi - lo)) : 0.0f;
        const float step = 1.0f / static_cast<float>(n);
        const float d = (avg - prev) / step;
        accumLevel[k] = accumLevel[k + 1] + d;
        outTable[k].delta = d;
        outTable[k].flag = static_cast<uint8_t>(step <= 1.0f ? 1u : 0u);
        prev = avg;
    }

    outTable[0].scale = static_cast<int32_t>(accumLevel[0] * 128.0f);
    int32_t result = levels;
    for (int32_t i = levels; i > 0; --i)
    {
        const float a = accumLevel[i];
        const float b = accumLevel[i - 1];
        const float ratio = (a == 0.0f || b == 0.0f) ? 0.0f : (a / b);
        const int32_t scaled = static_cast<int32_t>(ratio * 128.0f);
        if (scaled == 0)
            result = i - 1;
        else
            outTable[i].scale = scaled;
    }
    return result;
}

void ComputeMotionBlurTapWeights(float* outFloat4x8, float decay)
{
    if (!outFloat4x8)
        return;
    // 0x00657690: writes z (+2 float offset of each float4, stride 4 floats) for 8 taps: a^k / sum_{j=0..7} a^j.
    float p = 1.0f;
    float sum = 0.0f;
    for (int k = 0; k < 8; ++k)
    {
        outFloat4x8[k * 4 + 2] = p;
        sum += p;
        p *= decay;
    }
    if (sum != 0.0f)
    {
        const float inv = 1.0f / sum;
        for (int k = 0; k < 8; ++k)
            outFloat4x8[k * 4 + 2] *= inv;
    }
}

void BuildDebugFontGlyphTable(FontGlyph outGlyphs[256])
{
    if (!outGlyphs)
        return;
    std::memset(outGlyphs, 0, sizeof(FontGlyph) * 256u);
    // 0x00851ED0: 223 glyphs (character codes 32..254) packed into a 16x16 grid of 8x8 cells inside a 128x128 atlas.
    constexpr float kInvAtlas = 1.0f / 128.0f;
    for (int code = 0; code < 223; ++code)
    {
        const int x0 = (code & 15) * 8;
        const int y0 = (code >> 4) * 8;
        FontGlyph& g = outGlyphs[32 + code];
        g.u0 = (static_cast<float>(x0) + 0.25f) * kInvAtlas;
        g.v0 = (static_cast<float>(y0) + 0.25f) * kInvAtlas;
        g.u1 = (static_cast<float>(x0 + 8) + 0.25f) * kInvAtlas;
        g.v1 = (static_cast<float>(y0 + 8) + 0.25f) * kInvAtlas;
        g.advance = 8.0f;
        g.height = 8.0f;
        g.visible = 1;
    }
}

// ---------------------------------------------------------------------------------------------------------
// ViewportZState
// ---------------------------------------------------------------------------------------------------------

void ViewportZState::InitDefaults()
{
    std::memset(this, 0, sizeof(*this));
    vptrPlaceholder = 0x009C6C5Cu;
    flags = kViewportZDefaultFlags;
    ratioScale = -1.0f;
    invAspect075 = -1.0f;
    projX = -1.0f;
    projY = -1.0f;
    invProjX = -1.0f;
    invProjY = -1.0f;
    centerX = -1.0f;
    centerY = -1.0f;

    // 0x00780CE0: cameraState (+0x060) defaults.
    cameraState[0] = 0.0f;                    // +0x00 up.x
    cameraState[1] = 1.0f;                    // +0x04 up.y
    cameraState[2] = 0.0f;                    // +0x08 up.z
    cameraState[3] = BitsToFloat(0x3F666666u); // +0x0C 0.9f
    cameraState[4] = 45.0f;                   // +0x10
    cameraState[5] = 1.0f;                    // +0x14
    cameraState[6] = 0.05f;                   // +0x18
    cameraState[7] = 0.0005f;                 // +0x1C
    cameraState[8] = 1.0f;                    // +0x20
    cameraState[9] = 10000.0f;                // +0x24
    cameraState[10] = BitsToFloat(0x3F333333u); // +0x28 0.7f
    cameraState[11] = 500.0f;                 // +0x2C
    cameraState[12] = 0.5f;                   // +0x30
    cameraState[13] = 10000.0f;               // +0x34
    cameraState[14] = 0.0f;                   // +0x38
    cameraState[15] = 0.0f;                   // +0x3C
    cameraState[16] = 1.0f;                   // +0x40
    cameraState[17] = 20000.0f;               // +0x44
    InitCameraScatterCoefficients(cameraState, BitsToFloat(0x49BBCCECu), BitsToFloat(0x49D62890u),
                                  BitsToFloat(0x4A007EBDu));

    // 0x00665F40: HDR / bloom / tone-mapping defaults (+0x188..+0x1E0).
    hdrParams188[0] = BitsToFloat(0x3FC00C9Eu); // 1.500385f Bloom Luminance Scale
    hdrParams188[1] = BitsToFloat(0x40A00084u); // 5.000063f Bloom Bias
    hdrParams188[2] = BitsToFloat(0x3E4CCCCDu); // 0.2f      Bloom Scale
    hdrParams188[3] = BitsToFloat(0x3E4CCDD9u); // 0.200004f Bloom Star
    hdrParams188[4] = 0.0f;
    hdrParams188[5] = BitsToFloat(0x3ECCCCCDu); // 0.4f      ScreenLuminance
    hdrParams188[6] = 0.0f;
    hdrParams188[7] = 2.0f;                     // 2.0f      Fake HDR

    tintParams1A8[0] = 1.0f; // Tint Red
    tintParams1A8[1] = 1.0f; // Tint Green
    tintParams1A8[2] = 1.0f; // Tint Blue
    tintParams1A8[3] = 0.0f; // Tint Lerp

    toneMapParams1B8[0] = BitsToFloat(0x3F666666u); // 0.9f  Average Gray Level
    toneMapParams1B8[1] = 25.0f;                    // 25.0f White Level
    toneMapParams1B8[2] = BitsToFloat(0x3EE66666u); // 0.45f
    toneMapParams1B8[3] = 2.0f;

    postParams1C8[0] = BitsToFloat(0x3E4CCCCDu); // 0.2f
    postParams1C8[1] = BitsToFloat(0x3E99999Au); // 0.3f
    postParams1C8[2] = 1.0f;
    postParams1C8[3] = BitsToFloat(0x3DCCCCCDu); // 0.1f

    field1D8 = 0.0f;
    field1DC = 0.0f;
    field1E0 = 0.0f;
}

void ViewportZState::SetRect(int32_t rx, int32_t ry, int32_t rw, int32_t rh)
{
    x = rx;
    y = ry;
    w = rw;
    h = rh;
    centerX = static_cast<float>(rx) + static_cast<float>(rw) * 0.5f;
    centerY = static_cast<float>(ry) + static_cast<float>(rh) * 0.5f;
}

void ViewportZState::GetRect(int32_t* outX, int32_t* outY, int32_t* outW, int32_t* outH) const
{
    if (outX) *outX = x;
    if (outY) *outY = y;
    if (outW) *outW = w;
    if (outH) *outH = h;
}

void ViewportZState::UpdateFrustum(float fovRadians, float pixelRatio, float displayAspect, float lodParam0,
                                   float lodParam1)
{
    if (w <= 0 || h <= 0 || !(displayAspect > 0.0f))
        return;

    const float halfFov = fovRadians * 0.5f;
    const float cosHalf = std::cos(halfFov);
    if (std::fabs(cosHalf) < 1e-7f)
        return;

    const float tanHalf = std::sin(halfFov) / cosHalf;
    if (std::fabs(tanHalf) < 1e-7f)
        return;

    const float fw = static_cast<float>(w);
    const float fh = static_cast<float>(h);
    const float tanScale3700 = (tanHalf * 3700.0f) / fw;
    const float aspectScale = pixelRatio / displayAspect;

    tanHalfFov = tanHalf;
    lodTanScale = ComputeLodTanScale(fovRadians, lodParam0, lodParam1);
    invAspect075 = 0.75f * (fw / fh);
    ratioScale = fw / (tanHalf + tanHalf);
    projX = invAspect075 * tanHalf * aspectScale;
    projY = 0.75f * tanHalf;

    const float scaledAspect = invAspect075 * aspectScale;
    invProjX = (std::fabs(scaledAspect) > 1e-7f) ? (ratioScale / scaledAspect) : -1.0f;
    invProjY = (std::fabs(invAspect075) > 1e-7f) ? (ratioScale / invAspect075) : -1.0f;
    frustumScaleX = scaledAspect * tanScale3700;
    frustumScaleY = 0.75f * tanScale3700;
}

Mat4 ViewportZState::BuildProjectionMatrix(float nearZ, float farZ) const
{
    Mat4 m = {};
    if (projX > 0.0f && projY > 0.0f && farZ != nearZ)
    {
        const float q = farZ / (farZ - nearZ);
        m.m[0] = 1.0f / projX;     // _11
        m.m[5] = 1.0f / projY;     // _22
        m.m[10] = q;               // _33
        m.m[11] = 1.0f;            // _34
        m.m[14] = -(q * nearZ);    // _43
    }
    else
    {
        // Fallback default projection of 0x00843100 when no camera is bound (near = 0.049f, far = 100.0f).
        m.m[0] = 1.0f;
        m.m[5] = 1.0f;
        m.m[10] = 1.00049019f;
        m.m[11] = 1.0f;
        m.m[14] = -0.0490240231f;
    }
    return m;
}

Mat4 ViewportZState::BuildCameraProjectionMatrix(float cameraNear, float cameraFar, float* outEffectiveNear) const
{
    const float clampedNear = (cameraNear < 0.05f) ? 0.05f : cameraNear;
    const float effectiveNear = clampedNear - 0.001f;
    if (outEffectiveNear)
        *outEffectiveNear = effectiveNear;
    return BuildProjectionMatrix(effectiveNear, cameraFar);
}

ViewportRecord ViewportZState::ToViewportRecord(TargetHandle resolvedTarget) const
{
    ViewportRecord rec;
    rec.x = x;
    rec.y = y;
    rec.w = w;
    rec.h = h;
    rec.flags = flags;
    rec.target = resolvedTarget;
    return rec;
}

void ViewportZState::ApplyViewportRecord(const ViewportRecord& rec)
{
    SetRect(rec.x, rec.y, rec.w, rec.h);
    flags = rec.flags;
}

// ---------------------------------------------------------------------------------------------------------
// PerlinNoiseZState
// ---------------------------------------------------------------------------------------------------------

void PerlinNoiseZState::InitDefaults(uint32_t seed)
{
    persistence = 0.5f;
    octaves = 16;

    // 0x00657E40: 512 uniform random floats in [-1, 1] using MSVC's 15-bit rand() LCG, then 14-weight 3D smoothing.
    uint32_t state = seed;
    auto nextRand15 = [&state]() -> int32_t {
        state = state * 214013u + 2531011u;
        return static_cast<int32_t>((state >> 16) & 0x7FFFu);
    };

    float raw[512];
    const float kInvRandMax = BitsToFloat(0x38000100u); // ~1.0f / 32767.0f
    for (int i = 0; i < 512; ++i)
    {
        const float r = static_cast<float>(nextRand15()) * kInvRandMax - 0.5f;
        raw[i] = r + r;
    }

    const float kInv14 = BitsToFloat(0x3D924925u); // 1.0f / 14.0f
    for (int z = 0; z < 8; ++z)
    {
        const int zm = Wrap8(z - 1);
        const int zp = Wrap8(z + 1);
        for (int y = 0; y < 8; ++y)
        {
            const int ym = Wrap8(y - 1);
            const int yp = Wrap8(y + 1);
            for (int x = 0; x < 8; ++x)
            {
                const int xm = Wrap8(x - 1);
                const int xp = Wrap8(x + 1);
                auto at = [&raw](int ix, int iy, int iz) -> float { return raw[(iz * 8 + iy) * 8 + ix]; };
                const float center = at(x, y, z);
                const float neighbors = at(xm, y, z) + at(xp, y, z) + at(x, ym, z) + at(x, yp, z) + at(x, y, zm) +
                                        at(x, y, zp) + at(xm, ym, zm) + at(xp, yp, zp);
                baseNoiseGrid[(z * 8 + y) * 8 + x] = (center * 6.0f + neighbors) * kInv14;
            }
        }
    }

    // 0x00657B60: pre-evaluates fbmGrid[z][y][x] on the 8x8x8 integer lattice.
    for (int z = 0; z < 8; ++z)
        for (int y = 0; y < 8; ++y)
            for (int x = 0; x < 8; ++x)
                fbmGrid[(z * 8 + y) * 8 + x] = SampleFbm3D(static_cast<float>(x), static_cast<float>(y),
                                                           static_cast<float>(z));
}

float PerlinNoiseZState::SampleNoise3D(float x, float y, float z) const
{
    // 0x006582A0 + 0x00658580: wrapped 8x8x8 trilinear lattice sample scaled by 0.125f.
    const float flx = std::floor(x);
    const float fly = std::floor(y);
    const float flz = std::floor(z);
    const float fx = x - flx;
    const float fy = y - fly;
    const float fz = z - flz;
    const float omx = 1.0f - fx;
    const float omy = 1.0f - fy;
    const float omz = 1.0f - fz;

    const int ix1 = Wrap8(static_cast<int>(flx + 8.0f));
    const int iy1 = Wrap8(static_cast<int>(fly + 8.0f));
    const int iz1 = Wrap8(static_cast<int>(flz + 8.0f));
    const int ix0 = Wrap8(ix1 + 7);
    const int iy0 = Wrap8(iy1 + 7);
    const int iz0 = Wrap8(iz1 + 7);

    auto grid = [this](int ix, int iy, int iz) -> float {
        return baseNoiseGrid[(Wrap8(iz) * 8 + Wrap8(iy)) * 8 + Wrap8(ix)];
    };

    const float c000 = grid(ix0, iy0, iz0) * omx * omy * omz;
    const float c100 = grid(ix1, iy0, iz0) * fx * omy * omz;
    const float c010 = grid(ix0, iy1, iz0) * omx * fy * omz;
    const float c110 = grid(ix1, iy1, iz0) * fx * fy * omz;
    const float c001 = grid(ix0, iy0, iz1) * omx * omy * fz;
    const float c101 = grid(ix1, iy0, iz1) * fx * omy * fz;
    const float c011 = grid(ix0, iy1, iz1) * omx * fy * fz;
    const float c111 = grid(ix1, iy1, iz1) * fx * fy * fz;
    return (c000 + c100 + c010 + c110 + c001 + c101 + c011 + c111) * 0.125f;
}

float PerlinNoiseZState::SampleFbm3D(float x, float y, float z) const
{
    // 0x006581A0: sum_{k=0..octaves-1} SampleNoise3D(x * 2^k, y * 2^k, z * 2^k) * persistence^k.
    float sum = 0.0f;
    float freq = 1.0f;
    float amp = 1.0f;
    for (int32_t k = 0; k < octaves; ++k)
    {
        sum += SampleNoise3D(x * freq, y * freq, z * freq) * amp;
        freq += freq;
        amp *= persistence;
    }
    return sum;
}

// ---------------------------------------------------------------------------------------------------------
// RendererZState: constructor defaults, cleanup, and base-class Renderer_Z methods
// ---------------------------------------------------------------------------------------------------------

void RendererZState::ResetQueueItemDefaults(QueueItem& item)
{
    std::memset(item.raw, 0, sizeof(item.raw));
    item.setKind(1u);
    item.setRenderFlags(kQueueItemDefaultRenderFlags);
    item.setFeatureMaskAnd(0xFFFFu);
}

void RendererZState::InitDefaults(uint32_t noiseSeed)
{
    vptrPlaceholder = 0x009C6514u;
    InitFieldsDefaults(noiseSeed);
}

void RendererZState::InitFieldsDefaults(uint32_t noiseSeed)
{
    uint8_t* const body = reinterpret_cast<uint8_t*>(this) + offsetof(RendererZState, viewports);
    std::memset(body, 0, sizeof(*this) - offsetof(RendererZState, viewports));

    for (int i = 0; i < kRendererZViewportSlots; ++i)
        viewports[i].InitDefaults();

    nbViewports = 0;
    activeViewport = 0;
    width = 100;
    height = 100;
    renderFlagMaskOr = 0x0000u;
    renderFlagMaskAnd = 0xFFFFu;

    ResetQueueItemDefaults(currentItem);
    ResetQueueItemDefaults(appliedItem);

    lodDistScale = 10.0f;
    lodBias2 = -1.0f;
    lodRender = 8;
    lodFlag = 1;
    queueBufferIdx = 0u;
    blinkTimer = 0.0f;

    envScale[0] = 1.0f;
    envScale[1] = 1.0f;
    envScale[2] = 1.0f;

    lightingType = 0u;
    maxAnisotropy = 1;
    mipmapLodBias = 0.0f;
    prevMipmapLodBias = -1.0f;
    engineFlags = kEngineFlagDefault;

    defaultColor4[0] = 0.5f;
    defaultColor4[1] = 0.5f;
    defaultColor4[2] = 0.5f;
    defaultColor4[3] = 1.0f;

    axisZ[0] = 0.0f;
    axisZ[1] = 0.0f;
    axisZ[2] = 1.0f;

    axisX[0] = 1.0f;
    axisX[1] = 0.0f;
    axisX[2] = 0.0f;

    field_1140 = 10.0f;
    motionBlurScale = 34.0f;
    motionBlurMinRadius = 0.0f;
    motionBlurMaxRadius = 1.0f;
    motionBlurFallOff = 6.0f;
    motionBlurWeightDecrease = BitsToFloat(0x3F733333u); // 0.95f

    // 0x0064FFDB..0x0065002B: default debug lighting colors (+0x121C..+0x1248).
    lightingColors[0][0] = 0.0f;
    lightingColors[0][1] = BitsToFloat(0x3D008081u); // 8 / 255
    lightingColors[0][2] = BitsToFloat(0x3E20A0A1u); // 40 / 255
    lightingColors[1][0] = 0.0f;
    lightingColors[1][1] = 0.0f;
    lightingColors[1][2] = 0.0f;
    lightingColors[2][0] = 1.0f;
    lightingColors[2][1] = 1.0f;
    lightingColors[2][2] = 0.0f;
    lightingColors[3][0] = 1.0f;
    lightingColors[3][1] = 1.0f;
    lightingColors[3][2] = 0.0f;

    displayAspect = BitsToFloat(0x3FAAAAABu); // 4.0f / 3.0f
    perfTimers[0] = 30.0f;
    perfTimers[1] = 0.0f;
    perfTimers[2] = 30.0f;
    perfTimers[3] = 0.0f;
    perfTimers[4] = 30.0f;

    // 0x0064FCCE..0x0064FD11: embedded Thread_Z defaults at +0x1278.
    compileThreadObj[0] = 0x009C5C08u; // Thread_Z vtable
    compileThreadObj[4] = 0x00010000u; // +0x1288 stackSize = 64 KiB
    compileThreadObj[6] = 2u;          // +0x1290 priority = 2
    compileThreadObj[11] = 1u;         // +0x12A4

    debugRefreshCountdown = 0.0f;
    smoothedGpuFps = 60.0f;
    smoothedCpuFps = 60.0f;
    smoothedFps = 60.0f;

    perlinNoise.InitDefaults(noiseSeed);
}

void RendererZState::CleanupBaseResources()
{
    DynArrayFreeAllBuffers(vertexBuffersPacked, vertexBuffersPtr);
    DynArrayFreeAllBuffers(indexBuffersPacked, indexBuffersPtr);
}

void RendererZState::SetSize(int32_t newWidth, int32_t newHeight, uint32_t selfGuestAddr)
{
    // 0x006514C0: sets +0x0D10/+0x0D14, viewports[4] (+0x08B4) and viewports[5] (+0x0AE0).
    width = newWidth;
    height = newHeight;

    viewports[4].SetRect(0, 0, newWidth, newHeight);
    viewports[4].rendererPtr = selfGuestAddr;

    viewports[5].SetRect(0, 0, newWidth, newHeight);
    viewports[5].rendererPtr = selfGuestAddr;
    viewports[5].flags |= kViewportZManualDrawFlag;
}

void RendererZState::SetRenderFlagMasks(uint16_t maskOr, uint16_t maskAnd)
{
    // 0x00658F00
    renderFlagMaskOr = maskOr;
    renderFlagMaskAnd = maskAnd;
    const uint16_t combined = static_cast<uint16_t>((maskOr | kQueueItemDefaultRenderFlags) & maskAnd);
    currentItem.setRenderFlags(combined);
}

void RendererZState::EnableViewportFlags(uint32_t flagMask)
{
    // 0x006516F0
    for (int32_t i = 0; i < nbViewports && i < kRendererZViewportSlots; ++i)
        viewports[i].flags |= flagMask;
}

void RendererZState::DisableViewportFlags(uint32_t flagMask)
{
    // 0x00651720
    for (int32_t i = 0; i < nbViewports && i < kRendererZViewportSlots; ++i)
        viewports[i].flags &= ~flagMask;
}

int32_t RendererZState::FindViewportAtPoint(int32_t px, int32_t py) const
{
    // 0x00652B50: strict interior test (x < px < x + w && y < py < y + h) across 0..nbViewports-1.
    for (int32_t i = 0; i < nbViewports && i < kRendererZViewportSlots; ++i)
    {
        const ViewportZState& vp = viewports[i];
        if (px > vp.x && px < vp.x + vp.w && py > vp.y && py < vp.y + vp.h)
            return i;
    }
    return -1;
}

void RendererZState::SyncToHooks(const RendererZHooks* hooks) const
{
    if (!hooks)
        return;
    if (hooks->sharedQueueItem)
        *hooks->sharedQueueItem = currentItem;
    if (hooks->syncViewportRecord)
    {
        for (int i = 0; i < kRendererZViewportSlots; ++i)
            hooks->syncViewportRecord(i, viewports[i].ToViewportRecord(), hooks->user);
    }
    if (hooks->syncDerivedConstants)
    {
        hooks->syncDerivedConstants(motionBlurMinRadius, motionBlurMaxRadius, motionBlurFallOff, viewports[0].field1DC,
                                    motionBlurWeightDecrease, hooks->user);
    }
}

bool RendererZState::BaseInitResolution(int32_t newWidth, int32_t newHeight, float* outGlobalPixelRatio,
                                        uint32_t selfGuestAddr)
{
    // Slot 1, 0x00651470
    SetSize(newWidth, newHeight, selfGuestAddr);
    if (outGlobalPixelRatio)
        *outGlobalPixelRatio = BitsToFloat(0x3FAAAAABu);
    gaussianLevelCount = ComputeGaussianPyramidTable(newHeight, newWidth, gaussianTapTable);
    return true;
}

void RendererZState::BasePreRender(float dt, const RendererZHooks* hooks)
{
    // Slot 6, 0x00652900: calls slot 106 (Virtual106) first, then trims per-viewport World_Z scratch lists if dt != 0.
    if (hooks && hooks->backend)
        hooks->backend->Virtual106();

    if (dt == 0.0f || nbViewports <= 0)
        return;

    for (int32_t i = 0; i < nbViewports && i < kRendererZViewportSlots; ++i)
    {
        const uint32_t wh = viewports[i].worldHandle;
        void* world = ResolveViaHooks(hooks, wh);
        if (!world)
            continue;
        if (hooks && hooks->onTrimWorldScratch)
        {
            hooks->onTrimWorldScratch(wh, world, hooks->user);
        }
        else
        {
            auto* wBytes = static_cast<uint8_t*>(world);
            TrimGuestDynArrayHeader(wBytes + 0x170u, false);
            TrimGuestDynArrayHeader(wBytes + 0x180u, false);
            TrimGuestDynArrayHeader(wBytes + 0x188u, false);
            TrimGuestDynArrayHeader(wBytes + 0x178u, false);
        }
    }
}

void RendererZState::BaseSetupViewport(int32_t vpIndex, float dt, const RendererZHooks* hooks)
{
    // Slot 7, 0x00651810
    if (vpIndex < 0 || vpIndex >= kRendererZViewportSlots)
        return;

    BaseSetActiveViewport(vpIndex, hooks);

    if (hooks)
    {
        if (hooks->syncViewportRecord)
            hooks->syncViewportRecord(vpIndex, viewports[vpIndex].ToViewportRecord(), hooks->user);
        if (vpIndex == 0 && hooks->syncDerivedConstants)
        {
            hooks->syncDerivedConstants(motionBlurMinRadius, motionBlurMaxRadius, motionBlurFallOff,
                                        viewports[0].field1DC, motionBlurWeightDecrease, hooks->user);
        }
        if (hooks->onDrawViewportWorld)
            hooks->onDrawViewportWorld(*this, vpIndex, dt, hooks->user);
    }

    // 0x0066690B: Viewport_Z::Draw sets currentItem.sortA (+0x0D21) = 4 after dispatching world objects.
    currentItem.raw[0x05] = 4u;
    if (hooks && hooks->sharedQueueItem)
        hooks->sharedQueueItem->raw[0x05] = 4u;

    if (vpIndex != 5)
        return;

    // Viewport 5 (0x006518E2..0x0065285A): HUD / debug stats overlay pass.
    if (hooks && hooks->backend)
        hooks->backend->SetMaterial(nullptr);
    BaseSetMaterial(0u, hooks);

    if (dt > 0.0f)
    {
        perfTimers[4] = 1.0f / dt;
        smoothedFps = SmoothExponentialZ(smoothedFps, perfTimers[4], 1.1f, dt);
    }

    if (!hooks || !hooks->enableDebugOverlay)
        return;

    const float gpuTarget = (perfTimers[0] > 0.0001f) ? (1.0f / perfTimers[0]) : 1.0f;
    const float cpuTarget = (perfTimers[2] > 0.0001f) ? (1.0f / perfTimers[2]) : 1.0f;
    smoothedGpuFps = SmoothExponentialZ(smoothedGpuFps, gpuTarget, 1.1f, dt);
    smoothedCpuFps = SmoothExponentialZ(smoothedCpuFps, cpuTarget, 1.1f, dt);

    blinkTimer = (blinkTimer >= 0.4f) ? (blinkTimer - dt) : (blinkTimer + dt);
    debugRefreshCountdown -= dt;
    if (!(0.0f < debugRefreshCountdown))
    {
        debugRefreshCountdown = 0.1f;
        const float safeFps = (smoothedFps > 0.0001f) ? smoothedFps : 0.0001f;
        const float frameMs = 1000.0f / safeFps;
        const char* vsyncTag = (engineFlags & kEngineFlagVsync) ? "Vsynced" : "";
        std::snprintf(debugTimeStr, sizeof(debugTimeStr), "Time 00:00:00");
        std::snprintf(debugFpsStr, sizeof(debugFpsStr), "Fps %.1f (%.2f ms) %s", static_cast<double>(smoothedFps),
                      static_cast<double>(frameMs), vsyncTag);
        std::snprintf(debugGpuStr, sizeof(debugGpuStr), "Gpu %.1f", static_cast<double>(smoothedGpuFps));
        std::snprintf(debugCpuStr, sizeof(debugCpuStr), "Cpu %.1f", static_cast<double>(smoothedCpuFps));
    }

    if (hooks->backend)
    {
        const Vec2f p0 = {0.0f, 0.0f};
        const Vec2f p1 = {static_cast<float>(width), 16.0f};
        const float uvZero[2] = {0.0f, 0.0f};
        const Vec4f borderColor = {0.0f, 0.0f, 0.5f, 1.0f};
        hooks->backend->DrawQuadRect(&p0, &p1, uvZero, uvZero, &borderColor, &borderColor, 0.1f, 1u);

        const Vec4f textColor = {1.0f, 1.0f, 1.0f, 1.0f};
        Vec2f cursor = {static_cast<float>(width - 210), static_cast<float>(height - 24)};
        hooks->backend->DrawString(&cursor, debugTimeStr, &textColor, 0.05f, 1, 1u);
        cursor.y -= 8.0f;
        hooks->backend->DrawString(&cursor, debugFpsStr, &textColor, 0.05f, 1, 1u);
    }
}

void RendererZState::BaseDrawActiveViewports(float dt, const RendererZHooks* hooks)
{
    // Slot 8, 0x00652870: draws active split-screen viewports 0..nbViewports-1, then global viewports 4..5,
    // skipping any viewport with flag bit 0x200000 set.
    auto dispatchSlot7 = [this, dt, hooks](int32_t idx) {
        if (hooks && hooks->backend)
            hooks->backend->SetupViewport(idx, dt);
        else
            BaseSetupViewport(idx, dt, hooks);
    };

    for (int32_t i = 0; i < nbViewports && i < 4; ++i)
    {
        if ((viewports[i].flags & kViewportZManualDrawFlag) == 0u)
            dispatchSlot7(i);
    }
    for (int32_t i = 4; i < kRendererZViewportSlots; ++i)
    {
        if ((viewports[i].flags & kViewportZManualDrawFlag) == 0u)
            dispatchSlot7(i);
    }
}

int8_t RendererZState::BaseTrimPools(const RendererZHooks* hooks)
{
    // Slot 12, 0x00773530 -> 0x00773480
    if (hooks && hooks->onTrimPools)
        hooks->onTrimPools(*this, hooks->user);
    return 1;
}

void RendererZState::BaseInitViewports(int32_t splitCount, uint32_t selfGuestAddr)
{
    // Slot 15, 0x00651560: partitions (0, 0, width, height) for 1..4 split-screen viewports.
    switch (splitCount)
    {
    case 1:
        nbViewports = 1;
        viewports[0].SetRect(0, 0, width, height);
        break;
    case 2:
    {
        nbViewports = 2;
        const int32_t halfW = width >> 1;
        viewports[0].SetRect(0, 0, halfW - 1, height);
        viewports[1].SetRect(halfW + 1, 0, halfW - 1, height);
        break;
    }
    case 3:
    {
        nbViewports = 3;
        const int32_t halfW = width >> 1;
        const int32_t halfH = height >> 1;
        viewports[0].SetRect(0, 0, halfW - 1, halfH - 1);
        viewports[1].SetRect(halfW + 1, 0, halfW - 1, halfH - 1);
        viewports[2].SetRect(0, halfH + 1, halfW - 1, halfH - 1);
        break;
    }
    case 4:
    {
        nbViewports = 4;
        const int32_t halfW = width >> 1;
        const int32_t halfH = height >> 1;
        viewports[0].SetRect(0, 0, halfW - 1, halfH - 1);
        viewports[1].SetRect(halfW + 1, 0, halfW - 1, halfH - 1);
        viewports[2].SetRect(0, halfH + 1, halfW - 1, halfH - 1);
        viewports[3].SetRect(halfW + 1, halfH + 1, halfW - 1, halfH - 1);
        break;
    }
    default:
        break;
    }

    for (int32_t i = 0; i < nbViewports && i < kRendererZViewportSlots; ++i)
        viewports[i].rendererPtr = selfGuestAddr;
}

void RendererZState::BaseGetActiveProjectionParams(float* out0, float* out1, float* out2, float* out3,
                                                   float* out4) const
{
    // Slot 16 base, 0x00658C80
    if (out0) *out0 = activeFrustum[0];
    if (out1) *out1 = activeFrustum[1];
    if (out2) *out2 = activeFrustum[2];
    if (out3) *out3 = activeFrustum[3];
    if (out4) *out4 = activeFrustum[4];
}

void RendererZState::GetActiveProjectionParamsD3D(float* out0, float* out1, float* out2, float* out3, float* out4) const
{
    // Slot 16 D3D_Renderer_Z override, 0x00843840 (negates activeFrustum[1] for top-down screen Y).
    if (out0) *out0 = activeFrustum[0];
    if (out1) *out1 = -activeFrustum[1];
    if (out2) *out2 = activeFrustum[2];
    if (out3) *out3 = activeFrustum[3];
    if (out4) *out4 = activeFrustum[4];
}

bool RendererZState::QueryViewportProjectionD3D(int32_t vpIndex, float* out0, float* out1, float* out2, float* out3,
                                                float* out4, const RendererZHooks* hooks) const
{
    // Slot 17 D3D_Renderer_Z override, 0x00843890
    if (vpIndex < 0 || vpIndex >= kRendererZViewportSlots)
        return false;
    const ViewportZState& vp = viewports[vpIndex];
    if (!ResolveViaHooks(hooks, vp.cameraNodeHandle))
        return false;
    if (out0) *out0 = vp.invProjX;
    if (out1) *out1 = -vp.invProjY;
    if (out2) *out2 = 1.0f;
    if (out3) *out3 = vp.centerX;
    if (out4) *out4 = vp.centerY;
    return true;
}

void RendererZState::BaseSetClearColor(const Vec4f& color, Vec4f* outGlobalClearColor)
{
    // Slot 22, 0x00658C00: writes global clear color 0x00A06600.
    if (outGlobalClearColor)
        *outGlobalClearColor = color;
}

void RendererZState::BaseSetMaterial(uint32_t materialAddr, const RendererZHooks* hooks)
{
    // Slot 43 base, 0x00658AC0: writes currentItem.material (+0x0D30).
    currentItem.setMaterial(materialAddr);
    if (hooks && hooks->sharedQueueItem)
        hooks->sharedQueueItem->setMaterial(materialAddr);
}

void RendererZState::BaseSetSpecialBitmap(uint32_t bitmapAddr, int32_t slotIdx, const RendererZHooks* hooks)
{
    // Slot 44, 0x00658AA0: writes currentItem.specialBitmap(slotIdx) (+0x0D34 + 4*slotIdx).
    currentItem.setSpecialBitmap(slotIdx, bitmapAddr);
    if (hooks && hooks->sharedQueueItem)
        hooks->sharedQueueItem->setSpecialBitmap(slotIdx, bitmapAddr);
}

void RendererZState::BaseSetAnimatedSpecialBitmap(uint32_t animBitmapAddr, int32_t slotIdx, const RendererZHooks* hooks)
{
    // Slot 45, 0x00658A50: calls animBitmap->vftable[10](currentItem.depthKey); stores animBitmapAddr on non-zero, else 0.
    uint32_t boundAddr = 0u;
    if (animBitmapAddr != 0u && hooks && hooks->evalAnimatedBitmap)
    {
        if (hooks->evalAnimatedBitmap(animBitmapAddr, currentItem.depthKey(), hooks->user))
            boundAddr = animBitmapAddr;
    }
    BaseSetSpecialBitmap(boundAddr, slotIdx, hooks);
}

void RendererZState::BaseSetDefaultMaterial(const RendererZHooks* hooks)
{
    // Slot 60, 0x00652B00: resolves gData->defaultMaterialHandle (+0x44 of 0x00A7C0BC) via 0x00A7C088 and calls slot 43.
    const EngineMaterial* resolvedMat = nullptr;
    uint32_t matGuestAddr = 0u;

    if (hooks)
    {
        if (void* obj = ResolveViaHooks(hooks, hooks->defaultMaterialHandle))
        {
            resolvedMat = static_cast<const EngineMaterial*>(obj);
#if UINTPTR_MAX == 0xFFFFFFFFu
            matGuestAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj));
#else
            matGuestAddr = hooks->defaultMaterialGuestAddr ? hooks->defaultMaterialGuestAddr : hooks->defaultMaterialHandle;
#endif
        }
        else if (hooks->defaultMaterial)
        {
            resolvedMat = hooks->defaultMaterial;
#if UINTPTR_MAX == 0xFFFFFFFFu
            matGuestAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(hooks->defaultMaterial));
#else
            matGuestAddr = hooks->defaultMaterialGuestAddr;
#endif
        }
    }

    BaseSetMaterial(matGuestAddr, hooks);
    if (hooks && hooks->backend)
        hooks->backend->SetMaterial(resolvedMat);
}

uint16_t RendererZState::BaseReleaseBitmapSlot(uint16_t slotId, const RendererZHooks* hooks)
{
    // Slot 62, 0x00658940: calls slot 61 ReleaseTextureSlot(slotId) and returns 0xFFFF.
    if (hooks && hooks->backend)
        hooks->backend->ReleaseTextureSlot(slotId);
    return 0xFFFFu;
}

BaseCpuBuffer* RendererZState::BaseCreateVertexBuffer(uint32_t lengthBytes, uint32_t flags)
{
    // Slot 64, 0x007731B0
    auto* wrapper = static_cast<BaseCpuBuffer*>(std::malloc(sizeof(BaseCpuBuffer)));
    if (!wrapper)
        return nullptr;
    wrapper->vptrPlaceholder = 0x009D13F4u;
    wrapper->byteSize = lengthBytes;
    wrapper->flags = flags;
    wrapper->isIndexBuffer = false;
    wrapper->data = static_cast<uint8_t*>(std::malloc(lengthBytes ? lengthBytes : 1u));
    if (!wrapper->data || !DynArrayPushBuffer(vertexBuffersPacked, vertexBuffersPtr, wrapper))
    {
        std::free(wrapper->data);
        std::free(wrapper);
        return nullptr;
    }
    return wrapper;
}

BaseCpuBuffer* RendererZState::BaseCreateIndexBuffer(uint32_t indexCount, uint32_t flags)
{
    // Slot 65, 0x00773200 (16-bit indices: byte length = indexCount * 2)
    auto* wrapper = static_cast<BaseCpuBuffer*>(std::malloc(sizeof(BaseCpuBuffer)));
    if (!wrapper)
        return nullptr;
    const uint32_t lengthBytes = indexCount * 2u;
    wrapper->vptrPlaceholder = 0x009D1410u;
    wrapper->byteSize = lengthBytes;
    wrapper->flags = flags;
    wrapper->isIndexBuffer = true;
    wrapper->data = static_cast<uint8_t*>(std::malloc(lengthBytes ? lengthBytes : 1u));
    if (!wrapper->data || !DynArrayPushBuffer(indexBuffersPacked, indexBuffersPtr, wrapper))
    {
        std::free(wrapper->data);
        std::free(wrapper);
        return nullptr;
    }
    return wrapper;
}

void RendererZState::BaseDestroyVertexBuffer(BaseCpuBuffer* buffer)
{
    // Slot 66, 0x00773250
    DynArrayRemoveBuffer(vertexBuffersPacked, vertexBuffersPtr, buffer);
}

void RendererZState::BaseDestroyIndexBuffer(BaseCpuBuffer* buffer)
{
    // Slot 67, 0x007732B0
    DynArrayRemoveBuffer(indexBuffersPacked, indexBuffersPtr, buffer);
}

void RendererZState::BaseSetEnvLightingScale(float dirScale, float ambScale, float extraScale)
{
    // Slot 71, 0x00657200
    envScale[0] = dirScale;
    envScale[1] = ambScale;
    envScale[2] = extraScale;
}

void RendererZState::BaseGetEnvLightingScale(float* outDirScale, float* outAmbScale, float* outExtraScale) const
{
    // Slot 72, 0x00657230
    if (outDirScale) *outDirScale = envScale[0];
    if (outAmbScale) *outAmbScale = envScale[1];
    if (outExtraScale) *outExtraScale = envScale[2];
}

void RendererZState::BaseApplyDebugHighlightColors(Vec3f* outCol0, Vec3f* outCol1, uint32_t nodeFlags2C) const
{
    // Slot 73, 0x006588C0: writes lightingColors[2..3] (+0x1234..+0x1248) when bit 0x20000000 is set on node+0x2C.
    if ((nodeFlags2C & 0x20000000u) == 0u)
        return;
    if (outCol0)
    {
        outCol0->x = lightingColors[2][0];
        outCol0->y = lightingColors[2][1];
        outCol0->z = lightingColors[2][2];
    }
    if (outCol1)
    {
        outCol1->x = lightingColors[3][0];
        outCol1->y = lightingColors[3][1];
        outCol1->z = lightingColors[3][2];
    }
}

void RendererZState::BaseSetDebugLightingColors(const Vec3f& ambOverride, const Vec3f& dirOverride,
                                                const Vec3f& debugCol0, const Vec3f& debugCol1)
{
    // Slot 74, 0x00658840
    lightingColors[0][0] = ambOverride.x;
    lightingColors[0][1] = ambOverride.y;
    lightingColors[0][2] = ambOverride.z;
    lightingColors[1][0] = dirOverride.x;
    lightingColors[1][1] = dirOverride.y;
    lightingColors[1][2] = dirOverride.z;
    lightingColors[2][0] = debugCol0.x;
    lightingColors[2][1] = debugCol0.y;
    lightingColors[2][2] = debugCol0.z;
    lightingColors[3][0] = debugCol1.x;
    lightingColors[3][1] = debugCol1.y;
    lightingColors[3][2] = debugCol1.z;
}

uint32_t RendererZState::BaseMarkHandles(const RendererZHooks* hooks) const
{
    // Slot 77, 0x00650F80: walks all 6 viewport renderTargetHandles (+0x2C + i*0x22C) and all 40 named
    // render-target handles (+0x0FF0..+0x108C) in the exact order of 0x00650F80.
    if (!hooks || !hooks->resolveHandle)
        return 0u;

    uint32_t marked = 0u;
    auto markOne = [&](uint32_t h) {
        if (void* obj = ResolveViaHooks(hooks, h))
        {
            ++marked;
            if (hooks->onMarkHandle)
                hooks->onMarkHandle(h, obj, hooks->user);
        }
    };

    for (int i = 0; i < kRendererZViewportSlots; ++i)
        markOne(viewports[i].renderTargetHandle);

    for (int i = 0; i < 4; ++i)
    {
        markOne(shadowSliceMaterialHandles[i]);
        markOne(shadowSliceTargetHandles[i]);
        markOne(shadowSliceZBufferHandles[i]);
    }

    markOne(cubeMapMaterialHandle);
    markOne(cubeMapBitmapHandle);

    for (int i = 0; i < 6; ++i)
    {
        markOne(cubeFaceMaterialHandles[i]);
        markOne(cubeFaceBitmapHandles[i]);
        markOne(cubeMapZHandles[i]);
    }

    markOne(extraTargetMaterialHandle);
    markOne(extraTargetBitmapHandle);
    markOne(gBufferMaterialHandle);
    markOne(gBufferBitmapHandle);
    markOne(zBufferMaterialHandle);
    markOne(zBufferBitmapHandle);
    markOne(lightBufferMaterialHandle);
    markOne(lightBufferBitmapHandle);

    return marked;
}

void RendererZState::BaseSetActiveCameraPos(const Vec3f& pos)
{
    // Slot 78, 0x006587F0
    activeCamPos[0] = pos.x;
    activeCamPos[1] = pos.y;
    activeCamPos[2] = pos.z;
}

void RendererZState::BaseApplyDirectionalLighting(uint32_t drawInfoFlags110, Vec3f* inoutColor, const Vec3f& normal,
                                                  const BaseDirLight& light) const
{
    // Slot 79, 0x00657260
    if (!inoutColor)
        return;

    float ambR, ambG, ambB;
    float dirR, dirG, dirB;
    if ((drawInfoFlags110 & 0x280u) != 0u)
    {
        ambR = lightingColors[0][0];
        ambG = lightingColors[0][1];
        ambB = lightingColors[0][2];
        dirR = lightingColors[1][0];
        dirG = lightingColors[1][1];
        dirB = lightingColors[1][2];
    }
    else
    {
        dirR = light.color.x * envScale[0];
        dirG = light.color.y * envScale[0];
        dirB = light.color.z * envScale[0];
        ambR = light.ambient.x * envScale[1];
        ambG = light.ambient.y * envScale[1];
        ambB = light.ambient.z * envScale[1];
    }

    float ndotl = light.direction.x * normal.x + light.direction.y * normal.y + light.direction.z * normal.z;
    if (!(0.0f < ndotl))
        ndotl = 0.0f;
    else if (ndotl > 1.0f)
        ndotl = 1.0f;

    auto clamp01 = [](float v) -> float {
        if (!(0.0f < v)) return 0.0f;
        if (v > 1.0f) return 1.0f;
        return v;
    };

    inoutColor->x = clamp01(inoutColor->x * (dirR * ndotl + ambR));
    inoutColor->y = clamp01(inoutColor->y * (dirG * ndotl + ambG));
    inoutColor->z = clamp01(inoutColor->z * (dirB * ndotl + ambB));
}

void RendererZState::BaseApplyPlaneFadeAlpha(Vec4f* inoutPosAlpha, const Vec4f& plane) const
{
    // Slot 80, 0x006573F0
    if (!inoutPosAlpha)
        return;
    float d = inoutPosAlpha->x * plane.x + inoutPosAlpha->y * plane.y + inoutPosAlpha->z * plane.z + plane.w;
    if (!(0.0f < d))
        d = 0.0f;
    else if (d > 255.0f)
        d = 255.0f;
    const float kInv255 = BitsToFloat(0x3B808081u);
    inoutPosAlpha->w = 1.0f - d * kInv255;
}

int32_t RendererZState::BaseOptimizeVertices(const void* /*indices*/, uint32_t /*faceCount*/, int32_t vertexCount,
                                             bool /*is32BitIndices*/, uint32_t* vertexRemap) const
{
    // Slot 99, 0x006586B0
    if (vertexCount <= 0)
        return 0;
    if (vertexRemap)
    {
        for (int32_t i = 0; i < vertexCount; ++i)
            vertexRemap[i] = static_cast<uint32_t>(i);
    }
    return vertexCount;
}

int32_t RendererZState::BaseOptimizeFaces(void* /*indices*/, int32_t faceCount, uint32_t /*vertexCount*/,
                                          uint8_t /*is32BitIndices*/, uint32_t* faceRemap) const
{
    // Slot 100, 0x00658690
    if (faceCount <= 0)
        return 0;
    if (faceRemap)
    {
        for (int32_t i = 0; i < faceCount; ++i)
            faceRemap[i] = static_cast<uint32_t>(i);
    }
    return faceCount;
}

void RendererZState::BaseBeginAviCapture(int32_t /*fps*/, int32_t /*quality*/, uint32_t* inoutGlobalFlagsLow)
{
    // Slot 103, 0x00658650
    engineFlags |= kEngineFlagAviCapture;
    if (inoutGlobalFlagsLow)
        *inoutGlobalFlagsLow &= ~0x10u;
}

void RendererZState::BaseEndAviCapture()
{
    // Slot 104, 0x00658640
    engineFlags &= ~kEngineFlagAviCapture;
}

void RendererZState::BaseSetActiveViewport(int32_t vpIndex, const RendererZHooks* hooks)
{
    // Slot 105, 0x00651770
    BaseSetActiveCameraPos(Vec3f{0.0f, 0.0f, 0.0f});
    if (hooks && hooks->backend)
        hooks->backend->Virtual106();

    currentItem.setVariant(lightingType); // +0x10E9 -> +0x0D24
    if (hooks && hooks->sharedQueueItem)
        hooks->sharedQueueItem->setVariant(lightingType);

    if (vpIndex < 0 || vpIndex >= kRendererZViewportSlots)
        return;

    activeViewport = static_cast<int8_t>(vpIndex);
    const ViewportZState& vp = viewports[vpIndex];
    activeFrustum[0] = vp.invProjX; // +0x124C
    activeFrustum[1] = vp.invProjY; // +0x1250
    activeFrustum[3] = vp.centerX;  // +0x1258
    activeFrustum[4] = vp.centerY;  // +0x125C
}

} // namespace fuelgx
