// FUELGX_SELFTEST: self-test of the 3D mesh draw path (gxm_draw3d.cpp). TEST programs only, written for this test.
//
// The vertex test program reads the same registers as the translated game vertex shaders do (docs/STATE_MAPPING.md
// section 1, SHADERS.md): a global `uniform float4 c[253]`, world / view / projection at c29, c20, c25 read through the
// game's PC-path GetMatrix() (the registers hold the transposed D3D matrices), material at c56.., light block at
// c63.. (dir c64, ambient c65, colour c66). The fragment test programs read the alpha-test vec4 ("gAlphaTest") and, for
// one of them, the fragment-side material array ("Mtl", kFragmentFields 0x224). All matrices, the light and the
// material are set through the Renderer interface (SetProjectionMatrix, SetViewMatrix, SetObjectMatrix, SetMaterial,
// AcquireStateBlock); the scene is src/draw3d_scene.h, the same numbers as the host test.
#ifdef FUELGX_SELFTEST

#include <psp2/kernel/processmgr.h>

#include <math.h>
#include <stdio.h>
#include <string.h>

#include "draw3d_scene.h"
#include "fuelgx/gxm_draw3d_selftest.h"
#include "gxm_internal.h"

using namespace fuelgx;
using namespace fuelgx::gxm;
namespace sc = fuelgx::d3dscene;

namespace
{

// ---- TEST programs ------------------------------------------------------------------------------------------
const char* kTestVs =
    "uniform float4 c[253];\n"
    "float4x4 GetMatrix(int cst)\n"
    "{\n"
    "  return float4x4(c[cst].x, c[cst+1].x, c[cst+2].x, c[cst+3].x,\n"
    "                  c[cst].y, c[cst+1].y, c[cst+2].y, c[cst+3].y,\n"
    "                  c[cst].z, c[cst+1].z, c[cst+2].z, c[cst+3].z,\n"
    "                  c[cst].w, c[cst+1].w, c[cst+2].w, c[cst+3].w);\n"
    "}\n"
    "void main(float3 aPosition, float3 aNormal, float4 out vPosition : POSITION, float4 out vLight : TEXCOORD0)\n"
    "{\n"
    "  float4 lPos = float4(aPosition, 1.0f);\n"
    "  float4 cPos = mul(lPos, GetMatrix(29));\n"        // object matrix, camera relative (C_WORLD_CONTEXT)
    "  float4 vPos = mul(cPos, GetMatrix(20));\n"        // C_VIEW_CONTEXT
    "  vPosition = mul(vPos, GetMatrix(25));\n"          // C_PROJ_CONTEXT
    "  float3 n = normalize(mul(float4(aNormal, 0.0f), GetMatrix(29)).xyz);\n"
    "  float4 dl = max(0.0f, dot(c[64].xyz, n)) * c[66] + c[65];\n" // DLIGHT_DIR, DLIGHT_COLOR, DLIGHT_AMBIENT
    "  vLight.xyz = (dl.xyz * c[58].xyz + c[59].xyz) * c[63].xyz;\n" // MTL_DIFFUSE, MTL_EMISSIVE, GOURAUD_DFLT
    "  vLight.w = c[59].w * c[63].w;\n"                  // MTL_OPACITY
    "}\n";

const char* kTestFsLit =
    "float4 main(float4 vLight : TEXCOORD0, uniform float4 gAlphaTest)\n"
    "{\n"
    "  float a = floor(vLight.w * 255.0f + 0.5f);\n"
    "  if (gAlphaTest.z != 0.0f && !(a > gAlphaTest.x)) discard;\n"
    "  return float4(vLight.xyz, vLight.w);\n"
    "}\n";

const char* kTestFsMtl =
    "float4 main(float4 vLight : TEXCOORD0, uniform float4 Mtl[5], uniform float4 gAlphaTest)\n"
    "{\n"
    "  float a = floor(vLight.w * 255.0f + 0.5f);\n"
    "  if (gAlphaTest.z != 0.0f && !(a > gAlphaTest.x)) discard;\n"
    "  return float4(Mtl[0].xyz, 1.0f);\n"
    "}\n";

// Fragment program that returns Omni[index].xyz, with the array the way kFragmentFields names it (0x240, 3 lights x 4 vec4).
const char* OmniFs(int index, char* buf, size_t size)
{
    snprintf(buf, size,
             "float4 main(float4 vLight : TEXCOORD0, uniform float4 Omni[12], uniform float4 gAlphaTest)\n"
             "{\n"
             "  float a = floor(vLight.w * 255.0f + 0.5f);\n"
             "  if (gAlphaTest.z != 0.0f && !(a > gAlphaTest.x)) discard;\n"
             "  return float4(Omni[%d].xyz, 1.0f);\n"
             "}\n",
             index);
    return buf;
}

struct Vtx
{
    float p[3];
    float n[3];
};

struct MeshData
{
    uint32_t firstVertex, firstIndex, indexCount;
};

void PrintParam(const char* prog, const SceGxmProgram* p, const char* name)
{
    const SceGxmProgramParameter* q = sceGxmProgramFindParameterByName(p, name);
    if (!q)
    {
        FUELGX_LOG("SELFTEST3D INFO %s: parameter %s not found\n", prog, name);
        return;
    }
    FUELGX_LOG("SELFTEST3D INFO %s: %s components %u array %u category %d container %u resource %u\n", prog, name,
               (unsigned)sceGxmProgramParameterGetComponentCount(q), (unsigned)sceGxmProgramParameterGetArraySize(q),
               (int)sceGxmProgramParameterGetCategory(q), (unsigned)sceGxmProgramParameterGetContainerIndex(q),
               (unsigned)sceGxmProgramParameterGetResourceIndex(q));
}

const char* ExpectName(sc::Expect e)
{
    static const char* n[] = {"clear", "red", "green", "blue", "yellow", "magenta", "cyan", "lita", "litc", "dark", "black"};
    return n[e];
}

void SetBlockVec(uint8_t* block, uint32_t byteOffset, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    memcpy(block + byteOffset, v, 16);
}

} // namespace

extern "C" int fuelgx_draw3d_selftest_run(unsigned holdFrames)
{
    FUELGX_LOG("SELFTEST3D begin\n");
    FuelgxDevice dev;
    SceGxmShaderPatcher* patcher = nullptr;
    if (fuelgx_device_init(&dev, 1) < 0)
        return -1;
    if (fuelgx_patcher_create(&patcher) < 0)
        return -2;
    if (fuelgx_cg_init() < 0)
        return -3;

    // ---- programs -------------------------------------------------------------------------------------------
    const SceGxmProgram* vs = CompileOrLoad("draw3d_test_vs.cg", kTestVs, SCE_SHACCCG_PROFILE_VP);
    const SceGxmProgram* fsLit = CompileOrLoad("draw3d_test_fs_lit.cg", kTestFsLit, SCE_SHACCCG_PROFILE_FP);
    const SceGxmProgram* fsMtl = CompileOrLoad("draw3d_test_fs_mtl.cg", kTestFsMtl, SCE_SHACCCG_PROFILE_FP);
    char omniSrc[3][320];
    const SceGxmProgram* fsOmni[3];
    const int omniIndex[3] = {3, 7, 11};
    for (int i = 0; i < 3; ++i)
    {
        char name[40];
        snprintf(name, sizeof(name), "draw3d_test_fs_omni%d.cg", omniIndex[i]);
        fsOmni[i] = CompileOrLoad(name, OmniFs(omniIndex[i], omniSrc[i], sizeof(omniSrc[i])), SCE_SHACCCG_PROFILE_FP);
        if (!fsOmni[i])
            return -4;
    }
    if (!vs || !fsLit || !fsMtl)
        return -4;
    FUELGX_LOG("SELFTEST3D INFO default uniform buffer bytes: vs %u, fs lit %u, fs mtl %u\n",
               (unsigned)sceGxmProgramGetDefaultUniformBufferSize(vs), (unsigned)sceGxmProgramGetDefaultUniformBufferSize(fsLit),
               (unsigned)sceGxmProgramGetDefaultUniformBufferSize(fsMtl));
    PrintParam("vs", vs, "c");
    PrintParam("fs lit", fsLit, "gAlphaTest");
    PrintParam("fs mtl", fsMtl, "Mtl");
    PrintParam("fs mtl", fsMtl, "gAlphaTest");

    const MeshAttribute attrs[2] = {{"aPosition", offsetof(Vtx, p), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3},
                                    {"aNormal", offsetof(Vtx, n), SCE_GXM_ATTRIBUTE_FORMAT_F32, 3}};
    const SceGxmBlendInfo blend = MakeBlendInfo(kMaskAll);
    MeshProgram progLit, progMtl, progOmni[3];
    if (!CreateMeshProgram(patcher, vs, fsLit, attrs, 2, sizeof(Vtx), &blend, progLit) ||
        !CreateMeshProgram(patcher, vs, fsMtl, attrs, 2, sizeof(Vtx), &blend, progMtl))
        return -5;
    for (int i = 0; i < 3; ++i)
        if (!CreateMeshProgram(patcher, vs, fsOmni[i], attrs, 2, sizeof(Vtx), &blend, progOmni[i]))
            return -5;
    PrintParam("fs omni3", fsOmni[0], "Omni");
    ClearPipeline clear;
    if (!BuildClearPipeline(patcher, clear))
        return -6;
    FUELGX_LOG("SELFTEST3D programs ok\n");

    // ---- meshes, in private GPU memory (the buffer virtuals are another module) ---------------------------
    Vtx verts[32];
    uint16_t idx[64];
    MeshData mesh[sc::kMeshCount];
    uint32_t nv = 0, ni = 0;
    auto addMesh = [&](sc::Mesh m, const float (*p)[2], int pn, const float n[3], const uint16_t* ix, int in) {
        mesh[m].firstVertex = 0; // indices are absolute in one shared vertex block
        mesh[m].firstIndex = ni;
        mesh[m].indexCount = (uint32_t)in;
        for (int i = 0; i < pn; ++i)
        {
            verts[nv + i].p[0] = p[i][0]; verts[nv + i].p[1] = p[i][1]; verts[nv + i].p[2] = 0.0f;
            memcpy(verts[nv + i].n, n, 12);
        }
        for (int i = 0; i < in; ++i) idx[ni + i] = (uint16_t)(nv + ix[i]);
        nv += (uint32_t)pn;
        ni += (uint32_t)in;
    };
    const float quadP[4][2] = {{-0.5f, 0.5f}, {0.5f, 0.5f}, {0.5f, -0.5f}, {-0.5f, -0.5f}}; // TL TR BR BL: clockwise
    const uint16_t quadI[6] = {0, 1, 2, 0, 2, 3};
    const float triCwP[3][2] = {{-0.5f, -0.5f}, {-0.5f, 0.5f}, {0.5f, -0.5f}};
    const float triCcwP[3][2] = {{-0.5f, -0.5f}, {0.5f, -0.5f}, {-0.5f, 0.5f}};
    const uint16_t triI[3] = {0, 1, 2};
    const float nNz[3] = {0, 0, -1}, nPz[3] = {0, 0, 1}, nPx[3] = {1, 0, 0}, nNx[3] = {-1, 0, 0};
    addMesh(sc::kQuadNz, quadP, 4, nNz, quadI, 6);
    addMesh(sc::kQuadPz, quadP, 4, nPz, quadI, 6);
    addMesh(sc::kQuadPx, quadP, 4, nPx, quadI, 6);
    addMesh(sc::kQuadNx, quadP, 4, nNx, quadI, 6);
    addMesh(sc::kTriCW, triCwP, 3, nNz, triI, 3);
    addMesh(sc::kTriCCW, triCcwP, 3, nNz, triI, 3);
    GpuBlock vmem, imem, cmem;
    if (!GpuBlockAlloc(vmem, FUELGX_MEM_LPDDR, sizeof(Vtx) * 32, 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(imem, FUELGX_MEM_LPDDR, 4096, 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(cmem, FUELGX_MEM_LPDDR, 4096, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return -7;
    memcpy(vmem.base, verts, sizeof(verts));
    memcpy(imem.base, idx, sizeof(idx));
    float* cv = (float*)cmem.base; // clear quad: 4 vertices (strip) then indices after 8 floats
    const float full[8] = {-1, -1, 1, -1, -1, 1, 1, 1};
    memcpy(cv, full, sizeof(full));
    uint16_t* ci = (uint16_t*)((uint8_t*)cmem.base + 256);
    for (uint16_t i = 0; i < 4; ++i) ci[i] = i;

    // ---- scene ----------------------------------------------------------------------------------------------
    static sc::Scene scene;
    sc::BuildScene(scene);
    FUELGX_LOG("SELFTEST3D scene: %d items, %d probes, %d materials\n", scene.itemCount, scene.probeCount, scene.materialCount);
    for (int i = 0; i < scene.probeCount; ++i)
    {
        const sc::Probe& p = scene.probes[i];
        float x = p.at[0], y = p.at[1];
        if (p.item >= 0)
        {
            const sc::Screen s = sc::ScreenOf(p.at, scene.items[p.item].K);
            x = s.x;
            y = s.y;
        }
        FUELGX_LOG("SELFTEST3D PROBE %d %d %s %s\n", (int)lroundf(x), (int)lroundf(y), ExpectName(p.expect), p.label);
    }

    // Materials: raw engine records (SetMaterial reads colours at +0x0C / +0x1C, opacity +0x18, flags +0x48).
    static uint8_t matRec[sc::kMaxMaterials][0xA0] __attribute__((aligned(16)));
    memset(matRec, 0, sizeof(matRec));
    for (int i = 0; i < scene.materialCount; ++i)
    {
        const sc::MaterialDef& m = scene.materials[i];
        memcpy(matRec[i] + 0x0C, m.diffuse, 12);
        memcpy(matRec[i] + 0x18, &m.opacity, 4);
        memcpy(matRec[i] + 0x1C, m.emissive, 12);
    }

    // The renderer setters work on the shared uniform state; no device is needed for them.
    GxmRenderer rendererObject;
    Renderer& R = rendererObject;
    const sc::M4 camera = sc::CameraWorld();
    const sc::M4 proj = sc::Projection();
    float lightW[3];
    sc::LightDirWorld(scene, lightW);

    // Phases differ only in the clip-space fix-up and the viewport. "shipped" does not call SetClipFixup at all (the
    // library default); viewport 0 = the context's default after sceGxmBeginScene, 1 = explicit x / y as the default
    // is believed to be and z offset / scale 0.5 / 0.5, 2 = explicit with z offset 0 / scale 1.
    struct Phase
    {
        const char* name;
        bool setFixup, flipY, zFix;
        int viewport;
    };
    const Phase phases[5] = {{"shipped", false, false, false, 0},
                             {"zero_to_w", true, false, false, 0},
                             {"yflip", true, true, false, 0},
                             {"vp_half", false, false, false, 1},
                             {"vp01", false, false, false, 2}};

    const StencilState stWrite = {false, 1, 0xFF, 0xFF,
                                  {kStencilAlways, kStencilOpKeep, kStencilOpKeep, kStencilOpReplace},
                                  {kStencilAlways, kStencilOpKeep, kStencilOpKeep, kStencilOpReplace}, 0};
    const StencilState stTest = {false, 1, 0xFF, 0x00,
                                 {kStencilEqual, kStencilOpKeep, kStencilOpKeep, kStencilOpKeep},
                                 {kStencilEqual, kStencilOpKeep, kStencilOpKeep, kStencilOpKeep}, 0};

    const StencilState stTwoSided = {true, 1, 0xFF, 0xFF,
                                     {kStencilAlways, kStencilOpKeep, kStencilOpKeep, kStencilOpReplace},
                                     {kStencilAlways, kStencilOpKeep, kStencilOpKeep, kStencilOpKeep}, 0};

    // Engine light set as SetLights reads it (32-bit pointers, decompiled offsets: count +0x3070, pointers +0x3078,
    // light +0x4C -> holder +0x60 -> data; colour at data +0xFC). Two lights, made up for this test.
    static uint8_t lightSet[0x3100] __attribute__((aligned(16)));
    static uint8_t lightObj[2][0x200] __attribute__((aligned(16)));
    static uint8_t lightHolder[2][0x100] __attribute__((aligned(16)));
    static uint8_t lightData[2][0x200] __attribute__((aligned(16)));
    static uint8_t emptySet[0x3100] __attribute__((aligned(16)));
    {
        const float colors[2][3] = {{0, 1, 1}, {1, 0, 1}};
        for (int i = 0; i < 2; ++i)
        {
            const float pos[3] = {1.0f + i, 2.0f, 3.0f};
            memcpy(lightObj[i] + 0x10, pos, 12);
            const uint32_t holder = (uint32_t)(uintptr_t)lightHolder[i], data = (uint32_t)(uintptr_t)lightData[i];
            memcpy(lightObj[i] + 0x4C, &holder, 4);
            memcpy(lightHolder[i] + 0x60, &data, 4);
            memcpy(lightData[i] + 0xFC, colors[i], 12);
            const uint32_t lp = (uint32_t)(uintptr_t)lightObj[i];
            memcpy(lightSet + 0x3078 + 4 * i, &lp, 4);
        }
        const int32_t two = 2;
        memcpy(lightSet + 0x3070, &two, 4);
    }

    int drawErr = 0;
    SceGxmContext* ctx = dev.ctx;
    for (const Phase& ph : phases)
    {
        if (ph.setFixup)
            SetClipFixup(ph.flipY, ph.zFix);
        else if (&ph != &phases[0])
            SetClipFixup(false, true); // the library default again, set explicitly after an earlier phase changed it
        FUELGX_LOG("SELFTEST3D PHASE %s: SetClipFixup %s, viewport %d\n", ph.name,
                   ph.setFixup ? (ph.zFix ? (ph.flipY ? "(flipY, z)" : "(z)") : (ph.flipY ? "(flipY)" : "none")) : "not called",
                   ph.viewport);
        for (unsigned frame = 0; frame < holdFrames + 25; ++frame)
        {
            if (fuelgx_device_begin_scene(&dev) < 0)
            {
                drawErr++;
                break;
            }
            sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, FUELGX_SCREEN_W - 1, FUELGX_SCREEN_H - 1);
            if (ph.viewport)
                sceGxmSetViewport(ctx, 480.0f, 480.0f, 272.0f, -272.0f, ph.viewport == 1 ? 0.5f : 0.0f,
                                  ph.viewport == 1 ? 0.5f : 1.0f);

            // Clear colour, depth 1 and stencil 0 with one quad (the library's clear pipeline).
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
                sceGxmSetVertexStream(ctx, 0, cv);
                if (r >= 0) r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ci, 4);
                if (r < 0) drawErr++;
            }

            // State through the interface.
            Mat4 mp, mv;
            memcpy(mp.m, proj.m, sizeof(mp.m));
            memcpy(mv.m, camera.m, sizeof(mv.m));
            R.SetProjectionMatrix(mp);
            R.SetViewMatrix(mv); // before SetObjectMatrix: the object's translation is made camera relative from it
            uint8_t* light = (uint8_t*)R.AcquireStateBlock(14);
            memset(light + 0x10, 0, 7 * 16);
            SetBlockVec(light, 0x10, 1, 1, 1, 1);                                                    // c63 gouraud default
            SetBlockVec(light, 0x20, lightW[0], lightW[1], lightW[2], 0);                            // c64 direction
            SetBlockVec(light, 0x30, scene.ambient[0], scene.ambient[1], scene.ambient[2], 1);       // c65 ambient
            SetBlockVec(light, 0x40, scene.lightColor[0], scene.lightColor[1], scene.lightColor[2], 1); // c66 colour

            for (int i = 0; i < scene.itemCount; ++i)
            {
                for (int k = 0; k < scene.depthClearCount; ++k)
                    if (scene.depthClears[k].beforeItem == i)
                    {
                        // Depth-only clear of a rectangle: the clear quad with colour writes off, clip z from ClipZForDepth.
                        const sc::DepthClear& dc = scene.depthClears[k];
                        const float x0 = dc.x0 / 480.0f - 1.0f, x1 = dc.x1 / 480.0f - 1.0f;
                        const float y0 = 1.0f - dc.y0 / 272.0f, y1 = 1.0f - dc.y1 / 272.0f; // y1 is the lower edge
                        float* rv = cv + 16;
                        const float quad[8] = {x0, y1, x1, y1, x0, y0, x1, y0};
                        memcpy(rv, quad, sizeof(quad));
                        ApplyClearState(ctx, true, false, 0);
                        sceGxmSetVertexProgram(ctx, clear.vp);
                        sceGxmSetFragmentProgram(ctx, clear.fpNoColor);
                        void* ub = nullptr;
                        const float z = ClipZForDepth(dc.depth), zero[4] = {0, 0, 0, 0};
                        int r = sceGxmReserveVertexDefaultUniformBuffer(ctx, &ub);
                        if (r >= 0) r = sceGxmSetUniformDataF(ub, clear.pDepth, 0, 1, &z);
                        if (r >= 0) r = sceGxmReserveFragmentDefaultUniformBuffer(ctx, &ub);
                        if (r >= 0) r = sceGxmSetUniformDataF(ub, clear.pColor, 0, 4, zero);
                        sceGxmSetVertexStream(ctx, 0, rv);
                        if (r >= 0) r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, ci, 4);
                        if (r < 0) drawErr++;
                    }
                const sc::Item& it = scene.items[i];
                Mat4 mo;
                const sc::M4 o = sc::Mul(it.K, camera);
                memcpy(mo.m, o.m, sizeof(mo.m));
                R.SetObjectMatrix(mo);
                R.SetMaterial(reinterpret_cast<const EngineMaterial*>(matRec[it.material]));
                if (it.lights == 1)
                    R.SetLights(reinterpret_cast<const EngineObject*>(lightSet));
                else if (it.lights == 2)
                    R.SetLights(reinterpret_cast<const EngineObject*>(emptySet));
                if (it.stencil == 1)
                    SetStencilState(stWrite);
                else if (it.stencil == 2)
                    SetStencilState(stTest);
                else if (it.stencil == 3)
                    SetStencilState(stTwoSided);
                const MeshData& md = mesh[it.mesh];
                if (!DrawMeshIndexed(ctx, it.fragment == 0 ? progLit : it.fragment == 1 ? progMtl : progOmni[it.fragment - 2], vmem.base, (const uint8_t*)imem.base + md.firstIndex * 2,
                                     md.indexCount, SCE_GXM_PRIMITIVE_TRIANGLES, it.flags))
                    drawErr++;
            }
            fuelgx_device_end_scene(&dev);
            fuelgx_device_swap(&dev);
            if (frame == 24)
                FUELGX_LOG("SELFTEST3D SHOW %s\n", ph.name);
        }
    }
    FUELGX_LOG("SELFTEST3D drawn, %d error(s)\n", drawErr);

    sceGxmFinish(ctx);
    sceGxmDisplayQueueFinish();
    GpuBlockFree(cmem);
    GpuBlockFree(imem);
    GpuBlockFree(vmem);
    DestroyClearPipeline(patcher, clear);
    for (int i = 0; i < 3; ++i)
        DestroyMeshProgram(patcher, progOmni[i]);
    DestroyMeshProgram(patcher, progMtl);
    DestroyMeshProgram(patcher, progLit);
    fuelgx_patcher_destroy(patcher);
    fuelgx_cg_release();
    fuelgx_device_term(&dev);
    FUELGX_LOG("SELFTEST3D end: %d error(s)\n", drawErr);
    return drawErr ? -10 : 0;
}

#endif // FUELGX_SELFTEST
