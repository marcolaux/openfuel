// The second loader of the start reads only while the first one does not (card_first.h).
#include "fuelgx/card_first.h"

#include <cstdio>
#include <cstdlib>
#include <memory>

using namespace fuelgx;
#define CHECK(x) do { if (!(x)) { printf("FAIL line %d: %s\n", __LINE__, #x); exit(1); } } while (0)

int main()
{
    CHECK(card_first::Piece(1u << 22) == 1u << 22);
    { card_first::Read r; CHECK(card_first::g_reading.load() == 0); } // closed: nothing is counted

    std::atomic<int> step{0};
    std::atomic<bool> through{false}, small{false};
    auto window = std::make_unique<card_first::Window>(true);
    CHECK(card_first::Piece(1u << 22) == 1u << 22); // the first loader reads as ever
    auto read = std::make_unique<card_first::Read>();
    CHECK(card_first::g_reading.load() == 1);
    std::thread beside([&] {
        const load_turn::Beside loads;
        small = card_first::Piece(1u << 22) == card_first::kPiece && card_first::Piece(100u) == 100u;
        step = 1;
        { card_first::Read r; through = true; }
        while (step.load() != 2) std::this_thread::yield();
        through = false;
        step = 3;
        { card_first::Read r; through = true; }
    });
    while (step.load() != 1) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(small.load() && !through.load()); // waits as long as the first one reads
    read.reset();
    for (int i = 0; i < 2000 && !through.load(); ++i) std::this_thread::sleep_for(std::chrono::milliseconds(1));
    CHECK(through.load() && card_first::g_waits.load() == 1u && card_first::g_reading.load() == 0);

    read = std::make_unique<card_first::Read>();
    step = 2;
    while (step.load() != 3) std::this_thread::yield();
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    CHECK(!through.load());
    window.reset(); // the garage is there, although a read still runs: nobody hangs
    beside.join();
    CHECK(through.load());
    read.reset();
    CHECK(card_first::g_reading.load() == 0);
    printf("card_first_test: PASS\n");
}
