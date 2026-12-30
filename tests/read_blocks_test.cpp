// Host test of read_blocks.h: the same bytes as from the file, each block read once, large pieces and an end beyond the last
// whole block as they are.
#include "fuelgx/read_blocks.h"

#include <cstdio>
#include <cstdlib>

using fuelgx::ReadBlocks;

int main()
{
    std::vector<uint8_t> file(10u * ReadBlocks::kBlock + 777u);
    for (size_t i = 0; i < file.size(); ++i)
        file[i] = static_cast<uint8_t>(i * 131u + (i >> 9));
    int reads = 0, failures = 0;
    bool broken = false;
    const auto device = [&](uint64_t at, void* to, size_t n) {
        ++reads;
        if (broken || at + n > file.size())
            return false;
        memcpy(to, file.data() + at, n);
        return true;
    };
    const auto check = [&](bool ok, const char* what) {
        if (!ok)
        {
            ++failures;
            printf("FAIL read_blocks_test: %s\n", what);
        }
    };
    ReadBlocks blocks;
    check(!blocks.On(), "off at first");
    blocks.Reset(64u);
    std::vector<uint8_t> got(ReadBlocks::kBlock);
    srand(5);
    for (int k = 0; k < 3000; ++k)
    {
        const size_t n = 1u + static_cast<size_t>(rand()) % (ReadBlocks::kBlock / 2u);
        const size_t at = static_cast<size_t>(rand()) % (file.size() - n + 1u);
        check(blocks.Read(at, got.data(), n, file.size(), device) && memcmp(got.data(), file.data() + at, n) == 0, "bytes");
    }
    check(reads == 11, "each block once");
    check(blocks.Read(5u, got.data(), ReadBlocks::kBlock / 2u + 1u, file.size(), device) && reads == 12, "a large piece as it is");

    blocks.Reset(2u); // no room after two blocks: read as asked for, across a border too
    reads = 0;
    for (size_t b = 0; b < 4u; ++b)
        check(blocks.Read(b * ReadBlocks::kBlock + 9u, got.data(), 50u, file.size(), device) &&
                  memcmp(got.data(), file.data() + b * ReadBlocks::kBlock + 9u, 50u) == 0, "with little room");
    check(blocks.Read(2u * ReadBlocks::kBlock - 20u, got.data(), 50u, file.size(), device) &&
              memcmp(got.data(), file.data() + 2u * ReadBlocks::kBlock - 20u, 50u) == 0, "across the last kept block");
    check(reads == 5, "reads with little room");

    blocks.Reset(4u);
    broken = true;
    check(!blocks.Read(9u, got.data(), 50u, file.size(), device), "a failed read is told");
    broken = false;
    check(blocks.Read(9u, got.data(), 50u, file.size(), device) && got[0] == file[9], "and nothing of it is kept");
    blocks.Reset(0u);
    check(!blocks.On(), "off again");
    if (failures == 0)
        printf("PASS read_blocks_test\n");
    return failures != 0;
}
