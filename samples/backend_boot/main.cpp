/*
 * backend_boot: boots the GXM back end through the fuelgx::Renderer interface only (no sceGxm calls here).
 *
 * What it does, one line per step ("STEP n PASS/FAIL ..."):
 *   1  create the renderer, Initialize()
 *   2  120 frames in three phases of 40 frames (red, green, blue): Clear() the whole screen, RenderAndPresent()
 *   3  hold: 150 more frames cleared yellow (so a host screenshot can be taken while the program still runs)
 *   4  call a few virtuals that are stubs or CPU-side state (so the stub summary is not empty), Shutdown(), exit
 * Prints the stub-call summary before exiting. No input is read; the program exits by itself.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/renderer.h"

/* The Cg compiler allocates from the C heap; give it room (bytes). */
extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_boot] " __VA_ARGS__)

using namespace fuelgx;

static const float kPhaseColor[4][4] = {
    {1.0f, 0.0f, 0.0f, 1.0f}, /* phase 0: red */
    {0.0f, 1.0f, 0.0f, 1.0f}, /* phase 1: green */
    {0.0f, 0.0f, 1.0f, 1.0f}, /* phase 2: blue */
    {1.0f, 1.0f, 0.0f, 1.0f}, /* hold: yellow */
};
static const char* kPhaseName[4] = {"red", "green", "blue", "yellow"};

int main(void)
{
    LOG("start\n");

    Renderer* r = CreateGxmRenderer();
    LOG("== step 1: Initialize ==\n");
    if (!r->Initialize(960, 544, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false (see the [fuelgx] lines above)\n");
        LOG("FAIL Initialize\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: Initialize returned true\n");

    // The original's Initialize sets the colour correction to a = 0, b = 1, c = 1 (CONVENTIONS_CHECK S14); setting A alone
    // must not disturb B and C.
    {
        const float a0 = r->GetColorCorrectionA(), b0 = r->GetColorCorrectionB(), c0 = r->GetColorCorrectionC();
        r->SetColorCorrectionA(0.1f);
        const bool ok = a0 == 0.0f && b0 == 1.0f && c0 == 1.0f && r->GetColorCorrectionB() == 1.0f &&
                        r->GetColorCorrectionC() == 1.0f && r->GetColorCorrectionA() == 0.1f;
        LOG("colour correction defaults (x100): %d %d %d\n", (int)(a0 * 100.0f), (int)(b0 * 100.0f), (int)(c0 * 100.0f));
        if (ok)
            LOG("STEP 1c PASS: colour correction starts at 0 1 1\n");
        else
            LOG("STEP 1c FAIL: colour correction does not start at 0 1 1\n");
        r->SetColorCorrection(0.0f, 1.0f, 1.0f);
    }

    LOG("== step 2: 120 frames, three clear colours ==\n");
    for (int frame = 0; frame < 120; ++frame)
    {
        const int phase = frame / 40;
        if (frame % 40 == 0)
            LOG("phase %d (%s) starts at frame %d\n", phase, kPhaseName[phase], frame);
        Vec4f c = {kPhaseColor[phase][0], kPhaseColor[phase][1], kPhaseColor[phase][2], kPhaseColor[phase][3]};
        r->Clear(0, 0, 960, 544, &c, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 2 PASS: 120 frames of Clear + RenderAndPresent done (the interface returns no result; an error would show as a fuelgx line)\n");

    LOG("== step 3: hold, yellow ==\n");
    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
    {
        Vec4f c = {kPhaseColor[3][0], kPhaseColor[3][1], kPhaseColor[3][2], kPhaseColor[3][3]};
        r->Clear(0, 0, 960, 544, &c, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 3 PASS: hold finished\n");

    LOG("== step 4: a few more virtuals, shutdown ==\n");
    r->SetColorCorrection(0.25f, 0.5f, 0.75f);
    /* sceClibPrintf does not print floats: show hundredths as integers. */
    LOG("color correction read back (x100): %d %d %d\n", (int)(r->GetColorCorrectionA() * 100.0f),
        (int)(r->GetColorCorrectionB() * 100.0f), (int)(r->GetColorCorrectionC() * 100.0f));
    LOG("queued items: %d\n", (int)r->GetQueuedItemCount());
    VertexBuffer* vb = r->CreateVertexBuffer(4096, BufferPoolDefault | BufferWriteOnly);
    IndexBuffer* ib = r->CreateIndexBuffer(1024, BufferPoolDefault);
    LOG("vertex buffer %s, index buffer %s\n", vb ? "created" : "NOT created", ib ? "created" : "NOT created");
    r->DestroyVertexBuffer(vb);
    r->DestroyIndexBuffer(ib);
    r->BuildShaderPrograms(0xFFFF);
    LogStubSummary();
    r->Shutdown();
    delete r;
    LOG("STEP 4 PASS: shutdown done\n");
    LOG("done\n");
    sceKernelExitProcess(0);
    return 0;
}
