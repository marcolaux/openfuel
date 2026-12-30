#include "fuelgx/load_turn.h"

#include <atomic>

#ifdef __vita__
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#else
#include <chrono>
#include <pthread.h>
#include <thread>
#endif

namespace fuelgx
{
namespace load_turn
{
namespace
{

#ifdef __vita__
using ThreadId = uintptr_t;
ThreadId Self() { return static_cast<ThreadId>(sceKernelGetThreadId()); }
uint64_t Now() { return sceKernelGetProcessTimeWide(); }
void Pause() { sceKernelDelayThread(200); } // a lower priority has to get the processor: no spinning
#else
using ThreadId = uintptr_t;
ThreadId Self() { return reinterpret_cast<ThreadId>(pthread_self()); }
uint64_t Now()
{
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::microseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count());
}
void Pause() { std::this_thread::sleep_for(std::chrono::microseconds(20)); }
#endif

std::atomic<bool> g_active{false};
std::atomic<uint32_t> g_next{0u}, g_serving{0u};
std::atomic<ThreadId> g_owner{0u};
std::atomic<uint32_t> g_missing{0u};
ThreadId g_loader = 0u;
std::atomic<ThreadId> g_beside{0u};
int g_basePriority = 0;
// Of the thread that has the turn
uint32_t g_depth = 0u;
uint64_t g_since = 0u;
const char* g_what = "";
Stats g_stats;

bool Loads(ThreadId thread) { return thread == g_loader || thread == g_beside.load(); }

} // namespace

void Begin(int basePriority)
{
    g_loader = Self();
    g_basePriority = basePriority;
    g_stats = Stats();
    g_missing = 0u;
    g_active.store(true);
}

void End() { g_active.store(false); }

bool Active() { return g_active.load(std::memory_order_relaxed); }

Beside::Beside() { g_beside.store(Self()); }
Beside::~Beside() { g_beside.store(0u); }
bool IsBeside() { return g_beside.load() == Self(); }

int LoadPriority(int current) { return Active() && Loads(Self()) ? g_basePriority : current; }

Stats GetStats()
{
    Stats st = g_stats;
    st.missing = g_missing.load();
    return st;
}

TurnNow Peek()
{
    TurnNow n;
    n.next = g_next.load(), n.serving = g_serving.load();
    const ThreadId owner = g_owner.load();
    n.held = owner != 0u, n.loader = owner != 0u && Loads(owner);
    n.what = g_what;
    return n;
}

bool RequireSlow(const char* what)
{
    if (g_owner.load() == Self())
        return true;
    const uint32_t n = g_missing.fetch_add(1u);
#ifdef __vita__
    if (n < 20u)
        sceClibPrintf("[fuelgx] FAIL start: %s without the turn\n", what);
#else
    (void)n, (void)what;
#endif
    return false;
}

Hold::Hold(const char* what)
{
    if (!Active())
        return;
    held_ = true;
    const ThreadId self = Self();
    if (g_owner.load() == self)
    {
        ++g_depth;
        return;
    }
    const uint64_t asked = Now();
    const uint32_t ticket = g_next.fetch_add(1u);
    while (g_serving.load() != ticket)
        Pause();
    g_owner.store(self);
    g_depth = 1u;
    g_what = what;
    g_since = Now();
    const uint32_t waited = static_cast<uint32_t>(g_since - asked);
    if (Loads(self))
        g_stats.loaderWaitMicros += waited;
    else
    {
        if (waited > g_stats.pictureLongestWaitMicros)
            g_stats.pictureLongestWaitMicros = waited;
    }
}

Hold::~Hold()
{
    if (!held_ || --g_depth > 0u)
        return;
    const uint32_t micros = static_cast<uint32_t>(Now() - g_since);
    if (Loads(g_owner.load()))
    {
        ++g_stats.loaderHolds;
        if (micros > g_stats.loaderLongestMicros)
        {
            g_stats.loaderLongestMicros = micros;
            g_stats.loaderLongestWhat = g_what;
        }
    }
    else
    {
        ++g_stats.pictures;
        if (micros > g_stats.pictureLongestMicros)
            g_stats.pictureLongestMicros = micros;
    }
    g_owner.store(0u);
    g_serving.fetch_add(1u);
}

} // namespace load_turn
} // namespace fuelgx
