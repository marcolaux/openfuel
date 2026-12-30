// Read-ahead for a walk over many small records of a file: one device read per window instead of one per record.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <vector>

namespace fuelgx
{

class ReadWindow
{
public:
    static constexpr size_t kAfterJump = 4u * 1024u; // read after a jump: the walk may jump again

    // Windows of `bytes`; 0 ends the read-ahead and frees the window.
    void Reset(size_t bytes)
    {
        std::vector<uint8_t>(bytes).swap(data_);
        start_ = 0u;
        held_ = 0u;
    }

    // `device(offset, dst, bytes)` reads the file, of `fileSize` bytes; the range asked for must lie inside it.
    // Larger pieces than half a window, and all while there is no window, go to the device as they are.
    template <class Device>
    bool Read(uint64_t offset, void* dst, size_t bytes, uint64_t fileSize, const Device& device)
    {
        if (bytes > data_.size() / 2u)
            return device(offset, dst, bytes);
        if (offset < start_ || offset + bytes > start_ + held_)
        {
            const uint64_t left = fileSize - offset;
            // A whole window only while the walk runs on: the blocks with few, large records would else be read whole.
            const bool runsOn = held_ != 0u && offset >= start_ && offset <= start_ + held_ + kAfterJump;
            size_t want = runsOn ? data_.size() : kAfterJump;
            if (want < bytes)
                want = bytes;
            if (want > data_.size())
                want = data_.size();
            const size_t take = left < want ? static_cast<size_t>(left) : want;
            held_ = 0u;
            if (!device(offset, data_.data(), take))
                return false;
            start_ = offset;
            held_ = take;
        }
        memcpy(dst, data_.data() + static_cast<size_t>(offset - start_), bytes);
        return true;
    }

private:
    std::vector<uint8_t> data_;
    uint64_t start_ = 0u;
    size_t held_ = 0u; // of data_ that was read
};

} // namespace fuelgx
