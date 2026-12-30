// src/vertex_registers.h
//
// Which of the registers c[0..252] a vertex program of the game reads, one bit per four registers (64 bytes). Portable; tests/
// vertex_registers_test.cpp. All programs declare the whole array, 4 KB a draw, and read about 600 bytes of it (2.6 KB with bones).
#pragma once

#include <stdint.h>
#include <string.h>

namespace fuelgx
{
namespace uniform
{

constexpr uint64_t kAllRegisterBlocks = ~0ull;

constexpr uint64_t RegisterBlocks(int first, int last) // the blocks with the registers first..last
{
    return (~0ull << (first / 4)) & (~0ull >> (63 - last / 4));
}

// What src/fast_shaders/*_vp.inc read besides the translated program they are built on.
constexpr uint64_t kFastRegisterBlocks = RegisterBlocks(29, 31) | RegisterBlocks(58, 60) | RegisterBlocks(64, 67);

// By the SHA-1 of the translated text, which a variant of a program keeps from its original. All of them for a text that
// tools/vertex_registers.py has not seen.
inline uint64_t RegisterBlocksRead(const uint8_t sha1[20])
{
    struct Row
    {
        uint64_t key, blocks;
    };
    static constexpr Row kRows[] = {
#include "vertex_registers.inc"
    };
    uint64_t key = 0u;
    for (int i = 0; i < 8; ++i)
        key = key << 8 | sha1[i];
    uint32_t low = 0u, high = sizeof(kRows) / sizeof(kRows[0]);
    while (low < high)
    {
        const uint32_t mid = (low + high) / 2u;
        if (kRows[mid].key < key)
            low = mid + 1u;
        else
            high = mid;
    }
    if (low == sizeof(kRows) / sizeof(kRows[0]) || kRows[low].key != key)
        return kAllRegisterBlocks;
    return kRows[low].blocks | kFastRegisterBlocks;
}

// Copies the blocks of `blocks` that begin below `floats`, neighbours in one go. Returns the number of floats copied.
inline uint32_t CopyRegisterBlocks(float* to, const float* from, uint32_t floats, uint64_t blocks)
{
    uint32_t copied = 0u;
    while (blocks != 0u)
    {
        const uint32_t first = static_cast<uint32_t>(__builtin_ctzll(blocks));
        const uint64_t rest = ~(blocks >> first);
        const uint32_t run = rest != 0u ? static_cast<uint32_t>(__builtin_ctzll(rest)) : 64u;
        const uint32_t begin = first * 16u;
        if (begin >= floats)
            break;
        const uint32_t count = begin + run * 16u > floats ? floats - begin : run * 16u;
        memcpy(to + begin, from + begin, count * sizeof(float));
        copied += count;
        if (first + run >= 64u)
            break;
        blocks &= ~0ull << (first + run);
    }
    return copied;
}

} // namespace uniform
} // namespace fuelgx
