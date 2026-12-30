// The order of the switches of one drive (fuelgx/flip.h).
#include "fuelgx/flip.h"

#include <initializer_list>

using namespace fuelgx;

static int failures = 0;
#define CHECK(x) ((x) ? (void)0 : (void)(++failures, printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x)))

int main()
{
    for (uint32_t count = 1u; count <= flip::kMost; ++count)
    {
        const uint32_t period = flip::Period(count);
        CHECK(period > count && period <= 16u);
        for (uint32_t i = 0u; i < count; ++i)
            for (uint32_t j = 0u; j <= i; ++j)
            {
                uint32_t on = 0u, both = 0u;
                for (uint32_t t = 0u; t < period; ++t)
                {
                    const uint32_t bits = flip::Bits(count, t, 0u);
                    CHECK(bits == flip::Bits(count, t + 3u * period, 0u));
                    CHECK((bits ^ flip::Bits(count, t, 1u)) == (1u << count) - 1u);
                    on += bits >> i & 1u;
                    both += (bits >> i & bits >> j) & 1u;
                }
                CHECK(on == period / 2u && both == (i == j ? period / 2u : period / 4u));
            }
    }

    flip::Plan p;
    char why[160] = {}, column[400];
    CHECK(flip::Parse("90 carhaze 0 4 groundext+groundgloss 0 1 landhide 2 1 nothing 0 1", &p, why, sizeof(why)));
    CHECK(p.every == 90u && p.count == 4u && p.switches[0].value[1] == 4);
    flip::ColumnName(p, column, sizeof(column));
    CHECK(strcmp(column, "flip:carhaze=0/4;groundext+groundgloss=0/1;landhide=2/1;nothing=0/1") == 0);
    uint32_t names = 0u;
    flip::ForNames(p.switches[1].name, [&](const char* n) { names += strcmp(n, "groundext") == 0 ? 1u : strcmp(n, "groundgloss") == 0 ? 10u : 100u; });
    CHECK(names == 11u);
    CHECK(flip::Parse("90 wallradius 30 8 hglowleast 0 10 hglowrows 0 1", &p, why, sizeof(why)));
    for (const char* bad : {"", "5 carhaze 0 4", "90", "90 carhaze 0", "90 triorder 0 1", "90 landhide 0 1", "90 groundedges 0 1", "90 carhaze 4 4", "90 carhaze 0 4 carhaze 0 1",
                            "90 groundext+groundstrips 0 1", "90 groundext 0 1 groundext+groundgloss 0 1"})
    {
        why[0] = 0;
        CHECK(!flip::Parse(bad, &p, why, sizeof(why)) && p.every == 0u && p.count == 0u && why[0]);
    }
    printf("flip_test: %d failures\n", failures);
    return failures ? 1 : 0;
}
