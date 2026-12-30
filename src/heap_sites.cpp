// heap_sites.cpp - who holds the C heap: diagnosis build only (cmake -DFUELGX_HEAP_SITES=ON, docs/CONSOLE_TESTING.md).
//
// Wraps malloc and its relatives. Every block of kWhole bytes and more is kept with the calls that led to it; smaller ones
// are sampled, one for kSample bytes. Dump() writes them and the free pieces of the heap to data/fuelgx/heapsites_<n>.txt;
// tools/heap_sites.py turns that into a list by function. The tables lie in video memory, so the heap stays as it is.

#include "fuelgx/perf_probe.h"

#include <psp2/io/fcntl.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <malloc.h>

// Not in the SDK's headers (unwind-arm-common.h)
struct _Unwind_Context;
typedef int _Unwind_Reason_Code;
extern "C" _Unwind_Reason_Code _Unwind_Backtrace(_Unwind_Reason_Code (*)(_Unwind_Context*, void*), void*);
extern "C" int _Unwind_VRS_Get(_Unwind_Context* context, int regclass, uint32_t regno, int representation, void* value);
constexpr _Unwind_Reason_Code _URC_NO_REASON = 0, _URC_END_OF_STACK = 5;

extern "C" {
void* __real_malloc(size_t bytes);
void __real_free(void* p);
void* __real_calloc(size_t count, size_t bytes);
void* __real_realloc(void* p, size_t bytes);
void* __real_memalign(size_t align, size_t bytes);
}

namespace
{
constexpr uint32_t kWhole = 2048u, kSample = 8192u, kFrames = 14u;
constexpr uint32_t kBlocks = 1u << 18, kSites = 1u << 14; // powers of two

struct Block
{
    uint32_t address; // 0: empty, 1: was used
    uint32_t bytes;
    uint32_t site;
};
struct Site
{
    uint32_t calls[kFrames];
    uint32_t hash, live, count, atPeak;
};
Block* g_blocks;
Site* g_sites;
int g_lock;
uint32_t g_small, g_peak, g_used, g_dumps, g_low = UINT32_MAX;
int g_state; // 0: not tried, 1: ready, -1: no memory

struct Lock
{
    Lock()
    {
        while (__atomic_exchange_n(&g_lock, 1, __ATOMIC_ACQUIRE))
            sceKernelDelayThread(20);
    }
    ~Lock() { __atomic_store_n(&g_lock, 0, __ATOMIC_RELEASE); }
};

struct Walk
{
    uint32_t calls[kFrames];
    uint32_t count;
};
_Unwind_Reason_Code OnFrame(_Unwind_Context* context, void* user)
{
    Walk& walk = *static_cast<Walk*>(user);
    if (walk.count >= kFrames)
        return _URC_END_OF_STACK;
    uint32_t pc = 0u;
    _Unwind_VRS_Get(context, 0, 15u, 0, &pc);
    walk.calls[walk.count++] = pc & ~1u;
    return _URC_NO_REASON;
}

bool Ready()
{
    if (g_state == 0)
    {
        g_state = -1;
        const uint32_t bytes = (kBlocks * sizeof(Block) + kSites * sizeof(Site) + 0x3FFFFu) & ~0x3FFFFu;
        const SceUID uid = sceKernelAllocMemBlock("heap_sites", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW, bytes, nullptr);
        void* base = nullptr;
        if (uid >= 0 && sceKernelGetMemBlockBase(uid, &base) >= 0)
        {
            memset(base, 0, bytes);
            g_blocks = static_cast<Block*>(base);
            g_sites = reinterpret_cast<Site*>(g_blocks + kBlocks);
            g_state = 1;
        }
    }
    return g_state == 1;
}

uint32_t SlotOf(uint32_t address) { return (address >> 3) * 0x9E3779B1u >> 14; }

void* Add(void* p, size_t bytes)
{
    if (!p)
        return p;
    Walk walk = {};
    uint32_t weight = static_cast<uint32_t>(bytes) + 8u;
    if (bytes < kWhole)
    {
        if (__atomic_add_fetch(&g_small, weight, __ATOMIC_RELAXED) < kSample)
            return p;
        weight = __atomic_exchange_n(&g_small, 0u, __ATOMIC_RELAXED);
        if (weight < kSample)
            return p;
    }
    _Unwind_Backtrace(OnFrame, &walk);
    uint32_t hash = bytes < kWhole ? 7u : 1u;
    for (uint32_t i = 0; i < walk.count; ++i)
        hash = (hash ^ walk.calls[i]) * 0x01000193u;
    hash |= 1u;
    const Lock lock;
    if (!Ready())
        return p;
    uint32_t at = hash >> 3 & (kSites - 1u);
    for (uint32_t tries = 0; g_sites[at].hash != hash && g_sites[at].hash != 0u && tries < kSites; ++tries)
        at = (at + 1u) & (kSites - 1u);
    Site& site = g_sites[at];
    if (site.hash == 0u)
    {
        site.hash = hash;
        memcpy(site.calls, walk.calls, sizeof(site.calls));
    }
    site.live += weight;
    ++site.count;
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
    g_low = address < g_low ? address : g_low;
    uint32_t slot = SlotOf(address);
    for (uint32_t tries = 0; g_blocks[slot].address > 1u && tries < kBlocks; ++tries)
        slot = (slot + 1u) & (kBlocks - 1u);
    g_blocks[slot] = {address, weight, at};
    g_used += weight;
    const uint32_t arena = fuelgx::perf::Heap().peak;
    if (arena > g_peak + 1024u * 1024u)
    {
        g_peak = arena;
        for (uint32_t i = 0; i < kSites; ++i)
            g_sites[i].atPeak = g_sites[i].live;
    }
    return p;
}

void Remove(void* p)
{
    if (!p || g_state != 1)
        return;
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(p));
    const Lock lock;
    for (uint32_t slot = SlotOf(address), tries = 0; g_blocks[slot].address != 0u && tries < kBlocks;
         slot = (slot + 1u) & (kBlocks - 1u), ++tries)
        if (g_blocks[slot].address == address)
        {
            Site& site = g_sites[g_blocks[slot].site];
            site.live -= g_blocks[slot].bytes;
            --site.count;
            g_used -= g_blocks[slot].bytes;
            // An empty neighbour behind it: no search goes through here.
            g_blocks[slot].address = g_blocks[(slot + 1u) & (kBlocks - 1u)].address == 0u ? 0u : 1u;
            return;
        }
}

struct Out
{
    SceUID file;
    char text[4096];
    int size;
    void Line(const char* format, uint32_t a, uint32_t b, uint32_t c)
    {
        if (size > 3900)
            Flush();
        size += snprintf(text + size, sizeof(text) - static_cast<size_t>(size), format, static_cast<unsigned>(a),
                         static_cast<unsigned>(b), static_cast<unsigned>(c));
    }
    void Flush()
    {
        sceIoWrite(file, text, static_cast<SceSize>(size));
        size = 0;
    }
};
Out g_out;
} // namespace

extern "C" {
void* __wrap_malloc(size_t bytes) { return Add(__real_malloc(bytes), bytes); }
void __wrap_free(void* p)
{
    Remove(p);
    __real_free(p);
}
void* __wrap_calloc(size_t count, size_t bytes) { return Add(__real_calloc(count, bytes), count * bytes); }
void* __wrap_realloc(void* p, size_t bytes)
{
    Remove(p);
    return Add(__real_realloc(p, bytes), bytes);
}
void* __wrap_memalign(size_t align, size_t bytes) { return Add(__real_memalign(align, bytes), bytes); }
}

namespace fuelgx
{
namespace perf
{
void DumpHeapSites(const char* when)
{
    char path[64];
    snprintf(path, sizeof(path), "ux0:data/fuelgx/heapsites_%03u.txt", static_cast<unsigned>(g_dumps++));
    const Lock lock;
    if (!Ready())
        return;
    g_out.file = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (g_out.file < 0)
        return;
    g_out.size = snprintf(g_out.text, sizeof(g_out.text), "when %s\n", when);
    g_out.Line("arena %u peak %u tracked %u\n", Heap().bytes, Heap().peak, g_used);
    // An address in the code, for the place the program is loaded at
    g_out.Line("anchor %x\n", static_cast<uint32_t>(reinterpret_cast<uintptr_t>(&DumpHeapSites)), 0u, 0u);
    for (uint32_t i = 0; i < kSites; ++i)
        if (g_sites[i].live != 0u || g_sites[i].atPeak != 0u)
        {
            g_out.Line("site %u %u %u", i, g_sites[i].live, g_sites[i].count);
            g_out.Line(" %u", g_sites[i].atPeak, 0u, 0u);
            for (uint32_t k = 0; k < kFrames && g_sites[i].calls[k]; ++k)
                g_out.Line(" %x", g_sites[i].calls[k], 0u, 0u);
            g_out.Line("\n", 0u, 0u, 0u);
        }
    for (uint32_t i = 0; i < kBlocks; ++i)
        if (g_blocks[i].address > 1u)
            g_out.Line("block %x %u %u\n", g_blocks[i].address, g_blocks[i].bytes, g_blocks[i].site);
    // The pieces of the heap one after the other: size and "the one before is in use" stand in front of each (newlib mallocr.c)
    const uint32_t end = Heap().base + Heap().bytes;
    uint32_t at = g_low - 8u;
    for (uint32_t free = 0u, start = 0u; at + 8u < end;)
    {
        const uint32_t size = reinterpret_cast<const uint32_t*>(at)[1] & ~7u;
        if (size < 16u || at + size + 8u > end)
        {
            g_out.Line("top %x %u\n", at, size, 0u);
            break;
        }
        free = (reinterpret_cast<const uint32_t*>(at + size)[1] & 1u) == 0u ? size : 0u;
        start = at;
        if (free >= 256u)
            g_out.Line("free %x %u\n", start, free, 0u);
        at += size;
    }
    g_out.Flush();
    sceIoClose(g_out.file);
}
} // namespace perf
} // namespace fuelgx
