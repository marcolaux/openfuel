// 2D primitive draw path: DrawQuad2D, DrawQuadRect, DrawTriangle2D, DrawFan2D, DrawStrip2D, DrawLine2D and the debug draws
// that reduce to them (DrawCrossMarker, DrawLineProjected, DrawString). One pipeline: position (pixels, origin top left),
// packed colour, uv; vertices come from the per-frame ring. The conventions follow docs/CONVENTIONS_CHECK.md (rows D1 to
// D19, L1 to L3) as applied in docs/BACKEND.md: view-space z through the projection, render flags per draw from the flag
// byte and the current material, blend only when the original blends, colour x2, line placement. Run state: Vita3K
// (backend_draw2d, backend_targets); the material, handle and bitmap lookups are never run (no engine objects).
//
// Queued drawing (docs/BACKEND.md): the draws write their vertices into the dynamic batch (gxm_buffers.cpp: 24-byte
// vertices, strips joined by degenerate vertices, lines as line lists, the fan as the strip the original builds) and the
// batch queues one draw item per segment; Draw2DDrawRecord draws such an item from RenderAndPresent. Everything a draw
// reads from the renderer state (material, texture, sampler, viewport / projection data, viewport list, target
// descriptor) is captured when the segment opens.
#include <math.h>
#include <string.h>

#include "bitmap_adapt.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/quad_batch.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"

namespace fuelgx
{
namespace gxm
{
namespace
{

// Positions are pixels of the current render target relative to the viewport rectangle (D12): the program subtracts the
// rectangle centre and divides by the half size (y runs down because the half height is negative), then multiplies x and
// y by z and writes w = z, clip z = a * z + b with the projection's P33 / P43 (D11; `vh_2d` of the retail shaders). No
// pre-transformed position, no RHW.
const char* kDraw2dVs =
    "void main(float3 aPosition, float4 aColor, float2 aUv, uniform float4 uVp, uniform float4 uZ,\n"
    "          float4 out vPosition : POSITION, float4 out vColor : COLOR0, float2 out vUv : TEXCOORD0)\n"
    "{\n"
    "  float z = aPosition.z;\n"
    "  float2 xy = (aPosition.xy - uVp.xy) / uVp.zw;\n"
    "  vPosition = float4(xy.x * z, xy.y * z * uZ.z, uZ.x * z + uZ.y, z);\n"
    "  vColor = aColor.bgra;\n"
    "  vUv = aUv;\n"
    "}\n";

// ph_2d: rgb = vertex.rgb * tex.rgb * 2, a = vertex.a * tex.a (D14). The untextured program is the same with a white
// texture assumed (the original always samples, the default bitmap's content is not known: CONVENTIONS_CHECK O3).
const char* kDraw2dFsColor =
    "float4 main(float4 vColor : COLOR0)\n"
    "{\n"
    "  return float4(2.0f * vColor.rgb, vColor.a);\n"
    "}\n";

const char* kDraw2dFsTex =
    "float4 main(float4 vColor : COLOR0, float2 vUv : TEXCOORD0, uniform sampler2D uTex)\n"
    "{\n"
    "  float4 t = tex2D(uTex, vUv);\n"
    "  return float4(2.0f * vColor.rgb * t.rgb, vColor.a * t.a);\n"
    "}\n";

constexpr int kFpVariants = kFragmentVariantsPerShader; // blend (off + 4 modes) x colour mask (4)

struct Draw2DState
{
    SceGxmShaderPatcher* patcher = nullptr;
    const SceGxmProgram* vsProg = nullptr;
    SceGxmShaderPatcherId vid = nullptr, fidColor = nullptr, fidTex = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    // [scene target is F16x4][textured][FragmentVariantIndex], created at first use
    SceGxmFragmentProgram* fp[2][2][kFpVariants] = {};
    const SceGxmProgramParameter* pVp = nullptr;
    const SceGxmProgramParameter* pZ = nullptr;
    GpuBlock seq; // sequential u16 indices 0..N-1, shared by every draw
    uint32_t seqCount = 0;
    float nearGlobal = 0.05f; // global 0x00A021D0
    // TEST-ONLY hook (Draw2DSetTexture): overrides the material lookup while set.
    uint16_t slot = kNoTextureSlot;
    SamplerState sampler;
    bool warnedBadSlot = false;
    bool warnedNoProjection = false;
    bool ready = false;
    // Per-frame 1-entry cache for ResolveTexture (avoids repeated handle/slot lookups across consecutive quads).
    const void* texCacheMat = nullptr;
    uint32_t texCacheFrame = 0xFFFFFFFFu;
    uint32_t texCacheHandle = 0;
    uint32_t texCacheMatFlags = 0;
    bool texCacheResult = false;
    uint16_t texCacheSlot = kNoTextureSlot;
    SamplerState texCacheSampler;
    // Active 2D draw-run cache across consecutive Draw2DDrawRecord calls (cleared by EndDraw2DRun).
    bool runActive = false;
    SceGxmContext* runCtx = nullptr;
    uint32_t runFlags = 0;
    bool runFlipY = false;
    SceGxmFragmentProgram* runFp = nullptr;
    void* runUbuf = nullptr;
    float runUVp[4] = {};
    float runUZ[4] = {};
    bool runTexBound = false;
    uint16_t runSlot = kNoTextureSlot;
    SamplerState runSampler;
};
Draw2DState g;

uint32_t PackColor(float r, float gr, float b, float a)
{
    auto q = [](float v) -> uint32_t {
        if (!(v > 0.0f)) v = 0.0f; // also catches NaN
        if (v > 1.0f) v = 1.0f;
        return (uint32_t)(v * 255.0f + 0.5f);
    };
    // D3DCOLOR (dword 0xAARRGGBB, memory order B, G, R, A), what 0x004ADA20 packs and what the engine writes into the
    // vertices it reserves with Virtual92; the vertex program swizzles it (`.bgra`).
    return q(b) | (q(gr) << 8) | (q(r) << 16) | (q(a) << 24);
}

// Lower clamp is the global 0x00A021D0 (near of the last SetupViewport, 0.05 at start), no upper bound (D11).
float ClampZ(float z) { return z > g.nearGlobal ? z : g.nearGlobal; }

Vertex2D MakeVertex(float x, float y, float z, uint32_t color, float u, float v)
{
    Vertex2D o;
    o.x = x; o.y = y; o.z = z; o.color = color; o.u = u; o.v = v;
    return o;
}

// The current material as far as the 2D draws read it (W2Texture of the decompile): fade at +0x18, flags at +0x48.
struct MaterialView
{
    bool has = false;
    float fade = 1.0f;
    uint32_t flags = 0;
    uint32_t type() const { return flags & 0x1F; }
};
MaterialView CurrentMaterial()
{
    MaterialView m;
    if (const uint8_t* r = CurrentMaterialRecord())
    {
        m.has = true;
        memcpy(&m.fade, r + bitmap::kMatOffFade, 4);
        memcpy(&m.flags, r + bitmap::kMatOffFlags, 4);
    }
    return m;
}

float Min(float a, float b) { return b < a ? b : a; }

// alpha_eff of the quad / triangle / strip calls: min(1, the colour alphas, material fade); blend when it is below 1 or the
// material has flag 0x20 (D9).
struct BlendDecision
{
    bool blend;
    float alphaEff;
};
BlendDecision DecideBlend(float alphaIn, const MaterialView& m)
{
    BlendDecision d;
    d.alphaEff = Min(1.0f, alphaIn);
    if (m.has) d.alphaEff = Min(d.alphaEff, m.fade);
    d.blend = d.alphaEff < 1.0f || (m.has && (m.flags & bitmap::kMatFlagBlend));
    return d;
}

// Packed render flags of a material-using draw (D10): base 3 (depth test and write) or 0 from the quad flag byte; blended:
// bit 0x10, depth write cleared unless the material type is 0x16; colour write 0xC unless the type is 0xB (depth only).
uint32_t RenderFlags(bool depthOn, bool blend, const MaterialView& m)
{
    uint32_t v = depthOn ? 3u : 0u;
    if (blend)
    {
        v |= 0x10u;
        if (!m.has || m.type() != bitmap::kMatTypeKeepDepth) v &= ~2u;
    }
    if (!m.has || m.type() != bitmap::kMatTypeColorOff) v |= 0xCu;
    return v;
}
// Lines, cross marker, projected line: no blend, no material (D18, L1, L2): colour write on, depth from the flag (0xF for
// DrawLine2D).
uint32_t LineFlags(bool depthOn) { return (depthOn ? 3u : 0u) | 0xCu; }

bool SameSamplerState(const SamplerState& a, const SamplerState& b)
{
    return a.minFilter == b.minFilter && a.magFilter == b.magFilter && a.mipFilter == b.mipFilter &&
           a.addrU == b.addrU && a.addrV == b.addrV && a.lodBiasRaw == b.lodBiasRaw && a.lodBias == b.lodBias;
}

// Where the texture of a draw comes from (D13, T1): the test hook while it is set, else the first texture handle of the
// current material resolved to a bitmap record, else the default bitmap; none = untextured (white assumed).
bool ResolveTexture(bool useMaterial, uint16_t* slot, SamplerState* sampler)
{
    if (g.slot != kNoTextureSlot)
    {
        *slot = g.slot;
        *sampler = g.sampler;
        return true;
    }
    const uint8_t* r = useMaterial ? CurrentMaterialRecord() : nullptr;
    uint32_t h = 0;
    uint32_t matFlags = 0;
    if (r)
    {
        memcpy(&h, r + bitmap::kMatOffTextureHandle0, 4);
        memcpy(&matFlags, r + bitmap::kMatOffFlags, 4);
    }
    const uint32_t frame = BuffersFrame();
    if (r == g.texCacheMat && frame == g.texCacheFrame && h == g.texCacheHandle && matFlags == g.texCacheMatFlags)
    {
        if (g.texCacheResult)
        {
            *slot = g.texCacheSlot;
            *sampler = g.texCacheSampler;
        }
        return g.texCacheResult;
    }
    EngineBitmap* bm = r ? static_cast<EngineBitmap*>(const_cast<void*>(ResolveEngineHandle(h))) : nullptr;
    float bias = 0.0f;
    uint16_t s = bm ? SlotForBitmap(bm, &bias) : kNoTextureSlot;
    if (s == kNoTextureSlot)
    {
        bm = DefaultBitmap();
        s = bm ? SlotForBitmap(bm, &bias) : kNoTextureSlot;
    }
    g.texCacheMat = r;
    g.texCacheFrame = frame;
    g.texCacheHandle = h;
    g.texCacheMatFlags = matFlags;
    if (s == kNoTextureSlot)
    {
        g.texCacheResult = false;
        return false;
    }
    // Sampler as the pass binder sets it (T1.cpp:247-306): quality 0 filters (min and mag linear, mip point), all point when
    // the bitmap lacks flag 4 at +0x20; address modes from the material flags (border 0x400 / 0x800, clamp 0x100 / 0x200).
    SamplerState st;
    const uint8_t* br = reinterpret_cast<const uint8_t*>(bm);
    if (!(br[bitmap::kOffFilterFlags] & 4))
        st.minFilter = st.magFilter = kFilterPoint;
    st.mipFilter = kMipFilterDisabled;
    st.addrU = (matFlags & bitmap::kMatFlagBorderU) ? kAddrClampFullBorder : (matFlags & bitmap::kMatFlagClampU) ? kAddrClamp : kAddrRepeat;
    st.addrV = (matFlags & bitmap::kMatFlagBorderV) ? kAddrClampFullBorder : (matFlags & bitmap::kMatFlagClampV) ? kAddrClamp : kAddrRepeat;
    st.lodBias = bias;
    g.texCacheResult = true;
    g.texCacheSlot = s;
    g.texCacheSampler = st;
    *slot = s;
    *sampler = st;
    return true;
}

SceGxmFragmentProgram* FragmentProgram(bool textured, uint32_t vflags, BlendMode mode)
{
    const int idx = FragmentVariantIndex((vflags & flag::kBlend) != 0, mode, vflags);
    const bool half = g_tt.active >= 0 && g_tt.t[g_tt.active].color == TargetColorFormat::F16x4;
    SceGxmFragmentProgram*& fp = g.fp[half ? 1 : 0][textured ? 1 : 0][idx];
    if (fp)
        return fp;
    const RenderFlagsDecoded d = DecodeRenderFlags(vflags);
    const SceGxmBlendInfo bi = MakeBlendInfo(d.blendEnable, mode, d.colorMask);
    const int r = sceGxmShaderPatcherCreateFragmentProgram(g.patcher, textured ? g.fidTex : g.fidColor,
                                                           half ? SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4
                                                                : SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                           SCE_GXM_MULTISAMPLE_NONE, &bi, g.vsProg, &fp);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateFragmentProgram(draw2d variant %d) -> 0x%08X\n", idx, (unsigned)r);
        fp = nullptr;
    }
    return fp;
}

} // namespace

bool Draw2DInit(SceGxmShaderPatcher* patcher)
{
    const SceGxmProgram* vs = CompileOrLoad("fuelgx_draw2d_vs.cg", kDraw2dVs, SCE_SHACCCG_PROFILE_VP);
    const SceGxmProgram* fsC = CompileOrLoad("fuelgx_draw2d_fs_color.cg", kDraw2dFsColor, SCE_SHACCCG_PROFILE_FP);
    const SceGxmProgram* fsT = CompileOrLoad("fuelgx_draw2d_fs_tex.cg", kDraw2dFsTex, SCE_SHACCCG_PROFILE_FP);
    if (!vs || !fsC || !fsT)
        return false;
    g.patcher = patcher;
    g.vsProg = vs;
    int r = sceGxmShaderPatcherRegisterProgram(patcher, vs, &g.vid);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(patcher, fsC, &g.fidColor);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(patcher, fsT, &g.fidTex);
    if (r < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(draw2d) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(vs, "aPosition");
    const SceGxmProgramParameter* aCol = sceGxmProgramFindParameterByName(vs, "aColor");
    const SceGxmProgramParameter* aUv = sceGxmProgramFindParameterByName(vs, "aUv");
    g.pVp = sceGxmProgramFindParameterByName(vs, "uVp");
    g.pZ = sceGxmProgramFindParameterByName(vs, "uZ");
    if (!aPos || !aCol || !aUv || !g.pVp || !g.pZ)
    {
        FUELGX_LOG("FAIL draw2d vertex parameters: aPosition=%p aColor=%p aUv=%p uVp=%p uZ=%p\n", aPos, aCol, aUv, g.pVp,
                   g.pZ);
        return false;
    }
    SceGxmVertexAttribute at[3];
    memset(at, 0, sizeof(at));
    at[0].streamIndex = 0; at[0].offset = offsetof(Vertex2D, x); at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[0].componentCount = 3; at[0].regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    at[1].streamIndex = 0; at[1].offset = offsetof(Vertex2D, color); at[1].format = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
    at[1].componentCount = 4; at[1].regIndex = sceGxmProgramParameterGetResourceIndex(aCol);
    at[2].streamIndex = 0; at[2].offset = offsetof(Vertex2D, u); at[2].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[2].componentCount = 2; at[2].regIndex = sceGxmProgramParameterGetResourceIndex(aUv);
    SceGxmVertexStream st;
    st.stride = sizeof(Vertex2D);
    st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(patcher, g.vid, at, 3, &st, 1, &g.vp);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateVertexProgram(draw2d) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    // The two common variants now (opaque colour write, textured and not); the others at first use.
    if (!FragmentProgram(false, 0xFu & ~flag::kBlend, BlendMode::SrcAlphaInvSrcAlpha) ||
        !FragmentProgram(true, 0xFu & ~flag::kBlend, BlendMode::SrcAlphaInvSrcAlpha))
        return false;
    const uint32_t kSeq = kBatchVertexCount;
    if (!GpuBlockAlloc(g.seq, FUELGX_MEM_LPDDR, kSeq * 2, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return false;
    uint16_t* idx = (uint16_t*)g.seq.base;
    for (uint32_t i = 0; i < kSeq; ++i)
        idx[i] = (uint16_t)i;
    g.seqCount = kSeq;
    g.ready = true;
    return true;
}

void Draw2DTerm(SceGxmShaderPatcher* patcher)
{
    if (patcher)
    {
        for (auto& format : g.fp)
            for (auto& row : format)
                for (SceGxmFragmentProgram* fp : row)
                    if (fp) sceGxmShaderPatcherReleaseFragmentProgram(patcher, fp);
        if (g.vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, g.vp);
        if (g.fidTex) sceGxmShaderPatcherUnregisterProgram(patcher, g.fidTex);
        if (g.fidColor) sceGxmShaderPatcherUnregisterProgram(patcher, g.fidColor);
        if (g.vid) sceGxmShaderPatcherUnregisterProgram(patcher, g.vid);
    }
    GpuBlockFree(g.seq);
    const float nearKeep = g.nearGlobal;
    g = Draw2DState();
    g.nearGlobal = nearKeep;
}

void SetNearPlaneGlobal(float nearPlane) { g.nearGlobal = nearPlane; }

// TEST-ONLY (gxm_textures.h): selects the texture of every following 2D draw, overriding the material lookup;
// kNoTextureSlot removes the override. The slot is bound at draw time (BindFragmentTexture copies the texture with
// `sampler` applied).
void Draw2DSetTexture(uint16_t slot, const SamplerState& sampler)
{
    g.slot = slot;
    g.sampler = sampler;
    g.warnedBadSlot = false;
    g.texCacheFrame = 0xFFFFFFFFu;
}

void EndDraw2DRun(SceGxmContext* ctx)
{
    if (!g.runActive)
        return;
    SceGxmContext* c = ctx ? ctx : g.runCtx;
    if (c)
        ApplyRenderFlags(c, flag::kDefault, ClipYFlipped());
    g.runActive = false;
    g.runCtx = nullptr;
    g.runFp = nullptr;
    g.runUbuf = nullptr;
    g.runTexBound = false;
}

BatchKey MakeBatchKey(bool useMaterial, uint32_t vflags, BlendMode mode, int32_t primType, int32_t extra)
{
    BatchKey k;
    k.material = useMaterial ? CurrentMaterialRecord() : nullptr;
    k.flags = vflags;
    k.primType = primType;
    k.extra = extra;
    k.blendMode = mode;
    uint16_t slot = kNoTextureSlot;
    SamplerState sampler;
    k.textured = ResolveTexture(useMaterial, &slot, &sampler);
    if (k.textured)
    {
        k.slot = slot;
        k.sampler = sampler;
    }
    k.view = GetView2D();
    k.viewport = g_tt.curViewport;
    k.descriptor = CurrentQueueItem().targetDescriptor();
    return k;
}

// Draws a queued batch record: the program variant, render flags, view uniforms and texture of its segment, the vertices from
// the batch buffer (record start vertex, 24-byte stride) with the sequential index list.
bool Draw2DDrawRecord(SceGxmContext* ctx, const LibRecord& rec, const DrawData& d)
{
    if (!g.ready || rec.primCount <= 0)
        return true;
    const BatchKey& k = d.key;
    const uint32_t n = rec.primType == 5 ? (uint32_t)rec.primCount + 2 : (uint32_t)rec.primCount * 2;
    if (n > g.seqCount)
        return false;
    const View2D& view = k.view;
    SceGxmFragmentProgram* fp = FragmentProgram(k.textured, k.flags, k.blendMode);
    if (!fp)
        return false;
    const bool flipY = ClipYFlipped();
    const bool firstInRun = !g.runActive || g.runCtx != ctx;
    if (firstInRun)
    {
        ApplyRenderFlags(ctx, k.flags, flipY);
        sceGxmSetVertexProgram(ctx, g.vp);
        sceGxmSetFragmentProgram(ctx, fp);
        g.runActive = true;
        g.runCtx = ctx;
        g.runFlags = k.flags;
        g.runFlipY = flipY;
        g.runFp = fp;
        g.runUbuf = nullptr;
        g.runTexBound = false;
    }
    else
    {
        if (k.flags != g.runFlags || flipY != g.runFlipY)
        {
            ApplyRenderFlags(ctx, k.flags, flipY);
            g.runFlags = k.flags;
            g.runFlipY = flipY;
        }
        if (fp != g.runFp)
        {
            sceGxmSetFragmentProgram(ctx, fp);
            g.runFp = fp;
        }
    }

    // Vertex uniforms: viewport centre and half size, and clip z = a * z + b with the clip fix-up applied (D11, D12).
    const float zA = view.zMinusWToW ? 2.0f * view.p33 - 1.0f : view.p33;
    const float zB = view.zMinusWToW ? 2.0f * view.p43 : view.p43;
    const float uVp[4] = {view.centre[0], view.centre[1], view.half[0], view.half[1]};
    const float uZ[4] = {zA, zB, view.flipY ? -1.0f : 1.0f, 0.0f};
    if (g.runUbuf && memcmp(uVp, g.runUVp, sizeof(uVp)) == 0 && memcmp(uZ, g.runUZ, sizeof(uZ)) == 0)
    {
        sceGxmSetVertexDefaultUniformBuffer(ctx, g.runUbuf);
    }
    else
    {
        void* ubuf = nullptr;
        if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &ubuf) != 0 || !ubuf)
        {
            FUELGX_LOG("FAIL draw2d: no vertex uniform buffer\n");
            EndDraw2DRun(ctx);
            return false;
        }
        sceGxmSetUniformDataF(ubuf, g.pVp, 0, 4, uVp);
        sceGxmSetUniformDataF(ubuf, g.pZ, 0, 4, uZ);
        g.runUbuf = ubuf;
        memcpy(g.runUVp, uVp, sizeof(uVp));
        memcpy(g.runUZ, uZ, sizeof(uZ));
    }

    if (k.textured)
    {
        if (!g.runTexBound || k.slot != g.runSlot || !SameSamplerState(k.sampler, g.runSampler))
        {
            if (!BindFragmentTexture(ctx, 0, k.slot, k.sampler))
            {
                if (!g.warnedBadSlot)
                    FUELGX_LOG("draw2d: texture slot %u cannot be bound, textured draws are skipped\n", (unsigned)k.slot);
                g.warnedBadSlot = true;
                EndDraw2DRun(ctx);
                return false;
            }
            g.runTexBound = true;
            g.runSlot = k.slot;
            g.runSampler = k.sampler;
        }
    }
    sceGxmSetVertexStream(ctx, 0, (const uint8_t*)(uintptr_t)rec.vb + (size_t)rec.startVertex * sizeof(Vertex2D));
    const bool isLines = (rec.primType != 5);
    if (isLines)
    {
        // Real PowerVR SGX543MP4+ hardware requires SCE_GXM_POLYGON_MODE_LINE to rasterize SCE_GXM_PRIMITIVE_LINES
        // (Vita3K rasterized lines even under TRIANGLE_FILL).
        sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_LINE);
        sceGxmSetBackPolygonMode(ctx, SCE_GXM_POLYGON_MODE_LINE);
        sceGxmSetFrontPointLineWidth(ctx, 1);
        sceGxmSetBackPointLineWidth(ctx, 1);
    }
    const int r = sceGxmDraw(ctx, isLines ? SCE_GXM_PRIMITIVE_LINES : SCE_GXM_PRIMITIVE_TRIANGLE_STRIP,
                             SCE_GXM_INDEX_FORMAT_U16, g.seq.base, n);
    if (isLines)
    {
        sceGxmSetFrontPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
        sceGxmSetBackPolygonMode(ctx, SCE_GXM_POLYGON_MODE_TRIANGLE_FILL);
    }
    if (r < 0)
    {
        FUELGX_LOG("FAIL draw2d: sceGxmDraw -> 0x%08X\n", (unsigned)r);
        EndDraw2DRun(ctx);
        return false;
    }
    return true;
}

namespace
{
enum class Mat : uint8_t
{
    Material, // quads, triangles, strips, fans: texture and blend from the current material
    None      // lines, markers: no blend, default texture
};

// D3D9 puts a line through the pixel centre of the row / column of an integer coordinate; GXM's pixel centres are at
// k + 0.5, so line vertices move by 0.5 (D16; quads need nothing, D15).
constexpr float kLineOffset = 0.5f;

// 1: the worker writes the roads of the small map straight into the batch memory, and quads do not read it back for their joins. The
// pictures are the same. 2: as 1, and what the worker wrote is compared, a difference is a line "FAIL hudwrite". 3: as 2 with a wrong
// vertex, so that it must complain.
tune::Tunable g_hudWrite("hudwrite", 0);

// Reserves `n` vertices of primitive type `prim` (2 lines, 5 strip) in the batch for a draw with the given packed flags;
// the caller writes them and calls EndVerts. nullptr: nothing queued.
Vertex2D* BeginVerts(GxmRenderer& r, Mat mat, uint32_t vflags, BlendMode mode, int prim, uint32_t n)
{
    if (!g.ready)
        return nullptr;
    if (mat == Mat::Material && prim == 5 && g.slot == kNoTextureSlot)
    {
        const uint32_t viewGen = View2DGeneration();
        if (Vertex2D* fast = BatchReserveSameStrip(CurrentMaterialRecord(), vflags, mode, g_tt.curViewport,
                                                   CurrentQueueItem().targetDescriptor(), viewGen, (int32_t)n))
            return fast;
        const BatchKey key = MakeBatchKey(true, vflags, mode, 5, 0);
        Vertex2D* dst = BatchReserve(r, key, (int32_t)n);
        if (dst)
            BatchSetViewGen(viewGen);
        return dst;
    }
    const BatchKey key = MakeBatchKey(mat == Mat::Material, vflags, mode, prim, 0);
    return BatchReserve(r, key, (int32_t)n);
}
// 0x00851D80 and the vec3 update that follow every write: join to the previous strip, remember the last vertex. Lines
// pass zeros (no join for them).
struct StripEnd
{
    float x, y, z;
    StripEnd(float px, float py, float pz) : x(px), y(py), z(pz) {}
    StripEnd(const Vertex2D& v) : x(v.x), y(v.y), z(v.z) {}
};
void EndVerts(int prim, const StripEnd& first, const StripEnd& last)
{
    if (prim == 5)
    {
        BatchJoin(first.x, first.y, first.z);
        BatchSetLast(last.x, last.y, last.z);
    }
    else
    {
        BatchJoin(0, 0, 0);
        BatchSetLast(0, 0, 0);
    }
}

// Tells the horizon glow which part of the screen one shape of a 2D draw lies on (ordinary memory, not the batch's). One
// shape at a time: a batch holds the panels of both sides of the screen, and the box round all of them would take the sky.
template <typename Point>
void CoverShape(const Point* p, uint32_t n)
{
    if (!postfx::GlowOn() || n == 0u)
        return;
    float x0 = p[0].x, y0 = p[0].y, x1 = x0, y1 = y0;
    for (uint32_t i = 1u; i < n; ++i)
    {
        x0 = Min(x0, p[i].x);
        y0 = Min(y0, p[i].y);
        x1 = x1 < p[i].x ? p[i].x : x1;
        y1 = y1 < p[i].y ? p[i].y : y1;
    }
    postfx::GlowCover(x0, y0, x1, y1);
}

// Copies `n` finished vertices into the batch (strips and line lists).
bool QueueVerts(GxmRenderer& r, Mat mat, uint32_t vflags, BlendMode mode, int prim, const Vertex2D* v, uint32_t n)
{
    Vertex2D* dst = BeginVerts(r, mat, vflags, mode, prim, n);
    if (!dst)
        return false;
    memcpy(dst, v, n * sizeof(Vertex2D));
    CoverShape(v, n);
    EndVerts(prim, v[0], v[n - 1]);
    return true;
}

// Material-using draw: decides blend, render flags and operation, then queues the strip.
bool QueueMaterial(GxmRenderer& r, const Vertex2D* v, uint32_t n, bool depthOn, float alphaIn)
{
    const MaterialView m = CurrentMaterial();
    const BlendDecision b = DecideBlend(alphaIn, m);
    return QueueVerts(r, Mat::Material, RenderFlags(depthOn, b.blend, m),
                      m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, v, n);
}

bool QueueLines(GxmRenderer& r, Vertex2D* v, uint32_t n, bool depthOn)
{
    for (uint32_t i = 0; i < n; ++i)
    {
        v[i].x += kLineOffset;
        v[i].y += kLineOffset;
    }
    return QueueVerts(r, Mat::None, LineFlags(depthOn), BlendMode::SrcAlphaInvSrcAlpha, 2, v, n);
}

// View-space point to target pixels exactly as 0x00851400 / 0x008515E0 (L1): w = 1 / (z * P34), sx = x * P11 * w,
// sy = y * P22 * w, then through the viewport rectangle centre and half size.
void ProjectToPixels(const View2D& v, const Vec3f& p, float* px, float* py)
{
    const float w = 1.0f / (p.z * v.p34);
    const float sx = p.x * v.p11 * w;
    const float sy = p.y * v.p22 * w;
    *px = sx * v.half[0] + v.centre[0];
    *py = v.centre[1] - sy * (-v.half[1]);
}
} // namespace

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// Virtuals
// ---------------------------------------------------------------------------------------------------------
// No scene is needed: every draw is queued (docs/BACKEND.md) and drawn by RenderAndPresent.
#define FUELGX_2D_PROLOGUE() \
    if (!initialized_)       \
    return

// Four corners as the caller wrote them, drawn as the strip 0 1 2 3 (triangles 012 and 123), W2.cpp:272-285. Vertex alpha is
// the raw `alpha` argument; min(alpha, 1, fade) only decides the blend (D4). `flag` != 0: depth test and write on.
void GxmRenderer::DrawQuad2D(const Vec2f* positions, const Vec3f* colors, const Vec2f* uvs, float z, float alpha,
                             uint8_t flag)
{
    FUELGX_2D_PROLOGUE();
    if (!positions || !colors)
        return;
    z = gxm::ClampZ(z);
    const gxm::MaterialView m = gxm::CurrentMaterial();
    const gxm::BlendDecision b = gxm::DecideBlend(alpha, m);
    Vertex2D* dst = gxm::BeginVerts(*this, gxm::Mat::Material, gxm::RenderFlags(flag != 0, b.blend, m),
                                    m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, 4);
    if (!dst)
        return;
    gxm::CoverShape(positions, 4u);
    const bool sameColor =
        colors[0].x == colors[1].x && colors[0].y == colors[1].y && colors[0].z == colors[1].z &&
        colors[0].x == colors[2].x && colors[0].y == colors[2].y && colors[0].z == colors[2].z &&
        colors[0].x == colors[3].x && colors[0].y == colors[3].y && colors[0].z == colors[3].z;
    if (sameColor)
    {
        const uint32_t col = gxm::PackColor(colors[0].x, colors[0].y, colors[0].z, alpha);
        if (uvs)
        {
            for (int i = 0; i < 4; ++i)
                dst[i] = {positions[i].x, positions[i].y, z, col, uvs[i].x, uvs[i].y};
        }
        else
        {
            for (int i = 0; i < 4; ++i)
                dst[i] = {positions[i].x, positions[i].y, z, col, 0.0f, 0.0f};
        }
    }
    else
    {
        for (int i = 0; i < 4; ++i)
            dst[i] = gxm::MakeVertex(positions[i].x, positions[i].y, z,
                                     gxm::PackColor(colors[i].x, colors[i].y, colors[i].z, alpha),
                                     uvs ? uvs[i].x : 0.0f, uvs ? uvs[i].y : 0.0f);
    }
    if (gxm::g_hudWrite.get() > 0) // the batch memory is uncached: the ends come from where they were taken
        gxm::EndVerts(5, {positions[0].x, positions[0].y, z}, {positions[3].x, positions[3].y, z});
    else
        gxm::EndVerts(5, dst[0], dst[3]);
}

namespace gxm
{
// A finished triangle strip with the current solid material, never depth tested, always blended (the minimap's lines,
// hud_minimap_strip.h). `vertices` is ordinary memory: the batch memory is uncached, so it is written in one copy and
// the join reads the two ends from here.
void DrawSolidStrip2D(Renderer* renderer, Vertex2D* vertices, uint32_t count)
{
    if (!renderer || !vertices || count == 0u || !g.ready)
        return;
    GxmRenderer& r = *static_cast<GxmRenderer*>(renderer);
    const float z = ClampZ(vertices[0].z);
    if (z != vertices[0].z)
        for (uint32_t i = 0u; i < count; ++i)
            vertices[i].z = z;
    const MaterialView m = CurrentMaterial();
    const BlendMode mode = m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha;
    Vertex2D* dst = BeginVerts(r, Mat::Material, RenderFlags(false, true, m), mode, 5, count);
    if (!dst)
        return;
    memcpy(dst, vertices, count * sizeof(Vertex2D));
    CoverShape(vertices, count); // one box round the map's lines: a call for each of its many points is too dear
    EndVerts(5, vertices[0], vertices[count - 1u]);
}

// A strip in one colour (D3DCOLOR, blended when its alpha is not full) at `depth` before the camera of the current projection, its points
// from -1 to 1 with y up. No texture. Tested against the depth of the scene, which it writes when it is not blended.
void DrawFlatStrip(Renderer* renderer, const Vec2f* points, uint32_t count, float depth, uint32_t colour)
{
    if (!renderer || !points || count < 3u || !g.ready)
        return;
    GxmRenderer& r = *static_cast<GxmRenderer*>(renderer);
    const BatchKey key = MakeBatchKey(false, RenderFlags(true, (colour >> 24) != 255u, MaterialView()), BlendMode::SrcAlphaInvSrcAlpha, 5, 0);
    Vertex2D* dst = BatchReserve(r, key, static_cast<int32_t>(count));
    if (!dst)
        return;
    const View2D& v = key.view;
    const auto at = [&](const Vec2f& p) { return Vec2f{v.centre[0] + p.x * v.half[0], v.centre[1] + p.y * v.half[1]}; };
    for (uint32_t i = 0u; i < count; ++i)
    {
        const Vec2f p = at(points[i]);
        dst[i] = {p.x, p.y, depth, colour, 0.0f, 0.0f};
    }
    const Vec2f first = at(points[0]), last = at(points[count - 1u]);
    EndVerts(5, {first.x, first.y, depth}, {last.x, last.y, depth});
}

int HudWrite() { return g_hudWrite.get(); }
float HudWriteDepth(float z) { return ClampZ(z); }
Vertex2D* SetStripAside(uint32_t count) { return g.ready ? BatchSetAside(count) : nullptr; }

// As DrawSolidStrip2D, for vertices that already lie where SetStripAside said. `boxes`: least and greatest corner of each part.
bool DrawPlacedStrip2D(Renderer* renderer, const Vertex2D* placed, uint32_t count, const Vec2f (*boxes)[2], uint32_t boxCount)
{
    if (!renderer || !placed || count == 0u || !g.ready)
        return false;
    const MaterialView m = CurrentMaterial();
    const BlendMode mode = m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha;
    if (!BatchDrawPlaced(*static_cast<GxmRenderer*>(renderer), MakeBatchKey(true, RenderFlags(false, true, m), mode, 5, 0), placed, count))
        return false;
    for (uint32_t i = 0u; i < boxCount; ++i)
        CoverShape(boxes[i], 2u);
    return true;
}

void DrawQuadBatch2D(Renderer* renderer, const QuadCorner* corners, uint32_t quads, float z, bool blend)
{
    if (!renderer || !corners || quads == 0u || !g.ready)
        return;
    GxmRenderer& r = *static_cast<GxmRenderer*>(renderer);
    z = ClampZ(z);
    const MaterialView m = CurrentMaterial();
    const bool effBlend = blend || (m.has && ((m.fade < 1.0f) || (m.flags & bitmap::kMatFlagBlend)));
    const uint32_t totalVerts = quads * 6u - 2u;
    Vertex2D* dst = BeginVerts(r, Mat::Material, RenderFlags(false, effBlend, m),
                               m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, totalVerts);
    if (!dst)
        return;
    Vertex2D* out = dst;
    for (uint32_t q = 0u; q < quads; ++q)
    {
        const QuadCorner* c = corners + q * 4u;
        if (q > 0u)
        {
            *out++ = {c[-1].x, c[-1].y, z, 0u, -1.0f, -1.0f};
            *out++ = {c[0].x, c[0].y, z, 0u, -1.0f, -1.0f};
        }
        for (int i = 0; i < 4; ++i)
            *out++ = {c[i].x, c[i].y, z, c[i].color, c[i].u, c[i].v};
        CoverShape(c, 4u);
    }
    const QuadCorner &a = corners[0], &b = corners[quads * 4u - 1u];
    if (g_hudWrite.get() > 0)
        EndVerts(5, {a.x, a.y, z}, {b.x, b.y, z});
    else
        EndVerts(5, dst[0], dst[totalVerts - 1u]);
}
} // namespace gxm

// p = min corner, q = max corner, r / s = (u, v) of those corners; vertices TL TR BL BR, colorTop on the first two.
// Vertex alpha = colour alpha * alpha_eff with alpha_eff = min(1, both colour alphas, material fade) (D3).
void GxmRenderer::DrawQuadRect(const Vec2f* p, const Vec2f* q, const float* r, const float* s, const Vec4f* colorTop,
                               const Vec4f* colorBottom, float z, uint8_t flag)
{
    FUELGX_2D_PROLOGUE();
    if (!p || !q || !colorTop || !colorBottom)
        return;
    z = gxm::ClampZ(z);
    const gxm::MaterialView m = gxm::CurrentMaterial();
    const float alphaIn = gxm::Min(colorTop->w, colorBottom->w);
    const gxm::BlendDecision b = gxm::DecideBlend(alphaIn, m);
    const uint32_t ct = gxm::PackColor(colorTop->x, colorTop->y, colorTop->z, colorTop->w * b.alphaEff);
    const uint32_t cb = gxm::PackColor(colorBottom->x, colorBottom->y, colorBottom->z, b.alphaEff * colorBottom->w);
    const float u0 = r ? r[0] : 0.0f, v0 = r ? r[1] : 0.0f, u1 = s ? s[0] : 0.0f, v1 = s ? s[1] : 0.0f;
    Vertex2D v[4] = {
        gxm::MakeVertex(p->x, p->y, z, ct, u0, v0), // top left
        gxm::MakeVertex(q->x, p->y, z, ct, u1, v0), // top right
        gxm::MakeVertex(p->x, q->y, z, cb, u0, v1), // bottom left
        gxm::MakeVertex(q->x, q->y, z, cb, u1, v1), // bottom right
    };
    gxm::QueueVerts(*this, gxm::Mat::Material, gxm::RenderFlags(flag != 0, b.blend, m),
                    m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, v, 4);
}

// No flag byte: depth test and write on. Vertex alpha is the raw colour alpha, the blend decision uses min(1, a, fade). The
// original queues it as a strip of 3 (W2.cpp slot 96: 5 vertex slots, 1 primitive).
void GxmRenderer::DrawTriangle2D(const Vec2f* p0, const Vec2f* p1, const Vec2f* p2, const Vec4f* color, float z)
{
    FUELGX_2D_PROLOGUE();
    if (!p0 || !p1 || !p2 || !color)
        return;
    z = gxm::ClampZ(z);
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    Vertex2D v[3] = {gxm::MakeVertex(p0->x, p0->y, z, c, 0, 0), gxm::MakeVertex(p1->x, p1->y, z, c, 0, 0),
                     gxm::MakeVertex(p2->x, p2->y, z, c, 0, 0)};
    gxm::QueueMaterial(*this, v, 3, true, color->w);
}

// `count` = number of triangles. The original (W3.cpp slot 97) builds a triangle strip of 5 * count - 2 vertices: the first
// triangle (centre, rim 1, rim 2), then per further triangle the five vertices (previous rim, centre, centre, previous
// rim, next rim) whose first four are degenerate. count + 2 points are read: centre first, then count + 1 rim points.
void GxmRenderer::DrawFan2D(const Vec2f* points, int32_t count, const Vec4f* color, float z)
{
    FUELGX_2D_PROLOGUE();
    if (!points || !color || count < 1 || count > 2000)
        return;
    z = gxm::ClampZ(z);
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    const gxm::MaterialView m = gxm::CurrentMaterial();
    const gxm::BlendDecision b = gxm::DecideBlend(color->w, m);
    const uint32_t verts = (uint32_t)count * 5 - 2;
    Vertex2D* dst = gxm::BeginVerts(*this, gxm::Mat::Material, gxm::RenderFlags(true, b.blend, m),
                                    m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, verts);
    if (!dst)
        return;
    auto put = [&](uint32_t i, const Vec2f& p) { dst[i] = gxm::MakeVertex(p.x, p.y, z, c, 0, 0); };
    put(0, points[0]);
    put(1, points[1]);
    put(2, points[2]);
    uint32_t o = 3;
    for (int32_t t = 1; t < count; ++t) // rim point t + 1 closes triangle t + 1
    {
        const Vec2f& prev = points[t + 1];
        const Vec2f& cur = points[t + 2];
        put(o++, prev);
        put(o++, points[0]);
        put(o++, points[0]);
        put(o++, prev);
        put(o++, cur);
    }
    gxm::CoverShape(points, static_cast<uint32_t>(count) + 2u);
    gxm::EndVerts(5, dst[0], dst[verts - 1]);
}

// triangleCount + 2 points as a strip, the points unchanged (W3.cpp slot 84).
void GxmRenderer::DrawStrip2D(const Vec2f* points, int32_t triangleCount, const Vec4f* color, float z)
{
    FUELGX_2D_PROLOGUE();
    if (!points || !color || triangleCount < 1 || triangleCount > 2000)
        return;
    z = gxm::ClampZ(z);
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    const uint32_t n = (uint32_t)triangleCount + 2;
    const gxm::MaterialView m = gxm::CurrentMaterial();
    const gxm::BlendDecision b = gxm::DecideBlend(color->w, m);
    Vertex2D* dst = gxm::BeginVerts(*this, gxm::Mat::Material, gxm::RenderFlags(true, b.blend, m),
                                    m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha, 5, n);
    if (!dst)
        return;
    for (uint32_t i = 0; i < n; ++i)
        dst[i] = gxm::MakeVertex(points[i].x, points[i].y, z, c, 0, 0);
    gxm::CoverShape(points, n);
    gxm::EndVerts(5, dst[0], dst[n - 1]);
}

// Slot 88: format flags 0xF (depth test and write, colour write), no blend, no material (D18); +0.5 pixel placement (D16).
void GxmRenderer::DrawLine2D(const Vec2f* p0, const Vec2f* p1, const Vec4f* color, float z)
{
    FUELGX_2D_PROLOGUE();
    if (!p0 || !p1 || !color)
        return;
    z = gxm::ClampZ(z);
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    Vertex2D v[2] = {gxm::MakeVertex(p0->x, p0->y, z, c, 0, 0), gxm::MakeVertex(p1->x, p1->y, z, c, 0, 0)};
    gxm::QueueLines(*this, v, 2, true);
}

// Slot 89 (L1): two VIEW-SPACE points, projected with P11, P22, P34 of the projection block and the viewport rectangle;
// vertex z = the view z, unclamped. `flag`: depth test and write on / off. No blend. Needs SetProjectionMatrix.
void GxmRenderer::DrawLineProjected(const Vec3f* p0, const Vec3f* p1, const Vec4f* color, uint8_t flag, int32_t)
{
    FUELGX_2D_PROLOGUE();
    if (!p0 || !p1 || !color)
        return;
    const gxm::View2D view = gxm::GetView2D();
    if (!view.hasProjection)
    {
        if (!gxm::g.warnedNoProjection)
            FUELGX_LOG("DrawLineProjected / DrawCrossMarker: no projection set, nothing drawn\n");
        gxm::g.warnedNoProjection = true;
        return;
    }
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    float x0, y0, x1, y1;
    gxm::ProjectToPixels(view, *p0, &x0, &y0);
    gxm::ProjectToPixels(view, *p1, &x1, &y1);
    Vertex2D v[2] = {gxm::MakeVertex(x0, y0, p0->z, c, 0, 0), gxm::MakeVertex(x1, y1, p1->z, c, 0, 0)};
    gxm::QueueLines(*this, v, 2, flag != 0);
}

// Slot 91 (L2): a VIEW-SPACE point, projected as slot 89; skipped when z < 0. Four vertices as two lines of half extent
// `halfExtent` (horizontal, vertical), vertex z = the point's z (not clamped). `flag` as slot 89. No blend.
void GxmRenderer::DrawCrossMarker(const Vec3f* point, const Vec4f* color, float halfExtent, uint8_t flag)
{
    FUELGX_2D_PROLOGUE();
    if (!point || !color || point->z < 0.0f)
        return;
    const gxm::View2D view = gxm::GetView2D();
    if (!view.hasProjection)
    {
        if (!gxm::g.warnedNoProjection)
            FUELGX_LOG("DrawLineProjected / DrawCrossMarker: no projection set, nothing drawn\n");
        gxm::g.warnedNoProjection = true;
        return;
    }
    float sx, sy;
    gxm::ProjectToPixels(view, *point, &sx, &sy);
    const float z = point->z;
    const uint32_t c = gxm::PackColor(color->x, color->y, color->z, color->w);
    Vertex2D v[4] = {
        gxm::MakeVertex(sx - halfExtent, sy, z, c, 0, 0),
        gxm::MakeVertex(sx + halfExtent, sy, z, c, 0, 0),
        gxm::MakeVertex(sx, sy - halfExtent, z, c, 0, 0),
        gxm::MakeVertex(sx, sy + halfExtent, z, c, 0, 0),
    };
    gxm::QueueLines(*this, v, 4, flag != 0);
}

// Slot 92, 0x008517C0. Reserves `a2` vertices of primitive type `a4` (2 = line list, 5 = strip) in the dynamic batch for the
// current material and returns the address to write them to (Vertex2D, 24 bytes, pixel positions as the 2D draws); `a5` is
// the draw item's pass-kind byte. The flags are 3 (depth test and write) adjusted by the material as DrawQuad2D does; the
// blend decision is: `a3` != 0 forces it (the alpha test value is then 0), otherwise material fade below 1 or material flag
// 0x20. `v` is the first vertex position (x, y, z), written into the join slots of a strip that follows another one in the
// same segment. The caller writes the vertices and then calls Virtual93 with the last vertex and the count it used.
int32_t GxmRenderer::Virtual92(const Vec3f* v, int32_t a2, uint8_t a3, int32_t a4, int32_t a5)
{
    if (!initialized_ || !v)
        return 0;
    const gxm::MaterialView m = gxm::CurrentMaterial();
    float t = a3 ? 0.0f : 1.0f;
    if (m.has && !(m.fade > t))
        t = m.fade;
    const bool blend = t < 1.0f || (m.has && (m.flags & bitmap::kMatFlagBlend));
    const uint32_t flags = gxm::RenderFlags(true, blend, m);
    const gxm::BatchKey key = gxm::MakeBatchKey(true, flags, m.has ? DecodeBlendMode(m.flags) : BlendMode::SrcAlphaInvSrcAlpha,
                                           a4, a5);
    Vertex2D* dst = gxm::BatchReserve(*this, key, a2);
    if (!dst)
        return 0;
    gxm::BatchJoin(v->x, v->y, v->z);
    return (int32_t)(uintptr_t)dst;
}

// Slot 98 (L3, W4.cpp:192-330). The font material and glyph table come from SetFont (gxm_engine.h); the font is made the
// current material for the call and the previous material restored, as the original does. Glyphs are DrawQuadRect calls.
// Characters >= 0x80 index the table as unsigned bytes (the original indexes with a signed char, which reads before the
// table; only 0xA3 and 0xB5 below are special). `z` is a float here (an int argument in the original), `a5` unused.
void GxmRenderer::DrawString(const Vec2f* pos, const char* text, const Vec4f* baseColor, float z, int32_t, uint8_t flag)
{
    if (!initialized_ || !pos || !text || !baseColor)
        return;
    const FontGlyph* glyphs = gxm::FontGlyphs();
    const EngineMaterial* font = gxm::FontMaterial();
    if (!glyphs || !font)
    {
        FUELGX_STUB(); // no font supplied (SetFont)
        return;
    }
    const uint8_t* saved = gxm::CurrentMaterialRecord();
    SetMaterial(font);

    // fistp with round-down control word (Main_Z.cpp:26): floor.
    const float homeX = floorf(pos->x), homeY = floorf(pos->y);
    Vec2f cursor = {homeX, homeY};
    Vec4f color = *baseColor;
    bool outline = false, rightAligned = false;
    static const Vec4f black = {0.0f, 0.0f, 0.0f, 1.0f}; // global 0x00A064C8
    const float scaleX = 1.0f;
    const float scaleY = 1.0f;
    const uint8_t refLineH = glyphs[static_cast<unsigned char>(' ')].lineHeight
        ? glyphs[static_cast<unsigned char>(' ')].lineHeight
        : glyphs[static_cast<unsigned char>('A')].lineHeight;
    const float lineAdvance = (refLineH > 0u) ? (static_cast<float>(refLineH) * scaleY) : (11.0f * scaleY);
    const unsigned char* str = reinterpret_cast<const unsigned char*>(text);
    while (*str)
    {
        const unsigned char c = *str++;
        if (c == '\n' || c == '~')
        {
            cursor.x = homeX;
            cursor.y += lineAdvance;
            continue;
        }
        if (c == 0xA3 && !rightAligned)
        {
            rightAligned = true;
            for (const unsigned char* p = str; *p; ++p)
                if (*p != 0xB5 && *p != '^')
                    cursor.x -= glyphs[*p].advance * scaleX;
            continue;
        }
        if (c == 0xB5)
        {
            outline = !outline;
            continue;
        }
        if (c == '^')
        {
            if (!str[0] || !str[1] || !str[2])
                break;
            color.x = (float)(str[0] - '0') * 0.1f * baseColor->x;
            color.y = (float)(str[1] - '0') * 0.1f * baseColor->y;
            color.z = (float)(str[2] - '0') * 0.1f * baseColor->z;
            str += 3;
            continue;
        }
        const FontGlyph& g = glyphs[c];
        if (c == ' ' || !g.visible)
        {
            cursor.x += g.advance * scaleX;
            continue;
        }
        const float y0 = cursor.y + static_cast<float>(g.yOffset) * scaleY;
        const float y1 = y0 + g.height * scaleY;
        const Vec2f start = {cursor.x, y0};
        const Vec2f end = {cursor.x + g.advance * scaleX, y1};
        const float uv0[2] = {g.u0, g.v0}, uv1[2] = {g.u1, g.v1};
        if (outline)
        {
            // Four copies in black, one pixel left / right / up / down (0x00655670; the helper is not decompiled: it is
            // assumed to be DrawQuadRect with that colour).
            const float off[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
            for (const auto& o : off)
            {
                const Vec2f s = {start.x + o[0], start.y + o[1]}, e = {end.x + o[0], end.y + o[1]};
                DrawQuadRect(&s, &e, uv0, uv1, &black, &black, z, flag);
            }
        }
        DrawQuadRect(&start, &end, uv0, uv1, &color, &color, z, flag);
        cursor.x = end.x;
    }
    // Restore the previous material (null: the default material, as SetMaterial(nullptr) does).
    SetMaterial(reinterpret_cast<const EngineMaterial*>(saved));
}

} // namespace fuelgx
