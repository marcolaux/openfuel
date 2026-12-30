// The turn between the thread that loads and the one that shows pictures (load_turn.h), and saving during the start.
#include "fuelgx/card_priority.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/load_turn.h"

#include <atomic>
#include <chrono>
#include <cstdio>
#include <string>
#include <thread>

using namespace fuelgx;

static int g_failed = 0;
#define CHECK(c) do { if (!(c)) { std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); ++g_failed; } } while (0)

static void SleepUs(int us) { std::this_thread::sleep_for(std::chrono::microseconds(us)); }

int main(int, char** argv)
{
    // Not active: no turn, no priority of its own, nothing counted.
    {
        load_turn::Hold a("a");
        load_turn::Hold b("b");
    }
    CHECK(!load_turn::Active() && load_turn::LoadPriority(170) == 170);

    // Reading the card: the workers (166 to 170) go up to the music (159), the game (160) and the audio (152) stay.
    CHECK(card_priority::ForRead(170, 159) == 159 && card_priority::ForRead(166, 159) == 159);
    CHECK(card_priority::ForRead(160, 159) == 160 && card_priority::ForRead(159, 159) == 159 && card_priority::ForRead(152, 159) == 152);
    CHECK(card_priority::ForRead(170, 0) == 170);

    // Two threads that change the same pair of numbers, nested as the renderer's functions are.
    int left = 0, right = 0;
    std::atomic<bool> stop{false}, torn{false};
    std::atomic<uint32_t> pictures{0u};
    load_turn::Begin(160);
    CHECK(load_turn::Active() && load_turn::LoadPriority(170) == 160);
    std::thread screen([&] {
        CHECK(load_turn::LoadPriority(161) == 161); // only the loader's threads count from the game
        while (!stop)
        {
            {
                load_turn::Hold picture("picture");
                ++left;
                {
                    load_turn::Hold inner("inner");
                    torn = torn || left != right + 1;
                }
                SleepUs(100);
                ++right;
                torn = torn || left != right;
            }
            ++pictures;
            SleepUs(50);
        }
    });
    for (int i = 0; i < 2000; ++i)
    {
        load_turn::Hold part("part");
        ++left;
        ++right;
        torn = torn || left != right;
    }
    // Drawing without the turn is counted, with it not, and never outside the start.
    CHECK(load_turn::GetStats().missing == 0u && !load_turn::Require("draw") && load_turn::GetStats().missing == 1u);
    {
        load_turn::Hold part("part");
        CHECK(load_turn::Require("draw") && load_turn::GetStats().missing == 1u);
    }
    // The loader wants the turn again at once: the picture still gets its own in between.
    const uint32_t before = pictures;
    for (int i = 0; i < 100; ++i)
    {
        load_turn::Hold part("long part");
        SleepUs(500);
    }
    const uint32_t between = pictures - before;
    stop = true;
    screen.join();
    load_turn::End();
    CHECK(!torn && left == right);
    CHECK(between >= 50u);
    const load_turn::Stats st = load_turn::GetStats();
    CHECK(st.loaderHolds == 2101u && st.pictures == pictures);
    CHECK(st.loaderLongestMicros >= 500u && st.pictureLongestMicros >= 100u);
    CHECK(std::string(st.loaderLongestWhat) == "long part");
    {
        load_turn::Hold after("after");
    }
    CHECK(load_turn::GetStats().loaderHolds == 2101u);

    // A second thread that loads: it has the loader's priority, its turns count as the loader's, and nobody is in between.
    {
        std::atomic<bool> tornBeside{false};
        int first = 0, second = 0;
        const auto part = [&] {
            load_turn::Hold turn("part");
            ++first;
            SleepUs(20);
            ++second;
            tornBeside = tornBeside || first != second;
        };
        load_turn::Begin(160);
        std::thread beside([&] {
            CHECK(!load_turn::IsBeside() && load_turn::LoadPriority(170) == 170);
            {
                const load_turn::Beside loads;
                CHECK(load_turn::IsBeside() && load_turn::LoadPriority(170) == 160);
                for (int i = 0; i < 300; ++i)
                    part();
            }
            CHECK(!load_turn::IsBeside());
        });
        std::thread shows([&] {
            for (int i = 0; i < 100; ++i)
                part();
        });
        for (int i = 0; i < 300; ++i)
            part();
        CHECK(!load_turn::IsBeside() && load_turn::LoadPriority(170) == 160);
        beside.join();
        shows.join();
        load_turn::End();
        CHECK(!tornBeside && first == 700 && second == 700);
        CHECK(load_turn::GetStats().loaderHolds == 600u && load_turn::GetStats().pictures == 100u);
    }

    // A state that is only half loaded never reaches the player's file: not on Quit, not from the menu, not by accident.
    const std::string path = std::string(argv[0]) + ".sav";
    PlayerProfileSave owner;
    owner.totalFuel = 4321u;
    CHECK(SavePlayerProfileToFile(path.c_str(), owner));
    HoldProfileSaves(true);
    CHECK(!ProfileSaveWaits());
    const PlayerProfileSave half; // as before the profile was read
    CHECK(!SavePlayerProfileToFile(path.c_str(), half));
    CHECK(ProfileSaveWaits());
    PlayerProfileSave onCard;
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &onCard) && onCard.totalFuel == 4321u);
    // Loaded now. The save that was asked for is written with what is known now, once.
    owner.totalFuel = 5000u;
    HoldProfileSaves(false);
    CHECK(ProfileSaveWaits());
    CHECK(SavePlayerProfileToFile(path.c_str(), owner) && !ProfileSaveWaits());
    CHECK(LoadPlayerProfileFromFile(path.c_str(), &onCard) && onCard.totalFuel == 5000u);
    std::remove(path.c_str());

    std::printf(g_failed ? "load_turn_test: %d FAILED\n" : "load_turn_test: ok\n", g_failed);
    return g_failed ? 1 : 0;
}
