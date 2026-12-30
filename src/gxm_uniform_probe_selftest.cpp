// FUELGX_SELFTEST: which operator forms of the translated game vertex programs read the "c" register array per channel.
// Test programs written for this test only. See include/fuelgx/gxm_uniform_probe_selftest.h.
#ifdef FUELGX_SELFTEST

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "fuelgx/gxm_uniform_probe_selftest.h"
#include "gxm_internal.h"

using namespace fuelgx;
using namespace fuelgx::gxm;

namespace
{
// Register values set through the interface: material diffuse c58, emissive c59 (SetMaterial), light block c63..c66.
const float kD[3] = {0.8f, 0.4f, 0.2f};
const float kE[3] = {0.1f, 0.3f, 0.5f};
const float kAmb[3] = {0.9f, 0.5f, 0.2f};
const float kLc[3] = {0.5f, 0.6f, 0.7f};
const float kG[4] = {1.0f, 0.5f, 0.25f, 1.0f}; // c63 (gouraud default; w = 1 is also used as the scalar 1)

struct Variant
{
    const char* label;
    const char* body; // statements writing vLight.xyz; `n` is float3(0, 0, 1), dot(c[64].xyz, n) = 0
    float want[3];
    bool overload = false; // true: the program starts with the translator's scalar-first overloads (kScalarFirstPrelude)
};

// The overloads under test as the fix: the lines the translator's prelude emits (float3 forms; tools/hlsl2cg.py SCALAR_FIRST).
const char* kScalarFirstPrelude =
    "float3 clamp(float a, float3 x, float3 y) { return clamp(float3(a, a, a), x, y); }\n"
    "float3 fmod(float a, float3 x) { return fmod(float3(a, a, a), x); }\n"
    "float3 lerp(float a, float b, float3 x) { return lerp(float3(a, a, a), float3(b, b, b), x); }\n"
    "float3 max(float a, float3 x) { return max(float3(a, a, a), x); }\n"
    "float3 min(float a, float3 x) { return min(float3(a, a, a), x); }\n"
    "float3 pow(float a, float3 x) { return pow(float3(a, a, a), x); }\n"
    "float3 smoothstep(float a, float b, float3 x) { return smoothstep(float3(a, a, a), float3(b, b, b), x); }\n"
    "float3 step(float a, float3 x) { return step(float3(a, a, a), x); }\n";

float Clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

const Variant kVariants[] = {
    {"copy c58.xyz", "vLight.xyz = c[58].xyz;", {kD[0], kD[1], kD[2]}},
    {"copy float4 c58 into .xyz", "float4 t = c[58]; vLight.xyz = t;", {kD[0], kD[1], kD[2]}},
    {"float4 mad into .xyz", "vLight.xyz = (c[58] * 1.0f + c[59]);", {kD[0] + kE[0], kD[1] + kE[1], kD[2] + kE[2]}},
    {"translated lighting, float4 ops",
     "float4 dl = (max(0.0f, dot(c[64], n))) * c[66] + c[65]; vLight.xyz = (dl * c[58] + c[59]) * c[63];",
     {(kAmb[0] * kD[0] + kE[0]) * kG[0], (kAmb[1] * kD[1] + kE[1]) * kG[1], (kAmb[2] * kD[2] + kE[2]) * kG[2]}},
    {"same, .xyz operands",
     "float4 dl = max(0.0f, dot(c[64].xyz, n)) * c[66] + c[65]; vLight.xyz = (dl.xyz * c[58].xyz + c[59].xyz) * c[63].xyz;",
     {(kAmb[0] * kD[0] + kE[0]) * kG[0], (kAmb[1] * kD[1] + kE[1]) * kG[1], (kAmb[2] * kD[2] + kE[2]) * kG[2]}},
    {"unfixed: min(scalar literal, float3 literal)", "vLight.xyz = min(1.0f, float3(0.3f, 0.6f, 0.9f));", {0.3f, 0.6f, 0.9f}},
    {"unfixed: min(scalar literal, c58.xyz * 2)", "vLight.xyz = min(1.0f, c[58].xyz * 2.0f);", {1.0f, 0.8f, 0.4f}},
    {"unfixed: min(scalar uniform c63.w, c58.xyz * 2)", "vLight.xyz = min(c[63].w, c[58].xyz * 2.0f);", {1.0f, 0.8f, 0.4f}},
    {"min(float3(c63.w x3), c58.xyz * 2)", "vLight.xyz = min(float3(c[63].w, c[63].w, c[63].w), c[58].xyz * 2.0f);", {1.0f, 0.8f, 0.4f}},
    {"unfixed: max(scalar uniform 0, c58.xyz)", "vLight.xyz = max(c[63].w * 0.0f, c[58].xyz);", {kD[0], kD[1], kD[2]}},
    {"clamp(c58.xyz*2, 0, 0.9) scalar bounds", "vLight.xyz = clamp(c[58].xyz * 2.0f, 0.0f, 0.9f);", {0.9f, 0.8f, 0.4f}},
    {"lerp(float3, float3, scalar)", "vLight.xyz = lerp(c[58].xyz, c[59].xyz, c[63].w * 0.5f);",
     {(kD[0] + kE[0]) * 0.5f, (kD[1] + kE[1]) * 0.5f, (kD[2] + kE[2]) * 0.5f}},
    {"unfixed: translated lighting then min(scalar uniform, float3)",
     "float4 dl = (max(0.0f, dot(c[64], n))) * c[66] + c[65]; vLight.xyz = (dl * c[58] + c[59]) * c[63];"
     " vLight.xyz = min(c[63].w, vLight.xyz);",
     {Clamp01((kAmb[0] * kD[0] + kE[0]) * kG[0]), Clamp01((kAmb[1] * kD[1] + kE[1]) * kG[1]),
      Clamp01((kAmb[2] * kD[2] + kE[2]) * kG[2])}},
    {"clamp(c58.xyz*2, uniform scalar bounds)", "vLight.xyz = clamp(c[58].xyz * 2.0f, c[63].w * 0.0f, c[63].w * 0.9f);", {0.9f, 0.8f, 0.4f}},
    {"scalar uniform - float3", "vLight.xyz = c[63].w - c[58].xyz;", {1.0f - kD[0], 1.0f - kD[1], 1.0f - kD[2]}},
    {"scalar uniform * float3", "vLight.xyz = c[63].w * c[58].xyz;", {kD[0], kD[1], kD[2]}},
    {"min(float3, scalar uniform)", "vLight.xyz = min(c[58].xyz * 2.0f, c[63].w);", {1.0f, 0.8f, 0.4f}},
    {"max(float3, scalar uniform 0)", "vLight.xyz = max(c[58].xyz, c[63].w * 0.0f);", {kD[0], kD[1], kD[2]}},
    {"float3 + scalar uniform", "vLight.xyz = c[58].xyz + c[63].w * 0.1f;", {kD[0] + 0.1f, kD[1] + 0.1f, kD[2] + 0.1f}},
    {"pow(float3, scalar)", "vLight.xyz = pow(c[58].xyz, 2.0f);", {kD[0] * kD[0], kD[1] * kD[1], kD[2] * kD[2]}},
    {"unfixed: step(scalar, float3)", "vLight.xyz = step(c[63].w * 0.3f, c[58].xyz);", {1.0f, 1.0f, 0.0f}},
    {"unfixed: pow(scalar, float3)", "vLight.xyz = pow(c[63].w * 0.5f, c[58].xyz);", {powf(0.5f, kD[0]), powf(0.5f, kD[1]), powf(0.5f, kD[2])}},
    {"unfixed: smoothstep(scalar, scalar, float3)", "vLight.xyz = smoothstep(c[63].w * 0.0f, c[63].w, c[58].xyz);",
     {kD[0] * kD[0] * (3 - 2 * kD[0]), kD[1] * kD[1] * (3 - 2 * kD[1]), kD[2] * kD[2] * (3 - 2 * kD[2])}},
    {"unfixed: lerp(scalar, scalar, float3)", "vLight.xyz = lerp(c[63].w * 0.0f, c[63].w, c[58].xyz);", {kD[0], kD[1], kD[2]}},
    {"unfixed: clamp(scalar, float3, float3)", "vLight.xyz = clamp(c[63].w * 0.5f, float3(0.0f, 0.0f, 0.0f), c[58].xyz);", {0.5f, 0.4f, 0.2f}},
    {"unfixed: fmod(scalar, float3)", "vLight.xyz = fmod(c[63].w * 0.9f, c[58].xyz * 0.5f + 0.15f);", {0.35f, 0.2f, 0.15f}},
    {"prelude overload: min(scalar literal, float3 literal)", "vLight.xyz = min(1.0f, float3(0.3f, 0.6f, 0.9f));", {0.3f, 0.6f, 0.9f}, true},
    {"prelude overload: max(scalar uniform 0, c58.xyz)", "vLight.xyz = max(c[63].w * 0.0f, c[58].xyz);", {kD[0], kD[1], kD[2]}, true},
    {"prelude overload: translated lighting then min",
     "float4 dl = (max(0.0f, dot(c[64], n))) * c[66] + c[65]; vLight.xyz = (dl * c[58] + c[59]) * c[63];"
     " vLight.xyz = min(c[63].w, vLight.xyz);",
     {Clamp01((kAmb[0] * kD[0] + kE[0]) * kG[0]), Clamp01((kAmb[1] * kD[1] + kE[1]) * kG[1]),
      Clamp01((kAmb[2] * kD[2] + kE[2]) * kG[2])},
     true},
    {"prelude overload: step(scalar, float3)", "vLight.xyz = step(c[63].w * 0.3f, c[58].xyz);", {1.0f, 1.0f, 0.0f}, true},
    {"prelude overload: pow(scalar, float3)", "vLight.xyz = pow(c[63].w * 0.5f, c[58].xyz);", {powf(0.5f, kD[0]), powf(0.5f, kD[1]), powf(0.5f, kD[2])}, true},
    {"prelude overload: smoothstep(s, s, float3)", "vLight.xyz = smoothstep(c[63].w * 0.0f, c[63].w, c[58].xyz);",
     {kD[0] * kD[0] * (3 - 2 * kD[0]), kD[1] * kD[1] * (3 - 2 * kD[1]), kD[2] * kD[2] * (3 - 2 * kD[2])}, true},
    {"prelude overload: lerp(s, s, float3)", "vLight.xyz = lerp(c[63].w * 0.0f, c[63].w, c[58].xyz);", {kD[0], kD[1], kD[2]}, true},
    {"prelude overload: clamp(s, float3, float3)", "vLight.xyz = clamp(c[63].w * 0.5f, float3(0.0f, 0.0f, 0.0f), c[58].xyz);", {0.5f, 0.4f, 0.2f}, true},
    {"prelude overload: fmod(scalar, float3)", "vLight.xyz = fmod(c[63].w * 0.9f, c[58].xyz * 0.5f + 0.15f);", {0.35f, 0.2f, 0.15f}, true},
};
constexpr int kCount = (int)(sizeof(kVariants) / sizeof(kVariants[0]));
constexpr int kCols = 6, kRows = 6;
static_assert(kCount <= kCols * kRows, "grid too small");

struct Vtx
{
    float p[3];
};

void PrintParam(const char* prog, const SceGxmProgram* p, const char* name)
{
    const SceGxmProgramParameter* q = sceGxmProgramFindParameterByName(p, name);
    if (!q)
    {
        FUELGX_LOG("UNIPROBE INFO %s: parameter %s not found\n", prog, name);
        return;
    }
    FUELGX_LOG("UNIPROBE INFO %s: %s components %u array %u category %d container %u resource %u\n", prog, name,
               (unsigned)sceGxmProgramParameterGetComponentCount(q), (unsigned)sceGxmProgramParameterGetArraySize(q),
               (int)sceGxmProgramParameterGetCategory(q), (unsigned)sceGxmProgramParameterGetContainerIndex(q),
               (unsigned)sceGxmProgramParameterGetResourceIndex(q));
}

void SetVec(uint8_t* block, uint32_t byteOffset, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    memcpy(block + byteOffset, v, 16);
}
} // namespace

extern "C" int fuelgx_uniform_probe_run(unsigned holdFrames)
{
    FUELGX_LOG("UNIPROBE begin\n");
    FuelgxDevice dev;
    SceGxmShaderPatcher* patcher = nullptr;
    if (fuelgx_device_init(&dev, 1) < 0)
        return -1;
    if (fuelgx_patcher_create(&patcher) < 0)
        return -2;
    if (fuelgx_cg_init() < 0)
        return -3;

    static const char* kFs = "float4 main(float4 vLight : TEXCOORD0)\n{\n  return float4(vLight.xyz, 1.0f);\n}\n";
    const SceGxmProgram* fs = CompileOrLoad("uniprobe_fs.cg", kFs, SCE_SHACCCG_PROFILE_FP);
    if (!fs)
        return -4;
    const MeshAttribute attrs[1] = {{"aPosition", 0, SCE_GXM_ATTRIBUTE_FORMAT_F32, 3}};
    const SceGxmBlendInfo blend = MakeBlendInfo(kMaskAll);
    MeshProgram prog[kCount * 2]; // [i] = the variant, [kCount + i] = its reference: the expected colour as a literal
    static char src[kCount * 2][1400];
    for (int i = 0; i < kCount * 2; ++i)
    {
        const Variant& v = kVariants[i % kCount];
        char body[200];
        if (i >= kCount)
            snprintf(body, sizeof(body), "vLight.xyz = float3(%.5f, %.5f, %.5f);", Clamp01(v.want[0]), Clamp01(v.want[1]), Clamp01(v.want[2]));
        snprintf(src[i], sizeof(src[i]),
                 "float dot(float4 a, float3 b) { return dot(a.xyz, b.xyz); }\n" // the translator's prelude overload
                 "%s"
                 "uniform float4 c[253];\n"
                 "void main(float3 aPosition, float4 out vPosition : POSITION, float4 out vLight : TEXCOORD0)\n"
                 "{\n"
                 "  float3 n = float3(0.0f, 0.0f, 1.0f);\n"
                 "  vPosition = float4(aPosition.xy, 0.5f, 1.0f);\n"
                 "  vLight = float4(0.0f, 0.0f, 0.0f, 1.0f);\n"
                 "  %s\n"
                 "}\n",
                 v.overload ? kScalarFirstPrelude : "", i >= kCount ? body : v.body);
        char key[40];
        snprintf(key, sizeof(key), "uniprobe_vs_%02d.cg", i);
        const SceGxmProgram* vs = CompileOrLoad(key, src[i], SCE_SHACCCG_PROFILE_VP);
        if (!vs)
        {
            FUELGX_LOG("UNIPROBE FAIL: variant %d (%s) did not compile\n", i, v.label);
            return -4;
        }
        if (i == 0)
        {
            FUELGX_LOG("UNIPROBE INFO default uniform buffer bytes: vs %u\n", (unsigned)sceGxmProgramGetDefaultUniformBufferSize(vs));
            PrintParam("vs", vs, "c");
        }
        if (!CreateMeshProgram(patcher, vs, fs, attrs, 1, sizeof(Vtx), &blend, prog[i]))
            return -5;
    }
    ClearPipeline clear;
    if (!BuildClearPipeline(patcher, clear))
        return -6;

    // Geometry: one quad per variant, positions in clip space (the vertex programs do not use the matrices).
    // Cell = two quads side by side: the variant on the left, its reference (the expected colour as a literal, same fragment
    // path) on the right, so the check compares two pixels of the same capture instead of relying on absolute colours.
    constexpr float kHalfW = 30.0f, kHalfH = 36.0f, kGap = 32.0f; // pixels; quad centres at cx -+ kGap
    Vtx verts[kCount * 8];
    uint16_t idx[kCount * 12];
    for (int i = 0; i < kCount; ++i)
    {
        const float cx = 960.0f / kCols * (0.5f + (i % kCols)), cy = 544.0f / kRows * (0.5f + (i / kCols));
        for (int side = 0; side < 2; ++side)
        {
            const float qx = cx + (side ? kGap : -kGap);
            const float xs[4] = {qx - kHalfW, qx + kHalfW, qx + kHalfW, qx - kHalfW};
            const float ys[4] = {cy - kHalfH, cy - kHalfH, cy + kHalfH, cy + kHalfH}; // TL TR BR BL
            const int q0 = (i * 2 + side) * 4;
            for (int k = 0; k < 4; ++k)
            {
                verts[q0 + k].p[0] = xs[k] / 480.0f - 1.0f;
                verts[q0 + k].p[1] = 1.0f - ys[k] / 272.0f;
                verts[q0 + k].p[2] = 0.0f;
            }
            const uint16_t q[6] = {0, 1, 2, 0, 2, 3};
            for (int k = 0; k < 6; ++k)
                idx[(i * 2 + side) * 6 + k] = (uint16_t)(q0 + q[k]);
        }
        FUELGX_LOG("UNIPROBE PROBE %d %d %d %d %d %d %d %s\n", (int)lroundf(cx - kGap), (int)lroundf(cy), (int)lroundf(cx + kGap), (int)lroundf(cy),
                   (int)lroundf(Clamp01(kVariants[i].want[0]) * 255.0f), (int)lroundf(Clamp01(kVariants[i].want[1]) * 255.0f),
                   (int)lroundf(Clamp01(kVariants[i].want[2]) * 255.0f), kVariants[i].label);
    }
    GpuBlock vmem, imem, cmem;
    if (!GpuBlockAlloc(vmem, FUELGX_MEM_LPDDR, sizeof(verts), 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(imem, FUELGX_MEM_LPDDR, sizeof(idx), 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(cmem, FUELGX_MEM_LPDDR, 4096, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return -7;
    memcpy(vmem.base, verts, sizeof(verts));
    memcpy(imem.base, idx, sizeof(idx));
    memcpy(cmem.base, (const float[8]){-1, -1, 1, -1, -1, 1, 1, 1}, 32);
    uint16_t* ci = (uint16_t*)((uint8_t*)cmem.base + 256);
    for (uint16_t i = 0; i < 4; ++i)
        ci[i] = i;

    static uint8_t mat[0xA0] __attribute__((aligned(16)));
    memset(mat, 0, sizeof(mat));
    const float one = 1.0f;
    memcpy(mat + 0x0C, kD, 12); // diffuse (see the draw3d self-test: SetMaterial reads colours at +0x0C / +0x1C)
    memcpy(mat + 0x18, &one, 4);
    memcpy(mat + 0x1C, kE, 12);

    GxmRenderer rendererObject;
    Renderer& R = rendererObject;
    int drawErr = 0;
    SceGxmContext* ctx = dev.ctx;
    for (unsigned frame = 0; frame < holdFrames + 25; ++frame)
    {
        if (fuelgx_device_begin_scene(&dev) < 0)
        {
            drawErr++;
            break;
        }
        sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, FUELGX_SCREEN_W - 1, FUELGX_SCREEN_H - 1);
        {
            ApplyClearState(ctx, true, true, 0);
            sceGxmSetVertexProgram(ctx, clear.vp);
            sceGxmSetFragmentProgram(ctx, clear.fpColor);
            void* ub = nullptr;
            const float depth = ClipZForDepth(1.0f), color[4] = {0.2f, 0.2f, 0.2f, 1.0f};
            int r = sceGxmReserveVertexDefaultUniformBuffer(ctx, &ub);
            if (r >= 0) r = sceGxmSetUniformDataF(ub, clear.pDepth, 0, 1, &depth);
            if (r >= 0) r = sceGxmReserveFragmentDefaultUniformBuffer(ctx, &ub);
            if (r >= 0) r = sceGxmSetUniformDataF(ub, clear.pColor, 0, 4, color);
            sceGxmSetVertexStream(ctx, 0, cmem.base);
            if (r >= 0) r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ci, 4);
            if (r < 0) drawErr++;
        }
        R.SetMaterial(reinterpret_cast<const EngineMaterial*>(mat));
        uint8_t* light = (uint8_t*)R.AcquireStateBlock(14);
        memset(light + 0x10, 0, 7 * 16);
        SetVec(light, 0x10, kG[0], kG[1], kG[2], kG[3]);   // c63
        SetVec(light, 0x20, 0, 0, 0, 0);                   // c64 direction: N.L = 0
        SetVec(light, 0x30, kAmb[0], kAmb[1], kAmb[2], 1); // c65 ambient
        SetVec(light, 0x40, kLc[0], kLc[1], kLc[2], 1);    // c66 colour
        for (int i = 0; i < kCount * 2; ++i) // quad order: variant 0, reference 0, variant 1, ...
            if (!DrawMeshIndexed(ctx, prog[(i & 1) ? kCount + i / 2 : i / 2], vmem.base, (const uint8_t*)imem.base + i * 6 * 2, 6, SCE_GXM_PRIMITIVE_TRIANGLES,
                                 flag::kDefault & ~flag::kCullCCW))
                drawErr++;
        fuelgx_device_end_scene(&dev);
        fuelgx_device_swap(&dev);
        if (frame == 24)
            FUELGX_LOG("UNIPROBE SHOW\n");
    }
    FUELGX_LOG("UNIPROBE drawn, %d error(s)\n", drawErr);
    sceGxmFinish(ctx);
    sceGxmDisplayQueueFinish();
    GpuBlockFree(cmem);
    GpuBlockFree(imem);
    GpuBlockFree(vmem);
    DestroyClearPipeline(patcher, clear);
    for (int i = 0; i < kCount * 2; ++i)
        DestroyMeshProgram(patcher, prog[i]);
    fuelgx_patcher_destroy(patcher);
    fuelgx_cg_release();
    fuelgx_device_term(&dev);
    return drawErr ? -10 : 0;
}

#endif // FUELGX_SELFTEST
