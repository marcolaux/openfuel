/*
 * backend_dpc3d: loads real retail 3D geometry + materials/bitmaps from .DPC archives in ux0:data/fuel/DATAS/
 * and renders two auto-framed 3D retail views side-by-side through translated game shaders via
 * EnqueueDrawItem -> RenderAndPresent -> gameshader::DrawQueuedItem.
 *
 *   STEP 1  GxmRenderer init (960x544) + cached game shader build (ux0:data/fuelgx/shadercache/)
 *   STEP 2  Load retail 3D .DPC archive(s) from ux0:data/fuel/DATAS/ (default starter set: P_MOTO.DPC & FONTES.DPC,
 *           with fallback support for VEH.DPC) and upload VBs, IBs, EngineBitmaps, and EngineMaterials to GXM
 *   STEP 3  Auto-frame left & right 3D views, project triangles on CPU to emit exact DPC3D PROBE lines, render
 *           150 queued 3D frames (HOLD start at frame 60 for window screenshot capture), verify 0 GXM draw errors
 */
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/renderer.h"
#include "fuelgx/shader_build.h"

extern "C" {
unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_dpc3d] " __VA_ARGS__)

namespace
{

using namespace fuelgx;
namespace gs = fuelgx::gameshader;

constexpr int kScreenW = 960;
constexpr int kScreenH = 544;
constexpr Vec4f kClearColor = {0.08f, 0.14f, 0.28f, 1.0f}; // Deep navy background

uint32_t g_queueDrawCalls = 0;
uint32_t g_queueDrawErrors = 0;
gs::DrawOutcome g_lastDrawOutcome;

bool DrawQueuedChecked(const QueueDrawInfo& info, void*)
{
    if (info.marker || !info.item)
        return true;
    gs::DrawOutcome out;
    const bool ok = gs::DrawQueuedItem(info, &out);
    ++g_queueDrawCalls;
    g_lastDrawOutcome = out;
    if (!ok || out.status != gs::DrawStatus::Ok)
    {
        if (g_queueDrawErrors < 8u)
        {
            LOG("FAIL DrawQueuedItem: status=%s gxm=0x%08X detail=%s\n",
                gs::StatusName(out.status), static_cast<unsigned>(out.gxmCode), out.detail);
        }
        ++g_queueDrawErrors;
    }
    return ok;
}

Mat4 Ident()
{
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

void SetBlockVec(uint8_t* block, uint32_t off, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    memcpy(block + off, v, sizeof(v));
}

bool VitaFileExists(const char* path)
{
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

// Picks the single 3D DpcMesh with the highest triangle count in `scene` so multi-mesh archives (FONTES.DPC, VEH.DPC)
// focus on their primary detailed 3D asset.
int PickPrimaryMeshIndex(const DpcScene& scene)
{
    int bestIdx = -1;
    uint32_t bestPrims = 0;
    for (size_t mi = 0; mi < scene.meshes.size(); ++mi)
    {
        const DpcMesh& m = scene.meshes[mi];
        if (!m.bodyLoaded || !m.hasBounds || m.vbs.empty() || m.ibs.empty())
            continue;
        uint32_t prims = 0;
        for (size_t gi = 0; gi < m.groups.size(); ++gi)
        {
            if (m.groups[gi].shaderId != 8u && IsValidMeshShaderId(m.groups[gi].shaderId))
                prims += m.groups[gi].primCount;
        }
        if (prims > bestPrims)
        {
            bestPrims = prims;
            bestIdx = static_cast<int>(mi);
        }
    }
    return bestIdx;
}

struct ViewModel
{
    const char* side = "";
    const char* archiveName = "";
    const DpcScene* scene = nullptr;
    const GxmUploadedScene* uploaded = nullptr;
    uint32_t meshIndex = 0;
    Mat4 objMatrix;
    int boxX0 = 0, boxY0 = 0, boxX1 = 0, boxY1 = 0;
    bool usesSkinning = false;
};

Vec3f RotateYawPitch(const Vec3f& p, float yaw, float pitch)
{
    const float cy = cosf(yaw), sy = sinf(yaw);
    const float cp = cosf(pitch), sp = sinf(pitch);
    const float x1 = p.x * cy + p.z * sy;
    const float z1 = -p.x * sy + p.z * cy;
    const float y2 = p.y * cp - z1 * sp;
    const float z2 = p.y * sp + z1 * cp;
    return {x1, y2, z2};
}

// Builds a row-vector D3DMATRIX: p_world = ((p_local * R_yaw_pitch) - rotCenter) * scale + targetWorldPos.
Mat4 BuildAutoFrameMatrix(const DpcMesh& m, float yaw, float pitch, float targetSpanWorld, const Vec3f& targetWorldPos)
{
    const float cy = cosf(yaw), sy = sinf(yaw);
    const float cp = cosf(pitch), sp = sinf(pitch);

    // Row-vector rotation R = R_yaw * R_pitch:
    //   x' =  x*cy           + z*sy
    //   y' =  x*(sy*sp) + y*cp - z*(cy*sp)
    //   z' = -x*(sy*cp) + y*sp + z*(cy*cp)
    // Wait: check RotateYawPitch algebra:
    //   y2 = y*cp - (-x*sy + z*cy)*sp = x*(sy*sp) + y*cp - z*(cy*sp)
    //   z2 = y*sp + (-x*sy + z*cy)*cp = -x*(sy*cp) + y*sp + z*(cy*cp)
    Vec3f rMin = {1e30f, 1e30f, 1e30f};
    Vec3f rMax = {-1e30f, -1e30f, -1e30f};
    for (size_t s = 0; s < m.vbs.size(); ++s)
    {
        const DpcVertexStream& vb = m.vbs[s];
        if (vb.stride < 12u)
            continue;
        for (uint32_t i = 0; i < vb.vertexCount; ++i)
        {
            float xyz[3] = {};
            memcpy(xyz, vb.bytes.data() + static_cast<size_t>(i) * vb.stride, 12);
            const Vec3f rp = RotateYawPitch({xyz[0], xyz[1], xyz[2]}, yaw, pitch);
            if (rp.x < rMin.x) rMin.x = rp.x;
            if (rp.y < rMin.y) rMin.y = rp.y;
            if (rp.z < rMin.z) rMin.z = rp.z;
            if (rp.x > rMax.x) rMax.x = rp.x;
            if (rp.y > rMax.y) rMax.y = rp.y;
            if (rp.z > rMax.z) rMax.z = rp.z;
        }
    }
    const Vec3f rCenter = {
        0.5f * (rMin.x + rMax.x),
        0.5f * (rMin.y + rMax.y),
        0.5f * (rMin.z + rMax.z),
    };
    const float spanX = rMax.x - rMin.x;
    const float spanY = rMax.y - rMin.y;
    const float spanZ = rMax.z - rMin.z;
    float maxSpan = spanX > spanY ? spanX : spanY;
    if (spanZ * 0.5f > maxSpan)
        maxSpan = spanZ * 0.5f;
    if (maxSpan < 1e-4f)
        maxSpan = 1.0f;
    const float sc = targetSpanWorld / maxSpan;

    Mat4 mat = Ident();
    // Row 0 (multiplies p.x)
    mat.m[0] = cy * sc;
    mat.m[1] = (sy * sp) * sc;
    mat.m[2] = (-sy * cp) * sc;
    // Row 1 (multiplies p.y)
    mat.m[4] = 0.0f;
    mat.m[5] = cp * sc;
    mat.m[6] = sp * sc;
    // Row 2 (multiplies p.z)
    mat.m[8]  = sy * sc;
    mat.m[9]  = (-cy * sp) * sc;
    mat.m[10] = (cy * cp) * sc;
    // Row 3 (translation)
    mat.m[12] = -rCenter.x * sc + targetWorldPos.x;
    mat.m[13] = -rCenter.y * sc + targetWorldPos.y;
    mat.m[14] = -rCenter.z * sc + targetWorldPos.z;
    mat.m[15] = 1.0f;
    return mat;
}

bool ProjectPointToScreen(const Vec3f& localPos, const Mat4& obj, const Mat4& view, const Mat4& proj,
                          float* sxOut, float* syOut)
{
    const float wx = localPos.x * obj.m[0] + localPos.y * obj.m[4] + localPos.z * obj.m[8] + obj.m[12];
    const float wy = localPos.x * obj.m[1] + localPos.y * obj.m[5] + localPos.z * obj.m[9] + obj.m[13];
    const float wz = localPos.x * obj.m[2] + localPos.y * obj.m[6] + localPos.z * obj.m[10] + obj.m[14];
    // View is identity rotation with camera world position at view.m[12..14].
    const float vx = wx - view.m[12];
    const float vy = wy - view.m[13];
    const float vz = wz - view.m[14];
    if (vz <= 0.2f)
        return false;
    const float ndcX = (vx * proj.m[0]) / vz;
    const float ndcY = (vy * proj.m[5]) / vz;
    *sxOut = (ndcX * 0.5f + 0.5f) * static_cast<float>(kScreenW);
    *syOut = (0.5f - ndcY * 0.5f) * static_cast<float>(kScreenH);
    return true;
}

// Projects all drawn triangles of `vm` onto a 960x544 CPU mask and emits deterministic interior/exterior probes.
bool EmitViewProbes(ViewModel* vm, const Mat4& view, const Mat4& proj, int halfX0, int halfX1)
{
    const DpcMesh& m = vm->scene->meshes[vm->meshIndex];
    std::vector<uint8_t> cov(static_cast<size_t>(kScreenW * kScreenH), 0u);
    int minX = kScreenW, minY = kScreenH, maxX = -1, maxY = -1;

    for (size_t gi = 0; gi < m.groups.size(); ++gi)
    {
        const DpcDrawGroup& g = m.groups[gi];
        if (g.shaderId == 8u || !IsValidMeshShaderId(g.shaderId) || g.primType != PrimitiveTriangleList)
            continue;
        if (g.vbIndex >= m.vbs.size() || g.ibIndex >= m.ibs.size())
            continue;
        const DpcVertexStream& vb = m.vbs[g.vbIndex];
        const DpcIndexStream& ib = m.ibs[g.ibIndex];
        const uint32_t triCount = g.primCount;
        if (g.startIndex + triCount * 3u > ib.indices.size())
            continue;

        for (uint32_t t = 0; t < triCount; ++t)
        {
            float sx[3] = {}, sy[3] = {};
            bool ok = true;
            for (int k = 0; k < 3; ++k)
            {
                const int32_t vi = g.baseVertexIndex + static_cast<int32_t>(ib.indices[g.startIndex + t * 3u + k]);
                if (vi < 0 || static_cast<uint32_t>(vi) >= vb.vertexCount)
                {
                    ok = false;
                    break;
                }
                float xyz[3] = {};
                memcpy(xyz, vb.bytes.data() + static_cast<size_t>(vi) * vb.stride, 12);
                if (!ProjectPointToScreen({xyz[0], xyz[1], xyz[2]}, vm->objMatrix, view, proj, &sx[k], &sy[k]))
                {
                    ok = false;
                    break;
                }
            }
            if (!ok)
                continue;

            int x0 = static_cast<int>(floorf(fminf(sx[0], fminf(sx[1], sx[2]))));
            int x1 = static_cast<int>(ceilf(fmaxf(sx[0], fmaxf(sx[1], sx[2]))));
            int y0 = static_cast<int>(floorf(fminf(sy[0], fminf(sy[1], sy[2]))));
            int y1 = static_cast<int>(ceilf(fmaxf(sy[0], fmaxf(sy[1], sy[2]))));
            if (x0 < 0) x0 = 0;
            if (y0 < 0) y0 = 0;
            if (x1 >= kScreenW) x1 = kScreenW - 1;
            if (y1 >= kScreenH) y1 = kScreenH - 1;

            const float den = (sy[1] - sy[2]) * (sx[0] - sx[2]) + (sx[2] - sx[1]) * (sy[0] - sy[2]);
            if (fabsf(den) < 1e-4f)
                continue;
            const float invDen = 1.0f / den;

            for (int py = y0; py <= y1; ++py)
            {
                const float yc = static_cast<float>(py) + 0.5f;
                for (int px = x0; px <= x1; ++px)
                {
                    const float xc = static_cast<float>(px) + 0.5f;
                    const float w0 = ((sy[1] - sy[2]) * (xc - sx[2]) + (sx[2] - sx[1]) * (yc - sy[2])) * invDen;
                    const float w1 = ((sy[2] - sy[0]) * (xc - sx[2]) + (sx[0] - sx[2]) * (yc - sy[2])) * invDen;
                    const float w2 = 1.0f - w0 - w1;
                    if (w0 >= 0.0f && w1 >= 0.0f && w2 >= 0.0f)
                    {
                        cov[static_cast<size_t>(py * kScreenW + px)] = 1u;
                        if (px < minX) minX = px;
                        if (px > maxX) maxX = px;
                        if (py < minY) minY = py;
                        if (py > maxY) maxY = py;
                    }
                }
            }
        }
    }

    uint32_t totalCovered = 0;
    for (size_t i = 0; i < cov.size(); ++i)
        totalCovered += cov[i];
    if (totalCovered < 1200u || maxX <= minX || maxY <= minY)
    {
        LOG("FAIL %s view projection too small (covered=%u)\n", vm->side, totalCovered);
        return false;
    }

    vm->boxX0 = minX < halfX0 ? halfX0 : minX;
    vm->boxX1 = maxX > halfX1 ? halfX1 : maxX;
    vm->boxY0 = minY < 16 ? 16 : minY;
    vm->boxY1 = maxY > (kScreenH - 16) ? (kScreenH - 16) : maxY;
    LOG("DPC3D VIEW %s %d %d %d %d %s (covered_px=%u)\n",
        vm->side, vm->boxX0, vm->boxY0, vm->boxX1, vm->boxY1, vm->archiveName, totalCovered);

    auto isSolidPatch = [&](int cx, int cy, int rad) -> bool {
        if (cx - rad < halfX0 || cx + rad > halfX1 || cy - rad < 12 || cy + rad >= kScreenH - 12)
            return false;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx)
                if (!cov[static_cast<size_t>((cy + dy) * kScreenW + (cx + dx))])
                    return false;
        return true;
    };

    auto isEmptyPatch = [&](int cx, int cy, int rad) -> bool {
        if (cx - rad < 4 || cx + rad >= kScreenW - 4 || cy - rad < 4 || cy + rad >= kScreenH - 4)
            return false;
        for (int dy = -rad; dy <= rad; ++dy)
            for (int dx = -rad; dx <= rad; ++dx)
                if (cov[static_cast<size_t>((cy + dy) * kScreenW + (cx + dx))])
                    return false;
        return true;
    };

    // Pick 4 well-separated interior solid probes across the model (center-upper, center-lower, left-mid, right-mid).
    const int midX = (vm->boxX0 + vm->boxX1) / 2;
    const int midY = (vm->boxY0 + vm->boxY1) / 2;
    const int targets[4][2] = {
        {midX, (vm->boxY0 * 2 + midY) / 3},
        {midX, (vm->boxY1 * 2 + midY) / 3},
        {(vm->boxX0 * 2 + midX) / 3, midY},
        {(vm->boxX1 * 2 + midX) / 3, midY},
    };
    const char* qNames[4] = {"upper_interior", "lower_interior", "left_interior", "right_interior"};

    int emittedInterior = 0;
    for (int q = 0; q < 4; ++q)
    {
        int bestX = -1, bestY = -1, bestDist2 = 1 << 30;
        for (int rad = 5; rad >= 3 && bestX < 0; --rad)
        {
            for (int py = vm->boxY0 + rad; py <= vm->boxY1 - rad; py += 2)
            {
                for (int px = vm->boxX0 + rad; px <= vm->boxX1 - rad; px += 2)
                {
                    if (!isSolidPatch(px, py, rad))
                        continue;
                    const int dx = px - targets[q][0];
                    const int dy = py - targets[q][1];
                    const int d2 = dx * dx + dy * dy;
                    if (d2 < bestDist2)
                    {
                        bestDist2 = d2;
                        bestX = px;
                        bestY = py;
                    }
                }
            }
        }
        if (bestX >= 0)
        {
            LOG("DPC3D PROBE %d %d nonclear %s_%s (%s)\n", bestX, bestY, vm->side, qNames[q], vm->archiveName);
            ++emittedInterior;
        }
    }
    if (emittedInterior < 3)
    {
        LOG("FAIL %s view found only %d solid interior probes\n", vm->side, emittedInterior);
        return false;
    }

    // Emit exterior clear probes just outside the model's projected silhouette within its half.
    const int extCandidates[4][2] = {
        {midX, vm->boxY0 - 22 >= 16 ? vm->boxY0 - 22 : 16},
        {midX, vm->boxY1 + 22 <= kScreenH - 16 ? vm->boxY1 + 22 : kScreenH - 16},
        {vm->boxX0 - 22 >= halfX0 + 12 ? vm->boxX0 - 22 : halfX0 + 12, midY},
        {vm->boxX1 + 22 <= halfX1 - 12 ? vm->boxX1 + 22 : halfX1 - 12, midY},
    };
    const char* extNames[4] = {"above_outside", "below_outside", "left_outside", "right_outside"};
    for (int e = 0; e < 4; ++e)
    {
        const int ex = extCandidates[e][0];
        const int ey = extCandidates[e][1];
        if (isEmptyPatch(ex, ey, 6))
            LOG("DPC3D PROBE %d %d clear %s_%s\n", ex, ey, vm->side, extNames[e]);
    }
    return true;
}

} // namespace

int main(void)
{
    LOG("start. Retail DPC 3D mesh + material + bitmap test (Vita3K).\n");

    Renderer* R = CreateGxmRenderer();
    if (!R->Initialize(kScreenW, kScreenH, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false\n");
        LOG("FAIL Initialize\n");
        sceKernelExitProcess(1);
        return 1;
    }

    const float buildProg = R->BuildShaderPrograms(0xFFFF);
    const shaders::BuildStats& st = shaders::Stats();
    if (buildProg < 1.0f || !shaders::BuildFinished() || !st.registered)
    {
        LOG("STEP 1 FAIL: shader build %d / 1000, registered %d (needs ux0:data/fuelgx/shadercache/)\n",
            static_cast<int>(buildProg * 1000.0f), static_cast<int>(st.registered));
        LOG("FAIL shaders\n");
        R->Shutdown();
        sceKernelExitProcess(1);
        return 1;
    }
    SetQueueCallbacks({&DrawQueuedChecked, nullptr, nullptr});
    LOG("STEP 1 PASS: renderer and cached game shaders ready (%u programs, %u techniques)\n",
        static_cast<unsigned>(shaders::ProgramCount()), static_cast<unsigned>(shaders::TechniqueCount()));

    // STEP 2: Load real retail 3D .DPC archives from ux0:data/fuel/DATAS/
    static const char* const kLeftCandidates[] = {
        "ux0:data/fuel/DATAS/P_MOTO.DPC",
        "ux0:data/fuel/DATAS/VEH.DPC",
        "ux0:data/fuel/DATAS/FONTES.DPC",
    };
    static const char* const kRightCandidates[] = {
        "ux0:data/fuel/DATAS/FONTES.DPC",
        "ux0:data/fuel/DATAS/FONTESR.DPC",
        "ux0:data/fuel/DATAS/VEH.DPC",
    };

    DpcScene sceneLeft, sceneRight;
    GxmUploadedScene gpuLeft, gpuRight;
    const char* leftPath = nullptr;
    const char* rightPath = nullptr;
    int leftMeshIdx = -1;
    int rightMeshIdx = -1;

    for (size_t i = 0; i < sizeof(kLeftCandidates) / sizeof(kLeftCandidates[0]); ++i)
    {
        if (!VitaFileExists(kLeftCandidates[i]))
            continue;
        if (LoadDpcSceneFromFile(kLeftCandidates[i], &sceneLeft))
        {
            leftMeshIdx = PickPrimaryMeshIndex(sceneLeft);
            if (leftMeshIdx >= 0 && UploadSceneToGxm(R, sceneLeft, &gpuLeft, 0x10000u))
            {
                leftPath = kLeftCandidates[i];
                break;
            }
        }
    }

    if (!leftPath || leftMeshIdx < 0)
    {
        LOG("STEP 2 FAIL: no retail 3D .DPC found under ux0:data/fuel/DATAS/ (stage with tools/stage_game_data.py)\n");
        LOG("FAIL missing retail DPC\n");
        gs::Release();
        R->Shutdown();
        sceKernelExitProcess(1);
        return 1;
    }

    for (size_t i = 0; i < sizeof(kRightCandidates) / sizeof(kRightCandidates[0]); ++i)
    {
        if (!VitaFileExists(kRightCandidates[i]) || strcmp(kRightCandidates[i], leftPath) == 0)
            continue;
        if (LoadDpcSceneFromFile(kRightCandidates[i], &sceneRight))
        {
            rightMeshIdx = PickPrimaryMeshIndex(sceneRight);
            if (rightMeshIdx >= 0 && UploadSceneToGxm(R, sceneRight, &gpuRight, 0x20000u))
            {
                rightPath = kRightCandidates[i];
                break;
            }
        }
    }

    const bool dualArchives = (rightPath != nullptr && rightMeshIdx >= 0);
    LOG("STEP 2 PASS: loaded left=%s (meshes=%u submeshes=%u mats=%u bms=%u) right=%s (meshes=%u submeshes=%u)\n",
        leftPath, static_cast<unsigned>(sceneLeft.meshes.size()), static_cast<unsigned>(gpuLeft.submeshes.size()),
        static_cast<unsigned>(sceneLeft.materials.size()), static_cast<unsigned>(sceneLeft.bitmaps.size()),
        dualArchives ? rightPath : leftPath,
        static_cast<unsigned>(dualArchives ? sceneRight.meshes.size() : sceneLeft.meshes.size()),
        static_cast<unsigned>(dualArchives ? gpuRight.submeshes.size() : gpuLeft.submeshes.size()));

    // Default grey-0.5 radiosity bitmap + white fallback material so sRadiosityMap and unlinked materials render cleanly.
    static uint8_t s_radBmp[0x30] __attribute__((aligned(16)));
    static uint8_t s_radPx[4 * 4 * 4] __attribute__((aligned(16)));
    static uint8_t s_defMat[0xC4] __attribute__((aligned(16)));
    for (int i = 0; i < 16; ++i)
    {
        s_radPx[i * 4 + 0] = 0x80;
        s_radPx[i * 4 + 1] = 0x80;
        s_radPx[i * 4 + 2] = 0x80;
        s_radPx[i * 4 + 3] = 0xFF;
    }
    {
        memset(s_radBmp, 0, sizeof(s_radBmp));
        const uint32_t hash = 0x52414430u;
        const uint32_t addr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(s_radPx));
        const int16_t slot = -1;
        const uint16_t kind = 0;
        const int32_t w = 4, h = 4, sz = 64;
        memcpy(s_radBmp + 0x04, &hash, 4);
        memcpy(s_radBmp + 0x0C, &addr, 4);
        memcpy(s_radBmp + 0x10, &slot, 2);
        memcpy(s_radBmp + 0x12, &kind, 2);
        memcpy(s_radBmp + 0x14, &w, 4);
        memcpy(s_radBmp + 0x18, &h, 4);
        memcpy(s_radBmp + 0x1C, &sz, 4);
        s_radBmp[0x20] = 4;
        s_radBmp[0x29] = 0;
        s_radBmp[0x2C] = 12;

        memset(s_defMat, 0, sizeof(s_defMat));
        const float diff[3] = {0.8f, 0.8f, 0.8f};
        const float one = 1.0f;
        const uint16_t bits = 1u;
        memcpy(s_defMat + 0x0C, diff, 12);
        memcpy(s_defMat + 0x18, &one, 4);
        memcpy(s_defMat + 0x2C, &one, 4);
        memcpy(s_defMat + 0x40, &one, 4);
        memcpy(s_defMat + 0x44, &bits, 2);
    }
    SetDefaultBitmap(reinterpret_cast<EngineBitmap*>(s_radBmp));
    SetDefaultMaterial(reinterpret_cast<const EngineMaterial*>(s_defMat));

    // Camera & projection setup: camera at (0, 0, -4) looking along +Z.
    Mat4 proj;
    memset(&proj, 0, sizeof(proj));
    const float aspect = static_cast<float>(kScreenW) / static_cast<float>(kScreenH);
    const float zn = 0.5f, zf = 100.0f;
    proj.m[0] = 2.0f / aspect;
    proj.m[5] = 2.0f;
    proj.m[10] = zf / (zf - zn);
    proj.m[11] = 1.0f;
    proj.m[14] = -zn * zf / (zf - zn);

    Mat4 view = Ident();
    view.m[14] = -4.0f;

    ViewModel leftView;
    leftView.side = "left";
    leftView.archiveName = leftPath;
    leftView.scene = &sceneLeft;
    leftView.uploaded = &gpuLeft;
    leftView.meshIndex = static_cast<uint32_t>(leftMeshIdx);
    leftView.objMatrix = BuildAutoFrameMatrix(sceneLeft.meshes[static_cast<size_t>(leftMeshIdx)],
                                              1.10f, 0.22f, 2.35f, {-1.76f, 0.0f, 0.0f});

    ViewModel rightView;
    rightView.side = "right";
    rightView.archiveName = dualArchives ? rightPath : leftPath;
    rightView.scene = dualArchives ? &sceneRight : &sceneLeft;
    rightView.uploaded = dualArchives ? &gpuRight : &gpuLeft;
    rightView.meshIndex = static_cast<uint32_t>(dualArchives ? rightMeshIdx : leftMeshIdx);
    rightView.objMatrix = BuildAutoFrameMatrix(rightView.scene->meshes[rightView.meshIndex],
                                               dualArchives ? -0.42f : -0.85f, 0.18f, 2.45f, {1.76f, 0.0f, 0.0f});

    // Global corner & center-divider clear probes (bottom-left stays above Vita3K's bottom-left pipeline toast).
    LOG("DPC3D PROBE 16 16 clear corner_top_left\n");
    LOG("DPC3D PROBE 943 16 clear corner_top_right\n");
    LOG("DPC3D PROBE 16 470 clear corner_bottom_left\n");
    LOG("DPC3D PROBE 935 518 clear corner_bottom_right\n");
    LOG("DPC3D PROBE 480 272 clear center_divider_mid\n");
    LOG("DPC3D PROBE 480 120 clear center_divider_top\n");
    LOG("DPC3D PROBE 480 424 clear center_divider_bottom\n");

    if (!EmitViewProbes(&leftView, view, proj, 24, 456) ||
        !EmitViewProbes(&rightView, view, proj, 504, 936))
    {
        LOG("STEP 3 FAIL: CPU probe projection check failed\n");
        LOG("FAIL probe setup\n");
        ReleaseUploadedScene(R, &gpuRight);
        ReleaseUploadedScene(R, &gpuLeft);
        gs::Release();
        R->Shutdown();
        sceKernelExitProcess(1);
        return 1;
    }

    const ViewModel* views[2] = {&leftView, &rightView};
    const uint16_t renderFlags = static_cast<uint16_t>((flag::kDefault | flag::kAlphaTestOff) & ~flag::kCullCCW);

    for (int f = 0; f < 150; ++f)
    {
        R->SetupViewport(0, 1.0f / 60.0f);
        R->Clear(0, 0, kScreenW, kScreenH, &kClearColor, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
        R->SetProjectionMatrix(proj);
        R->SetViewMatrix(view);

        // Directional warm key light + ambient fill (slot 14) so 3D normals produce clear shading gradients.
        uint8_t* light = static_cast<uint8_t*>(R->AcquireStateBlock(14));
        memset(light + 0x10u, 0, 7u * 16u);
        SetBlockVec(light, 0x10u, 1.0f, 1.0f, 1.0f, 1.0f);
        SetBlockVec(light, 0x20u, -0.35f, -0.55f, -0.75f, 0.0f);
        SetBlockVec(light, 0x30u, 0.44f, 0.42f, 0.40f, 1.0f);
        SetBlockVec(light, 0x40u, 1.45f, 1.38f, 1.25f, 1.0f);

        // Fog off plane: dot(pos, c70) = 1 -> fog weight 0.
        uint8_t* fog = static_cast<uint8_t*>(R->AcquireStateBlock(15));
        memset(fog + 0x10u, 0, 32u);
        SetBlockVec(fog, 0x10u, 0.0f, 0.0f, 0.0f, 1.0f);

        // Identity bone palette in slot 19 + zero morph in slot 28 so skinned meshes render in bind pose.
        UploadIdentityBonePalette(R);
        SetDefaultBitmap(reinterpret_cast<EngineBitmap*>(s_radBmp));

        for (int vi = 0; vi < 2; ++vi)
        {
            const ViewModel& vm = *views[vi];
            R->SetObjectMatrix(vm.objMatrix);
            for (size_t si = 0; si < vm.uploaded->submeshes.size(); ++si)
            {
                const GxmDrawSubmesh& sub = vm.uploaded->submeshes[si];
                if (sub.isSurface || sub.meshIndex != vm.meshIndex)
                    continue;
                R->SetMaterial(sub.material ? sub.material : reinterpret_cast<const EngineMaterial*>(s_defMat));
                QueueItem& q = CurrentQueueItem();
                q.setKind(1);
                q.setSort(0, 0, 0);
                q.setVariant(2); // v3 bVLight (directional + ambient + diffuse texture)
                q.setFeatureMaskOr(0);
                q.setFeatureMaskAnd(0xFFFFu);
                q.setRenderFlags(renderFlags);
                q.setDepthKey(4.0f);
                q.setTargetDescriptor(0);
                R->EnqueueDrawItem(&sub.mesh, 0);
            }
        }

        R->RenderAndPresent(1.0f / 60.0f);
        R->Virtual5();
        if (f == 60)
            LOG("HOLD start\n");
    }

    if (g_queueDrawCalls == 0u || g_queueDrawErrors != 0u)
    {
        LOG("STEP 3 FAIL: queued draw calls=%u errors=%u\n", g_queueDrawCalls, g_queueDrawErrors);
        LOG("FAIL queued 3D draw\n");
    }
    else
    {
        LOG("STEP 3 PASS: rendered %u queued retail 3D submesh draws with 0 GXM errors (last status=%s)\n",
            g_queueDrawCalls, gs::StatusName(g_lastDrawOutcome.status));
    }

    const bool failed = (g_queueDrawCalls == 0u || g_queueDrawErrors != 0u);
    ReleaseUploadedScene(R, &gpuRight);
    ReleaseUploadedScene(R, &gpuLeft);
    gs::Release();
    R->Shutdown();
    LOG("done\n");
    sceKernelExitProcess(failed ? 1 : 0);
    return 0;
}
