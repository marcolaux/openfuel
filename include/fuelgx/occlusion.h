// Objects that stand fully behind the walls of others. Knows no renderer (tests/occlusion_test.cpp).
//
// Large solid triangles of the meshes that are drawn are entered into a small picture of 1 / depth, one value for the centre of
// every cell of 6 x 6 pixels; the outermost cells lie around the picture. An object is hidden when the wall is nearer than its nearest point in every cell its box touches
// and in the ones around them. 1 / depth is linear on the screen, so between the centres a wall is as near as they say.
// What it cannot know: a gap between two walls that is narrower than a cell and lies between two centres.
#pragma once

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

#ifdef __ARM_NEON
#include <arm_neon.h>
#endif

#include "fuelgx/renderer.h"
#include "fuelgx/world_lod.h"

namespace fuelgx
{

struct OccluderTriangle
{
    Vec3f p[3];
    uint16_t group = 0; // which draw of the mesh it belongs to
    bool twoSided = false;
};

// The largest triangles of a mesh, at least `minArea` square units each and no more than `most`.
class OccluderPicker
{
public:
    OccluderPicker(float minArea, uint32_t most) : m_minArea(minArea), m_most(most) {}

    void Add(const Vec3f& a, const Vec3f& b, const Vec3f& c, uint16_t group)
    {
        const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
        const float nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
        const float area = 0.5f * std::sqrt(nx * nx + ny * ny + nz * nz);
        if (!(area >= m_minArea) || !(area < 1e9f))
            return;
        Entry e;
        e.area = area;
        e.t.p[0] = a;
        e.t.p[1] = b;
        e.t.p[2] = c;
        e.t.group = group;
        m_entries.push_back(e);
    }

    std::vector<OccluderTriangle> Take()
    {
        std::stable_sort(m_entries.begin(), m_entries.end(), [](const Entry& a, const Entry& b) { return a.area > b.area; });
        std::vector<OccluderTriangle> out(std::min<size_t>(m_entries.size(), m_most));
        for (size_t i = 0; i < out.size(); ++i)
            out[i] = m_entries[i].t;
        m_entries.clear();
        return out;
    }

private:
    struct Entry
    {
        float area;
        OccluderTriangle t;
    };
    float m_minArea;
    uint32_t m_most;
    std::vector<Entry> m_entries;
};

class OcclusionPicture
{
public:
    static constexpr int kWidth = 160, kHeight = 90;
    static constexpr float kNear = 0.3f;

    // `cameraWorld`: rows right, up, forward, eye; `projection`: m[0], m[5] = 1 / tan. Walls nearer than `nearest` hide nothing.
    void Begin(const Mat4& cameraWorld, const Mat4& projection, float nearest = kNear)
    {
        m_nearest = std::max(nearest, kNear);
        m_camera = cameraWorld;
        m_scaleX = 0.5f * (kWidth - 2) * projection.m[0];
        m_scaleY = 0.5f * (kHeight - 2) * projection.m[5];
        std::fill(m_near, m_near + kWidth * kHeight, 0.0f);
        m_triangles = 0u;
    }

    uint32_t Triangles() const { return m_triangles; }

    // Which side of a triangle is not drawn, as D3D culls: by the turn of its corners on the screen.
    enum class Cull : uint8_t { None, CounterClockwise, Clockwise };

    // `quick`: divides once per edge instead of once per edge and row. An edge may lie a rounding elsewhere, the same for both of its triangles.
    void AddTriangle(const OccluderTriangle& t, const Mat4& world, Cull cull, bool quick = false)
    {
        Vec3f v[3];
        for (int i = 0; i < 3; ++i)
            v[i] = ToCamera(ToWorld(t.p[i], world));
        Vec3f clipped[4];
        int count = 0;
        for (int i = 0; i < 3; ++i)
        {
            const Vec3f &a = v[i], &b = v[(i + 1) % 3];
            if (a.z >= m_nearest)
                clipped[count++] = a;
            if ((a.z >= m_nearest) != (b.z >= m_nearest))
            {
                const Vec3f &in = a.z >= m_nearest ? a : b, &out = a.z >= m_nearest ? b : a; // the same point from both neighbours
                const float s = (in.z - m_nearest) / (in.z - out.z);
                clipped[count++] = {in.x + (out.x - in.x) * s, in.y + (out.y - in.y) * s, m_nearest};
            }
        }
        if (count < 3)
            return;
        Corner c[4];
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f;
        for (int i = 0; i < count; ++i)
        {
            c[i] = Project(clipped[i]);
            minX = std::min(minX, c[i].x);
            maxX = std::max(maxX, c[i].x);
            minY = std::min(minY, c[i].y);
            maxY = std::max(maxY, c[i].y);
        }
        if (maxX < 0.5f || minX > kWidth - 0.5f || maxY < 0.5f || minY > kHeight - 0.5f)
            return;
        float turn = 0.0f;
        for (int i = 1; i + 1 < count; ++i)
            turn += Turn(c[0], c[i], c[i + 1]);
        // y grows downwards: a positive turn is clockwise as it is seen.
        if (std::fabs(turn) < 1.0f || (cull == Cull::CounterClockwise && turn < 0.0f) || (cull == Cull::Clockwise && turn > 0.0f))
            return;
        // The plane of 1 / depth, from the triangle with the largest turn.
        int best = 1;
        for (int i = 2; i + 1 < count; ++i)
            if (std::fabs(Turn(c[0], c[i], c[i + 1])) > std::fabs(Turn(c[0], c[best], c[best + 1])))
                best = i;
        const Corner &o = c[0], &p = c[best], &q = c[best + 1];
        const float det = Turn(o, p, q);
        const float dx = ((p.w - o.w) * (q.y - o.y) - (q.w - o.w) * (p.y - o.y)) / det;
        const float dy = ((q.w - o.w) * (p.x - o.x) - (p.w - o.w) * (q.x - o.x)) / det;
        ++m_triangles;
        if (quick)
        {
            FillRows(c, count, minY, maxY, o.w + dx * (0.5f - o.x), o.y, dx, dy);
            return;
        }
        const int y0 = std::max(0, static_cast<int>(std::ceil(std::max(minY, 0.0f) - 0.5f)));
        const int y1 = std::min(kHeight, static_cast<int>(std::ceil(std::min(maxY, static_cast<float>(kHeight)) - 0.5f)));
        for (int y = y0; y < y1; ++y)
        {
            const float cy = static_cast<float>(y) + 0.5f;
            float left = 1e30f, right = -1e30f;
            for (int i = 0; i < count; ++i)
            {
                // From the upper corner, so that two triangles find the same point of their common edge.
                const Corner *a = &c[i], *b = &c[(i + 1) % count];
                if (a->y > b->y || (a->y == b->y && a->x > b->x))
                    std::swap(a, b);
                if (a->y > cy || b->y <= cy)
                    continue;
                const float x = a->x + (b->x - a->x) * ((cy - a->y) / (b->y - a->y));
                left = std::min(left, x);
                right = std::max(right, x);
            }
            if (left >= right)
                continue;
            const int x0 = static_cast<int>(std::ceil(std::min(std::max(left - 0.5f, 0.0f), static_cast<float>(kWidth))));
            const int x1 = static_cast<int>(std::ceil(std::min(std::max(right - 0.5f, 0.0f), static_cast<float>(kWidth))));
            const float w = o.w + dx * (0.5f - o.x) + dy * (cy - o.y);
            float* row = m_near + y * kWidth;
            int x = x0;
#ifdef __ARM_NEON
            const float ramp[4] = {0.0f, 1.0f, 2.0f, 3.0f};
            float32x4_t at = vaddq_f32(vdupq_n_f32(static_cast<float>(x)), vld1q_f32(ramp));
            for (; x + 4 <= x1; x += 4, at = vaddq_f32(at, vdupq_n_f32(4.0f)))
                vst1q_f32(row + x, vmaxq_f32(vld1q_f32(row + x), vaddq_f32(vdupq_n_f32(w), vmulq_f32(vdupq_n_f32(dx), at))));
#endif
            for (; x < x1; ++x)
                row[x] = std::max(row[x], w + dx * static_cast<float>(x));
        }
    }

    bool BoxHidden(const Vec3f& boxMin, const Vec3f& boxMax, const Mat4& world) const
    {
        return BoxHiddenAt(boxMin, boxMax, [&](const Vec3f& p) { return ToWorld(p, world); });
    }
    bool BoxHidden(const Vec3f& boxMin, const Vec3f& boxMax) const // a box in the world
    {
        return BoxHiddenAt(boxMin, boxMax, [](const Vec3f& p) { return p; });
    }

    bool SphereHidden(const Vec3f& center, float radius) const
    {
        const Vec3f c = ToCamera(center);
        const float nearest = c.z - radius;
        if (nearest < kNear)
            return false;
        // A box around it that faces the camera
        const float invFar = 1.0f / (c.z + radius), invNear = 1.0f / nearest;
        const auto low = [&](float v) { return v * (v < 0.0f ? invNear : invFar); };
        const auto high = [&](float v) { return v * (v > 0.0f ? invNear : invFar); };
        return RectHidden(0.5f * kWidth + m_scaleX * low(c.x - radius), 0.5f * kHeight - m_scaleY * high(c.y + radius),
                          0.5f * kWidth + m_scaleX * high(c.x + radius), 0.5f * kHeight - m_scaleY * low(c.y - radius), nearest);
    }

    const float* Cells() const { return m_near; }

private:
    template <class Place>
    bool BoxHiddenAt(const Vec3f& boxMin, const Vec3f& boxMax, const Place& place) const
    {
        // Most boxes are free, and the cell of their middle, one of those asked below, says so already.
        const Vec3f mid = ToCamera(place({0.5f * (boxMin.x + boxMax.x), 0.5f * (boxMin.y + boxMax.y), 0.5f * (boxMin.z + boxMax.z)}));
        if (mid.z < kNear)
            return false;
        const Corner at = Project(mid);
        if (at.x >= 0.0f && at.x < kWidth && at.y >= 0.0f && at.y < kHeight &&
            m_near[static_cast<int>(at.y) * kWidth + static_cast<int>(at.x)] < at.w)
            return false;
        float minX = 1e30f, maxX = -1e30f, minY = 1e30f, maxY = -1e30f, nearest = 1e30f;
        for (int i = 0; i < 8; ++i)
        {
            const Vec3f v =
                ToCamera(place({i & 1 ? boxMax.x : boxMin.x, i & 2 ? boxMax.y : boxMin.y, i & 4 ? boxMax.z : boxMin.z}));
            if (v.z < kNear)
                return false;
            const Corner c = Project(v);
            minX = std::min(minX, c.x);
            maxX = std::max(maxX, c.x);
            minY = std::min(minY, c.y);
            maxY = std::max(maxY, c.y);
            nearest = std::min(nearest, v.z);
        }
        return RectHidden(minX, minY, maxX, maxY, nearest);
    }

    struct Corner
    {
        float x, y, w; // cells, 1 / metres
    };
    static int CeilWithin(float v, int most) // of v clamped to 0 .. most, without a call into the library
    {
        if (!(v > 0.0f))
            return 0;
        if (v >= static_cast<float>(most))
            return most;
        const int whole = static_cast<int>(v);
        return whole + (static_cast<float>(whole) < v);
    }
    // 1 / depth at the centre of a cell: w + dx * column + dy * (row + 0.5 - originY)
    void FillRows(const Corner* c, int count, float minY, float maxY, float w, float originY, float dx, float dy)
    {
        const int y0 = CeilWithin(minY - 0.5f, kHeight), y1 = CeilWithin(maxY - 0.5f, kHeight);
        float left[kHeight], right[kHeight];
        for (int y = y0; y < y1; ++y)
        {
            left[y] = 1e30f;
            right[y] = -1e30f;
        }
        for (int i = 0; i < count; ++i)
        {
            const Corner *a = &c[i], *b = &c[i + 1 < count ? i + 1 : 0];
            if (a->y > b->y || (a->y == b->y && a->x > b->x))
                std::swap(a, b);
            const int top = CeilWithin(a->y - 0.5f, kHeight), end = CeilWithin(b->y - 0.5f, kHeight);
            if (top >= end)
                continue;
            const float slope = (b->x - a->x) / (b->y - a->y);
            for (int y = top; y < end; ++y)
            {
                const float x = a->x + slope * (static_cast<float>(y) + 0.5f - a->y);
                left[y] = std::min(left[y], x);
                right[y] = std::max(right[y], x);
            }
        }
#ifdef __ARM_NEON
        const float ramp[4] = {0.0f, 1.0f, 2.0f, 3.0f};
        const float32x4_t first = vmulq_n_f32(vld1q_f32(ramp), dx), step = vdupq_n_f32(4.0f * dx);
#endif
        for (int y = y0; y < y1; ++y)
        {
            int x = CeilWithin(left[y] - 0.5f, kWidth);
            const int x1 = CeilWithin(right[y] - 0.5f, kWidth);
            if (x >= x1)
                continue;
            const float start = w + dy * (static_cast<float>(y) + 0.5f - originY);
            float* row = m_near + y * kWidth;
#ifdef __ARM_NEON
            float32x4_t value = vaddq_f32(vdupq_n_f32(start + dx * static_cast<float>(x)), first);
            for (; x + 4 <= x1; x += 4, value = vaddq_f32(value, step))
                vst1q_f32(row + x, vmaxq_f32(vld1q_f32(row + x), value));
#endif
            for (; x < x1; ++x)
                row[x] = std::max(row[x], start + dx * static_cast<float>(x));
        }
    }
    static float Turn(const Corner& a, const Corner& b, const Corner& c)
    {
        return (b.x - a.x) * (c.y - a.y) - (c.x - a.x) * (b.y - a.y);
    }
    static Vec3f ToWorld(const Vec3f& p, const Mat4& w)
    {
        const float* m = w.m;
        return {p.x * m[0] + p.y * m[4] + p.z * m[8] + m[12], p.x * m[1] + p.y * m[5] + p.z * m[9] + m[13],
                p.x * m[2] + p.y * m[6] + p.z * m[10] + m[14]};
    }
    Vec3f ToCamera(const Vec3f& p) const
    {
        const float* c = m_camera.m;
        const float dx = p.x - c[12], dy = p.y - c[13], dz = p.z - c[14];
        return {dx * c[0] + dy * c[1] + dz * c[2], dx * c[4] + dy * c[5] + dz * c[6], dx * c[8] + dy * c[9] + dz * c[10]};
    }
    Corner Project(const Vec3f& v) const
    {
        const float w = 1.0f / v.z;
        return {0.5f * kWidth + m_scaleX * v.x * w, 0.5f * kHeight - m_scaleY * v.y * w, w};
    }
    bool RectHidden(float minX, float minY, float maxX, float maxY, float nearest) const
    {
        if (maxX <= 1.0f || maxY <= 1.0f || minX >= kWidth - 1.0f || minY >= kHeight - 1.0f)
            return false; // left to the test against the view
        const int x0 = static_cast<int>(std::max(minX - 1.0f, 0.0f)), y0 = static_cast<int>(std::max(minY - 1.0f, 0.0f));
        const int x1 = static_cast<int>(std::min(maxX + 1.0f, kWidth - 1.0f)), y1 = static_cast<int>(std::min(maxY + 1.0f, kHeight - 1.0f));
        const float w = 1.005f / nearest;
        for (int y = y0; y <= y1; ++y)
        {
            const float* row = m_near + y * kWidth;
            int x = x0;
#ifdef __ARM_NEON
            if (x + 3 <= x1)
            {
                float32x4_t least = vld1q_f32(row + x);
                for (x += 4; x + 3 <= x1; x += 4)
                    least = vminq_f32(least, vld1q_f32(row + x));
                float32x2_t two = vmin_f32(vget_low_f32(least), vget_high_f32(least));
                two = vpmin_f32(two, two);
                if (vget_lane_f32(two, 0) < w)
                    return false;
            }
#endif
            for (; x <= x1; ++x)
                if (row[x] < w)
                    return false;
        }
        return true;
    }

    Mat4 m_camera = {};
    float m_scaleX = 0.0f, m_scaleY = 0.0f, m_nearest = kNear;
    uint32_t m_triangles = 0u;
    float m_near[kWidth * kHeight] = {};
};

// A vehicle with its driver, main view.
inline bool VehicleInView(const WorldCullView& view, const Vec3f& at)
{
    return SphereInView(view, at, kVehicleCullRadius) && !(view.walls && view.walls->SphereHidden(at, kVehicleCullRadius));
}

} // namespace fuelgx
