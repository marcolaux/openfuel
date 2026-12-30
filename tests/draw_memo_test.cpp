// draw_memo.h: an answer comes back only for the whole question, and only while its textures are the ones it was made with.
#include "fuelgx/draw_memo.h"

#include <cstdio>
#include <random>
#include <vector>

using namespace fuelgx::drawmemo;

static int g_failures = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failures; } } while (0)

static Answer Made(uint32_t n, const uint16_t* serials)
{
    static int programs[4];
    Answer a;
    a.pixelProgram = &programs[n % 4u];
    a.flags = n * 7u;
    a.pixel = static_cast<uint16_t>(n);
    a.textures = static_cast<uint8_t>(n % (kTextures + 1u));
    for (uint32_t i = 0u; i < a.textures; ++i)
    {
        a.texture[i].slot = static_cast<uint16_t>((n * 13u + i) % 64u);
        a.texture[i].serial = serials[a.texture[i].slot];
        a.texture[i].sampler = static_cast<uint8_t>(i);
        a.texture[i].lodBias = -1.0f;
    }
    return a;
}

static Question Asked(uint32_t n)
{
    Question q;
    q.w[n % kQuestionWords] = n + 1u;
    return q;
}

int main()
{
    uint16_t serials[64] = {};
    static Table<64> table;

    // Each word counts, also when the hash is the same (forced here).
    const Question first = Asked(5u);
    table.Store(first, 1u, Made(5u, serials));
    CHECK(table.Find(first, 1u, serials) && *table.Find(first, 1u, serials) == Made(5u, serials));
    for (uint32_t i = 0u; i < kQuestionWords; ++i)
    {
        Question other = first;
        other.w[i] ^= 0x80000000u;
        CHECK(!table.Find(other, 1u, serials));
        CHECK(other.Hash() != first.Hash());
    }

    // A texture made anew ends it, and nothing else brings it back but a new answer. Without the numbers it would go on.
    const uint16_t slot = Made(5u, serials).texture[4].slot;
    ++serials[slot];
    CHECK(!table.Find(first, 1u, serials));
    CHECK(table.Find(first, 1u, nullptr));
    table.Store(first, 1u, Made(5u, serials));
    CHECK(table.Find(first, 1u, serials));

    // Two of the same place stay, the third puts out the one not used for longest.
    table.Drop();
    CHECK(!table.Find(first, 1u, nullptr));
    table.Store(Asked(1u), 2u, Made(1u, serials));
    table.Store(Asked(2u), 2u + 64u, Made(2u, serials));
    CHECK(table.Find(Asked(1u), 2u, serials) && table.Find(Asked(2u), 2u + 64u, serials));
    CHECK(table.Find(Asked(1u), 2u, serials));
    table.Store(Asked(3u), 2u + 128u, Made(3u, serials));
    CHECK(table.Find(Asked(1u), 2u, serials) && !table.Find(Asked(2u), 2u + 64u, serials) && table.Find(Asked(3u), 2u + 128u, serials));

    // Against what it must give, with textures that come and go: never a wrong answer.
    std::mt19937 rng(11u);
    std::vector<Answer> right(400u);
    std::vector<bool> known(400u, false);
    uint32_t hits = 0u;
    for (uint32_t step = 0u; step < 200000u; ++step)
    {
        if (rng() % 50u == 0u)
            ++serials[rng() % 64u];
        if (rng() % 5000u == 0u)
            table.Drop();
        const uint32_t n = rng() % 3u ? rng() % 40u : rng() % 400u;
        const Question q = Asked(n);
        const uint32_t hash = q.Hash();
        if (const Answer* a = table.Find(q, hash, serials))
        {
            CHECK(*a == Made(n, serials));
            ++hits;
        }
        else
            table.Store(q, hash, Made(n, serials));
    }
    CHECK(hits > 50000u);
    std::printf("draw memo: %d failures, %u hits\n", g_failures, hits);
    return g_failures ? 1 : 0;
}
