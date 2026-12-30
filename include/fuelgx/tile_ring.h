#pragma once
// A window of n x n tiles that moves with the viewer keeps tile (x, z) in slot (x mod n, z mod n). A row of neighbours takes neighbouring
// slots: one division for its first one, then one step each. The Vita's processor has no instruction for a division.

#include <stdint.h>

#include "fuelgx/tunable.h"

namespace fuelgx
{

// For the tiles of the plants and the cells of the props. 1: the slots of a row are counted on. 0: divisions for each tile. 2: both, a
// difference is a line "FAIL ringstep", 3: as 2 with a wrong answer.
inline tune::Tunable g_ringStep("ringstep", 1);

inline int32_t RingSlot(int32_t at, int32_t n) { return ((at % n) + n) % n; }

class RingStep
{
public:
    RingStep(int32_t first, int32_t n) : n_(n), slot_(RingSlot(first, n)) {}
    int32_t operator*() const { return slot_; }
    void operator++()
    {
        if (++slot_ == n_)
            slot_ = 0;
    }

private:
    int32_t n_, slot_;
};

} // namespace fuelgx
