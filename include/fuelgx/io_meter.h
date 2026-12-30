// What the archive readers took from the card, for the startup line. Header only: every reader can count.
#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include "fuelgx/io_probe.h"
#endif

namespace fuelgx
{
namespace io_meter
{

inline std::atomic<uint32_t> reads{0u}, kib{0u}, micros{0u}; // since the start; the differences count

inline uint32_t Now()
{
#ifdef __vita__
    return static_cast<uint32_t>(sceKernelGetProcessTimeWide());
#else
    return 0u;
#endif
}

// One read of `bytes` that began at `since` (Now()).
inline void Add(size_t bytes, uint32_t since)
{
    reads.fetch_add(1u, std::memory_order_relaxed);
    kib.fetch_add(static_cast<uint32_t>((bytes + 1023u) / 1024u), std::memory_order_relaxed);
    const uint32_t took = Now() - since;
    micros.fetch_add(took, std::memory_order_relaxed);
#ifdef __vita__
    ioprobe::Note(ioprobe::kStream, ioprobe::kRead, "archive read", sceKernelGetProcessTimeWide() - took);
#endif
}

// What BackfillSubArchiveScene reads for the archives of a place, and how much of it the map or another archive has already.
// Since the start, like the above; the time is added up over the threads.
struct Fetches
{
    std::atomic<uint32_t> all{0u}, again{0u}, againMicros{0u};
    void Add(bool had, uint32_t since)
    {
        all.fetch_add(1u, std::memory_order_relaxed);
        if (!had)
            return;
        again.fetch_add(1u, std::memory_order_relaxed);
        againMicros.fetch_add(Now() - since, std::memory_order_relaxed);
    }
};
inline Fetches archiveMeshes, archiveTextures;

} // namespace io_meter
} // namespace fuelgx
