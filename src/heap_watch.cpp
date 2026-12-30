// heap_watch.cpp - highest size of the C heap and failed enlargements ("PERF heap" in the log, include/fuelgx/perf_probe.h).
//
// mallinfo() gives the size of the moment only; loading a race needs most of it for a short time. newlib enlarges the heap
// with _sbrk_r alone, so the linker option --wrap (CMakeLists.txt) sends those calls through here. No logging and no
// allocation in __wrap__sbrk_r: malloc holds its lock.

#include "fuelgx/big_block.h"
#include "fuelgx/heap_room.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/short_lock.h"
#include "fuelgx/tunable.h"

#include <psp2/kernel/clib.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/sysmem.h>

#include <stddef.h>
#include <stdlib.h>


struct _reent;

extern "C" unsigned int _newlib_heap_size_user __attribute__((weak));
extern "C" void* __real__sbrk_r(struct _reent* reent, ptrdiff_t change);

namespace
{
fuelgx::perf::HeapWatch g_heap;
}

extern "C" void* __wrap__sbrk_r(struct _reent* reent, ptrdiff_t change)
{
    void* const before = __real__sbrk_r(reent, change);
    if (before == reinterpret_cast<void*>(-1))
    {
        ++g_heap.failed;
        g_heap.failedBytes = static_cast<uint32_t>(change);
        return before;
    }
    if (g_heap.base == 0u)
        g_heap.base = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(before));
    g_heap.bytes += static_cast<uint32_t>(change); // negative when malloc gives memory back
    if (g_heap.bytes > g_heap.peak)
        g_heap.peak = g_heap.bytes;
    if (g_heap.bytes > g_heap.lately)
        g_heap.lately = g_heap.bytes;
    return before;
}

namespace fuelgx
{
namespace perf
{

HeapWatch Heap()
{
    HeapWatch now = g_heap;
    now.limit = &_newlib_heap_size_user ? _newlib_heap_size_user : 0u;
    return now;
}
void WatchHeapAnew() { g_heap.lately = g_heap.bytes; }

} // namespace perf

bool HeapHasRoom(uint32_t bytes, const char* what)
{
    constexpr uint32_t kReserve = 2u * 1024u * 1024u; // for what cannot be left out
    if (!&_newlib_heap_size_user || uint64_t(g_heap.bytes) + bytes + kReserve <= _newlib_heap_size_user)
        return true;
    // The heap is as large as it can be: only a gap in it helps. volatile: the pair must not be optimized away.
    void* volatile gap = malloc(bytes + kReserve / 2u);
    const bool room = gap != nullptr;
    free(gap);
    static uint32_t refused = 0u;
    if (!room)
        if (const uint32_t n = __atomic_add_fetch(&refused, 1u, __ATOMIC_RELAXED); (n & (n - 1u)) == 0u) // 1, 2, 4, 8 ...
            sceClibPrintf("[fuelgx] HEAP FULL: %s of %u KiB left out (time %u), heap %u KiB\n", what,
                          static_cast<unsigned>(bytes / 1024u), static_cast<unsigned>(n), static_cast<unsigned>(g_heap.bytes / 1024u));
    return room;
}

namespace
{
tune::Tunable gBigBlocks("bigblocks", 1); // perf.cfg; 0: in the heap; 2: asks for more than there is, to test the refusal
struct BigBlock
{
    void* base = nullptr;
    SceUID id = -1;
};
BigBlock g_bigBlocks[8];
ShortLock g_bigBlockLock;
} // namespace

void* TakeBigBlock(size_t bytes)
{
    if (gBigBlocks.get() > 0)
    {
        const std::lock_guard<ShortLock> lock(g_bigBlockLock);
        for (BigBlock& b : g_bigBlocks)
        {
            if (b.base)
                continue;
            const size_t asked = bytes + (gBigBlocks.get() == 2 ? 64u * kBigBlockBytes : 0u);
            const SceSize size = static_cast<SceSize>((asked + kBigBlockBytes - 1u) / kBigBlockBytes * kBigBlockBytes);
            const SceUID id = sceKernelAllocMemBlock("fuelgx_big", SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW, size, nullptr);
            if (id < 0)
                break;
            if (sceKernelGetMemBlockBase(id, &b.base) < 0 || !b.base)
            {
                b.base = nullptr;
                sceKernelFreeMemBlock(id);
                break;
            }
            b.id = id;
            return b.base;
        }
    }
    return ::operator new(bytes);
}

void LogBigBlock(const char* name, const void* block, size_t bytes)
{
    bool own = false;
    {
        const std::lock_guard<ShortLock> lock(g_bigBlockLock);
        for (const BigBlock& b : g_bigBlocks)
            own |= block && b.base == block;
    }
    SceKernelFreeMemorySizeInfo mem = {};
    mem.size = sizeof(mem);
    sceKernelGetFreeMemorySize(&mem);
    sceClibPrintf("[fuelgx] BIG BLOCK: %s, %u KiB, %s; %d KiB of contiguous memory free\n", name, static_cast<unsigned>(bytes / 1024u),
                  own ? "contiguous" : "heap", mem.size_phycont / 1024);
}

void GiveBigBlock(void* block)
{
    {
        const std::lock_guard<ShortLock> lock(g_bigBlockLock);
        for (BigBlock& b : g_bigBlocks)
            if (block && b.base == block)
            {
                sceKernelFreeMemBlock(b.id);
                b = BigBlock();
                return;
            }
    }
    ::operator delete(block);
}
} // namespace fuelgx
