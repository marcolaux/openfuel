// Host test of tile_ring.h: a step from tile to tile finds the same slots as a division for each.
#include "fuelgx/tile_ring.h"

#include <cstdio>

int main()
{
    unsigned checks = 0u, fails = 0u;
    for (int32_t n = 1; n <= 40; ++n)
        for (int32_t first = -2500; first <= 2500; first += n % 3 + 1)
        {
            fuelgx::RingStep slot(first, n);
            for (int32_t at = first; at < first + 2 * n + 3; ++at, ++slot)
            {
                int32_t want = at;
                while (want < 0)
                    want += n;
                while (want >= n)
                    want -= n;
                ++checks;
                fails += *slot == want && fuelgx::RingSlot(at, n) == want ? 0u : 1u;
            }
        }
    printf("tile_ring_test: %u checks, %u failures\n", checks, fails);
    return fails == 0u ? 0 : 1;
}
