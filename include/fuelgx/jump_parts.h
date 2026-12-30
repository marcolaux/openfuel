// Where the time of a jump goes, from the press to the clear picture: every mark ends one part. For one line in the log.
#pragma once

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>

namespace fuelgx
{

class JumpParts
{
public:
    void Begin(uint64_t nowUs)
    {
        *this = JumpParts();
        last_ = nowUs;
        runs_ = true;
    }
    bool Runs() const { return runs_; }
    void End() { runs_ = false; }

    // What took the time since the last mark; a name that comes again adds up. `heapKiB`: in use at this moment.
    void Mark(const char* name, uint64_t nowUs, uint32_t heapKiB)
    {
        if (!runs_)
            return;
        uint32_t at = 0u;
        while (at < count_ && strcmp(parts_[at].name, name) != 0)
            ++at;
        if (at == count_ && count_ < kParts)
            parts_[count_++].name = name;
        at = std::min(at, kParts - 1u); // no part of the time is lost
        parts_[at].us += nowUs - last_;
        last_ = nowUs;
        if (heapKiB > heapKiB_)
            heapKiB_ = heapKiB, heapAt_ = name;
    }

    // " name=ms name=ms", what took less than a millisecond left out.
    void Write(char* out, size_t cap) const
    {
        size_t at = 0u;
        out[0] = '\0';
        for (uint32_t i = 0u; i < count_; ++i)
        {
            if (parts_[i].us < 1000u)
                continue;
            const int n = snprintf(out + at, cap - at, " %s=%u", parts_[i].name, static_cast<unsigned>(parts_[i].us / 1000u));
            if (n < 0 || static_cast<size_t>(n) >= cap - at)
            {
                out[at] = '\0'; // no half entry
                return;
            }
            at += static_cast<size_t>(n);
        }
    }
    uint32_t HeapKiB() const { return heapKiB_; }     // the most in use at a mark
    const char* HeapAt() const { return heapAt_; }    // and at which

private:
    static constexpr uint32_t kParts = 32u;
    struct Part
    {
        const char* name = "";
        uint64_t us = 0u;
    };
    Part parts_[kParts];
    uint32_t count_ = 0u, heapKiB_ = 0u;
    const char* heapAt_ = "";
    uint64_t last_ = 0u;
    bool runs_ = false;
};

} // namespace fuelgx
