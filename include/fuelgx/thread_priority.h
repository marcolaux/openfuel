#pragma once
// The priority of a worker thread that changes for a while. The number set at first is kept, so that going back does not
// depend on what happened in between. A greater number is a lower priority.
#ifdef __vita__
#include <string.h>

#include <psp2/kernel/threadmgr.h>
#endif

namespace fuelgx
{

class WorkerPriority
{
public:
    explicit WorkerPriority(int usual = 0) : usual_(usual) {}
    int Usual() const { return usual_; }
    // `steps` below the usual one, less than 0 = above it. False when the thread has another priority afterwards.
    bool Set(int thread, int steps) const
    {
#ifdef __vita__
        SceKernelThreadInfo info;
        memset(&info, 0, sizeof(info));
        info.size = sizeof(info);
        return thread >= 0 && sceKernelChangeThreadPriority(thread, usual_ + steps) >= 0 &&
               sceKernelGetThreadInfo(thread, &info) >= 0 && info.currentPriority == usual_ + steps;
#else
        (void)thread, (void)steps;
        return true;
#endif
    }

private:
    int usual_;
};

} // namespace fuelgx
