// Off-screen render targets, the shadow atlas, scenes per target, the viewport transform and the target getters.
// The first part (RenderTarget / CreateRenderTarget) is a helper of its own; the target table starts after it.
// See docs/BACKEND.md.
#include <cmath>
#include <utility>
#include <string.h>

#include "fuelgx/load_turn.h"
#include "gxm_targets_internal.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "gxm_shader_build.h"

namespace fuelgx
{
namespace gxm
{

bool CreateRenderTarget(RenderTarget& t, uint32_t w, uint32_t h, uint32_t gxmColorFormat, uint32_t gxmTexFormat,
                        uint32_t bytesPerPixel)
{
    t = RenderTarget();
    t.width = w;
    t.height = h;
    // Linear layout, as in the smoke test's off-screen target (the stride must be a multiple of 8 pixels).
    const uint32_t stride = (w + 7u) & ~7u;
    if (!GpuBlockAlloc(t.mem, FUELGX_MEM_CDRAM, stride * h * bytesPerPixel, 256, SCE_GXM_MEMORY_ATTRIB_RW))
        return false;
    SceGxmRenderTargetParams rp;
    memset(&rp, 0, sizeof(rp));
    rp.width = w;
    rp.height = h;
    rp.scenesPerFrame = 1;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rp.driverMemBlock = -1;
    int r = sceGxmCreateRenderTarget(&rp, &t.rt);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmCreateRenderTarget(%ux%u) -> 0x%08X\n", w, h, (unsigned)r);
        GpuBlockFree(t.mem);
        return false;
    }
    r = sceGxmColorSurfaceInit(&t.surface, (SceGxmColorFormat)gxmColorFormat, SCE_GXM_COLOR_SURFACE_LINEAR,
                               SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, w, h, stride,
                               t.mem.base);
    if (r >= 0)
        r = sceGxmTextureInitLinear(&t.texture, t.mem.base, (SceGxmTextureFormat)gxmTexFormat, w, h, 0);
    if (r < 0)
    {
        FUELGX_LOG("FAIL render target surface/texture init (%ux%u) -> 0x%08X\n", w, h, (unsigned)r);
        sceGxmDestroyRenderTarget(t.rt);
        GpuBlockFree(t.mem);
        t = RenderTarget();
        return false;
    }
    t.valid = true;
    return true;
}

void DestroyRenderTarget(RenderTarget& t)
{
    if (t.rt)
        sceGxmDestroyRenderTarget(t.rt);
    GpuBlockFree(t.mem);
    t = RenderTarget();
}

} // namespace gxm
} // namespace fuelgx


// =========================================================================================================
// Target table
// =========================================================================================================
namespace fuelgx
{
namespace gxm
{

TargetTable g_tt;

namespace
{

inline uint32_t AlignUp(uint32_t x, uint32_t a) { return (x + a - 1) & ~(a - 1); }

struct SurfaceFormat
{
    uint32_t col, tex, bytesPerPixel;
    SceGxmOutputRegisterSize regSize;
};

bool FormatOf(TargetColorFormat f, SurfaceFormat* o)
{
    switch (f)
    {
    case TargetColorFormat::U8U8U8U8:
        *o = {kColU8U8U8U8_ARGB, kTexU8U8U8U8_ARGB, 4, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT};
        return true;
    case TargetColorFormat::F32_R:
        *o = {kColF32_R, kTexF32_111R, 4, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT};
        return true;
    case TargetColorFormat::F16x4:
        *o = {kColF16F16F16F16_ABGR, kTexF16F16F16F16_ABGR, 8, SCE_GXM_OUTPUT_REGISTER_SIZE_64BIT};
        return true;
    case TargetColorFormat::U16_R:
        *o = {SCE_GXM_COLOR_FORMAT_U16_R, SCE_GXM_TEXTURE_FORMAT_U16_111R, 2, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT};
        return true;
    case TargetColorFormat::F16_R:
        *o = {SCE_GXM_COLOR_FORMAT_F16_R, SCE_GXM_TEXTURE_FORMAT_F16_111R, 2, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT};
        return true;
    default:
        return false;
    }
}

// One SceGxmRenderTarget per distinct size (docs/RENDER_GRAPH.md 2.1). scenesPerFrame is the expected scene count per
// frame; kScenesPerFrame is a guess (the header gives only the range [1, SCE_GXM_MAX_SCENES_PER_RENDERTARGET]).
constexpr uint16_t kScenesPerFrame = 8;

SceGxmRenderTarget* GetRt(uint32_t w, uint32_t h)
{
    RtEntry* freeEntry = nullptr;
    for (RtEntry& e : g_tt.rts)
    {
        if (e.rt && e.w == w && e.h == h)
            return e.rt;
        if (!e.rt && !freeEntry)
            freeEntry = &e;
    }
    if (!freeEntry)
    {
        FUELGX_LOG("FAIL render target cache full (%ux%u)\n", w, h);
        return nullptr;
    }
    SceGxmRenderTargetParams rp;
    memset(&rp, 0, sizeof(rp));
    rp.width = (uint16_t)w;
    rp.height = (uint16_t)h;
    rp.scenesPerFrame = kScenesPerFrame;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rp.driverMemBlock = -1;
    unsigned drv = 0;
    if (sceGxmGetRenderTargetMemSize(&rp, &drv) >= 0)
        FUELGX_LOG("render target %ux%u: driver memory %u bytes\n", w, h, drv);
    int r = sceGxmCreateRenderTarget(&rp, &freeEntry->rt);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmCreateRenderTarget(%ux%u) -> 0x%08X\n", w, h, (unsigned)r);
        freeEntry->rt = nullptr;
        return nullptr;
    }
    freeEntry->w = w;
    freeEntry->h = h;
    return freeEntry->rt;
}

// A texture slot for the colour surface. The slot is made with the public CreateTextureSlot (a 4 x 4 dummy, 64 bytes) and
// its texture is then re-pointed at the target's memory through the slot table's own update function
// (TextureSlotInitLinearStrided). ReleaseTextureSlot later frees only the dummy block.
uint16_t MakeSlot(const void* mem, uint32_t texFormat, uint32_t w, uint32_t h, uint32_t strideBytes,
                  SceGxmColorSurfaceType surfType = SCE_GXM_COLOR_SURFACE_LINEAR)
{
    TextureCreateDesc d;
    d.engineFormat = 12;
    d.width = d.height = 4;
    const uint16_t slot = CreateTextureSlot(d);
    if (slot == kNoTextureSlot)
        return kNoTextureSlot;
    int r = -1;
    if (surfType == SCE_GXM_COLOR_SURFACE_SWIZZLED)
        r = TextureSlotInitSwizzled(slot, mem, texFormat, w, h);
    else if (surfType == SCE_GXM_COLOR_SURFACE_TILED)
        r = TextureSlotInitTiled(slot, mem, texFormat, w, h);
    else
        r = TextureSlotInitLinearStrided(slot, mem, texFormat, w, h, strideBytes);
    if (r < 0)
    {
        FUELGX_LOG("FAIL texture of target %ux%u (type 0x%X) -> 0x%08X\n", w, h, (unsigned)surfType, (unsigned)r);
        g_tt.owner->ReleaseTextureSlot(slot);
        return kNoTextureSlot;
    }
    return slot;
}

// Shadow atlas layout/format (perf.cfg "set shadowatlas N"):
// 0=linear F32_R, 1=swizzled F32_R (default: faster SGX543 tile/PCF sampling), 2=tiled F32_R, 3=swizzled U16_R, 4=swizzled F16_R, 5=tiled S8D24 depth
tune::Tunable g_shadowAtlas("shadowatlas", 1);

bool BuildTargetImpl(Target& t, const char* name, uint32_t w, uint32_t h, TargetColorFormat color, bool depth)
{
    const bool wasLazy = t.lazy;
    const bool isShadow = (&t == &g_tt.t[kTargetShadowAtlas]);
    const int saMode = isShadow ? g_shadowAtlas.get() : 0;
    SceGxmColorSurfaceType surfType = SCE_GXM_COLOR_SURFACE_LINEAR;
    if (saMode == 1)
        surfType = SCE_GXM_COLOR_SURFACE_SWIZZLED;
    else if (saMode == 2)
        surfType = SCE_GXM_COLOR_SURFACE_TILED;
    else if (saMode == 3)
    {
        color = TargetColorFormat::U16_R;
        surfType = SCE_GXM_COLOR_SURFACE_SWIZZLED;
    }
    else if (saMode == 4)
    {
        color = TargetColorFormat::F16_R;
        surfType = SCE_GXM_COLOR_SURFACE_SWIZZLED;
    }
    else if (saMode == 5)
    {
        color = TargetColorFormat::None;
    }
    t = Target();
    t.lazy = wasLazy;
    t.name = name;
    t.width = w;
    t.height = h;
    t.color = color;
    t.hasDepth = depth;
    t.rt = GetRt(w, h);
    if (!t.rt)
        return false;
    SurfaceFormat f;
    if (color != TargetColorFormat::None)
    {
        if (!FormatOf(color, &f))
            return false;
        const uint32_t strideAlign = surfType == SCE_GXM_COLOR_SURFACE_TILED ? 32u : 8u;
        t.cstridePixels = AlignUp(w, strideAlign);
        const uint32_t memRows = surfType == SCE_GXM_COLOR_SURFACE_TILED ? AlignUp(h, 32u) : h;
        if (!GpuBlockAlloc(t.cmem, FUELGX_MEM_CDRAM, t.cstridePixels * memRows * f.bytesPerPixel, 256,
                           SCE_GXM_MEMORY_ATTRIB_RW))
            return false;
        int r = sceGxmColorSurfaceInit(&t.cs, (SceGxmColorFormat)f.col, surfType, SCE_GXM_COLOR_SURFACE_SCALE_NONE,
                                       f.regSize, w, h, t.cstridePixels, t.cmem.base);
        if (r < 0)
        {
            FUELGX_LOG("FAIL sceGxmColorSurfaceInit(%s %ux%u mode=%d) -> 0x%08X\n", name, w, h, saMode, (unsigned)r);
            GpuBlockFree(t.cmem);
            return false;
        }
        t.slot = MakeSlot(t.cmem.base, f.tex, w, h, t.cstridePixels * f.bytesPerPixel, surfType);
    }
    if (depth)
    {
        const uint32_t stride = AlignUp(w, 64), rows = AlignUp(h, 64); // as the display depth surface (gxm_device.cpp)
        if (!GpuBlockAlloc(t.dmem, FUELGX_MEM_CDRAM, 4 * stride * rows, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW))
            return false;
        int r = sceGxmDepthStencilSurfaceInit(&t.ds, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                              SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, stride, t.dmem.base, nullptr);
        if (r < 0)
        {
            FUELGX_LOG("FAIL sceGxmDepthStencilSurfaceInit(%s %ux%u) -> 0x%08X\n", name, w, h, (unsigned)r);
            GpuBlockFree(t.dmem);
            return false;
        }
        if (saMode == 5)
            t.slot = MakeSlot(t.dmem.base, SCE_GXM_TEXTURE_FORMAT_X8U24_SD, w, h, stride * 4u,
                              SCE_GXM_COLOR_SURFACE_TILED);
    }
    t.used = true;
    FUELGX_LOG("target %-22s %4ux%-4u mode=%d colour %7u B depth %7u B slot %u\n", name, w, h, saMode,
               (unsigned)t.cmem.size, (unsigned)t.dmem.size, (unsigned)t.slot);
    return true;
}

void FreeTarget(Target& t);

bool BuildTarget(Target& t, const char* name, uint32_t w, uint32_t h, TargetColorFormat color, bool depth)
{
    if (BuildTargetImpl(t, name, w, h, color, depth))
        return true;
    FreeTarget(t); // releases what the failed attempt allocated
    return false;
}

void FreeTarget(Target& t)
{
    const uint16_t ownedSlot = t.slot;
    t.used = false;
    t.slot = kNoTextureSlot;
    if (ownedSlot != kNoTextureSlot && g_tt.owner)
        g_tt.owner->ReleaseTextureSlot(ownedSlot);
    GpuBlockFree(t.cmem);
    GpuBlockFree(t.dmem);
    const bool lazy = t.lazy;
    t = Target();
    t.lazy = lazy;
}

} // namespace

bool TargetsInit(GxmRenderer* owner, FuelgxDevice* dev)
{
    g_tt = TargetTable();
    g_tt.owner = owner;
    g_tt.dev = dev;
    g_tt.ctx = dev->ctx;

    // T01 + T02: the display buffers and the display depth surface belong to the device (gxm_device.cpp). Scenes on them
    // use a render target of their own here (scenesPerFrame = kScenesPerFrame), not the device's one-scene target.
    Target& bb = g_tt.t[kTargetBackBuffer];
    bb.used = true;
    bb.name = "T01 back buffer";
    bb.width = FUELGX_SCREEN_W;
    bb.height = FUELGX_SCREEN_H;
    bb.color = TargetColorFormat::U8U8U8U8;
    bb.hasDepth = dev->hasDepth != 0;
    bb.rt = GetRt(bb.width, bb.height);
    if (!bb.rt)
        return false;

    g_tt.t[kTargetShadowAtlas].lazy = true; // created by the getter / first scene, as in the original

    struct Row
    {
        TargetHandle id;
        const char* name;
        uint32_t w, h;
        TargetColorFormat color;
    };
    // The scene is linear HDR (sky up to 18, sun disc over 1000), as the retail A16B16G16R16F targets.
    static const Row kRows[] = {
        {kTargetMain, "T03 RenderTarget", 960, 544, TargetColorFormat::F16x4},
        {kTargetScreenCopy, "T04 ScreenCopy", 960, 544, TargetColorFormat::F16x4},
        {kTargetShrunkCopy, "T05 ShrunkCopy", kBloomSize, kBloomSize, TargetColorFormat::F16x4},
        {kTargetBloomA, "T11 work A", kBloomSize, kBloomSize, TargetColorFormat::U8U8U8U8},
        {kTargetBloomB, "T11 work B", kBloomSize, kBloomSize, TargetColorFormat::U8U8U8U8},
    };
    for (const Row& r : kRows)
        if (!BuildTarget(g_tt.t[r.id], r.name, r.w, r.h, r.color, false))
            FUELGX_LOG("init: target %s NOT created (non-fatal)\n", r.name);
    FUELGX_LOG("init: targets ready, %u bytes of target memory (CDRAM blocks)\n", (unsigned)TargetMemoryBytes());
    return true;
}

void TargetsTerm()
{
    ClearInternalTargetHandles();
    if (!g_tt.owner)
        return;
    if (g_tt.depthSlot != kNoTextureSlot)
        g_tt.owner->ReleaseTextureSlot(g_tt.depthSlot);
    for (const uint16_t slot : g_tt.fbSlot)
        if (slot != kNoTextureSlot)
            g_tt.owner->ReleaseTextureSlot(slot);
    if (g_tt.spareSlot != kNoTextureSlot)
        g_tt.owner->ReleaseTextureSlot(g_tt.spareSlot);
    for (uint32_t i = 0; i < kMaxTargets; ++i)
        if (g_tt.t[i].used && i != (uint32_t)kTargetBackBuffer)
            FreeTarget(g_tt.t[i]);
    for (RtEntry& e : g_tt.rts)
        if (e.rt)
            sceGxmDestroyRenderTarget(e.rt);
    g_tt = TargetTable();
}

bool EnsureTarget(TargetHandle h)
{
    if (h < 0 || h >= (TargetHandle)kMaxTargets || !g_tt.owner)
        return false;
    Target& t = g_tt.t[h];
    if (t.used)
        return true;
    if (h == kTargetShadowAtlas && t.lazy)
        return BuildTarget(t, "T15/T16 shadow atlas", kShadowAtlasWidth, kShadowAtlasHeight, TargetColorFormat::F32_R, true);
    return false;
}

namespace
{
// Percent of the screen in each direction that the picture is drawn with, and the mip bias in hundredths on top of the game's.
// The display controller takes 960x544, 720x408, 640x368 and 480x272 (psp2common/display.h).
tune::Tunable g_renderScale("renderscale", 100);
tune::Tunable g_renderLod("renderlod", 0);
} // namespace

float ExtraLodBias() { return kExtraLodBias + 0.01f * static_cast<float>(g_renderLod.get()); }

uint32_t RenderWidth()
{
    const FuelgxDevice* d = g_tt.dev;
    return d ? d->cbd[d->back].width : 0u;
}

bool RenderScaled()
{
    const FuelgxDevice* d = g_tt.dev;
    return d && d->cbd[d->back].width != FUELGX_SCREEN_W;
}

// The size of this frame's picture, chosen when it is first drawn into: until then the buffer keeps the size of the picture in
// it, which the exposure is measured from.
static void ChooseBackBufferSize()
{
    FuelgxDevice* d = g_tt.dev;
    if (d->sized)
        return;
    d->sized = 1;
    const int scale = g_renderScale.get();
    const bool small = scale <= 67, middle = !small && scale <= 75;
    const uint16_t w = small ? 640 : middle ? 720 : FUELGX_SCREEN_W, h = small ? 368 : middle ? 408 : FUELGX_SCREEN_H;
    static uint16_t last = FUELGX_SCREEN_W;
    if (w != last)
        FUELGX_LOG("RENDERSCALE %ux%u\n", (unsigned)w, (unsigned)h);
    last = w;
    d->cbd[d->back].width = w;
    d->cbd[d->back].height = h;
}

// 1: the tiles below the redrawn slices are left out of the scene of the shadow atlas, and of its blurred copy. Without it the
// GPU loads and stores them all.
static tune::Tunable g_shadowRegion("shadowregion", 0);
static uint32_t g_sceneRows = 0u;
void SetSceneRows(uint32_t rows) { g_sceneRows = rows; }

int SceneBegin(Target& t, uint32_t flags, float bgDepth, uint8_t bgStencil)
{
    const bool back = &t == &g_tt.t[kTargetBackBuffer];
    // kTargetMain (T03) is 960x544 and never open simultaneously with kTargetBackBuffer (T01), so sharing the
    // display S8D24 depth-stencil surface gives 3D scene-copy draws full depth + stencil at 0 extra CDRAM bytes.
    const bool shareMainDepth = (&t == &g_tt.t[kTargetMain] && !t.hasDepth && g_tt.dev->hasDepth);
    const bool world = back && g_tt.worldStep >= 0;
    SceGxmDepthStencilSurface* ds = world ? &g_tt.world.ds[g_tt.worldStep]
                                    : (back || shareMainDepth) ? (g_tt.dev->hasDepth ? &g_tt.dev->depth : nullptr)
                                                               : (t.hasDepth ? &t.ds : nullptr);
    if (world && g_tt.worldDepthStored)
        flags |= kSceneDepthForceStore;
    if (g_tt.uiNeedsSceneDepth)
    {
        if (&t == &g_tt.t[kTargetMain])
        {
            flags |= kSceneDepthForceStore;
            g_tt.mainBegunThisFrame = true;
        }
        else if (back && g_tt.mainBegunThisFrame)
            flags |= kSceneDepthForceLoad | kSceneDepthForceStore;
    }
    if (ds)
    {
        if (&t == &g_tt.t[kTargetShadowAtlas] && g_shadowAtlas.get() == 5)
            flags |= kSceneDepthForceLoad | kSceneDepthForceStore;
        // Graph rule (docs/RENDER_GRAPH.md 2.2): depth starts at the background value and is neither loaded nor stored,
        // unless the caller says a later scene reads it (force store) or this scene resumes one (force load).
        sceGxmDepthStencilSurfaceSetBackgroundDepth(ds, bgDepth);
        sceGxmDepthStencilSurfaceSetBackgroundStencil(ds, bgStencil);
        sceGxmDepthStencilSurfaceSetForceLoadMode(ds, (flags & kSceneDepthForceLoad) ? SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_ENABLED
                                                                                       : SCE_GXM_DEPTH_STENCIL_FORCE_LOAD_DISABLED);
        sceGxmDepthStencilSurfaceSetForceStoreMode(ds, (flags & kSceneDepthForceStore) ? SCE_GXM_DEPTH_STENCIL_FORCE_STORE_ENABLED
                                                                                         : SCE_GXM_DEPTH_STENCIL_FORCE_STORE_DISABLED);
    }
    int r;
    gameshader::PixelCountBeforeScene(g_tt.ctx);
    perf::Mark(perf::kSecQueue);
    if (world)
    {
        const int s = g_tt.worldStep;
        SceGxmValidRegion part;
        part.xMax = autores::kWidth[s] - 1u;
        part.yMax = autores::kHeight[s] - 1u;
        r = sceGxmBeginScene(g_tt.ctx, 0, g_tt.world.rt[s], &part, nullptr, nullptr, &g_tt.world.cs[g_tt.worldBuffer][s], ds);
    }
    else if (back)
    {
        FuelgxDevice* d = g_tt.dev;
        ChooseBackBufferSize();
        SceGxmValidRegion part;
        part.xMax = d->cbd[d->back].width - 1u;
        part.yMax = d->cbd[d->back].height - 1u;
        r = sceGxmBeginScene(g_tt.ctx, 0, t.rt, &part, nullptr, d->sync[d->back], &d->surf[d->back], ds);
    }
    else
    {
        SceGxmValidRegion part;
        part.xMax = t.width - 1u;
        part.yMax = std::min<uint32_t>(g_sceneRows, t.height) - 1u;
        const bool some = g_shadowRegion.get() > 0 && g_sceneRows > 0u;
        g_sceneRows = 0u;
        r = sceGxmBeginScene(g_tt.ctx, 0, t.rt, some ? &part : nullptr, nullptr, nullptr, t.color != TargetColorFormat::None ? &t.cs : nullptr,
                             ds);
    }
    perf::Mark(perf::kSecScene);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmBeginScene(%s) -> 0x%08X\n", t.name, (unsigned)r);
    return r;
}

// Test switch, not in a preset: the vertices of the picture go to the GPU every N draws and not all at the end of the scene, so
// they can be through while the rest is still being given. 0: off.
static tune::Tunable g_midFlush("midflush", 0);

void FlushVertices()
{
    static uint32_t since = 0u;
    if (g_midFlush.get() <= 0 || g_tt.active != static_cast<int>(kTargetBackBuffer) ||
        ++since < static_cast<uint32_t>(g_midFlush.get()))
        return;
    since = 0u;
    perf::SceneStartsNow();
    const int r = sceGxmMidSceneFlush(g_tt.ctx, SCE_GXM_MIDSCENE_PRESERVE_DEFAULT_UNIFORM_BUFFERS, nullptr, nullptr);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmMidSceneFlush -> 0x%08X\n", (unsigned)r);
}

int SceneEnd(Target& t)
{
    perf::Mark(perf::kSecQueue);
    const bool back = &t == &g_tt.t[kTargetBackBuffer], world = back && g_tt.worldStep >= 0;
    // The display scene waits for its buffer to leave the screen: the GPU clock leaves that wait out.
    const SceGxmNotification* const pixels = perf::SceneNotification(
        world ? "world" : t.name, back && !world ? g_tt.dev->fb[g_tt.dev->back] : nullptr);
    int r = sceGxmEndScene(g_tt.ctx, pixels ? perf::SceneVertexNotification() : nullptr, pixels);
    perf::Mark(perf::kSecScene);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmEndScene(%s) -> 0x%08X\n", t.name, (unsigned)r);
    return r;
}

// Viewport transform, D3D semantics on GXM. D3D: the NDC square [-1,1] maps to the rectangle (x, y, w, h) of the target,
// y down in the target and up in NDC, depth to [MinZ, MaxZ] (0x00826D80 ViewportConstant_Z: SetViewport({x, y, w, h,
// 0, 1})). GXM: screen = offset + scale * ndc, so xScale = w/2, xOffset = x + w/2, yScale = -h/2 (negative: NDC +y is the
// top row), yOffset = y + h/2, z offset / scale from gxm::ViewportDepthTransform (depends on the clip fix-up). The signs were checked
// with samples/backend_targets.
void ApplyViewportToScene(const Target& t, const ViewportRecord& v)
{
    SceGxmContext* ctx = g_tt.ctx;
    int32_t x = v.x, y = v.y, w = v.w, h = v.h;
    if ((v.flags & kViewportRenderToTarget) && v.target != kNoTarget)
    {
        x = 0; // 0x00843100: a viewport with a target of its own starts at the origin of that target
        y = 0;
    }
    if (w <= 0 || h <= 0)
    {
        x = y = 0;
        w = (int32_t)t.width;
        h = (int32_t)t.height;
    }
    if (x < 0) { w += x; x = 0; }
    if (y < 0) { h += y; y = 0; }
    if (x + w > (int32_t)t.width) w = (int32_t)t.width - x;
    if (y + h > (int32_t)t.height) h = (int32_t)t.height - y;
    if (w < 1) w = 1;
    if (h < 1) h = 1;
    if (x >= (int32_t)t.width) x = (int32_t)t.width - 1;
    if (y >= (int32_t)t.height) y = (int32_t)t.height - 1;

    float zOffset, zScale;
    gxm::ViewportDepthTransform(v.minZ, v.maxZ, &zOffset, &zScale); // follows the clip fix-up (z' = 2z - w: 0.5 / 0.5)
    // Everything is laid out for the screen; a smaller picture (renderscale) shrinks it here, on its way into the buffer.
    float sx = 1.0f, sy = 1.0f;
    if (&t == &g_tt.t[kTargetBackBuffer] && g_tt.worldStep >= 0)
    {
        sx = static_cast<float>(autores::kWidth[g_tt.worldStep]) / FUELGX_SCREEN_W;
        sy = static_cast<float>(autores::kHeight[g_tt.worldStep]) / FUELGX_SCREEN_H;
    }
    else if (&t == &g_tt.t[kTargetBackBuffer])
    {
        ChooseBackBufferSize();
        const FuelgxDisplayCbData& part = g_tt.dev->cbd[g_tt.dev->back];
        sx = static_cast<float>(part.width) / FUELGX_SCREEN_W;
        sy = static_cast<float>(part.height) / FUELGX_SCREEN_H;
    }
    sceGxmSetViewportEnable(ctx, SCE_GXM_VIEWPORT_ENABLED);
    sceGxmSetViewport(ctx, ((float)x + (float)w * 0.5f) * sx, (float)w * 0.5f * sx, ((float)y + (float)h * 0.5f) * sy,
                      -(float)h * 0.5f * sy, zOffset, zScale);

    int32_t x0 = x, y0 = y, x1 = x + w - 1, y1 = y + h - 1;
    if (v.scissorW > 0 && v.scissorH > 0)
    {
        if (v.scissorX > x0) x0 = v.scissorX;
        if (v.scissorY > y0) y0 = v.scissorY;
        if (v.scissorX + v.scissorW - 1 < x1) x1 = v.scissorX + v.scissorW - 1;
        if (v.scissorY + v.scissorH - 1 < y1) y1 = v.scissorY + v.scissorH - 1;
        if (x1 < x0) x1 = x0;
        if (y1 < y0) y1 = y0;
    }
    sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, (unsigned)(x0 * sx), (unsigned)(y0 * sy),
                        (unsigned)std::ceil((x1 + 1) * sx) - 1u, (unsigned)std::ceil((y1 + 1) * sy) - 1u);
}

namespace
{
// Surfaces and texture slots of one size over the shared blocks.
bool MakeWorldStep(int s)
{
    WorldSurfaces& w = g_tt.world;
    const uint32_t width = autores::kWidth[s], height = autores::kHeight[s];
    w.rt[s] = GetRt(width, height);
    if (!w.rt[s])
    {
        FUELGX_LOG("FAIL world surfaces %ux%u: no render target, not tried again before the next load\n", (unsigned)width, (unsigned)height);
        return false;
    }
    const int c = sceGxmColorSurfaceInit(&w.cs[0][s], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                         SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, width,
                                         height, width, w.color[0].base);
    const int d = sceGxmDepthStencilSurfaceInit(&w.ds[s], SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                                SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, AlignUp(width, 32), w.depth.base,
                                                nullptr);
    w.colorSlot[0][s] = MakeSlot(w.color[0].base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, 4u * width);
    w.depthSlot[s] = MakeSlot(w.depth.base, SCE_GXM_TEXTURE_FORMAT_X8U24_SD, width, height, 4u * AlignUp(width, 32),
                              SCE_GXM_COLOR_SURFACE_TILED);
    if (c < 0 || d < 0 || w.colorSlot[0][s] == kNoTextureSlot || w.depthSlot[s] == kNoTextureSlot)
    {
        FUELGX_LOG("FAIL world surfaces %ux%u (0x%08X 0x%08X)\n", (unsigned)width, (unsigned)height, (unsigned)c, (unsigned)d);
        return false;
    }
    FUELGX_LOG("world surfaces %ux%u ready\n", (unsigned)width, (unsigned)height);
    return true;
}

// The memory of the world surfaces, and the sizes down to `lowestStep` (at least the three usual ones). A size that
// cannot be made leaves the larger ones in use.
bool EnsureWorld(int lowestStep)
{
    WorldSurfaces& w = g_tt.world;
    if (!w.tried)
    {
        w.tried = true;
        for (int b = 0; b < 2; ++b)
            for (uint16_t& slot : w.colorSlot[b])
                slot = kNoTextureSlot;
        for (uint16_t& slot : w.depthSlot)
            slot = kNoTextureSlot;
        const uint32_t colorBytes = 4u * FUELGX_SCREEN_W * FUELGX_SCREEN_H, depthBytes = 4u * 960u * 576u;
        if (!g_tt.dev || !g_tt.dev->hasDepth ||
            !GpuBlockAlloc(w.color[0], FUELGX_MEM_CDRAM, colorBytes, 256, SCE_GXM_MEMORY_ATTRIB_RW) ||
            !GpuBlockAlloc(w.depth, FUELGX_MEM_CDRAM, depthBytes, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW))
        {
            FUELGX_LOG("FAIL memory of the world surfaces: the picture stays at full size\n");
            return false;
        }
        memset(w.color[0].base, 0, colorBytes);
        memset(w.depth.base, 0, depthBytes);
        FUELGX_LOG("world surfaces: %u B colour, %u B depth\n", (unsigned)colorBytes, (unsigned)depthBytes);
        w.ready = true;
    }
    if (!w.ready)
        return false;
    const int need = std::max(lowestStep, autores::kUsualLowest);
    while (w.steps <= need && w.steps <= w.most)
    {
        if (!MakeWorldStep(w.steps))
        {
            w.ready = w.steps > autores::kUsualLowest;
            w.most = w.steps - 1;
            break;
        }
        ++w.steps;
    }
    return w.ready;
}

// The second colour block, made when a splash first needs it, with a surface of every size made so far.
bool EnsureWorldCopy()
{
    WorldSurfaces& w = g_tt.world;
    if (!w.color[1].base)
    {
        const uint32_t bytes = 4u * FUELGX_SCREEN_W * FUELGX_SCREEN_H;
        if (!GpuBlockAlloc(w.color[1], FUELGX_MEM_CDRAM, bytes, 256, SCE_GXM_MEMORY_ATTRIB_RW))
            return false;
        memset(w.color[1].base, 0, bytes);
    }
    for (; w.copySteps < w.steps; ++w.copySteps)
    {
        const int s = w.copySteps;
        const uint32_t width = autores::kWidth[s], height = autores::kHeight[s];
        if (sceGxmColorSurfaceInit(&w.cs[1][s], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                   SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, width, height,
                                   width, w.color[1].base) < 0)
            return false;
        w.colorSlot[1][s] = MakeSlot(w.color[1].base, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, width, height, 4u * width);
        if (w.colorSlot[1][s] == kNoTextureSlot)
            return false;
    }
    return true;
}
} // namespace

void WorldPrepare(int lowestStep) { EnsureWorld(lowestStep); }

int WorldMostStep() { return g_tt.world.most; }

void WorldRetrySteps() { g_tt.world.most = autores::kSteps - 1; }

bool WorldPassBegin(int step, bool storeDepth)
{
    if (step < 0 || step >= autores::kSteps || !EnsureWorld(step))
        return false;
    step = std::min(step, g_tt.world.steps - 1); // the smallest size could not be made
    g_tt.worldStep = step;
    g_tt.worldBuffer = 0;
    g_tt.worldDepthStored = storeDepth;
    // The display buffer of this frame is drawn at full size, whatever renderscale says.
    FuelgxDevice* d = g_tt.dev;
    d->sized = 1;
    d->cbd[d->back].width = FUELGX_SCREEN_W;
    d->cbd[d->back].height = FUELGX_SCREEN_H;
    return true;
}

void WorldPassEnd() { g_tt.worldStep = -1; }

uint16_t WorldColorSlot() { return g_tt.world.colorSlot[g_tt.worldBuffer][g_tt.worldStep]; }
uint16_t WorldDepthSlot() { return g_tt.world.depthSlot[g_tt.worldStep]; }

UiDepthTiles TakeUiDepthAsked()
{
    const UiDepthTiles asked = g_tt.uiDepthAsked;
    g_tt.uiDepthAsked = UiDepthTiles();
    return asked;
}

uint16_t MainDepthTextureSlot()
{
    if (g_tt.depthSlot != kNoTextureSlot || !g_tt.dev || !g_tt.dev->hasDepth)
        return g_tt.depthSlot;
    TextureCreateDesc d;
    d.engineFormat = 12;
    d.width = d.height = 4;
    const uint16_t slot = CreateTextureSlot(d);
    if (slot == kNoTextureSlot)
        return kNoTextureSlot;
    const int r = TextureSlotInitTiled(slot, g_tt.dev->depth.depthData, SCE_GXM_TEXTURE_FORMAT_X8U24_SD, FUELGX_SCREEN_W,
                                       FUELGX_SCREEN_H);
    if (r < 0)
    {
        FUELGX_LOG("FAIL texture of the depth surface -> 0x%08X\n", (unsigned)r);
        g_tt.owner->ReleaseTextureSlot(slot);
        return kNoTextureSlot;
    }
    g_tt.depthSlot = slot;
    return slot;
}

static uint16_t DisplayTextureSlot(int i)
{
    const FuelgxDisplayCbData& part = g_tt.dev->cbd[i];
    if (g_tt.fbSlot[i] != kNoTextureSlot && g_tt.fbSlotWidth[i] != part.width)
    {
        g_tt.owner->ReleaseTextureSlot(g_tt.fbSlot[i]);
        g_tt.fbSlot[i] = kNoTextureSlot;
    }
    if (g_tt.fbSlot[i] == kNoTextureSlot)
    {
        g_tt.fbSlot[i] = MakeSlot(g_tt.dev->fb[i], SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, part.width, part.height,
                                  4u * FUELGX_SCREEN_STRIDE);
        g_tt.fbSlotWidth[i] = part.width;
    }
    return g_tt.fbSlot[i];
}

uint16_t BackBufferTextureSlot()
{
    if (g_tt.worldStep >= 0)
        return WorldColorSlot();
    return g_tt.dev ? DisplayTextureSlot(g_tt.dev->back) : kNoTextureSlot;
}

uint16_t LastPictureTextureSlot(uint32_t age)
{
    return g_tt.dev ? DisplayTextureSlot(static_cast<int>((g_tt.dev->back + FUELGX_DISPLAY_BUFFERS - age) % FUELGX_DISPLAY_BUFFERS))
                    : kNoTextureSlot;
}

uint16_t SwapBackBufferWithSpare()
{
    if (g_tt.worldStep >= 0)
    {
        if (g_tt.active != kNoTarget || !EnsureWorldCopy())
            return kNoTextureSlot;
        const uint16_t old = WorldColorSlot();
        g_tt.worldBuffer ^= 1;
        return old;
    }
    FuelgxDevice* d = g_tt.dev;
    if (!d || !d->spareFb || g_tt.active != kNoTarget)
        return kNoTextureSlot;
    const int i = d->back;
    const uint16_t old = DisplayTextureSlot(i);
    const FuelgxDisplayCbData& part = d->cbd[i]; // the spare takes over with the same size
    if (g_tt.spareSlot != kNoTextureSlot && g_tt.spareSlotWidth != part.width)
    {
        g_tt.owner->ReleaseTextureSlot(g_tt.spareSlot);
        g_tt.spareSlot = kNoTextureSlot;
    }
    if (g_tt.spareSlot == kNoTextureSlot)
    {
        g_tt.spareSlot = MakeSlot(d->spareFb, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR, part.width, part.height,
                                  4u * FUELGX_SCREEN_STRIDE);
        g_tt.spareSlotWidth = part.width;
    }
    if (old == kNoTextureSlot || g_tt.spareSlot == kNoTextureSlot)
        return kNoTextureSlot;
    // The sync object stays with the index: only the memory moves.
    std::swap(d->fb[i], d->spareFb);
    std::swap(d->fbUid[i], d->spareUid);
    std::swap(d->surf[i], d->spareSurf);
    std::swap(g_tt.fbSlot[i], g_tt.spareSlot);
    std::swap(g_tt.fbSlotWidth[i], g_tt.spareSlotWidth);
    d->cbd[i].addr = d->fb[i];
    return old;
}

bool TargetSlotInOpenScene(uint16_t slot)
{
    return slot != kNoTextureSlot && g_tt.active >= 0 && g_tt.t[g_tt.active].sceneOpen &&
           g_tt.t[g_tt.active].slot == slot;
}

bool TargetOwnsTextureSlot(uint16_t slot)
{
    if (slot == kNoTextureSlot)
        return false;
    for (const Target& t : g_tt.t)
        if (t.used && t.slot == slot)
            return true;
    return false;
}

void ApplyFullViewport(const Target& t)
{
    ViewportRecord full;
    full.w = (int32_t)t.width;
    full.h = (int32_t)t.height;
    ApplyViewportToScene(t, full);
}

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// GxmRenderer: scenes
// ---------------------------------------------------------------------------------------------------------
bool GxmRenderer::InitTargets()
{
    return gxm::TargetsInit(this, &dev_) && gxm::QueueInit(this, patcher_);
}

void GxmRenderer::TermTargets()
{
    gxm::QueueTerm(patcher_);
    gxm::TargetsTerm();
}

bool GxmRenderer::BeginTargetScene(int32_t target, uint32_t flags, float backgroundDepth, uint8_t backgroundStencil,
                                   bool applyCurrentViewport)
{
    using namespace gxm;
    if (!initialized_ && !deviceUp_)
        return false;
    load_turn::Require("BeginTargetScene");
    if (sceneOpen_)
    {
        FUELGX_LOG("BeginTargetScene(%d): the scene of target %d is still open (one scene at a time)\n", (int)target,
                   (int)g_tt.active);
        return false;
    }
    if (!EnsureTarget(target))
    {
        FUELGX_LOG("BeginTargetScene(%d): no such target\n", (int)target);
        return false;
    }
    Target& t = g_tt.t[target];
    if (g_tt.ringFrame != frame_) // the vertex ring is per frame, not per scene
    {
        ring_.BeginFrame();
        g_tt.ringFrame = frame_;
    }
    if (SceneBegin(t, flags, backgroundDepth, backgroundStencil) < 0)
        return false;
    sceneOpen_ = true;
    t.sceneOpen = true;
    t.scenes++;
    g_tt.active = target;
    SceGxmContext* ctx = dev_.ctx;
    ApplyRenderFlags(ctx, flag::kDefault, false);
    ApplyFullViewport(t);
    if (target == kTargetBackBuffer)
    {
        g_tt.displayBegunThisFrame = true;
        if (g_tt.frameClearOn && !g_tt.frameClearDone)
        {
            g_tt.frameClearDone = true;
            DrawClearQuad(0, 0, FUELGX_SCREEN_W, FUELGX_SCREEN_H, &g_tt.frameClear, 1.0f, 0, ClearTarget);
        }
    }
    const int cur = g_tt.curViewport;
    if (applyCurrentViewport && cur >= 0 && cur < kViewportCount && g_tt.vpSet[cur])
        ApplyViewportToScene(t, g_tt.vp[cur]);
    return true;
}

void GxmRenderer::EndTargetScene()
{
    using namespace gxm;
    if (!sceneOpen_)
        return;
    if (g_tt.active >= 0)
    {
        Target& t = g_tt.t[g_tt.active];
        SceneEnd(t);
        t.sceneOpen = false;
    }
    g_tt.active = kNoTarget;
    sceneOpen_ = false;
}

// ---------------------------------------------------------------------------------------------------------
// Public API (gxm_targets.h)
// ---------------------------------------------------------------------------------------------------------
TargetHandle CreateTarget(const TargetCreateDesc& d)
{
    using namespace gxm;
    const load_turn::Hold turn("render target");
    if (!g_tt.owner || !d.width || !d.height || (d.color == TargetColorFormat::None && !d.depthStencil))
        return kNoTarget;
    for (uint32_t i = kNamedTargetCount; i < kMaxTargets; ++i)
        if (!g_tt.t[i].used)
        {
            if (!BuildTarget(g_tt.t[i], d.name ? d.name : "user", d.width, d.height, d.color, d.depthStencil))
            {
                FreeTarget(g_tt.t[i]);
                return kNoTarget;
            }
            return (TargetHandle)i;
        }
    FUELGX_LOG("CreateTarget: table full\n");
    return kNoTarget;
}

void DestroyTarget(TargetHandle h)
{
    using namespace gxm;
    if (h < (TargetHandle)kNamedTargetCount || h >= (TargetHandle)kMaxTargets || !g_tt.t[h].used)
        return;
    if (g_tt.t[h].sceneOpen)
    {
        FUELGX_LOG("DestroyTarget(%d): its scene is open\n", (int)h);
        return;
    }
    const load_turn::Hold turn("render target");
    sceGxmFinish(g_tt.ctx); // the GPU may still read the colour memory as a texture
    FreeTarget(g_tt.t[h]);
}

TargetHandle CreateCubeTarget(uint16_t size, const char* name)
{
    using namespace gxm;
    const bool strip = sb::ShaderLodBias();
    TargetCreateDesc d;
    d.width = size;
    d.height = static_cast<uint16_t>(strip ? 6u * size : size);
    d.color = TargetColorFormat::F16x4;
    d.depthStencil = true;
    d.name = name;
    const TargetHandle h = CreateTarget(d);
    if (h == kNoTarget)
        return h;
    Target& t = g_tt.t[h];
    t.cubeSize = size;
    if (strip)
        return h;
    SurfaceFormat f;
    FormatOf(t.color, &f);
    uint32_t chain = 0u;
    for (uint32_t s = size; s > 0u; s >>= 1)
        chain += s * s * f.bytesPerPixel;
    t.cubeFaceBytes = CubeFaceStride(chain);
    GpuBlockFree(t.cmem); // the plain surface, never drawn to
    if (!GpuBlockAlloc(t.cmem, FUELGX_MEM_CDRAM, 6u * t.cubeFaceBytes, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW) ||
        TextureSlotInitCube(t.slot, t.cmem.base, f.tex, size) < 0)
    {
        FUELGX_LOG("FAIL cube target %s %u\n", name, (unsigned)size);
        FreeTarget(t);
        return kNoTarget;
    }
    return h;
}

bool SetCubeTargetFace(TargetHandle h, uint32_t face, TargetDescriptor* out)
{
    using namespace gxm;
    if (h < 0 || h >= (TargetHandle)kMaxTargets || !g_tt.t[h].used || !g_tt.t[h].cubeSize || face >= 6u ||
        g_tt.t[h].sceneOpen)
        return false;
    Target& t = g_tt.t[h];
    memset(out, 0, sizeof(*out));
    out->bind = -1;
    out->colorTarget = h;
    out->colorTarget1 = out->depthTarget = kNoTarget;
    out->vpW = out->vpH = static_cast<uint16_t>(t.cubeSize);
    if (!t.cubeFaceBytes)
    {
        out->vpY = static_cast<uint16_t>(face * t.cubeSize);
        return true;
    }
    SurfaceFormat f;
    FormatOf(t.color, &f);
    return sceGxmColorSurfaceInit(&t.cs, (SceGxmColorFormat)f.col, SCE_GXM_COLOR_SURFACE_SWIZZLED,
                                  SCE_GXM_COLOR_SURFACE_SCALE_NONE, f.regSize, t.width, t.height, t.width,
                                  static_cast<uint8_t*>(t.cmem.base) + face * t.cubeFaceBytes) >= 0;
}

bool IsTargetValid(TargetHandle h) { return gxm::EnsureTarget(h); }

uint16_t TargetTextureSlot(TargetHandle h) { return gxm::EnsureTarget(h) ? gxm::g_tt.t[h].slot : kNoTextureSlot; }

bool GetTargetInfo(TargetHandle h, TargetInfo* out)
{
    using namespace gxm;
    if (!EnsureTarget(h))
        return false;
    const Target& t = g_tt.t[h];
    if (out)
    {
        out->width = t.width;
        out->height = t.height;
        out->color = t.color;
        out->hasDepth = t.hasDepth || (&t == &g_tt.t[kTargetMain] && g_tt.dev && g_tt.dev->hasDepth);
        out->colorBytes = t.cmem.size;
        out->depthBytes = t.dmem.size;
        out->scenes = t.scenes;
    }
    return true;
}

uint32_t TargetMemoryBytes()
{
    uint32_t n = 0;
    for (const gxm::Target& t : gxm::g_tt.t)
        if (t.used)
            n += t.cmem.size + t.dmem.size;
    return n;
}

bool BeginTargetScene(TargetHandle target, const TargetSceneDesc& d)
{
    return gxm::g_tt.owner && gxm::g_tt.owner->BeginTargetScene(target, d.flags, d.backgroundDepth, d.backgroundStencil, false);
}

void KeepSceneDepthForUi()
{
    gxm::g_tt.uiNeedsSceneDepth = true;
    gxm::g_tt.uiDepthAsked.AskWhole();
}

void KeepSceneDepthForUi(float left, float top, float right, float bottom)
{
    gxm::g_tt.uiNeedsSceneDepth = true;
    gxm::g_tt.uiDepthAsked.Ask(left, top, right, bottom);
}

void EndTargetScene()
{
    if (gxm::g_tt.owner)
        gxm::g_tt.owner->EndTargetScene();
}

TargetHandle ActiveTargetScene() { return gxm::g_tt.active; }

void FinishTargetScenes()
{
    const load_turn::Hold turn("GPU finish");
    if (gxm::g_tt.ctx)
        sceGxmFinish(gxm::g_tt.ctx);
}

void SetViewportRecord(int index, const ViewportRecord& rec)
{
    if (index < 0 || index >= kViewportCount)
        return;
    gxm::g_tt.vp[index] = rec;
    gxm::g_tt.vpSet[index] = true;
    if (gxm::g_tt.owner)
    {
        ViewportZState& zvp = gxm::g_tt.owner->ZState().viewports[index];
        zvp.ApplyViewportRecord(rec);
        if (rec.hasEngineViewport)
        {
            zvp.cameraNodeHandle = rec.targetHandle;
            zvp.renderTargetHandle = rec.renderedHandle;
            zvp.projX = rec.projX;
            zvp.projY = rec.projY;
            zvp.invProjX = rec.frustumParams[0];
            zvp.invProjY = rec.frustumParams[1];
            zvp.centerX = rec.frustumParams[2];
            zvp.centerY = rec.frustumParams[3];
            memcpy(zvp.cameraState, rec.cameraState, sizeof(zvp.cameraState));
            memcpy(zvp.hdrParams188, rec.block188, sizeof(zvp.hdrParams188));
            memcpy(zvp.tintParams1A8, rec.block1A8, sizeof(zvp.tintParams1A8));
            memcpy(zvp.toneMapParams1B8, rec.block1B8, sizeof(zvp.toneMapParams1B8));
            memcpy(zvp.postParams1C8, rec.block1C8, sizeof(zvp.postParams1C8));
            zvp.field1D8 = rec.field1D8;
            zvp.field1DC = rec.field1DC;
        }
        else
        {
            zvp.cameraNodeHandle = 0u;
            zvp.renderTargetHandle = 0u;
        }
    }
}

bool GetViewportRecord(int index, ViewportRecord* out)
{
    if (index < 0 || index >= kViewportCount || !gxm::g_tt.vpSet[index])
        return false;
    if (out)
        *out = gxm::g_tt.vp[index];
    return true;
}

void SetFrameClearColor(const Vec4f* color)
{
    gxm::g_tt.frameClearOn = color != nullptr;
    if (color)
        gxm::g_tt.frameClear = *color;
}

// ---------------------------------------------------------------------------------------------------------
// Internal render-target resource handle table (0x7F000100 | idx) & Target getters (slots 46 .. 59).
// ---------------------------------------------------------------------------------------------------------
namespace
{

constexpr uint32_t kInternalTargetHandleBase = 0x7F000100u;
constexpr uint32_t kMaxInternalTargetHandles = 32u;

enum InternalTargetResSlot : uint32_t
{
    kResShadowSliceTarget = 0u,
    kResShadowSliceMaterial = 1u,
    kResShadowSliceZBuffer = 2u,
};

enum class TargetResourceKind : uint8_t
{
    Empty = 0,
    Bitmap,
    Material,
};

struct TargetResourceEntry
{
    TargetResourceKind kind = TargetResourceKind::Empty;
    alignas(16) TargetBitmap bitmap = {};
    alignas(16) uint8_t material[0xC0] = {};
};

TargetResourceEntry g_targetRes[kMaxInternalTargetHandles];

void PutTargetU16(uint8_t* dst, uint32_t off, uint16_t v) { memcpy(dst + off, &v, 2); }
void PutTargetU32(uint8_t* dst, uint32_t off, uint32_t v) { memcpy(dst + off, &v, 4); }
void PutTargetF32(uint8_t* dst, uint32_t off, float v) { memcpy(dst + off, &v, 4); }

void InitTargetMaterialRecord(uint8_t mat[0xC0], uint32_t texHandle0)
{
    memset(mat, 0, 0xC0u);
    PutTargetF32(mat, 0x0Cu, 1.0f);   // diffuse R
    PutTargetF32(mat, 0x10u, 1.0f);   // diffuse G
    PutTargetF32(mat, 0x14u, 1.0f);   // diffuse B
    PutTargetF32(mat, 0x18u, 1.0f);   // fade
    PutTargetF32(mat, 0x2Cu, 1.0f);   // UV scale X
    PutTargetF32(mat, 0x40u, 1.0f);   // UV scale Y
    PutTargetU16(mat, 0x44u, 1u);     // materialBits
    PutTargetU32(mat, 0x48u, 0x300u); // ClampU | ClampV
    PutTargetU32(mat, 0x9Cu, texHandle0);
}

uint32_t MakeInternalTargetHandle(uint32_t slotIdx)
{
    return kInternalTargetHandleBase | (slotIdx & 0xFFu);
}

} // namespace

namespace gxm
{

const void* ResolveInternalTargetHandle(uint32_t handle)
{
    if ((handle & 0xFFFFFF00u) != kInternalTargetHandleBase)
        return nullptr;
    const uint32_t idx = handle & 0xFFu;
    if (idx >= kMaxInternalTargetHandles)
        return nullptr;
    const TargetResourceEntry& e = g_targetRes[idx];
    if (e.kind == TargetResourceKind::Bitmap)
        return &e.bitmap;
    if (e.kind == TargetResourceKind::Material)
        return e.material;
    return nullptr;
}

void ClearInternalTargetHandles()
{
    for (TargetResourceEntry& e : g_targetRes)
        e = TargetResourceEntry();
    if (g_tt.owner)
    {
        RendererZState& zs = g_tt.owner->ZState();
        memset(zs.shadowSliceMaterialHandles, 0, sizeof(zs.shadowSliceMaterialHandles));
        memset(zs.shadowSliceTargetHandles, 0, sizeof(zs.shadowSliceTargetHandles));
        memset(zs.shadowSliceZBufferHandles, 0, sizeof(zs.shadowSliceZBufferHandles));
        zs.cubeMapMaterialHandle = 0u;
        zs.cubeMapBitmapHandle = 0u;
        memset(zs.cubeFaceMaterialHandles, 0, sizeof(zs.cubeFaceMaterialHandles));
        memset(zs.cubeFaceBitmapHandles, 0, sizeof(zs.cubeFaceBitmapHandles));
        memset(zs.cubeMapZHandles, 0, sizeof(zs.cubeMapZHandles));
        zs.extraTargetMaterialHandle = 0u;
        zs.extraTargetBitmapHandle = 0u;
        zs.gBufferMaterialHandle = 0u;
        zs.gBufferBitmapHandle = 0u;
        zs.lightBufferMaterialHandle = 0u;
        zs.lightBufferBitmapHandle = 0u;
        zs.zBufferMaterialHandle = 0u;
        zs.zBufferBitmapHandle = 0u;
    }
}

} // namespace gxm

// 0x00837660: gets or creates the bitmap resource "GetShadowSliceTarget" (and the material "GetShadowSliceMaterial"
// pointing at it at +0x9C), sets format 0x14 (R32F) and size 512 x 2048, registers handles at ZState +0x1000 / +0x0FF0,
// and returns the bitmap if its resource id is valid.
EngineBitmap* GxmRenderer::GetShadowSliceTarget(int32_t)
{
    using namespace gxm;
    if (!initialized_ || !EnsureTarget(kTargetShadowAtlas))
        return nullptr;
    const Target& t = g_tt.t[kTargetShadowAtlas];
    if (t.slot == kNoTextureSlot)
        return nullptr;

    TargetResourceEntry& bmEntry = g_targetRes[kResShadowSliceTarget];
    bmEntry.kind = TargetResourceKind::Bitmap;
    TargetBitmap& b = bmEntry.bitmap;
    memset(&b, 0, sizeof(b));
    b.resourceId = t.slot;
    b.width = (int32_t)t.width;
    b.height = (int32_t)t.height;
    b.formatA = b.formatB = 0x14;
    b.target = kTargetShadowAtlas;

    const uint32_t bmHandle = MakeInternalTargetHandle(kResShadowSliceTarget);
    TargetResourceEntry& matEntry = g_targetRes[kResShadowSliceMaterial];
    matEntry.kind = TargetResourceKind::Material;
    InitTargetMaterialRecord(matEntry.material, bmHandle);
    const uint32_t matHandle = MakeInternalTargetHandle(kResShadowSliceMaterial);

    ZState().shadowSliceTargetHandles[0] = bmHandle;
    ZState().shadowSliceMaterialHandles[0] = matHandle;
    return reinterpret_cast<EngineBitmap*>(&b);
}

// 0x00837830: creates/updates the "GetShadowSliceZBuffer" depth surface record (format 0x19, S8D24 512 x 2048) and
// registers its handle at ZState +0x1010.
EngineBitmap* GxmRenderer::GetShadowSliceZBuffer(int32_t)
{
    using namespace gxm;
    if (!initialized_ || !EnsureTarget(kTargetShadowAtlas))
        return nullptr;
    const Target& t = g_tt.t[kTargetShadowAtlas];
    if (!t.hasDepth)
        return nullptr;

    TargetResourceEntry& zEntry = g_targetRes[kResShadowSliceZBuffer];
    zEntry.kind = TargetResourceKind::Bitmap;
    TargetBitmap& b = zEntry.bitmap;
    memset(&b, 0, sizeof(b));
    b.resourceId = (uint16_t)(0x8000u | (uint32_t)kTargetShadowAtlas);
    b.width = (int32_t)t.width;
    b.height = (int32_t)t.height;
    b.formatA = b.formatB = 0x19;
    b.target = kTargetShadowAtlas;

    ZState().shadowSliceZBufferHandles[0] = MakeInternalTargetHandle(kResShadowSliceZBuffer);
    return reinterpret_cast<EngineBitmap*>(&b);
}

// Slot 48, 0x00837800: lookup of GetShadowSliceMaterial handle at +0x0FF0.
EngineObject* GxmRenderer::Virtual48(int32_t)
{
    return static_cast<EngineObject*>(const_cast<void*>(gxm::ResolveEngineHandle(ZState().shadowSliceMaterialHandles[0])));
}

// Slot 49, 0x00837940: forwards to Virtual52().
EngineObject* GxmRenderer::Virtual49(int32_t)
{
    return Virtual52();
}

EngineBitmap* GxmRenderer::GetCubeMapZ(int32_t) { FUELGX_STUB(); return nullptr; } // cube map T17 / T18 not built

// Slot 51, 0x00837A40: lookup of cube face material handle at +0x1028 + 4 * index.
EngineObject* GxmRenderer::Virtual51(int32_t index)
{
    if (index < 0 || index >= 6)
        return nullptr;
    return static_cast<EngineObject*>(const_cast<void*>(gxm::ResolveEngineHandle(ZState().cubeFaceMaterialHandles[index])));
}

// Slot 52, 0x00837A80: resolves +0x9C bitmap handle from cubeMapMaterialHandle (+0x1020) when registered in ZState(),
// otherwise queries GetCubeMapMaterial().
EngineObject* GxmRenderer::Virtual52()
{
    const void* matObj = nullptr;
    if (ZState().cubeMapMaterialHandle != 0u)
        matObj = gxm::ResolveEngineHandle(ZState().cubeMapMaterialHandle);
    if (!matObj)
        matObj = GetCubeMapMaterial();
    if (!matObj)
        return nullptr;
    uint32_t texHandle0 = 0u;
    memcpy(&texHandle0, static_cast<const uint8_t*>(matObj) + 0x9Cu, sizeof(texHandle0));
    return static_cast<EngineObject*>(const_cast<void*>(gxm::ResolveEngineHandle(texHandle0)));
}

EngineMaterial* GxmRenderer::GetCubeMapMaterial() { FUELGX_STUB(); return nullptr; }
EngineBitmap* GxmRenderer::GetGBufferBitmap() { FUELGX_STUB(); return nullptr; }  // T12: dropped (two colour outputs)
EngineMaterial* GxmRenderer::FindGBufferMaterial() { FUELGX_STUB(); return nullptr; }
EngineBitmap* GxmRenderer::GetZBufferBitmap() { FUELGX_STUB(); return nullptr; }  // T14: dropped
EngineMaterial* GxmRenderer::FindZBufferMaterial() { FUELGX_STUB(); return nullptr; }
EngineBitmap* GxmRenderer::GetLightBufferBitmap() { FUELGX_STUB(); return nullptr; } // T13: dropped
EngineMaterial* GxmRenderer::FindLightBufferMaterial() { FUELGX_STUB(); return nullptr; }

} // namespace fuelgx
