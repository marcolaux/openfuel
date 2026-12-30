// Ground that stands fully behind a great thing, such as the deck of a bridge. Knows no renderer (tests/occlusion_test.cpp).
//
// The main thread collects the great walls of a picture before the workers begin, a worker draws them into an OcclusionPicture
// (occlusion.h) and leaves out the blocks of the ground behind them.
#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <vector>

#include "fuelgx/occlusion.h"

namespace fuelgx
{

constexpr int kGreatWallRadius = 30;           // metres, tunable wallradius: smaller things hid nothing of the ground in CR20
constexpr int kLeastGreatWallRadius = 8;
constexpr uint32_t kMostGreatTriangles = 1024; // of one part; with 64 a deck has holes

// From which radius on things are great walls (`used`), and of which the triangles are kept while a place loads. `load` 0: only of those.
struct GreatWallRadii
{
    float used, kept;
    GreatWallRadii(int radius, int load)
        : used(static_cast<float>(std::max(radius, kLeastGreatWallRadius))),
          kept(load > 0 ? std::min(static_cast<float>(std::max(load, kLeastGreatWallRadius)), used) : used)
    {
    }
};

class GreatWalls
{
public:
    // `nearest`: the near plane of the camera, before which nothing is drawn.
    void Begin(const Mat4& cameraWorld, const Mat4& projection, float nearest)
    {
        m_cameraWorld = cameraWorld;
        m_projection = projection;
        m_nearest = nearest;
        m_runs.clear();
        m_ready.store(false, std::memory_order_relaxed);
    }
    // The triangles, the largest first, have to stay where they are until Draw is through. None of them is nearer to the camera than `nearest`.
    void Add(const OccluderTriangle* first, uint32_t count, const Mat4& world, float nearest = 0.0f)
    {
        m_runs.push_back({first, count, world, nearest});
    }
    bool Empty() const { return m_runs.empty(); }
    uint32_t Things() const { return static_cast<uint32_t>(m_runs.size()); }
    uint32_t Collected() const // triangles
    {
        uint32_t n = 0u;
        for (const Run& run : m_runs)
            n += run.count;
        return n;
    }

    // On the thread that asks for the picture afterwards. `quick`: with fewer divisions (OcclusionPicture::AddTriangle).
    // `leastSize`: triangles with a smaller area / distance^2 are left out and hide nothing.
    void Draw(bool quick = false, float leastSize = 0.0f)
    {
        if (m_runs.empty())
            return;
        m_picture.Begin(m_cameraWorld, m_projection, m_nearest);
        for (const Run& run : m_runs)
        {
            const Size size(run.world, {m_cameraWorld.m[12], m_cameraWorld.m[13], m_cameraWorld.m[14]}, run.nearest, leastSize);
            for (uint32_t i = 0u; i < run.count; ++i)
            {
                if (leastSize > 0.0f)
                {
                    const float area = Size::SquareOfTwiceTheArea(run.first[i]);
                    if (area < size.leastOfAll)
                        break;
                    if (area < size.Least(run.first[i]))
                        continue;
                }
                m_picture.AddTriangle(run.first[i], run.world,
                                      run.first[i].twoSided ? OcclusionPicture::Cull::None : OcclusionPicture::Cull::CounterClockwise, quick);
            }
        }
        m_ready.store(true, std::memory_order_release);
    }
    // Null: there are none, or they are not drawn yet. Any thread may ask while another draws.
    const OcclusionPicture* Picture() const { return m_ready.load(std::memory_order_acquire) ? &m_picture : nullptr; }
    uint32_t Triangles() const { return Picture() ? m_picture.Triangles() : 0u; } // drawn ones

private:
    struct Run
    {
        const OccluderTriangle* first;
        uint32_t count;
        Mat4 world;
        float nearest;
    };
    // Compares in the object's own space, where area / distance^2 is the same as in the world (one scale for all directions, or nearly).
    struct Size
    {
        Vec3f eye = {};
        float factor = 0.0f, leastOfAll = 0.0f, metre2 = 1.0f; // (2 size)^2, for the nearest point of the object, a square metre
        Size(const Mat4& w, const Vec3f& at, float nearest, float size)
        {
            const float d[3] = {at.x - w.m[12], at.y - w.m[13], at.z - w.m[14]};
            float own[3], scale2 = 0.0f;
            for (int i = 0; i < 3; ++i)
            {
                const float* row = w.m + 4 * i;
                const float length2 = std::max(row[0] * row[0] + row[1] * row[1] + row[2] * row[2], 1e-12f);
                own[i] = (d[0] * row[0] + d[1] * row[1] + d[2] * row[2]) / length2;
                scale2 = std::max(scale2, length2);
            }
            eye = {own[0], own[1], own[2]};
            metre2 = 1.0f / std::max(scale2, 1e-12f);
            factor = 4.0f * size * size;
            const float near2 = std::max(nearest * nearest, 1.0f) * metre2;
            leastOfAll = factor * near2 * near2;
        }
        static float SquareOfTwiceTheArea(const OccluderTriangle& t)
        {
            const Vec3f &a = t.p[0], &b = t.p[1], &c = t.p[2];
            const float ux = b.x - a.x, uy = b.y - a.y, uz = b.z - a.z, vx = c.x - a.x, vy = c.y - a.y, vz = c.z - a.z;
            const float x = uy * vz - uz * vy, y = uz * vx - ux * vz, z = ux * vy - uy * vx;
            return x * x + y * y + z * z;
        }
        float Least(const OccluderTriangle& t) const // from the distance of its middle
        {
            const float x = (t.p[0].x + t.p[1].x + t.p[2].x) / 3.0f - eye.x, y = (t.p[0].y + t.p[1].y + t.p[2].y) / 3.0f - eye.y,
                        z = (t.p[0].z + t.p[1].z + t.p[2].z) / 3.0f - eye.z;
            const float far2 = std::max(x * x + y * y + z * z, metre2);
            return factor * far2 * far2;
        }
    };
    Mat4 m_cameraWorld = {}, m_projection = {};
    float m_nearest = OcclusionPicture::kNear;
    std::vector<Run> m_runs;
    OcclusionPicture m_picture;
    std::atomic<bool> m_ready{false};
};

// Where the walls hide next to nothing for a while, only every kEvery-th picture looks again.
class WallRest
{
public:
    static constexpr uint32_t kWorth = 12u; // blocks of the ground, some 1,000 triangles or 0.06 ms of the chip
    static constexpr uint32_t kPatience = 10u, kEvery = 8u;

    // Before the walls of a picture are collected. `drawn`, `hidden`: were there walls in the picture before, how many blocks did they hide?
    bool Look(bool drawn, uint32_t hidden)
    {
        if (drawn)
            m_poor = hidden >= kWorth ? 0u : std::min(m_poor + 1u, kPatience);
        if (m_poor < kPatience)
            return true;
        m_turn = (m_turn + 1u) % kEvery;
        return m_turn == 0u;
    }

private:
    uint32_t m_poor = 0u, m_turn = 0u;
};

// `landhide 3`: the walls are used only where the chip is what holds the pictures up and the processor has time to spare
// (docs/CONSOLE_TESTING.md, "Hidden ground by need"). Nothing is seen of a change: what is left out lies behind something anyway.
class WallNeed
{
public:
    static constexpr float kGpuFrom = 32.0f, kGpuTo = 30.0f;  // ms, smoothed over kSmooth pictures
    static constexpr float kCpuUnder = 26.0f, kCpuOver = 29.0f;
    static constexpr uint32_t kSmooth = 30u, kWaitOn = 60u, kWaitOff = 90u; // pictures
    static constexpr float kGap = 200.0f;                     // ms: a load, tells nothing

    // One picture. `smallest`: drawn at the smallest size the automatic resolution may take. `gpuMs` 0: not measured, no walls then.
    bool Picture(bool smallest, float gpuMs, float cpuMs)
    {
        if (gpuMs <= 0.0f)
        {
            const uint32_t changes = m_changes + (m_on ? 1u : 0u);
            *this = WallNeed();
            m_changes = changes;
            return false;
        }
        if (gpuMs > kGap || cpuMs > kGap)
            return m_on;
        const float share = 1.0f / static_cast<float>(kSmooth);
        m_gpu += (gpuMs - m_gpu) * share;
        m_cpu += (cpuMs - m_cpu) * share;
        const bool change = m_on ? m_cpu > kCpuOver || (m_gpu < kGpuTo && !smallest) : smallest && m_gpu > kGpuFrom && m_cpu < kCpuUnder;
        m_waited = change ? m_waited + 1u : 0u;
        if (m_waited >= (m_on ? kWaitOff : kWaitOn))
        {
            m_on = !m_on;
            m_waited = 0u;
            ++m_changes;
        }
        return m_on;
    }
    bool on() const { return m_on; }
    uint32_t changes() const { return m_changes; }

private:
    float m_gpu = kGpuTo, m_cpu = kCpuUnder;
    uint32_t m_waited = 0u, m_changes = 0u;
    bool m_on = false;
};

} // namespace fuelgx
