#include "fuelgx/load_turn.h"
#include "fuelgx/frame_workers.h"

#include "fuelgx/tunable.h"

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/perf_probe.h"
#else
#include <condition_variable>
#include <mutex>
#include <thread>
#endif

namespace fuelgx
{
namespace
{

tune::Tunable g_cpuWorkers("cpuworkers", 1);

constexpr uint32_t kMaxInlineJobs = 8u;
FrameJob g_inlineJobs[kMaxInlineJobs] = {};
uint32_t g_inlineCount = 0u;

#ifdef __vita__

struct Worker
{
    SceUID thread = -1;
    SceUID wake = -1;
    SceUID done = -1;
    FrameJob job;
    bool busy = false;
    bool quit = false;
};

Worker g_workers[kMaxFrameWorkers];
bool g_started = false;

int WorkerMain(SceSize, void* arg)
{
    Worker& w = **static_cast<Worker**>(arg);
    while (sceKernelWaitSema(w.wake, 1, nullptr) >= 0)
    {
        if (__atomic_load_n(&w.quit, __ATOMIC_ACQUIRE))
            break;
        if (w.job.fn)
            w.job.fn(w.job.arg);
        __atomic_thread_fence(__ATOMIC_RELEASE);
        sceKernelSignalSema(w.done, 1);
    }
    return 0;
}

void EnsureStarted()
{
    if (g_started)
        return;
    g_started = true;
    static const char* const kNames[kMaxFrameWorkers] = {"cull0", "cull1"};
    const int prio = fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority());
    for (uint32_t i = 0u; i < kMaxFrameWorkers; ++i)
    {
        Worker& w = g_workers[i];
        w.quit = false;
        w.busy = false;
        w.wake = sceKernelCreateSema("fuelgx_fw_wake", 0, 0, 1, nullptr);
        w.done = sceKernelCreateSema("fuelgx_fw_done", 0, 0, 1, nullptr);
        if (w.wake < 0 || w.done < 0)
            continue;
        w.thread = sceKernelCreateThread(kNames[i], WorkerMain, prio, 128 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_ALL,
                                         nullptr);
        if (w.thread < 0)
            continue;
        perf::PlaceWorker(w.thread, kNames[i]);
        Worker* self = &w;
        if (sceKernelStartThread(w.thread, sizeof(self), &self) < 0)
        {
            sceKernelDeleteThread(w.thread);
            w.thread = -1;
        }
    }
}

#else

struct Worker
{
    std::thread thread;
    std::mutex mtx;
    std::condition_variable wakeCv;
    std::condition_variable doneCv;
    FrameJob job;
    bool hasJob = false;
    bool busy = false;
    bool quit = false;
    bool running = false;
};

Worker g_workers[kMaxFrameWorkers];
bool g_started = false;

void WorkerLoop(Worker* w)
{
    for (;;)
    {
        FrameJob j;
        {
            std::unique_lock<std::mutex> lk(w->mtx);
            w->wakeCv.wait(lk, [&]() { return w->hasJob || w->quit; });
            if (w->quit && !w->hasJob)
                return;
            j = w->job;
            w->hasJob = false;
        }
        if (j.fn)
            j.fn(j.arg);
        {
            std::lock_guard<std::mutex> lk(w->mtx);
            w->busy = false;
        }
        w->doneCv.notify_one();
    }
}

void EnsureStarted()
{
    if (g_started)
        return;
    g_started = true;
    for (uint32_t i = 0u; i < kMaxFrameWorkers; ++i)
    {
        Worker& w = g_workers[i];
        w.quit = false;
        w.hasJob = false;
        w.busy = false;
        w.running = true;
        w.thread = std::thread(WorkerLoop, &w);
    }
}

#endif

} // namespace

bool FrameWorkersEnabled() { return g_cpuWorkers.get() != 0; }

void DispatchFrameJobs(const FrameJob* jobs, uint32_t count)
{
    g_inlineCount = 0u;
    if (!jobs || count == 0u)
        return;
    const bool useWorkers = FrameWorkersEnabled();
    if (useWorkers)
        EnsureStarted();

    uint32_t nextWorker = 0u;
    for (uint32_t i = 0u; i < count; ++i)
    {
        if (!jobs[i].fn)
            continue;
        bool dispatched = false;
        if (useWorkers)
        {
            while (nextWorker < kMaxFrameWorkers)
            {
                Worker& w = g_workers[nextWorker++];
#ifdef __vita__
                if (w.thread >= 0 && w.wake >= 0 && w.done >= 0 && !w.busy)
                {
                    w.job = jobs[i];
                    w.busy = true;
                    __atomic_thread_fence(__ATOMIC_RELEASE);
                    sceKernelSignalSema(w.wake, 1);
                    dispatched = true;
                    break;
                }
#else
                if (w.running)
                {
                    {
                        std::lock_guard<std::mutex> lk(w.mtx);
                        w.job = jobs[i];
                        w.hasJob = true;
                        w.busy = true;
                    }
                    w.wakeCv.notify_one();
                    dispatched = true;
                    break;
                }
#endif
            }
        }
        if (!dispatched)
        {
            if (g_inlineCount < kMaxInlineJobs)
                g_inlineJobs[g_inlineCount++] = jobs[i];
            else
                jobs[i].fn(jobs[i].arg);
        }
    }
}

void WaitFrameJobs()
{
    for (uint32_t i = 0u; i < g_inlineCount; ++i)
        if (g_inlineJobs[i].fn)
            g_inlineJobs[i].fn(g_inlineJobs[i].arg);
    g_inlineCount = 0u;

    for (uint32_t i = 0u; i < kMaxFrameWorkers; ++i)
    {
        Worker& w = g_workers[i];
#ifdef __vita__
        if (w.busy)
        {
            sceKernelWaitSema(w.done, 1, nullptr);
            __atomic_thread_fence(__ATOMIC_ACQUIRE);
            w.busy = false;
        }
#else
        if (w.running)
        {
            std::unique_lock<std::mutex> lk(w.mtx);
            w.doneCv.wait(lk, [&]() { return !w.busy; });
        }
#endif
    }
}

void ShutdownFrameWorkers()
{
    WaitFrameJobs();
    if (!g_started)
        return;
    for (uint32_t i = 0u; i < kMaxFrameWorkers; ++i)
    {
        Worker& w = g_workers[i];
#ifdef __vita__
        if (w.thread >= 0)
        {
            __atomic_store_n(&w.quit, true, __ATOMIC_RELEASE);
            if (w.wake >= 0)
                sceKernelSignalSema(w.wake, 1);
            sceKernelWaitThreadEnd(w.thread, nullptr, nullptr);
            sceKernelDeleteThread(w.thread);
            w.thread = -1;
        }
        if (w.wake >= 0)
            sceKernelDeleteSema(w.wake);
        if (w.done >= 0)
            sceKernelDeleteSema(w.done);
        w.wake = w.done = -1;
        w.busy = false;
#else
        if (w.running)
        {
            {
                std::lock_guard<std::mutex> lk(w.mtx);
                w.quit = true;
            }
            w.wakeCv.notify_one();
            w.thread.join();
            w.running = false;
            w.busy = false;
            w.hasJob = false;
        }
#endif
    }
    g_started = false;
}

} // namespace fuelgx
