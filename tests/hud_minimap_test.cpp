// The minimap's lines (src/hud_minimap_strip.h): the strip has to hold exactly the triangles of the plain way of
// drawing them (one quad call per segment, kept below as the reference), in the same order, colour for colour. Checked
// with random segments and, when the game install is there, with the roads around several places at both zoom ends; the
// counts and the host's times are printed.

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <memory>
#include <vector>

#include "fuelgx/world_terrain.h"
#include "hud_minimap_strip.h"
#include "retail_ground.h"
#include "retail_ground_field.h"
#include "retail_path.h"

using namespace fuelgx;

namespace
{

int g_failures = 0;
#define CHECK(cond, ...)                                        \
    do                                                          \
    {                                                           \
        if (!(cond))                                            \
        {                                                       \
            std::printf("FAIL %s:%d: ", __FILE__, __LINE__);    \
            std::printf(__VA_ARGS__);                           \
            std::printf("\n");                                  \
            ++g_failures;                                       \
        }                                                       \
    } while (0)

constexpr float kHudS = kHudMapScale;
constexpr float kHudZ = 0.1f;

// Stands for the batch memory.
struct Target
{
    std::vector<Vertex2D> vertices;
    uint32_t calls = 0u, quads = 0u, used = 0u;
    void Reset() { calls = quads = used = 0u; }
    Vertex2D* Reserve(uint32_t n)
    {
        ++calls;
        if (used + n + 2u > vertices.size())
            used = 0u;
        Vertex2D* at = vertices.data() + used;
        used += n + 2u; // the two join vertices of the batch
        return at;
    }
};

// The reference's quads as the former gxm::DrawSolidQuads2D wrote them.
struct Quads
{
    Target* target = nullptr;
    std::vector<Vertex2D>* strip = nullptr; // for the comparison
    void Draw(const Vec2f* pos4, const uint32_t* colors, uint32_t quadCount)
    {
        const uint32_t n = quadCount * 6u - 2u;
        target->quads += quadCount;
        Vertex2D* out = target->Reserve(n);
        Vertex2D* const first = out;
        for (uint32_t q = 0u; q < quadCount; ++q)
        {
            const Vec2f* p = pos4 + q * 4u;
            const uint32_t col = colors[q];
            if (q > 0u)
            {
                const Vec2f& prev = pos4[(q - 1u) * 4u + 3u];
                *out++ = {prev.x, prev.y, kHudZ, 0u, -1.0f, -1.0f};
                *out++ = {p[0].x, p[0].y, kHudZ, 0u, -1.0f, -1.0f};
            }
            *out++ = {p[0].x, p[0].y, kHudZ, col, 0.0f, 0.0f};
            *out++ = {p[1].x, p[1].y, kHudZ, col, 1.0f, 0.0f};
            *out++ = {p[2].x, p[2].y, kHudZ, col, 0.0f, 1.0f};
            *out++ = {p[3].x, p[3].y, kHudZ, col, 1.0f, 1.0f};
        }
        if (strip)
        {
            if (!strip->empty())
            {
                strip->push_back(strip->back());
                strip->push_back(first[0]);
                strip->back().color = 0u;
                (*strip)[strip->size() - 2u].color = 0u;
            }
            strip->insert(strip->end(), first, first + n);
        }
    }
};

void ReferenceSegment(Quads* r, const Vec2f& centre, const Vec2f& a, const Vec2f& b, float widthVirtual, uint32_t rgbPacked, float alpha = 1.0f)
{
    const float maxR = 83.0f * kHudS;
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
        t0 = std::max(0.0f, (-hb - sqrtDisc) * invLen2);
        t1 = std::min(1.0f, (-hb + sqrtDisc) * invLen2);
        if (t1 <= t0)
            return;
    }
    const float len = std::sqrt(len2);
    const float invLen = 1.0f / len;
    const float hw = 0.5f * widthVirtual * kHudS;
    const float ux = dx * invLen, uy = dy * invLen;
    const float nx = -uy * hw, ny = ux * hw;
    // Radius (virtual px) up to which the mask is fully opaque; inside it the fade is constant 1, so one piece suffices.
    const float solidMax = 51.0f * kHudS - hw;
    const float solidMaxSq = solidMax > 0.0f ? solidMax * solidMax : -1.0f;
    const float maskFullSq = (51.0f * kHudS) * (51.0f * kHudS);
    const bool allSolid = (t0 == 0.0f && t1 == 1.0f)
                              ? (aSq <= maskFullSq && bSq <= maskFullSq)
                              : (((ax + dx * t0) * (ax + dx * t0) + (ay + dy * t0) * (ay + dy * t0) <= maskFullSq) &&
                                 ((ax + dx * t1) * (ax + dx * t1) + (ay + dy * t1) * (ay + dy * t1) <= maskFullSq));
    const int pieces = allSolid ? 1 : (1 + static_cast<int>((t1 - t0) * len / (6.0f * kHudS)));
    const bool join = alpha >= 0.99f;
    const float feather = 0.2f;
    const float invHudS = 1.0f / kHudS;
    const float du = (t1 - t0) / static_cast<float>(pieces);
    static const float edges[4] = {-(1.0f + feather), -1.0f, 1.0f, 1.0f + feather};
    static const float bandAlpha[3] = {0.5f, 1.0f, 0.5f};

    constexpr uint32_t kMaxBatchQuads = 48u;
    Vec2f qPos[kMaxBatchQuads * 4u];
    uint32_t qCol[kMaxBatchQuads];
    uint32_t qCount = 0u;
    auto flushQuads = [&]() {
        if (qCount > 0u)
        {
            r->Draw(qPos, qCol, qCount);
            qCount = 0u;
        }
    };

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
                fade = alpha * HudRadarMaskAlpha(std::sqrt(mSq) * invHudS);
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
        const float px = a.x + dx * u0 - ux * extA, py = a.y + dy * u0 - uy * extA;
        const float qx = a.x + dx * u1 + ux * extB, qy = a.y + dy * u1 + uy * extB;
        if (qCount + 3u > kMaxBatchQuads)
            flushQuads();
        for (int band = 0; band < 3; ++band)
        {
            const float aBand = std::min(0.999f, fade * bandAlpha[band]);
            if (aBand <= 0.004f)
                continue;
            const float o0 = edges[band], o1 = edges[band + 1];
            Vec2f* dst = qPos + qCount * 4u;
            dst[0] = {px + nx * o0, py + ny * o0};
            dst[1] = {qx + nx * o0, qy + ny * o0};
            dst[2] = {px + nx * o1, py + ny * o1};
            dst[3] = {qx + nx * o1, qy + ny * o1};
            qCol[qCount++] = rgbPacked | (static_cast<uint32_t>(aBand * 255.0f + 0.5f) << 24);
        }
    }
    flushQuads();
}

struct Drawn
{
    Target* target = nullptr;
    std::vector<Vertex2D>* strip = nullptr;
};

void SubmitStrip(void* context, Vertex2D* v, uint32_t n)
{
    Drawn& d = *static_cast<Drawn*>(context);
    std::memcpy(d.target->Reserve(n), v, n * sizeof(Vertex2D));
    if (d.strip)
    {
        if (!d.strip->empty())
        {
            Vertex2D a = d.strip->back(), b = v[0];
            a.color = b.color = 0u;
            d.strip->push_back(a);
            d.strip->push_back(b);
        }
        d.strip->insert(d.strip->end(), v, v + n);
    }
}

// The triangles of a strip that have an area, each as its three vertices in strip order.
std::vector<Vertex2D> Triangles(const std::vector<Vertex2D>& strip)
{
    std::vector<Vertex2D> out;
    for (size_t i = 2u; i < strip.size(); ++i)
    {
        const Vertex2D &a = strip[i - 2u], &b = strip[i - 1u], &c = strip[i];
        const bool flat = (a.x == b.x && a.y == b.y) || (b.x == c.x && b.y == c.y) || (a.x == c.x && a.y == c.y);
        if (flat)
            continue;
        CHECK(a.color != 0u && a.color == b.color && a.color == c.color, "a triangle with an area has one colour");
        // The winding alternates along a strip: keep it in the record.
        out.push_back(a);
        out.push_back(i % 2u ? c : b);
        out.push_back(i % 2u ? b : c);
    }
    return out;
}

struct Line
{
    Vec2f a, b;
    float width, alpha;
    uint32_t rgb;
};

const Vec2f kCentre = {172.4f * kHudS, 544.0f - 148.5f * kHudS};

struct Cost
{
    uint32_t calls = 0u, quads = 0u, vertices = 0u;
    double us = 0.0;
};

// Draws the lines both ways; compares the triangles; returns counts and the best time of several runs.
void Compare(const std::vector<Line>& lines, const char* what, Cost* before, Cost* after, int timingRuns)
{
    static Target target;
    target.vertices.resize(1u << 17);
    static HudLineStrip strip;
    std::vector<Vertex2D> oldStrip, newStrip;

    Drawn drawn{&target, nullptr};
    auto reference = [&](std::vector<Vertex2D>* record) {
        target.Reset();
        Quads quads{&target, record};
        for (const Line& l : lines)
            ReferenceSegment(&quads, kCentre, l.a, l.b, l.width, l.rgb, l.alpha);
    };
    auto shared = [&](std::vector<Vertex2D>* record) {
        target.Reset();
        drawn.strip = record;
        strip.count = 0u;
        strip.z = kHudZ;
        strip.context = &drawn;
        strip.submit = SubmitStrip;
        for (const Line& l : lines)
            strip.Segment(kCentre, l.a, l.b, l.width, l.rgb, l.alpha);
        strip.Flush();
    };
    auto best = [&](auto&& run) {
        double us = 1e30;
        for (int i = 0; i < timingRuns; ++i)
        {
            const auto a = std::chrono::steady_clock::now();
            run(nullptr);
            const auto b = std::chrono::steady_clock::now();
            us = std::min(us, std::chrono::duration<double, std::micro>(b - a).count());
        }
        return us;
    };

    reference(&oldStrip);
    *before = {target.calls, target.quads, target.used, 0.0};
    shared(&newStrip);
    *after = {target.calls, before->quads, target.used, 0.0};
    const std::vector<Vertex2D> x = Triangles(oldStrip), y = Triangles(newStrip);
    CHECK(x.size() == y.size(), "%s: %zu triangle vertices, %zu expected", what, y.size(), x.size());
    for (size_t i = 0u; i < x.size() && i < y.size(); ++i)
    {
        const bool same = std::fabs(x[i].x - y[i].x) < 1e-3f && std::fabs(x[i].y - y[i].y) < 1e-3f &&
                          x[i].z == y[i].z && x[i].color == y[i].color && x[i].u == y[i].u && x[i].v == y[i].v;
        CHECK(same, "%s: vertex %zu differs (%.4f %.4f %08x) (%.4f %.4f %08x)", what, i, x[i].x, x[i].y,
              static_cast<unsigned>(x[i].color), y[i].x, y[i].y, static_cast<unsigned>(y[i].color));
        if (!same)
            break;
    }
    if (timingRuns > 0)
    {
        before->us = best(reference);
        after->us = best(shared);
    }
}

void RandomLines()
{
    uint32_t state = 12345u;
    auto random = [&](float lo, float hi) {
        state = state * 1664525u + 1013904223u;
        return lo + (hi - lo) * static_cast<float>(state >> 8) / 16777216.0f;
    };
    for (int set = 0; set < 200; ++set)
    {
        std::vector<Line> lines;
        const int count = 1 + set % 97;
        for (int i = 0; i < count; ++i)
        {
            const Vec2f a = {kCentre.x + random(-90.0f, 90.0f), kCentre.y + random(-90.0f, 90.0f)};
            const float reach = i % 7 == 0 ? 200.0f : 12.0f;
            const Vec2f b = {a.x + random(-reach, reach), a.y + random(-reach, reach)};
            lines.push_back({a, b, random(1.0f, 9.0f), i % 3 == 0 ? 0.4f : 1.0f, i % 2 ? 0xC55D3Au : 0xCECECEu});
        }
        Cost before, after;
        Compare(lines, "random lines", &before, &after, 0);
        if (g_failures)
            return;
    }
}

float Radius(float speed, float perSpeed) { return std::min(1200.0f, 633.0f + perSpeed * speed); }

// The map's roads around a place as DrawHudMinimap turns and scales them (heading 0.7), in its draw order.
std::vector<Line> RoadLines(const retail_ground::RoadNetwork& net, float x, float z, float speed)
{
    const float pxPerMeter = 101.8f / Radius(speed, 16.3f) * kHudS;
    const float strokeScale = 101.8f / Radius(speed, 20.9f);
    const float metres[4] = {36.0f, 24.0f, 60.0f, 84.0f};
    const uint32_t rgb[4] = {0x3A6184u, 0x28130Cu, 0xC55D3Au, 0xCECECEu};
    const float reach = (83.0f * kHudS) / pxPerMeter + 20.0f;
    const float c = std::cos(0.7f) * pxPerMeter, s = std::sin(0.7f) * pxPerMeter;
    std::vector<uint32_t> found;
    net.Query(x - 1300.0f, z - 1300.0f, x + 1300.0f, z + 1300.0f, &found);
    std::vector<Line> out[4];
    for (uint32_t index : found)
    {
        const retail_ground::RoadNetwork::Polyline& line = net.Line(index);
        if (line.type >= retail_ground::kRoadTypeCount || line.count < 2u)
            continue;
        const uint32_t t = line.type;
        const int layer = t <= 3u ? 1 : (t == 14u || t == 17u) ? 0 : (t == 11u || t == 12u || t == 15u) ? 3 : 2;
        Vec2f prev = net.Point(line, 0u);
        for (uint32_t i = 1u; i < line.count; ++i)
        {
            const Vec2f cur = net.Point(line, i);
            if (i + 1u < line.count && (cur.x - prev.x) * (cur.x - prev.x) + (cur.y - prev.y) * (cur.y - prev.y) < 196.0f)
                continue;
            const Vec2f a = prev;
            prev = cur;
            if ((a.x < x - reach && cur.x < x - reach) || (a.x > x + reach && cur.x > x + reach) ||
                (a.y < z - reach && cur.y < z - reach) || (a.y > z + reach && cur.y > z + reach))
                continue;
            auto map = [&](const Vec2f& p) -> Vec2f {
                const float dx = p.x - x, dz = p.y - z;
                return {kCentre.x + (dx * c + dz * s), kCentre.y - (dx * s - dz * c)};
            };
            out[layer].push_back({map(a), map(cur), metres[layer] * 0.8f * strokeScale / 1.4f,
                                  layer == 1 ? 0.4f : 1.0f, rgb[layer]});
        }
    }
    std::vector<Line> all;
    for (const std::vector<Line>& layer : out)
        all.insert(all.end(), layer.begin(), layer.end());
    return all;
}

void RetailRoads()
{
    auto terrain = std::make_unique<WorldTerrain>();
    if (!LoadWorldTerrainFromFile(RetailPath("WORLD/USA1.DPC").c_str(), terrain.get()) || !terrain->ground)
    {
        std::printf("SKIP hud_minimap_test: no WORLD/USA1.DPC\n");
        return;
    }
    const retail_ground::RoadNetwork& net = terrain->ground->World()->roads;
    const struct
    {
        const char* name;
        float x, z;
    } places[] = {{"camp", -51231.99f, -30271.92f}, {"drive", -51240.83f, -30159.23f},
                  {"east", -30000.0f, -20000.0f},   {"south", -45000.0f, -25000.0f},
                  {"north", 20000.0f, 15000.0f}};
    std::printf("place  m/s | segments | calls       | quads | vertices      | host us\n");
    uint32_t total = 0u;
    for (const auto& place : places)
        for (float speed : {0.0f, 45.0f})
        {
            const std::vector<Line> lines = RoadLines(net, place.x, place.z, speed);
            total += static_cast<uint32_t>(lines.size());
            Cost before, after;
            Compare(lines, place.name, &before, &after, 200);
            std::printf("%-6s %3.0f | %8zu | %4u -> %3u | %5u | %5u -> %5u | %5.1f -> %5.1f\n", place.name, speed,
                        lines.size(), before.calls, after.calls, before.quads, before.vertices, after.vertices,
                        before.us, after.us);
            CHECK(lines.empty() || after.calls * 10u <= before.calls + 9u, "%s: %u calls for %u", place.name,
                  after.calls, before.calls);
        }
    CHECK(total > 1000u, "too few road segments: %u", total);
}

} // namespace

// PlaceStrips writes what the renderer's batch makes of the same strips one after another, and nothing when it has no room.
void PlacedStrips()
{
    for (uint32_t strips = 1u; strips < 40u; ++strips)
    {
        std::vector<uint32_t> counts;
        std::vector<Vertex2D> from, batch;
        for (uint32_t i = 0u; i < strips; ++i)
        {
            const uint32_t n = 4u + (i * 7u + strips) % 9u * 2u;
            counts.push_back(n);
            for (uint32_t k = 0u; k < n; ++k)
                from.push_back({static_cast<float>(i), static_cast<float>(k), 0.1f, i * 100u + k, 0.25f, 0.5f});
        }
        // As BatchReserve, BatchJoin and BatchSetLast: two vertices of each strip are kept for the join to the next.
        const Vertex2D* v = from.data();
        for (uint32_t i = 0u; i < strips; ++i)
        {
            batch.insert(batch.end(), v, v + counts[i]);
            v += counts[i];
            if (i + 1u < strips)
            {
                batch.push_back({v[-1].x, v[-1].y, v[-1].z, 0u, -1.0f, -1.0f});
                batch.push_back({v[0].x, v[0].y, v[0].z, 0u, -1.0f, -1.0f});
            }
        }
        const uint32_t size = static_cast<uint32_t>(batch.size());
        std::vector<Vertex2D> to(size + 1u, Vertex2D{7.0f, 7.0f, 7.0f, 7u, 7.0f, 7.0f});
        CHECK(PlaceStrips(from.data(), counts.data(), strips, to.data(), size - 1u) == 0u && to[0].color == 7u, "%u strips written without room", strips);
        CHECK(PlaceStrips(from.data(), counts.data(), strips, to.data(), size) == size, "%u strips: wrong count", strips);
        CHECK(std::memcmp(to.data(), batch.data(), size * sizeof(Vertex2D)) == 0, "%u strips: not as the batch", strips);
        CHECK(to[size].color == 7u, "%u strips: written past the end", strips);
    }
    CHECK(PlaceStrips(nullptr, nullptr, 0u, nullptr, 10u) == 0u, "no strips");
}

int main()
{
    PlacedStrips();
    RandomLines();
    RetailRoads();
    if (g_failures)
    {
        std::printf("hud_minimap_test: %d failures\n", g_failures);
        return 1;
    }
    std::printf("PASS hud_minimap_test\n");
    return 0;
}
