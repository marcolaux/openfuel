// The keys that perf.cfg has of its own (perf_probe.h), besides `set <name> <value>` for the numbers of the program.
#pragma once

#include <string.h>

namespace fuelgx
{
namespace perf
{

// `set novsync 1` changes nothing: right is `novsync 1`. Six runs of December 2026 were measured with the wait for the screen that way.
inline bool IsConfigKey(const char* name)
{
    static const char* const kKeys[] = {"arm", "bus", "gpu", "xbar", "core4", "novsync", "pb", "laps", "counter", "idle", "off"};
    for (const char* key : kKeys)
        if (strcmp(name, key) == 0)
            return true;
    return false;
}

} // namespace perf
} // namespace fuelgx
