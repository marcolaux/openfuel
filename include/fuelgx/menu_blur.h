// The radial blur behind a menu, for the pass that tints the picture there (`menublur`, docs/MENUS.md). The original reads the
// picture eight times on the way towards the middle (0x00878280, weights 0x00657690); here one read stands between each two.
#pragma once

namespace fuelgx::menublur
{
// Tiles of 32 pixels, the last ones included. Within kSharp the way is at most 4 pixels long, 2 on average: drawn with a single read.
struct Tiles
{
    int x0, y0, x1, y1;
};
constexpr Tiles kSharp = {6, 0, 23, 10};
constexpr Tiles kBlurred[3] = {{0, 0, 5, 16}, {24, 0, 29, 16}, {6, 11, 23, 16}};

// taps[i]: weight of the read i steps along the way. at: places of the four reads in steps, weight: theirs.
inline void PairTaps(const float taps[8], float at[4], float weight[4])
{
    for (int i = 0; i < 4; ++i)
    {
        weight[i] = taps[2 * i] + taps[2 * i + 1];
        at[i] = 2.0f * static_cast<float>(i) + (weight[i] > 0.0f ? taps[2 * i + 1] / weight[i] : 0.0f);
    }
}
} // namespace fuelgx::menublur
