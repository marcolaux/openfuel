#include "fuelgx/object_haze.h"

#include <math.h>
#include <string.h>

#include <memory>

#include "fuelgx/tunable.h"

namespace fuelgx
{
namespace
{
constexpr uint32_t kMost = 256u;   // objects in a picture
constexpr uint32_t kPictures = 3u; // one being drawn, one queued, one spare

constexpr float kHopeless = 16.0f; // steps: no limit is as high

tune::Tunable gCarHaze("carhaze", 0);

struct Entry
{
    HazeBox box;
    HazeFit fit;
    const void* who = nullptr;
    bool taken = false;
};
struct Table
{
    Entry entries[kPictures][kMost];
};

struct State
{
    std::unique_ptr<Table> table;
    RetailLight light;
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    float exposure = 1.0f;
    uint32_t picture = 0u, count = 0u;
    uint32_t countBefore = 0u; // of the picture before
    bool on = false;
    const float* current = nullptr;
    ObjectHazeCounts counts;
};
State g;

void At(const RetailLight& light, const Vec3f& eye, const Vec3f& at, float out[6])
{
    Vec3f e, s;
    RetailScatter(light, eye, at, &e, &s);
    const float v[6] = {e.x, e.y, e.z, s.x, s.y, s.z};
    memcpy(out, v, sizeof(v));
}
} // namespace

void FitHaze(const RetailLight& light, const Vec3f& eye, float exposure, const HazeBox& box, HazeFit* out)
{
    float middle[6], slope[3][6], bend[6] = {};
    At(light, eye, box.at, middle);
    Vec3f along[3]; // the slope over a side is that over a metre times its length
    for (int k = 0; k < 3; ++k)
    {
        const Vec3f& h = box.half[k];
        float a[6], b[6];
        At(light, eye, {box.at.x + h.x, box.at.y + h.y, box.at.z + h.z}, a);
        At(light, eye, {box.at.x - h.x, box.at.y - h.y, box.at.z - h.z}, b);
        const float square = h.x * h.x + h.y * h.y + h.z * h.z, inv = square > 0.0f ? 1.0f / square : 0.0f;
        along[k] = {h.x * inv, h.y * inv, h.z * inv};
        for (int i = 0; i < 6; ++i)
        {
            slope[k][i] = 0.5f * (a[i] - b[i]);
            // What bends along one direction gives at a corner the square of the sum of the roots.
            bend[i] += sqrtf(0.5f * fabsf(a[i] + b[i] - 2.0f * middle[i]));
        }
    }
    for (int i = 0; i < 6; ++i)
    {
        float* row = out->rows[i];
        row[0] = slope[0][i] * along[0].x + slope[1][i] * along[1].x + slope[2][i] * along[2].x;
        row[1] = slope[0][i] * along[0].y + slope[1][i] * along[1].y + slope[2][i] * along[2].y;
        row[2] = slope[0][i] * along[0].z + slope[1][i] * along[1].z + slope[2][i] * along[2].z;
        row[3] = middle[i] - (row[0] * box.at.x + row[1] * box.at.y + row[2] * box.at.z);
    }
    // Steps on the screen after the tone curve, exposure::ToneCurve. It is steepest at black, where a surface shows the inscatter alone.
    // A change of the extinction shows most half way up, and the inscatter partly gives back what it takes.
    const auto steps = [&](int i, float off) { return 255.0f * (i < 3 ? 0.5f : 1.85f * exposure) * off; };
    out->error = 0.0f;
    for (int i = 0; i < 6; ++i)
        out->error = fmaxf(out->error, steps(i, bend[i] * bend[i]));
    if (out->error > kHopeless)
        return;
    // The bend in the middle says little about an end right at the camera.
    for (int c = 0; c < 8; ++c)
    {
        Vec3f p = box.at;
        for (int k = 0; k < 3; ++k)
        {
            const float side = c >> k & 1 ? 1.0f : -1.0f;
            p = {p.x + side * box.half[k].x, p.y + side * box.half[k].y, p.z + side * box.half[k].z};
        }
        float there[6];
        At(light, eye, p, there);
        for (int i = 0; i < 6; ++i)
        {
            const float* row = out->rows[i];
            out->error = fmaxf(out->error, steps(i, fabsf(there[i] - (row[0] * p.x + row[1] * p.y + row[2] * p.z + row[3]))));
        }
    }
}

int VehicleHazeLimit() { return gCarHaze.get(); }

void BeginObjectHaze(const RetailLight& light, const Vec3f& eye, float exposure)
{
    g.on = ObjectHazeWanted();
    g.current = nullptr;
    if (!g.on)
        return;
    if (!g.table)
        g.table.reset(new Table());
    g.picture = (g.picture + 1u) % kPictures;
    g.countBefore = g.count;
    g.count = 0u;
    g.light = light;
    g.eye = eye;
    g.exposure = exposure > 0.0f ? exposure : light.screenLum;
}

void EndObjectHaze()
{
    g.on = false;
    g.current = nullptr;
}

const float* CurrentObjectHaze() { return g.current; }

HazeScope::HazeScope(const HazeBox& box, int limit, const void* who) : before_(g.current)
{
    g.current = nullptr;
    if (!g.on || limit <= 0)
        return;
    Entry* const entries = g.table->entries[g.picture];
    uint32_t i = 0u;
    while (i < g.count && memcmp(&entries[i].box, &box, sizeof(box)) != 0)
        ++i;
    if (i == kMost)
        return;
    Entry& e = entries[i];
    if (i == g.count)
    {
        ++g.count;
        e.box = box;
        e.who = who;
        FitHaze(g.light, g.eye, g.exposure, box, &e.fit);
        const Entry* const last = g.table->entries[(g.picture + kPictures - 1u) % kPictures];
        const Entry* before = nullptr;
        for (uint32_t k = 0u; k < g.countBefore && !before; ++k)
            before = last[k].who == who ? &last[k] : nullptr;
        e.taken = e.fit.error <= static_cast<float>(limit) * (before && before->taken ? 1.0f : kHazeMargin);
        ++(e.taken ? g.counts.taken : g.counts.refused);
        g.counts.changed += before && before->taken != e.taken ? 1u : 0u;
        if (e.taken)
            g.counts.worst = fmaxf(g.counts.worst, e.fit.error);
    }
    if (e.taken)
        g.current = &e.fit.rows[0][0];
}

HazeScope::HazeScope(decltype(nullptr)) : before_(g.current) { g.current = nullptr; }

HazeScope::~HazeScope() { g.current = before_; }

ObjectHazeCounts TakeObjectHazeCounts()
{
    const ObjectHazeCounts counts = g.counts;
    g.counts = ObjectHazeCounts();
    return counts;
}

} // namespace fuelgx
