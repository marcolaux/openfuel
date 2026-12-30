// fuelgx/gxm_backend.h
//
// Public entry points of the static library `fuelgx_gxm` (src/). Vita only (needs the SDK headers).
//
// Two parts:
//   1. C-callable support functions (memory, SceShaccCg, display device). Shared with samples/gxm_smoke, which is
//      plain C; they are the code that used to live in that sample.
//   2. (C++ only) the factory for the GXM implementation of fuelgx::Renderer and the stub-call summary.
//
// See docs/BACKEND.md.

#pragma once

#include <psp2/gxm.h>
#include <psp2/shacccg.h>
#include <psp2/types.h>

#ifdef __cplusplus
extern "C" {
#endif

#define FUELGX_SCREEN_W 960
#define FUELGX_SCREEN_H 544
#define FUELGX_SCREEN_STRIDE 1024 /* pixels */
#define FUELGX_DISPLAY_BUFFERS 3

/* Context ring buffers the default uniform buffers are cut from. Every translated vertex program declares the whole
 * D3D register file (about 4 KiB per draw), so the SDK default of 2 MiB holds about 512 draws for ALL frames in
 * flight; past that new uniforms overwrite those of draws not yet executed. 16 MiB gives ~5.33 MiB/frame across 3
 * frames in flight (Stage R1 peak is ~4.13 MiB / 1,070 draws). */
#define FUELGX_VERTEX_RING_BYTES (16u * 1024u * 1024u)
#define FUELGX_FRAGMENT_RING_BYTES (1024u * 1024u) /* twice the SDK default: 830 draws use 182 KiB per frame */

/* --- memory (src/gxm_memory.cpp) ------------------------------------------------------------------------ */
#define FUELGX_MEM_CDRAM 0 /* video memory, 256 KiB granularity */
#define FUELGX_MEM_LPDDR 1 /* uncached main memory, 4 KiB granularity */

/* Allocates a block, maps it for the GPU when `attr` != 0. Returns the base address, NULL on failure (logged).
 * The block id for fuelgx_gpu_free is written to *uid (synthetic positive id for sub-allocated slab slices). */
void *fuelgx_gpu_alloc(int kind, unsigned size, unsigned align, SceGxmMemoryAttribFlags attr, SceUID *uid);
void fuelgx_gpu_free(void *base, SceUID uid, int mapped);

typedef struct FuelgxMemoryStats {
    unsigned lpddrLiveBytes;      /* live direct + sub-allocated slice bytes */
    unsigned lpddrPeakBytes;      /* peak direct + sub-allocated slice bytes */
    unsigned lpddrLiveBlockBytes; /* live OS kernel memblock bytes (slabs + direct) */
    unsigned lpddrPeakBlockBytes; /* peak OS kernel memblock bytes (slabs + direct) */
    unsigned lpddrLiveBlocks;     /* live OS kernel memblock count (slabs + direct) */
    unsigned lpddrPeakBlocks;     /* peak OS kernel memblock count */
    unsigned lpddrLiveSliceBytes; /* live sub-allocated slice bytes inside LPDDR slabs */
    unsigned lpddrPeakSliceBytes; /* peak sub-allocated slice bytes inside LPDDR slabs */
    unsigned lpddrLiveSlices;     /* live sub-allocated slice count inside LPDDR slabs */

    unsigned cdramLiveBytes;      /* live direct + sub-allocated slice bytes */
    unsigned cdramPeakBytes;      /* peak direct + sub-allocated slice bytes */
    unsigned cdramLiveBlockBytes; /* live OS kernel memblock bytes (slabs + direct) */
    unsigned cdramPeakBlockBytes; /* peak OS kernel memblock bytes (slabs + direct) */
    unsigned cdramLiveBlocks;     /* live OS kernel memblock count (slabs + direct) */
    unsigned cdramPeakBlocks;     /* peak OS kernel memblock count */
    unsigned cdramLiveSliceBytes; /* live sub-allocated slice bytes inside CDRAM slabs */
    unsigned cdramPeakSliceBytes; /* peak sub-allocated slice bytes inside CDRAM slabs */
    unsigned cdramLiveSlices;     /* live sub-allocated slice count inside CDRAM slabs */
} FuelgxMemoryStats;

void fuelgx_get_memory_stats(FuelgxMemoryStats *out);

/* --- SceShaccCg (src/gxm_shader.cpp) -------------------------------------------------------------------- */
/* Loads libshacccg.suprx (ur0:/data, ux0:/data, ux0:/data/fuel_smoke) and sets up the compiler. 0 = ok. The
 * program must define `unsigned int _newlib_heap_size_user` large enough for the compiler (96 MiB in the samples). */
int fuelgx_cg_init(void);
/* Compiles one Cg entry point. Returns a malloc'ed copy of the GXP (never freed by the library), NULL on failure.
 * Diagnostics are logged. */
const SceGxmProgram *fuelgx_cg_compile(const char *name, const char *src, SceShaccCgTargetProfile profile,
                                       unsigned *sizeOut);
void fuelgx_cg_release(void);

/* Shader patcher with the library's standard buffers. 0 = ok. */
int fuelgx_patcher_create(SceGxmShaderPatcher **out);
void fuelgx_patcher_destroy(SceGxmShaderPatcher *patcher);

/* --- display device (src/gxm_device.cpp) ---------------------------------------------------------------- */
typedef struct FuelgxDisplayCbData {
    void *addr;
    uint16_t width, height; /* the part of it that is drawn and shown (tunable renderscale) */
} FuelgxDisplayCbData;

typedef struct FuelgxDevice {
    SceGxmContext *ctx;
    SceGxmRenderTarget *rtDisplay; /* 960 x 544, one scene per frame */
    void *fb[FUELGX_DISPLAY_BUFFERS];
    SceGxmColorSurface surf[FUELGX_DISPLAY_BUFFERS];
    SceGxmSyncObject *sync[FUELGX_DISPLAY_BUFFERS];
    FuelgxDisplayCbData cbd[FUELGX_DISPLAY_BUFFERS];
    int back, front;
    int sized; /* the size of this frame's back buffer is chosen */
    int hasDepth;
    SceGxmDepthStencilSurface depth; /* S8D24, valid when hasDepth */
    /* private: memory blocks to release in fuelgx_device_term */
    void *priv[16];
    SceUID privUid[16];
    int privMapped[16];
    int privUsse[16]; /* 0 none, 1 vertex USSE, 2 fragment USSE */
    int privCount;
    void *hostMem;
    SceUID fbUid[FUELGX_DISPLAY_BUFFERS];
    SceUID depthUid;
    /* A display buffer on top: it takes the place of the back buffer in a picture that bends itself (a splash), and the
     * old back buffer becomes the spare. It is never on the screen nor queued for it. NULL without the memory. */
    void *spareFb;
    SceUID spareUid;
    SceGxmColorSurface spareSurf;
} FuelgxDevice;

/* sceGxmInitialize, context, display render target, display buffers (grey filled), sync objects, optional
 * depth/stencil surface. 0 = ok, negative = failure (logged, partial work released). */
int fuelgx_device_init(FuelgxDevice *dev, int withDepth);
void fuelgx_device_term(FuelgxDevice *dev);
/* Begin / end the display scene on the back buffer (with the depth surface when present). */
int fuelgx_device_begin_scene(FuelgxDevice *dev);
int fuelgx_device_end_scene(FuelgxDevice *dev);
/* Queue the back buffer for display, advance the buffer indices. */
int fuelgx_device_swap(FuelgxDevice *dev);
/* Its parts: a picture is begun being given to the GPU; it goes into the display queue; when to begin the next one. */
void fuelgx_device_hand_over(void);
int fuelgx_device_queue_picture(FuelgxDevice *dev);
void fuelgx_device_wait_lead(void);
/* Pictures that came to the display later than `pace` blanks after the one before, since the start. Not counted with novsync. */
uint32_t fuelgx_device_late_pictures(void);
/* Callback given to sceGxmInitialize; waits for the vertical blank through sceDisplayWaitSetFrameBuf. */
void fuelgx_display_callback(const void *data);

/* Console diagnostics & capture (src/gxm_console_diag.cpp): active only when ux0:/data/fuelgx/ exists. */
int fuelgx_console_diag_active(void);
int fuelgx_save_display_bmp(const char *path, const void *abgrPixels, int width, int height, int stridePixels);
void fuelgx_console_on_swap(FuelgxDevice *dev);

#ifdef __cplusplus
} // extern "C"

namespace fuelgx
{
class Renderer;

// New GXM renderer, not yet initialised (call Initialize). Caller deletes it (after Shutdown).
Renderer* CreateGxmRenderer();

// Logs every stub that was entered (name, call count) and the totals. Call before exit.
void LogStubSummary();
// Number of distinct stub functions entered so far, and the total number of stub calls.
void GetStubTotals(unsigned* functionsEntered, unsigned* calls);

namespace gxm
{
// Releases slab sub-allocator pools and bookkeeping tables at shutdown (called after fuelgx_device_term).
void GpuMemoryReleasePools();
// Once a picture on the game's thread, and with `loading` where it may take long (the thread is made there): keeps an empty block of
// graphics memory ready beside the game (`gpuspare`), and gives every request to the log (PERFNOTE).
void KeepSpareBlock(bool loading);
void EndSpareBlocks(); // before the device goes
// Marks a state slot invalid so subsequent queued draws stop inheriting transient data (e.g. skinning slot 19).
void InvalidateStateBlock(uint32_t slot);
} // namespace gxm
} // namespace fuelgx
#endif
