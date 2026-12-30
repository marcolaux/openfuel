// The check of tiles written while the picture before is still on its way (src/arena_watch.h).
#include "../src/arena_watch.h"

#include <cstdio>

static int g_checks = 0, g_failed = 0;
#define CHECK(x) (++g_checks, (x) ? (void)0 : (void)(++g_failed, printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #x)))

int main()
{
    fuelgx::ArenaWatch<4> watch;
    const int a = 0, b = 0;
    const uint16_t near[3] = {0, 1, 2}, gap[3] = {0, 50, 51};
    CHECK(watch.Readers(10u, &a, 0u, 1000u) == 0u && watch.looked == 0u); // nothing drawn yet
    watch.Note(10u, &a, near, 3u, 100u);
    watch.Note(10u, &a, gap, 3u, 200u);
    CHECK(watch.Readers(11u, &a, 100u, 3u) == 1u);
    CHECK(watch.Readers(11u, &a, 102u, 1u) == 1u);
    CHECK(watch.Readers(11u, &a, 103u, 97u) == 0u); // up to the next draw
    CHECK(watch.Readers(11u, &a, 97u, 3u) == 0u);   // ends just before
    CHECK(watch.Readers(11u, &a, 201u, 49u) == 0u); // the hole inside a draw
    CHECK(watch.Readers(11u, &a, 201u, 50u) == 1u);
    CHECK(watch.Readers(11u, &b, 100u, 3u) == 0u); // another buffer
    CHECK(watch.Readers(14u, &a, 100u, 3u) == 1u && watch.Readers(15u, &a, 100u, 3u) == 0u); // four pictures
    watch.Note(11u, &a, near, 3u, 100u);
    CHECK(watch.Readers(12u, &a, 100u, 3u) == 2u);
    watch.Note(14u, &a, near, 3u, 500u); // takes the place of picture 10
    CHECK(watch.Readers(15u, &a, 200u, 1u) == 0u && watch.Readers(15u, &a, 500u, 1u) == 1u);
    watch.Idle();
    CHECK(watch.Readers(15u, &a, 0u, 1000u) == 0u);
    CHECK(watch.writes == 14u && watch.hits == 6u && watch.looked > 0u);
    printf("%d checks, %d failures\n", g_checks, g_failed);
    return g_failed != 0;
}
