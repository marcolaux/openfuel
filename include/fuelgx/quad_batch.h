#pragma once

#include <cstdint>

namespace fuelgx
{

class Renderer;

// One corner of a finished 2D quad; a quad is four of them in strip order (top left, top right, bottom left, bottom right).
struct QuadCorner
{
    float x = 0.0f, y = 0.0f;
    uint32_t color = 0u; // D3DCOLOR 0xAARRGGBB, already halved as the material shaders expect it
    float u = 0.0f, v = 0.0f;
};

namespace gxm
{
// `quads` quads with the current material as one strip: one copy instead of one call per quad.
void DrawQuadBatch2D(Renderer* renderer, const QuadCorner* corners, uint32_t quads, float z, bool blend);
} // namespace gxm

} // namespace fuelgx
