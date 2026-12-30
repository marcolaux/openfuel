// What a picture may give to the GPU while the player drives (Usa1SectorStreamer::UploadActiveSectorsToGxm). Counted in bytes and not in
// time, so that a drive in fixed steps is the same every time.
#pragma once

#include <stdint.h>

namespace fuelgx
{

class UploadPieces
{
public:
    static constexpr uint32_t kWhole = UINT32_MAX; // everything at once: behind the loading picture, after a jump
    static constexpr uint32_t kLeast = 4096u;      // the calls for a tiny texture or buffer count as much as this

    explicit UploadPieces(uint32_t most) : most_(most) {}

    // May one more piece begin? The first may always, however large it is.
    bool More() const { return most_ == kWhole || used_ < most_; }
    bool Whole() const { return most_ == kWhole; }
    void Spent(uint32_t bytes) { Add(bytes > kLeast ? bytes : kLeast); }
    void Before(uint32_t bytes) { Add(bytes); } // what others gave in this picture

    // For a step that cannot be divided and whose size is not known: it gets a picture without any other.
    bool Alone()
    {
        if (most_ == kWhole)
            return true;
        if (used_ != 0u)
            return false;
        used_ = most_;
        return true;
    }

private:
    void Add(uint32_t bytes) { used_ = bytes < kWhole - used_ ? used_ + bytes : kWhole; }
    uint32_t most_, used_ = 0u;
};

} // namespace fuelgx
