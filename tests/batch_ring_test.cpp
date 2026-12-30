// batch_ring.h: no list lies on one of the 11 before it, and the full size always has room.
#include "fuelgx/batch_ring.h"

#include <cstdio>
#include <deque>
#include <random>

using namespace fuelgx;

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failures; } } while (0)

int main()
{
    std::mt19937 rng(5u);
    for (uint32_t round = 0u; round < 200u; ++round)
    {
        const uint32_t most = 1u + rng() % 500u;
        const bool full = round % 2u == 0u;
        BatchRing ring;
        ring.Reset(full ? static_cast<uint32_t>(BatchRingFull(most)) : most);
        std::deque<std::pair<uint32_t, uint32_t>> last;
        uint32_t grown = 0u;
        for (uint32_t i = 0u; i < 2000u; ++i)
        {
            const uint32_t count = rng() % 3u ? rng() % (most + 1u) : most;
            uint32_t start = 0u;
            while (!ring.Place(count, &start))
            {
                CHECK(!full);
                const uint32_t size = BatchRingGrown(ring.Size(), most);
                CHECK(size > ring.Size());
                if (size <= ring.Size())
                    return 1;
                ring.Reset(size);
                last.clear(); // another buffer
                ++grown;
            }
            CHECK(start + count <= ring.Size());
            for (const auto& [a, b] : last)
                CHECK(start >= b || start + count <= a || count == 0u || a == b);
            last.push_back({start, start + count});
            if (last.size() > kBatchRingUses - 1u)
                last.pop_front();
        }
        CHECK(grown <= 4u);
    }

    BatchRing ring;
    ring.Reset(30u);
    uint32_t start = 99u;
    CHECK(!ring.Place(31u, &start) && start == 99u);
    CHECK(ring.Place(20u, &start) && start == 0u);
    CHECK(!ring.Place(20u, &start)); // the first may still be read
    CHECK(ring.Place(10u, &start) && start == 20u);
    for (uint32_t i = 0u; i < kBatchRingUses - 2u; ++i)
        CHECK(ring.Place(0u, &start));
    CHECK(ring.Place(20u, &start) && start == 0u); // 12 lists later it is free
    std::printf("batch ring: %d failures\n", g_failures);
    return g_failures ? 1 : 0;
}
