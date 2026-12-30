// The next 16 seconds of a music file in memory, so that the music goes on while the card gives nothing. In heavy races
// a read of the music took up to 12 s although nobody else in the program was reading (docs/GAME_AUDIO.md, "Gaps in a full
// race"). One thread fills it, another one takes out of it; the owner locks around every call. The filling itself (Next to
// Done) runs outside the lock.
#pragma once

#include <stdint.h>
#include <string.h>

#include "fuelgx/big_block.h"

namespace fuelgx
{

class MusicStore
{
public:
    static constexpr uint32_t kPageBytes = 64u * 1024u;
    static constexpr int kPages = 32; // 2 MiB, 16 s of 16-bit stereo at 32 kHz

    void Allocate()
    {
        memory_.resize(static_cast<size_t>(kPageBytes) * kPages);
        LogBigBlock("music store", memory_.data(), memory_.size());
        Reset(0u);
    }
    bool Ready() const { return !memory_.empty(); }

    // Another file with `bytes` of sound: nothing of it is there yet. A page that is being filled stays the filler's.
    void Reset(uint32_t bytes)
    {
        bytes_ = bytes;
        ++file_;
        planned_ = 0;
        needed_ = -1;
        for (Slot& slot : slots_)
        {
            slot.page = -1;
            slot.failed = false;
        }
    }
    uint32_t File() const { return file_; }

    // The pages in the order in which they will be heard. What is not among them may go.
    void Plan(const int* pages, int count)
    {
        planned_ = count < kPages ? count : kPages;
        for (int i = 0; i < planned_; ++i)
            plan_[i] = pages[i];
    }

    // Filler: the next page to read into `*to`, or -1. Done must follow.
    int Next(uint8_t** to, uint32_t* offset, uint32_t* bytes)
    {
        if (needed_ >= 0 && !Find(needed_))
            return Take(needed_, to, offset, bytes);
        for (int i = 0; i < planned_; ++i)
            if (!Find(plan_[i]))
                return Take(plan_[i], to, offset, bytes);
        return -1;
    }
    // `file`: File() when Next gave the page.
    void Done(int page, uint32_t file, bool ok)
    {
        for (Slot& slot : slots_)
            if (slot.filling)
            {
                slot.filling = false;
                slot.page = file == file_ ? page : -1;
                slot.failed = !ok;
            }
    }

    enum class Result : uint8_t
    {
        Read,
        Missing, // the filler brings it next
        Failed,  // the card gave an error
    };
    // Up to `most` bytes from `offset` on, fewer at the end of what is there, but always at least `least`.
    Result Read(uint32_t offset, uint8_t* to, uint32_t least, uint32_t most, uint32_t* got)
    {
        *got = 0u;
        while (*got < most && offset < bytes_)
        {
            const int page = static_cast<int>(offset / kPageBytes);
            const Slot* const slot = Find(page);
            if (!slot || slot->filling || slot->failed)
            {
                if (*got >= least)
                    break;
                if (slot && slot->failed)
                    return Result::Failed;
                needed_ = page;
                return Result::Missing;
            }
            const uint32_t from = offset % kPageBytes;
            uint32_t piece = kPageBytes - from;
            piece = piece < most - *got ? piece : most - *got;
            piece = piece < bytes_ - offset ? piece : bytes_ - offset;
            memcpy(to + *got, Memory(*slot) + from, piece);
            *got += piece;
            offset += piece;
        }
        needed_ = -1;
        return *got >= least ? Result::Read : Result::Failed;
    }

    // Bytes that are there of the plan before the first hole.
    uint32_t Ahead() const
    {
        int i = 0;
        for (; i < planned_; ++i)
        {
            const Slot* const slot = Find(plan_[i]);
            if (!slot || slot->filling || slot->failed)
                break;
        }
        return static_cast<uint32_t>(i) * kPageBytes;
    }

private:
    struct Slot
    {
        int page = -1;
        bool filling = false, failed = false;
    };

    const Slot* Find(int page) const
    {
        for (const Slot& slot : slots_)
            if (slot.page == page)
                return &slot;
        return nullptr;
    }
    const uint8_t* Memory(const Slot& slot) const { return memory_.data() + static_cast<size_t>(&slot - slots_) * kPageBytes; }

    bool Planned(int page) const
    {
        if (page == needed_)
            return true;
        for (int i = 0; i < planned_; ++i)
            if (plan_[i] == page)
                return true;
        return false;
    }
    int Take(int page, uint8_t** to, uint32_t* offset, uint32_t* bytes)
    {
        const uint32_t at = static_cast<uint32_t>(page) * kPageBytes;
        if (page < 0 || at >= bytes_)
            return -1;
        Slot* use = nullptr;
        for (Slot& slot : slots_)
        {
            if (slot.filling)
                return -1; // one at a time
            if (!use && (slot.page < 0 || !Planned(slot.page)))
                use = &slot;
        }
        // All of them are to be heard: the page that is needed at once takes the place of the last one
        for (int i = planned_ - 1; !use && page == needed_ && i >= 0; --i)
            for (Slot& slot : slots_)
                if (slot.page == plan_[i])
                    use = &slot;
        if (!use)
            return -1;
        use->page = page;
        use->filling = true;
        use->failed = false;
        *to = memory_.data() + static_cast<size_t>(use - slots_) * kPageBytes;
        *offset = at;
        *bytes = bytes_ - at < kPageBytes ? bytes_ - at : kPageBytes;
        return page;
    }

    BigBytes memory_;
    uint32_t bytes_ = 0u, file_ = 0u;
    Slot slots_[kPages];
    int plan_[kPages] = {};
    int planned_ = 0;
    int needed_ = -1;
};

} // namespace fuelgx
