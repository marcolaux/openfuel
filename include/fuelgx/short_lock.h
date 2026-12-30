#pragma once

// ShortLock - a lock for a few lines that several threads run now and then.
//
// std::mutex is NO lock in the console's build: pthread is not linked, and libstdc++ then leaves out the calls without a word
// (docs/BUILD.md, "libstdc++, newlib and our threads"). This one needs no setting up and cannot fail; who finds it taken sleeps,
// so a thread of lower priority that holds it gets its turn. Not recursive.

#include <atomic>
#include <mutex> // std::lock_guard

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <thread>
#endif

namespace fuelgx
{

class ShortLock
{
public:
    void lock()
    {
        while (m_taken.exchange(true, std::memory_order_acquire))
        {
#ifdef __vita__
            sceKernelDelayThread(50u);
#else
            std::this_thread::yield();
#endif
        }
    }
    void unlock() { m_taken.store(false, std::memory_order_release); }

private:
    std::atomic<bool> m_taken{false};
};

} // namespace fuelgx
