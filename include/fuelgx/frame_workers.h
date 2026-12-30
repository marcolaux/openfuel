#pragma once
// Persistent per-frame CPU worker pool for parallel pre-draw culling and index generation.
//
// Workers run pure CPU jobs only: never invoke sceGxm* or Renderer queue methods on a worker thread.
// Controlled by the `cpuworkers` tunable (0 = serial inline path, 1 = parallel workers on idle user cores).
#include <stdint.h>

namespace fuelgx
{

struct FrameJob
{
    void (*fn)(void*) = nullptr;
    void* arg = nullptr;
};

constexpr uint32_t kMaxFrameWorkers = 2u;

// True when `cpuworkers` tunable is enabled (non-zero).
bool FrameWorkersEnabled();

// Dispatches up to kMaxFrameWorkers jobs to run concurrently on dedicated worker threads when enabled.
// Any overflow jobs (or all jobs when disabled) are executed synchronously on the caller during WaitFrameJobs().
// Every DispatchFrameJobs call must be paired with WaitFrameJobs() before dispatching again.
void DispatchFrameJobs(const FrameJob* jobs, uint32_t count);

// Executes any inline jobs and waits until all dispatched worker jobs have finished.
void WaitFrameJobs();

// Joins and destroys all persistent worker threads. Safe to call even if never started.
void ShutdownFrameWorkers();

} // namespace fuelgx
