// Portable part of the uniform upload; see uniform_layout.h. No sceGxm call here.
#include "uniform_layout.h"

#include <math.h>
#include <string.h>

namespace fuelgx
{
namespace uniform
{

// ---- matrices ----------------------------------------------------------------------------------------------

void Transpose4(const float in[16], float out[16])
{
    float t[16];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 4; ++c) t[c * 4 + r] = in[r * 4 + c];
    memcpy(out, t, sizeof(t));
}

bool Inverse4(const float in[16], float out[16])
{
    const float* m = in;
    float inv[16];
    inv[0] = m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15] + m[9] * m[7] * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15] - m[8] * m[7] * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] = m[4] * m[9] * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15] + m[8] * m[7] * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14] - m[8] * m[6] * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];
    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15] - m[9] * m[3] * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] = m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15] + m[8] * m[3] * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9] * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15] - m[8] * m[3] * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9] * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14] + m[8] * m[2] * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];
    inv[2] = m[1] * m[6] * m[15] - m[1] * m[7] * m[14] - m[5] * m[2] * m[15] + m[5] * m[3] * m[14] + m[13] * m[2] * m[7] - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6] * m[15] + m[0] * m[7] * m[14] + m[4] * m[2] * m[15] - m[4] * m[3] * m[14] - m[12] * m[2] * m[7] + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5] * m[15] - m[0] * m[7] * m[13] - m[4] * m[1] * m[15] + m[4] * m[3] * m[13] + m[12] * m[1] * m[7] - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6] * m[13] + m[4] * m[1] * m[14] - m[4] * m[2] * m[13] - m[12] * m[1] * m[6] + m[12] * m[2] * m[5];
    inv[3] = -m[1] * m[6] * m[11] + m[1] * m[7] * m[10] + m[5] * m[2] * m[11] - m[5] * m[3] * m[10] - m[9] * m[2] * m[7] + m[9] * m[3] * m[6];
    inv[7] = m[0] * m[6] * m[11] - m[0] * m[7] * m[10] - m[4] * m[2] * m[11] + m[4] * m[3] * m[10] + m[8] * m[2] * m[7] - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7] * m[9] + m[4] * m[1] * m[11] - m[4] * m[3] * m[9] - m[8] * m[1] * m[7] + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5] * m[10] - m[0] * m[6] * m[9] - m[4] * m[1] * m[10] + m[4] * m[2] * m[9] + m[8] * m[1] * m[6] - m[8] * m[2] * m[5];
    const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (det < 1e-30f && det > -1e-30f)
    {
        for (int i = 0; i < 16; ++i) out[i] = (i % 5 == 0) ? 1.0f : 0.0f;
        return false;
    }
    const float d = 1.0f / det;
    for (int i = 0; i < 16; ++i) out[i] = inv[i] * d;
    return true;
}

void ApplyClipFixup(float regs[16], const ClipFixup& f)
{
    float* y = regs + 4;
    float* z = regs + 8;
    const float* w = regs + 12;
    if (f.flipY)
        for (int i = 0; i < 4; ++i) y[i] = -y[i];
    if (f.z == ZClip::MinusWToW)
        for (int i = 0; i < 4; ++i) z[i] = 2.0f * z[i] - w[i];
}

// ---- register shadow ---------------------------------------------------------------------------------------

void RegisterFile::Reset()
{
    memset(regs_, 0, sizeof(regs_));
    memset(dirty_, 0, sizeof(dirty_));
}

int RegisterFile::Write(int first, int count, const float* src)
{
    if (first < 0 || count <= 0 || first >= kVertexRegisterCount) return 0;
    if (first + count > kVertexRegisterCount) count = kVertexRegisterCount - first;
    int changed = 0;
    for (int i = 0; i < count; ++i)
    {
        float* d = regs_ + 4 * (first + i);
        uint32_t a[4], b[4]; // bit compare without a library call per register
        memcpy(a, d, 16);
        memcpy(b, src + 4 * i, 16);
        if (((a[0] ^ b[0]) | (a[1] ^ b[1]) | (a[2] ^ b[2]) | (a[3] ^ b[3])) != 0u)
        {
            memcpy(d, b, 16);
            dirty_[(first + i) >> 6] |= 1ull << ((first + i) & 63);
            ++changed;
        }
    }
    return changed;
}

bool RegisterFile::IsDirty(int reg) const
{
    return reg >= 0 && reg < kVertexRegisterCount && ((dirty_[reg >> 6] >> (reg & 63)) & 1u);
}

bool RegisterFile::AnyDirty(int first, int count) const
{
    if (count <= 0)
        return false;
    if (first < 0)
    {
        count += first;
        first = 0;
    }
    if (first >= kVertexRegisterCount || count <= 0)
        return false;
    int last = first + count - 1;
    if (last >= kVertexRegisterCount)
        last = kVertexRegisterCount - 1;
    const int w0 = first >> 6, w1 = last >> 6;
    for (int w = w0; w <= w1; ++w)
    {
        const int lo = (w == w0) ? (first & 63) : 0;
        const int hi = (w == w1) ? (last & 63) : 63;
        const uint64_t hiMask = (hi == 63) ? ~0ull : ((1ull << (hi + 1)) - 1ull);
        const uint64_t mask = hiMask & (~0ull << lo);
        if (dirty_[w] & mask)
            return true;
    }
    return false;
}

bool RegisterFile::AnyDirty(uint64_t blocks) const
{
    for (int w = 0; w < kVertexRegisterCount / 64; ++w, blocks >>= 16)
    {
        uint64_t d = dirty_[w]; // a bit per register to a bit per four, the 16 bits then pushed together
        d = (d | d >> 1 | d >> 2 | d >> 3) & 0x1111111111111111ull;
        d = (d | d >> 3) & 0x0303030303030303ull;
        d = (d | d >> 6) & 0x000F000F000F000Full;
        d = (d | d >> 12) & 0x000000FF000000FFull;
        d = (d | d >> 24) & 0xFFFFull;
        if (d & blocks)
            return true;
    }
    return false;
}

bool RegisterFile::DirtySpan(int* first, int* count) const
{
    int lo = -1, hi = -1;
    for (int r = 0; r < kVertexRegisterCount; ++r)
        if (IsDirty(r))
        {
            if (lo < 0) lo = r;
            hi = r;
        }
    if (lo < 0) return false;
    *first = lo;
    *count = hi - lo + 1;
    return true;
}

void RegisterFile::ClearDirty() { memset(dirty_, 0, sizeof(dirty_)); }

// ---- state blocks ------------------------------------------------------------------------------------------

void StateBlockSet::Reset()
{
    memset(storage_, 0, sizeof(storage_));
    valid_ = dirty_ = 0;
}

uint8_t* StateBlockSet::Acquire(uint32_t slot)
{
    if (slot >= kStateSlotCount) return nullptr;
    valid_ |= 1ull << slot;
    dirty_ |= 1ull << slot;
    return storage_ + kBlockOffsets.at[slot];
}

void StateBlockSet::Invalidate(uint32_t slot)
{
    if (slot >= kStateSlotCount) return;
    valid_ &= ~(1ull << slot);
    dirty_ &= ~(1ull << slot);
}

const uint8_t* StateBlockSet::Block(uint32_t slot) const
{
    return IsValid(slot) ? storage_ + kBlockOffsets.at[slot] : nullptr;
}

const float* StateBlockSet::Data(uint32_t slot) const
{
    const uint8_t* b = Block(slot);
    return b ? reinterpret_cast<const float*>(b + kBlockHeaderBytes) : nullptr;
}

int StateBlockSet::ReleaseOverlapping(uint32_t slot)
{
    if (slot >= kStateSlotCount || !SlotHasRegisters(static_cast<int>(slot))) return 0;
    int n = 0;
    for (uint32_t i = 0; i < kStateSlotCount; ++i)
    {
        if (i == slot || !IsValid(i)) continue;
        if (SlotsOverlap(static_cast<int>(slot), static_cast<int>(i)))
        {
            Invalidate(i);
            ++n;
        }
    }
    return n;
}

int StateBlockSet::Flush(RegisterFile& rf)
{
    int n = 0;
    uint64_t m = valid_ & dirty_;
    while (m)
    {
        const int s = __builtin_ctzll(m);
        m &= m - 1ull;
        dirty_ &= ~(1ull << s);
        if (!SlotHasRegisters(s)) continue;
        rf.Write(kVertexSlots[s].first, kVertexSlots[s].count, Data(s));
        ++n;
    }
    return n;
}

static void SetV(float* d, int vec, float x, float y, float z, float w)
{
    d[vec * 4 + 0] = x;
    d[vec * 4 + 1] = y;
    d[vec * 4 + 2] = z;
    d[vec * 4 + 3] = w;
}

void StateBlockSet::InitDefaults(float g1, float g2)
{
    // Slot 7 (c108..c113): the sin/cos constant table.
    float* d = reinterpret_cast<float*>(Acquire(7) + kBlockHeaderBytes);
    SetV(d, 0, 0.25f, g1, g2, 0.75f);
    SetV(d, 1, 0.0f, 0.5f, 1.0f, 2.0f);
    SetV(d, 2, 1.0f / 16.0f, 1.0f / 256.0f, 1.0f / 4096.0f, 1.0f / 16384.0f);
    SetV(d, 3, 3.14159265f, 0.5f, 6.28318531f, 0.159154943f);
    SetV(d, 4, 1.0f / 5040.0f, 1.0f / 720.0f, 1.0f / 120.0f, 1.0f / 24.0f);
    SetV(d, 5, 1.0f / 6.0f, 0.5f, 1.0f, 0.0f);
    // Slot 13 (c56..c62): vec4 0 xyz = (1,0,0), vec4 1 xyz = (0,1,0); rest not written by the original.
    d = reinterpret_cast<float*>(Acquire(13) + kBlockHeaderBytes);
    SetV(d, 0, 1, 0, 0, 0);
    SetV(d, 1, 0, 1, 0, 0);
    // Slot 14 (c63..c69): vec4 0 = (1,1,1,1), vec4 2 = (1,1,1,1), vec4 3 xyz = 1.
    d = reinterpret_cast<float*>(Acquire(14) + kBlockHeaderBytes);
    SetV(d, 0, 1, 1, 1, 1);
    SetV(d, 2, 1, 1, 1, 1);
    SetV(d, 3, 1, 1, 1, 0);
    // Slot 15 (c70..c71): both vec4 = 0 (the bytes at 0x00A66214 are assumed to be zero: RENDERER_NOTES).
    d = reinterpret_cast<float*>(Acquire(15) + kBlockHeaderBytes);
    SetV(d, 0, 0, 0, 0, 0);
    SetV(d, 1, 0, 0, 0, 0);
}

// ---- raw field access helpers --------------------------------------------------------------------------------

static void Put32(uint8_t* base, uint32_t off, const uint8_t* srcBase, uint32_t srcOff)
{
    memcpy(base + off, srcBase + srcOff, 4);
}
static void PutF(uint8_t* base, uint32_t off, float v) { memcpy(base + off, &v, 4); }
static float GetF(const uint8_t* base, uint32_t off)
{
    float v;
    memcpy(&v, base + off, 4);
    return v;
}
static uint32_t GetU32(const uint8_t* base, uint32_t off)
{
    uint32_t v;
    memcpy(&v, base + off, 4);
    return v;
}

void PackMaterial(const uint8_t* src, uint8_t* dst, uint32_t flags)
{
    // Order and offsets as in 0x0084F470 (D3DTnL_Renderer_S1.cpp); the dword copies are bit copies.
    Put32(dst, 0x30, src, 0x0C);
    Put32(dst, 0x34, src, 0x10);
    Put32(dst, 0x38, src, 0x14);
    PutF(dst, 0x3C, FogSwitchFromMaterialFlags(flags));
    Put32(dst, 0x40, src, 0x1C);
    Put32(dst, 0x44, src, 0x20);
    Put32(dst, 0x48, src, 0x24);
    Put32(dst, 0x4C, src, 0x18);
    for (uint32_t i = 0; i < 8; ++i) Put32(dst, 0x50 + 4 * i, src, 0x5C + 4 * i); // +0x5C..+0x78 -> +0x50..+0x6C
    Put32(dst, 0x70, src, 0x8C);
    Put32(dst, 0x74, src, 0x90);
    Put32(dst, 0x10, src, 0x2C);
    Put32(dst, 0x14, src, 0x3C);
    Put32(dst, 0x18, src, 0x4C);
    Put32(dst, 0x20, src, 0x30);
    Put32(dst, 0x24, src, 0x40);
    Put32(dst, 0x28, src, 0x50);
}

void PackOmniLight(const uint8_t* src, const uint8_t* data, uint8_t* rec, bool useLightFlags)
{
    // Order and offsets as in 0x0084F240 (D3DTnL_Renderer_M3.cpp). The texture binding at the end of that function
    // (slot 45 with the light's texture, unit idx + 10) belongs to the texture path and is not done here.
    Put32(rec, 0x30, data, 0xFC);
    Put32(rec, 0x34, data, 0x100);
    Put32(rec, 0x38, data, 0x104);
    Put32(rec, 0x10, src, 0x10);
    Put32(rec, 0x14, src, 0x14);
    Put32(rec, 0x18, src, 0x18);
    Put32(rec, 0x20, src, 0x20);
    Put32(rec, 0x24, src, 0x24);
    Put32(rec, 0x28, src, 0x28);
    if (useLightFlags)
    {
        const uint32_t lf = GetU32(data, 0x60);
        PutF(rec, 0x3C, (lf & 0x2000000u) ? 1.0f : 0.0f);
        PutF(rec, 0x2C, (lf & 0x4000000u) ? 1.0f : 0.0f);
    }
    else
    {
        PutF(rec, 0x3C, 1.0f);
        PutF(rec, 0x2C, 1.0f);
    }
    Put32(rec, 0x1C, src, 0x38);
    Put32(rec, 0x40, src, 0x3C);
    Put32(rec, 0x44, src, 0x40);
    Put32(rec, 0x48, src, 0x44);
    memcpy(rec + 0x50, data + 0x6C, 0x40);
    memcpy(rec + 0x90, data + 0xAC, 0x40);
}

// ---- matrix writers ----------------------------------------------------------------------------------------

void WriteProjection(uint8_t* block3, const float m[16])
{
    float t[16];
    Transpose4(m, t);
    memcpy(block3 + kBlockHeaderBytes, t, sizeof(t));
}

void WriteView(uint8_t* block2, const float m[16])
{
    float rot[16], inv[16], t[16];
    memcpy(rot, m, sizeof(rot));
    rot[12] = rot[13] = rot[14] = 0.0f;
    Inverse4(rot, inv);
    Transpose4(inv, t);
    memcpy(block2 + kBlockHeaderBytes, t, sizeof(t));
    const float v[4] = {m[12], m[13], m[14], 0.0f};
    memcpy(block2 + 0x50, v, sizeof(v));
}

void WriteObject(uint8_t* block12, const float m[16], const uint8_t* view2)
{
    float t[16];
    Transpose4(m, t);
    memcpy(block12 + kBlockHeaderBytes, t, sizeof(t));
    if (view2)
    {
        PutF(block12, 0x1C, GetF(block12, 0x1C) - GetF(view2, 0x50));
        PutF(block12, 0x2C, GetF(block12, 0x2C) - GetF(view2, 0x54));
        PutF(block12, 0x3C, GetF(block12, 0x3C) - GetF(view2, 0x58));
    }
}

// ---- fragment gather ---------------------------------------------------------------------------------------

void ViewportDerivedConstants(float a, float b, float c, float d, float e, float out0[4], float out1[4])
{
    const float range = b - a;
    out0[0] = 1.0f / range;
    out0[1] = -1.0f / range * a; // as W5.cpp:233
    out0[2] = c;
    out0[3] = d;
    out1[0] = e;
    out1[1] = out1[2] = out1[3] = 0.0f;
}

void ColorCorrectionVector(const float abc[3], float out[4])
{
    float a = abc[0], b = abc[1], c = abc[2];
    a = a < 0.0f ? 0.0f : a > 0.5f ? 0.5f : a;
    b = b < 0.5f ? 0.5f : b > 2.0f ? 2.0f : b;
    c = c < 0.5f ? 0.5f : c > 6.0f ? 6.0f : c;
    out[0] = a;
    out[1] = b;
    out[2] = 1.0f / c;
    out[3] = 0.0f;
}

// ---- post-processing sample offset / weight kernels --------------------------------------------------------

int ComputeGaussianWeights(float* weights, int maxCount, float sigma)
{
    if (!weights || maxCount <= 0 || !(sigma > 0.0f))
        return 0;
    int n = static_cast<int>(ceil(static_cast<double>(sigma * 4.0f)));
    if (n <= 0)
        return 0;
    if (n > maxCount)
        n = maxCount;
    const double twoSigmaSq = static_cast<double>(sigma * sigma + sigma * sigma);
    double sum = 0.0;
    for (int i = 0; i < n; ++i)
    {
        const double fi = static_cast<double>(i);
        const double e = exp(-(fi * fi) / twoSigmaSq);
        weights[i] = static_cast<float>(e);
        sum += e;
    }
    if (sum > 0.0)
    {
        const double inv = 1.0 / sum;
        for (int i = 0; i < n; ++i)
            weights[i] = static_cast<float>(static_cast<double>(weights[i]) * inv);
    }
    return n;
}

int ComputeBlurKernel11(float offsets[16][4], float weights[16], float scale)
{
    memset(offsets, 0, sizeof(float) * 16u * 4u);
    memset(weights, 0, sizeof(float) * 16u);
    if (!(scale > 0.0f))
        return 0;
    // Exact constants of 0x00657450 (D3DTnL_Renderer_Y2.cpp): 56.548668f = 18 * pi, 0.0078125f = 1 / 128.
    const float norm = 1.0f / sqrtf(56.548668f);
    float sum = norm * scale;
    weights[5] = sum;
    offsets[5][0] = -1.5f * 0.0078125f;
    for (int i = 1; i <= 5; ++i)
    {
        offsets[5 + i][0] = (static_cast<float>(i) - 1.5f) * 0.0078125f;
        const float w = static_cast<float>(exp(-static_cast<double>(i * i) * (1.0 / 18.0))) * norm * scale;
        weights[5 + i] = w;
        sum += w;
    }
    for (int k = 0; k < 4; ++k)
        offsets[k][0] = (static_cast<float>(k) - 6.5f) * 0.0078125f;
    offsets[4][0] = -2.5f * 0.0078125f;
    weights[0] = weights[10];
    weights[1] = weights[9];
    weights[2] = weights[8];
    weights[3] = weights[7];
    weights[4] = weights[6];
    sum += weights[0] + weights[1] + weights[2] + weights[3] + weights[4];
    if (sum > 0.0f)
    {
        const float inv = 1.0f / sum;
        for (int k = 0; k < 11; ++k)
            weights[k] *= inv;
    }
    return 11;
}

void BuildGaussianSampleBlock(float out[16][4], float scale, float dirX, float dirY, int tapCount)
{
    memset(out, 0, sizeof(float) * 16u * 4u);
    if (tapCount <= 0)
        return;
    if (tapCount > 16)
        tapCount = 16;
    float offsets[16][4];
    float weights[16];
    if (ComputeBlurKernel11(offsets, weights, scale) == 0)
        return;
    for (int i = 0; i < tapCount; ++i)
    {
        out[i][0] = offsets[i][0] * dirX;
        out[i][1] = offsets[i][0] * dirY;
        out[i][2] = weights[i];
        out[i][3] = 0.0f;
    }
}

void BuildGaussianSampleBlock(float out[16][4], BlurPassDir dir)
{
    switch (dir)
    {
    case BlurPassDir::Horizontal: BuildGaussianSampleBlock(out, 1.75f, 1.0f, 0.0f, 15); break;
    case BlurPassDir::Vertical:   BuildGaussianSampleBlock(out, 1.75f, 0.0f, 1.0f, 11); break;
    case BlurPassDir::Diag3:      BuildGaussianSampleBlock(out, 1.1f, 3.0f, 3.0f, 11); break;
    case BlurPassDir::Diag6:      BuildGaussianSampleBlock(out, 1.1f, 6.0f, 6.0f, 11); break;
    case BlurPassDir::AntiDiag3:  BuildGaussianSampleBlock(out, 1.1f, -3.0f, 3.0f, 11); break;
    case BlurPassDir::AntiDiag6:  BuildGaussianSampleBlock(out, 1.1f, -6.0f, 6.0f, 11); break;
    }
}

void BuildTexelSizeSampleBlock(float out[16][4], uint32_t width, uint32_t height)
{
    memset(out, 0, sizeof(float) * 16u * 4u);
    if (width == 0 || height == 0)
        return;
    const float u = 1.0f / static_cast<float>(width);
    const float v = 1.0f / static_cast<float>(height);
    out[0][0] = -0.5f * u; out[0][1] = -0.5f * v; out[0][2] = 0.25f; out[0][3] = 0.0f;
    out[1][0] =  0.5f * u; out[1][1] = -0.5f * v; out[1][2] = 0.25f; out[1][3] = 0.0f;
    out[2][0] = -0.5f * u; out[2][1] =  0.5f * v; out[2][2] = 0.25f; out[2][3] = 0.0f;
    out[3][0] =  0.5f * u; out[3][1] =  0.5f * v; out[3][2] = 0.25f; out[3][3] = 0.0f;
}

void BuildMotionBlurSampleBlock(float out[16][4], float decay)
{
    memset(out, 0, sizeof(float) * 16u * 4u);
    float p = 1.0f;
    float sum = 0.0f;
    for (int k = 0; k < 8; ++k)
    {
        out[k][2] = p;
        sum += p;
        p *= decay;
    }
    if (fabsf(sum) > 1e-30f)
    {
        const float inv = 1.0f / sum;
        for (int k = 0; k < 8; ++k)
            out[k][2] *= inv;
    }
    else
    {
        out[0][2] = 1.0f;
        for (int k = 1; k < 8; ++k)
            out[k][2] = 0.0f;
    }
}

uint32_t PackVec3PerElement(const float* srcVec4, uint32_t vec4Count, uint32_t arraySize, float* out, uint32_t outCap)
{
    if (!srcVec4 || !out)
        return 0;
    uint32_t n = 0;
    for (uint32_t k = 0; k < arraySize && k < vec4Count && n + 3u <= outCap; ++k)
    {
        out[n++] = srcVec4[4u * k + 0u];
        out[n++] = srcVec4[4u * k + 1u];
        out[n++] = srcVec4[4u * k + 2u];
    }
    return n;
}

namespace
{
struct Src
{
    const StateBlockSet& b;
    // Pointer to a float at byte offset `off` of the block of `slot`, nullptr when the block is invalid.
    const float* At(uint32_t slot, uint32_t off) const
    {
        const uint8_t* p = b.Block(slot);
        return p ? reinterpret_cast<const float*>(p + off) : nullptr;
    }
    float F(uint32_t slot, uint32_t off) const
    {
        const float* p = At(slot, off);
        return p ? *p : 0.0f;
    }
    uint16_t W(uint32_t slot, uint32_t off) const
    {
        const uint8_t* p = b.Block(slot);
        uint16_t v = 0;
        if (p) memcpy(&v, p + off, 2);
        return v;
    }
};

void CopyVec(float* out, const float* src, int vec4)
{
    if (src) memcpy(out, src, 16u * vec4);
}
void Set4(float* out, float x, float y, float z, float w)
{
    out[0] = x;
    out[1] = y;
    out[2] = z;
    out[3] = w;
}
}  // namespace

uint64_t FragmentFieldSlotMask(int fieldIndex)
{
    if (fieldIndex < 0 || fieldIndex >= kFragmentFieldCount)
        return 0ull;
    switch (kFragmentFields[fieldIndex].recordOffset)
    {
    case 0x200: case 0x204: case 0x208: case 0x20C: case 0x210: return 1ull << 11;
    case 0x214: return 1ull << 12;
    case 0x218: return 1ull << 2;
    case 0x21C: case 0x220: return 1ull << 3;
    case 0x224: return (1ull << 13) | (1ull << 14);
    case 0x228: case 0x230: case 0x234: case 0x238: case 0x280: return 1ull << 14;
    case 0x22C: case 0x28C: case 0x290: return 1ull << 0;
    case 0x23C: return (1ull << 14) | (1ull << 4);
    case 0x240: return (1ull << 23) | (1ull << 24) | (1ull << 25) | (1ull << 13);
    case 0x24C: return 1ull << 13;
    case 0x254: return 1ull << 6;
    case 0x260: return 1ull << 10;
    case 0x268: case 0x26C: case 0x270: case 0x274: case 0x278: case 0x27C: return 1ull << 32;
    default: return 0ull;
    }
}

bool FragmentFieldReadsExtras(int fieldIndex)
{
    if (fieldIndex == kFragmentFieldCount + 1)
        return true; // colour correction
    if (fieldIndex < 0 || fieldIndex >= kFragmentFieldCount)
        return false;
    switch (kFragmentFields[fieldIndex].recordOffset)
    {
    case 0x220: case 0x224: case 0x23C: case 0x250: case 0x258: case 0x25C: case 0x264: case 0x284: case 0x288: return true;
    default: return false;
    }
}

int FragmentFieldIndexForVec4(int vec4)
{
    if (vec4 < 0 || vec4 >= kAlphaTestVec4Index)
        return -1;
    for (int i = 0; i < kFragmentFieldCount; ++i)
        if (vec4 >= kFragmentFieldOffsets.at[i] && vec4 < kFragmentFieldOffsets.at[i + 1])
            return i;
    return -1;
}

void GatherFragmentUniformsMasked(const StateBlockSet& blocks, const FragmentExtras& ex, float* out, uint64_t fieldMask)
{
    if (!fieldMask)
        return;
    const Src s{blocks};
    static_assert(kFragmentFieldCount + 2 <= 64, "fieldMask fits in uint64_t");
    uint64_t fields = fieldMask & ((1ull << kFragmentFieldCount) - 1ull);
    while (fields)
    {
        const int i = __builtin_ctzll(fields);
        fields &= fields - 1ull;
        float* o = out + 4 * kFragmentFieldOffsets.at[i];
        switch (kFragmentFields[i].recordOffset)
        {
        case 0x200: CopyVec(o, s.At(11, 0x10), 1); break;
        case 0x204: CopyVec(o, s.At(11, 0x20), 1); break;
        case 0x208: CopyVec(o, s.At(11, 0x30), 1); break;
        case 0x20C: CopyVec(o, s.At(11, 0x40), 1); break;
        case 0x210: CopyVec(o, s.At(11, 0x50), 4); break;
        case 0x214: CopyVec(o, s.At(12, 0x10), 3); break;
        case 0x218: CopyVec(o, s.At(2, 0x10), 3); break;
        case 0x21C: CopyVec(o, s.At(3, 0x10), 4); break;
        case 0x220:
            if (const float* t = s.At(3, 0x10))
            {
                // The original transposes the block, inverts, transposes: that equals the inverse of the stored matrix.
                // The projection stays the same for a whole pass, so the last inverse is kept.
                static float lastProjection[16];
                static float lastInverse[16];
                static bool haveInverse = false;
                if (!haveInverse || memcmp(lastProjection, t, sizeof(lastProjection)) != 0)
                {
                    memcpy(lastInverse, o, sizeof(lastInverse)); // a singular matrix leaves the output as it was
                    Inverse4(t, lastInverse);
                    memcpy(lastProjection, t, sizeof(lastProjection));
                    haveInverse = true;
                }
                memcpy(o, lastInverse, sizeof(lastInverse));
                if (ex.depthNdcSigned) // registers r of result.i = dot(v, r): feed d = (n + 1) / 2
                    for (int r = 0; r < 4; ++r)
                    {
                        o[r * 4 + 3] += 0.5f * o[r * 4 + 2];
                        o[r * 4 + 2] *= 0.5f;
                    }
            }
            break;
        case 0x224:
            if (s.b.IsValid(13))
            {
                memcpy(o, s.At(13, 0x30), 80);
                for (int i = 8; i < 11; ++i)
                    o[i] *= ex.glossShare;
                if (s.b.IsValid(14))
                {
                    o[3] = s.F(14, 0x6C);               // element 3
                    o[7] = s.F(13, 0x4C) * s.F(14, 0x1C); // element 7
                }
            }
            break;
        case 0x228:
            if (s.b.IsValid(14))
            {
                Set4(o + 0, s.F(14, 0x20), s.F(14, 0x24), s.F(14, 0x28), 0.0f);
                Set4(o + 4, s.F(14, 0x40), s.F(14, 0x44), s.F(14, 0x48), 1.0f);
                CopyVec(o + 8, s.At(14, 0x30), 1);
            }
            break;
        case 0x22C:
            if (s.b.IsValid(0)) Set4(o, s.F(0, 0x30), s.F(0, 0x34), s.F(0, 0x38), 1.0f);
            break;
        case 0x230: CopyVec(o, s.At(14, 0x50), 1); break;
        case 0x234: CopyVec(o, s.At(14, 0x60), 1); break;
        case 0x238: CopyVec(o, s.At(14, 0x70), 1); break;
        case 0x23C:
            if (s.b.IsValid(14) && s.b.IsValid(4))
            {
                const float k = s.F(4, 0x18) * ex.sunShare;
                Set4(o, s.F(14, 0x40) * k, s.F(14, 0x44) * k, s.F(14, 0x48) * k, 1.0f);
            }
            break;
        case 0x240:
            memset(o, 0, 16u * 12u);
            for (int l = 0; l < 3; ++l)
            {
                const uint32_t slot = 23 + l;
                if (!s.b.IsValid(slot)) break; // the list ends at the first missing light
                float* e = o + 16 * l;
                Set4(e + 0, s.F(slot, 0x10), s.F(slot, 0x14), s.F(slot, 0x18), s.F(slot, 0x3C));
                CopyVec(e + 4, s.At(slot, 0x20), 1);
                Set4(e + 8, s.F(slot, 0x1C), s.F(slot, 0x40), s.F(slot, 0x44), s.F(slot, 0x48));
                // Light colour x material colour; w not written (zero). Zero material block: product is zero.
                Set4(e + 12, s.F(slot, 0x30) * s.F(13, 0x30), s.F(slot, 0x34) * s.F(13, 0x34),
                     s.F(slot, 0x38) * s.F(13, 0x38), 0.0f);
            }
            break;
        case 0x24C:
            if (s.b.IsValid(13))
                Set4(o, s.F(13, 0x40) + s.F(13, 0x30), s.F(13, 0x44) + s.F(13, 0x34), s.F(13, 0x48) + s.F(13, 0x38),
                     s.F(13, 0x60));
            break;
        case 0x250: Set4(o, ex.globalPair[0], ex.globalPair[1], 0, 0); break;
        case 0x254: CopyVec(o, s.At(6, 0x10), 17); break;
        case 0x258: memcpy(o, ex.shadowSliceDist, 16); break;
        case 0x25C: memcpy(o, ex.rendererConst[0], 16); break;
        case 0x284: memcpy(o, ex.rendererConst[1], 16); break;
        case 0x288: memcpy(o, ex.rendererConst[2], 16); break;
        case 0x260: CopyVec(o, s.At(10, 0x50), 4); break;
        case 0x264: memcpy(o, ex.rendererBlock, sizeof(ex.rendererBlock)); break;
        case 0x268: CopyVec(o, s.At(32, 0x10), 1); break;
        case 0x26C: CopyVec(o, s.At(32, 0x40), 1); break;
        case 0x270: CopyVec(o, s.At(32, 0x30), 1); break;
        case 0x274: CopyVec(o, s.At(32, 0x20), 1); break;
        case 0x278: CopyVec(o, s.At(32, 0x50), 1); break;
        case 0x27C: Set4(o, s.F(32, 0x60), 0, 0, 0); break;
        case 0x280: CopyVec(o, s.At(14, 0x10), 1); break;
        case 0x28C:
            if (s.b.IsValid(0))
            {
                const int w28 = s.W(0, 0x28), w2A = s.W(0, 0x2A), w2C = s.W(0, 0x2C), w2E = s.W(0, 0x2E);
                // Signed integer divides, truncating, as 0x00826150 / 0x00826166 (cdq; idiv): (float)(w28 / w2C).
                // A zero divisor faults in the original; 0 here.
                Set4(o, s.F(0, 0x18), s.F(0, 0x1C), w2C != 0 ? (float)(w28 / w2C) : 0.0f,
                     w2E != 0 ? (float)(w2A / w2E) : 0.0f);
            }
            break;
        case 0x290:
            if (s.b.IsValid(0))
                Set4(o, s.W(0, 0x28) * s.F(0, 0x18), s.W(0, 0x2A) * s.F(0, 0x1C), s.W(0, 0x2C) * s.F(0, 0x18),
                     s.W(0, 0x2E) * s.F(0, 0x1C));
            break;
        default: break;
        }
    }
    if ((fieldMask >> kFragmentFieldCount) & 1ull)
    {
        float* a = out + 4 * kAlphaTestVec4Index;
        Set4(a, ex.alphaTest.refByte, ex.alphaTest.func, ex.alphaTest.enable, ex.alphaTest.unused);
    }
    if ((fieldMask >> (kFragmentFieldCount + 1)) & 1ull)
        ColorCorrectionVector(ex.colorCorrection, out + 4 * kColorCorrectionVec4Index);
}

void GatherFragmentUniforms(const StateBlockSet& blocks, const FragmentExtras& ex, float* out)
{
    GatherFragmentUniformsMasked(blocks, ex, out, ~0ull);
}

}  // namespace uniform
}  // namespace fuelgx
