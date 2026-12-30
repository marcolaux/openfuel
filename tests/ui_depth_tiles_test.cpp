// Where the enlarging quad writes the world's depth back for the HUD (ui_depth_tiles.h): every pixel of a shape lies in a
// tile that has it, no tile twice, and many or large shapes ask for the whole screen.
#include <cmath>
#include <cstdio>

#include "fuelgx/ui_depth_tiles.h"

using fuelgx::UiDepthTiles;

namespace
{
int gFails = 0, gChecks = 0;
void Check(bool ok, const char* what)
{
    ++gChecks;
    if (!ok)
    {
        ++gFails;
        printf("FAIL %s\n", what);
    }
}

int Covers(const UiDepthTiles& t, int px, int py) // how many of the rectangles hold this pixel
{
    int n = 0;
    for (uint32_t i = 0u; i < t.count; ++i)
        n += px / 32 >= t.rects[i].x0 && px / 32 <= t.rects[i].x1 && py / 32 >= t.rects[i].y0 && py / 32 <= t.rects[i].y1;
    return n;
}
} // namespace

int main()
{
    {
        const UiDepthTiles t;
        Check(!t.asked && !t.whole && t.count == 0u, "nothing asked");
    }
    {
        UiDepthTiles t;
        t.Ask(100.0f, 70.0f, 119.0f, 300.0f);
        Check(t.asked && !t.whole && t.count == 1u, "one beam");
        Check(t.rects[0].x0 == 3 && t.rects[0].x1 == 3 && t.rects[0].y0 == 2 && t.rects[0].y1 == 9, "tiles of one beam");
    }
    {
        UiDepthTiles t; // ends one pixel before a tile's edge: the margin takes the next one
        t.Ask(65.0f, 70.0f, 95.0f, 95.0f);
        Check(t.rects[0].x0 == 1 && t.rects[0].x1 == 3 && t.rects[0].y1 == 3, "margin at the edge of a tile");
    }
    {
        UiDepthTiles t; // over the edges of the screen
        t.Ask(-9.0f, 50.0f, 9.0f, 4000.0f);
        t.Ask(951.0f, 50.0f, 969.0f, 540.0f);
        Check(!t.whole && t.count == 2u && t.rects[0].x0 == 0 && t.rects[0].x1 == 0 && t.rects[0].y1 == 16, "left edge");
        Check(t.rects[1].x0 == 29 && t.rects[1].x1 == 29 && t.rects[1].y1 == 16, "right edge");
    }
    {
        UiDepthTiles t; // wholly outside: asked, but no tile
        t.Ask(-60.0f, 50.0f, -40.0f, 300.0f);
        t.Ask(990.0f, 50.0f, 1010.0f, 300.0f);
        Check(t.asked && !t.whole && t.count == 0u, "outside the screen");
    }
    {
        UiDepthTiles t; // the third joins the first two
        t.Ask(100.0f, 70.0f, 110.0f, 200.0f);
        t.Ask(200.0f, 70.0f, 210.0f, 300.0f);
        Check(t.count == 2u, "two apart");
        t.Ask(105.0f, 100.0f, 205.0f, 110.0f);
        Check(t.count == 1u && t.rects[0].x0 == 3 && t.rects[0].x1 == 6 && t.rects[0].y0 == 2 && t.rects[0].y1 == 9, "joined");
    }
    {
        UiDepthTiles t;
        t.Ask(0.0f, 0.0f, 500.0f, 500.0f);
        Check(t.whole, "large");
        t.Ask(100.0f, 70.0f, 119.0f, 300.0f);
        Check(t.whole, "stays whole");
    }
    {
        UiDepthTiles t;
        for (int i = 0; i < 13; ++i)
            t.Ask(static_cast<float>(i * 64 + 10), 40.0f, static_cast<float>(i * 64 + 20), 50.0f);
        Check(t.whole, "many");
    }
    {
        UiDepthTiles t;
        t.Ask(NAN, 0.0f, 10.0f, 10.0f);
        Check(t.whole, "not a number");
    }
    // Beams at many places: every pixel covered, and by one rectangle only.
    uint32_t seed = 7u;
    const auto next = [&seed] { return static_cast<float>((seed = seed * 1664525u + 1013904223u) >> 16) / 65536.0f; };
    bool covered = true, once = true;
    int partly = 0;
    for (int round = 0; round < 2000; ++round)
    {
        UiDepthTiles t;
        const int beams = 1 + static_cast<int>(next() * 11.0f);
        float x[11], y[11];
        for (int i = 0; i < beams; ++i)
        {
            x[i] = next() * 960.0f;
            y[i] = 75.0f + next() * 500.0f;
            t.Ask(x[i] - 9.6f, 75.0f, x[i] + 9.6f, y[i]);
        }
        if (t.whole)
            continue;
        ++partly;
        for (int i = 0; i < beams; ++i)
            for (int py = 75; py <= static_cast<int>(y[i]) && py < 544; ++py)
                for (int px = static_cast<int>(x[i] - 9.6f); px <= static_cast<int>(x[i] + 9.6f); ++px)
                    covered = covered && (px < 0 || px >= 960 || Covers(t, px, py) > 0);
        for (int py = 0; py < 544; py += 32)
            for (int px = 0; px < 960; px += 32)
                once = once && Covers(t, px, py) < 2;
    }
    Check(partly > 200, "enough rounds with parts");
    Check(covered, "every pixel of a beam has its depth");
    Check(once, "no tile twice");
    printf("ui_depth_tiles_test: %d checks, %d failed\n", gChecks, gFails);
    return gFails ? 1 : 0;
}
