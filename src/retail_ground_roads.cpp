#include <string.h>
#include "retail_ground_roads.h"

#include <algorithm>
#include <cmath>

#include "retail_ground_noise.h"

namespace fuelgx
{
namespace retail_ground
{
namespace
{

constexpr float kSampleRate = 0.5f; // profile samples per metre
constexpr float kSampleStep = 2.0f;
constexpr float kFadeMetres = 75.0f;

// Generated from the table the executable fills at start-up; columns in RoadTypeParams order.
constexpr RoadTypeParams kRoadTypes[kRoadTypeCount] = {
    {29.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 8.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 16.0f, 4095, 4095, 25.0f, 13.0f, 8.0f, 8.0f, 3.0f, 10.0f, 16.0f, false, false, false, false}, // 0
    {29.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 8.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 16.0f, 4095, 4095, 25.0f, 13.0f, 8.0f, 8.0f, 3.0f, 10.0f, 16.0f, false, false, false, false}, // 1
    {29.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 8.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 16.0f, 4095, 4095, 25.0f, 13.0f, 8.0f, 8.0f, 3.0f, 10.0f, 16.0f, false, false, false, false}, // 2
    {29.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 8.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 16.0f, 4095, 4095, 25.0f, 13.0f, 8.0f, 8.0f, 3.0f, 10.0f, 16.0f, false, false, false, false}, // 3
    {16.0f, -0.1f, 0.0f, 0.0f, 0.15f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 30.0f, 4.0f, 1.25f, 0.75f, 0.0f, 4.0f, 4095, 4095, 12.0f, 2.0f, 2.0f, 2.0f, 1.0f, 10.0f, 4.0f, true, true, false, false}, // 4
    {17.0f, -0.1f, 0.0f, 0.0f, 0.15f, 0.0f, 10.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 40.0f, 4.0f, 1.25f, 0.75f, 0.0f, 6.0f, 4095, 4095, 13.0f, 3.0f, 3.0f, 3.0f, 1.0f, 10.0f, 6.0f, true, true, false, false}, // 5
    {24.0f, 0.0f, 0.2f, 0.75f, 0.15f, 0.0f, 10.0f, 5.0f, 0.25f, 0.0f, 5.0f, 1.0f, 50.0f, 4.0f, 1.25f, 0.75f, 0.0f, 10.0f, 4095, 4095, 20.0f, 10.0f, 5.0f, 5.0f, 3.0f, 10.0f, 10.0f, true, true, false, false}, // 6
    {27.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 6.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 12.0f, 52, 4095, 23.0f, 11.0f, 6.0f, 6.0f, 3.0f, 10.0f, 12.0f, true, true, true, false}, // 7
    {29.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 5.0f, 0.5f, 0.0f, 8.0f, 1.0f, 60.0f, 4.0f, 1.25f, 0.75f, 0.0f, 16.0f, 52, 4095, 25.0f, 13.0f, 8.0f, 8.0f, 3.0f, 10.0f, 16.0f, true, true, true, false}, // 8
    {33.0f, -0.05f, 0.0f, 0.0f, 0.15f, 0.0f, 14.0f, 5.0f, 0.5f, 0.0f, 10.0f, 1.0f, 70.0f, 4.0f, 1.25f, 0.75f, 0.0f, 20.0f, 52, 4095, 29.0f, 15.0f, 10.0f, 10.0f, 3.0f, 10.0f, 20.0f, true, true, true, true}, // 9
    {32.0f, 0.04f, 0.2f, 0.0f, 0.0f, 1.0f, 16.0f, 5.0f, 0.5f, 7.75f, 5.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 0.0f, 110.0f, 45, 50, 28.0f, 12.0f, 7.0f, 5.0f, 4.0f, 10.0f, 10.0f, true, true, true, true}, // 10
    {34.5f, 0.04f, 0.2f, 0.0f, 0.0f, 1.0f, 16.0f, 5.0f, 0.5f, 10.25f, 7.5f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 0.0f, 115.0f, 44, 49, 30.5f, 14.5f, 9.5f, 7.5f, 4.0f, 10.0f, 15.0f, true, true, true, true}, // 11
    {39.0f, 0.04f, 0.2f, 0.0f, 0.0f, 1.0f, 18.0f, 5.0f, 0.5f, 12.75f, 10.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 0.0f, 120.0f, 42, 47, 35.0f, 17.0f, 12.0f, 10.0f, 4.0f, 10.0f, 20.0f, true, true, true, true}, // 12
    {26.0f, -0.03f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 0.0f, 0.0f, 0.0f, 10.0f, 1.0f, 70.0f, 4.0f, 1.25f, 0.75f, 0.0f, 20.0f, 52, 4095, 22.0f, 10.0f, 10.0f, 10.0f, 4.0f, 10.0f, 20.0f, true, true, false, false}, // 13
    {40.0f, 0.0f, 0.2f, 0.0f, 0.0f, 1.0f, 18.0f, 5.0f, 0.5f, 13.75f, 11.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 1.0f, 0.0f, 4095, 4095, 36.0f, 18.0f, 13.0f, 11.0f, 4.0f, 10.0f, 22.0f, false, true, false, false}, // 14
    {28.0f, 0.0f, 0.0f, 0.0f, 0.0f, 1.0f, 12.0f, 0.0f, 0.0f, 12.75f, 10.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 0.0f, 120.0f, 45, 50, 24.0f, 12.0f, 12.0f, 10.0f, 4.0f, 10.0f, 20.0f, true, true, false, false}, // 15
    {26.0f, -0.03f, 0.0f, 0.0f, 0.15f, 0.0f, 12.0f, 0.0f, 0.0f, 0.0f, 10.0f, 1.0f, 70.0f, 4.0f, 1.25f, 0.75f, 0.0f, 20.0f, 52, 4095, 22.0f, 10.0f, 10.0f, 10.0f, 4.0f, 10.0f, 20.0f, true, true, false, false}, // 16
    {40.0f, 0.0f, 0.2f, 0.0f, 0.0f, 1.0f, 18.0f, 5.0f, 0.5f, 13.75f, 11.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 1.0f, 0.0f, 4095, 4095, 36.0f, 18.0f, 13.0f, 11.0f, 4.0f, 10.0f, 22.0f, false, false, false, false}, // 17
    {54.0f, 0.03f, 0.2f, 0.0f, 0.0f, 1.0f, 18.0f, 5.0f, 0.5f, 27.75f, 25.0f, 0.0f, 0.0f, 4.0f, 1.25f, 0.75f, 0.0f, 150.0f, 43, 48, 50.0f, 32.0f, 27.0f, 25.0f, 4.0f, 10.0f, 50.0f, true, true, true, true}, // 18
};

struct Chain
{
    struct Link
    {
        uint32_t line;
        bool forward;
    };
    std::vector<Link> links;
    uint32_t centre = 0;
    std::vector<Vec2f> points;
    uint32_t firstCentrePoint = 0; // index of the first / last point of the centre line
    uint32_t lastCentrePoint = 0;
    float total = 0.0f, centreStart = 0.0f, centreEnd = 0.0f;
};

Vec2f Outward(const RoadNetwork& net, uint32_t line, bool atEnd)
{
    const RoadNetwork::Polyline& p = net.Line(line);
    const Vec2f a = net.Point(p, atEnd ? p.count - 1u : 0u);
    const Vec2f b = net.Point(p, atEnd ? p.count - 2u : 1u);
    Vec2f d = {b.x - a.x, b.y - a.y};
    const float len2 = d.x * d.x + d.y * d.y;
    if (len2 > 1e-6f)
    {
        const float inv = 1.0f / std::sqrt(len2);
        d.x *= inv;
        d.y *= inv;
    }
    return d;
}

// Which end of `line` lies on the node at `at`.
bool EndAt(const RoadNetwork& net, uint32_t line, const Vec2f& at)
{
    const Vec2f a = net.Point(net.Line(line), 0u);
    return !(a.x == at.x && a.y == at.y);
}

// The two polylines that form the through road at a node (0x006F6DF0); false when there is none.
bool ThroughRoad(const RoadNetwork& net, uint32_t line, bool atEnd, uint32_t* outA, uint32_t* outB)
{
    std::vector<uint32_t> node;
    net.AtNode(line, atEnd, &node);
    float best = 0.0f;
    int64_t leader = -1;
    for (uint32_t i : node)
    {
        const RoadNetwork::Polyline& p = net.Line(i);
        const RoadTypeParams& t = RoadType(p.type);
        if (t.routable && p.separate == 0u && best < t.rank)
        {
            leader = i;
            best = t.rank;
        }
    }
    if (leader < 0)
        return false;
    std::vector<uint32_t> same;
    for (uint32_t i : node)
        if (RoadType(net.Line(i).type).rank == best)
            same.push_back(i);
    if (same.size() < 2u)
        return false;
    *outA = same[0];
    *outB = same[1];
    if (same.size() == 2u)
        return true;
    const RoadNetwork::Polyline& self = net.Line(line);
    const Vec2f at = net.Point(self, atEnd ? self.count - 1u : 0u);
    std::vector<Vec2f> dirs;
    for (uint32_t i : same)
        dirs.push_back(Outward(net, i, i == line ? atEnd : EndAt(net, i, at)));
    float lowest = 100000.0f;
    for (size_t i = 0; i < same.size(); ++i)
    {
        for (size_t j = i + 1; j < same.size(); ++j)
        {
            const float dot = dirs[i].x * dirs[j].x + dirs[i].y * dirs[j].y;
            if (dot < lowest)
            {
                lowest = dot;
                *outA = same[i];
                *outB = same[j];
            }
        }
    }
    return true;
}

// Follows the through road beyond both ends until the smoothing reach is covered (0x006F66F0).
void ExtendChain(const RoadNetwork& net, uint32_t line, float margin, Chain* chain)
{
    const RoadTypeParams& type = RoadType(net.Line(line).type);
    const float reach = type.smoothLength * type.smoothCount + margin;
    std::vector<Chain::Link> side[2];
    for (int32_t dir = 0; dir < 2; ++dir)
    {
        uint32_t current = line;
        bool atEnd = dir == 1;
        float covered = 0.0f;
        for (int32_t step = 0; step <= 0x13; ++step)
        {
            uint32_t a, b;
            if (!ThroughRoad(net, current, atEnd, &a, &b) || (current != a && current != b))
                break;
            const uint32_t next = current == a ? b : a;
            if (next == line)
                break;
            const RoadNetwork::Polyline& c = net.Line(current);
            const Vec2f at = net.Point(c, atEnd ? c.count - 1u : 0u);
            const bool entersAtEnd = EndAt(net, next, at);
            side[dir].push_back({next, dir == 0 ? entersAtEnd : !entersAtEnd});
            atEnd = !entersAtEnd;
            current = next;
            covered += net.RawLength(net.Line(next));
            if (covered >= reach)
                break;
        }
    }
    chain->links.assign(side[0].rbegin(), side[0].rend());
    chain->centre = static_cast<uint32_t>(chain->links.size());
    chain->links.push_back({line, true});
    chain->links.insert(chain->links.end(), side[1].begin(), side[1].end());
}

void CollectPoints(const RoadNetwork& net, Chain* chain)
{
    for (uint32_t i = 0; i < chain->links.size(); ++i)
    {
        const Chain::Link& link = chain->links[i];
        const RoadNetwork::Polyline& p = net.Line(link.line);
        // The links before the centre leave out their last point, the ones behind it their first.
        const uint32_t first = i > chain->centre ? 1u : 0u;
        const uint32_t count = i == chain->centre ? p.count : p.count - 1u;
        if (i == chain->centre)
            chain->firstCentrePoint = static_cast<uint32_t>(chain->points.size());
        for (uint32_t k = 0; k < count; ++k)
            chain->points.push_back(net.Point(p, link.forward ? first + k : first + count - 1u - k));
        if (i == chain->centre)
            chain->lastCentrePoint = static_cast<uint32_t>(chain->points.size()) - 1u;
    }
}

// Drops points that deviate little from the chord (0x006F7B50).
void Simplify(Chain* chain, float tolerance)
{
    const uint32_t n = static_cast<uint32_t>(chain->points.size());
    if (n < 3u || chain->lastCentrePoint - chain->firstCentrePoint < 3u)
        return;
    const std::vector<Vec2f> src = chain->points;
    const uint32_t first = chain->firstCentrePoint, last = chain->lastCentrePoint;
    std::vector<Vec2f>& out = chain->points;
    out.clear();
    uint32_t lastIndex = last;
    Vec2f kept = {};
    for (uint32_t i = 0; i < n - 2u; ++i)
    {
        if (i <= first)
        {
            kept = src[i];
            out.push_back(kept);
        }
        if (i >= first && i <= last - 2u)
        {
            const Vec2f next = src[i + 1u], after = src[i + 2u];
            const float dx = after.x - kept.x, dz = after.y - kept.y;
            const float len2 = dx * dx + dz * dz;
            bool keep = false;
            if (len2 >= 100.0f)
            {
                const float len = std::sqrt(len2);
                const float off = std::fabs((dx * (next.y - kept.y) - (next.x - kept.x) * dz) / len);
                keep = std::min(1.0f, len * tolerance) < off;
            }
            if (keep)
            {
                kept = next;
                out.push_back(next);
            }
            else
            {
                --lastIndex;
            }
        }
        if (i >= last - 2u)
        {
            kept = src[i + 2u];
            out.push_back(kept);
        }
    }
    chain->lastCentrePoint = lastIndex;
}

// Inserts a point every 20 m (0x006F7690).
void Subdivide(Chain* chain)
{
    const std::vector<Vec2f> src = chain->points;
    std::vector<Vec2f>& out = chain->points;
    out.clear();
    uint32_t first = chain->firstCentrePoint, last = chain->lastCentrePoint;
    for (uint32_t i = 0; i < src.size(); ++i)
    {
        out.push_back(src[i]);
        if (i + 1u >= src.size())
            break;
        const double dx = src[i + 1u].x - src[i].x, dz = src[i + 1u].y - src[i].y;
        const uint32_t extra = static_cast<uint32_t>(std::sqrt(dx * dx + dz * dz) * 0.05f);
        if (i < chain->firstCentrePoint)
            first += extra;
        if (i < chain->lastCentrePoint)
            last += extra;
        for (uint32_t k = 1; k <= extra; ++k)
        {
            const float t = StoreDown(static_cast<double>(k) / (extra + 1u));
            out.push_back({StoreDown(src[i].x + dx * t), StoreDown(src[i].y + dz * t)});
        }
    }
    chain->firstCentrePoint = first;
    chain->lastCentrePoint = last;
}

// One binomial pass, moving no point further than `limit` (0x006D1740).
void Smooth(std::vector<Vec2f>* points, float limit)
{
    if (points->size() <= 3u)
        return;
    Vec2f before = (*points)[0];
    for (size_t i = 1; i + 1u < points->size(); ++i)
    {
        const Vec2f here = (*points)[i], after = (*points)[i + 1u];
        const double mx = (here.x * 2.0 + before.x + after.x) * 0.25 - here.x;
        const double mz = (here.y * 2.0 + before.y + after.y) * 0.25 - here.y;
        const double len2 = mx * mx + mz * mz;
        const double k = len2 > limit * limit ? limit / std::sqrt(len2) : 1.0;
        (*points)[i] = {StoreDown(here.x + mx * k), StoreDown(here.y + mz * k)};
        before = here;
    }
}

float Dist(const Vec2f& a, const Vec2f& b)
{
    const float dx = b.x - a.x, dz = b.y - a.y;
    return std::sqrt(dx * dx + dz * dz);
}

void MeasureChain(Chain* chain)
{
    chain->total = 0.0f;
    for (uint32_t i = 0; i + 1u < chain->points.size(); ++i)
    {
        if (i == chain->firstCentrePoint)
            chain->centreStart = chain->total;
        chain->total += Dist(chain->points[i], chain->points[i + 1u]);
        if (i + 1u == chain->lastCentrePoint)
            chain->centreEnd = chain->total;
    }
}

float SmoothReach(const RoadTypeParams& t) { return std::max(t.smoothLength * t.smoothCount, t.smoothMin); }

// Height of `line` at `distance` from its node (0x006F64B0).
float HeightAlong(const RoadNetwork& net, uint32_t line, bool fromEnd, float distance, BaseHeightSource* base)
{
    const RoadNetwork::Polyline& p = net.Line(line);
    int32_t i = fromEnd ? p.count - 1 : 0;
    const int32_t last = fromEnd ? 0 : p.count - 1;
    const int32_t step = fromEnd ? -1 : 1;
    Vec2f a, b;
    float len;
    for (;;)
    {
        a = net.Point(p, static_cast<uint32_t>(i));
        i += step;
        b = net.Point(p, static_cast<uint32_t>(i));
        len = Dist(a, b);
        if (distance <= len)
            break;
        distance -= len;
        if (i == last)
            break;
    }
    // Beyond the far end retail starts over on the last segment.
    const float t = distance / len;
    return base->BaseHeight(a.x + (b.x - a.x) * t, a.y + (b.y - a.y) * t);
}

// Mean height of the through road around a node (0x006F65C0).
bool NodeHeight(const RoadNetwork& net, uint32_t line, bool atEnd, BaseHeightSource* base, float* height)
{
    uint32_t a, b;
    if (!ThroughRoad(net, line, atEnd, &a, &b))
        return false;
    const RoadNetwork::Polyline& self = net.Line(line);
    const Vec2f at = net.Point(self, atEnd ? self.count - 1u : 0u);
    const int32_t steps = FloorToInt(SmoothReach(RoadType(net.Line(a).type)) * kSampleRate);
    const bool endA = a == line ? atEnd : EndAt(net, a, at), endB = b == line ? atEnd : EndAt(net, b, at);
    float sum = 0.0f;
    for (int32_t i = 0; i < steps; ++i)
    {
        const float d = kSampleStep * (static_cast<float>(i) + 0.5f);
        sum += HeightAlong(net, a, endA, d, base) + HeightAlong(net, b, endB, d, base);
    }
    if (steps <= 0)
        return false;
    *height = sum / static_cast<float>(2 * steps);
    return true;
}

float NodeFlat(const RoadNetwork& net, uint32_t line, bool atEnd)
{
    std::vector<uint32_t> node;
    net.AtNode(line, atEnd, &node);
    float widest = 0.0f;
    for (uint32_t i : node)
        widest = std::max(widest, RoadType(net.Line(i).type).nodeFlat);
    return widest;
}

// Smoothed heights every 2 m along the centre line (0x006F8A00).
std::vector<float> BuildProfile(const RoadNetwork& net, const Chain& chain, BaseHeightSource* base)
{
    const RoadTypeParams& type = RoadType(net.Line(chain.links[chain.centre].line).type);
    const float reach = std::min(SmoothReach(type), chain.total * 0.25f);
    const int32_t reachSamples = FloorToInt(reach * kSampleRate);
    const uint32_t count = static_cast<uint32_t>(FloorToInt(chain.total * kSampleRate) + 3 + reachSamples * 2);
    std::vector<float> raw(count, 0.0f);

    size_t segment = 0;
    float len = Dist(chain.points[0], chain.points[1]);
    Vec2f from = chain.points[0], to = chain.points[1];
    Vec2f dir = {(to.x - from.x), (to.y - from.y)};
    if (len * len > 1e-6f)
        dir = {dir.x / len, dir.y / len};
    float local = -reach, distance = -reach;
    for (uint32_t i = 0; i < count; ++i)
    {
        if (distance >= chain.centreStart - reach - 10.0f && distance <= chain.centreEnd + reach + 10.0f)
            raw[i] = base->BaseHeight(from.x + dir.x * local, from.y + dir.y * local);
        local += kSampleStep;
        distance += kSampleStep;
        if (local > len && segment + 2u < chain.points.size())
        {
            local -= len;
            ++segment;
            from = to;
            to = chain.points[segment + 1u];
            dir = {to.x - from.x, to.y - from.y};
            len = Dist(from, to);
            if (len * len > 1e-6f)
                dir = {dir.x / len, dir.y / len};
        }
    }

    // Level the chain ends to their nodes (0x006F81F0).
    float startHeight, endHeight;
    const Chain::Link& head = chain.links.front();
    const Chain::Link& tail = chain.links.back();
    if (!NodeHeight(net, head.line, !head.forward, base, &startHeight))
        startHeight = base->BaseHeight(chain.points.front().x, chain.points.front().y);
    if (!NodeHeight(net, tail.line, tail.forward, base, &endHeight))
        endHeight = base->BaseHeight(chain.points.back().x, chain.points.back().y);
    const float third = chain.total * 0.33f;
    const float flat0 = NodeFlat(net, head.line, !head.forward), flat1 = NodeFlat(net, tail.line, tail.forward);
    const float hold0 = std::min(std::min(1.0f, flat0) * reach + flat0, third);
    const float hold1 = std::min(std::min(1.0f, flat1) * reach + flat1, third);
    const float blend = std::max(std::min(std::max(reach, 50.0f), chain.total - (hold0 + hold1)), 0.001f);
    for (uint32_t i = 0; i < count; ++i)
    {
        const float d = -reach + kSampleStep * static_cast<float>(i);
        const float a = SmoothS(Clamp01(1.0f - (d - hold0) / blend));
        const float b = SmoothS(Clamp01(1.0f - ((chain.total - d) - hold1) / blend));
        const float straight = Lerp(startHeight, endHeight, Clamp01((d - reach) / chain.total));
        const float v = Lerp(raw[i], straight, type.straightProfile);
        raw[i] = Lerp(Lerp(v, startHeight, a), endHeight, b);
    }

    // Weighted moving average (0x006F85C0).
    const float centreLength = chain.centreEnd - chain.centreStart;
    const int32_t first = FloorToInt(chain.centreStart * kSampleRate);
    const int32_t outCount = FloorToInt(centreLength * kSampleRate) + 3;
    std::vector<float> weights(static_cast<size_t>(reachSamples * 2 + 1));
    float weightSum = 0.0f;
    for (int32_t i = 0; i <= reachSamples * 2; ++i)
    {
        const float f = static_cast<float>(1 + reachSamples - std::abs(reachSamples - i)) /
                        static_cast<float>(reachSamples + 1);
        weights[static_cast<size_t>(i)] = (2.0f - f) * f;
        weightSum += weights[static_cast<size_t>(i)];
    }
    std::vector<float> profile(static_cast<size_t>(outCount));
    for (int32_t j = 0; j < outCount; ++j)
    {
        float sum = 0.0f;
        for (int32_t i = 0; i <= reachSamples * 2; ++i)
        {
            const size_t k = std::min(static_cast<size_t>(first + j + i), raw.size() - 1u);
            sum += raw[k] * weights[static_cast<size_t>(i)];
        }
        profile[static_cast<size_t>(j)] = sum / weightSum;
        if (type.waveHeight != 0.0f && type.waveLength != 0.0f)
        {
            const float d = chain.centreStart + kSampleStep * static_cast<float>(j);
            const float p = d * 6.28f / type.waveLength;
            profile[static_cast<size_t>(j)] +=
                (std::sin(p) + std::sin(p * 0.390933f) + std::sin(p * 1.839735f)) * 0.33f * type.waveHeight * 0.5f;
        }
    }
    return profile;
}

RoadSegment MakeSegment(uint32_t line, uint32_t type, const Vec2f& a, const Vec2f& b)
{
    RoadSegment s = {};
    s.polyline = line;
    s.type = static_cast<uint8_t>(type);
    s.x0 = a.x;
    s.z0 = a.y;
    s.x1 = b.x;
    s.z1 = b.y;
    const double dx = b.x - a.x, dz = b.y - a.y;
    const double length = std::sqrt(static_cast<double>(StoreDown(dx * dx + dz * dz)));
    s.length = StoreDown(length);
    if (length > 0.0)
    {
        s.dirX = StoreDown(dx * (1.0 / length));
        s.dirZ = StoreDown(dz * (1.0 / length));
    }
    s.perpOffset = StoreDown(static_cast<double>(s.dirZ) * a.x - static_cast<double>(s.dirX) * a.y);
    const Vec2f along = s.DirPerLength();
    s.alongOffset = StoreDown(static_cast<double>(along.x) * a.x + static_cast<double>(along.y) * a.y);
    s.width0 = s.width1 = 1.0f;
    return s;
}

int32_t SignedByte(float v) { return static_cast<int8_t>(static_cast<uint8_t>(FloorToInt(v) & 0xFF)); }

float Bend(const RoadSegment& s, const Vec2f& tangent, float sign)
{
    const float along = s.dirX * tangent.x + s.dirZ * tangent.y;
    float side = s.dirZ * tangent.x - s.dirX * tangent.y;
    const float m = std::max(std::fabs(side), along);
    if (m > 1e-6f)
        side *= 0.3333333f / m;
    return static_cast<float>(SignedByte(side * sign * 3.0f * 120.0f + 0.5f)) / 120.0f;
}

int32_t Bank(const RoadSegment& s, const Vec2f& chord, float sign)
{
    const float len2 = chord.x * chord.x + chord.y * chord.y;
    float f = 0.0f;
    if (len2 > 1e-6f)
        f = std::clamp((chord.x * s.dirZ - chord.y * s.dirX) * sign / len2, -0.05f, 0.05f);
    return SignedByte(f * 500.0f + 0.5f);
}

void StoreHeights(RoadPath* path, RoadSegment* s, const float* src, size_t available)
{
    const int32_t count = FloorToInt(s->length * kSampleRate) + 2;
    const int32_t base = FloorToInt(src[0]);
    s->firstSample = static_cast<uint32_t>(path->heights.size());
    path->heights.push_back(static_cast<int16_t>(base));
    for (int32_t i = 0; i < count; ++i)
    {
        const float v = src[std::min(static_cast<size_t>(i), available - 1u)];
        path->heights.push_back(static_cast<int16_t>(
            std::clamp(FloorToInt((v - static_cast<float>(base)) * 100.0f + 0.5f), -32768, 32767)));
    }
}

// Distance from the chain end at which a crossing through road takes over, or a negative value.
bool CrossesThroughRoad(const RoadNetwork& net, uint32_t line, bool atEnd, float* half)
{
    *half = 10.0f;
    if (RoadType(net.Line(line).type).keepsOwnJunction > 0.0f)
        return false;
    uint32_t a, b;
    if (!ThroughRoad(net, line, atEnd, &a, &b) || a == line || b == line)
        return false;
    *half = RoadType(net.Line(a).type).roadHalf;
    return true;
}

// Polylines outside the routed network follow their own averaged ground (0x006F9150 / 0x006FDA10).
void BuildSeparatePath(const RoadNetwork& net, uint32_t line, BaseHeightSource* base, RoadPath* path)
{
    const RoadNetwork::Polyline& p = net.Line(line);
    const RoadTypeParams& type = RoadType(p.type);
    float distance = 0.0f;
    std::vector<Vec2f> pts;
    for (uint32_t i = 0; i < p.count; ++i)
        pts.push_back(net.Point(p, i));
    for (uint32_t i = 0; i + 1u < pts.size(); ++i)
    {
        RoadSegment s = MakeSegment(line, p.type, pts[i], pts[i + 1u]);
        const Vec2f before = i > 0u ? pts[i - 1u] : pts[i];
        const uint32_t afterIndex = i + 2u < pts.size() - 1u ? i + 2u : i + 1u;
        s.bend0 = Bend(s, {pts[i + 1u].x - before.x, pts[i + 1u].y - before.y}, -1.0f);
        s.bend1 = Bend(s, {pts[afterIndex].x - pts[i].x, pts[afterIndex].y - pts[i].y}, 1.0f);
        s.distance = static_cast<float>(FloorToInt(distance * 10.0f + 0.5f)) * 0.1f;
        s.openEnds = false;
        const float reach = std::min(SmoothReach(type), s.length * 0.25f);
        const int32_t n = FloorToInt(s.length * kSampleRate) + 2, window = FloorToInt(reach * kSampleRate) * 2;
        std::vector<float> raw(static_cast<size_t>(n + window)), mean(static_cast<size_t>(n));
        for (int32_t k = 0; k < n + window; ++k)
        {
            const float d = -reach + kSampleStep * static_cast<float>(k);
            raw[static_cast<size_t>(k)] = base->BaseHeight(s.x0 + s.dirX * d, s.z0 + s.dirZ * d);
        }
        for (int32_t k = 0; k < n; ++k)
        {
            float sum = 0.0f;
            for (int32_t w = 0; w <= window && k + w < n + window; ++w)
                sum += raw[static_cast<size_t>(k + w)];
            mean[static_cast<size_t>(k)] = sum / static_cast<float>(window + 1);
        }
        StoreHeights(path, &s, mean.data(), mean.size());
        path->segments.push_back(s);
        distance += s.length;
    }
}

} // namespace

const RoadTypeParams& RoadType(uint32_t type) { return kRoadTypes[type < kRoadTypeCount ? type : 0u]; }

float RoadSegment::Distance(float x, float z, float* along, float* side) const
{
    const float t = (length > 0.0f ? (dirX * x + dirZ * z) / length : 0.0f) - alongOffset;
    *along = t;
    *side = dirZ * x - dirX * z - perpOffset;
    if (t > 0.0f && t <= 1.0f)
        return std::fabs(*side);
    const float dx = x - (t <= 0.0f ? x0 : x1), dz = z - (t <= 0.0f ? z0 : z1);
    return std::sqrt(dx * dx + dz * dz);
}

float RoadPath::ProfileHeight(const RoadSegment& s, float along) const
{
    const float samples = kSampleRate * s.length;
    float beyond = 0.0f;
    if (along < 0.0f)
    {
        beyond = along * samples;
        along = 0.0f;
    }
    else if (along > 1.0f)
    {
        beyond = (along - 1.0f) * samples;
        along = 1.0f;
    }
    const float at = along * samples;
    const int32_t i = FloorToInt(at);
    const int16_t* h = heights.data() + s.firstSample;
    const float a = static_cast<float>(h[1 + i]) * 0.01f, b = static_cast<float>(h[2 + i]) * 0.01f;
    return static_cast<float>(h[0]) + a + (b - a) * (at - static_cast<float>(i) + beyond);
}

bool RoadNetwork::Parse(const uint8_t* data, size_t size)
{
    m_points.clear();
    m_polylines.clear();
    m_cellOffsets.clear();
    m_cellEntries.clear();
    if (data == nullptr || size < 20u)
        return false;
    const uint32_t lines = data[0] | (data[1] << 8) | (data[2] << 16) | (static_cast<uint32_t>(data[3]) << 24);
    size_t pos = 20u, points = 0u;
    for (uint32_t i = 0; i < lines; ++i)
    {
        if (pos + 3u > size)
            return false;
        const uint32_t count = data[pos + 1u] | (data[pos + 2u] << 8);
        points += count;
        pos += 3u + 5u * count;
        if (pos > size)
            return false;
    }
    // Every point is decoded once: a level of the map has two million of them.
    m_points.resize(points * 3u);
    if (m_points.size() >= kBigBlockBytes)
        LogBigBlock("road points", m_points.data(), m_points.size());
    m_polylines.reserve(lines);
    std::vector<int32_t> xz;
    struct Cells
    {
        uint16_t x0, z0, x1, z1;
    };
    std::vector<Cells> cells; // of the area lookup, per polyline
    cells.reserve(lines);
    constexpr float kCell = kFuelContinentSpanMeters / static_cast<float>(kGridDim);
    const float half = kFuelContinentSpanMeters * 0.5f;
    const int32_t top = static_cast<int32_t>(kGridDim) - 1;
    const auto cellOf = [&](float v) { return static_cast<uint16_t>(std::clamp(FloorToInt((v + half) / kCell), 0, top)); };
    m_cellOffsets.assign(kGridDim * kGridDim + 1u, 0u);
    m_minX = m_minZ = 1e9f;
    m_maxX = m_maxZ = -1e9f;
    uint8_t* packed = m_points.data();
    pos = 20u;
    for (uint32_t i = 0; i < lines; ++i)
    {
        const uint8_t head = data[pos];
        const uint32_t count = data[pos + 1u] | (data[pos + 2u] << 8);
        pos += 3u;
        xz.resize(count * 2u);
        int32_t* to = xz.data();
        for (uint32_t k = 0; k < count; ++k, pos += 5u)
        {
            const uint8_t* b = data + pos;
            uint32_t word;
            memcpy(&word, b, sizeof(word));
            const int32_t hi = static_cast<int32_t>(__builtin_bswap32(word)); // the map is big-endian, both machines are not
            const int32_t lo = static_cast<int32_t>(((static_cast<uint32_t>(hi) << 8) | b[4]) << 12);
            const int32_t x = hi >> 12, z = lo >> 12;
            if (to != xz.data() && to[-2] == x && to[-1] == z)
                continue;
            *to++ = x;
            *to++ = z;
        }
        const size_t kept = static_cast<size_t>(to - xz.data()) / 2u;
        Polyline p = {};
        p.firstPoint = static_cast<uint32_t>(static_cast<size_t>(packed - m_points.data()) / 3u);
        p.type = head & 0x7Fu;
        p.separate = head >> 7;
        p.count = static_cast<uint16_t>(kept);
        if (p.count < 2u || p.type >= kRoadTypeCount)
            continue;
        int32_t minX = xz[0], minZ = xz[1];
        for (size_t k = 2; k < kept * 2u; k += 2u)
        {
            minX = std::min(minX, xz[k]);
            minZ = std::min(minZ, xz[k + 1u]);
        }
        p.baseX = static_cast<int16_t>(minX >> 3);
        p.baseZ = static_cast<int16_t>(minZ >> 3);
        // The bounds of the points as they are stored, in quarter metres
        int32_t lowX = INT32_MAX, lowZ = INT32_MAX, highX = INT32_MIN, highZ = INT32_MIN;
        for (size_t k = 0; k < kept * 2u; k += 2u)
        {
            const uint32_t v = (static_cast<uint32_t>(xz[k] - p.baseX * 8) << 12) +
                               static_cast<uint32_t>(xz[k + 1u] - p.baseZ * 8);
            *packed++ = static_cast<uint8_t>(v >> 16);
            *packed++ = static_cast<uint8_t>(v >> 8);
            *packed++ = static_cast<uint8_t>(v);
            const int32_t sx = static_cast<int32_t>((v >> 12) & 0xFFFu) + p.baseX * 8;
            const int32_t sz = static_cast<int32_t>(v & 0xFFFu) + p.baseZ * 8;
            lowX = std::min(lowX, sx), highX = std::max(highX, sx);
            lowZ = std::min(lowZ, sz), highZ = std::max(highZ, sz);
        }
        m_polylines.push_back(p);
        // Area lookup: every cell the bounding box touches.
        const float x0 = static_cast<float>(lowX) * 0.25f, z0 = static_cast<float>(lowZ) * 0.25f;
        const float x1 = static_cast<float>(highX) * 0.25f, z1 = static_cast<float>(highZ) * 0.25f;
        m_minX = std::min(m_minX, std::floor(x0 * 0.5f) * 2.0f);
        m_minZ = std::min(m_minZ, std::floor(z0 * 0.5f) * 2.0f);
        m_maxX = std::max(m_maxX, std::ceil(x1 * 0.5f) * 2.0f);
        m_maxZ = std::max(m_maxZ, std::ceil(z1 * 0.5f) * 2.0f);
        const Cells c = {cellOf(x0), cellOf(z0), cellOf(x1), cellOf(z1)};
        cells.push_back(c);
        for (uint32_t z = c.z0; z <= c.z1; ++z)
            for (uint32_t x = c.x0; x <= c.x1; ++x)
                ++m_cellOffsets[static_cast<size_t>(z) * kGridDim + x + 1u];
    }
    m_points.resize(static_cast<size_t>(packed - m_points.data()));
    for (size_t i = 1; i < m_cellOffsets.size(); ++i)
        m_cellOffsets[i] += m_cellOffsets[i - 1u];
    m_cellEntries.resize(m_cellOffsets.back());
    std::vector<uint32_t> cursor(m_cellOffsets.begin(), m_cellOffsets.end() - 1);
    for (uint32_t i = 0; i < m_polylines.size(); ++i)
    {
        const Cells c = cells[i];
        for (uint32_t z = c.z0; z <= c.z1; ++z)
            for (uint32_t x = c.x0; x <= c.x1; ++x)
                m_cellEntries[cursor[static_cast<size_t>(z) * kGridDim + x]++] = i;
    }
    return true;
}

void RoadNetwork::PointQuarter(const Polyline& line, uint32_t index, int32_t* x, int32_t* z) const
{
    const uint8_t* b = m_points.data() + (line.firstPoint + index) * 3u;
    const uint32_t v = (static_cast<uint32_t>(b[0]) << 16) | (static_cast<uint32_t>(b[1]) << 8) | b[2];
    *x = static_cast<int32_t>(v >> 12) + line.baseX * 8;
    *z = static_cast<int32_t>(v & 0xFFFu) + line.baseZ * 8;
}

Vec2f RoadNetwork::Point(const Polyline& line, uint32_t index) const
{
    int32_t x, z;
    PointQuarter(line, index, &x, &z);
    return {static_cast<float>(x) * 0.25f, static_cast<float>(z) * 0.25f};
}

float RoadNetwork::RawLength(const Polyline& line) const
{
    float sum = 0.0f;
    for (uint32_t i = 0; i + 1u < line.count; ++i)
        sum += Dist(Point(line, i), Point(line, i + 1u));
    return sum;
}

void RoadNetwork::Bounds(const Polyline& line, float* minX, float* minZ, float* maxX, float* maxZ) const
{
    *minX = *minZ = 1e9f;
    *maxX = *maxZ = -1e9f;
    for (uint32_t i = 0; i < line.count; ++i)
    {
        const Vec2f v = Point(line, i);
        *minX = std::min(*minX, v.x);
        *maxX = std::max(*maxX, v.x);
        *minZ = std::min(*minZ, v.y);
        *maxZ = std::max(*maxZ, v.y);
    }
}

void RoadNetwork::RetailCells(float minX, float minZ, float maxX, float maxZ, int32_t* cells) const
{
    constexpr int32_t top = static_cast<int32_t>(kGridDim) - 1; // The same count of cells, over the roads only
    constexpr float n = static_cast<float>(kGridDim);
    const float perX = n / (m_maxX - m_minX), perZ = n / (m_maxZ - m_minZ);
    cells[0] = std::max(static_cast<int32_t>((minX - m_minX) * perX), 0);
    cells[1] = std::max(static_cast<int32_t>((minZ - m_minZ) * perZ), 0);
    cells[2] = std::min(static_cast<int32_t>((maxX - m_minX) * perX), top);
    cells[3] = std::min(static_cast<int32_t>((maxZ - m_minZ) * perZ), top);
}

void RoadNetwork::Query(float minX, float minZ, float maxX, float maxZ, std::vector<uint32_t>* out) const
{
    out->clear();
    if (m_cellOffsets.empty())
        return;
    constexpr float kCell = kFuelContinentSpanMeters / static_cast<float>(kGridDim);
    const float half = kFuelContinentSpanMeters * 0.5f;
    const int32_t top = static_cast<int32_t>(kGridDim) - 1;
    const int32_t x0 = std::clamp(FloorToInt((minX + half) / kCell), 0, top);
    const int32_t x1 = std::clamp(FloorToInt((maxX + half) / kCell), 0, top);
    const int32_t z0 = std::clamp(FloorToInt((minZ + half) / kCell), 0, top);
    const int32_t z1 = std::clamp(FloorToInt((maxZ + half) / kCell), 0, top);
    for (int32_t z = z0; z <= z1; ++z)
    {
        for (int32_t x = x0; x <= x1; ++x)
        {
            const size_t cell = static_cast<size_t>(z) * kGridDim + static_cast<size_t>(x);
            for (uint32_t e = m_cellOffsets[cell]; e < m_cellOffsets[cell + 1u]; ++e)
            {
                const Polyline& p = m_polylines[m_cellEntries[e]];
                float lx, lz, hx, hz;
                Bounds(p, &lx, &lz, &hx, &hz);
                if (lx <= maxX && hx >= minX && lz <= maxZ && hz >= minZ)
                    out->push_back(m_cellEntries[e]);
            }
        }
    }
    std::sort(out->begin(), out->end());
    out->erase(std::unique(out->begin(), out->end()), out->end());
}

void RoadNetwork::AtNode(uint32_t line, bool atEnd, std::vector<uint32_t>* out) const
{
    out->clear();
    int32_t nx, nz;
    PointQuarter(m_polylines[line], atEnd ? m_polylines[line].count - 1u : 0u, &nx, &nz);
    constexpr float kCell = kFuelContinentSpanMeters / static_cast<float>(kGridDim);
    const float half = kFuelContinentSpanMeters * 0.5f;
    const int32_t top = static_cast<int32_t>(kGridDim) - 1;
    const int32_t cx = std::clamp(FloorToInt((static_cast<float>(nx) * 0.25f + half) / kCell), 0, top);
    const int32_t cz = std::clamp(FloorToInt((static_cast<float>(nz) * 0.25f + half) / kCell), 0, top);
    const size_t cell = static_cast<size_t>(cz) * kGridDim + static_cast<size_t>(cx);
    for (uint32_t e = m_cellOffsets[cell]; e < m_cellOffsets[cell + 1u]; ++e)
    {
        const uint32_t i = m_cellEntries[e];
        const Polyline& p = m_polylines[i];
        for (uint32_t end : {0u, p.count - 1u})
        {
            int32_t x, z;
            PointQuarter(p, end, &x, &z);
            if (x == nx && z == nz)
                out->push_back(i);
        }
    }
}

namespace
{
void BuildChain(const RoadNetwork& net, uint32_t line, float margin, Chain* chain)
{
    ExtendChain(net, line, margin, chain);
    CollectPoints(net, chain);
    Simplify(chain, 0.1f);
    Subdivide(chain);
    Smooth(&chain->points, 2.0f);
    Simplify(chain, 0.025f);
}
} // namespace

std::vector<Vec2f> RoadCentreLine(const RoadNetwork& net, uint32_t line)
{
    Chain chain;
    BuildChain(net, line, 100.0f, &chain);
    return {chain.points.begin() + chain.firstCentrePoint, chain.points.begin() + chain.lastCentrePoint + 1};
}

std::vector<Vec2f> OffsetLine(const std::vector<Vec2f>& points, float offset)
{
    std::vector<Vec2f> out(points.size());
    for (size_t i = 0; i < points.size(); ++i)
    {
        const Vec2f &a = points[i > 0u ? i - 1u : 0u], &b = points[std::min(i + 1u, points.size() - 1u)];
        const float nx = a.y - b.y, nz = b.x - a.x, len = std::max(std::sqrt(nx * nx + nz * nz), 0.001f);
        out[i] = {points[i].x + nx * offset / len, points[i].y + nz * offset / len};
    }
    return out;
}

std::shared_ptr<RoadPath> BuildRoadPath(const RoadNetwork& net, uint32_t line, BaseHeightSource* base)
{
    auto path = std::make_shared<RoadPath>();
    const RoadNetwork::Polyline& polyline = net.Line(line);
    const RoadTypeParams& type = RoadType(polyline.type);
    if (polyline.separate != 0u)
    {
        BuildSeparatePath(net, line, base, path.get());
        return path;
    }

    Chain chain;
    BuildChain(net, line, 200.0f, &chain);
    MeasureChain(&chain);
    const float length = chain.centreEnd - chain.centreStart;
    if (chain.total < 0.001f)
        return path;
    const std::vector<float> profile = BuildProfile(net, chain, base);

    float half0 = 10.0f, half1 = 10.0f;
    const bool cross0 = chain.centre == 0u && CrossesThroughRoad(net, line, false, &half0);
    const bool cross1 = chain.centre + 1u == chain.links.size() && CrossesThroughRoad(net, line, true, &half1);
    const float fade = std::max(type.roadHalf * 0.5f, 5.0f);
    std::vector<float> splits;
    if ((cross1 ? fade + half1 : 0.0f) + (cross0 ? fade + half0 : 0.0f) < length)
    {
        if (cross0)
        {
            splits.push_back(half0);
            splits.push_back(half0 + fade);
        }
        if (cross1)
        {
            const float d = (length - half1) - fade;
            if (splits.empty() || splits.back() < d)
            {
                splits.push_back(d);
                splits.push_back(length - half1);
            }
        }
    }
    const auto junction = [&](float d)
    {
        const float a = Clamp01(std::fabs(d - half0) / type.roadHalf);
        const float b = Clamp01(std::fabs(length - d - half1) / type.roadHalf);
        return Clamp01((cross1 ? 1.0f - b : 0.0f) + (cross0 ? 1.0f - a : 0.0f));
    };
    const float maxBankWidth = StoreDown(3.0 / type.smoothLength);

    const std::vector<Vec2f>& pts = chain.points;
    float distance = 0.0f;
    size_t nextSplit = 0;
    Vec2f from = pts[chain.firstCentrePoint];
    for (uint32_t i = chain.firstCentrePoint; i < chain.lastCentrePoint; ++i)
    {
        const Vec2f a = pts[i], b = pts[i + 1u];
        const Vec2f before = i > 0u ? pts[i - 1u] : a;
        // The last inner node keeps the direction of the segment before it, as retail never looks at the end point.
        const Vec2f after = i + 2u < pts.size() - 1u ? pts[i + 2u] : b;
        const Vec2f onward = i == chain.firstCentrePoint || i + 1u < pts.size() - 1u ? b : a;
        const Vec2f chord0 = {onward.x - before.x, onward.y - before.y}, chord1 = {after.x - a.x, after.y - a.y};
        const auto unit = [](Vec2f v)
        {
            const float len2 = v.x * v.x + v.y * v.y;
            const float inv = len2 > 1e-6f ? 1.0f / std::sqrt(len2) : 1.0f;
            return Vec2f{v.x * inv, v.y * inv};
        };
        const Vec2f tangent0 = unit(chord0), tangent1 = unit(chord1);
        const auto emit = [&](const Vec2f& to, float endDistance)
        {
            RoadSegment s = MakeSegment(line, polyline.type, from, to);
            const int32_t first = FloorToInt(kSampleRate * distance);
            s.distance = static_cast<float>(FloorToInt((distance + chain.centreStart) * 10.0f + 0.5f) & 0xFFFF) * 0.1f;
            StoreHeights(path.get(), &s, profile.data() + first, profile.size() - static_cast<size_t>(first));
            s.openEnds = distance >= kFadeMetres
                             ? (distance + s.length <= length - kFadeMetres || chain.centre + 1u != chain.links.size())
                             : chain.centre != 0u;
            s.bend0 = Bend(s, tangent0, -1.0f);
            s.bend1 = Bend(s, tangent1, 1.0f);
            const int32_t bank0 = Bank(s, chord0, 1.0f), bank1 = Bank(s, chord1, -1.0f);
            s.bank0 = static_cast<float>(bank0) * 0.002f;
            s.bank1 = static_cast<float>(bank1) * 0.002f;
            // 0x006F9EDB: half steps are common, so the rounding of the game decides.
            const auto width = [&](float d, int32_t bank)
            {
                const int32_t w = FloorToInt((junction(d) * 0.5f + 1.0f) * 50.0f + 0.5f);
                const float extra = StoreDown(std::abs(bank) * static_cast<double>(0.002f) * 25.0);
                const float steps = StoreDown(
                    (w * static_cast<double>(0.02f) + std::min(extra, maxBankWidth)) * 50.0 + 0.5);
                return static_cast<float>(FloorToInt(steps) & 0xFF) * 0.02f;
            };
            s.width0 = width(distance, bank0);
            distance = endDistance;
            s.width1 = width(distance, bank1);
            path->segments.push_back(s);
            from = to;
        };
        while (nextSplit < splits.size())
        {
            const float at = splits[nextSplit];
            if (at > 0.0f && at <= length)
            {
                const float d = Dist(from, b);
                if (d + distance < at)
                    break;
                const float t = (at - distance) / d;
                emit({from.x + (b.x - from.x) * t, from.y + (b.y - from.y) * t}, at);
            }
            ++nextSplit;
        }
        emit(b, distance + Dist(from, b));
    }
    return path;
}

} // namespace retail_ground
} // namespace fuelgx
