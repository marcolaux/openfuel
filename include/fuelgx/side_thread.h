#pragma once
// A thread for one job, on the Vita and on the host.

#include <functional>
#include <utility>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <thread>
#endif

namespace fuelgx
{

// Runs a job beside the caller, on another core where one is free. Its priority is that of the caller, or `behind` steps lower.
// Join waits for it.
class SideThread
{
public:
    SideThread(const char* name, std::function<void()> job, int stackKiB = 128, int behind = 0) : m_job(std::move(job))
    {
#ifdef __vita__
        const SceUID id = sceKernelCreateThread(name, Main, sceKernelGetThreadCurrentPriority() + behind, static_cast<SceSize>(stackKiB) * 1024u, 0, 0, nullptr);
        SideThread* self = this;
        if (id >= 0 && sceKernelStartThread(id, sizeof(self), &self) >= 0)
        {
            m_thread = id;
            return;
        }
        if (id >= 0)
            sceKernelDeleteThread(id);
        m_job(); // no thread: in turn
#else
        (void)name, (void)stackKiB, (void)behind;
        m_thread = std::thread(m_job);
#endif
    }
    ~SideThread() { Join(); }
    SideThread(const SideThread&) = delete;
    SideThread& operator=(const SideThread&) = delete;
    void Join()
    {
#ifdef __vita__
        if (m_thread >= 0)
        {
            sceKernelWaitThreadEnd(m_thread, nullptr, nullptr);
            sceKernelDeleteThread(m_thread);
            m_thread = -1;
        }
#else
        if (m_thread.joinable())
            m_thread.join();
#endif
    }

private:
    std::function<void()> m_job;
#ifdef __vita__
    static int Main(SceSize, void* args)
    {
        (*static_cast<SideThread**>(args))->m_job();
        return 0;
    }
    SceUID m_thread = -1;
#else
    std::thread m_thread;
#endif
};

} // namespace fuelgx
