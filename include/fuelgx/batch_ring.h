#pragma once
// Where the index lists of the static batches (GxmWorldStaticBatch) go in one index buffer: one list behind the other, from the start
// again at the end. A list stays as it is for the next kBatchRingUses - 1 lists, because the GPU may still read it.

#include <algorithm>
#include <cstdint>

namespace fuelgx
{

constexpr uint32_t kBatchRingUses = 12u; // three passes for each of the four pictures that can be in work

class BatchRing
{
public:
    // Forgets the lists: for a new buffer of `size` indices.
    void Reset(uint32_t size)
    {
        *this = BatchRing();
        size_ = size;
    }
    uint32_t Size() const { return size_; }

    // Room for `count` indices from `*start` on. False: only over a list the GPU may still read, or never; nothing has changed then.
    bool Place(uint32_t count, uint32_t* start)
    {
        if (count > size_)
            return false;
        const uint32_t at = count > size_ - head_ ? 0u : head_;
        for (const Range& r : ranges_)
            if (at < r.end && r.start < at + count)
                return false;
        ranges_[next_] = {at, at + count};
        next_ = (next_ + 1u) % (kBatchRingUses - 1u);
        head_ = at + count;
        *start = at;
        return true;
    }

private:
    struct Range
    {
        uint32_t start = 0u, end = 0u;
    };
    Range ranges_[kBatchRingUses - 1u];
    uint32_t next_ = 0u, head_ = 0u, size_ = 0u;
};

// A ring in which lists of at most `most` indices always find room: all lists in use, and what is left over at the end.
inline uint64_t BatchRingFull(uint32_t most) { return static_cast<uint64_t>(most) * (kBatchRingUses + 1u); }

// The next size when a list found no room.
inline uint32_t BatchRingGrown(uint32_t size, uint32_t most)
{
    return static_cast<uint32_t>(std::min<uint64_t>(std::max<uint64_t>(2ull * size, most), BatchRingFull(most)));
}

} // namespace fuelgx
