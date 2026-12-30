// The world behind a menu: when it is drawn, taken and shown (include/fuelgx/menu_still.h).
#include "fuelgx/menu_still.h"

#include <cstdio>

using fuelgx::MenuStillGate;
using fuelgx::MenuStillKey;
using fuelgx::WorldStill;

static int g_failed = 0;
#define CHECK(c) \
    do { if (!(c)) { std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); ++g_failed; } } while (false)

// Pictures until one is not Off; `held` as the renderer would answer.
static uint32_t UntilTaken(MenuStillGate& gate, uint64_t key, bool whole)
{
    for (uint32_t i = 0; i < 1000u; ++i)
        if (gate.Step(true, key, whole, false) == WorldStill::Take)
            return i;
    return 1000u;
}

int main()
{
    MenuStillGate gate;
    CHECK(gate.Step(false, 1u, true, false) == WorldStill::Off);
    CHECK(UntilTaken(gate, 1u, true) == MenuStillGate::kSettle);
    for (int i = 0; i < 100; ++i)
        CHECK(gate.Step(true, 1u, false, true) == WorldStill::Show);
    // Another view of the world: drawn again until it rests.
    CHECK(gate.Step(true, 2u, true, true) == WorldStill::Off);
    CHECK(UntilTaken(gate, 2u, true) == MenuStillGate::kSettle - 1u);
    CHECK(gate.Step(true, 2u, true, true) == WorldStill::Show);
    // The menu is left and opened again: nothing old is shown.
    CHECK(gate.Step(false, 2u, true, true) == WorldStill::Off);
    CHECK(gate.Step(true, 2u, true, true) == WorldStill::Off);
    // The renderer could not keep it: taken again, never shown.
    MenuStillGate lost;
    CHECK(UntilTaken(lost, 3u, true) == MenuStillGate::kSettle);
    CHECK(lost.Step(true, 3u, true, false) == WorldStill::Take);
    // A world that does not get whole is taken in the end.
    MenuStillGate loading;
    CHECK(UntilTaken(loading, 4u, false) == MenuStillGate::kPatience);

    MenuStillKey a, b, c;
    a.Step(13.5f);
    b.Step(13.501f);
    c.Step(14.0f);
    CHECK(a.value() == b.value());
    CHECK(a.value() != c.value());

    std::printf("menu_still_test: %d failures\n", g_failed);
    return g_failed ? 1 : 0;
}
