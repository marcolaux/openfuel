// The frame draw queue and the frame structure: EnqueueDrawItem, GetQueuedItemCount, SetupViewport, Virtual5 / 11 / 14,
// RenderAndPresent (sort, group by target, run the scenes in the order of docs/RENDER_GRAPH.md) and a depth-state test
// draw. Original: 0x0084F5A0 (enqueue), 0x0084F580, 0x00843100, 0x00858AC0 / 0x00858B30 / 0x00858B50, 0x0084FC80,
// 0x00858AE0 -> 0x00858E60 (the frame), 0x008596F0 (radix sort). See docs/BACKEND.md (the
// draw items of the 2D draws, the dynamic batch and the quad pool are drawn from here; Clear calls made outside a scene
// are kept and replayed at the start of the back buffer scene).
#include <psp2/kernel/processmgr.h>
#include <stdlib.h>
#include <string.h>

#include "fuelgx/menu_still.h"
#include "fuelgx/object_haze.h"
#include "fuelgx/headlights.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/retail_decals.h"
#include "fuelgx/retail_shadow.h"
#include "fuelgx/submit_ahead.h"
#include "bitmap_adapt.h"
#include "gxm_headlights.h"
#include "gxm_postfx.h"
#include "gxm_targets_internal.h"
#include "fuelgx/gxm_targets.h"
#include "queue_sort_key.h"

namespace fuelgx
{
namespace gxm
{
namespace
{

constexpr uint32_t kGrow = 0x800;      // records added when a list is full (0x0084F5A0)
constexpr uint32_t kMaxDrawn = 0x8000; // the draw loop clamps a list to this many items (0x00858E60)
constexpr uint8_t kItemCategory = 0x07u, kItemOutsideBeam = 0x08u, kItemFarBeam = 0x80u; // of List::categories
static_assert(static_cast<uint32_t>(kPlayerVehicleCategory) <= kItemCategory, "category bits");
constexpr unsigned kKinds = 26;        // entries of the enabled table (+0x3C4E0, 0x1A)

struct List
{
    QueueItem* items = nullptr;
    uint8_t* categories = nullptr; // per item: GeometryCategory, beam bits, shader tier (bits 4 - 6)
    const float** haze = nullptr;  // per item: CurrentObjectHaze()
    uint32_t count = 0;
    uint32_t spare = 0;
};

struct DebugPipe
{
    SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    SceGxmFragmentProgram* fpU8 = nullptr;  // output register UCHAR4, for U8U8U8U8 targets
    SceGxmFragmentProgram* fpF32 = nullptr; // output register FLOAT, for F32_R targets
    SceGxmFragmentProgram* fpF16 = nullptr; // output register HALF4, for F16x4 targets
    GpuBlock seq;
    bool ready = false;
};

struct PendingClear
{
    int32_t x, y, w, h;
    Vec4f color;
    bool hasColor;
    float depth;
    uint32_t stencil, flags;
};

struct SortNode
{
    uint8_t key[6];
    uint16_t next;
};
static_assert(sizeof(SortNode) == 8, "sort node");

struct QueueState
{
    PendingClear* clears = nullptr; // Clear calls made while no scene was open, in call order
    uint32_t clearCount = 0, clearCap = 0;
    List lists[2][kViewportCount]; // [buffer][viewport]; the original's 12 lists at +0x4A8 * 12 (0x00858B50)
    uint32_t idx = 0;              // byte +0x10C8: the buffer index
    QueueItem cur;                 // the current state block +0xD1C
    QueueCaps caps;
    QueueCallbacks cb;
    uint8_t curKind = 0;           // +0xE30 (persists across frames)
    uint8_t resetArg = 0;          // byte 0x00A659AC, the argument of 0x00858B50
    uint8_t markerMesh[0x20] = {};
    DebugPipe dbg;
    const TargetDescriptor* casterTarget = nullptr; // set between BeginShadowCasters and EndShadowCasters
    uint8_t casterSort = 0, casterRank = 0;
    bool overlay = false, backdrop = false;
    const TargetDescriptor* lightPass = nullptr;    // set between BeginLightPass and EndLightPass
    TargetHandle lightTarget = kNoTarget;           // cleared and drawn before the other targets of this frame
    ViewportRecord casterClears[4];                 // atlas rectangles redrawn in this frame
    uint32_t casterClearCount = 0;
    float casterMask[kMaxShadowMask][2];            // of the first of them (MaskShadowCasters)
    uint32_t casterMaskCorners = 0;
    // Of the frame that is being run, copied while the game thread and the submit thread do not overlap.
    UiDepthTiles uiDepthOfFrame;
    bool menuOfFrame = false;
    WorldStill stillAsked = WorldStill::Off, stillOfFrame = WorldStill::Off;
    // The kept world behind a menu (menu_still.h): slots of the world surfaces; written by RunQueues only.
    struct
    {
        bool held = false;
        uint16_t color = kNoTextureSlot, depth = kNoTextureSlot;
    } still;
    // Reusable per-frame sort/target scratch buffers (avoid allocating 256 KiB every frame).
    SortNode* sortNodes = nullptr;
    uint32_t sortNodesCap = 0;
    uint16_t* orderBuf[kViewportCount] = {};
    TargetHandle* targetBuf[kViewportCount] = {};
    uint32_t vpBufCap[kViewportCount] = {};
};
QueueState g_q;

// Between the blended scene (sort A 2) and the 2D batches (3).
constexpr uint8_t kOverlaySortA = 2u, kOverlaySortB = 0xFFu;

void SyncQueueStateToZState()
{
    if (g_tt.owner)
    {
        RendererZState& zs = g_tt.owner->ZState();
        zs.queueBufferIdx = static_cast<uint8_t>(g_q.idx);
        zs.setCurKind(g_q.curKind);
    }
}

void ResetCurrentItem()
{
    // 0x00858B50: memset 0x110; block[4] = 1; block[5] = 0; block[9] = 0; word +0xA = 0x8F; word +0xE = -1.
    RendererZState::ResetQueueItemDefaults(g_q.cur);
    if (g_tt.owner)
        RendererZState::ResetQueueItemDefaults(g_tt.owner->ZState().currentItem);
}

// 0x00858B50: for every viewport list of the current buffer give the used records back (spare += count) and empty it,
// re-initialise the current state block, reset the dynamic batch and the quad pool. Not done: the object sets (slot 3 of
// the objects at +0x3EB14 / 0x00A7DCB4), the per-list auxiliary queues at +0x3870 and the counters at +0x3C5B8...
void FrameReset(uint8_t arg)
{
    for (List& l : g_q.lists[g_q.idx])
        if (l.count)
        {
            l.spare += l.count;
            l.count = 0;
        }
    ResetCurrentItem();
    SyncQueueStateToZState();
    ResetStateBlockSnapshots();
    g_q.resetArg = arg;
    // The batch and pool parts of 0x00858B50 (M4.cpp): close and reset the dynamic batch, the quad pool starts its set again.
    BatchReset(true);
    QuadPoolFrameReset();
}

// 0x008596F0: LSD radix sort of the singly linked list starting at node 0 over key bytes 0..5, 0xFFFF ends the list.
uint16_t RadixSort(SortNode* nodes)
{
    uint16_t heads[256], tails[256];
    for (uint16_t& h : heads)
        h = 0xFFFF;
    uint16_t head = 0;
    for (int pass = 0; pass < 6; pass++)
    {
        while (head != 0xFFFF)
        {
            SortNode& n = nodes[head];
            const uint8_t k = n.key[pass];
            if (heads[k] == 0xFFFF)
                heads[k] = head;
            else
                nodes[tails[k]].next = head;
            tails[k] = head;
            head = n.next;
        }
        head = 0xFFFF;
        for (int k = 255; k >= 0; k--)
            if (heads[k] != 0xFFFF)
            {
                nodes[tails[k]].next = head;
                head = heads[k];
                heads[k] = 0xFFFF;
            }
    }
    return head;
}

// 0: retail depth order; 1 (default): sort shadow casters + non-discard opaque main draws by (shaderId, material);
// 2: also sort non-blended sortC==0 kDefault main draws (vegetation sortC==1 and blended draws stay intact).
tune::Tunable g_sortByProg("sortbyprog", 1);
// 1: a splash takes a copy of the picture and draws it back, 0: it bends the buffer given up for it (directbb 1)
tune::Tunable gSplashCopy("splashcopy", 0);

// Sorted item indices of one list (draw order), in `out` (capacity n). Key as 0x00858E60 builds it (or program/material
// order for opaque/caster items when sortbyprog != 0).
uint32_t SortList(const List& l, const TargetHandle* targets, const void* markerMesh, SortNode* nodes, uint16_t* out)
{
    uint32_t n = l.count < kMaxDrawn ? l.count : kMaxDrawn;
    if (!n)
        return 0;
    static tune::Tunable sortOrder("sortorder", 1);
    const bool reorder = sortOrder.get() > 0;
    const int sortMode = g_sortByProg.get();
    for (uint32_t i = 0; i < n; ++i)
    {
        const QueueItem& it = l.items[i];
        QueueSortInput in;
        in.sortA = it.sortA();
        in.sortB = it.sortB();
        if (reorder && in.sortA == 1u && in.sortB < 3u)
        {
            const uint16_t rf = it.renderFlags();
            if (rf & flag::kBlend)
                in.sortB = 2u;
            else if (rf & flag::kAlphaTestOff)
                in.sortB = 0u;
            else
                in.sortB = 1u;
        }
        in.sortC = it.sortC();
        in.kind = it.kind();
        in.depthKey = it.depthKey();
        if (sortMode > 0 && in.kind == 1u)
        {
            const void* mesh = reinterpret_cast<const void*>(static_cast<uintptr_t>(it.mesh()));
            if (mesh && mesh != markerMesh && !IsLibRecord(mesh))
            {
                in.is3dMesh = true;
                in.isShadowCaster = (targets[i] == kTargetShadowAtlas);
                in.variant = it.variant();
                in.renderFlags = it.renderFlags();
                in.shaderId = static_cast<const EngineMesh*>(mesh)->shaderId;
                in.material = it.material();
                in.passBlocks = it.stateBlockPtr(0) ^ (it.stateBlockPtr(5) * 0x9E3779B1u) ^
                                (it.stateBlockPtr(8) * 0x85EBCA6Bu);
                in.objectBlock = it.stateBlockPtr(12);
                in.skinBlock = it.stateBlockPtr(19);
            }
        }
        BuildQueueSortKey(in, sortMode, nodes[i].key);
        nodes[i].next = (uint16_t)(i + 1);
    }
    nodes[n - 1].next = 0xFFFF;
    uint16_t h = RadixSort(nodes);
    uint32_t m = 0;
    for (; h != 0xFFFF && m < n; h = nodes[h].next)
        out[m++] = h;
    return m;
}

// The enabled table of 0x00858E60 (+0x3C4E0) for viewport list `v`.
void KindTable(int v, bool* en)
{
    for (unsigned i = 0; i < kKinds; ++i)
        en[i] = true;
    const bool post = v < 4 && g_q.caps.postFx && !g_q.caps.wireframe;
    en[0x15] = en[0x16] = en[0x17] = post;
    en[0xE] = v < 4 && g_q.caps.stencil;
    en[0x14] = g_q.caps.occlusion;
    en[0x12] = true;
}

TargetHandle DefaultTarget(int v)
{
    if (g_tt.vpSet[v] && (g_tt.vp[v].flags & kViewportRenderToTarget) && g_tt.vp[v].target != kNoTarget &&
        EnsureTarget(g_tt.vp[v].target))
        return g_tt.vp[v].target;
    return kTargetBackBuffer;
}

// 0x00854FF0: a descriptor with bind == -1 and a colour target selects it; otherwise the viewport's default target.
TargetHandle ItemTarget(int v, const QueueItem& it, int32_t* passOverride)
{
    *passOverride = 0;
    const uint32_t dp = it.targetDescriptor();
    if (dp)
    {
        const TargetDescriptor* d = reinterpret_cast<const TargetDescriptor*>((uintptr_t)dp);
        *passOverride = d->passOverride;
        if (d->bind == -1 && d->colorTarget >= 0 && d->colorTarget < (TargetHandle)kMaxTargets &&
            EnsureTarget(d->colorTarget))
            return d->colorTarget;
    }
    return DefaultTarget(v);
}

// Scene order of docs/RENDER_GRAPH.md: the shadow atlas first (S0), other off-screen targets in handle order, the back
// buffer (the main scene) last.
unsigned OrderOfTarget(TargetHandle t)
{
    if (t == kTargetShadowAtlas) return 0;
    if (t == kTargetBackBuffer) return 2;
    return 1;
}

} // namespace

bool SamplesBackBufferCopy(const QueueItem& item)
{
    return item.kind() == 0x15 && item.sortA() == kScreenFxSortA && item.sortB() >= kScreenFxSortB &&
           item.sortB() < kLastPictureSortB && !MudOnLastPicture(item);
}

bool MudOnLastPicture(const QueueItem& item)
{
    return item.kind() == 0x15 && item.sortA() == kScreenFxSortA && item.sortB() >= kScreenFxSortB &&
           item.sortB() < kLastPictureSortB && item.sortC() == kMudLastPictureSortC;
}

bool SamplesLastPicture(const QueueItem& item)
{
    return (item.kind() == 0x15 && item.sortA() == kScreenFxSortA && item.sortB() == kLastPictureSortB) || MudOnLastPicture(item);
}

bool AfterPostFx(const QueueItem& item)
{
    return item.sortA() >= 3 || (item.sortA() == kOverlaySortA && item.sortB() == kOverlaySortB);
}

// See GxmRenderer::Clear. Returns false (nothing kept) when the list cannot grow: the caller then clears at once.
bool DeferClear(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth, uint32_t stencil,
                uint32_t flags)
{
    QueueState& q = g_q;
    if (q.clearCount == q.clearCap)
    {
        const uint32_t cap = q.clearCap ? q.clearCap * 2 : 16;
        PendingClear* n = (PendingClear*)realloc(q.clears, cap * sizeof(PendingClear));
        if (!n)
            return false;
        q.clears = n;
        q.clearCap = cap;
    }
    PendingClear& c = q.clears[q.clearCount++];
    c.x = x; c.y = y; c.w = w; c.h = h;
    c.hasColor = color != nullptr;
    c.color = color ? *color : Vec4f{0, 0, 0, 1};
    c.depth = depth;
    c.stencil = stencil;
    c.flags = flags;
    return true;
}

namespace
{
// Runs the kept clears in the open target scene (back buffer, or kTargetMain when scene-copy routing is active),
// full-target viewport, in call order.
void ReplayClears(GxmRenderer& r, TargetHandle expectedTarget = kTargetBackBuffer)
{
    QueueState& q = g_q;
    if (!q.clearCount || g_tt.active != expectedTarget || expectedTarget < 0)
        return;
    ApplyFullViewport(g_tt.t[expectedTarget]);
    const uint32_t n = q.clearCount;
    q.clearCount = 0; // Clear below sees an open scene and draws at once; nothing is added meanwhile
    for (uint32_t i = 0; i < n; ++i)
    {
        const PendingClear c = q.clears[i];
        r.Clear(c.x, c.y, c.w, c.h, c.hasColor ? &c.color : nullptr, c.depth, c.stencil, c.flags);
    }
}
} // namespace

bool QueueInit(GxmRenderer* owner, SceGxmShaderPatcher* patcher)
{
    ResetCurrentItem();
    SyncQueueStateToZState();
    memset(g_q.markerMesh, 0, sizeof(g_q.markerMesh));
    PostFxInit(owner, patcher);
    HeadlightInit(patcher);

    // Depth-state test draw (DrawRectDepth): one vertex program, one fragment program, two output formats.
    static const char* kVs =
        "void main(float3 aPosition, float4 aColor, float4 out vPosition : POSITION, float4 out vColor : COLOR0)\n"
        "{\n"
        "  vPosition = float4(aPosition.x * (2.0f / 960.0f) - 1.0f, 1.0f - aPosition.y * (2.0f / 544.0f), aPosition.z, 1.0f);\n"
        "  vColor = aColor;\n"
        "}\n";
    static const char* kFs = "float4 main(float4 vColor : COLOR0)\n{\n  return vColor;\n}\n";
    DebugPipe& d = g_q.dbg;
    const SceGxmProgram* vs = CompileOrLoad("fuelgx_targets_dbg_vs.cg", kVs, SCE_SHACCCG_PROFILE_VP);
    const SceGxmProgram* fs = CompileOrLoad("fuelgx_targets_dbg_fs.cg", kFs, SCE_SHACCCG_PROFILE_FP);
    if (!vs || !fs)
    {
        FUELGX_LOG("queue: depth test draw not available (Cg compile failed)\n");
        return true;
    }
    int r = sceGxmShaderPatcherRegisterProgram(patcher, vs, &d.vid);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(patcher, fs, &d.fid);
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(vs, "aPosition");
    const SceGxmProgramParameter* aCol = sceGxmProgramFindParameterByName(vs, "aColor");
    if (r < 0 || !aPos || !aCol)
    {
        FUELGX_LOG("queue: depth test draw not available (register 0x%08X)\n", (unsigned)r);
        return true;
    }
    SceGxmVertexAttribute at[2];
    memset(at, 0, sizeof(at));
    at[0].streamIndex = 0; at[0].offset = 0; at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[0].componentCount = 3; at[0].regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    at[1].streamIndex = 0; at[1].offset = 12; at[1].format = SCE_GXM_ATTRIBUTE_FORMAT_U8N;
    at[1].componentCount = 4; at[1].regIndex = sceGxmProgramParameterGetResourceIndex(aCol);
    SceGxmVertexStream st;
    st.stride = 16;
    st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(patcher, d.vid, at, 2, &st, 1, &d.vp);
    const SceGxmBlendInfo blend = MakeBlendInfo((uint8_t)SCE_GXM_COLOR_MASK_ALL);
    if (r >= 0)
        r = sceGxmShaderPatcherCreateFragmentProgram(patcher, d.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, &blend, vs, &d.fpU8);
    if (r < 0)
    {
        FUELGX_LOG("queue: depth test draw not available (program 0x%08X)\n", (unsigned)r);
        return true;
    }
    const int r2 = sceGxmShaderPatcherCreateFragmentProgram(patcher, d.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT,
                                                            SCE_GXM_MULTISAMPLE_NONE, &blend, vs, &d.fpF32);
    if (r2 < 0)
        FUELGX_LOG("queue: no F32_R variant of the depth test draw (0x%08X); F32_R targets cannot be drawn with it\n",
                   (unsigned)r2);
    if (sceGxmShaderPatcherCreateFragmentProgram(patcher, d.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4, SCE_GXM_MULTISAMPLE_NONE,
                                                 &blend, vs, &d.fpF16) < 0)
        FUELGX_LOG("queue: no F16x4 variant of the clear draw\n");
    if (!GpuBlockAlloc(d.seq, FUELGX_MEM_LPDDR, 64, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return true;
    uint16_t* idx = (uint16_t*)d.seq.base;
    static_assert(kMaxShadowMask * sizeof(uint16_t) <= 64u, "DrawPolygonDepth");
    for (uint16_t i = 0; i < kMaxShadowMask; ++i)
        idx[i] = i;
    d.ready = true;
    return true;
}

void QueueTerm(SceGxmShaderPatcher* patcher)
{
    PostFxTerm(patcher);
    HeadlightTerm(patcher);
    DebugPipe& d = g_q.dbg;
    if (patcher)
    {
        if (d.fpF16) sceGxmShaderPatcherReleaseFragmentProgram(patcher, d.fpF16);
        if (d.fpF32) sceGxmShaderPatcherReleaseFragmentProgram(patcher, d.fpF32);
        if (d.fpU8) sceGxmShaderPatcherReleaseFragmentProgram(patcher, d.fpU8);
        if (d.vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, d.vp);
        if (d.fid) sceGxmShaderPatcherUnregisterProgram(patcher, d.fid);
        if (d.vid) sceGxmShaderPatcherUnregisterProgram(patcher, d.vid);
    }
    GpuBlockFree(d.seq);
    free(g_q.clears);
    free(g_q.sortNodes);
    for (int v = 0; v < kViewportCount; ++v)
    {
        free(g_q.orderBuf[v]);
        free(g_q.targetBuf[v]);
    }
    for (auto& buf : g_q.lists)
        for (List& l : buf)
        {
            free(l.items);
            free(l.categories);
            free(l.haze);
            l = List();
        }
    TermStateBlockSnapshots();
    g_q = QueueState();
}

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// Public API
// ---------------------------------------------------------------------------------------------------------
QueueItem& CurrentQueueItem()
{
    return gxm::g_tt.owner ? gxm::g_tt.owner->ZState().currentItem : gxm::g_q.cur;
}
const void* MarkerMesh() { return gxm::g_q.markerMesh; }
void SetQueueCaps(const QueueCaps& caps) { gxm::g_q.caps = caps; }
void SetQueueCallbacks(const QueueCallbacks& cb) { gxm::g_q.cb = cb; }

bool DrawRectDepth(const Vec2f& tl, const Vec2f& br, const Vec4f& color, float z, DepthCompare compare, bool depthWrite)
{
    using namespace gxm;
    const float c[4] = {color.x, color.y, color.z, color.w};
    return g_tt.owner && g_tt.owner->DrawRectDepthImpl(tl.x, tl.y, br.x, br.y, c, z, (int)compare, depthWrite);
}

// ---------------------------------------------------------------------------------------------------------
// Virtuals
// ---------------------------------------------------------------------------------------------------------

namespace
{
// Which draws the original repeats in the shadow pass. Alpha blended meshes do cast. Additive ones (material flag 0x1000)
// have no technique under pass override 7, and the trace has neither billboards nor particles in a slice.
bool CastsShadow(const QueueItem& item, const EngineMesh& mesh)
{
    if (mesh.shaderId == kShaderRotShapeNormal || mesh.shaderId == kShaderRotShapeFront)
        return false;
    uint32_t materialFlags = 0u;
    if (const uint8_t* mat = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(item.material())))
        memcpy(&materialFlags, mat + bitmap::kMatOffFlags, 4u);
    if (materialFlags & 0x1000u)
        return false;
    return (item.renderFlags() & (flag::kBlend | flag::kDepthWrite)) != 0u;
}

// What the headlights light: solid surfaces. Blended meshes and billboards read what lies behind them.
bool LitByHeadlights(const QueueItem& item, const EngineMesh& mesh)
{
    return CastsShadow(item, mesh) && (item.renderFlags() & flag::kDepthWrite) != 0u;
}
} // namespace

// 0x0084F5A0. Stores `mesh` (+0x10 of the current record, 0xD2C) and `a2` (+9, byte 0xD25), sets the chain links (+0x108,
// +0x10C) to -1, grows the list of the current viewport by 0x800 records when it is full, copies the 0x110-byte current
// record into it and returns its index. The list is [buffer idx][viewport]: 0x4A8 + idx + 2 * viewport in the original.
int32_t GxmRenderer::EnqueueDrawItem(const void* mesh, uint32_t a2)
{
    using namespace gxm;
    load_turn::Require("EnqueueDrawItem");
    QueueState& q = g_q;
    const int v = g_tt.curViewport;
    if (v < 0 || v >= kViewportCount)
    {
        FUELGX_LOG("EnqueueDrawItem: current viewport %d is out of range, item dropped\n", v);
        return -1;
    }
    QueueItem& cur = CurrentQueueItem();
    const bool isLib = IsLibRecord(mesh);
    if (q.casterTarget && (!mesh || mesh == q.markerMesh || isLib || !CastsShadow(cur, *static_cast<const EngineMesh*>(mesh))))
        return -1;
    if (q.lightPass && (!mesh || mesh == q.markerMesh || isLib || !LitByHeadlights(cur, *static_cast<const EngineMesh*>(mesh))))
        return -1;
    const uint32_t m = (uint32_t)(uintptr_t)mesh; // 32-bit pointers (the Vita is 32 bit)
    memcpy(cur.raw + 0x10, &m, 4);
    cur.raw[9] = (uint8_t)a2;
    cur.setChain(-1, -1);
    if (mesh && mesh != q.markerMesh && !isLib)
        SnapshotActiveStateBlocks(cur);
    List& l = q.lists[q.idx][v];
    if (l.spare == 0)
    {
        QueueItem* p = (QueueItem*)realloc(l.items, (size_t)(l.count + kGrow) * sizeof(QueueItem));
        if (!p)
        {
            FUELGX_LOG("EnqueueDrawItem: out of memory (list %d, %u items)\n", v, (unsigned)l.count);
            return -1;
        }
        l.items = p;
        uint8_t* c = (uint8_t*)realloc(l.categories, l.count + kGrow);
        if (!c)
            return -1;
        l.categories = c;
        const float** h = (const float**)realloc(l.haze, (size_t)(l.count + kGrow) * sizeof(*h));
        if (!h)
            return -1;
        l.haze = h;
        l.spare = kGrow;
    }
    QueueItem& item = l.items[l.count];
    item = cur;
    if (q.casterTarget)
    {
        item.setKind(1u);
        item.setSort(0u, q.casterSort, q.casterRank);
        item.setVariant(7u);
        // The caster techniques take mask 1, most of them nothing else: without this an object with a specular or normal map
        // has no technique and casts no shadow.
        item.setFeatureMaskOr(1u);
        item.setFeatureMaskAnd(1u);
        item.setTargetDescriptor(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(q.casterTarget)));
        // A blended mesh casts through the alpha test (clip(a - .5) of ph_shadow), without blending.
        const uint32_t kept = (cur.renderFlags() & flag::kBlend) ? cur.renderFlags() & ~static_cast<uint32_t>(flag::kAlphaTestOff)
                                                                 : cur.renderFlags();
        static tune::Tunable skip("casterskip", 0); // 4 = no caster takes the alpha test (diagnosis)
        item.setRenderFlags(static_cast<uint16_t>(
            (kept & (flag::kCullCCW | flag::kCullCW | flag::kAlphaTestOff | flag::kAlphaRef80)) |
            ((static_cast<int>(skip.get()) & 4) ? flag::kAlphaTestOff : 0u) |
            flag::kColorRGB | flag::kColorAlpha | flag::kDepthTest | flag::kDepthWrite | flag::kDepthGreaterEqual));
    }
    else if (q.lightPass)
    {
        item.setKind(1u);
        item.setTargetDescriptor(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(q.lightPass)));
        item.setRenderFlags(static_cast<uint16_t>(cur.renderFlags() & ~static_cast<uint32_t>(flag::kBlend)));
    }
    else if (q.overlay)
        item.setSort(kOverlaySortA, kOverlaySortB, q.backdrop ? 0u : item.sortA() >= 2u ? 2u : 1u); // opaque, then blended
    l.categories[l.count] =
        static_cast<uint8_t>((static_cast<uint32_t>(CurrentShaderTier()) << 4) |
                             (HeadlightCullState().itemOutside ? kItemOutsideBeam : 0u) |
                             (HeadlightCullState().itemFar ? kItemFarBeam : 0u) |
                             (static_cast<uint32_t>(CurrentGeometryCategory()) & kItemCategory));
    l.haze[l.count] = CurrentObjectHaze();
    l.count++;
    l.spare--;
    return (int32_t)(l.count - 1);
}

// 0x0084F580: the count field of the current viewport's list in the current buffer.
int32_t GxmRenderer::GetQueuedItemCount()
{
    using namespace gxm;
    const int v = g_tt.curViewport;
    if (v < 0 || v >= kViewportCount)
        return 0;
    return (int32_t)g_q.lists[g_q.idx][v].count;
}

// 0x00858AC0: device-loss recovery (0x00858DE0, a Direct3D device concern: the Vita has none), then the frame reset
// 0x00858B50 with argument 1.
void GxmRenderer::Virtual5() { gxm::FrameReset(1); }

// 0x00858B30: the frame reset twice with argument 0 (the second call finds empty lists).
void GxmRenderer::Virtual11()
{
    gxm::FrameReset(0);
    gxm::FrameReset(0);
}

// 0x0084FC80. For a pass state whose viewport index (word at +0xD8) is below 4: queue two marker items with the null
// material and the marker mesh (global 0x00A06610): kind 0x17 (post-processing entry) when the post-fx capability is on
// and wireframe is off, and kind 0xE (stencil) with depth key 0 when the stencil capability is on.
void GxmRenderer::Virtual14(const EngineObject* passState)
{
    using namespace gxm;
    if (!passState)
        return;
    uint32_t index;
    memcpy(&index, reinterpret_cast<const uint8_t*>(passState) + 0xD8, 4);
    if (index >= 4)
        return;
    QueueState& q = g_q;
    QueueItem& cur = CurrentQueueItem();
    if (q.caps.postFx && !q.caps.wireframe)
    {
        cur.setKind(0x17);
        SetMaterial(nullptr);
        cur.setMaterial(0);
        EnqueueDrawItem(q.markerMesh, 0);
    }
    if (q.caps.stencil)
    {
        cur.setDepthKey(0.0f);
        cur.setKind(0xE);
        SetMaterial(nullptr);
        cur.setMaterial(0);
        EnqueueDrawItem(q.markerMesh, 0);
    }
}

// 0x0084F750. Stub. The body re-queues the qualifying items of the current list (kinds 0x28..0x3B, flags 2 and 4 set, 0x1000
// clear, one of 17 vertex-format ids) with item byte +6 = 0x14 and a render-target descriptor object that binds the
// G-buffer bitmap (vftable 54) as colour 0 and the Z-buffer bitmap (vftable 56) as colour 1 with pass kind 4. That is the
// two-colour-output path dropped on 2026-12-20 (docs/RENDER_GRAPH.md open question 1), and it also needs engine objects
// created through the handle manager (vftable 40, 54, 56 of the engine factory).
void GxmRenderer::Virtual30() { FUELGX_STUB(); }

// 0x008437A0, called by RenderAndPresent before the queue is drawn (base slot 6, 0x00652900, calls slot 106 first). Not a
// queue reset: it closes and resets the dynamic batch (the open segment's primitive count is written, a new segment opens
// at the next draw) and releases the current pool buffer. Not done: the current objects of the two object sets (+0x3EB14,
// 0x00A7DCB4; engine objects, slot 3).
void GxmRenderer::Virtual106()
{
    gxm::BatchReset(false);
    gxm::QuadPoolCloseBuffer();
}

namespace gxm
{
void ApplyEngineViewportState(GxmRenderer& r, int32_t index, float dt, const ViewportRecord& rec, int32_t effX,
                              int32_t effY, int32_t effW, int32_t effH, uint8_t* slot0Block);
} // namespace gxm

void BeginShadowCasters(const TargetDescriptor* target, uint32_t slice)
{
    gxm::QueueState& q = gxm::g_q;
    q.casterTarget = target;
    q.casterSort = static_cast<uint8_t>(slice);
    q.casterRank = 0u;
    if (q.casterClearCount < sizeof(q.casterClears) / sizeof(q.casterClears[0]))
    {
        ViewportRecord& v = q.casterClears[q.casterClearCount++];
        v = ViewportRecord();
        v.x = target->vpX;
        v.y = target->vpY;
        v.w = target->vpW;
        v.h = target->vpH;
    }
}

void MaskShadowCasters(const float (*corners)[2], uint32_t count)
{
    gxm::QueueState& q = gxm::g_q;
    q.casterMaskCorners = q.casterClearCount == 1u && count >= 3u && count <= kMaxShadowMask ? count : 0u;
    memcpy(q.casterMask, corners, q.casterMaskCorners * sizeof(q.casterMask[0]));
}

void ResumeShadowCasters(const TargetDescriptor* target, uint32_t slice)
{
    gxm::QueueState& q = gxm::g_q;
    q.casterTarget = target;
    q.casterSort = static_cast<uint8_t>(slice);
}

void RankShadowCasters(uint8_t rank) { gxm::g_q.casterRank = rank; }
void EndShadowCasters() { gxm::g_q.casterTarget = nullptr; }
void BeginLightPass(const TargetDescriptor* target)
{
    gxm::g_q.lightPass = target;
    gxm::g_q.lightTarget = target->colorTarget;
}
void EndLightPass() { gxm::g_q.lightPass = nullptr; }
void SetOverlayScene(bool on) { gxm::g_q.overlay = on; }

void SetWorldStill(WorldStill still) { gxm::g_q.stillAsked = still; }
bool WorldStillHeld() { return gxm::g_q.still.held; }

void DrawOverlayBackdrop(Renderer* r, const std::function<void()>& draw)
{
    r->Virtual106(); // the quads before and after belong to other batches
    gxm::g_q.overlay = gxm::g_q.backdrop = true;
    draw();
    r->Virtual106();
    gxm::g_q.overlay = gxm::g_q.backdrop = false;
}

// 0x00843100. Selects the viewport (byte +0xD0D that EnqueueDrawItem and GetQueuedItemCount read), writes the viewport
// state block 0 (0x0084FBE0), performs the overlap clear (flags 5 = ClearTarget | ClearStencil), and when
// rec.hasEngineViewport is true populates slot 32 (ThreadViewportConstant_Z), camera projection/view/basis + motion-blur
// derived constants, slot 4 (ScatterConstant_Z, 0x007816C0 -> 0x0077A0F0), and renderer frustum parameters.
void GxmRenderer::SetupViewport(int32_t index, float dt)
{
    using namespace gxm;
    if (index < 0 || index >= kViewportCount)
    {
        FUELGX_LOG("SetupViewport(%d): index out of range 0..%d\n", (int)index, kViewportCount - 1);
        return;
    }
    g_tt.curViewport = index;
    ZState().activeViewport = static_cast<int8_t>(index);

    ViewportRecord zRec;
    const ViewportRecord* recPtr = nullptr;
    if (g_tt.vpSet[index])
    {
        recPtr = &g_tt.vp[index];
    }
    else
    {
        const ViewportZState& zvp = ZState().viewports[index];
        if (zvp.w <= 0 || zvp.h <= 0)
            return; // nothing to apply: neither SetViewportRecord nor ZState().viewports[index] was configured
        if (zvp.cameraNodeHandle != 0u || zvp.renderTargetHandle != 0u)
            ViewportRecordFromEngine(&zvp, &zRec);
        else
            zRec = zvp.ToViewportRecord();
        recPtr = &zRec;
    }
    const ViewportRecord& rec = *recPtr;
    int32_t x = rec.x, y = rec.y, w = rec.w, h = rec.h;
    if ((rec.flags & kViewportRenderToTarget) &&
        (rec.target != kNoTarget || (rec.hasEngineViewport && ResolveEngineHandle(rec.targetHandle) != nullptr)))
        x = y = 0;

    // 0x0084FBE0: the viewport state block (slot 0): rectangle words +0x28.., half sizes +0x10 / +0x14 (y negated),
    // centre +0x20 / +0x24, inverse back-buffer size +0x18 / +0x1C. The original adds 1 / back-buffer size to the centre
    // (D3D9 half pixel); dropped here (docs/STATE_MAPPING.md 11(e)).
    int32_t bx = x, by = y, bw = w, bh = h;
    // A record with w or h 0 means the whole target (as ApplyViewportToScene); the block gets the effective rectangle, since
    // the 2D draws divide by its half size. Target size: the open scene's target, else the viewport's own target, else the
    // back buffer.
    {
        uint32_t tw = FUELGX_SCREEN_W, th = FUELGX_SCREEN_H;
        const int32_t own = (rec.flags & kViewportRenderToTarget) ? rec.target : kNoTarget;
        const int32_t tIdx = g_tt.active >= 0 ? g_tt.active : own;
        if (tIdx >= 0 && tIdx < (int32_t)kMaxTargets && g_tt.t[tIdx].used)
        {
            tw = g_tt.t[tIdx].width;
            th = g_tt.t[tIdx].height;
        }
        bx = x; by = y; bw = w; bh = h;
        if (w <= 0 || h <= 0)
        {
            bx = by = 0;
            bw = (int32_t)tw;
            bh = (int32_t)th;
        }
    }
    uint8_t* blk0 = (uint8_t*)AcquireStateBlock(0);
    if (blk0)
    {
        auto put16 = [&](unsigned off, int v) { uint16_t u = (uint16_t)v; memcpy(blk0 + off, &u, 2); };
        auto putf = [&](unsigned off, float v) { memcpy(blk0 + off, &v, 4); };
        put16(0x28, bx); put16(0x2A, by); put16(0x2C, bw); put16(0x2E, bh);
        putf(0x10, (float)bw * 0.5f);
        putf(0x14, -(float)bh * 0.5f);
        putf(0x18, 1.0f / (float)FUELGX_SCREEN_W);
        putf(0x1C, 1.0f / (float)FUELGX_SCREEN_H);
        putf(0x20, (float)bx + (float)bw * 0.5f);
        putf(0x24, (float)by + (float)bh * 0.5f);
    }

    if (index > 0)
        for (int i = 0; i < index; ++i)
        {
            if (!g_tt.vpSet[i])
                continue;
            const ViewportRecord& o = g_tt.vp[i];
            const int l = x > o.x ? x : o.x, t = y > o.y ? y : o.y;
            const int r = (x + w) < (o.x + o.w) ? (x + w) : (o.x + o.w);
            const int b = (y + h) < (o.y + o.h) ? (y + h) : (o.y + o.h);
            if (r - l > 0 && b - t > 0)
            {
                static const Vec4f black = {0, 0, 0, 1};
                if (sceneOpen_)
                    ApplyFullViewport(g_tt.t[g_tt.active]);
                // Without a scene Clear keeps the call for the start of the back buffer scene (a device call in the
                // original, before everything the queue draws).
                Clear(x, y, w, h, &black, 1.0f, 0, ClearTarget | ClearStencil);
                break;
            }
        }
    if (rec.hasEngineViewport)
    {
        ApplyEngineViewportState(*this, index, dt, rec, x, y, w, h, blk0);
    }
    else
    {
        const ViewportZState& zvp = ZState().viewports[index];
        ZState().activeFrustum[0] = zvp.invProjX;
        ZState().activeFrustum[1] = zvp.invProjY;
        ZState().activeFrustum[3] = zvp.centerX;
        ZState().activeFrustum[4] = zvp.centerY;
    }
    if (sceneOpen_ && g_tt.active >= 0)
        ApplyViewportToScene(g_tt.t[g_tt.active], rec);
}

// ---------------------------------------------------------------------------------------------------------
// The frame (0x00858AE0 -> 0x00858E60)
// ---------------------------------------------------------------------------------------------------------

// Sorts the lists of the current buffer, groups the items by target and runs one scene per target in graph order
// (shadow atlas, other off-screen targets, back buffer). The original flips the buffer index around its draw loop so that
// anything queued while drawing goes to the other buffer; the same is done here.
namespace
{
// What the queue holds for the world of a picture, for the choice of its size (auto_res.h). False: no world.
bool WorldLoad(uint32_t readIdx, TargetHandle* const* itemTarget, autores::Load& load)
{
    using namespace gxm;
    bool any = false;
    for (int v = 0; v < kViewportCount; ++v)
    {
        const List& l = g_q.lists[readIdx][v];
        const uint32_t n = l.count < kMaxDrawn ? l.count : kMaxDrawn;
        bool en[kKinds];
        KindTable(v, en);
        for (uint32_t i = 0; i < n; ++i)
        {
            const QueueItem& it = l.items[i];
            const void* mesh = reinterpret_cast<const void*>(static_cast<uintptr_t>(it.mesh()));
            if (itemTarget[v][i] != kTargetBackBuffer || it.kind() >= kKinds || !en[it.kind()] || it.kind() == 0x17 ||
                AfterPostFx(it) || !mesh || mesh == g_q.markerMesh)
                continue;
            any = true;
            load.splats += SamplesBackBufferCopy(it) ? 1.0f : 0.0f;
            if (IsLibRecord(mesh)) // 2D batches and the quad pool: dust, smoke, spray
            {
                load.cards += 0.5f * static_cast<float>(static_cast<const LibRecord*>(mesh)->primCount);
                continue;
            }
            const EngineMesh& m = *static_cast<const EngineMesh*>(mesh);
            const float prims = static_cast<float>(m.primCount);
            if (m.shaderId == kShaderRotShapeNormal || m.shaderId == kShaderRotShapeFront)
                load.mist += prims;
            else
            {
                load.draws += 1.0f;
                load.ktris += 0.001f * (m.primType == PrimitiveQuadsPrivate ? 2.0f * prims : prims);
            }
        }
    }
    return any;
}
} // namespace

void GxmRenderer::RunQueues()
{
    using namespace gxm;
    QueueState& q = g_q;
    const uint32_t readIdx = q.idx;
    uint32_t total = 0;
    for (const List& l : q.lists[readIdx])
        total += l.count;
    if (!total)
        return;

    AutoResFrame();
    ResetHandleCache();
    q.idx = 1 - readIdx;
    ZState().queueBufferIdx = static_cast<uint8_t>(q.idx);
    const int savedViewport = g_tt.curViewport; // RunQueues selects each list's viewport; the caller's choice is kept

    uint32_t maxN = 0;
    for (int v = 0; v < kViewportCount; ++v)
    {
        const uint32_t n = q.lists[readIdx][v].count < kMaxDrawn ? q.lists[readIdx][v].count : kMaxDrawn;
        if (n > maxN)
            maxN = n;
    }
    bool ok = true;
    if (maxN > q.sortNodesCap)
    {
        SortNode* sn = static_cast<SortNode*>(realloc(q.sortNodes, sizeof(SortNode) * maxN));
        if (!sn)
            ok = false;
        else
        {
            q.sortNodes = sn;
            q.sortNodesCap = maxN;
        }
    }
    SortNode* nodes = q.sortNodes;
    uint16_t* order[kViewportCount] = {};
    uint32_t orderCount[kViewportCount] = {};
    uint32_t targetMask = 0;
    TargetHandle* itemTarget[kViewportCount] = {};
    for (int v = 0; ok && v < kViewportCount; ++v)
    {
        const List& l = q.lists[readIdx][v];
        if (!l.count)
            continue;
        const uint32_t n = l.count < kMaxDrawn ? l.count : kMaxDrawn;
        if (n > q.vpBufCap[v])
        {
            uint16_t* ob = static_cast<uint16_t*>(realloc(q.orderBuf[v], n * sizeof(uint16_t)));
            TargetHandle* tb = static_cast<TargetHandle*>(realloc(q.targetBuf[v], n * sizeof(TargetHandle)));
            if (!ob || !tb)
            {
                if (ob) q.orderBuf[v] = ob;
                if (tb) q.targetBuf[v] = tb;
                ok = false;
                break;
            }
            q.orderBuf[v] = ob;
            q.targetBuf[v] = tb;
            q.vpBufCap[v] = n;
        }
        order[v] = q.orderBuf[v];
        itemTarget[v] = q.targetBuf[v];
        bool en[kKinds];
        KindTable(v, en);
        for (uint32_t i = 0; i < n; ++i)
        {
            const QueueItem& it = l.items[i];
            int32_t po;
            const TargetHandle t = ItemTarget(v, it, &po);
            itemTarget[v][i] = t;
            if (it.chainHead() < 0 && it.kind() < kKinds && en[it.kind()])
                targetMask |= 1u << t;
        }
        orderCount[v] = SortList(l, itemTarget[v], q.markerMesh, nodes, order[v]);
    }

    perf::Mark(perf::kSecSort);
    if (q.casterClearCount)
        targetMask |= 1u << kTargetShadowAtlas; // a slice without casters still has to be cleared
    if (q.lightTarget != kNoTarget)
        targetMask |= 1u << q.lightTarget;
    const bool routePostFx =
        ok && postfx::IsSceneCopyEnabled() && !postfx::DirectBackBufferEnabled() && EnsureTarget(kTargetMain);
    const unsigned maxStandardPass = routePostFx ? 2u : 3u;
    g_tt.splashSource = kNoTextureSlot;
    if (ok && (targetMask & (1u << kTargetBackBuffer)) && !sceneOpen_ && g_tt.active == kNoTarget)
        postfx::PrepareGlow();

    for (unsigned pass = 0; ok && pass < maxStandardPass; ++pass)
        for (TargetHandle T = 0; T < (TargetHandle)kMaxTargets; ++T)
        {
            if (!(targetMask & (1u << T)) || (T == q.lightTarget ? 0u : OrderOfTarget(T)) != pass)
                continue;
            if (routePostFx && T == kTargetMain)
                continue; // handled by the post-FX Pass 2 graph below
            if (sceneOpen_ && g_tt.active != T)
            {
                // Immediate draws (Clear, DrawQuad2D ...) already opened another scene this frame. GXM allows one scene at
                // a time, so it ends here; if it was the display scene, what it drew is not guaranteed to survive the
                // reopening (colour load behaviour, docs/RENDER_GRAPH.md open question 4).
                FUELGX_LOG("RunQueues: ending the open scene (target %d) to run target %d\n", (int)g_tt.active, (int)T);
                EndTargetScene();
            }
            perf::SetShadowPass(T == kTargetShadowAtlas);
            // Reversed depth: the atlas starts at 0. Only the rectangles redrawn in this frame are cleared, the others
            // keep the colour of an earlier frame.
            const uint32_t casterClears = (T == kTargetShadowAtlas) ? q.casterClearCount : 0u;
            const float bgDepth = casterClears ? 0.0f : 1.0f;
            // The world of this picture smaller, in surfaces of its own (autores): only when it is not begun yet.
            // The world behind a menu: kept and shown (menu_still.h). Any other picture makes the kept one worthless.
            const bool showStill = T == kTargetBackBuffer && q.stillOfFrame == WorldStill::Show && q.still.held;
            if (T == kTargetBackBuffer && !showStill)
                q.still.held = false;
            if (showStill)
                AutoResDecide(autores::Load(), true); // full size, and nothing to learn from, as under any menu
            else if (T == kTargetBackBuffer && !sceneOpen_ && postfx::DirectBackBufferEnabled())
            {
                autores::Load load;
                if (WorldLoad(readIdx, itemTarget, load))
                {
                    const bool depth = q.uiDepthOfFrame.asked || postfx::GlowNeedsDepth();
                    const int step = AutoResDecide(load, q.menuOfFrame || q.stillOfFrame == WorldStill::Take);
                    if (q.stillOfFrame == WorldStill::Take)
                    {
                        if (WorldPassBegin(0, depth))
                            FUELGX_LOG("MENUSTILL kept: %.0f world draws of %.0f k triangles, %.0f cards and %.0f k of mist "
                                       "are left out from the next picture on\n",
                                       static_cast<double>(load.draws), static_cast<double>(load.ktris),
                                       static_cast<double>(load.cards), static_cast<double>(0.001f * load.mist));
                    }
                    else if (step >= 0 || postfx::DirectNightDue()) // the night shift reads the finished world, at any size
                        WorldPassBegin(std::max(step, 0), depth);
                }
            }
            uint32_t casterRows = 0u;
            if (T == kTargetShadowAtlas)
            {
                // The rest of the atlas keeps what it has, without being loaded and stored tile by tile
                for (uint32_t i = 0; i < casterClears; ++i)
                    casterRows = std::max(casterRows, static_cast<uint32_t>(q.casterClears[i].y) + static_cast<uint32_t>(q.casterClears[i].h));
                SetSceneRows(casterRows);
            }
            if (!sceneOpen_ && !BeginTargetScene(T, 0, bgDepth, 0, false))
                continue;
            for (uint32_t i = 0; i < casterClears; ++i)
            {
                ApplyViewportToScene(g_tt.t[T], q.casterClears[i]);
                const float zeroColor[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                // With a mask the depth is as near to the light as can be, and only the polygon is opened again: beside it every caster
                // fails the depth test, and the chip runs no program for its pixels.
                const bool masked = i == 0u && q.casterMaskCorners > 0u;
                DrawRectDepthImpl(0.0f, 0.0f, static_cast<float>(FUELGX_SCREEN_W),
                                  static_cast<float>(FUELGX_SCREEN_H), zeroColor, masked ? 1.0f : 0.0f,
                                  static_cast<int>(DepthCompare::Always), masked);
                if (masked)
                {
                    float at[kMaxShadowMask][2];
                    const float rows = 2.0f * static_cast<float>(kShadowSliceTexels) / static_cast<float>(q.casterClears[i].h);
                    for (uint32_t k = 0u; k < q.casterMaskCorners; ++k)
                    {
                        at[k][0] = q.casterMask[k][0] * static_cast<float>(FUELGX_SCREEN_W);
                        at[k][1] = q.casterMask[k][1] * rows * static_cast<float>(FUELGX_SCREEN_H);
                    }
                    DrawPolygonDepth(at, q.casterMaskCorners, zeroColor, 0.0f, static_cast<int>(DepthCompare::Always), true);
                }
            }
            if (T == q.lightTarget)
            {
                ApplyViewportToScene(g_tt.t[T], ViewportRecord());
                const float black[4] = {0.0f, 0.0f, 0.0f, 0.0f};
                DrawRectDepthImpl(0.0f, 0.0f, static_cast<float>(FUELGX_SCREEN_W),
                                  static_cast<float>(FUELGX_SCREEN_H), black, 0.0f,
                                  static_cast<int>(DepthCompare::Always), false);
            }
            if (T == kTargetBackBuffer)
                ReplayClears(*this, kTargetBackBuffer); // Clear calls made outside a scene this frame, before every item of the scene
            Target& tgt = g_tt.t[T];
            // With directbb=1 the grading comes between the world and the first item of the display on top of it.
            bool gradeDue = false, graded = T != kTargetBackBuffer || !postfx::DirectBackBufferEnabled();
            bool backBufferCopied = false;
            // The grade between the world and what lies on it. A smaller world is enlarged by the same quad, into the
            // display buffer, where the rest follows at full size.
            const auto grade = [&] { // false: no scene to go on in
                if (g_tt.worldStep < 0)
                {
                    uint16_t picture = kNoTextureSlot;
                    if (postfx::DirectGradeNeedsPicture())
                    {
                        // As for the water below: the scene ends and the picture so far goes into another buffer.
                        EndTargetScene();
                        picture = SwapBackBufferWithSpare();
                        if (picture == kNoTextureSlot && BackBufferTextureSlot() != kNoTextureSlot &&
                            postfx::BlitSlotRect(BackBufferTextureSlot(), kTargetScreenCopy, 0.0f, 0.0f,
                                                 static_cast<float>(FUELGX_SCREEN_W), static_cast<float>(FUELGX_SCREEN_H),
                                                 0.0f, 0.0f, 1.0f, 1.0f, false, false))
                            picture = TargetTextureSlot(kTargetScreenCopy);
                        if (!BeginTargetScene(T, 0, 1.0f, 0, false))
                            return false;
                    }
                    postfx::DrawDirectGrade(picture);
                    postfx::DrawGlow();
                    return true;
                }
                EndTargetScene();
                const uint16_t color = WorldColorSlot();
                const uint16_t depth = g_tt.worldDepthStored ? WorldDepthSlot() : kNoTextureSlot;
                WorldPassEnd();
                if (q.stillOfFrame == WorldStill::Take)
                    q.still = {true, color, depth};
                if (!BeginTargetScene(T, 0, 1.0f, 0, false))
                    return false;
                postfx::DrawUpscale(color, depth, q.menuOfFrame ? nullptr : &q.uiDepthOfFrame);
                postfx::DrawGlow();
                return true;
            };
            if (showStill && !graded)
            {
                // No world was queued: the kept one, graded and tinted as of this picture, under everything else.
                postfx::DrawUpscale(q.still.color, q.still.depth, nullptr);
                postfx::DrawGlow();
                graded = true;
            }
            for (int v = 0; v < kViewportCount; ++v)
            {
                if (!orderCount[v])
                    continue;
                const List& l = q.lists[readIdx][v];
                bool en[kKinds];
                KindTable(v, en);
                bool vpApplied = false;
                bool subVpActive = false;
                uint16_t subVpX = 0, subVpY = 0, subVpW = 0, subVpH = 0;
                QueueDrawInfo info;
                info.viewportIndex = v;
                info.viewport = g_tt.vpSet[v] ? g_tt.vp[v] : ViewportRecord();
                info.target = T;
                bool infoHasMainVp = true;
                for (uint32_t k = 0; k < orderCount[v]; ++k)
                {
                    const uint32_t i0 = order[v][k];
                    const QueueItem& head = l.items[i0];
                    if (itemTarget[v][i0] != T || head.chainHead() >= 0 || head.kind() >= kKinds || !en[head.kind()])
                        continue;
                    if (!graded)
                    {
                        if (head.kind() != 0x17 && !AfterPostFx(head))
                            gradeDue = true;
                        else if (gradeDue)
                        {
                            EndDraw2DRun(dev_.ctx);
                            EndItemStateRun();
                            if (!grade())
                                break;
                            graded = true;
                            vpApplied = subVpActive = false;
                        }
                    }
                    if (!vpApplied && !subVpActive)
                    {
                        if (g_tt.vpSet[v])
                            ApplyViewportToScene(tgt, g_tt.vp[v]);
                        else if (v < ZState().nbViewports && ZState().viewports[v].w > 0 && ZState().viewports[v].h > 0)
                            ApplyViewportToScene(tgt, ZState().viewports[v].ToViewportRecord());
                        else
                            ApplyFullViewport(tgt);
                        g_tt.curViewport = v;
                        ZState().activeViewport = static_cast<int8_t>(v);
                        vpApplied = true;
                    }
                    if (head.kind() != q.curKind)
                    {
                        EndDraw2DRun(dev_.ctx);
                        EndItemStateRun();
                        const uint8_t oldKind = q.curKind;
                        if (q.cb.kindChange)
                            q.cb.kindChange(head.kind(), oldKind, v, q.cb.user);
                        q.curKind = head.kind();
                        ZState().setCurKind(q.curKind);
                        PostFxOnKindChange(*this, head.kind(), oldKind, sceneOpen_);
                    }
                    if (T == kTargetBackBuffer && !backBufferCopied && SamplesBackBufferCopy(head) &&
                        postfx::DirectBackBufferEnabled() && sceneOpen_)
                    {
                        // One copy per frame, only while water is on the screen. The scene ends for it, and the picture
                        // is drawn back as after the copies of the post-FX path.
                        backBufferCopied = true;
                        EndDraw2DRun(dev_.ctx);
                        EndItemStateRun();
                        EndTargetScene();
                        // With the spare display buffer the picture so far stays where it is and is sampled there: one
                        // copy of 32 bits a pixel instead of two through the F16x4 screen copy.
                        const uint16_t kept = gSplashCopy.get() > 0 ? kNoTextureSlot : SwapBackBufferWithSpare();
                        if (kept != kNoTextureSlot)
                        {
                            if (!BeginTargetScene(T, 0, 1.0f, 0, false))
                                break;
                            postfx::BlitSlotRect(kept, T, 0.0f, 0.0f, static_cast<float>(FUELGX_SCREEN_W),
                                                 static_cast<float>(FUELGX_SCREEN_H), 0.0f, 0.0f, 1.0f, 1.0f, false,
                                                 true);
                            g_tt.splashSource = kept;
                            vpApplied = false;
                        }
                        else
                        {
                        const uint16_t slot = BackBufferTextureSlot();
                        const bool copied = slot != kNoTextureSlot &&
                                            postfx::BlitSlotRect(slot, kTargetScreenCopy, 0.0f, 0.0f,
                                                                 static_cast<float>(FUELGX_SCREEN_W),
                                                                 static_cast<float>(FUELGX_SCREEN_H), 0.0f, 0.0f, 1.0f,
                                                                 1.0f, false, false);
                        if (!BeginTargetScene(T, 0, 1.0f, 0, false))
                            break;
                        if (copied)
                            postfx::CopyTargetRect(kTargetScreenCopy, T, 0.0f, 0.0f,
                                                   static_cast<float>(FUELGX_SCREEN_W),
                                                   static_cast<float>(FUELGX_SCREEN_H), 0.0f, 0.0f, 1.0f, 1.0f, false,
                                                   true);
                        vpApplied = false;
                        }
                    }
                    // The chain: draw the item, follow +0x10C while the draw routine returns true and the link is >= 0.
                    uint32_t i = i0;
                    for (uint32_t guard = 0; guard < l.count; ++guard)
                    {
                        const QueueItem& it = l.items[i];
                        bool appliedSubVp = false;
                        int32_t passOverride = 0;
                        if (const uint32_t dp = it.targetDescriptor())
                        {
                            const TargetDescriptor* td =
                                reinterpret_cast<const TargetDescriptor*>(static_cast<uintptr_t>(dp));
                            passOverride = td->passOverride;
                            if (td->vpW > 0u && td->vpH > 0u)
                            {
                                if (!subVpActive || td->vpX != subVpX || td->vpY != subVpY || td->vpW != subVpW ||
                                    td->vpH != subVpH)
                                {
                                    if (infoHasMainVp)
                                    {
                                        info.viewport = ViewportRecord();
                                        infoHasMainVp = false;
                                    }
                                    info.viewport.x = static_cast<int32_t>(td->vpX);
                                    info.viewport.y = static_cast<int32_t>(td->vpY);
                                    info.viewport.w = static_cast<int32_t>(td->vpW);
                                    info.viewport.h = static_cast<int32_t>(td->vpH);
                                    info.viewport.flags = 0u;
                                    ApplyViewportToScene(tgt, info.viewport);
                                    subVpActive = true;
                                    subVpX = td->vpX;
                                    subVpY = td->vpY;
                                    subVpW = td->vpW;
                                    subVpH = td->vpH;
                                }
                                appliedSubVp = true;
                                vpApplied = false;
                            }
                        }
                        if (!appliedSubVp)
                        {
                            if (!infoHasMainVp)
                            {
                                info.viewport = g_tt.vpSet[v] ? g_tt.vp[v] : ViewportRecord();
                                infoHasMainVp = true;
                            }
                            if (!vpApplied)
                            {
                                if (g_tt.vpSet[v])
                                    ApplyViewportToScene(tgt, g_tt.vp[v]);
                                else if (v < ZState().nbViewports && ZState().viewports[v].w > 0 &&
                                         ZState().viewports[v].h > 0)
                                    ApplyViewportToScene(tgt, ZState().viewports[v].ToViewportRecord());
                                else
                                    ApplyFullViewport(tgt);
                                g_tt.curViewport = v;
                                ZState().activeViewport = static_cast<int8_t>(v);
                                vpApplied = true;
                                subVpActive = false;
                            }
                        }
                        info.item = &it;
                        info.itemIndex = i;
                        info.marker = it.mesh() == (uint32_t)(uintptr_t)q.markerMesh;
                        info.category = static_cast<uint8_t>(l.categories[i] & kItemCategory);
                        info.outsideBeam = (l.categories[i] & kItemOutsideBeam) != 0u;
                        info.shaderTier = static_cast<uint8_t>((l.categories[i] >> 4) & 7u);
                        info.farBeam = (l.categories[i] & kItemFarBeam) != 0u;
                        info.haze = l.haze[i];
                        info.passOverride = passOverride;
                        bool drawn = true;
                        const void* mesh = (const void*)(uintptr_t)it.mesh();
                        const bool isLib = IsLibRecord(mesh);
                        const bool queued3d = !isLib && !info.marker;
                        if (!queued3d)
                            EndItemStateRun();
                        if (isLib) // 2D draws, dynamic batch, quad pool: drawn by the library
                        {
                            perf::Mark(perf::kSecQueue);
                            drawn = DrawLibRecord(dev_.ctx, mesh);
                            perf::Mark(perf::kSecLib);
                        }
                        else
                        {
                            EndDraw2DRun(dev_.ctx);
                            if (q.cb.draw)
                                drawn = q.cb.draw(info, q.cb.user);
                            else if (info.marker)
                                drawn = true;
                            else
                                drawn = gameshader::DrawQueuedItem(info);
                        }
                        if (!drawn)
                            break;
                        const int32_t next = it.chainNext();
                        if (next < 0 || (uint32_t)(next & 0xFFFF) >= l.count)
                            break;
                        i = (uint32_t)next & 0xFFFF;
                    }
                }
            }
            EndDraw2DRun(dev_.ctx);
            EndItemStateRun();
            if (!graded && gradeDue) // nothing lies on the picture: no menu, so no copy for its tint
            {
                if (g_tt.worldStep >= 0)
                    grade();
                else
                {
                    postfx::DrawDirectGrade();
                    postfx::DrawGlow();
                }
            }
            if (T != kTargetBackBuffer)
                EndTargetScene();
            if (casterRows > 0u && gameshader::IsShadowMapEnabled())
                postfx::SoftenShadow(casterRows);
            perf::SetShadowPass(false);
        }

    // Pass 2 when scene-copy / post-FX routing is active (0x008562C0):
    //   1. Main 3D draws render into kTargetMain (T03, with deferred clears replayed onto T03 and shared S8D24 depth).
    //   2. Screen-copy transitions (kinds 0x10, 0x15, 0x16) end T03 and blit T03 -> T04 (ScreenCopy) & T05 (ShrunkCopy).
    //   3. Post-FX transition (kind 0x17, or before 2D/UI sortA >= 3 items) runs active fx.phl/fx_blur.phl passes and
    //      composites onto kTargetBackBuffer (T01), leaving T01 open for subsequent UI draws.
    if (routePostFx && ((targetMask & ((1u << kTargetBackBuffer) | (1u << kTargetMain))) || q.clearCount))
    {
        // Check if any non-marker item draws to kTargetMain after a mid-scene screen copy (0x10/0x15/0x16), so we know
        // whether to force-store depth when opening kTargetMain.
        bool needsDepthStore = false;
        {
            bool seenCopy = false;
            bool seenPostFx = false;
            for (int v = 0; v < kViewportCount && !needsDepthStore; ++v)
            {
                if (!orderCount[v])
                    continue;
                const List& l = q.lists[readIdx][v];
                bool en[kKinds];
                KindTable(v, en);
                for (uint32_t k = 0; k < orderCount[v]; ++k)
                {
                    const uint32_t i0 = order[v][k];
                    const QueueItem& head = l.items[i0];
                    const TargetHandle itTgt = itemTarget[v][i0];
                    if ((itTgt != kTargetBackBuffer && itTgt != kTargetMain) || head.chainHead() >= 0 ||
                        head.kind() >= kKinds || !en[head.kind()])
                        continue;
                    if (head.kind() == 0x17 || (itTgt != kTargetMain && AfterPostFx(head)))
                    {
                        seenPostFx = true;
                        break;
                    }
                    if (head.kind() == 0x10 || head.kind() == 0x15 || head.kind() == 0x16)
                    {
                        seenCopy = true;
                        continue;
                    }
                    if (seenCopy && !seenPostFx && head.mesh() != (uint32_t)(uintptr_t)q.markerMesh)
                    {
                        needsDepthStore = true;
                        break;
                    }
                }
            }
        }

        if (sceneOpen_ && g_tt.active != kTargetMain)
        {
            FUELGX_LOG("RunQueues: ending the open scene (target %d) to run target %d\n", (int)g_tt.active,
                       (int)kTargetMain);
            EndTargetScene();
        }
        const uint32_t mainOpenFlags = needsDepthStore ? kSceneDepthForceStore : 0u;
        bool onMain = sceneOpen_ || BeginTargetScene(kTargetMain, mainOpenFlags, 1.0f, 0, false);
        bool composited = false;
        if (onMain)
            ReplayClears(*this, kTargetMain);

        auto doScreenCopy = [&](uint8_t triggerKind) {
            EndDraw2DRun(dev_.ctx);
            EndItemStateRun();
            if (sceneOpen_ && g_tt.active == kTargetMain)
                EndTargetScene();
            if (postfx::CopyTarget(kTargetMain, kTargetScreenCopy, true))
            {
                PostFxNoteScreenCopy(triggerKind);
            }
            perf::Mark(perf::kSecPost);
        };

        auto doPostFxComposite = [&]() {
            if (composited)
                return;
            EndDraw2DRun(dev_.ctx);
            EndItemStateRun();
            if (sceneOpen_ && g_tt.active == kTargetMain)
                EndTargetScene();
            postfx::RunPostFxChain(kTargetMain, kTargetBackBuffer, true);
            if (!sceneOpen_ || g_tt.active != kTargetBackBuffer)
            {
                if (sceneOpen_)
                    EndTargetScene();
                BeginTargetScene(kTargetBackBuffer, 0, 1.0f, 0, false);
            }
            onMain = false;
            composited = true;
            perf::Mark(perf::kSecPost);
        };

        for (int v = 0; v < kViewportCount; ++v)
        {
            if (!orderCount[v])
                continue;
            const List& l = q.lists[readIdx][v];
            bool en[kKinds];
            KindTable(v, en);
            bool vpApplied = false;
            QueueDrawInfo info;
            info.viewportIndex = v;
            info.viewport = g_tt.vpSet[v] ? g_tt.vp[v] : ViewportRecord();
            for (uint32_t k = 0; k < orderCount[v]; ++k)
            {
                const uint32_t i0 = order[v][k];
                const QueueItem& head = l.items[i0];
                const TargetHandle itTgt = itemTarget[v][i0];
                if ((itTgt != kTargetBackBuffer && itTgt != kTargetMain) || head.chainHead() >= 0 ||
                    head.kind() >= kKinds || !en[head.kind()])
                    continue;

                const bool explicitMain = (itTgt == kTargetMain);
                const bool isPostUi = (!explicitMain && AfterPostFx(head));
                if (onMain && isPostUi)
                {
                    doPostFxComposite();
                    vpApplied = false;
                }

                if (head.kind() != q.curKind)
                {
                    EndDraw2DRun(dev_.ctx);
                    EndItemStateRun();
                    const uint8_t oldKind = q.curKind;
                    if (q.cb.kindChange)
                        q.cb.kindChange(head.kind(), oldKind, v, q.cb.user);
                    q.curKind = head.kind();
                    ZState().setCurKind(q.curKind);
                    PostFxOnKindChange(*this, head.kind(), oldKind, sceneOpen_);
                    if (onMain && (head.kind() == 0x10 || head.kind() == 0x15 || head.kind() == 0x16))
                    {
                        doScreenCopy(head.kind());
                        vpApplied = false;
                    }
                    else if (onMain && head.kind() == 0x17)
                    {
                        doPostFxComposite();
                        vpApplied = false;
                    }
                }
                else if (onMain && head.kind() == 0x17)
                {
                    doPostFxComposite();
                    vpApplied = false;
                }

                // Execute the chain; skip reopening kTargetMain if the item is a pure marker after a screen copy.
                uint32_t i = i0;
                for (uint32_t guard = 0; guard < l.count; ++guard)
                {
                    const QueueItem& it = l.items[i];
                    const bool isMarker = (it.mesh() == (uint32_t)(uintptr_t)q.markerMesh);
                    if (onMain && !sceneOpen_)
                    {
                        if (isMarker)
                        {
                            if (q.cb.draw)
                            {
                                QueueDrawInfo info;
                                info.item = &it;
                                info.viewportIndex = v;
                                info.viewport = g_tt.vpSet[v] ? g_tt.vp[v] : ViewportRecord();
                                info.target = kNoTarget;
                                info.itemIndex = i;
                                info.marker = true;
                                ItemTarget(v, it, &info.passOverride);
                                q.cb.draw(info, q.cb.user);
                            }
                            break;
                        }
                        const uint32_t resumeFlags = kSceneDepthForceLoad | (needsDepthStore ? kSceneDepthForceStore : 0u);
                        if (!BeginTargetScene(kTargetMain, resumeFlags, 1.0f, 0, false))
                            break;
                        EndItemStateRun();
                        // Restore colour from T04 so resumed draws keep earlier pixels regardless of tile colour load.
                        postfx::CopyTargetRect(kTargetScreenCopy, kTargetMain, 0.0f, 0.0f,
                                               static_cast<float>(FUELGX_SCREEN_W), static_cast<float>(FUELGX_SCREEN_H),
                                               0.0f, 0.0f, 1.0f, 1.0f, false, true);
                        vpApplied = false;
                    }
                    if (!vpApplied && sceneOpen_ && g_tt.active >= 0)
                    {
                        Target& activeTgt = g_tt.t[g_tt.active];
                        if (g_tt.vpSet[v])
                            ApplyViewportToScene(activeTgt, g_tt.vp[v]);
                        else if (v < ZState().nbViewports && ZState().viewports[v].w > 0 && ZState().viewports[v].h > 0)
                            ApplyViewportToScene(activeTgt, ZState().viewports[v].ToViewportRecord());
                        else
                            ApplyFullViewport(activeTgt);
                        g_tt.curViewport = v;
                        ZState().activeViewport = static_cast<int8_t>(v);
                        vpApplied = true;
                    }
                    info.item = &it;
                    info.target = g_tt.active;
                    info.itemIndex = i;
                    info.marker = isMarker;
                    info.category = static_cast<uint8_t>(l.categories[i] & kItemCategory);
                    info.outsideBeam = (l.categories[i] & kItemOutsideBeam) != 0u;
                    info.shaderTier = static_cast<uint8_t>((l.categories[i] >> 4) & 7u);
                    info.farBeam = (l.categories[i] & kItemFarBeam) != 0u;
                    info.haze = l.haze[i];
                    if (const uint32_t dp = it.targetDescriptor())
                        info.passOverride =
                            reinterpret_cast<const TargetDescriptor*>(static_cast<uintptr_t>(dp))->passOverride;
                    else
                        info.passOverride = 0;
                    bool drawn = true;
                    const void* mesh = (const void*)(uintptr_t)it.mesh();
                    const bool isLib = IsLibRecord(mesh);
                    const bool queued3d = !isLib && !info.marker;
                    if (!queued3d)
                        EndItemStateRun();
                    if (isLib)
                    {
                        perf::Mark(perf::kSecQueue);
                        drawn = DrawLibRecord(dev_.ctx, mesh);
                        perf::Mark(perf::kSecLib);
                    }
                    else
                    {
                        EndDraw2DRun(dev_.ctx);
                        if (q.cb.draw)
                            drawn = q.cb.draw(info, q.cb.user);
                        else if (info.marker)
                            drawn = true;
                        else
                            drawn = gameshader::DrawQueuedItem(info);
                    }
                    if (!drawn)
                        break;
                    const int32_t next = it.chainNext();
                    if (next < 0 || (uint32_t)(next & 0xFFFF) >= l.count)
                        break;
                    i = (uint32_t)next & 0xFFFF;
                }
            }
        }
        if (!composited)
            doPostFxComposite();
    }

    EndDraw2DRun(dev_.ctx);
    EndItemStateRun();
    perf::Mark(perf::kSecQueue);
    perf::Mark(perf::kSecLoop);
    q.casterClearCount = 0;
    q.casterMaskCorners = 0;
    q.lightTarget = kNoTarget;
    gxm::SetLightBufferSlot(kNoTextureSlot);
    gxm::SetFastHeadlights(false);
    gxm::SetFarShade(nullptr, nullptr, nullptr);
    q.idx = readIdx;
    ZState().queueBufferIdx = static_cast<uint8_t>(q.idx);
    g_tt.curViewport = savedViewport;
    ZState().activeViewport = static_cast<int8_t>(savedViewport);
}

namespace
{

// Test aid: the submit thread begins when the game thread waits for it, after this many ms at the latest. It then reads after
// everything the game writes in between.
tune::Tunable gSubmitDelay("submitdelay", 0);
tune::Tunable gSubmitAhead("submitahead", 0); // 1 = the queue goes to the GPU on its own thread while the next step is computed

struct SubmitThread
{
    SceUID thread = -1, wake = -1, done = -1;
    GxmRenderer* renderer = nullptr;
    int gameThread = -1;
    bool allowed = false, busy = false, failed = false;
    uint32_t awaited = 0u; // 1: the game thread waits for it
    uint32_t running = 0u; // 1 from the start of a frame until the thread itself is through with it
    // Of the frame that is through, by the thread that runs the queue
    uint32_t micros = 0u;                       // for the queue
    uint64_t blockedFrom = 0u, blockedTo = 0u;  // in the end of the frame, where the display queue may be full
    // Of the last frame, for the game thread
    uint32_t lastMicros = 0u, blockedMicros = 0u;
} g_submit;

int SubmitMain(SceSize, void*)
{
    while (sceKernelWaitSema(g_submit.wake, 1, nullptr) >= 0)
    {
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        for (int ms = gSubmitDelay.get(); ms > 0 && !__atomic_load_n(&g_submit.awaited, __ATOMIC_ACQUIRE); --ms)
            sceKernelDelayThread(1000u);
        g_submit.renderer->SubmitFrame();
        __atomic_store_n(&g_submit.running, 0u, __ATOMIC_RELEASE);
        sceKernelSignalSema(g_submit.done, 1);
    }
    return 0;
}

bool StartSubmitThread()
{
    if (g_submit.thread >= 0 || g_submit.failed)
        return g_submit.thread >= 0;
    g_submit.gameThread = sceKernelGetThreadId();
    g_submit.wake = sceKernelCreateSema("fuelgx_submit_wake", 0, 0, 1, nullptr);
    g_submit.done = sceKernelCreateSema("fuelgx_submit_done", 0, 0, 1, nullptr);
    if (g_submit.wake >= 0 && g_submit.done >= 0) // the stack is for a shader that has to be compiled
        g_submit.thread = sceKernelCreateThread("fuelgx_submit", SubmitMain, sceKernelGetThreadCurrentPriority(), 512 * 1024, 0,
                                                SCE_KERNEL_CPU_MASK_USER_ALL, nullptr);
    if (g_submit.thread >= 0)
        perf::PlaceWorker(g_submit.thread, "submit");
    if (g_submit.thread < 0 || sceKernelStartThread(g_submit.thread, 0, nullptr) < 0)
    {
        FUELGX_LOG("submit thread: not started (0x%08X)\n", (unsigned)g_submit.thread);
        g_submit.thread = -1;
        g_submit.failed = true;
    }
    return g_submit.thread >= 0;
}

void TakeSubmitTimes(uint64_t waitedSince)
{
    const uint64_t from = g_submit.blockedFrom > waitedSince ? g_submit.blockedFrom : waitedSince;
    g_submit.lastMicros = g_submit.micros;
    g_submit.blockedMicros = g_submit.blockedTo > from ? static_cast<uint32_t>(g_submit.blockedTo - from) : 0u;
    PublishFrameStats();
}

} // namespace

void AllowSubmitAhead() { g_submit.allowed = true; }

bool SubmitRunning() { return __atomic_load_n(&g_submit.running, __ATOMIC_ACQUIRE) != 0u; }

void FinishSubmit()
{
    if (!g_submit.busy || sceKernelGetThreadId() != g_submit.gameThread)
        return;
    const uint64_t start = sceKernelGetProcessTimeWide();
    __atomic_store_n(&g_submit.awaited, 1u, __ATOMIC_RELEASE);
    sceKernelWaitSema(g_submit.done, 1, nullptr);
    __atomic_thread_fence(__ATOMIC_ACQUIRE);
    g_submit.busy = false;
    perf::AddColumn(perf::kColJoin, static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start));
    TakeSubmitTimes(start);
}

void FinishSubmitFor(const char* what)
{
    if (!g_submit.busy || sceKernelGetThreadId() != g_submit.gameThread)
        return;
    static uint32_t logged = 0u;
    if (logged < 20u)
    {
        ++logged;
        FUELGX_LOG("FAIL submit thread: %s without FinishSubmit\n", what);
    }
    FinishSubmit();
}

void GxmRenderer::SubmitFrame()
{
    using namespace gxm;
    if (sceneOpen_ && g_tt.active != kTargetBackBuffer)
    {
        FUELGX_LOG("RenderAndPresent: the scene of target %d was left open, ending it\n", (int)g_tt.active);
        EndTargetScene();
    }
    const uint64_t start = sceKernelGetProcessTimeWide();
    RunQueues();
    g_submit.micros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
    EnsureScene();
    ReplayClears(*this); // a frame without queued back buffer items still runs its Clear calls
    g_submit.blockedFrom = sceKernelGetProcessTimeWide();
    EndFrame();
    g_submit.blockedTo = sceKernelGetProcessTimeWide();
}

void GxmRenderer::RenderAndPresent(float)
{
    if (!initialized_)
        return;
    perf::Mark(perf::kSecHud); // the caller's last part; not in RunQueues, which may be on the submit thread
    FinishSubmit();
    perf::Mark(perf::kSecJoin);
    load_turn::Require("RenderAndPresent");
    Virtual106(); // base slot 6 (0x00652900) calls slot 106 first: the open batch segment is closed
    gxm::g_q.uiDepthOfFrame = gxm::TakeUiDepthAsked();
    gxm::g_q.menuOfFrame = postfx::MenuOverPicture();
    gxm::g_q.stillOfFrame = gxm::g_q.stillAsked;
    gxm::g_q.stillAsked = WorldStill::Off;
    postfx::HandOverGlow();
    perf::SubmitBegins();
    fuelgx_device_hand_over();
    const bool ahead = g_submit.allowed && gSubmitAhead.get() > 0 && !perf::Laps() && StartSubmitThread();
    g_submit.allowed = false;
    uint32_t presentMicros = 0u;
    if (ahead)
    {
        presentMicros = g_submit.blockedMicros; // while this frame waited for the one before
        g_submit.renderer = this;
        g_submit.busy = true;
        g_submit.running = 1u;
        g_submit.awaited = 0u;
        __atomic_thread_fence(__ATOMIC_RELEASE);
        sceKernelSignalSema(g_submit.wake, 1);
    }
    else
    {
        SubmitFrame();
        TakeSubmitTimes(0u);
        presentMicros = g_submit.blockedMicros;
    }
    const uint64_t waitStart = sceKernelGetProcessTimeWide();
    fuelgx_device_wait_lead();
    const uint64_t waitEnd = sceKernelGetProcessTimeWide();
    presentMicros += static_cast<uint32_t>(waitEnd - waitStart);
    postfx::NotePictureTime(waitEnd, presentMicros); // here and not in EndFrame, which the submit thread runs
    g_submit.blockedMicros = 0u;
    perf::Mark(perf::kSecPresent);
    AddFrameSubmitMicros(g_submit.lastMicros);
    AddFramePresentMicros(presentMicros);
    if (perf::Enabled())
    {
        const FrameGeometryStats drawn = GetFrameGeometryStats(false);
        static_assert(perf::kGeometryKinds == kGeometryCategoryCount, "csv columns");
        perf::SetFrameDraws(drawn.draws);
        perf::SetFrameGeometry(drawn.categoryDraws, drawn.categoryTriangles, drawn.categoryVertices);
        perf::FrameEnd(presentMicros, g_submit.lastMicros);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Depth-state test draw
// ---------------------------------------------------------------------------------------------------------
bool GxmRenderer::DrawRectDepthImpl(float x0, float y0, float x1, float y1, const float* rgba, float z, int compare,
                                    bool depthWrite)
{
    const float corners[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
    return DrawPolygonDepth(corners, 4u, rgba, z, compare, depthWrite);
}

bool GxmRenderer::DrawPolygonDepth(const float (*corners)[2], uint32_t count, const float* rgba, float z, int compare, bool depthWrite)
{
    using namespace gxm;
    DebugPipe& d = g_q.dbg;
    if (!sceneOpen_ || g_tt.active < 0 || !d.ready)
        return false;
    EndItemStateRun();
    const Target& t = g_tt.t[g_tt.active];
    SceGxmFragmentProgram* fp = t.color == TargetColorFormat::F32_R   ? d.fpF32
                                : t.color == TargetColorFormat::F16x4 ? d.fpF16
                                                                      : d.fpU8;
    if (!fp)
        return false;
    auto q8 = [](float v) -> uint32_t {
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        return (uint32_t)(v * 255.0f + 0.5f);
    };
    const uint32_t col = q8(rgba[0]) | (q8(rgba[1]) << 8) | (q8(rgba[2]) << 16) | (q8(rgba[3]) << 24);
    struct V { float x, y, z; uint32_t c; };
    V* v = (V*)ring_.Alloc(count * sizeof(V), 16);
    if (!v)
        return false;
    z = ClipZForDepth(z); // z is a D3D depth value 0..1
    for (uint32_t i = 0u; i < count; ++i) // from both sides in turn, as a strip
    {
        const float* at = corners[(i & 1u) ? 1u + i / 2u : (count - i / 2u) % count];
        v[i] = {at[0], at[1], z, col};
    }
    static const SceGxmDepthFunc kFunc[] = {SCE_GXM_DEPTH_FUNC_ALWAYS, SCE_GXM_DEPTH_FUNC_LESS,
                                            SCE_GXM_DEPTH_FUNC_LESS_EQUAL, SCE_GXM_DEPTH_FUNC_GREATER,
                                            SCE_GXM_DEPTH_FUNC_GREATER_EQUAL};
    SceGxmContext* ctx = dev_.ctx;
    ApplyClearState(ctx, false, false, 0); // cull none, stencil untouched
    sceGxmSetFrontDepthFunc(ctx, kFunc[compare]);
    sceGxmSetBackDepthFunc(ctx, kFunc[compare]);
    const SceGxmDepthWriteMode w = depthWrite ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED;
    sceGxmSetFrontDepthWriteEnable(ctx, w);
    sceGxmSetBackDepthWriteEnable(ctx, w);
    sceGxmSetVertexProgram(ctx, d.vp);
    sceGxmSetFragmentProgram(ctx, fp);
    sceGxmSetVertexStream(ctx, 0, v);
    const int r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, d.seq.base, count);
    ApplyRenderFlags(ctx, flag::kDefault, false);
    if (r < 0)
        FUELGX_LOG("FAIL DrawRectDepth: sceGxmDraw -> 0x%08X\n", (unsigned)r);
    return r >= 0;
}

} // namespace fuelgx
