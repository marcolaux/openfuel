// What a picture may upload while driving (upload_pieces.h), and the blocks made ahead (spare_blocks.h).
#include "fuelgx/spare_blocks.h"
#include "fuelgx/upload_pieces.h"

#include <initializer_list>
#include <stdio.h>
#include <thread>
#include <vector>

using namespace fuelgx;

static int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(++failures, printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x)))

// An archive as the streamer gives it: a step alone, pieces, a step alone. Returns the pictures; `most`: the largest one in bytes.
static uint32_t Drive(const std::vector<uint32_t>& sizes, uint32_t limit, uint32_t before, uint32_t* most)
{
    uint32_t stage = 0u, pictures = 0u;
    size_t done = 0u;
    *most = 0u;
    while (stage < 3u && pictures < 100000u)
    {
        UploadPieces pieces(limit);
        const uint32_t others = pictures < 3u ? before : 0u; // the map's own come first, for a few pictures
        pieces.Before(others);
        uint32_t bytes = others;
        ++pictures;
        if (stage == 0u && pieces.Alone())
            stage = 1u;
        while (stage == 1u && done < sizes.size() && pieces.More())
            pieces.Spent(sizes[done]), bytes += sizes[done++];
        if (stage == 1u && done == sizes.size())
            stage = 2u;
        if (stage == 2u && pieces.Alone())
            stage = 3u;
        *most = bytes > *most ? bytes : *most;
    }
    CHECK(done == sizes.size());
    return pictures;
}

int main()
{
    constexpr uint32_t kLimit = 96u * 1024u;
    std::vector<uint32_t> sizes;
    uint32_t sum = 0u, largest = 0u, seed = 7u;
    for (uint32_t i = 0u; i < 300u; ++i)
    {
        seed = seed * 1664525u + 1013904223u;
        sizes.push_back(100u + (seed >> 8) % 40000u);
        sum += sizes.back();
        largest = sizes.back() > largest ? sizes.back() : largest;
    }
    uint32_t most = 0u;
    const uint32_t pictures = Drive(sizes, kLimit, 0u, &most);
    CHECK(most < kLimit + largest);       // at most one piece over the limit
    CHECK(pictures <= sum / kLimit + 20u); // and no picture wasted
    CHECK(Drive(sizes, UploadPieces::kWhole, 0u, &most) == 1u && most == sum);
    CHECK(Drive(sizes, UploadPieces::kWhole, kLimit, &most) == 1u);
    CHECK(Drive(sizes, kLimit, kLimit, &most) >= pictures + 3u); // the map goes first, then all comes in the end
    CHECK(Drive({}, kLimit, 0u, &most) == 2u && most == 0u);
    CHECK(Drive({5000000u, 1u}, kLimit, 0u, &most) == 4u); // larger than the limit: alone, but it comes

    UploadPieces tiny(kLimit); // a thousand empty ones are not free
    uint32_t n = 0u;
    for (; tiny.More(); ++n)
        tiny.Spent(0u);
    CHECK(n == kLimit / UploadPieces::kLeast);
    CHECK(!tiny.Alone());
    UploadPieces full(kLimit);
    full.Before(UINT32_MAX);
    full.Spent(UINT32_MAX); // does not run over
    CHECK(!full.More());
    UploadPieces alone(kLimit);
    CHECK(alone.Alone() && !alone.More() && !alone.Alone());
    CHECK(!alone.Whole() && UploadPieces(UploadPieces::kWhole).Whole());

    SpareBlocks shelf;
    SpareBlock b;
    CHECK(!shelf.Take(&b) && shelf.Count() == 0u);
    for (uint32_t i = 0u; i < SpareBlocks::kMost; ++i)
        CHECK(shelf.Put({static_cast<int32_t>(i), nullptr}));
    CHECK(!shelf.Put({99, nullptr}) && shelf.Count() == SpareBlocks::kMost);
    uint32_t seen = 0u;
    while (shelf.Take(&b))
        seen |= 1u << b.uid;
    CHECK(seen == (1u << SpareBlocks::kMost) - 1u);

    constexpr uint32_t kBlocks = 20000u; // every block arrives once
    std::vector<uint8_t> got(kBlocks, 0u);
    std::thread maker([&] {
        for (uint32_t i = 0u; i < kBlocks; ++i)
            while (!shelf.Put({static_cast<int32_t>(i), &got[i]}))
                std::this_thread::yield();
    });
    for (uint32_t taken = 0u; taken < kBlocks;)
        if (shelf.Take(&b))
            ++taken, ++got[static_cast<size_t>(b.uid)], CHECK(b.base == &got[static_cast<size_t>(b.uid)]);
        else
            std::this_thread::yield();
    maker.join();
    for (const uint8_t times : got)
        CHECK(times == 1u);

    constexpr int64_t kMiB = 1024 * 1024;
    CHECK(NextSpareWork(0u, 1u, 30 * kMiB) == SpareWork::Make);
    CHECK(NextSpareWork(1u, 1u, 30 * kMiB) == SpareWork::None);
    CHECK(NextSpareWork(0u, 1u, 10 * kMiB) == SpareWork::None && NextSpareWork(1u, 1u, 10 * kMiB) == SpareWork::None);
    CHECK(NextSpareWork(1u, 1u, 5 * kMiB) == SpareWork::GiveBack && NextSpareWork(0u, 1u, -kMiB) == SpareWork::None);
    CHECK(NextSpareWork(1u, 0u, 30 * kMiB) == SpareWork::GiveBack && NextSpareWork(0u, 0u, 30 * kMiB) == SpareWork::None);
    for (int64_t free = -2 * kMiB; free < 40 * kMiB; free += kMiB / 4) // never back and forth
        if (NextSpareWork(0u, 1u, free) == SpareWork::Make)
            CHECK(NextSpareWork(1u, 1u, free - 2 * kMiB) == SpareWork::None);

    SparePatience patience;
    CHECK(!patience.Wait(true)); // refused: no picture is lost
    for (int round = 0; round < 2; ++round)
    {
        uint32_t pictures = 0u;
        while (pictures < 1000u && patience.Wait(false))
            ++pictures;
        CHECK(pictures == SparePatience::kMostPictures && !patience.Wait(false)); // a thread that never answers, and not again for the next piece
        patience.Arrived();
    }
    CHECK(patience.Wait(false));

    printf("upload_pieces_test: %d failures\n", failures);
    return failures != 0;
}
