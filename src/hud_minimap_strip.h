// Geometry of the minimap's lines (roads, gate lines, GPS route), portable: tests/hud_minimap_test.cpp.
//
// The vertices of all segments are collected as one triangle strip in ordinary (cached) memory and handed on in large
// blocks. The batch memory of the renderer is uncached: one submit call per segment, writing it vertex by vertex and
// reading it back for the strip join, is what the map's roads did before (2.54 ms of CPU a picture on the console).
#pragma once

#include <cmath>
#include <cstdint>
#include <cstring>

#include "fuelgx/ingame_hud_menu.h" // HudRadarMaskAlpha, kHudVirtualWidth

namespace fuelgx
{

// Writes finished strips as one, joined as the 2D batch joins them (BatchJoin in gxm_buffers.cpp). `to` is written once from front to
// back and never read, for uncached memory. Returns the number of vertices, 0 when they do not fit.
inline uint32_t PlaceStrips(const Vertex2D* from, const uint32_t* strips, uint32_t stripCount, Vertex2D* to, uint32_t capacity)
{
    uint32_t total = 0u;
    for (uint32_t i = 0u; i < stripCount; ++i)
        total += strips[i] + (i > 0u ? 2u : 0u);
    if (total > capacity)
        return 0u;
    for (uint32_t i = 0u; i < stripCount; ++i)
    {
        if (i > 0u)
        {
            const Vertex2D join[2] = {{from[-1].x, from[-1].y, from[-1].z, 0u, -1.0f, -1.0f}, {from[0].x, from[0].y, from[0].z, 0u, -1.0f, -1.0f}};
            std::memcpy(static_cast<void*>(to), join, sizeof(join));
            to += 2;
        }
        std::memcpy(static_cast<void*>(to), from, strips[i] * sizeof(Vertex2D));
        to += strips[i];
        from += strips[i];
    }
    return total;
}

constexpr float kHudMapScale = 960.0f / kHudVirtualWidth; // screen px per virtual px

struct HudLineStrip
{
    // 512 vertices are 12 KiB: the block stays in the first level cache.
    static constexpr uint32_t kCapacity = 512u;
    // Takes `count` finished strip vertices; may change them. The strip starts again at its first vertex afterwards.
    using Submit = void (*)(void* context, Vertex2D* vertices, uint32_t count);

    Vertex2D vertices[kCapacity];
    uint32_t count = 0u;
    float z = 0.0f;
    Submit submit = nullptr;
    void* context = nullptr;

    void Flush()
    {
        if (count > 0u)
            submit(context, vertices, count);
        count = 0u;
    }

    // One piece of a line: up to three quads side by side (the soft edge, the core, the soft edge) between the ends p and
    // q, at the offsets `edge` along the normal n. A band with colour 0 is left out. Neighbouring bands share an edge, so
    // the strip passes from one to the next through triangles without area: 4 vertices a band.
    void Piece(float px, float py, float qx, float qy, float nx, float ny, const float (&edge)[4],
               const uint32_t (&color)[3])
    {
        constexpr uint32_t kMostVertices = 2u + 3u * 4u;
        if (count + kMostVertices > kCapacity)
            Flush();
        Vertex2D* out = vertices + count;
        bool join = count > 0u;
        for (int band = 0; band < 3; ++band)
        {
            const uint32_t c = color[band];
            if (c == 0u)
                continue;
            const float o0 = edge[band], o1 = edge[band + 1];
            const float x0 = px + nx * o0, y0 = py + ny * o0;
            if (join)
            {
                // Two vertices without colour: the step from the piece before to this one has no area.
                out[0] = {out[-1].x, out[-1].y, z, 0u, -1.0f, -1.0f};
                out[1] = {x0, y0, z, 0u, -1.0f, -1.0f};
                out += 2;
                join = false;
            }
            out[0] = {x0, y0, z, c, 0.0f, 0.0f};
            out[1] = {qx + nx * o0, qy + ny * o0, z, c, 1.0f, 0.0f};
            out[2] = {px + nx * o1, py + ny * o1, z, c, 0.0f, 1.0f};
            out[3] = {qx + nx * o1, qy + ny * o1, z, c, 1.0f, 1.0f};
            out += 4;
        }
        count = static_cast<uint32_t>(out - vertices);
    }

    // Road ribbon of visible width `widthVirtual` (the retail quads are twice as wide, with soft edges), from screen point
    // a to b, inside the round mask at `centre`, cut into short pieces that follow the mask's fade.
    void Segment(const Vec2f& centre, const Vec2f& a, const Vec2f& b, float widthVirtual, uint32_t rgbPacked,
                 float alpha = 1.0f)
    {
        constexpr float kS = kHudMapScale;
        const float maxR = 83.0f * kS;
        const float ax = a.x - centre.x, ay = a.y - centre.y;
        const float bx = b.x - centre.x, by = b.y - centre.y;
        if ((ax < -maxR && bx < -maxR) || (ax > maxR && bx > maxR) ||
            (ay < -maxR && by < -maxR) || (ay > maxR && by > maxR))
            return;
        const float dx = b.x - a.x, dy = b.y - a.y;
        const float len2 = dx * dx + dy * dy;
        if (len2 < 1e-4f)
            return;
        const float maxRSq = maxR * maxR;
        const float aSq = ax * ax + ay * ay;
        const float bSq = bx * bx + by * by;
        float t0 = 0.0f, t1 = 1.0f;
        if (aSq > maxRSq || bSq > maxRSq)
        {
            // Part of the segment inside the mask circle.
            const float hb = ax * dx + ay * dy;
            const float disc = hb * hb - len2 * (aSq - maxRSq);
            if (disc <= 0.0f)
                return;
            const float invLen2 = 1.0f / len2;
            const float sqrtDisc = std::sqrt(disc);
            t0 = (-hb - sqrtDisc) * invLen2;
            t1 = (-hb + sqrtDisc) * invLen2;
            if (t0 < 0.0f)
                t0 = 0.0f;
            if (t1 > 1.0f)
                t1 = 1.0f;
            if (t1 <= t0)
                return;
        }
        const float len = std::sqrt(len2);
        const float invLen = 1.0f / len;
        const float hw = 0.5f * widthVirtual * kS;
        const float ux = dx * invLen, uy = dy * invLen;
        const float nx = -uy * hw, ny = ux * hw;
        // Radius (virtual px) up to which the mask is fully opaque; inside it the fade is constant 1, so one piece
        // suffices.
        const float solidMax = 51.0f * kS - hw;
        const float solidMaxSq = solidMax > 0.0f ? solidMax * solidMax : -1.0f;
        const float maskFullSq = (51.0f * kS) * (51.0f * kS);
        const bool allSolid =
            (t0 == 0.0f && t1 == 1.0f)
                ? (aSq <= maskFullSq && bSq <= maskFullSq)
                : (((ax + dx * t0) * (ax + dx * t0) + (ay + dy * t0) * (ay + dy * t0) <= maskFullSq) &&
                   ((ax + dx * t1) * (ax + dx * t1) + (ay + dy * t1) * (ay + dy * t1) <= maskFullSq));
        const int pieces = allSolid ? 1 : (1 + static_cast<int>((t1 - t0) * len / (6.0f * kS)));
        const bool join = alpha >= 0.99f;
        const float feather = 0.2f;
        const float invS = 1.0f / kS;
        const float du = (t1 - t0) / static_cast<float>(pieces);
        const float edge[4] = {-(1.0f + feather), -1.0f, 1.0f, 1.0f + feather};

        // The colours of the three bands for one fade: 0 = not drawn.
        auto bandColors = [rgbPacked](float fade, uint32_t (&out)[3]) {
            auto pack = [rgbPacked](float bandAlpha) -> uint32_t {
                if (bandAlpha > 0.999f)
                    bandAlpha = 0.999f;
                if (bandAlpha <= 0.004f)
                    return 0u;
                return rgbPacked | (static_cast<uint32_t>(bandAlpha * 255.0f + 0.5f) << 24);
            };
            out[0] = out[2] = pack(fade * 0.5f);
            out[1] = pack(fade);
        };
        uint32_t full[3];
        bandColors(alpha, full);

        for (int i = 0; i < pieces; ++i)
        {
            const float u0 = t0 + du * static_cast<float>(i);
            const float u1 = (i + 1 == pieces) ? t1 : (t0 + du * static_cast<float>(i + 1));
            float fade = alpha;
            if (!allSolid)
            {
                const float mx = ax + dx * 0.5f * (u0 + u1), my = ay + dy * 0.5f * (u0 + u1);
                const float mSq = mx * mx + my * my;
                if (mSq > maskFullSq)
                    fade = alpha * HudRadarMaskAlpha(std::sqrt(mSq) * invS);
            }
            if (fade <= 0.004f)
                continue;
            float extA = 0.0f, extB = 0.0f;
            if (join && solidMaxSq >= 0.0f)
            {
                const float ex0 = ax + dx * u0, ey0 = ay + dy * u0;
                if (ex0 * ex0 + ey0 * ey0 <= solidMaxSq)
                    extA = hw * 0.8f;
                const float ex1 = ax + dx * u1, ey1 = ay + dy * u1;
                if (ex1 * ex1 + ey1 * ey1 <= solidMaxSq)
                    extB = hw * 0.8f;
            }
            uint32_t faded[3];
            const uint32_t (*color)[3] = &full;
            if (fade != alpha)
            {
                bandColors(fade, faded);
                color = &faded;
            }
            Piece(a.x + dx * u0 - ux * extA, a.y + dy * u0 - uy * extA, a.x + dx * u1 + ux * extB,
                  a.y + dy * u1 + uy * extB, nx, ny, edge, *color);
        }
    }
};

} // namespace fuelgx
