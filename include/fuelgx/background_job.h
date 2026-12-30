#pragma once
// One job that runs again and again in a thread of its own on the Vita, and at once on the host.

#include <functional>
#include <utility>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#include "fuelgx/load_turn.h"
#endif

namespace fuelgx
{

class BackgroundJob
{
public:
    BackgroundJob() = default;
    ~BackgroundJob() { Stop(); }
    BackgroundJob(const BackgroundJob&) = delete;
    BackgroundJob& operator=(const BackgroundJob&) = delete;

    // `below`: how many steps of priority below the calling thread.
    bool Open(const char* name, int below, std::function<void()> work, int stackKiB = 128)
    {
        Stop();
        work_ = std::move(work);
#ifdef __vita__
        quit_ = false;
        wake_ = sceKernelCreateSema(name, 0, 0, 1, nullptr);
        done_ = sceKernelCreateSema(name, 0, 0, 1, nullptr);
        thread_ = sceKernelCreateThread(name, ThreadMain, load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + below,
                                        static_cast<SceSize>(stackKiB) * 1024u, 0, 0, nullptr);
        BackgroundJob* self = this;
        if (wake_ < 0 || done_ < 0 || thread_ < 0 || sceKernelStartThread(thread_, sizeof(self), &self) < 0)
        {
            if (thread_ >= 0)
                sceKernelDeleteThread(thread_);
            thread_ = -1;
            Stop();
            return false;
        }
#else
        (void)name;
        (void)below;
        (void)stackKiB;
#endif
        return true;
    }

    // Lets a running job end.
    void Stop()
    {
#ifdef __vita__
        if (thread_ >= 0)
        {
            quit_ = true;
            sceKernelSignalSema(wake_, 1);
            sceKernelWaitThreadEnd(thread_, nullptr, nullptr);
            sceKernelDeleteThread(thread_);
        }
        if (wake_ >= 0)
            sceKernelDeleteSema(wake_);
        if (done_ >= 0)
            sceKernelDeleteSema(done_);
        thread_ = wake_ = done_ = -1;
#endif
        busy_ = false;
    }

    // Only when not busy. The data of the job belongs to it until TakeResult() is true.
    void Start()
    {
        busy_ = true;
#ifdef __vita__
        sceKernelSignalSema(wake_, 1);
#else
        work_();
#endif
    }
    bool Busy() const { return busy_; }

    // True once for each finished job.
    bool TakeResult(bool wait)
    {
        if (!busy_)
            return false;
#ifdef __vita__
        if ((wait ? sceKernelWaitSema(done_, 1, nullptr) : sceKernelPollSema(done_, 1)) < 0)
            return false;
#else
        (void)wait;
#endif
        busy_ = false;
        return true;
    }

private:
    std::function<void()> work_;
    bool busy_ = false;
#ifdef __vita__
    SceUID thread_ = -1, wake_ = -1, done_ = -1;
    volatile bool quit_ = false;
    static int ThreadMain(SceSize, void* arg)
    {
        BackgroundJob& job = **static_cast<BackgroundJob**>(arg);
        while (sceKernelWaitSema(job.wake_, 1, nullptr) >= 0 && !job.quit_)
        {
            job.work_();
            sceKernelSignalSema(job.done_, 1);
        }
        return 0;
    }
#endif
};

} // namespace fuelgx
