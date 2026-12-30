// The race editor's view of the road network of the loaded world.
#include "fuelgx/menu_editor.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{

class TerrainEditorRoads final : public EditorRoads
{
public:
    explicit TerrainEditorRoads(const WorldTerrain& terrain) : terrain_(terrain), route_(MakeTerrainRouteRoads(terrain)) {}

    const RouteRoads* Route() const override { return route_.get(); }

    void Collect(float x0, float z0, float x1, float z1, uint32_t level, float minStep, size_t maxSegments,
                 std::vector<MapPoint>* points, std::vector<uint32_t>* counts) const override
    {
        points->clear();
        counts->clear();
        if (!terrain_.ground)
            return;
        const retail_ground::RoadNetwork& network = terrain_.ground->World()->roads;
        std::vector<uint32_t> lines;
        network.Query(x0, z0, x1, z1, &lines);
        // The network comes in pieces of some 300 m: joined where they meet, a few segments draw a long way.
        std::vector<uint32_t> shown;
        std::vector<std::pair<uint64_t, uint32_t>> ends; // place, piece
        const auto place = [](float x, float z) {
            return static_cast<uint64_t>(static_cast<uint32_t>(std::lround(x))) << 32 | static_cast<uint32_t>(std::lround(z));
        };
        const auto end = [&](uint32_t index, bool last) {
            const retail_ground::RoadNetwork::Polyline& line = network.Line(index);
            const Vec2f p = network.Point(line, last ? line.count - 1u : 0u);
            return place(p.x, p.y);
        };
        for (uint32_t index : lines)
        {
            if (!EditorRoadShown(network.Line(index).type, level) || network.Line(index).count < 2u)
                continue;
            const uint32_t piece = static_cast<uint32_t>(shown.size());
            shown.push_back(index);
            ends.push_back({end(index, false), piece});
            ends.push_back({end(index, true), piece});
        }
        std::sort(ends.begin(), ends.end());
        std::vector<uint8_t> used(shown.size(), 0u);
        std::vector<MapPoint> chain;
        std::vector<uint32_t> keep;
        size_t segments = 0u;
        for (size_t first = 0u; first < shown.size() && segments < maxSegments; ++first)
        {
            if (used[first])
                continue;
            chain.clear();
            uint32_t piece = static_cast<uint32_t>(first);
            bool backwards = false;
            for (;;)
            {
                used[piece] = 1u;
                const retail_ground::RoadNetwork::Polyline& line = network.Line(shown[piece]);
                for (uint32_t i = chain.empty() ? 0u : 1u; i < line.count; ++i)
                {
                    const Vec2f p = network.Point(line, backwards ? line.count - 1u - i : i);
                    chain.push_back({p.x, p.y});
                }
                const uint64_t at = place(chain.back().x, chain.back().z);
                auto it = std::lower_bound(ends.begin(), ends.end(), std::make_pair(at, 0u));
                while (it != ends.end() && it->first == at && used[it->second])
                    ++it;
                if (it == ends.end() || it->first != at)
                    break;
                piece = it->second;
                backwards = end(shown[piece], false) != at;
            }
            Simplify(chain, minStep, &keep);
            for (uint32_t i : keep)
                points->push_back(chain[i]);
            counts->push_back(static_cast<uint32_t>(keep.size()));
            segments += keep.size() - 1u;
        }
    }

    bool Nearest(MapPoint p, float radius, MapPoint* out) const override
    {
        if (!terrain_.ground)
            return false;
        const retail_ground::RoadNetwork& network = terrain_.ground->World()->roads;
        std::vector<uint32_t> lines;
        network.Query(p.x - radius, p.z - radius, p.x + radius, p.z + radius, &lines);
        float best = radius * radius;
        bool found = false;
        for (uint32_t index : lines)
        {
            const retail_ground::RoadNetwork::Polyline& line = network.Line(index);
            if (!Placeable(line))
                continue;
            Vec2f a = network.Point(line, 0u);
            for (uint32_t i = 1u; i < line.count; ++i)
            {
                const Vec2f b = network.Point(line, i);
                const float ex = b.x - a.x, ez = b.y - a.y, len = ex * ex + ez * ez;
                const float t = len > 0.0f ? std::min(1.0f, std::max(0.0f, ((p.x - a.x) * ex + (p.z - a.y) * ez) / len)) : 0.0f;
                const float x = a.x + ex * t, z = a.y + ez * t;
                const float sq = (x - p.x) * (x - p.x) + (z - p.z) * (z - p.z);
                if (sq <= best)
                {
                    best = sq;
                    *out = {x, z};
                    found = true;
                }
                a = b;
            }
        }
        return found && !AtJunction(network, *out);
    }

private:
    // Any road but a gulch (0x006D19F0).
    static bool Placeable(const retail_ground::RoadNetwork::Polyline& line) { return line.type != 14u && line.count >= 2u; }
    // Within 30 m of a place where three or more routed pieces meet (0x00464AC0).
    static bool AtJunction(const retail_ground::RoadNetwork& network, MapPoint p)
    {
        constexpr float kClear = 30.0f;
        std::vector<uint32_t> lines, met;
        network.Query(p.x - kClear, p.z - kClear, p.x + kClear, p.z + kClear, &lines);
        for (uint32_t index : lines)
        {
            const retail_ground::RoadNetwork::Polyline& line = network.Line(index);
            if (line.separate || line.count < 2u)
                continue;
            for (const bool last : {false, true})
            {
                const Vec2f end = network.Point(line, last ? line.count - 1u : 0u);
                if ((end.x - p.x) * (end.x - p.x) + (end.y - p.z) * (end.y - p.z) >= kClear * kClear)
                    continue;
                network.AtNode(index, last, &met);
                uint32_t others = 0u;
                for (uint32_t other : met)
                    others += other != index && !network.Line(other).separate && network.Line(other).count >= 2u;
                if (others >= 2u)
                    return true;
            }
        }
        return false;
    }
    // The points of `line` that stay within `tolerance` of it (Douglas-Peucker).
    static void Simplify(const std::vector<MapPoint>& line, float tolerance, std::vector<uint32_t>* keep)
    {
        keep->clear();
        keep->push_back(0u);
        std::vector<std::pair<uint32_t, uint32_t>> open = {{0u, static_cast<uint32_t>(line.size() - 1u)}};
        while (!open.empty())
        {
            const uint32_t a = open.back().first, b = open.back().second;
            open.pop_back();
            const float ex = line[b].x - line[a].x, ez = line[b].z - line[a].z, len = ex * ex + ez * ez;
            float worst = tolerance * tolerance;
            uint32_t at = a;
            for (uint32_t i = a + 1u; i < b; ++i)
            {
                const float px = line[i].x - line[a].x, pz = line[i].z - line[a].z;
                const float t = len > 0.0f ? std::min(1.0f, std::max(0.0f, (px * ex + pz * ez) / len)) : 0.0f;
                const float dx = px - ex * t, dz = pz - ez * t, sq = dx * dx + dz * dz;
                if (sq > worst)
                {
                    worst = sq;
                    at = i;
                }
            }
            if (at == a)
                keep->push_back(b);
            else
            { // the first half is done first: the points come out in order
                open.push_back({at, b});
                open.push_back({a, at});
            }
        }
    }

    const WorldTerrain& terrain_;
    std::unique_ptr<RouteRoads> route_;
};

} // namespace

std::shared_ptr<const EditorRoads> MakeTerrainEditorRoads(const WorldTerrain& terrain)
{
    if (!HasRetainedRoadNetwork(terrain))
        return nullptr;
    return std::make_shared<TerrainEditorRoads>(terrain);
}

} // namespace fuelgx
