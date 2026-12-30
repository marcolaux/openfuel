#include "fuelgx/menu_editor.h"

#include <cmath>
#include <cstdint>

namespace fuelgx
{
namespace
{
float Apart(MapPoint a, MapPoint b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.z - b.z) * (a.z - b.z)); }
} // namespace

uint32_t EditorRoadLevel(float viewMeters)
{
    return viewMeters >= 35500.0f ? 4u : viewMeters > 20500.0f ? 3u : viewMeters > 13500.0f ? 2u : viewMeters > 9500.0f ? 1u : 0u;
}

bool EditorRoadShown(uint32_t roadType, uint32_t level)
{
    // Levels below this draw the type, types 0..20.
    constexpr uint8_t kBelow[] = {1, 1, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 4, 1, 1, 1, 1, 4, 4, 4, 1};
    return roadType < sizeof(kBelow) && level < kBelow[roadType];
}

void EditorLength::Clear()
{
    std::vector<Leg>().swap(known_);
    search_.Release();
    search_ = RouteSearch();
    searching_ = false;
}

float EditorLength::Update(const RouteRoads* roads, const std::vector<MapPoint>& points, bool loop, uint32_t pieces)
{
    const size_t legs = points.size() < 2u ? 0u : points.size() - 1u + (loop && points.size() > 2u ? 1u : 0u);
    const auto same = [](MapPoint p, MapPoint q) { return p.x == q.x && p.z == q.z; };
    for (;;)
    {
        float total = 0.0f;
        bool missing = false;
        Leg first = {};
        for (size_t i = 0u; i < legs; ++i)
        {
            const MapPoint a = points[i], b = points[(i + 1u) % points.size()];
            const Leg* found = nullptr;
            for (const Leg& leg : known_)
                if (same(leg.a, a) && same(leg.b, b))
                {
                    found = &leg;
                    break;
                }
            total += found ? found->meters : Apart(a, b);
            if (!found && !missing)
            {
                missing = true;
                first = {a, b, 0.0f};
            }
        }
        if (!missing || !roads || pieces == 0u)
            return total;
        if (!searching_ || !same(first.a, next_.a) || !same(first.b, next_.b))
        {
            next_ = first;
            search_.Start(*roads, {first.a.x, first.a.z}, {first.b.x, first.b.z});
            searching_ = true;
        }
        if (search_.Step(*roads, pieces) != RouteSearch::State::Done)
            return total;
        const std::vector<RouteVec>& way = search_.Route();
        for (size_t i = 1u; i < way.size(); ++i)
            next_.meters += Apart({way[i - 1u].x, way[i - 1u].z}, {way[i].x, way[i].z});
        if (known_.size() >= 3u * kEditorMaxPoints)
            known_.clear(); // legs of points since moved
        known_.push_back(next_);
        search_ = RouteSearch();
        searching_ = false;
        if (pieces != UINT32_MAX)
            pieces = 0u; // one leg at a time
    }
}

int32_t EditorLengthKm(float meters) { return meters > 0.0f ? static_cast<int32_t>((meters + 500.0f) * 0.001f) : 0; }

int32_t EditorLengthMiles(int32_t km) { return static_cast<int32_t>(static_cast<float>(km) * 0.621371f); }

EditorCheck CheckEditorRace(const EditorSession& s, float lengthMeters)
{
    if (EditorLengthKm(lengthMeters) > kEditorMaxKm)
        return EditorCheck::Invalid;
    if (s.points.size() >= 2u)
        return EditorCheck::Valid;
    return s.points.empty() && s.mode == EditorMode::Create ? EditorCheck::Empty : EditorCheck::Invalid;
}

int32_t EditorPointAt(const EditorSession& s, MapPoint p, float radius)
{
    int32_t best = -1;
    float bestApart = radius;
    for (size_t i = 0u; i < s.points.size(); ++i)
        if (Apart(s.points[i], p) <= bestApart)
        {
            bestApart = Apart(s.points[i], p);
            best = static_cast<int32_t>(i);
        }
    return best;
}

bool EditorPlace(EditorSession* s, const EditorRoads* roads, MapPoint cursor, float radius, float hitRadius)
{
    s->full = false;
    if (s->picked >= 0)
        return false;
    s->full = s->points.size() >= kEditorMaxPoints;
    if (s->full)
        return false;
    const int32_t hit = EditorPointAt(*s, cursor, hitRadius);
    MapPoint at = cursor;
    if (hit == 0 && s->points.size() >= 2u)
        at = s->points.front(); // back to the start
    else if (hit >= 0 || (roads && !roads->Nearest(cursor, radius, &at)))
        return false;
    if (!s->points.empty() && Apart(s->points.back(), at) < 1.0f)
        return false; // twice on the same spot
    s->points.push_back(at);
    return true;
}

bool EditorRemove(EditorSession* s, MapPoint cursor, float radius)
{
    if (s->points.empty())
        return false;
    int32_t i = s->picked >= 0 ? s->picked : EditorPointAt(*s, cursor, radius);
    if (i < 0)
        i = static_cast<int32_t>(s->points.size()) - 1;
    s->points.erase(s->points.begin() + i);
    s->picked = -1;
    s->full = false;
    return true;
}

bool EditorSelect(EditorSession* s, const EditorRoads* roads, MapPoint cursor, float radius, float hitRadius)
{
    if (s->picked < 0 || s->picked >= static_cast<int32_t>(s->points.size()))
    {
        s->picked = EditorPointAt(*s, cursor, hitRadius);
        return s->picked >= 0;
    }
    MapPoint at = cursor;
    if (roads && !roads->Nearest(cursor, radius, &at))
        return false; // stays in hand
    s->points[static_cast<size_t>(s->picked)] = at;
    s->picked = -1;
    return true;
}

} // namespace fuelgx
