#include "fuelgx/frame_workers.h"
#include "fuelgx/tunable.h"

#include <atomic>
#include <stdio.h>
#include <stdint.h>

using namespace fuelgx;

namespace
{
struct WorkArg
{
    uint32_t seed = 0;
    uint32_t out = 0;
    std::atomic<uint32_t>* ran = nullptr;
};

void RunWork(void* raw)
{
    WorkArg* a = static_cast<WorkArg*>(raw);
    uint32_t acc = a->seed;
    for (uint32_t i = 0; i < 4096u; ++i)
        acc = acc * 1664525u + 1013904223u + i;
    a->out = acc;
    if (a->ran)
        a->ran->fetch_add(1u, std::memory_order_relaxed);
}
} // namespace

int main()
{
    int failed = 0;
    auto check = [&](bool cond, const char* msg) {
        if (!cond)
        {
            printf("FAIL: %s\n", msg);
            ++failed;
        }
    };

    check(FrameWorkersEnabled(), "cpuworkers defaults to 1");

    // 1. Serial mode (cpuworkers=0): deterministic results, runs inline.
    tune::Set("cpuworkers", 0, false);
    check(!FrameWorkersEnabled(), "cpuworkers=0 disables workers");
    std::atomic<uint32_t> ranSerial{0u};
    WorkArg serialArgs[4] = {
        {11u, 0u, &ranSerial}, {22u, 0u, &ranSerial}, {33u, 0u, &ranSerial}, {44u, 0u, &ranSerial}};
    FrameJob jobs[4] = {
        {&RunWork, &serialArgs[0]},
        {&RunWork, &serialArgs[1]},
        {&RunWork, &serialArgs[2]},
        {&RunWork, &serialArgs[3]},
    };
    DispatchFrameJobs(jobs, 4u);
    WaitFrameJobs();
    check(ranSerial.load() == 4u, "serial ran all 4 jobs");

    // 2. Parallel mode (cpuworkers=1): exact same outputs across 50 frames.
    tune::Set("cpuworkers", 1, false);
    check(FrameWorkersEnabled(), "cpuworkers=1 enables workers");
    for (uint32_t frame = 0u; frame < 50u; ++frame)
    {
        std::atomic<uint32_t> ranPar{0u};
        WorkArg parArgs[4] = {
            {11u, 0u, &ranPar}, {22u, 0u, &ranPar}, {33u, 0u, &ranPar}, {44u, 0u, &ranPar}};
        FrameJob pjobs[4] = {
            {&RunWork, &parArgs[0]},
            {&RunWork, &parArgs[1]},
            {&RunWork, &parArgs[2]},
            {&RunWork, &parArgs[3]},
        };
        DispatchFrameJobs(pjobs, 4u);
        WaitFrameJobs();
        check(ranPar.load() == 4u, "parallel ran all 4 jobs");
        for (int i = 0; i < 4; ++i)
            check(parArgs[i].out == serialArgs[i].out, "parallel output matches serial");
    }

    // 3. Shutdown + re-start cleanly.
    ShutdownFrameWorkers();
    std::atomic<uint32_t> ranAfter{0u};
    WorkArg afterArg = {11u, 0u, &ranAfter};
    FrameJob j1 = {&RunWork, &afterArg};
    DispatchFrameJobs(&j1, 1u);
    WaitFrameJobs();
    check(ranAfter.load() == 1u && afterArg.out == serialArgs[0].out, "restart after shutdown works");
    ShutdownFrameWorkers();

    printf("frame_workers_test: %s\n", failed == 0 ? "PASS" : "FAIL");
    return failed ? 1 : 0;
}
