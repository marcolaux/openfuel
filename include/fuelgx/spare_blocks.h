// Blocks of graphics memory made ahead: one thread puts them here, another one takes them. No lock, nobody waits.
#pragma once

#include <atomic>
#include <stdint.h>

namespace fuelgx
{

struct SpareBlock
{
    int32_t uid = -1;
    void* base = nullptr;
};

class SpareBlocks
{
public:
    static constexpr uint32_t kMost = 4u;

    bool Put(const SpareBlock& block)
    {
        for (Place& p : places_)
        {
            uint32_t empty = kEmpty;
            if (!p.state.compare_exchange_strong(empty, kBusy, std::memory_order_acquire))
                continue;
            p.block = block;
            p.state.store(kFull, std::memory_order_release);
            return true;
        }
        return false;
    }

    bool Take(SpareBlock* block)
    {
        for (Place& p : places_)
        {
            uint32_t full = kFull;
            if (!p.state.compare_exchange_strong(full, kBusy, std::memory_order_acquire))
                continue;
            *block = p.block;
            p.state.store(kEmpty, std::memory_order_release);
            return true;
        }
        return false;
    }

    uint32_t Count() const
    {
        uint32_t n = 0u;
        for (const Place& p : places_)
            n += p.state.load(std::memory_order_relaxed) == kFull ? 1u : 0u;
        return n;
    }

private:
    enum : uint32_t { kEmpty, kBusy, kFull };
    struct Place
    {
        std::atomic<uint32_t> state{kEmpty};
        SpareBlock block;
    };
    Place places_[kMost];
};

// What the thread beside the game has to do. `freeBytes`: main memory nobody has. A block is only made while there is plenty, and
// given back when the rest of the game gets short of it.
enum class SpareWork { None, Make, GiveBack };
inline SpareWork NextSpareWork(uint32_t have, uint32_t wanted, int64_t freeBytes)
{
    constexpr int64_t kMiB = 1024 * 1024;
    if (have > 0u && (have > wanted || freeBytes < 8 * kMiB))
        return SpareWork::GiveBack;
    return have < wanted && freeBytes >= 14 * kMiB ? SpareWork::Make : SpareWork::None;
}

// How long an archive waits for the block that is being made: never for one the system has just refused, and not longer than
// kMostPictures while none arrives. After that it takes what there is, as without a spare block.
class SparePatience
{
public:
    static constexpr uint32_t kMostPictures = 30u;

    void Arrived() { waited_ = 0u; }
    bool Wait(bool refused)
    {
        if (refused || waited_ >= kMostPictures)
            return false;
        ++waited_;
        return true;
    }

private:
    uint32_t waited_ = 0u;
};

} // namespace fuelgx
