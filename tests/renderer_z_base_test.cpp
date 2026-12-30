// Host unit tests for include/fuelgx/renderer_z_base.h and src/renderer_z_base.cpp:
//   - Portable 0x3200-byte Renderer_Z layout & exact field offsets (both 64-bit host and 32-bit PS Vita)
//   - Constructor defaults (0x0064FAF0, Viewport_Z 0x00665F40, PerlinNoise 0x00657B60)
//   - Viewport rect / split-screen / frustum / projection math (0x00651560, 0x006663C0, 0x00843100)
//   - Decompiled Renderer_Z base-class virtuals (~35 methods in Engine/Includes/Renderer_Z.h)
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -g -fno-exceptions -fno-rtti (no Vita SDK).

#include "fuelgx/renderer_z_base.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>

using namespace fuelgx;

namespace
{

int g_checks = 0;
int g_fails = 0;

#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_fails;                                                       \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);      \
        }                                                                    \
    } while (0)

bool Near(float a, float b, float eps = 1e-4f)
{
    return std::fabs(a - b) <= eps;
}

// Lightweight mock Renderer recording base-class callbacks without any GPU / Vita SDK dependency.
class MockBackendRenderer final : public Renderer
{
public:
    int virtual106Calls = 0;
    int setMaterialCalls = 0;
    const EngineMaterial* lastMaterial = nullptr;
    int releaseSlotCalls = 0;
    uint32_t lastReleasedSlot = 0;
    int setupViewportCalls = 0;
    int32_t setupViewportIndices[16] = {};
    int drawQuadRectCalls = 0;
    int drawStringCalls = 0;

    void Virtual8(float) override {}
    void Virtual16(float*, float*, float*, float*, float*) override {}
    bool Virtual17(int32_t, float*, float*, float*, float*, float*) override { return false; }
    void SetColorCorrection(float, float, float) override {}
    void SetColorCorrectionA(float) override {}
    void SetColorCorrectionB(float) override {}
    void SetColorCorrectionC(float) override {}
    float GetColorCorrectionA() override { return 0.0f; }
    float GetColorCorrectionB() override { return 1.0f; }
    float GetColorCorrectionC() override { return 1.0f; }
    void SetProjectionMatrix(const Mat4&) override {}
    void SetViewMatrix(const Mat4&) override {}
    void Virtual35(const Mat4&, const Vec3f*) override {}
    void SetObjectMatrixEx(const Mat4&, int32_t) override {}
    void SetObjectMatrix(const Mat4&) override {}
    void Virtual38(const EngineObject*) override {}
    void SetLights(const EngineObject*) override {}
    void* AcquireStateBlock(uint32_t) override { return nullptr; }
    void ReleaseOverlappingStateBlocks(uint32_t) override {}

    void SetMaterial(const EngineMaterial* material) override
    {
        ++setMaterialCalls;
        lastMaterial = material;
    }

    VertexBuffer* CreateVertexBuffer(uint32_t, uint32_t) override { return nullptr; }
    IndexBuffer* CreateIndexBuffer(uint32_t, uint32_t) override { return nullptr; }
    void DestroyVertexBuffer(VertexBuffer*) override {}
    void DestroyIndexBuffer(IndexBuffer*) override {}
    int32_t OptimizeVertices(const void*, uint32_t, uint32_t, bool, uint32_t*) override { return 0; }
    int32_t OptimizeFaces(void*, uint32_t, uint32_t, uint8_t, uint32_t*) override { return 0; }

    void ReleaseTextureSlot(uint32_t slotId) override
    {
        ++releaseSlotCalls;
        lastReleasedSlot = slotId;
    }

    EngineBitmap* GetShadowSliceTarget(int32_t) override { return nullptr; }
    EngineBitmap* GetShadowSliceZBuffer(int32_t) override { return nullptr; }
    EngineObject* Virtual48(int32_t) override { return nullptr; }
    EngineObject* Virtual49(int32_t) override { return nullptr; }
    EngineBitmap* GetCubeMapZ(int32_t) override { return nullptr; }
    EngineObject* Virtual51(int32_t) override { return nullptr; }
    EngineObject* Virtual52() override { return nullptr; }
    EngineMaterial* GetCubeMapMaterial() override { return nullptr; }
    EngineBitmap* GetGBufferBitmap() override { return nullptr; }
    EngineMaterial* FindGBufferMaterial() override { return nullptr; }
    EngineBitmap* GetZBufferBitmap() override { return nullptr; }
    EngineMaterial* FindZBufferMaterial() override { return nullptr; }
    EngineBitmap* GetLightBufferBitmap() override { return nullptr; }
    EngineMaterial* FindLightBufferMaterial() override { return nullptr; }

    void SetupViewport(int32_t index, float) override
    {
        if (setupViewportCalls < 16)
            setupViewportIndices[setupViewportCalls] = index;
        ++setupViewportCalls;
    }

    void Virtual14(const EngineObject*) override {}
    int32_t EnqueueDrawItem(const void*, uint32_t) override { return -1; }
    void Virtual30() override {}
    int32_t GetQueuedItemCount() override { return 0; }
    void Clear(int32_t, int32_t, int32_t, int32_t, const Vec4f*, float, uint32_t, uint32_t) override {}
    QuadVertexRecord* ReserveRecords(int32_t, int32_t, uint32_t, int32_t) override { return nullptr; }
    void CommitRecords(int32_t) override {}
    void DrawTriangleRecords(const QuadVertexRecord*, const QuadVertexRecord*, const QuadVertexRecord*) override {}
    void DrawStrip2D(const Vec2f*, int32_t, const Vec4f*, float) override {}
    void DrawStripRecords(const QuadVertexRecord*, int32_t, int32_t) override {}
    void DrawStripRecords2(const QuadVertexRecord*, int32_t, int32_t) override {}
    void* Virtual87() override { return nullptr; }
    void DrawLine2D(const Vec2f*, const Vec2f*, const Vec4f*, float) override {}
    void DrawLineProjected(const Vec3f*, const Vec3f*, const Vec4f*, uint8_t, int32_t) override {}
    void DrawCrossMarker(const Vec3f*, const Vec4f*, float, uint8_t) override {}
    int32_t Virtual92(const Vec3f*, int32_t, uint8_t, int32_t, int32_t) override { return 0; }
    void Virtual93(int32_t, int32_t) override {}
    void DrawQuad2D(const Vec2f*, const Vec3f*, const Vec2f*, float, float, uint8_t) override {}

    void DrawQuadRect(const Vec2f*, const Vec2f*, const float*, const float*, const Vec4f*, const Vec4f*, float,
                      uint8_t) override
    {
        ++drawQuadRectCalls;
    }

    void DrawTriangle2D(const Vec2f*, const Vec2f*, const Vec2f*, const Vec4f*, float) override {}
    void DrawFan2D(const Vec2f*, int32_t, const Vec4f*, float) override {}
    void Virtual77() override {}

    void DrawString(const Vec2f*, const char*, const Vec4f*, float, int32_t, uint8_t) override
    {
        ++drawStringCalls;
    }

    bool CaptureFrame(uint8_t**, int32_t*, int32_t*, int32_t*, bool) override { return false; }
    void Virtual102(int32_t) override {}
    bool Initialize(int32_t, int32_t, int32_t, bool) override { return true; }
    void Shutdown() override {}
    void Virtual5() override {}
    void RenderAndPresent(float) override {}
    void Virtual11() override {}
    int8_t TrimPools() override { return 0; }

    void Virtual106() override { ++virtual106Calls; }

    float BuildShaderPrograms(uint32_t) override { return 1.0f; }
    bool StartShaderCompileThread(int32_t) override { return true; }
    void Virtual113(int32_t) override {}
    int32_t Virtual114() override { return 0; }
};

struct MockHandleEntry
{
    uint32_t handle;
    void* ptr;
};

MockHandleEntry g_handleTable[32];
int g_handleCount = 0;

void ResetHandleTable()
{
    g_handleCount = 0;
    std::memset(g_handleTable, 0, sizeof(g_handleTable));
}

void RegisterHandle(uint32_t handle, void* ptr)
{
    if (g_handleCount < 32)
    {
        g_handleTable[g_handleCount].handle = handle;
        g_handleTable[g_handleCount].ptr = ptr;
        ++g_handleCount;
    }
}

void* MockResolveHandle(uint32_t handle)
{
    if (handle == 0u)
        return nullptr;
    for (int i = 0; i < g_handleCount; ++i)
    {
        if (g_handleTable[i].handle == handle)
            return g_handleTable[i].ptr;
    }
    return nullptr;
}

void TestLayoutAndOffsets()
{
    CHECK(sizeof(RendererZState) == 0x3200u);
    CHECK(sizeof(ViewportZState) == 0x022Cu);
    CHECK(sizeof(PerlinNoiseZState) == 0x1008u);
    CHECK(sizeof(GaussianLevelEntry) == 0x0Cu);

    // Viewport array: 6 * 0x22C = 0x0D08 bytes starting at +0x0004 -> ends at +0x0D0C.
    CHECK(offsetof(RendererZState, vptrPlaceholder) == 0x0000u);
    CHECK(offsetof(RendererZState, viewports) == 0x0004u);
    for (size_t i = 0; i < 6; ++i)
    {
        const size_t vpBase = offsetof(RendererZState, viewports) + i * sizeof(ViewportZState);
        CHECK(vpBase == 0x0004u + i * 0x022Cu);
        CHECK(vpBase + offsetof(ViewportZState, renderTargetHandle) == 0x002Cu + i * 0x022Cu);
    }
    CHECK(offsetof(RendererZState, viewports) + 4u * sizeof(ViewportZState) == 0x08B4u);
    CHECK(offsetof(RendererZState, viewports) + 5u * sizeof(ViewportZState) == 0x0AE0u);

    // Core resolution, viewport counts, and QueueItem records.
    CHECK(offsetof(RendererZState, nbViewports) == 0x0D0Cu);
    CHECK(offsetof(RendererZState, activeViewport) == 0x0D0Du);
    CHECK(offsetof(RendererZState, width) == 0x0D10u);
    CHECK(offsetof(RendererZState, height) == 0x0D14u);
    CHECK(offsetof(RendererZState, renderFlagMaskOr) == 0x0D18u);
    CHECK(offsetof(RendererZState, renderFlagMaskAnd) == 0x0D1Au);
    CHECK(offsetof(RendererZState, currentItem) == 0x0D1Cu);
    CHECK(offsetof(RendererZState, currentItem) + 0x04u == 0x0D20u); // kind
    CHECK(offsetof(RendererZState, currentItem) + 0x08u == 0x0D24u); // variant
    CHECK(offsetof(RendererZState, currentItem) + 0x09u == 0x0D25u); // passKind
    CHECK(offsetof(RendererZState, currentItem) + 0x0Au == 0x0D26u); // renderFlags
    CHECK(offsetof(RendererZState, currentItem) + 0x0Cu == 0x0D28u); // featureMaskOr
    CHECK(offsetof(RendererZState, currentItem) + 0x0Eu == 0x0D2Au); // featureMaskAnd
    CHECK(offsetof(RendererZState, currentItem) + 0x10u == 0x0D2Cu); // mesh
    CHECK(offsetof(RendererZState, currentItem) + 0x14u == 0x0D30u); // material
    CHECK(offsetof(RendererZState, currentItem) + 0x18u == 0x0D34u); // specialBitmaps[0]

    CHECK(offsetof(RendererZState, appliedItem) == 0x0E2Cu);
    CHECK(offsetof(RendererZState, appliedItem) + 0x04u == 0x0E30u); // curKind
    CHECK(offsetof(RendererZState, appliedItem) + 0x0Au == 0x0E36u); // appliedRenderFlags
    CHECK(offsetof(RendererZState, appliedItem) + 0x0Cu == 0x0E38u); // appliedFeatureMaskOr
    CHECK(offsetof(RendererZState, appliedItem) + 0x0Eu == 0x0E3Au); // appliedFeatureMaskAnd
    CHECK(offsetof(RendererZState, appliedItem) + 0x54u == 0x0E80u); // field_E80[176]
    CHECK(offsetof(RendererZState, pendingSlotBinding) == 0x0F3Cu);

    // 40 named render-target handles (+0x0FF0..+0x108C).
    CHECK(offsetof(RendererZState, shadowSliceMaterialHandles) == 0x0FF0u);
    CHECK(offsetof(RendererZState, shadowSliceTargetHandles) == 0x1000u);
    CHECK(offsetof(RendererZState, shadowSliceZBufferHandles) == 0x1010u);
    CHECK(offsetof(RendererZState, cubeMapMaterialHandle) == 0x1020u);
    CHECK(offsetof(RendererZState, cubeMapBitmapHandle) == 0x1024u);
    CHECK(offsetof(RendererZState, cubeFaceMaterialHandles) == 0x1028u);
    CHECK(offsetof(RendererZState, cubeFaceBitmapHandles) == 0x1040u);
    CHECK(offsetof(RendererZState, cubeMapZHandles) == 0x1058u);
    CHECK(offsetof(RendererZState, extraTargetMaterialHandle) == 0x1070u);
    CHECK(offsetof(RendererZState, extraTargetBitmapHandle) == 0x1074u);
    CHECK(offsetof(RendererZState, gBufferMaterialHandle) == 0x1078u);
    CHECK(offsetof(RendererZState, gBufferBitmapHandle) == 0x107Cu);
    CHECK(offsetof(RendererZState, lightBufferMaterialHandle) == 0x1080u);
    CHECK(offsetof(RendererZState, lightBufferBitmapHandle) == 0x1084u);
    CHECK(offsetof(RendererZState, zBufferMaterialHandle) == 0x1088u);
    CHECK(offsetof(RendererZState, zBufferBitmapHandle) == 0x108Cu);

    // Engine flags, queue index, motion blur, frustum, debug stats, Perlin noise, buffer arrays.
    CHECK(offsetof(RendererZState, queueBufferIdx) == 0x10C8u);
    CHECK(offsetof(RendererZState, envScale) == 0x10D0u);
    CHECK(offsetof(RendererZState, activeCamPos) == 0x10DCu);
    CHECK(offsetof(RendererZState, lightingType) == 0x10E9u);
    CHECK(offsetof(RendererZState, engineFlags) == 0x110Cu);
    CHECK(offsetof(RendererZState, motionBlurScale) == 0x1144u);
    CHECK(offsetof(RendererZState, motionBlurMinRadius) == 0x1148u);
    CHECK(offsetof(RendererZState, motionBlurMaxRadius) == 0x114Cu);
    CHECK(offsetof(RendererZState, motionBlurFallOff) == 0x1150u);
    CHECK(offsetof(RendererZState, motionBlurWeightDecrease) == 0x1154u);
    CHECK(offsetof(RendererZState, gaussianTapTable) == 0x1158u);
    CHECK(offsetof(RendererZState, gaussianLevelCount) == 0x1218u);
    CHECK(offsetof(RendererZState, lightingColors) == 0x121Cu);
    CHECK(offsetof(RendererZState, activeFrustum) == 0x124Cu);
    CHECK(offsetof(RendererZState, displayAspect) == 0x1260u);
    CHECK(offsetof(RendererZState, compileShaderMask) == 0x12B4u);
    CHECK(offsetof(RendererZState, shaderCompileProgress) == 0x12B8u);
    CHECK(offsetof(RendererZState, smoothedGpuFps) == 0x14C0u);
    CHECK(offsetof(RendererZState, smoothedCpuFps) == 0x15C4u);
    CHECK(offsetof(RendererZState, smoothedFps) == 0x16C8u);
    CHECK(offsetof(RendererZState, perlinNoise) == 0x21E4u);
    CHECK(offsetof(RendererZState, vertexBuffersPacked) == 0x31ECu);
    CHECK(offsetof(RendererZState, vertexBuffersPtr) == 0x31F0u);
    CHECK(offsetof(RendererZState, indexBuffersPacked) == 0x31F4u);
    CHECK(offsetof(RendererZState, indexBuffersPtr) == 0x31F8u);
    CHECK(offsetof(RendererZState, field_31FC) == 0x31FCu);
}

void TestConstructorDefaults()
{
    static RendererZState s;
    static RendererZState s2;
    s.InitDefaults(1u);
    s2.InitDefaults(1u);

    CHECK(s.vptrPlaceholder == 0x009C6514u);
    CHECK(s.nbViewports == 0);
    CHECK(s.activeViewport == 0);
    CHECK(s.width == 100);
    CHECK(s.height == 100);
    CHECK(s.renderFlagMaskOr == 0x0000u);
    CHECK(s.renderFlagMaskAnd == 0xFFFFu);

    CHECK(s.currentItem.kind() == 1u);
    CHECK(s.currentItem.renderFlags() == 0x008Fu);
    CHECK(s.currentItem.featureMaskOr() == 0x0000u);
    CHECK(s.currentItem.featureMaskAnd() == 0xFFFFu);

    CHECK(s.curKind() == 1u);
    CHECK(s.appliedRenderFlags() == 0x008Fu);
    CHECK(s.appliedFeatureMaskOr() == 0x0000u);
    CHECK(s.appliedFeatureMaskAnd() == 0xFFFFu);

    for (int i = 0; i < kRendererZViewportSlots; ++i)
    {
        const ViewportZState& vp = s.viewports[i];
        CHECK(vp.vptrPlaceholder == 0x009C6C5Cu);
        CHECK(vp.flags == kViewportZDefaultFlags);
        CHECK(vp.projX == -1.0f && vp.projY == -1.0f);
        CHECK(vp.invProjX == -1.0f && vp.invProjY == -1.0f);
        CHECK(vp.centerX == -1.0f && vp.centerY == -1.0f);
        CHECK(vp.cameraState[1] == 1.0f);
        CHECK(vp.cameraState[4] == 45.0f);
        CHECK(vp.cameraState[9] == 10000.0f);
        CHECK(vp.cameraState[18] > 0.0f && vp.cameraState[24] > 0.0f && vp.cameraState[27] > 0.0f);
        CHECK(vp.tintParams1A8[0] == 1.0f && vp.tintParams1A8[1] == 1.0f && vp.tintParams1A8[2] == 1.0f &&
              vp.tintParams1A8[3] == 0.0f);
        CHECK(vp.toneMapParams1B8[1] == 25.0f);
    }

    CHECK(s.lodDistScale == 10.0f);
    CHECK(s.lodBias2 == -1.0f);
    CHECK(s.lodRender == 8);
    CHECK(s.lodFlag == 1);
    CHECK(s.queueBufferIdx == 0u);
    CHECK(s.envScale[0] == 1.0f && s.envScale[1] == 1.0f && s.envScale[2] == 1.0f);
    CHECK(s.lightingType == 0u);
    CHECK(s.maxAnisotropy == 1);
    CHECK(s.mipmapLodBias == 0.0f && s.prevMipmapLodBias == -1.0f);
    CHECK(s.engineFlags == 3u);
    CHECK(s.defaultColor4[0] == 0.5f && s.defaultColor4[3] == 1.0f);
    CHECK(s.axisZ[2] == 1.0f && s.axisX[0] == 1.0f);
    CHECK(s.motionBlurScale == 34.0f);
    CHECK(s.motionBlurMinRadius == 0.0f);
    CHECK(s.motionBlurMaxRadius == 1.0f);
    CHECK(s.motionBlurFallOff == 6.0f);
    CHECK(Near(s.motionBlurWeightDecrease, 0.95f, 1e-6f));
    CHECK(Near(s.displayAspect, 4.0f / 3.0f, 1e-6f));
    CHECK(s.perfTimers[0] == 30.0f && s.perfTimers[1] == 0.0f && s.perfTimers[2] == 30.0f && s.perfTimers[4] == 30.0f);
    CHECK(s.compileThreadObj[0] == 0x009C5C08u && s.compileThreadObj[4] == 0x00010000u && s.compileThreadObj[6] == 2u);
    CHECK(s.smoothedFps == 60.0f && s.smoothedGpuFps == 60.0f && s.smoothedCpuFps == 60.0f);

    // Deterministic Perlin noise & mod-8 periodicity.
    CHECK(s.perlinNoise.persistence == 0.5f && s.perlinNoise.octaves == 16);
    CHECK(std::memcmp(&s.perlinNoise, &s2.perlinNoise, sizeof(PerlinNoiseZState)) == 0);
    const float n0 = s.perlinNoise.SampleNoise3D(1.25f, 2.5f, 3.75f);
    const float n1 = s.perlinNoise.SampleNoise3D(9.25f, 10.5f, 11.75f);
    CHECK(std::isfinite(n0) && Near(n0, n1, 1e-6f));
    const float fbm = s.perlinNoise.SampleFbm3D(0.5f, 1.5f, 2.5f);
    CHECK(std::isfinite(fbm));
}

void TestResolutionViewportsAndFrustum()
{
    static RendererZState s;
    s.InitDefaults();

    float pixelRatio = 0.0f;
    CHECK(s.BaseInitResolution(960, 544, &pixelRatio, 0x20000000u));
    CHECK(s.width == 960 && s.height == 544);
    CHECK(Near(pixelRatio, 4.0f / 3.0f, 1e-6f));
    CHECK(s.gaussianLevelCount == 4);
    CHECK(s.gaussianTapTable[0].scale > 0 && s.gaussianTapTable[0].flag == 1u);
    CHECK(s.gaussianTapTable[4].scale > 0 && s.gaussianTapTable[5].scale == 0);

    // SetSize configures global viewport 4 and HUD/debug viewport 5 (+0x200000 manual draw flag).
    int32_t rx = 0, ry = 0, rw = 0, rh = 0;
    s.viewports[4].GetRect(&rx, &ry, &rw, &rh);
    CHECK(rx == 0 && ry == 0 && rw == 960 && rh == 544);
    CHECK((s.viewports[4].flags & kViewportZManualDrawFlag) == 0u);
    CHECK(s.viewports[4].rendererPtr == 0x20000000u);
    CHECK((s.viewports[5].flags & kViewportZManualDrawFlag) != 0u);
    CHECK(s.viewports[5].centerX == 480.0f && s.viewports[5].centerY == 272.0f);

    // Split-screen partitioning (slot 15, 0x00651560) & point hit-test (0x00652B50).
    s.BaseInitViewports(2, 0x20000000u);
    CHECK(s.nbViewports == 2);
    CHECK(s.viewports[0].x == 0 && s.viewports[0].w == 479 && s.viewports[0].h == 544);
    CHECK(s.viewports[1].x == 481 && s.viewports[1].w == 479 && s.viewports[1].h == 544);

    s.BaseInitViewports(3, 0x20000000u);
    CHECK(s.nbViewports == 3);
    CHECK(s.viewports[2].x == 0 && s.viewports[2].y == 273 && s.viewports[2].w == 479 && s.viewports[2].h == 271);

    s.BaseInitViewports(4, 0x20000000u);
    CHECK(s.nbViewports == 4);
    CHECK(s.FindViewportAtPoint(100, 100) == 0);
    CHECK(s.FindViewportAtPoint(600, 100) == 1);
    CHECK(s.FindViewportAtPoint(100, 400) == 2);
    CHECK(s.FindViewportAtPoint(600, 400) == 3);
    CHECK(s.FindViewportAtPoint(480, 272) == -1); // 2-pixel split gutter

    s.EnableViewportFlags(0x00001000u);
    for (int i = 0; i < 4; ++i)
        CHECK((s.viewports[i].flags & 0x00001000u) != 0u);
    CHECK((s.viewports[4].flags & 0x00001000u) == 0u);
    s.DisableViewportFlags(0x00001000u);
    for (int i = 0; i < 4; ++i)
        CHECK((s.viewports[i].flags & 0x00001000u) == 0u);

    // Fallback projection matrix before UpdateFrustum (projX == -1).
    const Mat4 fallbackProj = s.viewports[0].BuildProjectionMatrix(0.049f, 100.0f);
    CHECK(fallbackProj.m[0] == 1.0f && fallbackProj.m[5] == 1.0f && fallbackProj.m[11] == 1.0f);
    CHECK(Near(fallbackProj.m[10], 1.00049019f, 1e-6f));

    // Full-screen 960x544 frustum math (0x006663C0) & camera projection matrix (0x00843100).
    s.BaseInitViewports(1, 0x20000000u);
    ViewportZState& vp0 = s.viewports[0];
    constexpr float kFov60 = 1.04719755f; // pi / 3 -> tan(30 deg) = 0.577350269f
    vp0.UpdateFrustum(kFov60, pixelRatio, s.displayAspect);

    const float expectedTan = std::tan(kFov60 * 0.5f);
    const float expectedAspect075 = 0.75f * (960.0f / 544.0f);
    const float expectedProjY = 0.75f * expectedTan;
    const float expectedProjX = expectedAspect075 * expectedTan;
    CHECK(Near(vp0.tanHalfFov, expectedTan, 1e-5f));
    CHECK(Near(vp0.invAspect075, expectedAspect075, 1e-5f));
    CHECK(Near(vp0.projX, expectedProjX, 1e-5f));
    CHECK(Near(vp0.projY, expectedProjY, 1e-5f));
    CHECK(Near(vp0.invProjX, 480.0f / expectedProjX, 1e-3f));
    CHECK(Near(vp0.invProjY, 272.0f / expectedProjY, 1e-3f));
    CHECK(Near(vp0.frustumScaleX, (3700.0f / 960.0f) * expectedProjX, 1e-4f));
    CHECK(Near(vp0.frustumScaleY, (3700.0f / 960.0f) * expectedProjY, 1e-4f));

    float effNear = 0.0f;
    const Mat4 camProj = vp0.BuildCameraProjectionMatrix(0.01f, 1000.0f, &effNear);
    CHECK(Near(effNear, 0.049f, 1e-6f));
    CHECK(Near(camProj.m[0], 1.0f / vp0.projX, 1e-4f));
    CHECK(Near(camProj.m[5], 1.0f / vp0.projY, 1e-4f));
    const float expectedQ = 1000.0f / (1000.0f - 0.049f);
    CHECK(Near(camProj.m[10], expectedQ, 1e-5f));
    CHECK(camProj.m[11] == 1.0f);
    CHECK(Near(camProj.m[14], -(expectedQ * 0.049f), 1e-5f));

    // Slot 105 (0x00651770), Slot 16 (0x00658C80 & 0x00843840), Slot 17 (0x00658C70 & 0x00843890).
    MockBackendRenderer backend;
    QueueItem sharedQueue;
    RendererZState::ResetQueueItemDefaults(sharedQueue);
    ResetHandleTable();

    RendererZHooks hooks;
    hooks.backend = &backend;
    hooks.sharedQueueItem = &sharedQueue;
    hooks.resolveHandle = &MockResolveHandle;

    s.lightingType = 2u;
    s.BaseSetActiveCameraPos(Vec3f{12.0f, 34.0f, 56.0f});
    s.activeFrustum[2] = 0.875f;
    s.BaseSetActiveViewport(0, &hooks);

    CHECK(s.activeViewport == 0);
    CHECK(s.activeCamPos[0] == 0.0f && s.activeCamPos[1] == 0.0f && s.activeCamPos[2] == 0.0f);
    CHECK(backend.virtual106Calls == 1);
    CHECK(s.currentItem.variant() == 2u && sharedQueue.variant() == 2u);

    float p0 = 0, p1 = 0, p2 = 0, p3 = 0, p4 = 0;
    s.BaseGetActiveProjectionParams(&p0, &p1, &p2, &p3, &p4);
    CHECK(Near(p0, vp0.invProjX) && Near(p1, vp0.invProjY) && Near(p2, 0.875f) && Near(p3, 480.0f) && Near(p4, 272.0f));

    s.GetActiveProjectionParamsD3D(&p0, &p1, &p2, &p3, &p4);
    CHECK(Near(p0, vp0.invProjX) && Near(p1, -vp0.invProjY) && Near(p2, 0.875f) && Near(p3, 480.0f) && Near(p4, 272.0f));

    CHECK(!RendererZState::BaseQueryViewportProjection(0, &p0, &p1, &p2, &p3, &p4));
    p2 = -99.0f;
    CHECK(!s.QueryViewportProjectionD3D(0, &p0, &p1, &p2, &p3, &p4, &hooks));
    CHECK(p2 == -99.0f); // untouched when camera handle is unresolved

    uint32_t dummyCamNode = 1;
    RegisterHandle(0x0101u, &dummyCamNode);
    vp0.cameraNodeHandle = 0x0101u;
    CHECK(s.QueryViewportProjectionD3D(0, &p0, &p1, &p2, &p3, &p4, &hooks));
    CHECK(Near(p0, vp0.invProjX) && Near(p1, -vp0.invProjY) && p2 == 1.0f && Near(p3, 480.0f) && Near(p4, 272.0f));
}

struct SyncCapture
{
    int vpCalls = 0;
    int lastVpIndex = -1;
    ViewportRecord lastVpRec;
    int derivedCalls = 0;
    float derived[5] = {};
    int worldDrawCalls = 0;
    int32_t lastDrawnVp = -1;
    int trimPoolsCalls = 0;
};

void OnSyncViewport(int index, const ViewportRecord& rec, void* user)
{
    auto* cap = static_cast<SyncCapture*>(user);
    ++cap->vpCalls;
    cap->lastVpIndex = index;
    cap->lastVpRec = rec;
}

void OnSyncDerived(float a, float b, float c, float d, float e, void* user)
{
    auto* cap = static_cast<SyncCapture*>(user);
    ++cap->derivedCalls;
    cap->derived[0] = a;
    cap->derived[1] = b;
    cap->derived[2] = c;
    cap->derived[3] = d;
    cap->derived[4] = e;
}

void OnDrawWorld(RendererZState&, int32_t vpIndex, float, void* user)
{
    auto* cap = static_cast<SyncCapture*>(user);
    ++cap->worldDrawCalls;
    cap->lastDrawnVp = vpIndex;
}

void OnTrimPools(RendererZState&, void* user)
{
    auto* cap = static_cast<SyncCapture*>(user);
    ++cap->trimPoolsCalls;
}

void TestSetupViewportDrawLoopAndPreRender()
{
    static RendererZState s;
    s.InitDefaults();
    s.BaseInitResolution(960, 544);
    s.BaseInitViewports(2);

    MockBackendRenderer backend;
    QueueItem sharedQueue;
    RendererZState::ResetQueueItemDefaults(sharedQueue);
    SyncCapture cap;
    ResetHandleTable();

    RendererZHooks hooks;
    hooks.backend = &backend;
    hooks.sharedQueueItem = &sharedQueue;
    hooks.resolveHandle = &MockResolveHandle;
    hooks.syncViewportRecord = &OnSyncViewport;
    hooks.syncDerivedConstants = &OnSyncDerived;
    hooks.onDrawViewportWorld = &OnDrawWorld;
    hooks.onTrimPools = &OnTrimPools;
    hooks.enableDebugOverlay = true;
    hooks.user = &cap;

    s.viewports[0].field1DC = 0.375f;
    s.BaseSetupViewport(0, 0.02f, &hooks);
    CHECK(cap.vpCalls == 1 && cap.lastVpIndex == 0 && cap.lastVpRec.w == 479 && cap.lastVpRec.h == 544);
    CHECK(cap.derivedCalls == 1);
    CHECK(cap.derived[0] == 0.0f && cap.derived[1] == 1.0f && cap.derived[2] == 6.0f && Near(cap.derived[3], 0.375f) &&
          Near(cap.derived[4], 0.95f));
    CHECK(cap.worldDrawCalls == 1 && cap.lastDrawnVp == 0);
    CHECK(s.currentItem.sortA() == 4u && sharedQueue.sortA() == 4u);

    // Viewport 5 HUD / debug overlay path (0x00651810).
    s.BaseSetupViewport(5, 0.02f, &hooks);
    CHECK(backend.setMaterialCalls == 1 && backend.lastMaterial == nullptr);
    CHECK(Near(s.perfTimers[4], 50.0f, 1e-4f));
    CHECK(s.smoothedFps < 60.0f && s.smoothedFps > 50.0f);
    CHECK(std::strncmp(s.debugTimeStr, "Time ", 5) == 0);
    CHECK(std::strncmp(s.debugFpsStr, "Fps ", 4) == 0);
    CHECK(backend.drawQuadRectCalls == 1);
    CHECK(backend.drawStringCalls == 2);

    // Slot 8 (0x00652870): skips viewports with kViewportZManualDrawFlag (0x200000).
    s.viewports[1].flags |= kViewportZManualDrawFlag; // mark split viewport 1 manual; viewport 5 is already manual
    s.BaseDrawActiveViewports(0.016f, &hooks);
    CHECK(backend.setupViewportCalls == 2);
    CHECK(backend.setupViewportIndices[0] == 0 && backend.setupViewportIndices[1] == 4);

    // Slot 6 (0x00652900): Virtual106 + World_Z scratch DynArray_Z trimming at +0x170, +0x178, +0x180, +0x188.
    alignas(4) uint8_t fakeWorld[0x200] = {};
    const uint32_t foldablePacked = (5u << 14) | 3u;     // count=5, spare=3 -> folded to count=0, spare=8
    const uint32_t oversizedPacked = (0x3FFFu << 14) | 5u; // count+spare > 0x3FFF -> zeroed
    const uint32_t fakeGuestPtr = 0xCAFE0000u;
    std::memcpy(fakeWorld + 0x170u, &foldablePacked, 4);
    std::memcpy(fakeWorld + 0x180u, &oversizedPacked, 4);
    std::memcpy(fakeWorld + 0x184u, &fakeGuestPtr, 4);

    RegisterHandle(0x0202u, fakeWorld);
    s.viewports[0].worldHandle = 0x0202u;
    const int prev106 = backend.virtual106Calls;
    s.BasePreRender(0.016f, &hooks);
    CHECK(backend.virtual106Calls == prev106 + 1);

    uint32_t after170 = 0, after180 = 0, after184 = 0;
    std::memcpy(&after170, fakeWorld + 0x170u, 4);
    std::memcpy(&after180, fakeWorld + 0x180u, 4);
    std::memcpy(&after184, fakeWorld + 0x184u, 4);
    CHECK(after170 == 8u);
    CHECK(after180 == 0u && after184 == 0u);

    // Slot 12 (0x00773530) & SyncToHooks.
    CHECK(s.BaseTrimPools(&hooks) == 1 && cap.trimPoolsCalls == 1);
    cap.vpCalls = 0;
    s.SyncToHooks(&hooks);
    CHECK(cap.vpCalls == kRendererZViewportSlots);
}

bool EvalAnimBitmapStub(uint32_t animAddr, float depthKey, void* user)
{
    float* seenDepth = static_cast<float*>(user);
    *seenDepth = depthKey;
    return animAddr == 0x55667788u;
}

void TestMaterialsBitmapsAndDefaultMaterial()
{
    static RendererZState s;
    s.InitDefaults();

    MockBackendRenderer backend;
    QueueItem sharedQueue;
    RendererZState::ResetQueueItemDefaults(sharedQueue);
    ResetHandleTable();

    float seenDepthKey = -1.0f;
    uint32_t fakeDefaultMaterialStorage[32] = {};
    const auto* fakeDefaultMat = reinterpret_cast<const EngineMaterial*>(fakeDefaultMaterialStorage);
    RegisterHandle(0x0303u, fakeDefaultMaterialStorage);

    RendererZHooks hooks;
    hooks.backend = &backend;
    hooks.sharedQueueItem = &sharedQueue;
    hooks.resolveHandle = &MockResolveHandle;
    hooks.defaultMaterialHandle = 0x0303u;
    hooks.defaultMaterialGuestAddr = 0xDEAD1234u;
    hooks.evalAnimatedBitmap = &EvalAnimBitmapStub;
    hooks.user = &seenDepthKey;

    // 0x00658F00: SetRenderFlagMasks
    s.SetRenderFlagMasks(0x0200u, 0xFF7Fu);
    CHECK(s.renderFlagMaskOr == 0x0200u && s.renderFlagMaskAnd == 0xFF7Fu);
    CHECK(s.currentItem.renderFlags() == 0x020Fu);

    // Slots 43, 44, 45
    s.BaseSetMaterial(0xAABBCC00u, &hooks);
    CHECK(s.currentItem.material() == 0xAABBCC00u && sharedQueue.material() == 0xAABBCC00u);

    s.BaseSetSpecialBitmap(0x11223344u, 3, &hooks);
    CHECK(s.currentItem.specialBitmap(3) == 0x11223344u && sharedQueue.specialBitmap(3) == 0x11223344u);

    s.currentItem.setDepthKey(2.75f);
    s.BaseSetAnimatedSpecialBitmap(0x55667788u, 4, &hooks);
    CHECK(Near(seenDepthKey, 2.75f) && s.currentItem.specialBitmap(4) == 0x55667788u);
    s.BaseSetAnimatedSpecialBitmap(0x99999999u, 4, &hooks);
    CHECK(s.currentItem.specialBitmap(4) == 0u && sharedQueue.specialBitmap(4) == 0u);

    // Slot 60 (0x00652B00): SetDefaultMaterial via handle resolution, then via direct pointer fallback.
    s.BaseSetDefaultMaterial(&hooks);
    CHECK(s.currentItem.material() == 0xDEAD1234u && sharedQueue.material() == 0xDEAD1234u);
    CHECK(backend.setMaterialCalls == 1 && backend.lastMaterial == fakeDefaultMat);

    hooks.defaultMaterialHandle = 0u;
    hooks.defaultMaterial = fakeDefaultMat;
    hooks.defaultMaterialGuestAddr = 0xBEEF5678u;
    s.BaseSetDefaultMaterial(&hooks);
    CHECK(s.currentItem.material() == 0xBEEF5678u && backend.setMaterialCalls == 2 &&
          backend.lastMaterial == fakeDefaultMat);

    // Slot 62 (0x00658940): ReleaseBitmapSlot
    CHECK(s.BaseReleaseBitmapSlot(9u, &hooks) == 0xFFFFu);
    CHECK(backend.releaseSlotCalls == 1 && backend.lastReleasedSlot == 9u);
}

struct MarkRecord
{
    uint32_t handles[64] = {};
    uint32_t count = 0;
};

void OnMarkHandle(uint32_t handle, void*, void* user)
{
    auto* rec = static_cast<MarkRecord*>(user);
    if (rec->count < 64u)
        rec->handles[rec->count++] = handle;
}

void TestBuffersLightingHandlesAndMisc()
{
    static RendererZState s;
    s.InitDefaults();

    // Slots 64..67 (0x007731B0..0x007732B0): DynArray_Z buffer creation, growth across 8-slot boundary, removal.
    BaseCpuBuffer* vbs[9] = {};
    for (int i = 0; i < 9; ++i)
    {
        vbs[i] = s.BaseCreateVertexBuffer(64u * static_cast<uint32_t>(i + 1), BufferPoolManaged | BufferWriteOnly);
        CHECK(vbs[i] != nullptr && vbs[i]->data != nullptr && !vbs[i]->isIndexBuffer);
    }
    CHECK(s.cpuVertexBufferCount() == 9u && s.cpuVertexBufferSpare() == 7u && s.vertexBuffersPtr != 0u);

    BaseCpuBuffer* ib0 = s.BaseCreateIndexBuffer(36u, BufferPoolManaged);
    BaseCpuBuffer* ib1 = s.BaseCreateIndexBuffer(12u, BufferPoolManaged);
    CHECK(ib0 != nullptr && ib0->byteSize == 72u && ib0->isIndexBuffer);
    CHECK(ib1 != nullptr && ib1->byteSize == 24u && ib1->isIndexBuffer);
    CHECK(s.cpuIndexBufferCount() == 2u && s.cpuIndexBufferSpare() == 6u);

    s.BaseDestroyVertexBuffer(vbs[3]);
    CHECK(s.cpuVertexBufferCount() == 8u && s.cpuVertexBufferSpare() == 8u);
    s.BaseDestroyIndexBuffer(ib0);
    s.BaseDestroyIndexBuffer(ib1);
    CHECK(s.cpuIndexBufferCount() == 0u && s.indexBuffersPacked == 0u && s.indexBuffersPtr == 0u);

    s.CleanupBaseResources();
    CHECK(s.vertexBuffersPacked == 0u && s.vertexBuffersPtr == 0u);

    // Slots 71..74, 78..80: environment lighting scale, debug highlight, directional lighting, plane fade.
    s.BaseSetEnvLightingScale(1.5f, 0.5f, 2.0f);
    float es0 = 0, es1 = 0, es2 = 0;
    s.BaseGetEnvLightingScale(&es0, &es1, &es2);
    CHECK(es0 == 1.5f && es1 == 0.5f && es2 == 2.0f);

    s.BaseSetDebugLightingColors(Vec3f{0.1f, 0.2f, 0.3f}, Vec3f{0.4f, 0.5f, 0.6f}, Vec3f{0.7f, 0.8f, 0.9f},
                                 Vec3f{0.25f, 0.5f, 0.75f});
    Vec3f c0 = {0.0f, 0.0f, 0.0f};
    Vec3f c1 = {0.0f, 0.0f, 0.0f};
    s.BaseApplyDebugHighlightColors(&c0, &c1, 0u);
    CHECK(c0.x == 0.0f && c1.x == 0.0f);
    s.BaseApplyDebugHighlightColors(&c0, &c1, 0x20000000u);
    CHECK(Near(c0.x, 0.7f) && Near(c0.y, 0.8f) && Near(c0.z, 0.9f));
    CHECK(Near(c1.x, 0.25f) && Near(c1.y, 0.5f) && Near(c1.z, 0.75f));

    BaseDirLight light = {};
    light.direction = {0.0f, 1.0f, 0.0f};
    light.color = {0.4f, 0.4f, 0.4f};
    light.ambient = {0.2f, 0.2f, 0.2f};
    Vec3f vcol = {0.5f, 1.0f, 2.0f};
    // ndotl = 1.0 -> dir*1.5 + amb*0.5 = 0.6 + 0.1 = 0.7 -> vcol * 0.7 clamped to [0, 1] => (0.35, 0.7, 1.0)
    s.BaseApplyDirectionalLighting(0u, &vcol, Vec3f{0.0f, 1.0f, 0.0f}, light);
    CHECK(Near(vcol.x, 0.35f) && Near(vcol.y, 0.70f) && Near(vcol.z, 1.0f));

    Vec3f vcolOverride = {1.0f, 1.0f, 1.0f};
    // flags & 0x280 != 0 uses lightingColors[0] (0.1,0.2,0.3) + lightingColors[1] (0.4,0.5,0.6) * ndotl(1) = (0.5,0.7,0.9)
    s.BaseApplyDirectionalLighting(0x200u, &vcolOverride, Vec3f{0.0f, 1.0f, 0.0f}, light);
    CHECK(Near(vcolOverride.x, 0.5f) && Near(vcolOverride.y, 0.7f) && Near(vcolOverride.z, 0.9f));

    Vec4f posAlpha = {0.0f, 0.0f, 100.0f, 0.0f};
    s.BaseApplyPlaneFadeAlpha(&posAlpha, Vec4f{0.0f, 0.0f, 1.0f, 27.5f}); // d = 127.5 -> alpha ~ 0.5
    CHECK(Near(posAlpha.w, 0.5f, 1e-3f));
    s.BaseApplyPlaneFadeAlpha(&posAlpha, Vec4f{0.0f, 0.0f, 1.0f, -200.0f}); // d < 0 -> alpha = 1.0
    CHECK(Near(posAlpha.w, 1.0f, 1e-6f));
    s.BaseApplyPlaneFadeAlpha(&posAlpha, Vec4f{0.0f, 0.0f, 1.0f, 300.0f}); // d > 255 -> alpha = 0.0
    CHECK(Near(posAlpha.w, 0.0f, 1e-6f));

    // Slot 77 (0x00650F80): MarkHandles walk across 6 viewports + 40 named target handles.
    ResetHandleTable();
    uint32_t dummyObj = 42;
    const uint32_t liveHandles[7] = {0x1101u, 0x1102u, 0x1103u, 0x1104u, 0x1105u, 0x1106u, 0x1107u};
    for (uint32_t h : liveHandles)
        RegisterHandle(h, &dummyObj);

    s.viewports[0].renderTargetHandle = 0x1101u;
    s.viewports[5].renderTargetHandle = 0x1102u;
    s.shadowSliceTargetHandles[0] = 0x1103u;
    s.cubeMapMaterialHandle = 0x1104u;
    s.gBufferBitmapHandle = 0x1105u;
    s.zBufferMaterialHandle = 0x1106u;
    s.lightBufferBitmapHandle = 0x1107u;
    s.extraTargetBitmapHandle = 0x9999u; // stale / unresolvable handle

    MarkRecord markRec;
    RendererZHooks hooks;
    hooks.resolveHandle = &MockResolveHandle;
    hooks.onMarkHandle = &OnMarkHandle;
    hooks.user = &markRec;

    CHECK(s.BaseMarkHandles(&hooks) == 7u && markRec.count == 7u);
    for (uint32_t i = 0; i < 7u; ++i)
        CHECK(markRec.handles[i] == liveHandles[i]);

    // Debug font glyph UV builder (0x00851ED0).
    FontGlyph glyphs[256];
    BuildDebugFontGlyphTable(glyphs);
    CHECK(glyphs[0].visible == 0 && glyphs[31].visible == 0 && glyphs[255].visible == 0);
    CHECK(glyphs[32].visible == 1 && glyphs[32].advance == 8.0f && glyphs[32].height == 8.0f);
    CHECK(Near(glyphs[32].u0, 0.25f / 128.0f, 1e-6f) && Near(glyphs[32].u1, 8.25f / 128.0f, 1e-6f));
    // 'A' = ASCII 65 -> code 33 -> col 1 (x0=8), row 2 (y0=16)
    CHECK(glyphs['A'].visible == 1 && Near(glyphs['A'].u0, 8.25f / 128.0f, 1e-6f) &&
          Near(glyphs['A'].v0, 16.25f / 128.0f, 1e-6f));

    // Slots 99, 100, 103, 104, 22..25, 28, 29, 40, 63, 68..70, 75..76 + motion-blur 8-tap weights.
    uint32_t vRemap[5] = {};
    uint32_t fRemap[4] = {};
    CHECK(s.BaseOptimizeVertices(nullptr, 2u, 5, false, vRemap) == 5);
    CHECK(s.BaseOptimizeFaces(nullptr, 4, 5u, 0u, fRemap) == 4);
    for (uint32_t i = 0; i < 5u; ++i)
        CHECK(vRemap[i] == i);
    for (uint32_t i = 0; i < 4u; ++i)
        CHECK(fRemap[i] == i);
    CHECK(s.BaseOptimizeVertices(nullptr, 0u, 0, false, vRemap) == 0);

    uint32_t globalFlags = 0x30u;
    s.BaseBeginAviCapture(30, 30, &globalFlags);
    CHECK((s.engineFlags & kEngineFlagAviCapture) != 0u && globalFlags == 0x20u);
    s.BaseEndAviCapture();
    CHECK((s.engineFlags & kEngineFlagAviCapture) == 0u);

    Vec4f clearCol = {};
    RendererZState::BaseSetClearColor(Vec4f{0.2f, 0.4f, 0.6f, 1.0f}, &clearCol);
    CHECK(Near(clearCol.x, 0.2f) && Near(clearCol.z, 0.6f));
    CHECK(s.BaseGetColorCorrectionA() == 0.0f && s.BaseGetColorCorrectionB() == 1.0f &&
          s.BaseGetColorCorrectionC() == 1.0f);
    s.BaseSetMotionBlurScale(18.5f);
    CHECK(s.motionBlurScale == 18.5f);
    s.dummyStateBlockPtr = 0x77770000u;
    s.shaderCompileProgress = 0.75f;
    CHECK(s.BaseEnqueueDrawItem() == -1);
    CHECK(s.BaseAcquireStateBlock(0u) == 0x77770000u);
    CHECK(s.BaseVirtual63() == -1.0f);
    CHECK(s.BaseBuildShaderPrograms(0xFFFFu) == 1.0f);
    CHECK(s.BaseGetShaderCompileProgress() == 0.75f);
    CHECK(s.BaseStartShaderCompileThread(0) && s.BaseVirtual75() == 0 && s.BaseVirtual76(0) == 0.0f);

    float blurTaps[32] = {};
    ComputeMotionBlurTapWeights(blurTaps, s.motionBlurWeightDecrease);
    float weightSum = 0.0f;
    for (int k = 0; k < 8; ++k)
    {
        CHECK(blurTaps[k * 4 + 2] > 0.0f);
        if (k > 0)
            CHECK(blurTaps[k * 4 + 2] < blurTaps[(k - 1) * 4 + 2]);
        weightSum += blurTaps[k * 4 + 2];
    }
    CHECK(Near(weightSum, 1.0f, 1e-5f));
}

// Lightweight mock RendererZBase verifying direct RendererZBase : public Renderer polymorphism,
// target-handle lookup/marking (+0x0FF0..+0x108C), and Virtual102 flag setting (+0x110C).
class MockZBaseRenderer final : public RendererZBase
{
public:
    EngineHandleResolver resolver = nullptr;
    int getCubeMapMaterialCalls = 0;

    void Virtual8(float) override {}
    void Virtual16(float* o0, float* o1, float* o2, float* o3, float* o4) override
    {
        ZState().GetActiveProjectionParamsD3D(o0, o1, o2, o3, o4);
    }
    bool Virtual17(int32_t, float*, float*, float*, float*, float*) override { return false; }
    void SetColorCorrection(float, float, float) override {}
    void SetColorCorrectionA(float) override {}
    void SetColorCorrectionB(float) override {}
    void SetColorCorrectionC(float) override {}
    float GetColorCorrectionA() override { return 0.0f; }
    float GetColorCorrectionB() override { return 1.0f; }
    float GetColorCorrectionC() override { return 1.0f; }
    void SetProjectionMatrix(const Mat4&) override {}
    void SetViewMatrix(const Mat4&) override {}
    void Virtual35(const Mat4&, const Vec3f*) override {}
    void SetObjectMatrixEx(const Mat4&, int32_t) override {}
    void SetObjectMatrix(const Mat4&) override {}
    void Virtual38(const EngineObject*) override {}
    void SetLights(const EngineObject*) override {}
    void* AcquireStateBlock(uint32_t) override { return nullptr; }
    void ReleaseOverlappingStateBlocks(uint32_t) override {}
    void SetMaterial(const EngineMaterial*) override {}
    VertexBuffer* CreateVertexBuffer(uint32_t, uint32_t) override { return nullptr; }
    IndexBuffer* CreateIndexBuffer(uint32_t, uint32_t) override { return nullptr; }
    void DestroyVertexBuffer(VertexBuffer*) override {}
    void DestroyIndexBuffer(IndexBuffer*) override {}
    int32_t OptimizeVertices(const void*, uint32_t, uint32_t, bool, uint32_t*) override { return 0; }
    int32_t OptimizeFaces(void*, uint32_t, uint32_t, uint8_t, uint32_t*) override { return 0; }
    void ReleaseTextureSlot(uint32_t) override {}
    EngineBitmap* GetShadowSliceTarget(int32_t) override { return nullptr; }
    EngineBitmap* GetShadowSliceZBuffer(int32_t) override { return nullptr; }
    EngineObject* Virtual48(int32_t) override
    {
        return (resolver && ZState().shadowSliceMaterialHandles[0])
                   ? static_cast<EngineObject*>(resolver(ZState().shadowSliceMaterialHandles[0]))
                   : nullptr;
    }
    EngineObject* Virtual49(int32_t) override { return Virtual52(); }
    EngineBitmap* GetCubeMapZ(int32_t) override { return nullptr; }
    EngineObject* Virtual51(int32_t index) override
    {
        if (index < 0 || index >= 6 || !resolver || ZState().cubeFaceMaterialHandles[index] == 0u)
            return nullptr;
        return static_cast<EngineObject*>(resolver(ZState().cubeFaceMaterialHandles[index]));
    }
    EngineObject* Virtual52() override
    {
        const void* matObj = (resolver && ZState().cubeMapMaterialHandle)
                                 ? resolver(ZState().cubeMapMaterialHandle)
                                 : nullptr;
        if (!matObj)
            matObj = GetCubeMapMaterial();
        if (!matObj || !resolver)
            return nullptr;
        uint32_t texHandle0 = 0u;
        std::memcpy(&texHandle0, static_cast<const uint8_t*>(matObj) + 0x9Cu, sizeof(texHandle0));
        return texHandle0 ? static_cast<EngineObject*>(resolver(texHandle0)) : nullptr;
    }
    EngineMaterial* GetCubeMapMaterial() override
    {
        ++getCubeMapMaterialCalls;
        return nullptr;
    }
    EngineBitmap* GetGBufferBitmap() override { return nullptr; }
    EngineMaterial* FindGBufferMaterial() override { return nullptr; }
    EngineBitmap* GetZBufferBitmap() override { return nullptr; }
    EngineMaterial* FindZBufferMaterial() override { return nullptr; }
    EngineBitmap* GetLightBufferBitmap() override { return nullptr; }
    EngineMaterial* FindLightBufferMaterial() override { return nullptr; }
    void SetupViewport(int32_t, float) override {}
    void Virtual14(const EngineObject*) override {}
    int32_t EnqueueDrawItem(const void*, uint32_t) override { return -1; }
    void Virtual30() override {}
    int32_t GetQueuedItemCount() override { return 0; }
    void Clear(int32_t, int32_t, int32_t, int32_t, const Vec4f*, float, uint32_t, uint32_t) override {}
    QuadVertexRecord* ReserveRecords(int32_t, int32_t, uint32_t, int32_t) override { return nullptr; }
    void CommitRecords(int32_t) override {}
    void DrawTriangleRecords(const QuadVertexRecord*, const QuadVertexRecord*, const QuadVertexRecord*) override {}
    void DrawStrip2D(const Vec2f*, int32_t, const Vec4f*, float) override {}
    void DrawStripRecords(const QuadVertexRecord*, int32_t, int32_t) override {}
    void DrawStripRecords2(const QuadVertexRecord*, int32_t, int32_t) override {}
    void* Virtual87() override { return nullptr; }
    void DrawLine2D(const Vec2f*, const Vec2f*, const Vec4f*, float) override {}
    void DrawLineProjected(const Vec3f*, const Vec3f*, const Vec4f*, uint8_t, int32_t) override {}
    void DrawCrossMarker(const Vec3f*, const Vec4f*, float, uint8_t) override {}
    int32_t Virtual92(const Vec3f*, int32_t, uint8_t, int32_t, int32_t) override { return 0; }
    void Virtual93(int32_t, int32_t) override {}
    void DrawQuad2D(const Vec2f*, const Vec3f*, const Vec2f*, float, float, uint8_t) override {}
    void DrawQuadRect(const Vec2f*, const Vec2f*, const float*, const float*, const Vec4f*, const Vec4f*, float,
                      uint8_t) override
    {
    }
    void DrawTriangle2D(const Vec2f*, const Vec2f*, const Vec2f*, const Vec4f*, float) override {}
    void DrawFan2D(const Vec2f*, int32_t, const Vec4f*, float) override {}
    void Virtual77() override {}
    void DrawString(const Vec2f*, const char*, const Vec4f*, float, int32_t, uint8_t) override {}
    bool CaptureFrame(uint8_t**, int32_t*, int32_t*, int32_t*, bool) override { return false; }
    void Virtual102(int32_t) override { ZState().engineFlags |= kEngineFlagCaptureShot; }
    bool Initialize(int32_t w, int32_t h, int32_t, bool) override
    {
        InitZStateDefaults();
        ZState().BaseInitResolution(w, h);
        ZState().BaseInitViewports(1);
        ZState().lightingType = 2u;
        return true;
    }
    void Shutdown() override { ZState().CleanupBaseResources(); }
    void Virtual5() override {}
    void RenderAndPresent(float) override {}
    void Virtual11() override {}
    int8_t TrimPools() override { return 0; }
    void Virtual106() override {}
    float BuildShaderPrograms(uint32_t) override { return 1.0f; }
    bool StartShaderCompileThread(int32_t) override { return true; }
    void Virtual113(int32_t) override {}
    int32_t Virtual114() override { return 0; }
};

void TestPolymorphicRendererZBaseTargetsAndVirtual102()
{
    static_assert(std::is_base_of<Renderer, RendererZBase>::value, "RendererZBase must derive from Renderer");
#if UINTPTR_MAX == 0xFFFFFFFFu
    static_assert(sizeof(RendererZBase) == kRendererZSizeBytes, "32-bit RendererZBase must be 0x3200 bytes");
#endif

    MockZBaseRenderer mock;
    Renderer* base = &mock;
    RendererZBase* zbase = &mock;
    CHECK(static_cast<Renderer*>(zbase) == base);
#if UINTPTR_MAX == 0xFFFFFFFFu
    CHECK(reinterpret_cast<uintptr_t>(base) == reinterpret_cast<uintptr_t>(&zbase->ZState()));
#endif

    // Default constructor initialized ZState via InitZStateDefaults().
    CHECK(zbase->ZState().width == 100 && zbase->ZState().height == 100);
    CHECK(zbase->ZState().engineFlags == kEngineFlagDefault);
    CHECK(zbase->ZState().currentItem.kind() == 1u);
    CHECK(zbase->ZState().currentItem.renderFlags() == kQueueItemDefaultRenderFlags);

    // Initialize + lightingType = 2 + Virtual102 sets kEngineFlagCaptureShot (0x800) at +0x110C.
    CHECK(base->Initialize(960, 544, 0, false));
    CHECK(zbase->ZState().width == 960 && zbase->ZState().height == 544);
    CHECK(zbase->ZState().nbViewports == 1 && zbase->ZState().lightingType == 2u);
    CHECK((zbase->ZState().engineFlags & kEngineFlagCaptureShot) == 0u);
    base->Virtual102(0);
    CHECK((zbase->ZState().engineFlags & kEngineFlagCaptureShot) != 0u);
    CHECK((zbase->ZState().engineFlags & kEngineFlagDefault) == kEngineFlagDefault);

    // Back render-target handles (+0x0FF0..+0x108C) with TargetBitmap & 0xC0 EngineMaterial records.
    ResetHandleTable();
    mock.resolver = &MockResolveHandle;

    TargetBitmap shadowTarget = {};
    shadowTarget.resourceId = 7u;
    shadowTarget.width = 512;
    shadowTarget.height = 2048;
    shadowTarget.formatA = shadowTarget.formatB = 0x14;
    shadowTarget.target = kTargetShadowAtlas;

    TargetBitmap shadowZ = {};
    shadowZ.resourceId = static_cast<uint16_t>(0x8000u | static_cast<uint32_t>(kTargetShadowAtlas));
    shadowZ.width = 512;
    shadowZ.height = 2048;
    shadowZ.formatA = shadowZ.formatB = 0x19;
    shadowZ.target = kTargetShadowAtlas;

    TargetBitmap cubeBitmap = {};
    cubeBitmap.resourceId = 11u;
    cubeBitmap.width = 128;
    cubeBitmap.height = 128;

    constexpr uint32_t kHShadowBm = 0x7F000100u;
    constexpr uint32_t kHShadowMat = 0x7F000101u;
    constexpr uint32_t kHShadowZ = 0x7F000102u;
    constexpr uint32_t kHCubeBm = 0x7F000103u;
    constexpr uint32_t kHCubeMat = 0x7F000104u;
    constexpr uint32_t kHCubeFace2Mat = 0x7F000105u;

    alignas(16) uint8_t shadowMat[0xC0] = {};
    alignas(16) uint8_t cubeMat[0xC0] = {};
    alignas(16) uint8_t cubeFace2Mat[0xC0] = {};
    std::memcpy(shadowMat + 0x9Cu, &kHShadowBm, 4);
    std::memcpy(cubeMat + 0x9Cu, &kHCubeBm, 4);

    RegisterHandle(kHShadowBm, &shadowTarget);
    RegisterHandle(kHShadowMat, shadowMat);
    RegisterHandle(kHShadowZ, &shadowZ);
    RegisterHandle(kHCubeBm, &cubeBitmap);
    RegisterHandle(kHCubeMat, cubeMat);
    RegisterHandle(kHCubeFace2Mat, cubeFace2Mat);

    // Unset handles return nullptr without crashing; Virtual52 falls back to GetCubeMapMaterial when unset.
    CHECK(base->Virtual48(0) == nullptr);
    CHECK(base->Virtual51(2) == nullptr);
    CHECK(base->Virtual51(-1) == nullptr && base->Virtual51(6) == nullptr);
    CHECK(base->Virtual49(0) == nullptr && mock.getCubeMapMaterialCalls == 1);

    // Register handles at +0x0FF0..+0x103F and verify lookups + BaseMarkHandles walk.
    RendererZState& zs = zbase->ZState();
    zs.shadowSliceMaterialHandles[0] = kHShadowMat;
    zs.shadowSliceTargetHandles[0] = kHShadowBm;
    zs.shadowSliceZBufferHandles[0] = kHShadowZ;
    zs.cubeMapMaterialHandle = kHCubeMat;
    zs.cubeMapBitmapHandle = kHCubeBm;
    zs.cubeFaceMaterialHandles[2] = kHCubeFace2Mat;

    CHECK(base->Virtual48(0) == reinterpret_cast<EngineObject*>(shadowMat));
    CHECK(base->Virtual51(2) == reinterpret_cast<EngineObject*>(cubeFace2Mat));
    CHECK(base->Virtual51(0) == nullptr);
    const int callsBefore = mock.getCubeMapMaterialCalls;
    CHECK(base->Virtual49(0) == reinterpret_cast<EngineObject*>(&cubeBitmap));
    CHECK(base->Virtual52() == reinterpret_cast<EngineObject*>(&cubeBitmap));
    CHECK(mock.getCubeMapMaterialCalls == callsBefore); // resolved via ZState().cubeMapMaterialHandle without stubbing

    MarkRecord markRec;
    RendererZHooks hooks;
    hooks.backend = base;
    hooks.resolveHandle = &MockResolveHandle;
    hooks.onMarkHandle = &OnMarkHandle;
    hooks.user = &markRec;

    const uint32_t marked = zs.BaseMarkHandles(&hooks);
    CHECK(marked == 6u && markRec.count == 6u);
    CHECK(markRec.handles[0] == kHShadowMat);
    CHECK(markRec.handles[1] == kHShadowBm);
    CHECK(markRec.handles[2] == kHShadowZ);
    CHECK(markRec.handles[3] == kHCubeMat);
    CHECK(markRec.handles[4] == kHCubeBm);
    CHECK(markRec.handles[5] == kHCubeFace2Mat);

    // Verify CleanupBaseResources via Shutdown().
    BaseCpuBuffer* vb = zs.BaseCreateVertexBuffer(128u, BufferPoolManaged);
    CHECK(vb != nullptr && zs.cpuVertexBufferCount() == 1u);
    base->Shutdown();
    CHECK(zs.cpuVertexBufferCount() == 0u && zs.vertexBuffersPtr == 0u);
}

} // namespace

int main()
{
    TestLayoutAndOffsets();
    TestConstructorDefaults();
    TestResolutionViewportsAndFrustum();
    TestSetupViewportDrawLoopAndPreRender();
    TestMaterialsBitmapsAndDefaultMaterial();
    TestBuffersLightingHandlesAndMisc();
    TestPolymorphicRendererZBaseTargetsAndVirtual102();
    std::printf("renderer_z_base_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
