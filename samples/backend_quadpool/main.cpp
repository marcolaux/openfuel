/*
 * backend_quadpool: quad pool, record draws and buffer Lock / rename through fuelgx::Renderer and the public headers
 * (fuelgx/gxm_buffers.h). No sceGxm calls here.
 *
 * Scene on a dark grey clear (0.2), pixel coordinates of 960 x 544, origin top left; the projection set through
 * SetProjectionMatrix maps pixels to clip space, view and object matrices are identity (tools/check_backend_quadpool.py
 * samples exactly these places):
 *   Grid: 80 x 33 quads, pitch 12, quad 10 x 10 at (12c + 1, 12r + 1), colour hue (c + r) % 6 = red green blue yellow
 *         cyan magenta. One ReserveRecords(320, type 0xC8) / CommitRecords(320) per row = 10560 records per frame, more
 *         than the 8192 of one pool buffer: the pool grows at row 25. Row 5 reserves 8 records more than it commits
 *         (two extra quads at (860,480) and (830,480) that must NOT appear).
 *   DrawTriangleRecords   green triangle (20,420) (120,420) (70,500)
 *   DrawStripRecords      cyan strip x 200..280, y 420..500, 4 triangles
 *   DrawStripRecords2     yellow strip x 340..420
 *   DrawStripRecords      opaque white strip x 560..640, y 420..500, then a red strip alpha 0.5 x 600..680,
 *                         y 440..520 (alpha < 1 on the records: blended)
 * Records are 40 bytes: float3 position, float f3, float4 colour (alpha at +0x1C), float2 uv (inference, see
 * docs/BACKEND.md); this file writes them through its own struct.
 * Queued drawing (docs/BACKEND.md). The frame starts with Virtual5 (frame reset); ReserveRecords / CommitRecords and the
 * strip draws queue draw items, RenderAndPresent draws them in the order of the sort key, not in call order:
 *   kind rule     the blended red strip is drawn BEFORE the opaque white one in the code, the queue draws the opaque one
 *                 first (item kind 0xF against 0x12 / 0x13): red-on-white where they overlap
 *   pass rule     DrawQuadRect (dynamic batch, sort byte 3) is called BEFORE a pool strip (sort byte 0) and ends up
 *                 ON TOP of it: blue quad (700,450)-(760,520) over the magenta strip x 720..800, y 430..500
 * Dynamic batch (Virtual92 / Virtual93), x 880..940 (library vertex layout, 0xAARRGGBB colours):
 *   A  Virtual92(6 vertices) yellow rect (880,430)-(940,470), Virtual93 with 6
 *   B  Virtual92(8 vertices) cyan rect (880,480)-(940,510) written as the first 4, the last 4 are poison (a red band at
 *      y 415..425), Virtual93 with 4: the poison must not be drawn
 *   C  Virtual92(4 vertices) magenta rect (880,518)-(940,538): comes right after B's give-back
 *   all three join into one strip segment; the gaps between them (and above A) stay the clear grey.
 * Before the frames: vertex / index buffer Lock, Unlock, rename tests (STEP lines). TrimPools is called at frame 20.
 * Frames: 60 drawn, 150 hold frames ("HOLD start"), then exit.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include <string.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = 32u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_quadpool] " __VA_ARGS__)

using namespace fuelgx;

struct Rec
{
    float x, y, z, f3;
    float r, g, b, a;
    float u, v;
};
static_assert(sizeof(Rec) == sizeof(QuadVertexRecord), "Rec must match the 40-byte record");

static const float kHue[6][3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {1, 1, 0}, {0, 1, 1}, {1, 0, 1}};

static Rec MakeRec(float x, float y, const float* rgb, float a)
{
    Rec r = {x, y, 0.5f, 1.0f, rgb[0], rgb[1], rgb[2], a, 0, 0};
    return r;
}

static void PutQuad(Rec* d, float x, float y, float w, float h, const float* rgb)
{
    d[0] = MakeRec(x, y, rgb, 1.0f);         // pattern 0,1,2 / 2,3,0: the four corners in loop order
    d[1] = MakeRec(x + w, y, rgb, 1.0f);
    d[2] = MakeRec(x + w, y + h, rgb, 1.0f);
    d[3] = MakeRec(x, y + h, rgb, 1.0f);
}

static bool g_fail = false;
static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        LOG("FAIL %s\n", what);
        g_fail = true;
    }
}

// Zig-zag strip of `triangles` triangles from (x0, y0) top to y1, columns 40 apart.
static void Strip(Renderer* r, bool second, float x0, float y0, float y1, int triangles, const float* rgb, float alpha)
{
    Rec rec[8];
    for (int i = 0; i < triangles + 2; ++i)
        rec[i] = MakeRec(x0 + 40.0f * (i / 2), (i & 1) ? y1 : y0, rgb, alpha);
    if (second)
        r->DrawStripRecords2(reinterpret_cast<QuadVertexRecord*>(rec), triangles, 0);
    else
        r->DrawStripRecords(reinterpret_cast<QuadVertexRecord*>(rec), triangles, 0);
}

// Library vertex colour: D3DCOLOR 0xAARRGGBB; the fragment program doubles it, so 0x80 reads as full.
static uint32_t Argb(uint32_t r, uint32_t g, uint32_t b) { return 0xFF000000u | (r << 16) | (g << 8) | b; }

static Vertex2D V2(float x, float y, uint32_t color) { return Vertex2D{x, y, 0.5f, color, 0, 0}; }

// The dynamic batch case: strips A, B, C of the header comment.
static void BatchCase(Renderer* r)
{
    // The 2D path takes its depth mapping from the projection (the pixel ortho of this sample would give depth 1.0).
    Mat4 proj2d;
    memset(&proj2d, 0, sizeof(proj2d));
    proj2d.m[0] = 1.0f;
    proj2d.m[5] = 1.0f;
    proj2d.m[10] = 1.00049019f;
    proj2d.m[11] = 1.0f;
    proj2d.m[14] = -0.0490240231f;
    r->SetProjectionMatrix(proj2d);
    const uint32_t yellow = Argb(0x80, 0x80, 0), cyan = Argb(0, 0x80, 0x80), magenta = Argb(0x80, 0, 0x80),
                   red = Argb(0x80, 0, 0);
    {
        const Vec3f first = {880, 430, 0.5f};
        Vertex2D* v = (Vertex2D*)(uintptr_t)(uint32_t)r->Virtual92(&first, 6, 0, 5, 0);
        Check(v != nullptr, "Virtual92 (A)");
        if (v)
        {
            for (int i = 0; i < 6; ++i)
                v[i] = V2(880.0f + 30.0f * (i / 2), (i & 1) ? 470.0f : 430.0f, yellow);
            const Vec3f last = {940, 470, 0.5f};
            r->Virtual93((int32_t)(uintptr_t)&last, 6);
        }
    }
    {
        const Vec3f first = {880, 480, 0.5f};
        Vertex2D* v = (Vertex2D*)(uintptr_t)(uint32_t)r->Virtual92(&first, 8, 0, 5, 0);
        Check(v != nullptr, "Virtual92 (B)");
        if (v)
        {
            v[0] = V2(880, 480, cyan);
            v[1] = V2(880, 510, cyan);
            v[2] = V2(940, 480, cyan);
            v[3] = V2(940, 510, cyan);
            v[4] = V2(870, 415, red); // unused part of the reservation: a red band if it were drawn
            v[5] = V2(950, 415, red);
            v[6] = V2(870, 425, red);
            v[7] = V2(950, 425, red);
            const Vec3f last = {940, 510, 0.5f};
            r->Virtual93((int32_t)(uintptr_t)&last, 4);
        }
    }
    {
        const Vec3f first = {880, 518, 0.5f};
        Vertex2D* v = (Vertex2D*)(uintptr_t)(uint32_t)r->Virtual92(&first, 4, 0, 5, 0);
        Check(v != nullptr, "Virtual92 (C)");
        if (v)
        {
            v[0] = V2(880, 518, magenta);
            v[1] = V2(880, 538, magenta);
            v[2] = V2(940, 518, magenta);
            v[3] = V2(940, 538, magenta);
            const Vec3f last = {940, 538, 0.5f};
            r->Virtual93((int32_t)(uintptr_t)&last, 4);
        }
    }
}

static void DrawScene(Renderer* r)
{
    r->Virtual5(); // frame reset: queue lists, dynamic batch and pool set start empty
    const Vec4f clear = {0.2f, 0.2f, 0.2f, 1.0f};
    r->Clear(0, 0, 960, 544, &clear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);

    // pixel -> clip, row-vector convention (v * M); z kept in [0, 1]
    Mat4 proj;
    memset(&proj, 0, sizeof(proj));
    proj.m[0] = 2.0f / 960.0f;
    proj.m[5] = -2.0f / 544.0f;
    proj.m[10] = 1.0f;
    proj.m[12] = -1.0f;
    proj.m[13] = 1.0f;
    proj.m[15] = 1.0f;
    Mat4 ident;
    memset(&ident, 0, sizeof(ident));
    ident.m[0] = ident.m[5] = ident.m[10] = ident.m[15] = 1.0f;
    r->SetProjectionMatrix(proj);
    r->SetViewMatrix(ident);
    r->SetObjectMatrix(ident);

    for (int row = 0; row < 33; ++row)
    {
        const int extra = row == 5 ? 8 : 0;
        QuadVertexRecord* q = r->ReserveRecords(80 * 4 + extra, 0, PrimitiveQuadsPrivate, 0);
        if (!q)
        {
            Check(false, "ReserveRecords returned null");
            return;
        }
        Rec* d = reinterpret_cast<Rec*>(q);
        for (int c = 0; c < 80; ++c)
            PutQuad(d + 4 * c, 12.0f * c + 1, 12.0f * row + 1, 10, 10, kHue[(c + row) % 6]);
        if (extra)
        {
            static const float white[3] = {1, 1, 1};
            PutQuad(d + 320, 860, 480, 20, 20, white); // reserved, written, never committed
            PutQuad(d + 324, 830, 480, 20, 20, white);
        }
        r->CommitRecords(80 * 4);
    }

    {
        Rec a = MakeRec(20, 420, kHue[1], 1), b = MakeRec(120, 420, kHue[1], 1), c = MakeRec(70, 500, kHue[1], 1);
        r->DrawTriangleRecords(reinterpret_cast<QuadVertexRecord*>(&a), reinterpret_cast<QuadVertexRecord*>(&b),
                               reinterpret_cast<QuadVertexRecord*>(&c));
    }
    {
        // pass rule: the batch quad is called first, the pool strip second; the batch quad is drawn last
        const Vec4f blue = {0, 0, 1, 1};
        const Vec2f p = {700, 450}, q = {760, 520};
        r->DrawQuadRect(&p, &q, nullptr, nullptr, &blue, &blue, 0.5f, 0);
        Strip(r, false, 720, 430, 500, 4, kHue[5], 1.0f);
    }
    Strip(r, false, 200, 420, 500, 4, kHue[4], 1.0f);
    Strip(r, true, 340, 420, 500, 4, kHue[3], 1.0f);
    const float white[3] = {1, 1, 1};
    // kind rule: blended (kind 0x12) first in the code, opaque (kind 0xF) second; the queue draws the opaque one first
    Strip(r, false, 600, 440, 520, 4, kHue[0], 0.5f);
    Strip(r, false, 560, 420, 500, 4, white, 1.0f);
    BatchCase(r);
}

static void BufferTests(Renderer* r)
{
    // --- vertex buffer: lock / write / unlock, rename when the GPU may still read it ---
    VertexBuffer* vb = r->CreateVertexBuffer(256, BufferPoolManaged | BufferWriteOnly);
    Check(vb != nullptr, "CreateVertexBuffer");
    if (!vb)
        return;
    uint32_t* p = (uint32_t*)gxm::LockVertexBuffer(vb, 0, 0, 0);
    Check(p != nullptr, "LockVertexBuffer");
    if (!p)
        return;
    for (uint32_t i = 0; i < 64; ++i)
        p[i] = 0xA5000000u + i;
    Check(gxm::LockVertexBuffer(vb, 0, 0, 0) == nullptr, "second Lock must fail while locked");
    gxm::UnlockVertexBuffer(vb);
    const void* before = gxm::VertexBufferGpuData(vb);
    gxm::NoteVertexBufferUse(vb); // as if a scene had drawn from it
    uint32_t* p2 = (uint32_t*)gxm::LockVertexBuffer(vb, 0, 0, 0);
    Check(p2 != nullptr && gxm::VertexBufferRenameCount(vb) == 1, "Lock after use renames the buffer");
    Check(gxm::VertexBufferGpuData(vb) != before, "renamed buffer has a new address");
    bool same = p2 != nullptr;
    for (uint32_t i = 0; same && i < 64; ++i)
        same = p2[i] == 0xA5000000u + i;
    Check(same, "contents survive a rename");
    gxm::UnlockVertexBuffer(vb);
    Check(gxm::DeferredBufferBlocks() == 1, "old block is deferred, not freed");
    gxm::NoteVertexBufferUse(vb);
    uint32_t* p3 = (uint32_t*)gxm::LockVertexBuffer(vb, 64, 64, gxm::kLockNoOverwrite);
    (void)p3;
    gxm::UnlockVertexBuffer(vb);
    Check(gxm::VertexBufferRenameCount(vb) == 1, "no-overwrite lock does not rename");
    gxm::NoteVertexBufferUse(vb);
    gxm::LockVertexBuffer(vb, 0, 0, gxm::kLockDiscard);
    gxm::UnlockVertexBuffer(vb);
    Check(gxm::VertexBufferRenameCount(vb) == 2, "discard lock renames without copying");

    IndexBuffer* ib = r->CreateIndexBuffer(64, BufferPoolManaged | BufferWriteOnly);
    Check(ib != nullptr, "CreateIndexBuffer");
    if (ib)
    {
        uint16_t* ix = (uint16_t*)gxm::LockIndexBuffer(ib, 0, 0, 0);
        Check(ix != nullptr, "LockIndexBuffer");
        if (ix)
            for (uint16_t i = 0; i < 64; ++i)
                ix[i] = i;
        gxm::UnlockIndexBuffer(ib);
        gxm::NoteIndexBufferUse(ib);
        ix = (uint16_t*)gxm::LockIndexBuffer(ib, 0, 0, 0);
        bool ok = ix && gxm::IndexBufferRenameCount(ib) == 1;
        for (uint16_t i = 0; ok && i < 64; ++i)
            ok = ix[i] == i;
        Check(ok, "index buffer rename keeps contents");
        gxm::UnlockIndexBuffer(ib);
        r->DestroyIndexBuffer(ib);
    }
    r->DestroyVertexBuffer(vb); // vb was last noted in the current frame: the block is deferred, not freed
    LOG("%s: buffer lock / rename tests (deferred blocks now %u)\n", g_fail ? "STEP 2 FAIL" : "STEP 2 PASS",
        (unsigned)gxm::DeferredBufferBlocks());
}

int main(void)
{
    LOG("start\n");
    Renderer* r = CreateGxmRenderer();
    if (!r->Initialize(960, 544, 0, false))
    {
        LOG("FAIL Initialize returned false\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: Initialize returned true\n");
    BufferTests(r);

    gxm::QuadPoolStats st;
    for (int frame = 0; frame < 60; ++frame)
    {
        if (frame == 20)
        {
            gxm::GetQuadPoolStats(&st);
            LOG("before TrimPools: buffers %u/%u/%u capacity %u/%u/%u\n", st.buffers[0], st.buffers[1], st.buffers[2],
                st.capacity[0], st.capacity[1], st.capacity[2]);
            int8_t t = r->TrimPools();
            gxm::GetQuadPoolStats(&st);
            LOG("after TrimPools (returned %d): buffers %u/%u/%u capacity %u/%u/%u\n", (int)t, st.buffers[0],
                st.buffers[1], st.buffers[2], st.capacity[0], st.capacity[1], st.capacity[2]);
            Check(t == 0, "TrimPools returns 0");
            Check(st.capacity[0] == st.buffers[0] && st.capacity[1] == st.buffers[1] && st.capacity[2] == st.buffers[2],
                  "TrimPools shrinks the buffer arrays to their size");
        }
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    gxm::GetQuadPoolStats(&st);
    LOG("pool: buffers per set %u/%u/%u, high water %u records, %u bytes\n", st.buffers[0], st.buffers[1], st.buffers[2],
        st.recordsHighWater, st.bytesAllocated);
    Check(st.buffers[0] >= 2 && st.buffers[1] >= 2 && st.buffers[2] >= 2, "pool grew past one buffer in every set");
    Check(st.recordsHighWater == 80 * 4 * 33 + 3 + 5 * 6, "records reserved per frame");
    LOG("%s: 60 frames drawn, pool growth and trim\n", g_fail ? "STEP 3 FAIL" : "STEP 3 PASS");
    {
        // the VB noted in frame 0 is long out of flight: a lock must not rename any more and nothing is deferred
        Check(gxm::DeferredBufferBlocks() == 0, "deferred blocks were released after FUELGX_DISPLAY_BUFFERS frames");
    }

    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("%s: hold finished\n", g_fail ? "STEP 4 FAIL" : "STEP 4 PASS");

    LogStubSummary();
    r->Shutdown();
    delete r;
    LOG("%s: shutdown done\n", g_fail ? "STEP 5 FAIL" : "STEP 5 PASS");
    LOG("done\n");
    sceKernelExitProcess(g_fail ? 1 : 0);
    return g_fail ? 1 : 0;
}
