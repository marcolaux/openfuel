// Vertex / index buffers (with Lock / Unlock and renaming), the per-frame ring for dynamic data and the dynamic vertex
// batch (renderer +0x3EAA0 in the original: 0x00851880 reserve, 0x00851B10 reset, 0x00851B70 / 0x00851C00 segment open,
// 0x00851D80 strip join, 0x008519D0 = Virtual93). The quad pool is in gxm_quadpool.cpp; Virtual92 is in gxm_draw2d.cpp (it needs
// the 2D material and texture helpers). docs/BACKEND.md.
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <new>

#include "fuelgx/load_turn.h"
#include "fuelgx/upload_meter.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"

namespace fuelgx
{
namespace gxm
{

bool FrameRing::Init(uint32_t bytesPerFrame, uint32_t frames)
{
    per_ = (bytesPerFrame + 15u) & ~15u;
    frames_ = frames;
    cur_ = frames - 1; // first BeginFrame lands on 0
    off_ = 0;
    return GpuBlockAlloc(mem_, FUELGX_MEM_LPDDR, per_ * frames, 4096, SCE_GXM_MEMORY_ATTRIB_READ);
}

void FrameRing::Term()
{
    GpuBlockFree(mem_);
}

void FrameRing::BeginFrame()
{
    cur_ = (cur_ + 1) % frames_;
    off_ = 0;
    warned_ = false;
}

void* FrameRing::Alloc(uint32_t size, uint32_t align)
{
    uint32_t o = (off_ + align - 1) & ~(align - 1);
    if (!mem_.base || o + size > per_)
    {
        if (!warned_)
            FUELGX_LOG("FrameRing: %u bytes do not fit (frame part %u bytes)\n", size, per_);
        warned_ = true;
        return nullptr;
    }
    off_ = o + size;
    if (off_ > highWater_)
        highWater_ = off_;
    return (uint8_t*)mem_.base + (size_t)cur_ * per_ + o;
}

// ---------------------------------------------------------------------------------------------------------
// Persistent vertex / index buffers.
//
// One LPDDR block per buffer (4 KiB granularity, so small buffers waste memory; no sub-allocator yet). LPDDR here is
// uncached, so Unlock needs no flush. The engine writes through Lock / Unlock (public stand-ins, gxm_buffers.h).
//
// Safety against rewriting data the GPU still reads: GXM reads vertex / index data when the scene executes, which can
// be up to FUELGX_DISPLAY_BUFFERS - 1 frames after the draw call. NoteVertexBufferUse stamps the buffer with the
// current frame. A lock that may write (not read-only, not no-overwrite) on a buffer stamped within the last
// FUELGX_DISPLAY_BUFFERS frames RENAMES it: a fresh block takes over (old contents copied unless discard), and the old
// block is freed only FUELGX_DISPLAY_BUFFERS frames after its last use (BeginScene of frame N waits for the display
// of the buffer shown in frame N - 3, so a scene of frame <= N - 3 has finished). Same rule for destroying a buffer.
// The frame number comes from BuffersSetFrame, called once per frame from GxmRenderer::EndFrame (the quad-pool and
// buffer virtuals also pass the current value; it is the same number, so that is harmless).
// ---------------------------------------------------------------------------------------------------------
namespace
{
constexpr uint32_t kNever = 0xFFFFFFFFu;
uint32_t g_frame = 0;

struct Deferred
{
    GpuBlock mem;
    uint32_t freeAtFrame;
    Deferred* next;
};
Deferred* g_deferred = nullptr;
uint32_t g_deferredCount = 0;

bool InFlight(uint32_t lastUse) { return lastUse != kNever && lastUse + FUELGX_DISPLAY_BUFFERS > g_frame; }

void Defer(GpuBlock& m, uint32_t lastUse)
{
    if (!m.base)
        return;
    Deferred* d = new (std::nothrow) Deferred();
    if (!d)
    {
        // Cannot remember it: free now only if it is certainly idle, else leak it (logged) rather than corrupt a scene.
        if (!InFlight(lastUse))
            GpuBlockFree(m);
        else
            FUELGX_LOG("buffers: out of memory deferring a block, %u bytes leaked\n", m.size);
        m = GpuBlock();
        return;
    }
    d->mem = m;
    m = GpuBlock();
    d->freeAtFrame = (lastUse == kNever ? g_frame : lastUse) + FUELGX_DISPLAY_BUFFERS;
    d->next = g_deferred;
    g_deferred = d;
    g_deferredCount++;
}

void PurgeDeferred(bool all)
{
    Deferred** pp = &g_deferred;
    while (*pp)
    {
        Deferred* d = *pp;
        if (all || d->freeAtFrame <= g_frame)
        {
            *pp = d->next;
            GpuBlockFree(d->mem);
            delete d;
            g_deferredCount--;
        }
        else
            pp = &d->next;
    }
}

struct VertexBufferImpl : VertexBuffer
{
    uint32_t lastUse = kNever;
    uint32_t renames = 0;
    bool locked = false;
    uint64_t swappedOffsets = 0; // bit (offset >> 2) set for each D3DCOLOR element converted since the last write lock
    uint32_t swappedStride = 0;
};
struct IndexBufferImpl : IndexBuffer
{
    uint32_t lastUse = kNever;
    uint32_t renames = 0;
    bool locked = false;
};

// Shared lock logic. `mem` is the buffer's block, `bytes` its logical length.
void* LockCommon(GpuBlock& mem, uint32_t bytes, uint32_t& lastUse, uint32_t& renames, bool& locked, uint32_t offset,
                 uint32_t size, uint32_t flags, uint32_t align)
{
    if (locked)
    {
        FUELGX_LOG("buffers: Lock on a buffer that is already locked\n");
        return nullptr;
    }
    if (offset > bytes || (size != 0 && offset + size > bytes))
    {
        FUELGX_LOG("buffers: Lock range %u + %u outside the %u byte buffer\n", offset, size, bytes);
        return nullptr;
    }
    const bool writes = !(flags & kLockReadOnly) && !(flags & kLockNoOverwrite);
    if (writes && InFlight(lastUse))
    {
        GpuBlock fresh;
        if (!GpuBlockAlloc(fresh, FUELGX_MEM_LPDDR, bytes, align, SCE_GXM_MEMORY_ATTRIB_READ))
            return nullptr; // logged by the allocator; the buffer stays as it was, still locked-free
        if (!(flags & kLockDiscard))
            memcpy(fresh.base, mem.base, bytes);
        Defer(mem, lastUse);
        mem = fresh;
        lastUse = kNever;
        renames++;
        perf::Count(perf::kCntRenames);
    }
    locked = true;
    return (uint8_t*)mem.base + offset;
}
} // namespace

void BuffersSetFrame(uint32_t frame)
{
    g_frame = frame;
    PurgeDeferred(false);
}

void FreeReleasedBuffers() { PurgeDeferred(true); }

void BuffersTerm()
{
    PurgeDeferred(true);
    BatchTerm();
}

uint32_t BuffersFrame() { return g_frame; }

static_assert(kFrameSets == FUELGX_DISPLAY_BUFFERS, "a set for each picture in flight");
static tune::Tunable gFrameSets("framesets", kFrameSets); // 2: as up to 09f3cc7, every lock takes new memory
uint32_t FrameSet() { return g_frame % static_cast<uint32_t>(std::min(std::max(gFrameSets.get(), 1), static_cast<int>(kFrameSets))); }

static int KindFor(uint32_t bytes, uint32_t flags)
{
    return (flags & BufferVideoMemory) != 0u && VideoMemoryLeft(bytes, 16u) ? FUELGX_MEM_CDRAM : FUELGX_MEM_LPDDR;
}

VertexBuffer* VertexBufferCreate(uint32_t lengthBytes, uint32_t flags)
{
    if (lengthBytes == 0)
        return nullptr;
    VertexBufferImpl* b = new (std::nothrow) VertexBufferImpl();
    if (!b)
        return nullptr;
    b->lengthBytes = lengthBytes;
    b->flags = flags;
    if (!GpuBlockAlloc(b->mem, KindFor(lengthBytes, flags), lengthBytes, 16, SCE_GXM_MEMORY_ATTRIB_READ))
    {
        delete b;
        return nullptr;
    }
    return b;
}

IndexBuffer* IndexBufferCreate(uint32_t indexCount, uint32_t flags)
{
    if (indexCount == 0)
        return nullptr;
    IndexBufferImpl* b = new (std::nothrow) IndexBufferImpl();
    if (!b)
        return nullptr;
    b->indexCount = indexCount;
    b->flags = flags;
    if (!GpuBlockAlloc(b->mem, KindFor(indexCount * 2u, flags), indexCount * 2u, 16, SCE_GXM_MEMORY_ATTRIB_READ))
    {
        delete b;
        return nullptr;
    }
    return b;
}

void VertexBufferDestroy(VertexBuffer* vb)
{
    if (!vb)
        return;
    VertexBufferImpl* b = static_cast<VertexBufferImpl*>(vb);
    if (InFlight(b->lastUse))
        Defer(b->mem, b->lastUse);
    else
        GpuBlockFree(b->mem);
    delete b;
}

void IndexBufferDestroy(IndexBuffer* ib)
{
    if (!ib)
        return;
    IndexBufferImpl* b = static_cast<IndexBufferImpl*>(ib);
    if (InFlight(b->lastUse))
        Defer(b->mem, b->lastUse);
    else
        GpuBlockFree(b->mem);
    delete b;
}

void* LockVertexBuffer(VertexBuffer* vb, uint32_t offset, uint32_t size, uint32_t flags)
{
    if (!vb)
        return nullptr;
    FinishSubmitFor("LockVertexBuffer");
    const load_turn::Hold turn("buffer lock");
    VertexBufferImpl* b = static_cast<VertexBufferImpl*>(vb);
    void* p = LockCommon(b->mem, b->lengthBytes, b->lastUse, b->renames, b->locked, offset, size, flags, 16);
    if (p && !(flags & kLockReadOnly))
    {
        b->swappedOffsets = 0;
        b->swappedStride = 0;
    }
    return p;
}
void UnlockVertexBuffer(VertexBuffer* vb)
{
    if (vb)
        static_cast<VertexBufferImpl*>(vb)->locked = false;
}
void* LockIndexBuffer(IndexBuffer* ib, uint32_t offset, uint32_t size, uint32_t flags)
{
    if (!ib)
        return nullptr;
    FinishSubmitFor("LockIndexBuffer");
    const load_turn::Hold turn("buffer lock");
    IndexBufferImpl* b = static_cast<IndexBufferImpl*>(ib);
    return LockCommon(b->mem, b->indexCount * 2u, b->lastUse, b->renames, b->locked, offset, size, flags, 16);
}
void UnlockIndexBuffer(IndexBuffer* ib)
{
    if (ib)
        static_cast<IndexBufferImpl*>(ib)->locked = false;
}
void NoteVertexBufferUse(VertexBuffer* b)
{
    if (b)
        static_cast<VertexBufferImpl*>(b)->lastUse = g_frame;
}
void NoteIndexBufferUse(IndexBuffer* b)
{
    if (b)
        static_cast<IndexBufferImpl*>(b)->lastUse = g_frame;
}
const void* VertexBufferGpuData(const VertexBuffer* b) { return b ? b->mem.base : nullptr; }
const void* IndexBufferGpuData(const IndexBuffer* b) { return b ? b->mem.base : nullptr; }

static uint64_t D3dColorsOf(const gameshader::Decl* d, int stream)
{
    uint64_t mask = 0;
    for (int e = 0; e < d->elementCount; ++e)
        if (d->element[e].stream == stream && gameshader::DeclTypeIsD3dColor(d->element[e].type) &&
            d->element[e].offset < 256u)
            mask |= 1ull << (d->element[e].offset >> 2);
    return mask;
}

void MarkVertexBufferD3dColorSwapped(VertexBuffer* vb, int decl, int stream)
{
    const gameshader::Decl* d = (vb && decl >= 0 && decl < gameshader::kDeclCount) ? gameshader::DeclAt(decl) : nullptr;
    if (!d)
        return;
    VertexBufferImpl* b = static_cast<VertexBufferImpl*>(vb);
    b->swappedOffsets = D3dColorsOf(d, stream);
    b->swappedStride = gameshader::DeclStride(decl, stream);
}

bool WriteUnusedVertices(VertexBuffer* vb, uint32_t offset, const void* vertices, uint32_t bytes, int decl)
{
    VertexBufferImpl* b = static_cast<VertexBufferImpl*>(vb);
    const gameshader::Decl* d = (b && decl >= 0 && decl < gameshader::kDeclCount) ? gameshader::DeclAt(decl) : nullptr;
    if (!d)
        return false;
    if (b->swappedStride == gameshader::DeclStride(decl, 0) && b->swappedOffsets == D3dColorsOf(d, 0))
    {
        if (b->locked || !b->mem.base || offset > b->lengthBytes || bytes > b->lengthBytes - offset)
            return false;
        memcpy(static_cast<uint8_t*>(b->mem.base) + offset, vertices, bytes);
        return true;
    }
    // Said even where nobody works on a picture: the same call later would wait for the submit thread.
    static bool told = false;
    if (!told)
        FUELGX_LOG("FAIL WriteUnusedVertices: the buffer for declaration %d was not marked when it was made\n", decl);
    told = true;
    void* p = LockVertexBuffer(vb, offset, bytes, kLockNoOverwrite);
    if (!p)
        return false;
    memcpy(p, vertices, bytes);
    UnlockVertexBuffer(vb);
    MarkVertexBufferD3dColorSwapped(vb, decl, 0);
    return true;
}

bool EnsureVertexBufferD3dColorSwapped(VertexBuffer* vb, int decl, int stream)
{
    if (!vb || !vb->mem.base || decl < 0 || decl >= gameshader::kDeclCount || stream < 0 ||
        stream >= gameshader::kMaxStreams)
        return false;
    struct DeclStreamInfo
    {
        uint32_t stride = 0;
        uint64_t colorMask = 0;
        bool hasColor = false;
        bool ready = false;
    };
    static DeclStreamInfo cache[gameshader::kDeclCount][gameshader::kMaxStreams];
    DeclStreamInfo& info = cache[decl][stream];
    if (!info.ready)
    {
        if (const gameshader::Decl* d = gameshader::DeclAt(decl))
        {
            info.stride = gameshader::DeclStride(decl, stream);
            for (int e = 0; e < d->elementCount; ++e)
            {
                const gameshader::DeclElement& el = d->element[e];
                if (el.stream != stream || !gameshader::DeclTypeIsD3dColor(el.type))
                    continue;
                info.hasColor = true;
                if (el.offset < 256u)
                    info.colorMask |= 1ull << (el.offset >> 2);
            }
        }
        info.ready = true;
    }
    const uint32_t stride = info.stride;
    if (!info.hasColor || stride == 0 || vb->lengthBytes < stride)
        return false;

    const uint64_t declMask = info.colorMask;
    VertexBufferImpl* b = static_cast<VertexBufferImpl*>(vb);
    if (b->swappedOffsets != 0)
    {
        if (b->swappedStride != stride)
            return false;
        const uint64_t todo = declMask & ~b->swappedOffsets;
        if (todo == 0)
            return false;
        const gameshader::Decl* d = gameshader::DeclAt(decl);
        const uint32_t vertexCount = b->lengthBytes / stride;
        for (int e = 0; e < d->elementCount; ++e)
        {
            const gameshader::DeclElement& el = d->element[e];
            if (el.stream != stream || !gameshader::DeclTypeIsD3dColor(el.type) || el.offset >= 256u)
                continue;
            const uint64_t bit = 1ull << (el.offset >> 2);
            if (!(todo & bit))
                continue;
            uint8_t* p = static_cast<uint8_t*>(b->mem.base) + el.offset;
            for (uint32_t v = 0; v < vertexCount; ++v, p += stride)
            {
                const uint8_t t = p[0];
                p[0] = p[2];
                p[2] = t;
            }
            b->swappedOffsets |= bit;
        }
        return true;
    }
    const uint32_t vertexCount = b->lengthBytes / stride;
    gameshader::SwapD3dColorElements(decl, stream, b->mem.base, vertexCount);
    b->swappedOffsets = declMask ? declMask : ~0ull;
    b->swappedStride = stride;
    return true;
}

uint32_t VertexBufferRenameCount(const VertexBuffer* b) { return b ? static_cast<const VertexBufferImpl*>(b)->renames : 0; }
uint32_t IndexBufferRenameCount(const IndexBuffer* b) { return b ? static_cast<const IndexBufferImpl*>(b)->renames : 0; }
uint32_t DeferredBufferBlocks() { return g_deferredCount; }

// ---------------------------------------------------------------------------------------------------------
// Dynamic batch. One batch, buffers of 0x8000 vertices (0xC0000 bytes) in LPDDR, one list of buffers per frame set (the
// original has two sets flipped by the frame reset; here the set is frame % FUELGX_DISPLAY_BUFFERS, as the quad pool). A
// "segment" is a run of vertices with the same material / flags / primitive type / state: it is one draw record and one
// draw item. The item is queued when the segment OPENS (0x00851C00); the record's primCount is written when the segment
// closes (0x00851B10 or a key change), which is why Virtual106 (called by RenderAndPresent) must run before the queue is
// drawn. Strips are joined with degenerate vertices (0x00851D80).
// ---------------------------------------------------------------------------------------------------------
namespace
{
struct BatchSet
{
    GpuBlock* bufs = nullptr;
    uint32_t count = 0, capacity = 0;
};
struct Batch
{
    BatchSet sets[kQuadPoolSets];
    uint32_t frame = 0xFFFFFFFFu;
    uint32_t set = 0;
    int32_t bufIdx = -1;     // +0x34
    bool locked = false;     // +0x38 >= 0
    int32_t remaining = -1;  // +0x3C vertices left in the buffer
    Vertex2D* vtx = nullptr; // +0x04 write pointer
    Vertex2D* vtxStart = nullptr; // +0x08 where this reservation starts; 0 when the segment was just opened
    float vec[3] = {0, 0, 0};     // +0x0C last vertex of the strip written last
    int32_t firstVertex = 0; // +0x40 first free vertex of the buffer
    int32_t f44 = 0;         // +0x44 primitives of the open segment
    int32_t lastCount = -1;  // +0x48 vertex count of the last reservation
    BatchKey key;            // +0x24 .. +0x30 (and the library additions)
    LibRecord* rec = nullptr; // +0x4C... the open record
    int32_t aside = 0;       // vertices at the end of the first buffer that BatchSetAside gave away in this frame
    uint32_t viewGen = 0;    // View2DGeneration() matching B.key when non-zero (for BatchReserveSameStrip)
};
Batch B;

// 0x00851B10: write the primitive count of the open record, unlock, nothing is open afterwards.
void CloseRecord()
{
    if (B.rec)
    {
        B.rec->primCount = B.f44;
        B.f44 = 0;
        B.rec = nullptr;
    }
    B.viewGen = 0;
}
void ResetBuffer()
{
    if (B.locked)
        CloseRecord();
    B.locked = false;
    B.remaining = -1;
    B.vtx = nullptr;
    B.lastCount = -1;
}

// The fields Virtual106 and the frame reset clear after 0x00851B10 (M4.cpp / S2.cpp): +8, +0x3C, +0x44, +0x40, +0x24,
// +0x2C, +0x48.
void ResetFields()
{
    B.vtxStart = nullptr;
    B.remaining = 0;
    B.f44 = 0;
    B.firstVertex = 0;
    B.key.material = nullptr;
    B.key.primType = -1;
    B.lastCount = -1;
    B.viewGen = 0;
}

// A frame change starts the set of the new frame empty (its buffers stay allocated).
void SelectSet()
{
    if (B.frame == g_frame)
        return;
    ResetBuffer();
    CloseRecord();
    ResetFields();
    B.frame = g_frame;
    B.set = g_frame % kQuadPoolSets;
    B.bufIdx = -1;
    B.aside = 0;
}

// 0x00851B70 (the lock part): the next buffer of the set, allocated when the list is used up.
bool NextBuffer()
{
    BatchSet& s = B.sets[B.set];
    if (B.bufIdx + 1 == (int32_t)s.count)
    {
        if (s.count == s.capacity)
        {
            const uint32_t cap = s.capacity + 8;
            GpuBlock* nb = (GpuBlock*)realloc(s.bufs, cap * sizeof(GpuBlock));
            if (!nb)
                return false;
            s.bufs = nb;
            s.capacity = cap;
        }
        GpuBlock blk;
        if (!GpuBlockAlloc(blk, FUELGX_MEM_LPDDR, kBatchBufferBytes, 16, SCE_GXM_MEMORY_ATTRIB_READ))
            return false;
        s.bufs[s.count++] = blk;
        FUELGX_LOG("batch: set %u grew to %u buffer(s) of %u vertices\n", B.set, s.count, kBatchVertexCount);
    }
    B.bufIdx++;
    B.vtx = (Vertex2D*)s.bufs[B.bufIdx].base;
    B.locked = true;
    B.f44 = 0;
    B.firstVertex = 0;
    B.remaining = (int32_t)kBatchVertexCount - (B.bufIdx == 0 ? B.aside : 0);
    return true;
}

// 0x00851C00: opens a draw record for the segment and queues its draw item. Sort fields as the original sets them on the
// renderer's current record: kind byte 0 (it stays 0 afterwards), sort byte +5 = 3 for this one call, flags word = the
// segment's packed flags; the material is made current with SetMaterial (null: the default material, base slot 60).
void OpenRecord(GxmRenderer& r, const BatchKey& key, int32_t buffer, int32_t firstVertex)
{
    B.vtxStart = nullptr;
    LibRecord* rec = static_cast<LibRecord*>(r.Virtual87());
    B.rec = rec;
    if (!rec)
        return;
    DrawData* d = AllocDrawData();
    if (!d)
    {
        B.rec = nullptr;
        return;
    }
    new (d) DrawData();
    d->frame = g_frame;
    d->key = key;
    rec->vb = (uint32_t)(uintptr_t)B.sets[B.set].bufs[buffer].base;
    rec->data = (uint32_t)(uintptr_t)d;
    rec->magic = kLibRecordMagic;
    rec->startVertex = firstVertex;
    rec->primCount = 0;
    rec->primType = (uint16_t)key.primType;
    rec->vertexFormat = kVertexFormatBatch;
    rec->stride = (int16_t)sizeof(Vertex2D);
    QueueItem& cur = CurrentQueueItem();
    cur.setKind(0);
    cur.setRenderFlags((uint16_t)key.flags);
    const uint8_t savedA = cur.sortA();
    cur.setSort(3, cur.sortB(), cur.sortC());
    r.SetMaterial(reinterpret_cast<const EngineMaterial*>(key.material));
    cur.setMaterial((uint32_t)(uintptr_t)CurrentMaterialRecord());
    r.EnqueueDrawItem(rec, (uint32_t)key.extra);
    cur.setSort(savedA, cur.sortB(), cur.sortC());
    B.key = key;
    B.viewGen = 0;
}
void OpenRecord(GxmRenderer& r, const BatchKey& key) { OpenRecord(r, key, B.bufIdx, B.firstVertex); }
} // namespace

bool SameBatchKey(const BatchKey& a, const BatchKey& b)
{
    if (a.material != b.material || a.flags != b.flags || a.primType != b.primType || a.extra != b.extra ||
        a.textured != b.textured || a.slot != b.slot || a.blendMode != b.blendMode || a.viewport != b.viewport ||
        a.descriptor != b.descriptor)
        return false;
    if (a.textured &&
        (a.sampler.minFilter != b.sampler.minFilter || a.sampler.magFilter != b.sampler.magFilter ||
         a.sampler.mipFilter != b.sampler.mipFilter || a.sampler.addrU != b.sampler.addrU ||
         a.sampler.addrV != b.sampler.addrV || a.sampler.lodBiasRaw != b.sampler.lodBiasRaw ||
         a.sampler.lodBias != b.sampler.lodBias))
        return false;
    const View2D &x = a.view, &y = b.view;
    return x.centre[0] == y.centre[0] && x.centre[1] == y.centre[1] && x.half[0] == y.half[0] && x.half[1] == y.half[1] &&
           x.p11 == y.p11 && x.p22 == y.p22 && x.p34 == y.p34 && x.p33 == y.p33 && x.p43 == y.p43 &&
           x.hasProjection == y.hasProjection && x.flipY == y.flipY && x.zMinusWToW == y.zMinusWToW;
}

// 0x00851880. primitive types: 2 reserves `count` vertices and count / 2 primitives, 5 reserves count + 2 vertices (two
// for the join to the next strip) and count - 2 primitives. The original reserves nothing for other types (adv = 0);
// here they are refused. Returns the start of the reservation.
Vertex2D* BatchReserve(GxmRenderer& r, const BatchKey& key, int32_t count)
{
    SelectSet();
    int32_t adv, extra;
    switch (key.primType)
    {
    case 2: adv = count; extra = count / 2; break;
    case 5: adv = count + 2; extra = count - 2; break;
    default:
        FUELGX_LOG("batch: primitive type %d is not supported (2 and 5 only), refused\n", (int)key.primType);
        return nullptr;
    }
    if (count <= 0 || adv > (int32_t)kBatchVertexCount)
    {
        FUELGX_LOG("batch: %d vertices refused (limit %u per buffer)\n", (int)count, kBatchVertexCount);
        return nullptr;
    }
    if (B.remaining < adv)
    {
        ResetBuffer(); // 0x00851B10
        CloseRecord();
        if (!NextBuffer())
            return nullptr;
        OpenRecord(r, key); // 0x00851B70 -> 0x00851C00
    }
    else
        B.vtxStart = B.vtx;
    if (!SameBatchKey(B.key, key))
    {
        CloseRecord();
        OpenRecord(r, key);
    }
    if (!B.rec)
        return nullptr; // out of record memory (logged by the allocators)
    Vertex2D* old = B.vtx;
    B.firstVertex += adv;
    B.remaining -= adv;
    B.f44 += extra;
    B.vtx = old + adv;
    B.lastCount = count;
    return old;
}

Vertex2D* BatchReserveSameStrip(const void* material, uint32_t vflags, BlendMode mode, int32_t viewport,
                                uint32_t descriptor, uint32_t viewGen, int32_t count)
{
    const int32_t adv = count + 2;
    if (viewGen == 0u || B.frame != g_frame || !B.rec || B.remaining < adv || B.viewGen != viewGen ||
        B.key.primType != 5 || B.key.extra != 0 || B.key.material != material || B.key.flags != vflags ||
        B.key.blendMode != mode || B.key.viewport != viewport || B.key.descriptor != descriptor)
        return nullptr;
    B.vtxStart = B.vtx;
    Vertex2D* old = B.vtx;
    B.firstVertex += adv;
    B.remaining -= adv;
    B.f44 += count - 2;
    B.vtx = old + adv;
    B.lastCount = count;
    return old;
}

// Only while the first buffer has nothing in it yet, so nothing that is written can be in the way.
Vertex2D* BatchSetAside(uint32_t count)
{
    SelectSet();
    const BatchSet& s = B.sets[B.set];
    if (B.bufIdx != -1 || s.count == 0u || count == 0u || B.aside + count > kBatchVertexCount / 2u)
        return nullptr;
    B.aside += static_cast<int32_t>(count);
    return static_cast<Vertex2D*>(s.bufs[0].base) + kBatchVertexCount - B.aside;
}

bool BatchDrawPlaced(GxmRenderer& r, const BatchKey& key, const Vertex2D* strip, uint32_t count)
{
    SelectSet();
    const BatchSet& s = B.sets[B.set];
    const Vertex2D* const end = s.count > 0u ? static_cast<const Vertex2D*>(s.bufs[0].base) + kBatchVertexCount : nullptr;
    if (key.primType != 5 || count < 3u || !end || strip < end - B.aside || strip + count > end)
        return false; // of another picture
    CloseRecord();
    OpenRecord(r, key, 0, static_cast<int32_t>(kBatchVertexCount - (end - strip)));
    const bool queued = B.rec != nullptr;
    if (queued)
        B.f44 = static_cast<int32_t>(count) - 2;
    CloseRecord();
    B.key.material = nullptr; // what follows opens a segment of its own, in the batch's own part again
    B.key.primType = -1;
    B.vtxStart = nullptr;
    return queued;
}

void BatchSetViewGen(uint32_t viewGen) { B.viewGen = viewGen; }

// 0x00851D80: with a strip segment and a previous strip in it, the two vertices before the reservation (the join slots the
// previous strip reserved) become: the previous strip's last position, then this strip's first position; colour 0, uv -1.
// Four more primitives (degenerate triangles).
void BatchJoin(float x, float y, float z)
{
    if (!B.vtxStart || B.key.primType != 5)
        return;
    Vertex2D* j = B.vtxStart - 2;
    j[0] = {B.vec[0], B.vec[1], B.vec[2], 0u, -1.0f, -1.0f};
    j[1] = {x, y, z, 0u, -1.0f, -1.0f};
    B.f44 += 4;
}

void BatchSetLast(float x, float y, float z)
{
    B.vec[0] = x;
    B.vec[1] = y;
    B.vec[2] = z;
}

// Virtual106 (frameStart false) and the batch part of the frame reset 0x00858B50 (frameStart true: the buffer index
// starts again, M4.cpp sets +0x34 = -1 and flips the set).
void BatchReset(bool frameStart)
{
    SelectSet();
    ResetBuffer();
    CloseRecord();
    ResetFields();
    if (frameStart)
    {
        B.bufIdx = -1;
        B.aside = 0;
    }
}

void BatchTrim()
{
    for (BatchSet& s : B.sets)
        if (s.capacity > s.count)
        {
            if (s.count == 0)
            {
                free(s.bufs);
                s.bufs = nullptr;
            }
            else if (GpuBlock* nb = (GpuBlock*)realloc(s.bufs, s.count * sizeof(GpuBlock)))
                s.bufs = nb;
            s.capacity = s.count;
        }
}

void BatchTerm()
{
    for (BatchSet& s : B.sets)
    {
        for (uint32_t i = 0; i < s.count; ++i)
            GpuBlockFree(s.bufs[i]);
        free(s.bufs);
    }
    B = Batch();
}

} // namespace gxm
} // namespace fuelgx

// ---------------------------------------------------------------------------------------------------------
// Renderer virtuals owned by this file.
// ---------------------------------------------------------------------------------------------------------
namespace fuelgx
{

VertexBuffer* GxmRenderer::CreateVertexBuffer(uint32_t lengthBytes, uint32_t flags)
{
    FinishSubmitFor("CreateVertexBuffer");
    const load_turn::Hold turn("new buffer");
    gxm::BuffersSetFrame(frame_);
    upload_meter::Laps laps;
    VertexBuffer* const made = gxm::VertexBufferCreate(lengthBytes, flags);
    laps.To(&upload_meter::sums.bufferUs);
    upload_meter::sums.buffers += laps.On() ? 1u : 0u;
    return made;
}
IndexBuffer* GxmRenderer::CreateIndexBuffer(uint32_t indexCount, uint32_t flags)
{
    FinishSubmitFor("CreateIndexBuffer");
    const load_turn::Hold turn("new buffer");
    gxm::BuffersSetFrame(frame_);
    upload_meter::Laps laps;
    IndexBuffer* const made = gxm::IndexBufferCreate(indexCount, flags);
    laps.To(&upload_meter::sums.bufferUs);
    upload_meter::sums.buffers += laps.On() ? 1u : 0u;
    return made;
}
void GxmRenderer::DestroyVertexBuffer(VertexBuffer* buffer)
{
    FinishSubmitFor("DestroyVertexBuffer");
    const load_turn::Hold turn("buffer release");
    gxm::BuffersSetFrame(frame_);
    gxm::VertexBufferDestroy(buffer);
}
void GxmRenderer::DestroyIndexBuffer(IndexBuffer* buffer)
{
    FinishSubmitFor("DestroyIndexBuffer");
    const load_turn::Hold turn("buffer release");
    gxm::BuffersSetFrame(frame_);
    gxm::IndexBufferDestroy(buffer);
}

// The header allows the identity permutation (the result only improves cache use).
int32_t GxmRenderer::OptimizeVertices(const void*, uint32_t, uint32_t vertexCount, bool, uint32_t* vertexRemap)
{
    if (vertexRemap)
        for (uint32_t i = 0; i < vertexCount; ++i)
            vertexRemap[i] = i;
    return 0;
}
int32_t GxmRenderer::OptimizeFaces(void*, uint32_t faceCount, uint32_t, uint8_t, uint32_t* faceRemap)
{
    if (faceRemap)
        for (uint32_t i = 0; i < faceCount; ++i)
            faceRemap[i] = i;
    return 0;
}

// Slot 93, 0x00851860 -> 0x008519D0 (the strip-join mode of the batch). `a1` is the address of a vec3 (the last vertex the
// caller wrote), `a2` the number of vertices it actually used of the count it passed to Virtual92. When that differs from
// the reservation the unused vertices (and, for a strip, their primitives) go back; fewer than 3 used means none: the
// whole reservation (and, for a strip that was joined, its 4 join primitives) is taken back. Otherwise (equal counts, or
// 3 or more used) the vec3 becomes the strip's last vertex for the next join.
void GxmRenderer::Virtual93(int32_t a1, int32_t a2)
{
    using namespace gxm;
    const float* v = reinterpret_cast<const float*>((uintptr_t)(uint32_t)a1);
    if (!initialized_)
        return;
    const int32_t prev = B.lastCount;
    if (a2 != prev)
    {
        if (a2 < 3)
            a2 = 0;
        int32_t back = 0, drop = 0;
        if (B.rec && B.rec->primType == 5)
        {
            back = prev + 2;
            drop = prev - 2;
            if (a2)
            {
                back += -2 - a2;
                drop += 2 - a2;
            }
        }
        B.f44 -= drop;
        B.firstVertex -= back;
        B.remaining += back;
        B.vtx -= back;
        B.lastCount = -1;
        if (a2 == 0)
        {
            if (B.vtxStart && B.key.primType == 5)
                B.f44 -= 4;
            return;
        }
    }
    if (v)
        BatchSetLast(v[0], v[1], v[2]);
}

} // namespace fuelgx
