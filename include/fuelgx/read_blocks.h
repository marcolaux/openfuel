#pragma once
// Many small reads scattered over one part of a file: each block of the file that is touched is read once as a whole and kept
// until the reader is done. The window of read_window.h is for a walk that runs on; here nothing runs on.

#include <map>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#include <utility>
#include <vector>

namespace fuelgx
{

class ReadBlocks
{
public:
    static constexpr size_t kBlock = 32u * 1024u;

    // Keeps at most `blocks` of them; what comes after that is read as it is asked for. 0 ends it and frees them.
    void Reset(size_t blocks)
    {
        kept_.clear();
        most_ = blocks;
    }
    bool On() const { return most_ > 0u; }

    // `device(offset, dst, bytes)` reads the file, of `fileSize` bytes; the range asked for must lie inside it.
    template <class Device>
    bool Read(uint64_t offset, void* dst, size_t bytes, uint64_t fileSize, const Device& device)
    {
        if (bytes > kBlock / 2u)
            return device(offset, dst, bytes);
        uint8_t* out = static_cast<uint8_t*>(dst);
        while (bytes > 0u)
        {
            const uint64_t start = offset / kBlock * kBlock;
            const size_t in = static_cast<size_t>(offset - start), n = bytes < kBlock - in ? bytes : kBlock - in;
            auto it = kept_.find(start);
            if (it == kept_.end())
            {
                if (kept_.size() >= most_)
                    return device(offset, out, bytes);
                const uint64_t left = fileSize - start;
                std::vector<uint8_t> block(left < kBlock ? static_cast<size_t>(left) : kBlock);
                if (!device(start, block.data(), block.size()))
                    return false;
                it = kept_.emplace(start, std::move(block)).first;
            }
            memcpy(out, it->second.data() + in, n);
            out += n, offset += n, bytes -= n;
        }
        return true;
    }

private:
    std::map<uint64_t, std::vector<uint8_t>> kept_; // by the offset of the block
    size_t most_ = 0u;
};

} // namespace fuelgx
