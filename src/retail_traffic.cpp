#include "fuelgx/retail_traffic.h"
#include "fuelgx/retail_noise.h"

#include <algorithm>
#include <cmath>
#include <unordered_map>

#include "retail_ground_roads.h"

namespace fuelgx
{
namespace retail_traffic
{
namespace
{

using retail_ground::RoadNetwork;

constexpr uint32_t kZoneKey = 1u << 30;

bool CarriesTraffic(const RoadNetwork::Polyline& line)
{
    return line.separate == 0u && line.type > 5u && (line.type < 13u || line.type > 15u);
}

Vec2f EndOf(const RoadNetwork& network, uint32_t line, bool last)
{
    const RoadNetwork::Polyline& p = network.Line(line);
    return network.Point(p, last ? p.count - 1u : 0u);
}

bool Same(const Vec2f& a, const Vec2f& b)
{
    return a.x == b.x && a.y == b.y;
}

// The roads that lie within a rectangle, as the original lists them (0x006D3190): by the first cell of its area
// lookup that they share with the rectangle, row by row.
std::vector<uint32_t> LinesWithin(const RoadNetwork& network, Vec2f min, Vec2f max)
{
    std::vector<uint32_t> lines;
    network.Query(min.x, min.y, max.x, max.y, &lines);
    int32_t area[4];
    network.RetailCells(min.x, min.y, max.x, max.y, area);
    struct Entry
    {
        int32_t row, column;
        uint32_t line;
    };
    std::vector<Entry> entries;
    for (const uint32_t line : lines)
    {
        const RoadNetwork::Polyline& p = network.Line(line);
        if (!CarriesTraffic(p))
            continue;
        Vec2f low = network.Point(p, 0u), high = low;
        for (uint32_t i = 1u; i < p.count; ++i)
        {
            const Vec2f v = network.Point(p, i);
            low = {std::min(low.x, v.x), std::min(low.y, v.y)};
            high = {std::max(high.x, v.x), std::max(high.y, v.y)};
        }
        if (low.x < min.x || low.y < min.y || high.x > max.x || high.y > max.y)
            continue;
        int32_t cells[4];
        network.RetailCells(low.x, low.y, high.x, high.y, cells);
        entries.push_back({std::max(cells[1], area[1]), std::max(cells[0], area[0]), line});
    }
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.row != b.row ? a.row < b.row : a.column != b.column ? a.column < b.column : a.line < b.line;
    });
    lines.clear();
    for (const Entry& entry : entries)
        lines.push_back(entry.line);
    return lines;
}

// Depth-first search for the longest way back to the start (0x006DAD40). Like the original it never looks at a
// junction twice, so the result depends on the order of the roads: ascending, from the one it came by.
class Search
{
public:
    Search(const RoadNetwork& network, Vec2f min, Vec2f max) : m_network(network), m_min(min), m_max(max) {}

    int32_t From(uint32_t line)
    {
        m_nodes.clear();
        m_longest = 0.0f;
        m_start = Reach(line, true);
        return Visit(m_start, nullptr, 0.0f);
    }

    void ReadLoop(Loop* out)
    {
        out->legs.clear();
        out->length = 0.0f;
        const Node* node = m_start;
        do
        {
            out->legs.push_back({node->line, node->last, out->length, node->at});
            out->length += m_network.RawLength(m_network.Line(node->line));
            node = Reach(node->line, !node->last);
        } while (node != m_start && out->legs.size() <= m_nodes.size());
    }

private:
    struct Node
    {
        Vec2f at;
        uint32_t line; // By which it was reached
        bool last;     // It is the last point of that line
        bool seen;
        std::vector<std::pair<uint32_t, bool>> ends; // Other ends of the lines that meet here
    };

    Node* Reach(uint32_t line, bool last)
    {
        const Vec2f at = EndOf(m_network, line, last);
        const uint64_t key = (static_cast<uint64_t>(static_cast<uint32_t>(static_cast<int32_t>(at.x * 4.0f))) << 32) |
                             static_cast<uint32_t>(static_cast<int32_t>(at.y * 4.0f));
        return &m_nodes.emplace(key, Node{at, line, last, false, {}}).first->second;
    }

    int32_t Visit(Node* node, const Node* from, float length)
    {
        node->seen = true;
        std::vector<uint32_t> lines;
        m_network.AtNode(node->line, node->last, &lines);
        lines.erase(std::unique(lines.begin(), lines.end()), lines.end());
        int32_t count = 0;
        size_t i = static_cast<size_t>(std::find(lines.begin(), lines.end(), node->line) - lines.begin());
        for (size_t steps = 0u; steps < lines.size(); ++steps)
        {
            i = (i + 1u) % lines.size();
            const uint32_t line = lines[i];
            if (line == node->line) // May have changed below: the way that came back to the start
                break;
            const RoadNetwork::Polyline& road = m_network.Line(line);
            const Vec2f first = EndOf(m_network, line, false), last = EndOf(m_network, line, true);
            if (Same(first, last))
                continue;
            const bool toLast = Same(first, node->at);
            Node* next = Reach(line, toLast);
            if (!CarriesTraffic(road))
                continue;
            if (!next->seen)
            {
                if (next->at.x < m_min.x || next->at.x > m_max.x || next->at.y < m_min.y || next->at.y > m_max.y)
                {
                    next->seen = true;
                    continue;
                }
                const int32_t found = Visit(next, node, length + m_network.RawLength(road));
                if (found == 0)
                    continue;
                count = found + 1;
            }
            else
            {
                if (next != m_start || next == from)
                    continue;
                const float around = length + m_network.RawLength(road);
                if (around <= m_longest)
                    continue;
                m_longest = around;
                count = 1;
            }
            next->line = line;
            next->last = toLast;
        }
        return count;
    }

    const RoadNetwork& m_network;
    Vec2f m_min, m_max;
    std::unordered_map<uint64_t, Node> m_nodes;
    Node* m_start = nullptr;
    float m_longest = 0.0f;
};

float DistanceSq(const Vec2f& a, float x, float z)
{
    return (a.x - x) * (a.x - x) + (a.y - z) * (a.y - z);
}

const Loop::Leg& LegAt(const Loop& loop, float distance)
{
    const auto next = std::upper_bound(loop.legs.begin(), loop.legs.end(), distance,
                                       [](float d, const Loop::Leg& leg) { return d < leg.start; });
    return next == loop.legs.begin() ? *next : *(next - 1);
}

// Quick look by the start of the leg: a car is no further from it than it has driven since.
bool MayBeWithin(const Loop& loop, float distance, const Vec3f& eye, float reach)
{
    const Loop::Leg& leg = LegAt(loop, distance);
    reach += distance - leg.start;
    return DistanceSq(leg.from, eye.x, eye.z) <= reach * reach;
}

} // namespace

bool FindLoop(const RoadNetwork& network, Vec2f min, Vec2f max, Loop* out)
{
    out->legs.clear();
    out->length = 0.0f;
    Search search(network, min, max);
    int32_t best = 0;
    uint32_t start = 0u;
    for (const uint32_t line : LinesWithin(network, min, max))
    {
        const int32_t count = search.From(line);
        if (count > best)
        {
            best = count;
            start = line;
            if (best > 9)
                break;
        }
    }
    if (best <= 2)
        return false;
    search.From(start);
    search.ReadLoop(out);
    return true;
}

bool PointOnLoop(const RoadNetwork& network, const Loop& loop, float distance, LoopPoint* out)
{
    if (loop.legs.empty() || !(loop.length > 0.0f))
        return false;
    distance = std::fmod(distance, loop.length);
    if (distance < 0.0f)
        distance += loop.length;
    const Loop::Leg& leg = LegAt(loop, distance);
    const RoadNetwork::Polyline& line = network.Line(leg.line);
    float left = distance - leg.start;
    Vec2f a = network.Point(line, leg.backwards ? line.count - 1u : 0u);
    for (uint32_t k = 1u; k < line.count; ++k)
    {
        const Vec2f b = network.Point(line, leg.backwards ? line.count - 1u - k : k);
        const float length = std::sqrt(DistanceSq(b, a.x, a.y));
        if (length > 0.0f)
        {
            out->direction = {(b.x - a.x) / length, (b.y - a.y) / length};
            out->at = {a.x + out->direction.x * left, a.y + out->direction.y * left};
        }
        if (left <= length)
            break;
        left -= length;
        a = b;
    }
    out->roadHalf = retail_ground::RoadType(line.type).roadHalf;
    return true;
}

uint32_t CarsOnLoop(const Loop& loop)
{
    const float cars = std::floor(loop.length / kSpeedMps * 0.0283333343f); // 0x009DD46C
    return static_cast<uint32_t>(std::clamp(cars, 1.0f, static_cast<float>(kMaxCarsPerLoop)));
}

void Traffic::Clock::Step(double gameSeconds, float dt)
{
    const double behind = (gameSeconds - seconds) * kSpeedMps;
    switch (state)
    {
    case State::Waiting:
        rate = 1.0f;
        return;
    case State::CatchingUp:
        if (behind < 0.1)
            break;
        if (behind > 10.0 && rate < 1.58823526f)
            rate += dt * 0.1f;
        else if (rate > 1.05f)
            rate -= dt * 0.1f;
        seconds += dt * rate;
        return;
    case State::Unseen:
        if (behind < 0.1)
            break;
        seconds += dt * 3.0f;
        return;
    case State::OnTime:
        rate = 1.0f;
        break;
    }
    state = State::OnTime;
    seconds = gameSeconds;
}

void Traffic::Offer(const RoadNetwork& network, const Round& round, float distance, const Place& place)
{
    // The nearest five (0x005C33F0)
    uint32_t slot = m_placeCount;
    if (m_placeCount == kMaxPlaces)
    {
        slot = 0u;
        for (uint32_t i = 1u; i < kMaxPlaces; ++i)
            if (m_places[i].distanceSq > m_places[slot].distanceSq)
                slot = i;
        if (m_places[slot].distanceSq < place.distanceSq)
            return;
    }
    else
        ++m_placeCount;

    // 0x005C4980: half way between the middle and the right edge of the road
    Place& p = m_places[slot];
    p = place;
    LoopPoint here, ahead;
    PointOnLoop(network, round.loop, distance, &here);
    PointOnLoop(network, round.loop, distance + kLookAheadMeters, &ahead);
    Vec2f forward = {ahead.at.x - here.at.x, ahead.at.y - here.at.y};
    const float length = std::sqrt(forward.x * forward.x + forward.y * forward.y);
    forward = length > 1.0e-3f ? Vec2f{forward.x / length, forward.y / length} : here.direction;
    const float side = std::max(0.5f * here.roadHalf, 1.5f);
    p.at = {here.at.x - forward.y * side, here.at.y + forward.x * side};
    p.ahead = {ahead.at.x - forward.y * side, ahead.at.y + forward.x * side};
}

void Traffic::Step(const RoadNetwork& network, const Vec3f& eye, const Vec3f& view, const Zone* zones,
                   uint32_t zoneCount, float dt, bool searchAll)
{
    m_seconds += dt;
    m_placeCount = 0u;
    bool maySearch = true;
    const auto prepare = [&](Round* round, int32_t x, int32_t z, Vec2f min, Vec2f max) {
        if (round->searched && round->x == x && round->z == z)
            return true;
        *round = Round();
        if (!maySearch)
            return false;
        maySearch = searchAll;
        round->searched = true;
        round->x = x;
        round->z = z;
        round->clock.seconds = m_seconds;
        FindLoop(network, min, max, &round->loop);
        return true;
    };

    // 0x005C36B0: seen within 450 m of the camera and 350 m of the point 225 m ahead of it
    const Vec2f ahead = {eye.x + view.x * 225.0f, eye.z + view.z * 225.0f};
    const int32_t cellX = static_cast<int32_t>(std::floor(eye.x / kCellMeters));
    const int32_t cellZ = static_cast<int32_t>(std::floor(eye.z / kCellMeters));
    for (int32_t z = cellZ - 2; z < cellZ + 2; ++z)
    {
        for (int32_t x = cellX - 2; x < cellX + 2; ++x)
        {
            const int32_t slot = (z & 3) * 4 + (x & 3);
            Round& round = m_cells[slot];
            const Vec2f min = {static_cast<float>(x) * kCellMeters, static_cast<float>(z) * kCellMeters};
            if (!prepare(&round, x, z, min, {min.x + 2.0f * kCellMeters, min.y + 2.0f * kCellMeters}) ||
                round.loop.legs.empty())
                continue;
            if (round.cars == 0u)
                round.cars = CarsOnLoop(round.loop);
            round.clock.Step(m_seconds, dt);
            const double period = round.loop.length / kSpeedMps;
            const double apart = period / round.cars;
            bool seen = false;
            for (uint32_t car = 0u; car < round.cars; ++car)
            {
                const double at = std::fmod(round.clock.seconds + (car + slot / 32.0) * apart, period);
                const float distance = static_cast<float>(at * kSpeedMps);
                if (!MayBeWithin(round.loop, distance, eye, 450.0f))
                    continue;
                LoopPoint point;
                PointOnLoop(network, round.loop, distance, &point);
                Place place;
                place.distanceSq = DistanceSq(point.at, eye.x, eye.z);
                if (place.distanceSq >= 450.0f * 450.0f || DistanceSq(point.at, ahead.x, ahead.y) >= 350.0f * 350.0f)
                    continue;
                place.key = (static_cast<uint32_t>(x + 512) << 14) | (static_cast<uint32_t>(z + 512) << 4) | car;
                place.noise = LoopCarNoise(x, z, car);
                Offer(network, round, distance, place);
                seen = true;
            }
            if (!seen && round.clock.state != Clock::State::OnTime)
                round.clock.state = Clock::State::Unseen;
        }
    }

    // 0x005C4070: the zones within 1000 m of the camera, their vehicle at up to 1000 m
    m_zones.erase(std::remove_if(m_zones.begin(), m_zones.end(),
                                 [&](const Round& round) {
                                     if (static_cast<uint32_t>(round.x) >= zoneCount)
                                         return true;
                                     const Zone& zone = zones[round.x];
                                     return zone.minX > eye.x + 1000.0f || zone.maxX < eye.x - 1000.0f ||
                                            zone.minZ > eye.z + 1000.0f || zone.maxZ < eye.z - 1000.0f;
                                 }),
                  m_zones.end());
    for (uint32_t i = 0u; i < zoneCount; ++i)
    {
        const Zone& zone = zones[i];
        if (zone.minX > eye.x + 1000.0f || zone.maxX < eye.x - 1000.0f || zone.minZ > eye.z + 1000.0f ||
            zone.maxZ < eye.z - 1000.0f)
            continue;
        const int32_t index = static_cast<int32_t>(i);
        auto round = std::find_if(m_zones.begin(), m_zones.end(), [&](const Round& r) { return r.x == index; });
        if (round == m_zones.end())
        {
            if (!maySearch)
                continue;
            round = m_zones.emplace(m_zones.end());
        }
        if (!prepare(&*round, index, 0, {zone.minX, zone.minZ}, {zone.maxX, zone.maxZ}) || round->loop.legs.empty())
            continue;
        round->clock.Step(m_seconds, dt);
        const double period = round->loop.length / kSpeedMps;
        const float distance = static_cast<float>(std::fmod(round->clock.seconds, period) * kSpeedMps);
        LoopPoint point;
        PointOnLoop(network, round->loop, distance, &point);
        Place place;
        place.distanceSq = DistanceSq(point.at, eye.x, eye.z);
        if (place.distanceSq > 1000.0f * 1000.0f)
        {
            if (round->clock.state != Clock::State::OnTime)
                round->clock.state = Clock::State::Unseen;
            continue;
        }
        place.key = kZoneKey | i;
        place.zone = index;
        Offer(network, *round, distance, place);
    }
}

bool Traffic::ZonePlace(const RoadNetwork& network, const Zone& zone, uint32_t index, bool* maySearch, Vec2f* at)
{
    const int32_t wanted = static_cast<int32_t>(index);
    const Round* round = nullptr;
    double seconds = m_seconds;
    for (const Round& r : m_zones)
        if (r.x == wanted && r.searched)
            round = &r, seconds = r.clock.seconds;
    for (const Round& r : m_asked)
        if (!round && r.x == wanted)
            round = &r;
    if (!round)
    {
        if (!*maySearch)
            return false;
        *maySearch = false;
        Round r;
        r.searched = true;
        r.x = wanted;
        FindLoop(network, {zone.minX, zone.minZ}, {zone.maxX, zone.maxZ}, &r.loop);
        m_asked.push_back(std::move(r));
        round = &m_asked.back();
    }
    LoopPoint point;
    if (round->loop.legs.empty() ||
        !PointOnLoop(network, round->loop, static_cast<float>(std::fmod(seconds, round->loop.length / kSpeedMps) * kSpeedMps), &point))
        return false;
    *at = point.at;
    return true;
}

// The original packs the cell into one word, 16 bits for each, and reads them as unsigned numbers.
float LoopCarNoise(int32_t cellX, int32_t cellZ, uint32_t car)
{
    const uint32_t x = (static_cast<uint32_t>(cellX) & 0xFFFFu) + car, z = static_cast<uint32_t>(cellZ) & 0xFFFFu;
    return static_cast<float>(PlaceNoiseByte(x, z)) * kNoiseByteToUnit;
}

void Traffic::ReportVehicle(uint32_t key, bool behind)
{
    Clock* clock = nullptr;
    if ((key & kZoneKey) != 0u)
    {
        for (Round& round : m_zones)
            if (static_cast<uint32_t>(round.x) == (key & ~kZoneKey))
                clock = &round.clock;
    }
    else
    {
        const int32_t x = static_cast<int32_t>(key >> 14) - 512, z = static_cast<int32_t>((key >> 4) & 1023u) - 512;
        Round& round = m_cells[(z & 3) * 4 + (x & 3)];
        if (round.searched && round.x == x && round.z == z)
            clock = &round.clock;
    }
    if (clock == nullptr)
        return;
    if (behind)
        clock->state = Clock::State::Waiting;
    else if (clock->state == Clock::State::Waiting)
        clock->state = Clock::State::CatchingUp;
}

} // namespace retail_traffic
} // namespace fuelgx
