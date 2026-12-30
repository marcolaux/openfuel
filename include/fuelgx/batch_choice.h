// Which materials of an archive get a static batch (GxmWorldStaticBatch) when not all fit into the memory for them.
// Knows no renderer (tests/occlusion_test.cpp).
#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace fuelgx
{

struct BatchCost
{
    uint32_t copies = 0; // draw groups with this material
    uint32_t bytes = 0;  // their vertices, copied once per group
};

// Indices into `all`, cheapest saved draw first: n copies in one draw save n - 1. What does not fit is left out, smaller
// ones after it may still fit. Equal ones keep their order.
inline std::vector<size_t> ChooseBatches(const std::vector<BatchCost>& all, uint32_t minCopies, uint32_t maxBytes)
{
    std::vector<size_t> order;
    for (size_t i = 0u; i < all.size(); ++i)
    {
        if (all[i].copies >= minCopies && all[i].copies >= 2u)
            order.push_back(i);
    }
    std::stable_sort(order.begin(), order.end(), [&](size_t a, size_t b) {
        return static_cast<uint64_t>(all[a].bytes) * (all[b].copies - 1u) < static_cast<uint64_t>(all[b].bytes) * (all[a].copies - 1u);
    });
    std::vector<size_t> chosen;
    uint32_t used = 0u;
    for (const size_t i : order)
    {
        if (all[i].bytes > maxBytes - used)
            continue;
        used += all[i].bytes;
        chosen.push_back(i);
    }
    return chosen;
}

} // namespace fuelgx
