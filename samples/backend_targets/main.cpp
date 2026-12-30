/*
 * backend_targets: render targets, scenes, viewport + scissor, the draw queue and a depth test, through the public
 * interfaces only (fuelgx::Renderer, gxm_targets.h, gxm_textures.h).
 *
 * Everything is queued (docs/BACKEND.md): one frame is a set of draw items in six viewport lists, RenderAndPresent
 * draws them in the scene order of the graph (shadow atlas, off-screen targets in handle order, back buffer last).
 * 2D positions are absolute pixels of the current target (CONVENTIONS_CHECK D12). tools/check_backend_targets.py reads
 * the result:
 *  list 0  target OFF (256 x 256, colour only), full viewport: one callback item that clears it dark.
 *  list 4  target OFF, viewport (64,32,128,192) with scissor (100,70,60,90) via SetViewportRecord + SetupViewport: four
 *          DrawQuadRect calls, one per quarter of the viewport rectangle: top left red, top right yellow, bottom left cyan,
 *          bottom right green (library items of the dynamic batch, sorted after the clear by their sort byte).
 *  list 3  target DEP (256 x 256, colour + S8D24 depth): callback items: clear dark, then DrawRectDepth:
 *            R1 red (0,0)-(640,544) z 0.3 LessEqual, R2 green (320,0)-(900,544) z 0.6 LessEqual (rejected where R1 is),
 *            R3 blue (0,200)-(900,350) z 0.9 Less (rejected everywhere: the later pass shows nothing),
 *            R4 yellow (100,100)-(200,200) z 0.1 LessEqual (passes over R1).
 *  list 1  target = shadow atlas (512 x 2048 F32_R + S8D24): two depth-tested rectangles, value 0.25 at z 0.3
 *          (queued second, depth key 3: sorts first) and value 0.75 at z 0.6 (queued first, depth key 0: drawn second,
 *          so the depth test rejects it where the near one is).
 *  list 2  target = back buffer, nothing but queued draws and Clear calls:
 *            two Clear calls made outside any scene (dark grey over the screen, then a red square (860,440)-(940,520)):
 *              they are kept and run at the start of the back buffer scene, in call order, AFTER the off-screen scenes
 *              (an immediate clear would open the display scene first: the mixed-frame issue of BACKEND.md);
 *            the three targets drawn as textures through Draw2DSetTexture and a magenta marker quad (batch items),
 *            a green DrawTriangleRecords triangle (quad pool item) and the two marker items of Virtual14 (kinds 0xE, 0x17).
 * The callback items' draw routine is registered with SetQueueCallbacks (stand-in for 0x00854D50).
 * Frames: 60 drawn, then 150 hold frames ("HOLD start" line) so a host screenshot can be taken; then exit.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include <string.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_targets] " __VA_ARGS__)

using namespace fuelgx;

static Renderer* g_r;
static TargetHandle g_off = kNoTarget, g_dep = kNoTarget;
static uint16_t g_slotOff = kNoTextureSlot, g_slotDep = kNoTextureSlot, g_slotAtlas = kNoTextureSlot;
static TargetDescriptor g_descAtlas, g_descOff, g_descDep;
static int g_frame = 0;
static int g_failures = 0;
static int g_orderLog = 0;
static unsigned g_kindChanges = 0, g_markers = 0;

enum Tag : uint8_t
{
    TagAtlasFar = 3,
    TagAtlasNear = 2,
    TagOffClear = 5,
    TagDepClear = 6,
    TagDepR1 = 7,
    TagDepR2 = 8,
    TagDepR3 = 9,
    TagDepR4 = 10,
};

static void Fail(const char* what)
{
    LOG("FAIL %s\n", what);
    g_failures++;
}

static void DrawTexturedQuad(uint16_t slot, float x0, float y0, float x1, float y1)
{
    gxm::SamplerState point;
    point.minFilter = point.magFilter = kFilterPoint;
    point.addrU = point.addrV = kAddrClamp;
    gxm::Draw2DSetTexture(slot, point);
    const Vec4f white = {1, 1, 1, 1};
    const Vec2f p = {x0, y0}, q = {x1, y1};
    const float uv0[2] = {0, 0}, uv1[2] = {1, 1};
    g_r->DrawQuadRect(&p, &q, uv0, uv1, &white, &white, 0.5f, 0);
    gxm::Draw2DSetTexture(kNoTextureSlot);
}

// The draw routine of the queued callback items (stand-in for 0x00854D50). Items made by the library (2D draws, quad pool)
// never reach it.
static bool DrawItem(const QueueDrawInfo& info, void*)
{
    const uint8_t tag = info.item->passKind();
    if (g_orderLog < 16)
    {
        LOG("QUEUE draw tag %u kind 0x%X vp %d target %d%s\n", (unsigned)tag, (unsigned)info.item->kind(),
            (int)info.viewportIndex, (int)info.target, info.marker ? " (marker)" : "");
        g_orderLog++;
    }
    if (info.marker)
    {
        g_markers++;
        return true;
    }
    const Vec4f dark = {0.15f, 0.15f, 0.15f, 1.0f};
    bool ok = true;
    switch (tag)
    {
    case TagAtlasFar: // value 0.75, z 0.6
        ok = DrawRectDepth({320, 0}, {900, 544}, {0.75f, 0, 0, 1}, 0.6f, DepthCompare::LessEqual, true);
        break;
    case TagAtlasNear: // value 0.25, z 0.3
        ok = DrawRectDepth({0, 0}, {640, 544}, {0.25f, 0, 0, 1}, 0.3f, DepthCompare::LessEqual, true);
        break;
    case TagOffClear: // the scene is open: Clear draws at once, in the full-target viewport of list 0
        g_r->Clear(0, 0, 960, 544, &dark, 1.0f, 0, ClearTarget);
        break;
    case TagDepClear:
        g_r->Clear(0, 0, 960, 544, &dark, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
        break;
    case TagDepR1:
        ok = DrawRectDepth({0, 0}, {640, 544}, {1, 0, 0, 1}, 0.3f, DepthCompare::LessEqual, true);
        break;
    case TagDepR2:
        ok = DrawRectDepth({320, 0}, {900, 544}, {0, 1, 0, 1}, 0.6f, DepthCompare::LessEqual, true);
        break;
    case TagDepR3:
        ok = DrawRectDepth({0, 200}, {900, 350}, {0, 0, 1, 1}, 0.9f, DepthCompare::Less, true);
        break;
    case TagDepR4:
        ok = DrawRectDepth({100, 100}, {200, 200}, {1, 1, 0, 1}, 0.1f, DepthCompare::LessEqual, true);
        break;
    default:
        break;
    }
    if (!ok)
        Fail("DrawRectDepth in a queued item");
    return true;
}

static void KindChange(uint8_t, uint8_t, int32_t, void*) { g_kindChanges++; }

struct Rec
{
    float x, y, z, f3;
    float r, g, b, a;
    float u, v;
};
static_assert(sizeof(Rec) == sizeof(QuadVertexRecord), "Rec must match the 40-byte record");

// Fills the current record the way the engine would before EnqueueDrawItem for a callback item.
static void QueueCallbackItem(QueueItem& cur, const TargetDescriptor* desc, float depthKey, uint8_t tag)
{
    static uint8_t dummyMesh[0x20];
    cur.setKind(1);
    cur.setTargetDescriptor((uint32_t)(uintptr_t)desc);
    cur.setDepthKey(depthKey);
    g_r->EnqueueDrawItem(dummyMesh, tag);
}

static void QueueFrame(float dt)
{
    const ViewportRecord full; // w = h = 0: the whole target
    static uint8_t passState[0x100];
    QueueItem& cur = CurrentQueueItem();

    // Pixel -> clip for the quad pool; the 2D path reads its view data from the viewport blocks.
    Mat4 proj, ident;
    memset(&proj, 0, sizeof(proj));
    proj.m[0] = 2.0f / 960.0f;
    proj.m[5] = -2.0f / 544.0f;
    proj.m[10] = 1.0f;
    proj.m[12] = -1.0f;
    proj.m[13] = 1.0f;
    proj.m[15] = 1.0f;
    memset(&ident, 0, sizeof(ident));
    ident.m[0] = ident.m[5] = ident.m[10] = ident.m[15] = 1.0f;
    g_r->SetProjectionMatrix(proj);
    g_r->SetViewMatrix(ident);
    g_r->SetObjectMatrix(ident);

    // Clear calls outside any scene: kept, run first in the back buffer scene (call order). Nothing opens a scene here.
    const Vec4f grey = {0.2f, 0.2f, 0.2f, 1.0f}, red = {1, 0, 0, 1};
    g_r->Clear(0, 0, 960, 544, &grey, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
    g_r->Clear(860, 440, 80, 80, &red, 1.0f, 0, ClearTarget);
    if (ActiveTargetScene() != kNoTarget)
        Fail("a scene is open after Clear calls outside a scene");

    // list 0: OFF, clear
    SetViewportRecord(0, full);
    g_r->SetupViewport(0, dt);
    QueueCallbackItem(cur, &g_descOff, 0.0f, TagOffClear);

    // list 4: OFF, the four quarters of the viewport rectangle (64, 32, 128 x 192), scissor inside it
    ViewportRecord rec;
    rec.x = 64; rec.y = 32; rec.w = 128; rec.h = 192;
    rec.scissorX = 100; rec.scissorY = 70; rec.scissorW = 60; rec.scissorH = 90;
    SetViewportRecord(4, rec);
    g_r->SetupViewport(4, dt);
    cur.setTargetDescriptor((uint32_t)(uintptr_t)&g_descOff);
    const Vec4f yellow = {1, 1, 0, 1}, cyan = {0, 1, 1, 1}, green = {0, 1, 0, 1};
    const Vec2f a0 = {64, 32}, a1 = {128, 128}, b0 = {128, 32}, b1 = {192, 128}, c0 = {64, 128}, c1 = {128, 224},
                d0 = {128, 128}, d1 = {192, 224};
    g_r->DrawQuadRect(&a0, &a1, nullptr, nullptr, &red, &red, 0.5f, 0);
    g_r->DrawQuadRect(&b0, &b1, nullptr, nullptr, &yellow, &yellow, 0.5f, 0);
    g_r->DrawQuadRect(&c0, &c1, nullptr, nullptr, &cyan, &cyan, 0.5f, 0);
    g_r->DrawQuadRect(&d0, &d1, nullptr, nullptr, &green, &green, 0.5f, 0);
    if (g_r->GetQueuedItemCount() == 0)
        Fail("GetQueuedItemCount list 4 is 0: the 2D draws were not queued");

    // list 3: DEP, enqueue order = draw order (same sort key)
    SetViewportRecord(3, full);
    g_r->SetupViewport(3, dt);
    QueueCallbackItem(cur, &g_descDep, 0.0f, TagDepClear);
    QueueCallbackItem(cur, &g_descDep, 0.0f, TagDepR1);
    QueueCallbackItem(cur, &g_descDep, 0.0f, TagDepR2);
    QueueCallbackItem(cur, &g_descDep, 0.0f, TagDepR3);
    QueueCallbackItem(cur, &g_descDep, 0.0f, TagDepR4);
    if (g_r->GetQueuedItemCount() != 5)
        Fail("GetQueuedItemCount list 3 != 5");

    // list 1: the shadow atlas
    SetViewportRecord(1, full);
    g_r->SetupViewport(1, dt);
    QueueCallbackItem(cur, &g_descAtlas, 0.0f, TagAtlasFar); // sort key 65535
    QueueCallbackItem(cur, &g_descAtlas, 3.0f, TagAtlasNear); // sort key 16383: sorts first, although queued second
    if (g_r->GetQueuedItemCount() != 2)
        Fail("GetQueuedItemCount list 1 != 2");

    // list 2: the back buffer
    SetViewportRecord(2, full);
    g_r->SetupViewport(2, dt);
    cur.setTargetDescriptor(0);
    cur.setDepthKey(0.0f);
    DrawTexturedQuad(g_slotOff, 20, 20, 276, 276);     // 1:1 (256 x 256 texels)
    DrawTexturedQuad(g_slotDep, 300, 20, 556, 276);    // 1:1
    DrawTexturedQuad(g_slotAtlas, 580, 20, 836, 276);  // 512 x 2048 squeezed into 256 x 256
    const Vec4f magenta = {1, 0, 1, 1};
    const Vec2f p = {600, 320}, q = {700, 400};
    g_r->DrawQuadRect(&p, &q, nullptr, nullptr, &magenta, &magenta, 0.5f, 0);
    {
        Rec t0 = {720, 400, 0.5f, 1, 0, 1, 0, 1, 0, 0}, t1 = {820, 400, 0.5f, 1, 0, 1, 0, 1, 0, 0},
            t2 = {770, 480, 0.5f, 1, 0, 1, 0, 1, 0, 0};
        g_r->DrawTriangleRecords(reinterpret_cast<QuadVertexRecord*>(&t0), reinterpret_cast<QuadVertexRecord*>(&t1),
                                 reinterpret_cast<QuadVertexRecord*>(&t2));
    }
    memset(passState, 0, sizeof(passState)); // viewport index word at +0xD8 = 0 (< 4): both marker items
    g_r->Virtual14(reinterpret_cast<const EngineObject*>(passState));
    if (g_r->GetQueuedItemCount() < 7)
        Fail("GetQueuedItemCount list 2 < 7 (3 textured quads, marker quad, triangle, 2 markers)");

    g_r->RenderAndPresent(dt);
    g_r->Virtual5(); // the frame reset: empties the lists
    g_r->SetupViewport(1, dt);
    if (g_r->GetQueuedItemCount() != 0)
        Fail("queue not empty after Virtual5");
}

static void Frame()
{
    const float dt = 1.0f / 60.0f;
    QueueFrame(dt);
    g_frame++;
}

int main(void)
{
    LOG("start\n");
    g_r = CreateGxmRenderer();
    if (!g_r->Initialize(960, 544, 0, false))
    {
        LOG("FAIL Initialize\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: Initialize returned true\n");

    TargetCreateDesc d;
    d.width = d.height = 256;
    d.color = TargetColorFormat::U8U8U8U8;
    d.name = "sample off";
    g_off = CreateTarget(d);
    d.depthStencil = true;
    d.name = "sample dep";
    g_dep = CreateTarget(d);
    g_slotOff = TargetTextureSlot(g_off);
    g_slotDep = TargetTextureSlot(g_dep);
    // The atlas is created on first use; the getter of the original does it.
    EngineBitmap* atlas = g_r->GetShadowSliceTarget(0);
    EngineBitmap* atlasZ = g_r->GetShadowSliceZBuffer(0);
    g_slotAtlas = TargetTextureSlot(kTargetShadowAtlas);
    const TargetBitmap* ab = reinterpret_cast<const TargetBitmap*>(atlas);
    LOG("targets: off %d slot %u, dep %d slot %u, atlas bitmap %p (%d x %d, format 0x%X, resource %u) z-bitmap %p slot %u, "
        "target memory %u bytes\n",
        (int)g_off, (unsigned)g_slotOff, (int)g_dep, (unsigned)g_slotDep, (void*)atlas, ab ? ab->width : 0,
        ab ? ab->height : 0, ab ? (unsigned)ab->formatA : 0u, ab ? (unsigned)ab->resourceId : 0u, (void*)atlasZ,
        (unsigned)g_slotAtlas, (unsigned)TargetMemoryBytes());
    if (g_off == kNoTarget || g_dep == kNoTarget || g_slotOff == kNoTextureSlot || g_slotDep == kNoTextureSlot ||
        g_slotAtlas == kNoTextureSlot || !atlas || !atlasZ)
    {
        LOG("FAIL target creation\n");
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1b PASS: targets created\n");

    TargetDescriptor* descs[3] = {&g_descAtlas, &g_descOff, &g_descDep};
    const TargetHandle targets[3] = {kTargetShadowAtlas, g_off, g_dep};
    for (int i = 0; i < 3; ++i)
    {
        memset(descs[i], 0, sizeof(TargetDescriptor));
        descs[i]->bind = -1;
        descs[i]->colorTarget = targets[i];
        descs[i]->colorTarget1 = -1;
        descs[i]->depthTarget = -1;
    }
    QueueCallbacks cb;
    cb.draw = DrawItem;
    cb.kindChange = KindChange;
    SetQueueCallbacks(cb);

    for (int frame = 0; frame < 60; ++frame)
        Frame();
    LOG("STEP 2 %s: 60 frames drawn (%d failure(s))\n", g_failures ? "FAIL" : "PASS", g_failures);
    LOG("queue: %u marker draws, %u kind changes in 60 frames\n", g_markers, g_kindChanges);
    if (g_markers != 120)
        Fail("marker draws != 120");

    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
        Frame();
    LOG("STEP 3 %s: hold finished\n", g_failures ? "FAIL" : "PASS");

    LogStubSummary();
    DestroyTarget(g_off);
    DestroyTarget(g_dep);
    g_r->Shutdown();
    delete g_r;
    LOG("STEP 4 PASS: shutdown done\n");
    LOG("done\n");
    sceKernelExitProcess(g_failures ? 1 : 0);
    return 0;
}
