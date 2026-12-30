// sceGxm init / term, context, display buffers, depth surface, swap. Moved from samples/gxm_smoke step 1 and
// its display callback. Vertical blank: the display queue callback calls sceDisplayWaitSetFrameBuf, which returns
// at the next blank. With "pace" 2 it first waits until the picture before has been on the screen for two blanks.
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>

#include "gxm_internal.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"

#define ALIGN_UP(x, a) (((x) + ((a)-1)) & ~((a)-1))

namespace
{

void* TrackedAlloc(FuelgxDevice* d, int kind, unsigned size, unsigned align, SceGxmMemoryAttribFlags attr)
{
    if (d->privCount >= 16)
        return nullptr;
    SceUID uid;
    void* p = fuelgx_gpu_alloc(kind, size, align, attr, &uid);
    if (!p)
        return nullptr;
    d->priv[d->privCount] = p;
    d->privUid[d->privCount] = uid;
    d->privMapped[d->privCount] = attr != 0;
    d->privUsse[d->privCount] = 0;
    d->privCount++;
    return p;
}

#define CHECK_OR(what, expr, onfail)                                          \
    do                                                                        \
    {                                                                         \
        int r_ = (expr);                                                      \
        if (r_ < 0)                                                           \
        {                                                                     \
            FUELGX_LOG("FAIL %s -> 0x%08X\n", what, (unsigned)r_);            \
            onfail;                                                           \
        }                                                                     \
    } while (0)

// Blanks a picture stays on the screen at least. 2 = an even 30 pictures a second: pictures that are ready early wait in the
// queue, so a single slow one after them still comes in time. 1 = as soon as it is ready.
fuelgx::tune::Tunable g_pace("pace", 1);
// With pace 2: how many milliseconds before its blank a picture shall be ready. The game then begins a frame, and reads the
// pad, only as early as that needs, instead of filling the queue: that takes about two blanks off the delay. 0 = off.
fuelgx::tune::Tunable g_spare("spare", 0);
constexpr uint32_t kBlankMicros = 16683u, kLongestLead = 100000u;
std::atomic<uint32_t> g_queued{0}, g_onScreen{0};
std::atomic<uint64_t> g_shownTime{0};           // when the newest picture came on the screen
std::atomic<uint32_t> g_lead{kLongestLead};     // begin a picture so long before its blank

// Display queue thread, for every picture: it was ready `spare` us before its blank, or it came late.
void AdjustLead(uint32_t spare, bool late)
{
    static uint32_t least = UINT32_MAX, count = 0u;
    const uint32_t wanted = static_cast<uint32_t>(g_spare.get()) * 1000u;
    uint32_t lead = g_lead.load();
    if (late || spare < wanted) // at once
    {
        lead += late ? 8000u : (wanted - spare) / 2u;
        least = UINT32_MAX;
        count = 0u;
    }
    else
    {
        least = std::min(least, spare);
        if (++count < 20u) // slowly: a change shows three pictures later
            return;
        if (least > wanted + 2000u)
            lead -= std::min((least - wanted) / 2u, 5000u);
        least = UINT32_MAX;
        count = 0u;
    }
    g_lead.store(std::min(std::max(lead, 2u * kBlankMicros), kLongestLead));
}

// Game thread, between two frames.
void WaitForLead()
{
    const uint32_t blanks = static_cast<uint32_t>(g_pace.get());
    if (g_spare.get() <= 0 || blanks < 2u || fuelgx::perf::NoVsync())
        return;
    const uint64_t begin = sceKernelGetProcessTimeWide();
    for (uint64_t now = begin; now - begin < blanks * kBlankMicros; now = sceKernelGetProcessTimeWide())
    {
        const uint32_t underWay = g_queued.load() - g_onScreen.load(); // before the time, see fuelgx_display_callback
        const uint64_t shown = g_shownTime.load();
        const uint64_t start = shown + (underWay + 1u) * blanks * kBlankMicros - g_lead.load();
        if (shown == 0u || now >= start || now - shown > 200000u)
            return;
        sceKernelDelayThread(static_cast<SceUInt>(std::min<uint64_t>(start - now, 4000u)));
    }
}

std::atomic<uint32_t> g_latePictures{0u}; // shown later than `pace` asks for

} // namespace

extern "C" uint32_t fuelgx_device_late_pictures(void) { return g_latePictures.load(); }

extern "C" void fuelgx_display_callback(const void* data)
{
    struct Done
    {
        ~Done() { g_onScreen.fetch_add(1u); }
    } done;
    const FuelgxDisplayCbData* cb = (const FuelgxDisplayCbData*)data;
    SceDisplayFrameBuf fb;
    memset(&fb, 0, sizeof(fb));
    fb.size = sizeof(fb);
    fb.base = cb->addr;
    fb.pitch = FUELGX_SCREEN_STRIDE;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = cb->width; // smaller than the screen: the display controller enlarges it (renderscale)
    fb.height = cb->height;
    static const void* onScreen = nullptr; // the buffer the screen shows until this picture does
    const auto released = [&] {
        if (onScreen && onScreen != cb->addr)
            fuelgx::perf::DisplayReleased(onScreen);
        onScreen = cb->addr;
    };
    if (fuelgx::perf::NoVsync()) // measurements: no frame waits for the screen (perf_probe.h)
    {
        sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_IMMEDIATE);
        released();
        return;
    }
    static int shownAt = 0;
    const auto blanksShown = [] { return (sceDisplayGetVcount() - shownAt) & 0xFFFF; };
    const uint64_t ready = sceKernelGetProcessTimeWide(); // or earlier, when the picture before was still waiting
    while (blanksShown() < g_pace.get() - 1)
        sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitSetFrameBuf();
    released();
    const int blanks = blanksShown();
    fuelgx::perf::Shown(static_cast<uint32_t>(blanks));
    if (blanks > g_pace.get() && shownAt != 0)
        g_latePictures.fetch_add(1u);
    fuelgx::perf::ReadCounter(cb->addr, FUELGX_SCREEN_STRIDE);
    shownAt = sceDisplayGetVcount();
    const uint64_t now = sceKernelGetProcessTimeWide();
    if (g_spare.get() > 0)
        AdjustLead(static_cast<uint32_t>(now - ready), blanks > g_pace.get());
    g_shownTime.store(now);
}

extern "C" int fuelgx_device_init(FuelgxDevice* d, int withDepth)
{
    memset(d, 0, sizeof(*d));
    d->front = FUELGX_DISPLAY_BUFFERS - 1;
    d->depthUid = -1;
    for (int i = 0; i < FUELGX_DISPLAY_BUFFERS; i++)
        d->fbUid[i] = -1;
    d->spareUid = -1;

    SceGxmInitializeParams ip;
    memset(&ip, 0, sizeof(ip));
    ip.flags = 0;
    ip.displayQueueMaxPendingCount = FUELGX_DISPLAY_BUFFERS - 1;
    ip.displayQueueCallback = fuelgx_display_callback;
    ip.displayQueueCallbackDataSize = sizeof(FuelgxDisplayCbData);
    // 32 MiB CDRAM parameter buffer by default (avoids SGX543 split-scene flushes on dense open-world frames;
    // perf.cfg "pb <MiB>" still overrides).
    constexpr uint32_t kDefaultPbBytes = 32u * 1024u * 1024u;
    ip.parameterBufferSize = fuelgx::perf::ParameterBufferBytes(kDefaultPbBytes);
    CHECK_OR("sceGxmInitialize", sceGxmInitialize(&ip), return -1);

    SceGxmContextParams cp;
    memset(&cp, 0, sizeof(cp));
    d->hostMem = malloc(SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE);
    cp.hostMem = d->hostMem;
    cp.hostMemSize = SCE_GXM_MINIMUM_CONTEXT_HOST_MEM_SIZE;
    // Append a 4 KiB BIF-readable guard page after each ring buffer so SGX543 64/128-byte secondary-attribute DMA/prefetch
    // bursts near the end of fragmentRingBufferMem cannot cross into the adjacent unmapped-in-BIF fragmentUsseRingBufferMem.
    constexpr unsigned kRingGuard = 4096u;
    cp.vdmRingBufferMem = TrackedAlloc(d, FUELGX_MEM_LPDDR, SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE + kRingGuard, 4096, SCE_GXM_MEMORY_ATTRIB_READ);
    cp.vdmRingBufferMemSize = SCE_GXM_DEFAULT_VDM_RING_BUFFER_SIZE;
    cp.vertexRingBufferMem = TrackedAlloc(d, FUELGX_MEM_LPDDR, FUELGX_VERTEX_RING_BYTES + kRingGuard, 4096, SCE_GXM_MEMORY_ATTRIB_READ);
    cp.vertexRingBufferMemSize = FUELGX_VERTEX_RING_BYTES;
    cp.fragmentRingBufferMem = TrackedAlloc(d, FUELGX_MEM_LPDDR, FUELGX_FRAGMENT_RING_BYTES + kRingGuard, 4096, SCE_GXM_MEMORY_ATTRIB_READ);
    cp.fragmentRingBufferMemSize = FUELGX_FRAGMENT_RING_BYTES;
    cp.fragmentUsseRingBufferMem = TrackedAlloc(d, FUELGX_MEM_LPDDR, SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE, 4096, (SceGxmMemoryAttribFlags)0);
    cp.fragmentUsseRingBufferMemSize = SCE_GXM_DEFAULT_FRAGMENT_USSE_RING_BUFFER_SIZE;
    if (!cp.vdmRingBufferMem || !cp.vertexRingBufferMem || !cp.fragmentRingBufferMem || !cp.fragmentUsseRingBufferMem)
    {
        FUELGX_LOG("FAIL context ring buffer allocation\n");
        fuelgx_device_term(d);
        return -2;
    }
    memset(static_cast<uint8_t*>(cp.vdmRingBufferMem) + cp.vdmRingBufferMemSize, 0, kRingGuard);
    memset(static_cast<uint8_t*>(cp.vertexRingBufferMem) + cp.vertexRingBufferMemSize, 0, kRingGuard);
    memset(static_cast<uint8_t*>(cp.fragmentRingBufferMem) + cp.fragmentRingBufferMemSize, 0, kRingGuard);
    unsigned usseOffset = 0;
    CHECK_OR("sceGxmMapFragmentUsseMemory(context ring)",
             sceGxmMapFragmentUsseMemory(cp.fragmentUsseRingBufferMem, cp.fragmentUsseRingBufferMemSize, &usseOffset),
             fuelgx_device_term(d); return -3);
    d->privUsse[3] = 2; // the USSE ring is the fourth tracked block; it was mapped with the USSE call, not MapMemory
    cp.fragmentUsseRingBufferOffset = usseOffset;
    CHECK_OR("sceGxmCreateContext", sceGxmCreateContext(&cp, &d->ctx), fuelgx_device_term(d); return -4);

    SceGxmRenderTargetParams rp;
    memset(&rp, 0, sizeof(rp));
    rp.flags = 0;
    rp.width = FUELGX_SCREEN_W;
    rp.height = FUELGX_SCREEN_H;
    rp.scenesPerFrame = 1;
    rp.multisampleMode = SCE_GXM_MULTISAMPLE_NONE;
    rp.multisampleLocations = 0;
    rp.driverMemBlock = -1;
    CHECK_OR("sceGxmCreateRenderTarget(display 960x544)", sceGxmCreateRenderTarget(&rp, &d->rtDisplay),
             fuelgx_device_term(d); return -5);

    for (int i = 0; i < FUELGX_DISPLAY_BUFFERS; i++)
    {
        d->fb[i] = fuelgx_gpu_alloc(FUELGX_MEM_CDRAM, 4 * FUELGX_SCREEN_STRIDE * FUELGX_SCREEN_H, 1024 * 1024,
                                    SCE_GXM_MEMORY_ATTRIB_RW, &d->fbUid[i]);
        if (!d->fb[i])
        {
            fuelgx_device_term(d);
            return -6;
        }
        uint32_t* px = (uint32_t*)d->fb[i];
        for (int k = 0; k < FUELGX_SCREEN_STRIDE * FUELGX_SCREEN_H; k++)
            px[k] = 0xFF303030u; // mid grey: a missing clear shows
        CHECK_OR("sceGxmColorSurfaceInit(display)",
                 sceGxmColorSurfaceInit(&d->surf[i], SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                                        SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT,
                                        FUELGX_SCREEN_W, FUELGX_SCREEN_H, FUELGX_SCREEN_STRIDE, d->fb[i]),
                 fuelgx_device_term(d); return -7);
        CHECK_OR("sceGxmSyncObjectCreate", sceGxmSyncObjectCreate(&d->sync[i]), fuelgx_device_term(d); return -8);
        d->cbd[i].addr = d->fb[i];
        d->cbd[i].width = FUELGX_SCREEN_W;
        d->cbd[i].height = FUELGX_SCREEN_H;
    }

    d->spareFb = fuelgx_gpu_alloc(FUELGX_MEM_CDRAM, 4 * FUELGX_SCREEN_STRIDE * FUELGX_SCREEN_H, 1024 * 1024,
                                  SCE_GXM_MEMORY_ATTRIB_RW, &d->spareUid);
    if (d->spareFb &&
        sceGxmColorSurfaceInit(&d->spareSurf, SCE_GXM_COLOR_FORMAT_A8B8G8R8, SCE_GXM_COLOR_SURFACE_LINEAR,
                               SCE_GXM_COLOR_SURFACE_SCALE_NONE, SCE_GXM_OUTPUT_REGISTER_SIZE_32BIT, FUELGX_SCREEN_W,
                               FUELGX_SCREEN_H, FUELGX_SCREEN_STRIDE, d->spareFb) < 0)
    {
        fuelgx_gpu_free(d->spareFb, d->spareUid, 1);
        d->spareFb = nullptr;
        d->spareUid = -1;
    }
    if (!d->spareFb)
        FUELGX_LOG("no spare display buffer: a splash takes a copy of the picture\n");

    if (withDepth)
    {
        const unsigned stride = ALIGN_UP(FUELGX_SCREEN_W, 64);
        const unsigned rows = ALIGN_UP(FUELGX_SCREEN_H, 64);
        void* mem = fuelgx_gpu_alloc(FUELGX_MEM_CDRAM, 4 * stride * rows, 256 * 1024, SCE_GXM_MEMORY_ATTRIB_RW,
                                     &d->depthUid);
        if (!mem)
        {
            fuelgx_device_term(d);
            return -9;
        }
        d->priv[d->privCount] = mem; // released with the other blocks
        d->privUid[d->privCount] = d->depthUid;
        d->privMapped[d->privCount] = 1;
        d->privUsse[d->privCount] = 0;
        d->privCount++;
        CHECK_OR("sceGxmDepthStencilSurfaceInit",
                 sceGxmDepthStencilSurfaceInit(&d->depth, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24,
                                               SCE_GXM_DEPTH_STENCIL_SURFACE_TILED, stride, mem, nullptr),
                 fuelgx_device_term(d); return -10);
        d->hasDepth = 1;
    }
    return 0;
}

extern "C" void fuelgx_device_term(FuelgxDevice* d)
{
    if (d->ctx)
    {
        sceGxmDisplayQueueFinish();
        sceGxmFinish(d->ctx);
    }
    for (int i = 0; i < FUELGX_DISPLAY_BUFFERS; i++)
    {
        if (d->sync[i])
            sceGxmSyncObjectDestroy(d->sync[i]);
        fuelgx_gpu_free(d->fb[i], d->fbUid[i], 1);
    }
    if (d->spareFb)
        fuelgx_gpu_free(d->spareFb, d->spareUid, 1);
    if (d->rtDisplay)
        sceGxmDestroyRenderTarget(d->rtDisplay);
    if (d->ctx)
        sceGxmDestroyContext(d->ctx);
    for (int i = d->privCount - 1; i >= 0; i--)
    {
        if (d->privUsse[i] == 1)
            sceGxmUnmapVertexUsseMemory(d->priv[i]);
        else if (d->privUsse[i] == 2)
            sceGxmUnmapFragmentUsseMemory(d->priv[i]);
        fuelgx_gpu_free(d->priv[i], d->privUid[i], d->privMapped[i]);
    }
    free(d->hostMem);
    if (d->ctx)
        sceGxmTerminate();
    memset(d, 0, sizeof(*d));
}

extern "C" int fuelgx_device_begin_scene(FuelgxDevice* d)
{
    int r = sceGxmBeginScene(d->ctx, 0, d->rtDisplay, nullptr, nullptr, d->sync[d->back], &d->surf[d->back],
                             d->hasDepth ? &d->depth : nullptr);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmBeginScene(display) -> 0x%08X\n", (unsigned)r);
    return r;
}

extern "C" int fuelgx_device_end_scene(FuelgxDevice* d)
{
    int r = sceGxmEndScene(d->ctx, nullptr, nullptr);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmEndScene -> 0x%08X\n", (unsigned)r);
    return r;
}

extern "C" void fuelgx_device_hand_over(void)
{
    fuelgx::perf::Queued();
    g_queued.fetch_add(1u);
}

extern "C" void fuelgx_device_wait_lead(void) { WaitForLead(); }

extern "C" int fuelgx_device_swap(FuelgxDevice* d)
{
    fuelgx_device_hand_over();
    const int r = fuelgx_device_queue_picture(d);
    fuelgx_device_wait_lead();
    return r;
}

extern "C" int fuelgx_device_queue_picture(FuelgxDevice* d)
{
    int r = sceGxmDisplayQueueAddEntry(d->sync[d->front], d->sync[d->back], &d->cbd[d->back]);
    if (r < 0)
        FUELGX_LOG("FAIL sceGxmDisplayQueueAddEntry -> 0x%08X\n", (unsigned)r);
    d->sized = 0;
    d->front = d->back;
    d->back = (d->back + 1) % FUELGX_DISPLAY_BUFFERS;
    if (r >= 0)
        fuelgx_console_on_swap(d);
    else
        g_onScreen.fetch_add(1u);
    return r;
}
