// include/fuelgx/picture_time.h and the two rules that go by it, landhide 3 (WallNeed) and the glow's net (glow::Relief), fed with
// pictures measured on the console: with the whole time between two pictures as the processor's, landhide 3 never came on there.
#include "fuelgx/great_walls.h"
#include "fuelgx/horizon_glow.h"
#include "fuelgx/picture_time.h"
#include "picture_time_rows.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

static int g_failed = 0;
static void Check(bool ok, const char* what)
{
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL %s\n", what);
    }
}

struct Outcome
{
    bool walls = false, glowLeft = false;
    float worst = 0.0f; // difference from the csv, ms
};
// `counted`: the game thread's wait is taken off. `chip`: ms for every picture, 0: as measured.
static Outcome Drive(bool counted, float chip)
{
    Outcome out;
    PictureTime time;
    WallNeed need;
    glow::Relief relief;
    uint64_t now = 5000000u;
    time.End(now, 0u);
    for (int round = 0; round < 2; ++round)
        for (const PictureRow& row : kPictureRows)
        {
            now += row.wall;
            time.End(now, counted ? row.waited : 0u);
            const float gpu = chip > 0.0f ? chip : static_cast<float>(row.chip) * 0.001f;
            if (counted)
                out.worst = std::max(out.worst, std::fabs(time.cpuMs() - static_cast<float>(row.processor) * 0.001f));
            out.walls = need.Picture(true, gpu, time.cpuMs()) || out.walls;
            relief.Step(static_cast<float>(row.wall) * 0.001f, std::max(gpu, time.cpuMs()), true, row.wall > 45000u ? 1 : 0);
            out.glowLeft = out.glowLeft || relief.out;
        }
    return out;
}

int main()
{
    PictureTime time;
    Check(time.cpuMs() == 0.0f, "nothing known at first");
    time.End(1000u, 0u);
    Check(time.cpuMs() == 0.0f, "one picture tells nothing");
    time.End(34000u, 10000u);
    Check(std::fabs(time.cpuMs() - 23.0f) < 0.001f, "microseconds in, milliseconds out, without the wait");
    time.End(35000u, 2000u);
    Check(time.cpuMs() == 0.0f, "never below nothing");

    const Outcome right = Drive(true, 0.0f), whole = Drive(false, 0.0f);
    Check(right.worst < 0.01f, "the same time as in the csv");
    Check(right.walls, "landhide 3 comes on in race 20");
    Check(!whole.walls, "and would not with the wait counted as work");
    Check(right.glowLeft, "the glow leaves where the chip is late, as before");
    // Late pictures while neither the chip nor the processor is busy are hitches: no reason for the glow to leave.
    Check(!Drive(true, 28.0f).glowLeft && Drive(false, 28.0f).glowLeft, "waiting is no load for the glow's net");
    std::printf("picture_time_test: %d failures\n", g_failed);
    return g_failed != 0;
}
