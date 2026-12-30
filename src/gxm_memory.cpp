// CDRAM / LPDDR / USSE memory with pooled 2 MiB LPDDR & CDRAM slab sub-allocation.
#include "fuelgx/background_job.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/log_seldom.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/spare_blocks.h"
#include "fuelgx/tunable.h"
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#include <algorithm>
#include <atomic>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuelgx/gxm_textures.h"
#include "gxm_internal.h"

#define ALIGN_UP(x, a) (((x) + ((a) - 1u)) & ~((a) - 1u))

using namespace fuelgx;

namespace
{

// For tests: main memory counts as full once the GPU has this many MiB of it (0: only when it is). -1: nothing
// goes to the video memory in its place, as up to baaa92ce.
fuelgx::tune::Tunable g_mainFull("mainfull", 0);

constexpr uint32_t kSlabBytes = 2u * 1024u * 1024u;
constexpr uint32_t kMaxSliceReqBytes = 256u * 1024u;
constexpr uint32_t kLpddrMaxPoolAlign = 4096u;
constexpr uint32_t kCdramMaxPoolAlign = 256u * 1024u;
constexpr uint32_t kLpddrMinGranularity = 64u;
constexpr uint32_t kCdramMinGranularity = 256u;

// Synthetic positive SceUID prefix for sub-allocated slices. Vita3K's SceSysmem assigns real kernel SceUIDs with bit 30
// set (0x40000001..), so we use the 7-bit prefix 0x7E000000 (bits 24..30 == 0x7E, bit 31 == 0 => uid > 0), an 8-bit
// generation in bits 16..23, and a 16-bit slice index in bits 0..15, and also check tracked direct blocks first.
constexpr uint32_t kSliceUidPrefixMask = 0xFF000000u;
constexpr uint32_t kSliceUidTag = 0x7E000000u;
constexpr uint32_t kSliceIdxMask = 0x0000FFFFu;

struct FreeSpan
{
    uint32_t off;
    uint32_t len;
};

struct Slab
{
    int kind = 0;
    SceGxmMemoryAttribFlags attr = (SceGxmMemoryAttribFlags)0;
    SceUID kernelUid = -1;
    uint8_t* base = nullptr;
    uint32_t activeSlices = 0;
    uint32_t usedBytes = 0;
    FreeSpan* spans = nullptr;
    uint32_t spanCount = 0;
    uint32_t spanCap = 0;
    Slab* next = nullptr;
};

struct SliceRecord
{
    Slab* slab = nullptr;
    void* base = nullptr;
    uint32_t offset = 0;
    uint32_t size = 0;
    SceUID uid = -1;
    uint16_t gen = 0;
    bool inUse = false;
};

struct DirectBlockRecord
{
    SceUID uid = -1;
    void* base = nullptr;
    int kind = 0;
    uint32_t size = 0;
};

struct KindStats
{
    uint32_t liveBytes = 0;
    uint32_t peakBytes = 0;
    uint32_t liveBlockBytes = 0;
    uint32_t peakBlockBytes = 0;
    uint32_t liveBlocks = 0;
    uint32_t peakBlocks = 0;
    uint32_t liveSliceBytes = 0;
    uint32_t peakSliceBytes = 0;
    uint32_t liveSlices = 0;
};

Slab* g_slabs = nullptr;
SliceRecord* g_slices = nullptr;
uint32_t g_sliceCount = 0;
uint32_t g_sliceCap = 0;
uint32_t* g_sliceFree = nullptr;
uint32_t g_sliceFreeCount = 0;
uint32_t g_sliceFreeCap = 0;

DirectBlockRecord* g_direct = nullptr;
uint32_t g_directCount = 0;
uint32_t g_directCap = 0;

KindStats g_lpddrStats;
KindStats g_cdramStats;

KindStats& StatsFor(int kind)
{
    return (kind == FUELGX_MEM_CDRAM) ? g_cdramStats : g_lpddrStats;
}

void BumpPeak(uint32_t live, uint32_t& peak)
{
    if (live > peak)
        peak = live;
}

constexpr int64_t kMiB = 1024 * 1024;

int64_t FreeMemory(int kind) // below zero when the program has more than its share; without an answer nothing is free
{
    SceKernelFreeMemorySizeInfo left;
    memset(&left, 0, sizeof(left));
    left.size = sizeof(left);
    if (sceKernelGetFreeMemorySize(&left) < 0)
        return 0;
    return kind == FUELGX_MEM_CDRAM ? left.size_cdram : left.size_user;
}

// Less than the 16 MiB gxm_texture.cpp leaves: a mesh that is missing is a hole in the world, a texture comes later.
bool VideoHasRoom(uint32_t bytes)
{
    const uint32_t block = bytes <= kMaxSliceReqBytes ? kSlabBytes : ALIGN_UP(bytes, 256u * 1024u); // small ones may need a new slab
    return FreeMemory(FUELGX_MEM_CDRAM) >= 8 * kMiB + static_cast<int64_t>(block);
}

// A new block that would take the last 8 MiB of main memory goes to the video memory while that has room. Not without `attr`:
// USSE memory is mapped by its own call.
bool LeaveMain(int kind, uint32_t blockBytes, SceGxmMemoryAttribFlags attr)
{
    if (kind != FUELGX_MEM_LPDDR || attr == 0 || g_mainFull.get() < 0)
        return false;
    const uint64_t most = static_cast<uint64_t>(g_mainFull.get() > 0 ? g_mainFull.get() : 0) * kMiB;
    const bool full = (most != 0u && g_lpddrStats.liveBlockBytes + static_cast<uint64_t>(blockBytes) > most) ||
                      FreeMemory(kind) < 8 * kMiB + static_cast<int64_t>(blockBytes);
    return full && VideoHasRoom(blockBytes);
}

GpuMemoryLow g_low;

void NoteKernelBlockAlloc(int kind, uint32_t blockBytes, bool alsoCountLogicalBytes)
{
    SceKernelFreeMemorySizeInfo left;
    memset(&left, 0, sizeof(left));
    left.size = sizeof(left);
    if (sceKernelGetFreeMemorySize(&left) >= 0)
    {
        g_low.mainKiB = std::min(g_low.mainKiB, static_cast<int32_t>(left.size_user) / 1024);
        g_low.videoKiB = std::min(g_low.videoKiB, static_cast<int32_t>(left.size_cdram) / 1024);
    }
    KindStats& s = StatsFor(kind);
    s.liveBlocks += 1u;
    BumpPeak(s.liveBlocks, s.peakBlocks);
    s.liveBlockBytes += blockBytes;
    BumpPeak(s.liveBlockBytes, s.peakBlockBytes);
    if (alsoCountLogicalBytes)
    {
        s.liveBytes += blockBytes;
        BumpPeak(s.liveBytes, s.peakBytes);
    }
}

void NoteKernelBlockFree(int kind, uint32_t blockBytes, bool alsoCountLogicalBytes)
{
    KindStats& s = StatsFor(kind);
    if (s.liveBlocks > 0)
        s.liveBlocks -= 1u;
    s.liveBlockBytes = (s.liveBlockBytes >= blockBytes) ? (s.liveBlockBytes - blockBytes) : 0u;
    if (alsoCountLogicalBytes)
        s.liveBytes = (s.liveBytes >= blockBytes) ? (s.liveBytes - blockBytes) : 0u;
}

void NoteSliceAlloc(int kind, uint32_t sliceBytes)
{
    KindStats& s = StatsFor(kind);
    s.liveSlices += 1u;
    s.liveSliceBytes += sliceBytes;
    BumpPeak(s.liveSliceBytes, s.peakSliceBytes);
    s.liveBytes += sliceBytes;
    BumpPeak(s.liveBytes, s.peakBytes);
}

void NoteSliceFree(int kind, uint32_t sliceBytes)
{
    KindStats& s = StatsFor(kind);
    if (s.liveSlices > 0)
        s.liveSlices -= 1u;
    s.liveSliceBytes = (s.liveSliceBytes >= sliceBytes) ? (s.liveSliceBytes - sliceBytes) : 0u;
    s.liveBytes = (s.liveBytes >= sliceBytes) ? (s.liveBytes - sliceBytes) : 0u;
}

uint32_t NextPow2(uint32_t v)
{
    if (v <= 1u)
        return 1u;
    --v;
    v |= v >> 1;
    v |= v >> 2;
    v |= v >> 4;
    v |= v >> 8;
    v |= v >> 16;
    return v + 1u;
}

bool EnsureSpanCapacity(Slab* slab, uint32_t want)
{
    if (want <= slab->spanCap)
        return true;
    uint32_t cap = slab->spanCap ? slab->spanCap * 2u : 64u;
    while (cap < want)
        cap *= 2u;
    FreeSpan* p = static_cast<FreeSpan*>(realloc(slab->spans, cap * sizeof(FreeSpan)));
    if (!p)
        return false;
    slab->spans = p;
    slab->spanCap = cap;
    return true;
}

bool SlabTryAlloc(Slab* slab, uint32_t sliceSize, uint32_t sliceAlign, uint32_t* outOffset)
{
    for (uint32_t i = 0; i < slab->spanCount; ++i)
    {
        const FreeSpan sp = slab->spans[i];
        const uint32_t alignedOff = ALIGN_UP(sp.off, sliceAlign);
        const uint32_t pad = alignedOff - sp.off;
        if (pad >= sp.len || sp.len - pad < sliceSize)
            continue;
        const uint32_t tailOff = alignedOff + sliceSize;
        const uint32_t tailLen = (sp.off + sp.len) - tailOff;
        if (pad > 0 && tailLen > 0)
        {
            if (!EnsureSpanCapacity(slab, slab->spanCount + 1u))
                return false;
            memmove(&slab->spans[i + 2], &slab->spans[i + 1], (slab->spanCount - i - 1u) * sizeof(FreeSpan));
            slab->spans[i] = {sp.off, pad};
            slab->spans[i + 1] = {tailOff, tailLen};
            slab->spanCount += 1u;
        }
        else if (pad > 0)
        {
            slab->spans[i] = {sp.off, pad};
        }
        else if (tailLen > 0)
        {
            slab->spans[i] = {tailOff, tailLen};
        }
        else
        {
            memmove(&slab->spans[i], &slab->spans[i + 1], (slab->spanCount - i - 1u) * sizeof(FreeSpan));
            slab->spanCount -= 1u;
        }
        slab->activeSlices += 1u;
        slab->usedBytes += sliceSize;
        *outOffset = alignedOff;
        return true;
    }
    return false;
}

void SlabFreeSlice(Slab* slab, uint32_t offset, uint32_t size)
{
    uint32_t pos = 0;
    while (pos < slab->spanCount && slab->spans[pos].off < offset)
        ++pos;

    const bool mergePrev = (pos > 0) && (slab->spans[pos - 1u].off + slab->spans[pos - 1u].len == offset);
    const bool mergeNext = (pos < slab->spanCount) && (offset + size == slab->spans[pos].off);

    if (mergePrev && mergeNext)
    {
        slab->spans[pos - 1u].len += size + slab->spans[pos].len;
        memmove(&slab->spans[pos], &slab->spans[pos + 1u], (slab->spanCount - pos - 1u) * sizeof(FreeSpan));
        slab->spanCount -= 1u;
    }
    else if (mergePrev)
    {
        slab->spans[pos - 1u].len += size;
    }
    else if (mergeNext)
    {
        slab->spans[pos].off = offset;
        slab->spans[pos].len += size;
    }
    else if (EnsureSpanCapacity(slab, slab->spanCount + 1u))
    {
        memmove(&slab->spans[pos + 1u], &slab->spans[pos], (slab->spanCount - pos) * sizeof(FreeSpan));
        slab->spans[pos] = {offset, size};
        slab->spanCount += 1u;
    }

    if (slab->activeSlices > 0)
        slab->activeSlices -= 1u;
    slab->usedBytes = (slab->usedBytes >= size) ? (slab->usedBytes - size) : 0u;
}

// Every block asked of the system or given back, for the log: a drive has a few, and on the console one takes up to 30 ms. Any thread
// writes, the game's thread reads.
struct ToldBlock
{
    uint32_t kib = 0u, askMicros = 0u, mapMicros = 0u;
    int kind = 0;
    bool back = false, spare = false;
};
ToldBlock g_told[32];
std::atomic<uint32_t> g_toldCount{0u};
uint32_t g_toldRead = 0u;

class BlockClock
{
public:
    BlockClock() : last_(on_ ? sceKernelGetProcessTimeWide() : 0u) {}
    void To(uint32_t* micros)
    {
        if (!on_)
            return;
        const uint64_t now = sceKernelGetProcessTimeWide();
        *micros = static_cast<uint32_t>(now - last_);
        last_ = now;
    }
    void Tell(const ToldBlock& b)
    {
        if (on_)
            g_told[g_toldCount.fetch_add(1u) % 32u] = b;
    }

private:
    bool on_ = fuelgx::perf::Enabled();
    uint64_t last_;
};

// How many empty blocks are kept ready for the small pieces of textures, vertices and indices; 0: none, as up to 2054eee2.
fuelgx::tune::Tunable g_spareWanted("gpuspare", 1);
SpareBlocks g_spare;
std::atomic<bool> g_spareEnded{false}; // the device goes: nothing is kept any more
std::atomic<SceUID> g_spareThread{-1}; // for the log
bool MakesSpare() { return sceKernelGetThreadId() == g_spareThread.load(); }
// The thread that hands over an archive in pieces, while it does: only there a large piece may take a block made ahead, or room in one
// that is there. In CR2 a piece of 576 KiB took it at the start of the race, and the game itself had to ask for 2 MiB while driving.
std::atomic<SceUID> g_piecesThread{-1};
bool InPieces() { return sceKernelGetThreadId() == g_piecesThread.load(); }

bool IsSpareKind(int kind, SceGxmMemoryAttribFlags attr) { return kind == FUELGX_MEM_LPDDR && attr == SCE_GXM_MEMORY_ATTRIB_READ; }
uint32_t SparesWanted()
{
    const int n = static_cast<int>(g_spareWanted.get());
    return n < 0 ? 0u : n > static_cast<int>(SpareBlocks::kMost) ? SpareBlocks::kMost : static_cast<uint32_t>(n);
}

bool MakeSlabBlock(int kind, SceGxmMemoryAttribFlags attr, SpareBlock* out)
{
    BlockClock clock;
    ToldBlock told;
    SceKernelAllocMemBlockOpt opt;
    memset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
    opt.alignment = (kind == FUELGX_MEM_CDRAM) ? kCdramMaxPoolAlign : kLpddrMaxPoolAlign;

    const SceUID kuid = sceKernelAllocMemBlock(
        kind == FUELGX_MEM_CDRAM ? "fuelgx_cdram_slab" : "fuelgx_lpddr_slab",
        kind == FUELGX_MEM_CDRAM ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
        kSlabBytes, &opt);
    if (kuid < 0)
        return false;
    void* base = nullptr;
    int r = sceKernelGetMemBlockBase(kuid, &base);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceKernelGetMemBlockBase(slab) -> 0x%08X\n", (unsigned)r);
        sceKernelFreeMemBlock(kuid);
        return false;
    }
    clock.To(&told.askMicros);
    r = sceGxmMapMemory(base, kSlabBytes, attr);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmMapMemory(slab) -> 0x%08X\n", (unsigned)r);
        sceKernelFreeMemBlock(kuid);
        return false;
    }
    clock.To(&told.mapMicros);
    told.kib = kSlabBytes / 1024u, told.kind = kind, told.spare = MakesSpare();
    clock.Tell(told);
    out->uid = kuid;
    out->base = base;
    return true;
}

void GiveBack(void* base, SceUID uid, bool mapped, uint32_t bytes, int kind)
{
    BlockClock clock;
    ToldBlock told;
    if (mapped)
        sceGxmUnmapMemory(base);
    clock.To(&told.mapMicros);
    if (uid >= 0)
        sceKernelFreeMemBlock(uid);
    clock.To(&told.askMicros);
    told.kib = bytes / 1024u, told.kind = kind, told.back = true, told.spare = MakesSpare();
    clock.Tell(told);
}

Slab* CreateSlab(int kind, SceGxmMemoryAttribFlags attr)
{
    Slab* slab = static_cast<Slab*>(calloc(1, sizeof(Slab)));
    if (!slab)
        return nullptr;
    if (!EnsureSpanCapacity(slab, 64u))
    {
        free(slab);
        return nullptr;
    }

    SpareBlock block;
    if (!(IsSpareKind(kind, attr) && g_spare.Take(&block)) && !MakeSlabBlock(kind, attr, &block))
    {
        free(slab->spans);
        free(slab);
        return nullptr;
    }

    slab->kind = kind;
    slab->attr = attr;
    slab->kernelUid = block.uid;
    slab->base = static_cast<uint8_t*>(block.base);
    slab->spans[0] = {0u, kSlabBytes};
    slab->spanCount = 1u;
    // Behind the others: the first that fits is taken, so the old ones, which hold what stays, are filled up first and the new
    // ones become empty again when a place is left. In front, a few leftovers of every place kept a slab each.
    Slab** end = &g_slabs;
    while (*end)
        end = &(*end)->next;
    *end = slab;

    NoteKernelBlockAlloc(kind, kSlabBytes, false);
    fuelgx::perf::Count(fuelgx::perf::kCntGpuBlocks);
    return slab;
}

void DestroySlab(Slab* target, bool unmapGxm)
{
    Slab** pp = &g_slabs;
    while (*pp)
    {
        if (*pp == target)
        {
            *pp = target->next;
            break;
        }
        pp = &(*pp)->next;
    }
    // An empty one stays for the next that is needed, instead of being asked for again.
    const bool kept = unmapGxm && !g_spareEnded.load() && IsSpareKind(target->kind, target->attr) && g_spare.Count() < SparesWanted() &&
                      g_spare.Put({target->kernelUid, target->base});
    if (!kept)
        GiveBack(target->base, target->kernelUid, unmapGxm && target->base, kSlabBytes, target->kind);
    NoteKernelBlockFree(target->kind, kSlabBytes, false);
    free(target->spans);
    free(target);
}

bool AllocSliceSlot(uint32_t* outIdx)
{
    if (g_sliceFreeCount > 0)
    {
        *outIdx = g_sliceFree[--g_sliceFreeCount];
        return true;
    }
    if (g_sliceCount >= kSliceIdxMask)
        return false;
    if (g_sliceCount == g_sliceCap)
    {
        const uint32_t cap = g_sliceCap ? g_sliceCap * 2u : 256u;
        SliceRecord* p = static_cast<SliceRecord*>(realloc(g_slices, cap * sizeof(SliceRecord)));
        if (!p)
            return false;
        for (uint32_t i = g_sliceCap; i < cap; ++i)
            p[i] = SliceRecord();
        g_slices = p;
        g_sliceCap = cap;
    }
    *outIdx = g_sliceCount++;
    return true;
}

void PushFreeSliceSlot(uint32_t idx)
{
    if (g_sliceFreeCount == g_sliceFreeCap)
    {
        const uint32_t cap = g_sliceFreeCap ? g_sliceFreeCap * 2u : 256u;
        uint32_t* p = static_cast<uint32_t*>(realloc(g_sliceFree, cap * sizeof(uint32_t)));
        if (!p)
            return;
        g_sliceFree = p;
        g_sliceFreeCap = cap;
    }
    g_sliceFree[g_sliceFreeCount++] = idx;
}

void TrackDirectBlock(SceUID uid, void* base, int kind, uint32_t size)
{
    NoteKernelBlockAlloc(kind, size, true);
    if (g_directCount == g_directCap)
    {
        const uint32_t cap = g_directCap ? g_directCap * 2u : 64u;
        DirectBlockRecord* p = static_cast<DirectBlockRecord*>(realloc(g_direct, cap * sizeof(DirectBlockRecord)));
        if (!p)
            return;
        g_direct = p;
        g_directCap = cap;
    }
    g_direct[g_directCount++] = {uid, base, kind, size};
}

bool UntrackDirectBlock(SceUID uid, void* base, uint32_t* outSize, int* outKind)
{
    for (uint32_t i = 0; i < g_directCount; ++i)
    {
        if (g_direct[i].uid == uid || g_direct[i].base == base)
        {
            *outSize = g_direct[i].size;
            *outKind = g_direct[i].kind;
            NoteKernelBlockFree(g_direct[i].kind, g_direct[i].size, true);
            g_direct[i] = g_direct[--g_directCount];
            return true;
        }
    }
    return false;
}

void* DirectGpuAlloc(int kind, uint32_t reqSize, uint32_t align, SceGxmMemoryAttribFlags attr, SceUID* uid)
{
    const fuelgx::load_turn::Hold turn("GPU memory");
    const uint32_t blockGran = (kind == FUELGX_MEM_CDRAM) ? (256u * 1024u) : (4u * 1024u);
    const uint32_t blockSize = ALIGN_UP(reqSize, blockGran);
    *uid = -1;
    if (LeaveMain(kind, blockSize, attr))
        return nullptr;

    BlockClock clock;
    ToldBlock told;
    SceKernelAllocMemBlockOpt opt;
    memset(&opt, 0, sizeof(opt));
    opt.size = sizeof(opt);
    opt.attr = SCE_KERNEL_ALLOC_MEMBLOCK_ATTR_HAS_ALIGNMENT;
    opt.alignment = align > blockGran ? NextPow2(align) : blockGran; // finer is refused (video memory: 256 KiB)

    const SceUID kuid = sceKernelAllocMemBlock(
        kind == FUELGX_MEM_CDRAM ? "fuelgx_cdram" : "fuelgx_main",
        kind == FUELGX_MEM_CDRAM ? SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW : SCE_KERNEL_MEMBLOCK_TYPE_USER_RW_UNCACHE,
        blockSize, &opt);
    if (kuid < 0)
    {
        static uint32_t failed[2] = {};
        const uint32_t times = ++failed[kind == FUELGX_MEM_CDRAM ? 1 : 0];
        ++g_low.refused;
        if (fuelgx::LogThis(times))
            FUELGX_LOG("FAIL sceKernelAllocMemBlock(kind %d, %u bytes) -> 0x%08X (%u times)\n", kind, blockSize, (unsigned)kuid,
                       (unsigned)times);
        *uid = -1;
        return nullptr;
    }
    void* base = nullptr;
    int r = sceKernelGetMemBlockBase(kuid, &base);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceKernelGetMemBlockBase -> 0x%08X\n", (unsigned)r);
        sceKernelFreeMemBlock(kuid);
        *uid = -1;
        return nullptr;
    }
    clock.To(&told.askMicros);
    if (attr)
    {
        r = sceGxmMapMemory(base, blockSize, attr);
        if (r < 0)
        {
            FUELGX_LOG("FAIL sceGxmMapMemory -> 0x%08X\n", (unsigned)r);
            sceKernelFreeMemBlock(kuid);
            *uid = -1;
            return nullptr;
        }
    }
    clock.To(&told.mapMicros);
    told.kib = blockSize / 1024u, told.kind = kind;
    clock.Tell(told);
    TrackDirectBlock(kuid, base, kind, blockSize);
    fuelgx::perf::Count(fuelgx::perf::kCntGpuBlocks);
    *uid = kuid;
    return base;
}

uint32_t LookupAllocatedBytes(SceUID uid, int kind, uint32_t reqSize)
{
    for (uint32_t i = 0; i < g_directCount; ++i)
        if (g_direct[i].uid == uid)
            return g_direct[i].size;
    const uint32_t u = static_cast<uint32_t>(uid);
    if ((u & kSliceUidPrefixMask) == kSliceUidTag)
    {
        const uint32_t idx = u & kSliceIdxMask;
        if (idx < g_sliceCount && g_slices[idx].inUse && g_slices[idx].uid == uid)
            return g_slices[idx].size;
    }
    const uint32_t r = reqSize ? reqSize : 1u;
    return (kind == FUELGX_MEM_CDRAM) ? ALIGN_UP(r, 256u * 1024u) : ALIGN_UP(r, 4u * 1024u);
}

void* AllocOfKind(int kind, unsigned size, unsigned align, SceGxmMemoryAttribFlags attr, SceUID* uid)
{
    const uint32_t reqSize = size ? size : 1u;
    // The system takes 12 ms on the console for each MiB of main memory it gives.
    const bool large = reqSize > kMaxSliceReqBytes;
    const bool canPool = (attr != 0) && (!large || (reqSize <= kSlabBytes && IsSpareKind(kind, attr) && InPieces())) &&
                         ((kind == FUELGX_MEM_LPDDR && align <= kLpddrMaxPoolAlign) ||
                          (kind == FUELGX_MEM_CDRAM && align <= kCdramMaxPoolAlign));

    if (canPool)
    {
        const uint32_t minGran = (kind == FUELGX_MEM_CDRAM) ? kCdramMinGranularity : kLpddrMinGranularity;
        const uint32_t sliceAlign = (align <= minGran) ? minGran : NextPow2(align);
        const uint32_t sliceSize = ALIGN_UP(reqSize, minGran);

        uint32_t slotIdx = 0;
        if (AllocSliceSlot(&slotIdx))
        {
            Slab* hitSlab = nullptr;
            uint32_t sliceOff = 0;
            for (Slab* s = g_slabs; s; s = s->next)
            {
                if (s->kind == kind && s->attr == attr && SlabTryAlloc(s, sliceSize, sliceAlign, &sliceOff))
                {
                    hitSlab = s;
                    break;
                }
            }
            if (!hitSlab && (!large || g_spare.Count() != 0u))
            {
                Slab* fresh = !(IsSpareKind(kind, attr) && g_spare.Count() != 0u) && LeaveMain(kind, kSlabBytes, attr) ? nullptr : CreateSlab(kind, attr);
                if (fresh && SlabTryAlloc(fresh, sliceSize, sliceAlign, &sliceOff))
                    hitSlab = fresh;
            }
            if (hitSlab)
            {
                SliceRecord& rec = g_slices[slotIdx];
                rec.gen = static_cast<uint16_t>((rec.gen + 1u) & 0xFFu);
                if (rec.gen == 0)
                    rec.gen = 1;
                const SceUID synUid =
                    static_cast<SceUID>(kSliceUidTag | (static_cast<uint32_t>(rec.gen) << 16) | slotIdx);
                rec.slab = hitSlab;
                rec.base = hitSlab->base + sliceOff;
                rec.offset = sliceOff;
                rec.size = sliceSize;
                rec.uid = synUid;
                rec.inUse = true;

                NoteSliceAlloc(kind, sliceSize);
                *uid = synUid;
                return rec.base;
            }
            PushFreeSliceSlot(slotIdx);
        }
    }

    return DirectGpuAlloc(kind, reqSize, align, attr, uid);
}

} // namespace

// What finds no main memory (LeaveMain, or refused) goes to the video memory: textures, vertices and indices alike.
// The GPU reads both, the same alignments hold, and the block remembers its own kind for the statistics and the way back.
extern "C" void* fuelgx_gpu_alloc(int kind, unsigned size, unsigned align, SceGxmMemoryAttribFlags attr, SceUID* uid)
{
    const fuelgx::load_turn::Hold turn("GPU memory");
    SceUID dummyUid = -1;
    if (!uid)
        uid = &dummyUid;
    *uid = -1;
    void* got = AllocOfKind(kind, size, align, attr, uid);
    if (got || kind != FUELGX_MEM_LPDDR || attr == 0 || g_mainFull.get() < 0 || !VideoHasRoom(size))
        return got;
    got = AllocOfKind(FUELGX_MEM_CDRAM, size, align, attr, uid);
    static uint32_t moved = 0u;
    if (got && fuelgx::LogThis(++moved))
        FUELGX_LOG("main memory is full: %u bytes in video memory instead (%u times)\n", size, (unsigned)moved);
    return got;
}

extern "C" void fuelgx_gpu_free(void* base, SceUID uid, int mapped)
{
    if (!base || uid < 0)
        return;
    const fuelgx::load_turn::Hold turn("GPU memory");

    uint32_t directBytes = 0u;
    int directKind = 0;
    if (UntrackDirectBlock(uid, base, &directBytes, &directKind))
    {
        GiveBack(base, uid, mapped != 0, directBytes, directKind);
        return;
    }

    const uint32_t u = static_cast<uint32_t>(uid);
    if ((u & kSliceUidPrefixMask) == kSliceUidTag)
    {
        const uint32_t idx = u & kSliceIdxMask;
        if (idx >= g_sliceCount || !g_slices[idx].inUse || g_slices[idx].uid != uid || g_slices[idx].base != base)
        {
            if (g_slices != nullptr)
                FUELGX_LOG("WARN fuelgx_gpu_free: stale or mismatched slice uid 0x%08X base %p\n", (unsigned)u, base);
            return;
        }
        SliceRecord& rec = g_slices[idx];
        Slab* slab = rec.slab;
        const int kind = slab->kind;
        const uint32_t sz = rec.size;

        SlabFreeSlice(slab, rec.offset, rec.size);
        NoteSliceFree(kind, sz);

        rec.inUse = false;
        rec.slab = nullptr;
        rec.base = nullptr;
        rec.offset = 0;
        rec.size = 0;
        rec.uid = -1;
        PushFreeSliceSlot(idx);

        if (slab->activeSlices == 0)
            DestroySlab(slab, true);
        return;
    }

    if (mapped)
        sceGxmUnmapMemory(base);
    sceKernelFreeMemBlock(uid);
}

GpuMemoryLow fuelgx::TakeGpuMemoryLow()
{
    const fuelgx::load_turn::Hold turn("GPU memory");
    const GpuMemoryLow low = g_low;
    g_low = GpuMemoryLow();
    return low;
}

extern "C" void fuelgx_get_memory_stats(FuelgxMemoryStats* out)
{
    if (!out)
        return;
    out->lpddrLiveBytes = g_lpddrStats.liveBytes;
    out->lpddrPeakBytes = g_lpddrStats.peakBytes;
    out->lpddrLiveBlockBytes = g_lpddrStats.liveBlockBytes;
    out->lpddrPeakBlockBytes = g_lpddrStats.peakBlockBytes;
    out->lpddrLiveBlocks = g_lpddrStats.liveBlocks;
    out->lpddrPeakBlocks = g_lpddrStats.peakBlocks;
    out->lpddrLiveSliceBytes = g_lpddrStats.liveSliceBytes;
    out->lpddrPeakSliceBytes = g_lpddrStats.peakSliceBytes;
    out->lpddrLiveSlices = g_lpddrStats.liveSlices;

    out->cdramLiveBytes = g_cdramStats.liveBytes;
    out->cdramPeakBytes = g_cdramStats.peakBytes;
    out->cdramLiveBlockBytes = g_cdramStats.liveBlockBytes;
    out->cdramPeakBlockBytes = g_cdramStats.peakBlockBytes;
    out->cdramLiveBlocks = g_cdramStats.liveBlocks;
    out->cdramPeakBlocks = g_cdramStats.peakBlocks;
    out->cdramLiveSliceBytes = g_cdramStats.liveSliceBytes;
    out->cdramPeakSliceBytes = g_cdramStats.peakSliceBytes;
    out->cdramLiveSlices = g_cdramStats.liveSlices;
}

namespace fuelgx
{
namespace gxm
{

void GpuMemoryReleasePools()
{
    // Called after fuelgx_device_term (which runs sceGxmTerminate). Normal shutdown already emptied and unmapped
    // every slab as its last slice was freed; any leftover slab here had unfreed slices, so release its OS memblock
    // without calling sceGxmUnmapMemory on a terminated GXM instance.
    for (uint32_t i = 0; i < g_sliceCount; ++i)
    {
        if (g_slices[i].inUse && g_slices[i].slab)
        {
            NoteSliceFree(g_slices[i].slab->kind, g_slices[i].size);
            g_slices[i].inUse = false;
        }
    }
    while (g_slabs)
        DestroySlab(g_slabs, false);

    free(g_slices);
    g_slices = nullptr;
    g_sliceCount = g_sliceCap = 0;

    free(g_sliceFree);
    g_sliceFree = nullptr;
    g_sliceFreeCount = g_sliceFreeCap = 0;

    if (g_directCount == 0)
    {
        free(g_direct);
        g_direct = nullptr;
        g_directCap = 0;
    }
}

namespace
{
BackgroundJob g_spareJob;
bool g_spareOpen = false, g_spareFailed = false;
std::atomic<bool> g_spareRefused{false}; // the last block asked for did not come, although there seemed to be room
SparePatience g_patience;

void WorkOnSpares()
{
    g_spareThread.store(sceKernelGetThreadId());
    SpareBlock block;
    switch (NextSpareWork(g_spare.Count(), SparesWanted(), FreeMemory(FUELGX_MEM_LPDDR)))
    {
    case SpareWork::Make:
        g_spareRefused.store(!MakeSlabBlock(FUELGX_MEM_LPDDR, SCE_GXM_MEMORY_ATTRIB_READ, &block));
        if (!g_spareRefused.load() && !g_spare.Put(block))
            GiveBack(block.base, block.uid, true, kSlabBytes, FUELGX_MEM_LPDDR);
        break;
    case SpareWork::GiveBack:
        if (g_spare.Take(&block))
            GiveBack(block.base, block.uid, true, kSlabBytes, FUELGX_MEM_LPDDR);
        break;
    case SpareWork::None:
        break;
    }
}
} // namespace

void ArchiveInPieces(bool on) { g_piecesThread.store(on ? sceKernelGetThreadId() : -1); }

void KeepSpareBlock(bool loading)
{
    for (const uint32_t count = g_toldCount.load(); g_toldRead != count; ++g_toldRead)
    {
        if (count - g_toldRead > 32u)
            g_toldRead = count - 32u;
        const ToldBlock b = g_told[g_toldRead % 32u];
        if (loading)
            continue;
        char note[96];
        snprintf(note, sizeof(note), "%s %u KiB %s%s: system %u us, map %u us", b.back ? "gave back" : "new block", (unsigned)b.kib,
                 b.kind == FUELGX_MEM_CDRAM ? "video" : "main", b.spare ? ", beside the game" : "", (unsigned)b.askMicros,
                 (unsigned)b.mapMicros);
        perf::Note(note);
    }
    if (loading)
        g_spareEnded.store(false);
    // Making a thread takes up to 50 ms: only where nobody drives.
    if (loading && !g_spareOpen && !g_spareFailed && SparesWanted() != 0u)
    {
        g_spareOpen = g_spareJob.Open("fuelgx_gpu_spare", 10, WorkOnSpares, 16);
        g_spareFailed = !g_spareOpen;
    }
    if (loading || !g_spareOpen || load_turn::Active())
        return;
    if (g_spareJob.Busy() && !g_spareJob.TakeResult(false))
        return;
    // Short of memory is looked for now and then, a block that was taken is replaced at once unless the system refused the last one.
    static uint32_t calls = 0u;
    if (++calls % 32u == 0u || (g_spare.Count() < SparesWanted() && !g_spareRefused.load()))
        if (NextSpareWork(g_spare.Count(), SparesWanted(), FreeMemory(FUELGX_MEM_LPDDR)) != SpareWork::None)
            g_spareJob.Start();
}

static bool HasRoomForSpareKind(uint32_t bytes)
{
    const load_turn::Hold turn("GPU memory");
    for (const Slab* s = g_slabs; s; s = s->next)
        for (uint32_t i = 0u; IsSpareKind(s->kind, s->attr) && i < s->spanCount; ++i)
            if (s->spans[i].len >= bytes + kLpddrMaxPoolAlign)
                return true;
    return false;
}

bool BlockIsComing(uint32_t bytes)
{
    if (!InPieces() || g_spare.Count() != 0u)
        g_patience.Arrived();
    else if (g_spareOpen && g_spareJob.Busy() && bytes <= kSlabBytes && !HasRoomForSpareKind(bytes))
        return g_patience.Wait(g_spareRefused.load());
    return false;
}

void EndSpareBlocks()
{
    g_spareEnded.store(true);
    g_spareJob.Stop();
    g_spareOpen = false;
    SpareBlock block;
    while (g_spare.Take(&block))
        GiveBack(block.base, block.uid, true, kSlabBytes, FUELGX_MEM_LPDDR);
}

bool VideoMemoryLeft(uint32_t bytes, uint32_t keepMiB)
{
    return FreeMemory(FUELGX_MEM_CDRAM) >= keepMiB * kMiB + static_cast<int64_t>(bytes);
}

bool GpuBlockAlloc(GpuBlock& b, int kind, uint32_t size, uint32_t align, SceGxmMemoryAttribFlags attr)
{
    b.base = fuelgx_gpu_alloc(kind, size, align, attr, &b.uid);
    if (!b.base)
        return false;
    b.size = LookupAllocatedBytes(b.uid, kind, size);
    b.mapped = attr != 0;
    return true;
}

void GpuBlockFree(GpuBlock& b)
{
    fuelgx_gpu_free(b.base, b.uid, b.mapped);
    b = GpuBlock();
}

bool UsseAlloc(UsseBlock& b, UsseKind kind, uint32_t size)
{
    b.kind = kind;
    // USSE memory is allocated like other GPU memory (attr == 0: direct kernel block) and mapped with the USSE call.
    if (!GpuBlockAlloc(b.mem, FUELGX_MEM_LPDDR, size, 4096, (SceGxmMemoryAttribFlags)0))
        return false;
    int r = kind == UsseKind::Vertex ? sceGxmMapVertexUsseMemory(b.mem.base, b.mem.size, &b.offset)
                                     : sceGxmMapFragmentUsseMemory(b.mem.base, b.mem.size, &b.offset);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmMap%sUsseMemory -> 0x%08X\n", kind == UsseKind::Vertex ? "Vertex" : "Fragment",
                   (unsigned)r);
        GpuBlockFree(b.mem);
        return false;
    }
    return true;
}

void UsseFree(UsseBlock& b)
{
    if (!b.mem.base)
        return;
    if (b.kind == UsseKind::Vertex)
        sceGxmUnmapVertexUsseMemory(b.mem.base);
    else
        sceGxmUnmapFragmentUsseMemory(b.mem.base);
    GpuBlockFree(b.mem);
    b = UsseBlock();
}

} // namespace gxm
} // namespace fuelgx
