// The parts of the screen where the HUD tests against the depth of the world (the light beams of gates and markers). With a
// smaller world (auto_res.h) the quad that enlarges it writes that depth back; it does so only in these parts. Whole tiles of
// the graphics chip, because the region clip of a draw knows nothing smaller. No console code (tests/ui_depth_tiles_test.cpp).
#pragma once

#include <stdint.h>

namespace fuelgx
{

struct UiDepthTiles
{
    static constexpr int kTile = 32, kColumns = 960 / kTile, kRows = 544 / kTile;
    static constexpr uint32_t kMost = 12u;
    // More than a third of the screen: one quad over everything costs about as much as the two draws.
    static constexpr int kMostTiles = kColumns * kRows / 3;
    static constexpr float kMargin = 2.0f; // pixels round a shape: its edges are rounded when it is drawn

    struct Rect // tiles, the last ones included
    {
        int x0, y0, x1, y1;
        int tiles() const { return (x1 - x0 + 1) * (y1 - y0 + 1); }
    };

    bool asked = false; // the HUD of this picture needs the depth
    bool whole = false; // everywhere
    uint32_t count = 0u; // else in these, which do not overlap
    Rect rects[kMost] = {};

    void AskWhole() { asked = whole = true; }

    // A shape between these two corners, in pixels of the screen.
    void Ask(float left, float top, float right, float bottom)
    {
        asked = true;
        if (whole)
            return;
        if (!(left <= right) || !(top <= bottom)) // also not a number
            return AskWhole();
        left -= kMargin, top -= kMargin, right += kMargin, bottom += kMargin;
        if (right < 0.0f || bottom < 0.0f || left >= static_cast<float>(kColumns * kTile) || top >= static_cast<float>(kRows * kTile))
            return;
        Rect r = {Cell(left, kColumns), Cell(top, kRows), Cell(right, kColumns), Cell(bottom, kRows)};
        for (uint32_t i = 0u; i < count;)
        {
            const Rect& o = rects[i];
            if (o.x0 > r.x1 || r.x0 > o.x1 || o.y0 > r.y1 || r.y0 > o.y1)
            {
                ++i;
                continue;
            }
            // One box round both, which may now meet one that was passed over.
            r = {o.x0 < r.x0 ? o.x0 : r.x0, o.y0 < r.y0 ? o.y0 : r.y0, o.x1 > r.x1 ? o.x1 : r.x1, o.y1 > r.y1 ? o.y1 : r.y1};
            rects[i] = rects[--count];
            i = 0u;
        }
        if (count == kMost)
            return AskWhole();
        rects[count++] = r;
        if (tiles() > kMostTiles)
            AskWhole();
    }

    int tiles() const
    {
        int n = 0;
        for (uint32_t i = 0u; i < count; ++i)
            n += rects[i].tiles();
        return n;
    }

private:
    static int Cell(float v, int cells)
    {
        if (v <= 0.0f)
            return 0;
        return v >= static_cast<float>(cells * kTile) ? cells - 1 : static_cast<int>(v) / kTile;
    }
};

} // namespace fuelgx
