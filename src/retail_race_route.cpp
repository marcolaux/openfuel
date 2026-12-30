#include "retail_race_route.h"

#include <algorithm>
#include <cmath>
#include <queue>
#include <unordered_map>

namespace fuelgx
{

namespace
{

using retail_ground::BaseHeightSource;
using retail_ground::RoadNetwork;
using Line = RoadNetwork::Polyline;

constexpr float kStraightHalfWidth = 30.0f; // 0x009DBF90
constexpr float kRoadReach = 10.0f;         // A gate further from every road is reached in a straight line
constexpr float kSnapReach = 1000.0f;
constexpr uint32_t kMaxLines = 10000u;      // Of one search
constexpr uint32_t kRiver = 14u;            // Never driven
constexpr float kNever = 1.0e30f;
constexpr float kBlockedCost = 1.0e6f;      // Of a line that is closed, whatever its length

constexpr uint32_t kShortCut = 3u;

// Cost of a metre by type for races (0x004EF600 with the tables at 0x00A02DC8 and, without short cuts, 0x00A02DE8).
constexpr float kMetreCost[retail_ground::kRoadTypeCount] = {
    0.2f,        0.2f,        0.1f,        1.0f / 15.0f, 1.0f / 0.9f, 1.0f / 0.9f, 1.0f,
    1.0f,        1.0f / 1.3f, 1.0f / 1.3f, 1.0f / 1.3f,  1.0f / 1.5f, 1.0f / 1.5f, 1.0f / 1.3f,
    1.0e6f,      1.0f / 1.5f, 1.0f / 1.3f, 1.0f / 1.5f,  1.0f / 1.5f};

float Distance(const Vec2f& a, const Vec2f& b)
{
    const float dx = a.x - b.x, dz = a.y - b.y;
    return std::sqrt(dx * dx + dz * dz);
}

struct Place
{
    uint32_t line = 0u;
    uint32_t segment = 0u;
    Vec2f point = {0.0f, 0.0f};
    float distance = kNever;
};

bool FindRoad(const RoadNetwork& roads, const Vec2f& at, float reach, Place* out) // 0x006D19F0
{
    std::vector<uint32_t> near;
    out->distance = kNever;
    // The nearest road is usually close: widen the search only if it is not
    for (float r = std::min(reach, 60.0f);; r = reach)
    {
        roads.Query(at.x - r, at.y - r, at.x + r, at.y + r, &near);
        for (uint32_t i : near)
        {
            const Line& line = roads.Line(i);
            if (line.type == kRiver)
                continue;
            Vec2f a = roads.Point(line, 0u);
            for (uint32_t k = 0; k + 1u < line.count; ++k)
            {
                const Vec2f b = roads.Point(line, k + 1u);
                const float dx = b.x - a.x, dz = b.y - a.y;
                const float len2 = dx * dx + dz * dz;
                const float t = len2 > 0.0f
                    ? std::clamp(((at.x - a.x) * dx + (at.y - a.y) * dz) / len2, 0.0f, 1.0f) : 0.0f;
                const Vec2f p = {a.x + dx * t, a.y + dz * t};
                const float d = Distance(p, at);
                if (d < out->distance)
                    *out = {i, k, p, d};
                a = b;
            }
        }
        if (out->distance < r)
            return true;
        if (r >= reach)
            return false;
    }
}

// Cost of one straight piece: length and type, more uphill (0x004EF590).
float PieceCost(BaseHeightSource* ground, uint32_t type, const Vec2f& a, float heightA, const Vec2f& b, float heightB)
{
    const float length = Distance(a, b);
    if (length < 1.0e-3f)
        return 0.0f;
    float slope = 1.0f;
    const float climb = (heightB - heightA) / length;
    if (ground && climb >= 0.05f)
        slope = climb < 0.15f ? 1.25f : 1.5f;
    return length * slope * kMetreCost[type];
}

struct Search
{
    const RoadNetwork& roads;
    BaseHeightSource* ground;
    const std::vector<uint32_t>& blocked;
    bool shortCuts;

    bool Blocked(uint32_t line) const
    {
        return (!shortCuts && roads.Line(line).type == kShortCut) ||
               std::binary_search(blocked.begin(), blocked.end(), line);
    }

    float Height(const Vec2f& p) { return ground ? ground->BaseHeight(p.x, p.y) : 0.0f; }

    float LineCost(uint32_t index, bool forward)
    {
        if (Blocked(index))
            return kBlockedCost;
        const Line& line = roads.Line(index);
        float cost = 0.0f;
        Vec2f a = roads.Point(line, forward ? 0u : line.count - 1u);
        float heightA = Height(a);
        for (uint32_t k = 1; k < line.count; ++k)
        {
            const Vec2f b = roads.Point(line, forward ? k : line.count - 1u - k);
            const float heightB = Height(b);
            cost += PieceCost(ground, line.type, a, heightA, b, heightB);
            a = b;
            heightA = heightB;
        }
        return cost;
    }

    // From the point before the place to an end of its line, or from there to it (0x006D7E90)
    float PartCost(const Place& place, bool toEnd, bool leaving)
    {
        const Line& line = roads.Line(place.line);
        if (!toEnd && place.segment == 0u)
            return 0.0f;
        if (Blocked(place.line))
            return kBlockedCost;
        float cost = 0.0f;
        Vec2f a = roads.Point(line, place.segment);
        float heightA = Height(a);
        const int step = toEnd ? 1 : -1;
        for (int k = static_cast<int>(place.segment) + step; k >= 0 && k < line.count; k += step)
        {
            const Vec2f b = roads.Point(line, static_cast<uint32_t>(k));
            const float heightB = Height(b);
            cost += leaving ? PieceCost(ground, line.type, a, heightA, b, heightB)
                            : PieceCost(ground, line.type, b, heightB, a, heightA);
            a = b;
            heightA = heightB;
        }
        return cost;
    }
};

void AppendPoint(std::vector<RaceRoutePoint>* out, const Vec2f& p, float halfWidth, bool onRoad)
{
    if (!out->empty() && std::fabs(out->back().x - p.x) + std::fabs(out->back().z - p.y) < 0.05f)
    {
        out->back().halfWidth = std::min(out->back().halfWidth, halfWidth);
        return;
    }
    out->push_back({p.x, p.y, halfWidth, onRoad});
}

} // namespace

int RoadTypeAt(const RoadNetwork& roads, float x, float z)
{
    constexpr float kReach = 30.0f;
    Place place;
    if (!FindRoad(roads, {x, z}, kReach, &place) || place.distance > retail_ground::RoadType(roads.Line(place.line).type).roadHalf)
        return -1;
    return static_cast<int>(roads.Line(place.line).type);
}

float RaceGateHalfWidth(const RoadNetwork& roads, float x, float z)
{
    Place place;
    float half = 0.0f;
    if (FindRoad(roads, {x, z}, kSnapReach, &place))
    {
        const uint32_t type = roads.Line(place.line).type;
        if (type == 18u)
            half = 16.0f;
        else if (place.distance <= 2.0f)
        {
            const bool narrow = type != 6u && type != 9u && type != 12u && type != 15u && type != 16u && type != 17u;
            half = narrow ? retail_ground::RoadType(type).hardHalf : retail_ground::RoadType(type).flatHalf;
        }
    }
    return half > 0.0f ? std::max(8.0f, half + 2.0f) : 10.0f;
}

std::vector<uint32_t> BlockedRoadLines(const RoadNetwork& roads, const std::vector<Vec2f>& at)
{
    constexpr float kReach = 10.0f;
    std::vector<uint32_t> lines;
    Place place;
    for (const Vec2f& p : at)
        if (FindRoad(roads, p, kReach, &place) && place.distance > 0.0f)
            lines.push_back(place.line);
    std::sort(lines.begin(), lines.end());
    lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
    return lines;
}

bool AppendRaceRouteLeg(const RoadNetwork& roads, BaseHeightSource* ground, const Vec2f& from, const Vec2f& to,
                        std::vector<RaceRoutePoint>* out, std::vector<uint32_t>* lines,
                        const std::vector<uint32_t>& blocked, bool shortCuts, Vec2f* arrival)
{
    if (arrival)
        *arrival = {0.0f, 0.0f};
    if (lines)
        lines->clear();
    const auto straight = [&]
    {
        AppendPoint(out, from, kStraightHalfWidth, false);
        const int steps = std::max(1, static_cast<int>(Distance(from, to) / 10.0f));
        for (int i = 1; i <= steps; ++i)
        {
            const float t = static_cast<float>(i) / static_cast<float>(steps);
            AppendPoint(out, {from.x + (to.x - from.x) * t, from.y + (to.y - from.y) * t}, kStraightHalfWidth, false);
        }
        return false;
    };
    Place start, goal;
    if (!FindRoad(roads, from, kRoadReach, &start) || !FindRoad(roads, to, kRoadReach, &goal))
        return straight();

    // The way as lines and the direction each is driven in
    struct Step
    {
        uint32_t line;
        bool forward;
    };
    std::vector<Step> way;
    if (start.line == goal.line)
    {
        const Vec2f a = roads.Point(roads.Line(start.line), start.segment);
        const bool forward = start.segment != goal.segment ? start.segment < goal.segment
                                                           : Distance(a, start.point) <= Distance(a, goal.point);
        way.push_back({start.line, forward});
    }
    else // 0x006D7F90
    {
        Search search = {roads, ground, blocked, shortCuts};
        // A state is a line driven to its end. key = line * 2 + forward
        struct State
        {
            float cost = kNever;
            uint32_t before = UINT32_MAX;
        };
        std::unordered_map<uint32_t, State> states;
        using Entry = std::pair<float, std::pair<float, uint32_t>>; // Estimate, cost, state
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> open;
        const float goalCost[2] = {search.PartCost(goal, true, false), search.PartCost(goal, false, false)};
        float best = kNever;
        uint32_t bestBefore = UINT32_MAX;
        bool bestForward = false;
        const auto add = [&](uint32_t line, bool forward, float cost, uint32_t before)
        {
            const uint32_t key = line * 2u + (forward ? 1u : 0u);
            State& state = states[key];
            if (cost >= state.cost)
                return;
            const Line& l = roads.Line(line);
            const float estimate = cost + Distance(roads.Point(l, forward ? l.count - 1u : 0u), goal.point);
            if (estimate >= best)
                return;
            state = {cost, before};
            open.push({estimate, {cost, key}});
        };
        add(start.line, true, search.PartCost(start, true, true), UINT32_MAX);
        add(start.line, false, search.PartCost(start, false, true), UINT32_MAX);
        std::vector<uint32_t> next;
        std::unordered_map<uint32_t, float> lineCosts;
        uint32_t expanded = 0u;
        while (!open.empty() && expanded < kMaxLines)
        {
            const Entry entry = open.top();
            open.pop();
            if (entry.first >= best)
                break;
            const uint32_t key = entry.second.second;
            if (entry.second.first > states[key].cost)
                continue;
            ++expanded;
            const uint32_t line = key >> 1;
            const bool forward = (key & 1u) != 0u;
            const Line& l = roads.Line(line);
            const Vec2f node = roads.Point(l, forward ? l.count - 1u : 0u);
            roads.AtNode(line, forward, &next);
            for (uint32_t n : next)
            {
                const Line& nl = roads.Line(n);
                if (n == line || nl.type == kRiver)
                    continue;
                const Vec2f first = roads.Point(nl, 0u);
                const bool nextForward = first.x == node.x && first.y == node.y;
                if (n == goal.line)
                {
                    const float cost = entry.second.first + goalCost[nextForward ? 1 : 0];
                    if (cost < best)
                    {
                        best = cost;
                        bestBefore = key;
                        bestForward = nextForward;
                    }
                    continue;
                }
                const uint32_t nextKey = n * 2u + (nextForward ? 1u : 0u);
                auto known = lineCosts.find(nextKey);
                if (known == lineCosts.end())
                    known = lineCosts.emplace(nextKey, search.LineCost(n, nextForward)).first;
                add(n, nextForward, entry.second.first + known->second, key);
            }
        }
        if (bestBefore == UINT32_MAX)
            return straight();
        way.push_back({goal.line, bestForward});
        for (uint32_t key = bestBefore; key != UINT32_MAX; key = states[key].before)
            way.push_back({key >> 1, (key & 1u) != 0u});
        std::reverse(way.begin(), way.end());
    }

    float half = retail_ground::RoadType(roads.Line(start.line).type).roadHalf;
    AppendPoint(out, from, half, true);
    AppendPoint(out, start.point, half, true);
    for (size_t i = 0; i < way.size(); ++i)
    {
        const Line& line = roads.Line(way[i].line);
        const bool forward = way[i].forward;
        half = retail_ground::RoadType(line.type).roadHalf;
        int first = forward ? 0 : line.count - 1, last = forward ? line.count - 1 : 0;
        if (i == 0u)
            first = static_cast<int>(start.segment) + (forward ? 1 : 0);
        if (i + 1u == way.size())
            last = static_cast<int>(goal.segment) + (forward ? 0 : 1);
        for (int k = first; forward ? k <= last : k >= last; k += forward ? 1 : -1)
            AppendPoint(out, roads.Point(line, static_cast<uint32_t>(k)), half, true);
        if (lines)
            lines->push_back(way[i].line);
    }
    AppendPoint(out, goal.point, half, true);
    AppendPoint(out, to, half, true);
    if (arrival)
    {
        const Line& line = roads.Line(goal.line);
        const Vec2f a = roads.Point(line, goal.segment), b = roads.Point(line, goal.segment + 1u);
        const float sign = way.back().forward ? 1.0f : -1.0f;
        *arrival = {(b.x - a.x) * sign, (b.y - a.y) * sign};
    }
    return true;
}

namespace
{

constexpr float kJoinedSq = 0.01f;     // 0x0099614C
constexpr float kBesideGate = 5.0f;    // Reach of a gate line beyond the gate, 0x009DBF8C
constexpr float kNextCurve = 0.3f;     // 0x009DBFA4
constexpr float kAcrossTrack = 200.0f; // 0x00996370
constexpr size_t kMaxTrackPieces = 32; // From gate to gate

Vec2f OnMap(const Vec3f& p)
{
    return {p.x, p.z};
}

bool Joined(const Vec3f& a, const Vec3f& b)
{
    const float dx = a.x - b.x, dy = a.y - b.y, dz = a.z - b.z;
    return dx * dx + dy * dy + dz * dz < kJoinedSq;
}

// Where the line a-b meets c-d.
bool LinesMeet(const Vec2f& a, const Vec2f& b, const Vec2f& c, const Vec2f& d, Vec2f* out)
{
    const float abx = b.x - a.x, abz = b.y - a.y, cdx = d.x - c.x, cdz = d.y - c.y;
    const float across = abx * cdz - abz * cdx;
    if (std::fabs(across) < 1.0e-6f)
        return false;
    const float t = ((c.x - a.x) * cdz - (c.y - a.y) * cdx) / across;
    const float u = ((c.x - a.x) * abz - (c.y - a.y) * abx) / across;
    if (t < 0.0f || t > 1.0f || u < 0.0f || u > 1.0f)
        return false;
    *out = {a.x + abx * t, a.y + abz * t};
    return true;
}

Vec2f NearestOn(const std::vector<Vec2f>& curve, const Vec2f& at) // 0x00625900
{
    Vec2f best = curve[0];
    float bestDistance = Distance(best, at);
    for (size_t i = 1u; i < curve.size(); ++i)
    {
        const Vec2f &a = curve[i - 1u], &b = curve[i];
        const float dx = b.x - a.x, dz = b.y - a.y, length = dx * dx + dz * dz;
        const float t = length > 0.0f ? std::min(1.0f, std::max(0.0f, ((at.x - a.x) * dx + (at.y - a.y) * dz) / length)) : 0.0f;
        const Vec2f p = {a.x + dx * t, a.y + dz * t};
        const float distance = Distance(p, at);
        if (distance < bestDistance)
        {
            bestDistance = distance;
            best = p;
        }
    }
    return best;
}

} // namespace

bool RaceTrack::Cross(const RaceRouteGate& gate, float halfWidth, bool known, Crossing out[kCurveCount]) const // 0x00625400
{
    // From right to left the gate line crosses a border, the middle and the other border
    const float reach = halfWidth + kBesideGate, rightX = -gate.dirZ, rightZ = gate.dirX;
    Vec2f from = {gate.x + rightX * reach, gate.z + rightZ * reach};
    const Vec2f to = {gate.x - rightX * reach, gate.z - rightZ * reach};
    for (int curve = kRight; curve < kCurveCount; ++curve)
    {
        Crossing& c = out[curve];
        c.piece = -1;
        float nearest = kNever;
        for (size_t i = 0u; i < pieces_.size(); ++i)
        {
            if (known && !(curves_[i] & (1u << curve)))
                continue;
            for (int k = 0; k < 8; ++k)
            {
                const Vec2f a = OnMap(pieces_[i].samples[k]), b = OnMap(pieces_[i].samples[k + 1]);
                Vec2f p;
                if (!LinesMeet(a, b, from, to, &p) || Distance(p, from) >= nearest)
                    continue;
                nearest = Distance(p, from);
                c.piece = static_cast<int>(i);
                c.sample = k;
                c.point = p;
                c.forward = (b.x - a.x) * gate.dirX + (b.y - a.y) * gate.dirZ >= 0.0f; // 0x006253B0
            }
        }
        if (c.piece < 0)
            return false;
        from = {c.point.x - rightX * kNextCurve, c.point.y - rightZ * kNextCurve};
    }
    return true;
}

bool RaceTrack::Build(const std::vector<RaceTrackPiece>& pieces, const RaceRouteGate& start, float halfWidth)
{
    pieces_ = pieces;
    curves_.assign(pieces.size(), 0u);
    Crossing crossings[kCurveCount];
    if (!Cross(start, halfWidth, false, crossings))
    {
        pieces_.clear();
        return false;
    }
    std::vector<size_t> open;
    for (int curve = kRight; curve < kCurveCount; ++curve) // 0x00625FD0
    {
        const uint8_t bit = static_cast<uint8_t>(1u << curve);
        open.assign(1u, static_cast<size_t>(crossings[curve].piece));
        curves_[open[0]] |= bit;
        while (!open.empty())
        {
            const RaceTrackPiece& at = pieces_[open.back()];
            open.pop_back();
            for (size_t i = 0u; i < pieces_.size(); ++i)
            {
                const RaceTrackPiece& p = pieces_[i];
                if ((curves_[i] & bit) || !(Joined(at.samples[0], p.samples[0]) || Joined(at.samples[0], p.samples[8]) ||
                                            Joined(at.samples[8], p.samples[0]) || Joined(at.samples[8], p.samples[8])))
                    continue;
                curves_[i] |= bit;
                open.push_back(i);
            }
        }
    }
    return true;
}

bool RaceTrack::Follow(Curve curve, const Crossing& from, const Crossing& to, std::vector<Vec2f>* out) const // 0x006256F0
{
    out->assign(1u, from.point);
    size_t piece = static_cast<size_t>(from.piece);
    int sample = from.sample;
    bool forward = from.forward;
    for (size_t count = 0u; count < kMaxTrackPieces; ++count)
    {
        const RaceTrackPiece& at = pieces_[piece];
        const bool last = static_cast<int>(piece) == to.piece;
        for (int k = sample; forward ? k < 8 : k >= 0; k += forward ? 1 : -1)
        {
            if (last && k == to.sample)
            {
                out->push_back(to.point);
                return true;
            }
            out->push_back(OnMap(at.samples[forward ? k + 1 : k]));
        }
        if (last)
            return false;
        const Vec3f end = at.samples[forward ? 8 : 0];
        size_t next = 0u;
        for (; next < pieces_.size(); ++next)
        {
            if (next == piece || !(curves_[next] & (1u << curve)))
                continue;
            if (Joined(pieces_[next].samples[0], end))
            {
                forward = true;
                break;
            }
            if (Joined(pieces_[next].samples[8], end))
            {
                forward = false;
                break;
            }
        }
        if (next == pieces_.size())
            return false;
        piece = next;
        sample = forward ? 0 : 7;
    }
    return false;
}

bool RaceTrack::AppendLeg(const RaceRouteGate& from, const RaceRouteGate& to, float halfWidth, float spacing,
                          std::vector<RaceRoutePoint>* out) const // 0x006255D0, 0x00626A30
{
    Crossing start[kCurveCount], end[kCurveCount];
    std::vector<Vec2f> curves[kCurveCount];
    if (pieces_.empty() || !Cross(from, halfWidth, true, start) || !Cross(to, halfWidth, true, end))
        return false;
    for (int c = kRight; c < kCurveCount; ++c)
        if (!Follow(static_cast<Curve>(c), start[c], end[c], &curves[c]))
            return false;

    // The middle at even distances (0x00626400)
    const std::vector<Vec2f>& middle = curves[kMiddle];
    std::vector<Vec2f> points(1u, middle[0]);
    float next = spacing;
    for (size_t i = 1u; i < middle.size(); ++i)
    {
        const float length = Distance(middle[i - 1u], middle[i]);
        for (; next <= length; next += spacing)
        {
            const float t = next / length;
            points.push_back({middle[i - 1u].x + (middle[i].x - middle[i - 1u].x) * t,
                              middle[i - 1u].y + (middle[i].y - middle[i - 1u].y) * t});
        }
        next -= length;
    }

    // Each point moves to the middle between the borders, measured across the way. Where that line would cross the one
    // before, the border point stays
    Vec2f right = start[kRight].point, left = start[kLeft].point, lastRight = right, lastLeft = left;
    for (size_t i = 0u; i < points.size(); ++i)
    {
        const Vec2f at = points[i];
        const Vec2f before = points[i > 0u ? i - 1u : 0u], after = points[std::min(i + 1u, points.size() - 1u)];
        const float length = std::max(1.0e-6f, Distance(before, after));
        const float nx = -(after.y - before.y) / length, nz = (after.x - before.x) / length;
        Vec2f unused;
        if (!LinesMeet(at, {at.x + nx * kAcrossTrack, at.y + nz * kAcrossTrack}, lastRight, lastLeft, &unused))
            right = NearestOn(curves[kRight], at);
        if (!LinesMeet(at, {at.x - nx * kAcrossTrack, at.y - nz * kAcrossTrack}, lastRight, lastLeft, &unused))
            left = NearestOn(curves[kLeft], at);
        const float toRight = Distance(at, right), toLeft = Distance(at, left);
        lastRight = {at.x + nx * toRight, at.y + nz * toRight};
        lastLeft = {at.x - nx * toLeft, at.y - nz * toLeft};
        out->push_back({(lastRight.x + lastLeft.x) * 0.5f, (lastRight.y + lastLeft.y) * 0.5f, (toRight + toLeft) * 0.5f, true, true});
    }
    return true;
}

} // namespace fuelgx
