#pragma once
// Test aid (tunable "arenacheck"): does a picture that may still be drawn read the vertices a new tile is about to overwrite?
// It looks through the indices themselves, for the ranges of merged draws also span vertices that nobody reads.

#include <cstddef>
#include <cstdint>
#include <vector>

namespace fuelgx
{

template <uint32_t kPictures> class ArenaWatch
{
public:
    // A draw of picture `frame`: `count` indices from `indices` on, relative to vertex `base` of `buffer`. They must stay as
    // they are until the picture is `kPictures` old.
    void Note(uint32_t frame, const void* buffer, const uint16_t* indices, uint32_t count, uint32_t base)
    {
        Picture& p = m_pictures[frame % kPictures];
        if (p.frame != frame || !p.used)
        {
            p.draws.clear();
            p.frame = frame;
            p.used = true;
        }
        p.draws.push_back({buffer, indices, count, base});
    }
    // The GPU has nothing left to do.
    void Idle()
    {
        for (Picture& p : m_pictures)
            p.used = false;
    }
    // Before the draws of picture `frame`: how many of the last `kPictures` pictures read a vertex of [first, first + count).
    uint32_t Readers(uint32_t frame, const void* buffer, uint32_t first, uint32_t count)
    {
        uint32_t readers = 0u;
        ++writes;
        for (const Picture& p : m_pictures)
            readers += p.used && frame - p.frame <= kPictures && Reads(p, buffer, first, count) ? 1u : 0u;
        hits += readers > 0u ? 1u : 0u;
        return readers;
    }

    uint32_t writes = 0u, hits = 0u;
    uint64_t looked = 0u; // indices; 0 with writes above 0: the check saw no draws

private:
    struct Draw
    {
        const void* buffer;
        const uint16_t* indices;
        uint32_t count, base;
    };
    struct Picture
    {
        uint32_t frame = 0u;
        bool used = false;
        std::vector<Draw> draws;
    };
    Picture m_pictures[kPictures];

    bool Reads(const Picture& p, const void* buffer, uint32_t first, uint32_t count)
    {
        for (const Draw& d : p.draws)
        {
            if (d.buffer != buffer)
                continue;
            looked += d.count;
            for (uint32_t i = 0u; i < d.count; ++i)
                if (d.base + d.indices[i] - first < count)
                    return true;
        }
        return false;
    }
};

} // namespace fuelgx
