// Host test of fast_minmax.h: the same bits as the C library of the console for every pair, with zeros of both signs, infinities and
// what is not a number.
#include "fuelgx/fast_minmax.h"

#include <cstdio>
#include <vector>

using namespace fuelgx;

int main()
{
    std::vector<float> values;
    const auto add = [&](uint32_t bits) {
        float v;
        memcpy(&v, &bits, sizeof(v));
        values.push_back(v);
    };
    for (const uint32_t sign : {0u, 0x80000000u})
        for (const uint32_t bits : {0u, 1u, 0x007FFFFFu, 0x00800000u, 0x3F7FFFFFu, 0x3F800000u, 0x3F800001u, 0x7F7FFFFFu, 0x7F800000u,
                                    0x7FC00000u, 0x7FC01234u})
            add(sign | bits);
    uint32_t random = 12345u;
    for (int i = 0; i < 3000; ++i)
    {
        random = random * 1664525u + 1013904223u;
        add(random ^ (random >> 15));
    }
    unsigned checks = 0u, fails = 0u, notNumbers = 0u;
    for (const float x : values)
        for (const float y : values)
        {
            checks += 2u;
            notNumbers += x != x || y != y ? 1u : 0u;
            fails += SameBits(LesserOf(x, y), LibraryMin(x, y)) ? 0u : 1u;
            fails += SameBits(GreaterOf(x, y), LibraryMax(x, y)) ? 0u : 1u;
        }
    // The library's own order for the odd cases, written out: the second one of two that are equal or both not numbers.
    fails += SameBits(LesserOf(0.0f, -0.0f), -0.0f) && SameBits(GreaterOf(-0.0f, 0.0f), 0.0f) ? 0u : 1u;
    fails += SameBits(LesserOf(__builtin_nanf(""), 3.0f), 3.0f) && SameBits(GreaterOf(3.0f, __builtin_nanf("")), 3.0f) ? 0u : 1u;
    fails += notNumbers > 1000u ? 0u : 1u;
    printf("fast_minmax_test: %u checks, %u failures\n", checks + 3u, fails);
    return fails == 0u ? 0 : 1;
}
