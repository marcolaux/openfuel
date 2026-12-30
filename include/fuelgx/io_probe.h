// Diagnosis of card stalls: how long the card calls take where the program writes (log, screenshot, profile) and where it
// reads during play (music, world streaming). Nothing is written to the card during play: a call over 200 ms prints one
// line over PrincessLog only, and Report() prints the longest of each in the final summary.
#pragma once
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#include <stdint.h>

namespace fuelgx
{
namespace ioprobe
{
enum Site { kLog, kShot, kFile, kMusic, kStream, kSites };
enum Op { kOpen, kWrite, kClose, kRead, kOps };

void Note(Site site, Op op, const char* file, uint64_t startMicros);
void Report();

// r = Timed(kLog, kOpen, path, [&] { return sceIoOpen(...); });
template <class Call>
inline auto Timed(Site site, Op op, const char* file, Call call) -> decltype(call())
{
    const uint64_t start = sceKernelGetProcessTimeWide();
    const auto result = call();
    Note(site, op, file, start);
    return result;
}
} // namespace ioprobe
} // namespace fuelgx
#endif
