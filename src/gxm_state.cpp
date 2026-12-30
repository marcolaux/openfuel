// Blend / depth / stencil / cull mapping (docs/STATE_MAPPING.md) and state virtuals (Virtual8, Virtual35, Virtual38,
// Virtual113, Virtual114). Uses the tables of fuelgx/formats.h and uniform_layout.h.
#include <string.h>

#include "fuelgx/gxm_targets.h"
#include "gxm_internal.h"
#include "uniform_layout.h"

namespace fuelgx
{
namespace gxm
{

SceGxmBlendInfo MakeBlendInfo(uint8_t colorMask)
{
    // Blending off, colour mask kept (formats.h NoBlend).
    const BlendInfoValues v = NoBlend(colorMask);
    SceGxmBlendInfo b;
    b.colorMask = v.colorMask;
    b.colorFunc = v.colorFunc;
    b.alphaFunc = v.alphaFunc;
    b.colorSrc = v.colorSrc;
    b.colorDst = v.colorDst;
    b.alphaSrc = v.alphaSrc;
    b.alphaDst = v.alphaDst;
    return b;
}

SceGxmBlendInfo MakeBlendInfo(bool blendEnabled, BlendMode mode, uint8_t colorMask)
{
    if (!blendEnabled) return MakeBlendInfo(colorMask);
    const BlendInfoValues v = BlendValues(mode, colorMask);
    SceGxmBlendInfo b;
    b.colorMask = v.colorMask;
    b.colorFunc = v.colorFunc;
    b.alphaFunc = v.alphaFunc;
    b.colorSrc = v.colorSrc;
    b.colorDst = v.colorDst;
    b.alphaSrc = v.alphaSrc;
    b.alphaDst = v.alphaDst;
    return b;
}

// The stencil sets of the current pass kind (shadow volumes). Default: StencilDefault, one-sided; z-fail mode
// (byte +0x3CBE4 of the original) is assumed set, unconfirmed.
static StencilState g_stencil = StencilDefault(true, false);

void SetStencilState(const StencilState& s) { g_stencil = s; }
const StencilState& GetStencilState() { return g_stencil; }

void ApplyStencilState(SceGxmContext* ctx, const StencilState& s, bool yFlipped)
{
    // D3D clockwise set = base STENCIL*, counter-clockwise = CCW_STENCIL*; GXM front / back. Which GXM side a winding
    // belongs to is not in the header: front = clockwise, swapped when the projection is y-flipped (unconfirmed).
    // One-sided: the back set repeats the front set.
    const StencilFace d3dFront = s.front;
    const StencilFace d3dBack = s.twoSided ? s.back : s.front;
    const StencilFace& f = yFlipped ? d3dBack : d3dFront;
    const StencilFace& b = yFlipped ? d3dFront : d3dBack;
    sceGxmSetFrontStencilFunc(ctx, (SceGxmStencilFunc)f.func, (SceGxmStencilOp)f.failOp, (SceGxmStencilOp)f.zfailOp,
                              (SceGxmStencilOp)f.passOp, s.compareMask, s.writeMask);
    sceGxmSetBackStencilFunc(ctx, (SceGxmStencilFunc)b.func, (SceGxmStencilOp)b.failOp, (SceGxmStencilOp)b.zfailOp,
                             (SceGxmStencilOp)b.passOp, s.compareMask, s.writeMask);
    sceGxmSetFrontStencilRef(ctx, s.ref);
    sceGxmSetBackStencilRef(ctx, s.ref);
    sceGxmSetTwoSidedEnable(ctx, s.twoSided ? SCE_GXM_TWO_SIDED_ENABLED : SCE_GXM_TWO_SIDED_DISABLED);
    if (s.depthFunc != 0)
    {
        sceGxmSetFrontDepthFunc(ctx, (SceGxmDepthFunc)s.depthFunc);
        sceGxmSetBackDepthFunc(ctx, (SceGxmDepthFunc)s.depthFunc);
    }
}

static void SetStencilOff(SceGxmContext* ctx)
{
    // GXM has no stencil enable bit: ALWAYS / KEEP with a zero write mask leaves the buffer alone.
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                              SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0x00);
    sceGxmSetBackStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, SCE_GXM_STENCIL_OP_KEEP, SCE_GXM_STENCIL_OP_KEEP,
                             SCE_GXM_STENCIL_OP_KEEP, 0xFF, 0x00);
}

void ApplyRenderFlags(SceGxmContext* ctx, uint32_t packedFlags, bool yFlipped)
{
    const RenderFlagsDecoded d = DecodeRenderFlags(packedFlags);
    sceGxmSetCullMode(ctx, (SceGxmCullMode)CullForGxm(d.cullMode, yFlipped));
    sceGxmSetFrontDepthFunc(ctx, (SceGxmDepthFunc)d.depthFunc);
    sceGxmSetBackDepthFunc(ctx, (SceGxmDepthFunc)d.depthFunc);
    sceGxmSetFrontDepthWriteEnable(ctx, (SceGxmDepthWriteMode)d.depthWrite);
    sceGxmSetBackDepthWriteEnable(ctx, (SceGxmDepthWriteMode)d.depthWrite);
    // Stencil: packed bit 11. On: the current StencilState (SetStencilState); a StencilState with a depth function
    // overrides the depth function set above, as the original sets both together (0x00877090 / 0x00877150).
    if (d.stencilEnable)
        ApplyStencilState(ctx, g_stencil, yFlipped);
    else
        SetStencilOff(ctx);
    // Colour mask and blend live in the fragment program (MakeBlendInfo(blendEnable, mode, colorMask), variant index
    // FragmentVariantIndex); the alpha test is a uniform written by UploadUniformsForDraw. Neither is context state.
}

void ApplyClearState(SceGxmContext* ctx, bool clearDepth, bool clearStencil, uint8_t stencilValue)
{
    sceGxmSetCullMode(ctx, SCE_GXM_CULL_NONE);
    sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
    const SceGxmDepthWriteMode w = clearDepth ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthWriteEnable(ctx, w);
    sceGxmSetBackDepthWriteEnable(ctx, w);
    const SceGxmStencilOp op = clearStencil ? SCE_GXM_STENCIL_OP_REPLACE : SCE_GXM_STENCIL_OP_KEEP;
    const unsigned char wm = clearStencil ? 0xFF : 0x00;
    sceGxmSetFrontStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, op, op, op, 0xFF, wm);
    sceGxmSetBackStencilFunc(ctx, SCE_GXM_STENCIL_FUNC_ALWAYS, op, op, op, 0xFF, wm);
    sceGxmSetFrontStencilRef(ctx, stencilValue);
    sceGxmSetBackStencilRef(ctx, stencilValue);
}

} // namespace gxm
} // namespace fuelgx

// ---------------------------------------------------------------------------------------------------------
// Renderer virtuals owned by this file. The uniform-related ones (matrices, lights, material, state blocks, colour
// correction) are in gxm_uniforms.cpp.
// ---------------------------------------------------------------------------------------------------------
namespace fuelgx
{
namespace
{

float g_lastViewportDt = 0.0f;

const uint8_t* ReadPtr(const uint8_t* p, uint32_t off)
{
    const uint8_t* v = nullptr;
    memcpy(&v, p + off, sizeof(v));
    return v;
}

float ReadF(const uint8_t* p, uint32_t off)
{
    float v = 0.0f;
    memcpy(&v, p + off, 4);
    return v;
}

uint32_t ReadU32(const uint8_t* p, uint32_t off)
{
    uint32_t v = 0;
    memcpy(&v, p + off, 4);
    return v;
}

void WriteF(uint8_t* p, uint32_t off, float v)
{
    memcpy(p + off, &v, 4);
}

void CopyVec3(uint8_t* dst, uint32_t dstOff, const uint8_t* src, uint32_t srcOff)
{
    memcpy(dst + dstOff, src + srcOff, 12);
}

// 0x00645560: rotates 3D vector `v` by the conjugate of quaternion `q = (qx, qy, qz, qw)` (`q* * (v, 0) * q`).
void QuatConjugateRotateVec3(const uint8_t* quatPtr, const uint8_t* vecPtr, uint8_t* outPtr)
{
    float q[4], v[3];
    memcpy(q, quatPtr, sizeof(q));
    memcpy(v, vecPtr, sizeof(v));
    const float qx = -q[0], qy = -q[1], qz = -q[2], qw = q[3];
    const float vx = v[0], vy = v[1], vz = v[2];
    const float tw = -vx * qx - vy * qy - vz * qz;
    const float tx = vz * qy + vx * qw - vy * qz;
    const float ty = vx * qz + vy * qw - vz * qx;
    const float tz = vy * qx + vz * qw - vx * qy;
    const float out[3] = {
        tx * qw - tw * qx - ty * qz + tz * qy,
        ty * qw - tw * qy - tz * qx + tx * qz,
        tz * qw - tw * qz - tx * qy + ty * qx,
    };
    memcpy(outPtr, out, sizeof(out));
}

// 0x005857B0: row-major 4x4 matrix product `out = a * b`.
void MulMat4(const float a[16], const float b[16], float out[16])
{
    float r[16];
    for (int row = 0; row < 4; ++row)
        for (int col = 0; col < 4; ++col)
        {
            r[row * 4 + col] = a[row * 4 + 0] * b[0 * 4 + col] + a[row * 4 + 1] * b[1 * 4 + col] +
                               a[row * 4 + 2] * b[2 * 4 + col] + a[row * 4 + 3] * b[3 * 4 + col];
        }
    memcpy(out, r, sizeof(r));
}

} // namespace

// Slots 113 / 114: store and return one int (the original keeps it at +0x37D4; purpose inferred as multisample type).
void GxmRenderer::Virtual113(int32_t value) { multisampleType_ = value; }
int32_t GxmRenderer::Virtual114() { return multisampleType_; }

// Slot 8, 0x008430D0 -> base 0x00652870: records the frame dt and updates active engine viewports (those without
// disabled flag bit 0x200000) via SetupViewport(i, a1) while the device is active.
void GxmRenderer::Virtual8(float a1)
{
    g_lastViewportDt = a1;
    if (!initialized_)
        return;
    for (int32_t i = 0; i < kViewportCount; ++i)
    {
        ViewportRecord rec;
        if (GetViewportRecord(i, &rec))
        {
            if (rec.hasEngineViewport && !(rec.flags & kViewportZManualDrawFlag))
                SetupViewport(i, g_lastViewportDt);
        }
        else if (i < ZState().nbViewports && ZState().viewports[i].cameraNodeHandle != 0u &&
                 !(ZState().viewports[i].flags & kViewportZManualDrawFlag))
        {
            SetupViewport(i, g_lastViewportDt);
        }
    }
}

// Slot 35, 0x0084F9A0 (D3DTnL_Renderer_S2.cpp:165): acquires slot 2 (MatPosConstant_Z), writes transpose(m) at +0x10
// and {v->x, v->y, v->z, 0.0f} (zeros when v is null) at +0x50.
void GxmRenderer::Virtual35(const Mat4& m, const Vec3f* v)
{
    uint8_t* block2 = static_cast<uint8_t*>(AcquireStateBlock(2));
    if (!block2)
        return;
    float t[16];
    uniform::Transpose4(m.m, t);
    memcpy(block2 + 0x10, t, sizeof(t));
    const float pos[4] = {v ? v->x : 0.0f, v ? v->y : 0.0f, v ? v->z : 0.0f, 0.0f};
    memcpy(block2 + 0x50, pos, sizeof(pos));
}

// Slot 38, 0x0084EC10 (H2.cpp:125) -> SetLights(lightSet) + _0x0084EC60 (M2.cpp:496) + _0x0084EF50:
// populates omni lights (slots 23..25), directional & sky light block (slot 14 LightConstant_Z), fog volume plane/colour
// (slot 15 FogConstant_Z), and radiosity special bitmaps 2 & 3 on CurrentQueueItem().
void GxmRenderer::Virtual38(const EngineObject* lightSet)
{
    SetLights(lightSet);
    if (!lightSet)
        return;

    const uint8_t* node = reinterpret_cast<const uint8_t*>(lightSet);
    uint8_t* rec = static_cast<uint8_t*>(AcquireStateBlock(14));
    if (!rec)
        return;

    const uint8_t* obj124 = ReadPtr(node, 0x124);
    const uint8_t* obj128 = ReadPtr(node, 0x128);
    const uint8_t* obj12C = ReadPtr(node, 0x12C);
    const uint8_t* obj134 = ReadPtr(node, 0x134);

    if (obj124)
    {
        WriteF(rec, 0x3C, ReadF(obj124, 0xC0));
        if (obj128)
            QuatConjugateRotateVec3(obj124 + 0x10, obj128 + 0x10, rec + 0x20);
    }
    else
    {
        WriteF(rec, 0x3C, 1.0f);
        if (obj128)
            CopyVec3(rec, 0x20, obj128, 0x10);
    }

    if (obj12C)
    {
        CopyVec3(rec, 0x60, obj12C, 0x1C);
        CopyVec3(rec, 0x70, obj12C, 0x38);
        if (obj124)
            QuatConjugateRotateVec3(obj124 + 0x10, obj12C + 0x10, rec + 0x50);
        else
            CopyVec3(rec, 0x50, obj12C, 0x10);
    }

    // Renderer defaults from 0x00838160 (+0x3C4FC = {1, 1, 1, 1}) and 0x0064FAF0 (+0x10D0 = 1.0f, +0x10D4 = 1.0f).
    constexpr float kDirDefault[3] = {1.0f, 1.0f, 1.0f};
    const uint32_t flags = ReadU32(node, 0x110);
    const bool directBranch = !(flags & 0x80u) && (!(flags & 0x200u) || CurrentQueueItem().sortA() == 2u);
    if (directBranch)
    {
        memcpy(rec + 0x10, kDirDefault, sizeof(kDirDefault));
        WriteF(rec, 0x1C, ReadF(node, 0x160));
        if (obj128)
        {
            CopyVec3(rec, 0x30, obj128, 0x38);
            CopyVec3(rec, 0x40, obj128, 0x1C);
            WriteF(rec, 0x6C, ReadF(obj128, 0x44));
        }
    }
    else
    {
        if (obj128)
        {
            CopyVec3(rec, 0x30, obj128, 0x38);
            CopyVec3(rec, 0x40, obj128, 0x1C);
        }
        // Renderer_Z_vftable_73 (0x006588C0): overrides +0x30 and +0x40 with +0x1234..+0x1248 ({1, 1, 0}) when
        // obj124 + 0x2C has bit 0x20000000 set.
        if (obj124 && (ReadU32(obj124, 0x2C) & 0x20000000u))
        {
            memcpy(rec + 0x30, ZState().lightingColors[2], 12);
            memcpy(rec + 0x40, ZState().lightingColors[3], 12);
        }
        memcpy(rec + 0x10, kDirDefault, sizeof(kDirDefault));
        WriteF(rec, 0x1C, ReadF(node, 0x160));
    }

    // _0x0084EF50 / _0x0084EFC0: fog plane & colour in slot 15 (FogConstant_Z).
    if (uint8_t* fog = static_cast<uint8_t*>(AcquireStateBlock(15)))
    {
        if (obj134 && obj134[0x5C] != 0)
        {
            float m[16];
            memcpy(m, obj134 + 0x10, sizeof(m));
            if (obj124)
            {
                if (const uint8_t* invPtr = ReadPtr(obj124, 0xD0))
                {
                    float invMat[16];
                    memcpy(invMat, invPtr, sizeof(invMat));
                    MulMat4(m, invMat, m);
                }
            }
            const float lenSq = m[4] * m[4] + m[5] * m[5] + m[6] * m[6];
            const float invLenSq = (lenSq > 0.0f) ? (1.0f / lenSq) : 0.0f;
            const float nx = m[4] * invLenSq;
            const float ny = m[5] * invLenSq;
            const float nz = m[6] * invLenSq;
            const float nw = -(nx * m[12] + ny * m[13] + nz * m[14]);
            WriteF(fog, 0x10, nx);
            WriteF(fog, 0x14, ny);
            WriteF(fog, 0x18, nz);
            WriteF(fog, 0x1C, nw);
            CopyVec3(fog, 0x20, obj134, 0x50);
            WriteF(fog, 0x2C, 1.0f);
        }
        else
        {
            memset(fog + 0x10, 0, 32);
            WriteF(fog, 0x1C, 1.0f);
        }
    }

    // Stages 2 & 3 (sRadiosityMap special bitmaps 2 & 3 via slot 45 / 0x00658A50).
    QueueItem& cur = CurrentQueueItem();
    if (obj124 && ReadU32(obj124, 0x94) != 0)
    {
        cur.setSpecialBitmap(2, ReadU32(obj124, 0xB8));
        cur.setSpecialBitmap(3, ReadU32(obj124, 0xBC));
    }
    else
    {
        cur.setSpecialBitmap(2, 0);
        cur.setSpecialBitmap(3, 0);
    }
}

} // namespace fuelgx
