// Quad pool (records of 0x28 bytes) and the record-drawing virtuals of the original D3D9 renderer.
//
// What the original does (decompiled, LIBPC_TNL; function addresses in docs/BACKEND.md):
//  * ReserveRecords(count, _, primType, _) = helper 0x008502E0 on the pool at renderer +0x3EB00. The pool is two lists
//    ("sets", flipped once per frame) of 0x50000-byte vertex buffers = 0x2000 records each, plus one shared index
//    buffer of 0x3000 u16 holding the quad pattern 0,1,2,2,3,0 (+4 per quad) for 0x800 quads. While fewer than `count`
//    records remain in the current buffer it unlocks it and locks the next one (creating a buffer when the list is
//    used up: the pool grows, nothing is ever freed). It opens a draw record: start vertex = records already used,
//    stride 0x28, primitive count count/3 (type 4, triangle list), count-2 (type 5, strip) or count/2 (type 0xC8,
//    "quads", drawn indexed with the quad index buffer). It returns the write pointer into the locked buffer.
//  * CommitRecords(count) = helper 0x00850510: unused = reserved - count goes back to the pool; the primitive count is
//    reduced by unused/3, unused (strip) or unused/2 (quads, which become an indexed triangle list); a non-zero
//    record is queued with EnqueueDrawItem (slot 29), to be drawn by RenderAndPresent.
//  * DrawTriangleRecords: reserve 3 (strip), copy 3 records, commit 3. DrawStripRecords / DrawStripRecords2:
//    reserve triangleCount + 2 (strip), copy, commit; blend flag = any record's float at +0x1C below 1.0.
//
// Queued drawing (docs/BACKEND.md): CommitRecords creates the draw record (Virtual87) and queues it with
// EnqueueDrawItem, as helper 0x00850510 does; RenderAndPresent draws it (DrawLibRecord, called by the queue loop in
// gxm_queue.cpp). The vertices live in pool memory that is not reused until FUELGX_DISPLAY_BUFFERS frames later (GXM reads
// vertex data when the scene executes). What the original takes from the renderer state when the record is drawn (matrices)
// is snapshotted at the commit (state blocks 2, 3 and 12) and put back around the draw.
#include <stdlib.h>
#include <string.h>

#include <new>

#include "fuelgx/load_turn.h"
#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"
#include "uniform_layout.h"

namespace fuelgx
{
namespace gxm
{
namespace
{

constexpr uint32_t kRecordBytes = 0x28;
constexpr uint32_t kBufferBytes = 0x50000;
constexpr uint32_t kRecordsPerBuffer = kBufferBytes / kRecordBytes; // 0x2000
constexpr uint32_t kQuadsInIndex = 0x800;
constexpr uint32_t kQuadIndexCount = kQuadsInIndex * 6; // 0x3000
constexpr uint32_t kGrowBy = 32;                         // the original grows its buffer lists 32 slots at a time
constexpr uint32_t kDrawRecordBytes = 0x38;
constexpr uint32_t kDrawRecordsPerBlock = 256;

// Sizes of the original's primitive type codes (PrimitiveType in renderer.h).
constexpr uint32_t kTypeList = 4, kTypeStrip = 5, kTypeQuads = 0xC8;
constexpr uint8_t kKindPoolOpaque = 0x0F; // item kind byte of an opaque pool draw (0x008502E0 argument b)

// ---- the single point that decides how a pool draw is shaded --------------------------------------------------------
// The original draws a record with the shader of the "current material" (renderer +0xD30, vertex format id 0xF). No
// engine shader is wired in yet, so this built-in program stands in. Replace SelectQuadProgram (and nothing else) when
// the technique lookup exists. Vertex inputs: position float3 @0, colour float4 @0x10, uv float2 @0x20 of the record
// (inference, see docs/BACKEND.md); transform as the engine's vertex programs do through the state blocks:
// object (slot 12, c29..c32), view (slot 2, c20..c22) and projection (slot 3, c25..c28), registers hold the transpose.
const char* kPoolVs =
    "uniform float4 c[34];\n"
    "void main(float3 aPosition, float4 aColor, float2 aUv,\n"
    "          float4 out vPosition : POSITION, float4 out vColor : COLOR0, float2 out vUv : TEXCOORD0)\n"
    "{\n"
    "  float4 p = float4(aPosition, 1.0f);\n"
    "  float4 w = float4(dot(c[29], p), dot(c[30], p), dot(c[31], p), 0.0f);\n"
    "  float4 v = float4(dot(c[20], w), dot(c[21], w), dot(c[22], w), 1.0f);\n"
    "  vPosition = float4(dot(c[25], v), dot(c[26], v), dot(c[27], v), dot(c[28], v));\n"
    "  vColor = aColor;\n"
    "  vUv = aUv;\n"
    "}\n";

const char* kPoolFs =
    "float4 main(float4 vColor : COLOR0, float2 vUv : TEXCOORD0)\n"
    "{\n"
    "  return vColor;\n"
    "}\n";

struct Program
{
    SceGxmVertexProgram* vp;
    SceGxmFragmentProgram* fp;
    const SceGxmProgram* vsProgram;
    const SceGxmProgram* fsProgram;
};

struct VertexSet
{
    GpuBlock* bufs = nullptr;
    uint32_t count = 0, capacity = 0;
    int32_t cur = -1;    // buffer being filled, -1 = none yet this frame
    uint32_t used = 0;   // records used in bufs[cur]
};

struct DrawRecordSet
{
    uint8_t** blocks = nullptr;
    uint32_t count = 0;      // blocks in use this frame
    uint32_t allocated = 0;  // blocks malloc'ed (kept across frames)
    uint32_t capacity = 0;   // size of the pointer array
    uint32_t usedInLast = 0;
};

// Chunked arena: items are valid until Reset (the set is reused), chunks are kept.
template <class T, uint32_t kPer>
struct Arena
{
    T** chunks = nullptr;
    uint32_t nChunks = 0, cap = 0, used = 0;
    T* Alloc()
    {
        const uint32_t ci = used / kPer, ii = used % kPer;
        if (ci == nChunks)
        {
            if (nChunks == cap)
            {
                T** nb = (T**)realloc(chunks, (cap + 8) * sizeof(T*));
                if (!nb)
                    return nullptr;
                chunks = nb;
                cap += 8;
            }
            chunks[nChunks] = (T*)malloc(sizeof(T) * kPer);
            if (!chunks[nChunks])
                return nullptr;
            nChunks++;
        }
        used++;
        return chunks[ci] + ii;
    }
    void Reset() { used = 0; }
    void Free()
    {
        for (uint32_t i = 0; i < nChunks; ++i)
            free(chunks[i]);
        free(chunks);
        *this = Arena();
    }
};

// State blocks the quad program reads: view (slot 2, c20), projection (slot 3, c25), object (slot 12, c29).
constexpr int kSnapSlots[3] = {2, 3, 12};
constexpr uint32_t kSnapMax = uniform::BlockBytes(2) > uniform::BlockBytes(3)
                                  ? (uniform::BlockBytes(2) > uniform::BlockBytes(12) ? uniform::BlockBytes(2) : uniform::BlockBytes(12))
                                  : (uniform::BlockBytes(3) > uniform::BlockBytes(12) ? uniform::BlockBytes(3) : uniform::BlockBytes(12));
struct PoolSnap
{
    uint8_t data[3][kSnapMax];
};

struct Pending
{
    bool active = false;
    uint32_t buf = 0, start = 0, reserved = 0, type = 0;
    int32_t primCount = 0;
    bool blend = false;
};

struct Pool
{
    bool pipelineTried = false, ready = false;
    SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    SceGxmFragmentProgram* fpOpaque = nullptr;
    SceGxmFragmentProgram* fpBlend = nullptr;
    const SceGxmProgram* vs = nullptr;
    const SceGxmProgram* fs = nullptr;
    GpuBlock quadIdx, seqIdx;

    VertexSet sets[kQuadPoolSets];
    DrawRecordSet draws[kQuadPoolSets];
    uint32_t frame = 0xFFFFFFFFu;
    uint32_t set = 0;
    Pending pend;
    uint32_t frameRecords = 0, recordsHighWater = 0, trimCalls = 0;
    Arena<DrawData, 128> data[kQuadPoolSets];
    Arena<PoolSnap, 16> snaps[kQuadPoolSets];
    const PoolSnap* lastSnap = nullptr;
    const uint8_t* minDrawBlock = nullptr;
    const uint8_t* maxDrawBlock = nullptr;
    bool warnedStale = false;
};
Pool P;

Program SelectQuadProgram(bool blended)
{
    return Program{P.vp, blended ? P.fpBlend : P.fpOpaque, P.vs, P.fs};
}

bool BuildPipeline(SceGxmShaderPatcher* patcher)
{
    if (P.pipelineTried)
        return P.ready;
    P.pipelineTried = true;
    P.vs = CompileOrLoad("fuelgx_quadpool_vs.cg", kPoolVs, SCE_SHACCCG_PROFILE_VP);
    P.fs = CompileOrLoad("fuelgx_quadpool_fs.cg", kPoolFs, SCE_SHACCCG_PROFILE_FP);
    if (!P.vs || !P.fs)
        return false;
    int r = sceGxmShaderPatcherRegisterProgram(patcher, P.vs, &P.vid);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(patcher, P.fs, &P.fid);
    if (r < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(quadpool) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(P.vs, "aPosition");
    const SceGxmProgramParameter* aCol = sceGxmProgramFindParameterByName(P.vs, "aColor");
    const SceGxmProgramParameter* aUv = sceGxmProgramFindParameterByName(P.vs, "aUv");
    if (!aPos || !aCol || !aUv)
    {
        FUELGX_LOG("FAIL quadpool vertex parameters: aPosition=%p aColor=%p aUv=%p\n", aPos, aCol, aUv);
        return false;
    }
    SceGxmVertexAttribute at[3];
    memset(at, 0, sizeof(at));
    at[0].offset = 0x00; at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; at[0].componentCount = 3;
    at[0].regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    at[1].offset = 0x10; at[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; at[1].componentCount = 4;
    at[1].regIndex = sceGxmProgramParameterGetResourceIndex(aCol);
    at[2].offset = 0x20; at[2].format = SCE_GXM_ATTRIBUTE_FORMAT_F32; at[2].componentCount = 2;
    at[2].regIndex = sceGxmProgramParameterGetResourceIndex(aUv);
    SceGxmVertexStream st;
    st.stride = kRecordBytes;
    st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(patcher, P.vid, at, 3, &st, 1, &P.vp);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateVertexProgram(quadpool) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    SceGxmBlendInfo blend;
    memset(&blend, 0, sizeof(blend));
    blend.colorMask = SCE_GXM_COLOR_MASK_ALL;
    blend.colorFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
    blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA; // inference: the blend bit of the original means alpha blending
    blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ONE;
    blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
    r = sceGxmShaderPatcherCreateFragmentProgram(patcher, P.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                 SCE_GXM_MULTISAMPLE_NONE, &blend, P.vs, &P.fpBlend);
    if (r >= 0)
        r = sceGxmShaderPatcherCreateFragmentProgram(patcher, P.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, nullptr, P.vs, &P.fpOpaque);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateFragmentProgram(quadpool) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    // Index lists: the quad pattern of the original (0,1,2,2,3,0 per quad, 0x800 quads) and a sequential list for
    // strips and plain triangle lists (the original draws those non-indexed; GXM always takes an index list).
    if (!GpuBlockAlloc(P.quadIdx, FUELGX_MEM_LPDDR, kQuadIndexCount * 2, 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(P.seqIdx, FUELGX_MEM_LPDDR, kRecordsPerBuffer * 2, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return false;
    uint16_t* q = (uint16_t*)P.quadIdx.base;
    for (uint32_t i = 0, v = 0; i < kQuadsInIndex; ++i, v += 4)
    {
        *q++ = (uint16_t)v;
        *q++ = (uint16_t)(v + 1);
        *q++ = (uint16_t)(v + 2);
        *q++ = (uint16_t)(v + 2);
        *q++ = (uint16_t)(v + 3);
        *q++ = (uint16_t)v;
    }
    uint16_t* s = (uint16_t*)P.seqIdx.base;
    for (uint32_t i = 0; i < kRecordsPerBuffer; ++i)
        s[i] = (uint16_t)i;
    P.ready = true;
    FUELGX_LOG("quadpool: pipeline ready (records %u bytes, %u per buffer, %u quads in the index list)\n", kRecordBytes,
               kRecordsPerBuffer, kQuadsInIndex);
    return true;
}

// Frame change: the set of this frame starts empty (its buffers stay allocated).
void SelectSet(uint32_t frame)
{
    if (P.frame == frame)
        return;
    if (P.pend.active)
    {
        FUELGX_LOG("quadpool: a reservation was never committed before the frame ended, dropped\n");
        P.pend = Pending();
    }
    P.frame = frame;
    P.set = frame % kQuadPoolSets;
    P.sets[P.set].cur = -1;
    P.sets[P.set].used = 0;
    P.draws[P.set].count = 0;
    P.draws[P.set].usedInLast = 0;
    P.data[P.set].Reset();
    P.snaps[P.set].Reset();
    P.lastSnap = nullptr;
    P.frameRecords = 0;
}

// The next buffer of the set (allocating one when the list is used up), as the loop of helper 0x008502E0.
bool AdvanceBuffer(VertexSet& s)
{
    if (s.cur + 1 == (int32_t)s.count)
    {
        if (s.count == s.capacity)
        {
            uint32_t cap = s.capacity + kGrowBy;
            GpuBlock* nb = (GpuBlock*)realloc(s.bufs, cap * sizeof(GpuBlock));
            if (!nb)
                return false;
            s.bufs = nb;
            s.capacity = cap;
        }
        GpuBlock blk;
        if (!GpuBlockAlloc(blk, FUELGX_MEM_LPDDR, kBufferBytes, 16, SCE_GXM_MEMORY_ATTRIB_READ))
            return false;
        s.bufs[s.count++] = blk;
        FUELGX_LOG("quadpool: set %u grew to %u buffer(s)\n", (unsigned)(&s - P.sets), (unsigned)s.count);
    }
    s.cur++;
    s.used = 0;
    return true;
}

// Helper 0x008502E0. `flag` is the blend argument of the callers (slot 85 / 86: any record alpha below 1; 81 and 83: 0). The
// renderer's current record gets the kind byte and the flags word from the current material, as the original writes them
// (+0xD20, +0xD26): kind 0xF and flags |= 3 for an opaque draw, kind 0x12 / 0x13 and flags |= 0x11 for a blended one (flag
// set or material flag 0x20).
uint8_t* Reserve(SceGxmShaderPatcher* patcher, uint32_t frame, uint32_t count, uint32_t type, bool flag)
{
    load_turn::Require("quad records");
    if (!BuildPipeline(patcher))
        return nullptr;
    SelectSet(frame);
    BuffersSetFrame(frame);
    if (count == 0 || count > kRecordsPerBuffer)
    {
        // The original would loop forever for count > 0x2000 (no buffer can ever hold it).
        FUELGX_LOG("quadpool: ReserveRecords(%u) refused (limit %u records, %u for quads)\n", count, kRecordsPerBuffer,
                   kRecordsPerBuffer);
        return nullptr;
    }
    if (type != kTypeList && type != kTypeStrip && type != kTypeQuads)
    {
        FUELGX_LOG("quadpool: ReserveRecords with primitive type %u: the original opens no draw record, refused\n", type);
        return nullptr;
    }
    if (P.pend.active)
        FUELGX_LOG("quadpool: ReserveRecords while a reservation is open, the old one is dropped\n");
    P.pend = Pending();
    VertexSet& s = P.sets[P.set];
    while (s.cur < 0 || kRecordsPerBuffer - s.used < count)
        if (!AdvanceBuffer(s))
            return nullptr;
    Pending& p = P.pend;
    p.active = true;
    p.buf = (uint32_t)s.cur;
    p.start = s.used;
    p.reserved = count;
    p.type = type;
    switch (type)
    {
    case kTypeList: p.primCount = (int32_t)(count / 3); break;
    case kTypeStrip: p.primCount = (int32_t)count - 2; break;
    default: p.primCount = (int32_t)(count / 2); break; // quads: 2 triangles each
    }
    uint32_t objFlags = 0;
    if (const uint8_t* m = CurrentMaterialRecord())
        memcpy(&objFlags, m + bitmap::kMatOffFlags, 4);
    uint8_t stateBits = (objFlags & 0x1F) == bitmap::kMatTypeColorOff ? 0x80 : 0x8C;
    if (objFlags & 0x8000)
        stateBits &= 0x7F;
    QueueItem& cur = CurrentQueueItem();
    if (!(objFlags & bitmap::kMatFlagBlend) && !flag)
    {
        cur.setKind(kKindPoolOpaque);
        stateBits |= 3;
        p.blend = false;
    }
    else
    {
        cur.setKind((uint8_t)(((~(objFlags >> 16)) & 1) | 0x12));
        stateBits |= 0x11;
        p.blend = true;
    }
    cur.setRenderFlags(stateBits); // (stateBits | +0xD18) & +0xD1A with +0xD18 = 0 and +0xD1A = 0xFFFF
    uint8_t* out = (uint8_t*)s.bufs[s.cur].base + (size_t)s.used * kRecordBytes;
    s.used += count;
    P.frameRecords += count;
    if (P.frameRecords > P.recordsHighWater)
        P.recordsHighWater = P.frameRecords;
    return out;
}

// Copies the three state blocks the quad program reads (deduplicated against the previous snapshot of the frame).
const uint8_t* TakeSnapshot(GxmRenderer& r)
{
    PoolSnap* snap = P.snaps[P.set].Alloc();
    if (!snap)
        return nullptr;
    for (int i = 0; i < 3; ++i)
        if (const uint8_t* b = (const uint8_t*)r.AcquireStateBlock((uint32_t)kSnapSlots[i]))
            memcpy(snap->data[i], b, uniform::BlockBytes(kSnapSlots[i]));
        else
            memset(snap->data[i], 0, kSnapMax);
    if (P.lastSnap && memcmp(P.lastSnap, snap, sizeof(PoolSnap)) == 0)
    {
        P.snaps[P.set].used--; // identical: share the previous one
        return (const uint8_t*)P.lastSnap;
    }
    P.lastSnap = snap;
    return (const uint8_t*)snap;
}

// Helper 0x00850510: returns the unused part to the pool, trims the primitive count and queues the record (not drawn here).
void Commit(GxmRenderer& r, int32_t count)
{
    Pending& p = P.pend;
    if (!p.active)
    {
        FUELGX_LOG("quadpool: CommitRecords without a reservation, ignored\n");
        return;
    }
    VertexSet& s = P.sets[P.set];
    if (count < 0 || (uint32_t)count > p.reserved)
    {
        FUELGX_LOG("quadpool: CommitRecords(%d) of %u reserved, clamped\n", (int)count, p.reserved);
        count = (int32_t)p.reserved;
    }
    const int32_t unused = (int32_t)p.reserved - count;
    int32_t prims = 0;
    switch (p.type)
    {
    case kTypeList: prims = unused / 3; break;  // integer division as in the original: a count that is not a multiple
    case kTypeStrip: prims = unused; break;     // of 3 leaves primCount counting uncommitted records
    default: prims = unused / 2; break;
    }
    p.primCount -= prims;
    const bool quads = p.type == kTypeQuads;
    const int32_t primCount = p.primCount;
    const uint32_t buf = p.buf, start = p.start, type = p.type;
    const bool blend = p.blend;
    // Give the unused tail back (the buffer is still the current one: reservations do not nest).
    s.used -= (uint32_t)unused;
    P.frameRecords -= (uint32_t)unused;
    p = Pending();

    if (primCount <= 0) // the original submits when != 0; a negative count (strip of 1 record) is not drawable
        return;
    const uint32_t indexCount = type == kTypeStrip ? (uint32_t)primCount + 2 : (uint32_t)primCount * 3;
    if (quads && indexCount > kQuadIndexCount)
        return;
    if (!quads && indexCount > kRecordsPerBuffer)
        return;

    LibRecord* rec = static_cast<LibRecord*>(r.Virtual87());
    DrawData* d = AllocDrawData();
    if (!rec || !d)
        return;
    new (d) DrawData();
    d->frame = BuffersFrame();
    d->blend = blend;
    d->snap = TakeSnapshot(r);
    rec->vb = (uint32_t)(uintptr_t)s.bufs[buf].base;
    rec->f04 = (uint32_t)(uintptr_t)(quads ? P.quadIdx.base : P.seqIdx.base); // the original keeps the quad index buffer here only
    rec->data = (uint32_t)(uintptr_t)d;
    rec->magic = kLibRecordMagic;
    rec->primType = quads ? (uint16_t)kTypeList : (uint16_t)type; // quads become a triangle list at the commit
    rec->vertexFormat = kVertexFormatPool;
    rec->f18 = count;
    rec->primCount = primCount;
    rec->f24 = (int32_t)start;
    rec->startVertex = (int32_t)start;
    rec->stride = (int16_t)kRecordBytes;
    CurrentQueueItem().setMaterial((uint32_t)(uintptr_t)CurrentMaterialRecord());
    r.EnqueueDrawItem(rec, 0); // vftable_29(record, pool +0xE): the second argument is 0
}

// Draws a queued pool record in the open scene. State as before the queue existed (no cull, depth ALWAYS, no depth write:
// an inference of the first build, not the flags word of the item, see docs/BACKEND.md); the matrices are the
// snapshot of the commit, put into the live state blocks around the draw.
bool PoolDraw(SceGxmContext* ctx, const LibRecord& rec, const DrawData& d)
{
    if (rec.primCount <= 0)
        return true;
    const bool strip = rec.primType == kTypeStrip;
    const uint32_t indexCount = strip ? (uint32_t)rec.primCount + 2 : (uint32_t)rec.primCount * 3;
    const Program prog = SelectQuadProgram(d.blend);
    if (!prog.vp || !prog.fp)
        return false;
    GxmRenderer* r = g_tt.owner;
    static uint8_t live[3][kSnapMax];
    uint8_t* blk[3] = {nullptr, nullptr, nullptr};
    if (d.snap && r)
        for (int i = 0; i < 3; ++i)
        {
            blk[i] = (uint8_t*)r->AcquireStateBlock((uint32_t)kSnapSlots[i]);
            if (blk[i])
            {
                memcpy(live[i], blk[i], uniform::BlockBytes(kSnapSlots[i]));
                memcpy(blk[i], ((const PoolSnap*)d.snap)->data[i], uniform::BlockBytes(kSnapSlots[i]));
            }
        }
    ApplyClearState(ctx, false, false, 0); // no cull, depth ALWAYS, no depth write (same inference as the 2D path)
    sceGxmSetVertexProgram(ctx, prog.vp);
    sceGxmSetFragmentProgram(ctx, prog.fp);
    UploadUniformsForDraw(ctx, prog.vsProgram, prog.fsProgram, flag::kDefault);
    sceGxmSetVertexStream(ctx, 0, (const uint8_t*)(uintptr_t)rec.vb + (size_t)rec.startVertex * kRecordBytes);
    const int res = sceGxmDraw(ctx, strip ? SCE_GXM_PRIMITIVE_TRIANGLE_STRIP : SCE_GXM_PRIMITIVE_TRIANGLES,
                               SCE_GXM_INDEX_FORMAT_U16, (const void*)(uintptr_t)rec.f04, indexCount);
    ApplyRenderFlags(ctx, flag::kDefault, false);
    for (int i = 0; i < 3; ++i)
        if (blk[i])
        {
            memcpy(blk[i], live[i], uniform::BlockBytes(kSnapSlots[i]));
            r->AcquireStateBlock((uint32_t)kSnapSlots[i]); // marks the block dirty again: the register shadow holds the snapshot
        }
    if (res < 0)
        FUELGX_LOG("FAIL quadpool: sceGxmDraw -> 0x%08X\n", (unsigned)res);
    return true;
}

bool AnyAlphaBelowOne(const QuadVertexRecord* r, uint32_t n)
{
    for (uint32_t i = 0; i < n; ++i)
    {
        float a;
        memcpy(&a, &r[i].dword[7], 4); // the float at byte 0x1C, as the original tests
        if (1.0f > a)
            return true;
    }
    return false;
}

} // namespace

void QuadPoolTerm(SceGxmShaderPatcher* patcher)
{
    if (patcher)
    {
        if (P.fpOpaque) sceGxmShaderPatcherReleaseFragmentProgram(patcher, P.fpOpaque);
        if (P.fpBlend) sceGxmShaderPatcherReleaseFragmentProgram(patcher, P.fpBlend);
        if (P.vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, P.vp);
        if (P.fid) sceGxmShaderPatcherUnregisterProgram(patcher, P.fid);
        if (P.vid) sceGxmShaderPatcherUnregisterProgram(patcher, P.vid);
    }
    for (uint32_t i = 0; i < kQuadPoolSets; ++i)
    {
        for (uint32_t b = 0; b < P.sets[i].count; ++b)
            GpuBlockFree(P.sets[i].bufs[b]);
        free(P.sets[i].bufs);
        for (uint32_t b = 0; b < P.draws[i].allocated; ++b)
            free(P.draws[i].blocks[b]);
        free(P.draws[i].blocks);
        P.data[i].Free();
        P.snaps[i].Free();
    }
    GpuBlockFree(P.quadIdx);
    GpuBlockFree(P.seqIdx);
    P = Pool();
    BuffersTerm();
}

DrawData* AllocDrawData()
{
    SelectSet(BuffersFrame());
    return P.data[P.set].Alloc();
}

// A library record: made by Virtual87 (inside one of its blocks) and marked by the batch or the pool.
bool IsLibRecord(const void* mesh)
{
    const uint8_t* p = static_cast<const uint8_t*>(mesh);
    if (!p || !P.minDrawBlock || p < P.minDrawBlock || p >= P.maxDrawBlock)
        return false;
    for (uint32_t i = 0; i < kQuadPoolSets; ++i)
    {
        const DrawRecordSet& d = P.draws[i];
        for (uint32_t b = 0; b < d.allocated; ++b)
            if (p >= d.blocks[b] && p < d.blocks[b] + kDrawRecordsPerBlock * kDrawRecordBytes)
                return ((p - d.blocks[b]) % kDrawRecordBytes) == 0 && reinterpret_cast<const LibRecord*>(p)->magic == kLibRecordMagic;
    }
    return false;
}

// Draws one queued library record into the open scene. A record from an earlier frame (the engine did not reset the
// queue) is skipped: its vertex memory belongs to the set that is being reused.
bool DrawLibRecord(SceGxmContext* ctx, const void* mesh)
{
    const LibRecord& rec = *static_cast<const LibRecord*>(mesh);
    const DrawData* d = reinterpret_cast<const DrawData*>((uintptr_t)rec.data);
    if (!d || d->frame != BuffersFrame())
    {
        if (!P.warnedStale)
            FUELGX_LOG("queue: a draw item survived its frame (no Virtual5 / Virtual11 reset), skipped\n");
        P.warnedStale = true;
        return true;
    }
    if (rec.vertexFormat == kVertexFormatBatch)
        return Draw2DDrawRecord(ctx, rec, *d);
    if (rec.vertexFormat == kVertexFormatPool)
    {
        EndDraw2DRun(ctx);
        return PoolDraw(ctx, rec, *d);
    }
    return false;
}

// The pool part of the frame reset 0x00858B50: the set starts again (the original unlocks the buffer and flips the set).
void QuadPoolFrameReset()
{
    SelectSet(BuffersFrame());
    if (P.pend.active)
    {
        FUELGX_LOG("quadpool: a reservation was never committed before the frame reset, dropped\n");
        P.pend = Pending();
    }
    VertexSet& s = P.sets[P.set];
    s.cur = -1;
    s.used = 0;
    P.draws[P.set].count = 0;
    P.draws[P.set].usedInLast = 0;
    P.data[P.set].Reset();
    P.snaps[P.set].Reset();
    P.lastSnap = nullptr;
    P.frameRecords = 0;
}

// The pool part of Virtual106 (0x008437A0): the locked buffer is unlocked and nothing is left to write into.
void QuadPoolCloseBuffer()
{
    SelectSet(BuffersFrame());
    VertexSet& s = P.sets[P.set];
    if (s.cur >= 0)
        s.used = kRecordsPerBuffer;
}

void GetQuadPoolStats(QuadPoolStats* out)
{
    if (!out)
        return;
    memset(out, 0, sizeof(*out));
    out->sets = kQuadPoolSets;
    for (uint32_t i = 0; i < kQuadPoolSets; ++i)
    {
        out->buffers[i] = P.sets[i].count;
        out->capacity[i] = P.sets[i].capacity;
        out->bytesAllocated += P.sets[i].count * kBufferBytes;
    }
    out->bytesAllocated += P.quadIdx.size + P.seqIdx.size;
    out->recordsHighWater = P.recordsHighWater;
    out->trimCalls = P.trimCalls;
}

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// Virtuals
// ---------------------------------------------------------------------------------------------------------

// Slot 81. `unused0` / `unused1` are not read by the original either. The original passes the current material and
// fixed vertex-format words (0xF, 0xF) to the helper; they only select shader state, see SelectQuadProgram. The reserved
// range is blended when the current material has flag 0x20 (the blend argument of this slot is 0). No scene is needed:
// the record is queued at the commit and drawn by RenderAndPresent.
QuadVertexRecord* GxmRenderer::ReserveRecords(int32_t count, int32_t, uint32_t primitiveType, int32_t)
{
    if (!initialized_ || count <= 0)
        return nullptr;
    return reinterpret_cast<QuadVertexRecord*>(
        gxm::Reserve(patcher_, frame_, (uint32_t)count, primitiveType, false));
}

// Slot 82, 0x008500C0 -> 0x00850510: queues the record, draws nothing.
void GxmRenderer::CommitRecords(int32_t count)
{
    if (!initialized_)
        return;
    gxm::Commit(*this, count);
}

// Slot 83, 0x008500E0: reserve 3 (strip, blend argument 0), copy, commit 3.
void GxmRenderer::DrawTriangleRecords(const QuadVertexRecord* r0, const QuadVertexRecord* r1,
                                      const QuadVertexRecord* r2)
{
    if (!initialized_ || !r0 || !r1 || !r2)
        return;
    QuadVertexRecord* dst = ReserveRecords(3, 0, PrimitiveTriangleStrip, 0); // strip of 3, as the original
    if (!dst)
        return;
    dst[0] = *r0;
    dst[1] = *r1;
    dst[2] = *r2;
    CommitRecords(3);
}

// Slot 85. triangleCount + 2 records as a strip; blended when any record's alpha (float at +0x1C) is below 1.
void GxmRenderer::DrawStripRecords(const QuadVertexRecord* records, int32_t triangleCount, int32_t)
{
    if (!initialized_ || !records || triangleCount < 1)
        return;
    const uint32_t n = (uint32_t)triangleCount + 2;
    uint8_t* dst = gxm::Reserve(patcher_, frame_, n, PrimitiveTriangleStrip, gxm::AnyAlphaBelowOne(records, n));
    if (!dst)
        return;
    memcpy(dst, records, n * sizeof(QuadVertexRecord));
    gxm::Commit(*this, (int32_t)n);
}

// Slot 86. The decompiled body is the same as slot 85 except for one constant passed to the pool helper (0x18 instead of
// 0xF, the byte stored at renderer +0xD20 when the draw is not blended); what that byte selects is not established, and
// nothing in the built-in program depends on it, so this is the same call as slot 85.
void GxmRenderer::DrawStripRecords2(const QuadVertexRecord* records, int32_t triangleCount, int32_t a3)
{
    DrawStripRecords(records, triangleCount, a3);
}

// Slot 87, 0x0084F630: returns the next free 0x38-byte entry of the per-frame draw-record list selected by
// (+0x10C8 double-buffer byte, +0xD0D). These entries are what EnqueueDrawItem (slot 29) takes. Here: zeroed entries
// from a per-frame-set list, valid until the set is reused. The +0xD0D selector (current pass) is not modelled.
void* GxmRenderer::Virtual87()
{
    if (!initialized_)
        return nullptr;
    gxm::SelectSet(frame_);
    gxm::DrawRecordSet& d = gxm::P.draws[gxm::P.set];
    if (d.count == 0 || d.usedInLast == gxm::kDrawRecordsPerBlock)
    {
        if (d.count == d.allocated) // every allocated block is in use: one more
        {
            if (d.allocated == d.capacity)
            {
                uint32_t cap = d.capacity + 16;
                uint8_t** nb = (uint8_t**)realloc(d.blocks, cap * sizeof(uint8_t*));
                if (!nb)
                    return nullptr;
                d.blocks = nb;
                d.capacity = cap;
            }
            uint8_t* blk = (uint8_t*)malloc(gxm::kDrawRecordsPerBlock * gxm::kDrawRecordBytes);
            if (!blk)
                return nullptr;
            d.blocks[d.allocated] = blk;
            const uint8_t* blkEnd = blk + gxm::kDrawRecordsPerBlock * gxm::kDrawRecordBytes;
            if (!gxm::P.minDrawBlock || blk < gxm::P.minDrawBlock)
                gxm::P.minDrawBlock = blk;
            if (!gxm::P.maxDrawBlock || blkEnd > gxm::P.maxDrawBlock)
                gxm::P.maxDrawBlock = blkEnd;
            d.allocated++;
        }
        d.count++;
        d.usedInLast = 0;
    }
    uint8_t* e = d.blocks[d.count - 1] + (size_t)d.usedInLast * gxm::kDrawRecordBytes;
    d.usedInLast++;
    memset(e, 0, gxm::kDrawRecordBytes);
    return e;
}

// Slot 12, 0x008385D0: shrinks the bookkeeping arrays of the pools to their exact size (the original reallocs its
// packed vectors, among them the buffer lists of the quad pool, and clears their spare counts). No buffer is freed.
// Always returns 0, as the original.
int8_t GxmRenderer::TrimPools()
{
    gxm::P.trimCalls++;
    gxm::BatchTrim();
    for (uint32_t i = 0; i < gxm::kQuadPoolSets; ++i)
    {
        gxm::VertexSet& s = gxm::P.sets[i];
        if (s.capacity > s.count)
        {
            if (s.count == 0)
            {
                free(s.bufs);
                s.bufs = nullptr;
            }
            else if (gxm::GpuBlock* nb = (gxm::GpuBlock*)realloc(s.bufs, s.count * sizeof(gxm::GpuBlock)))
                s.bufs = nb;
            s.capacity = s.count;
        }
        gxm::DrawRecordSet& d = gxm::P.draws[i];
        if (d.capacity > d.allocated)
        {
            if (d.allocated == 0)
            {
                free(d.blocks);
                d.blocks = nullptr;
            }
            else if (uint8_t** nb = (uint8_t**)realloc(d.blocks, d.allocated * sizeof(uint8_t*)))
                d.blocks = nb;
            d.capacity = d.allocated;
        }
    }
    return 0;
}

} // namespace fuelgx
