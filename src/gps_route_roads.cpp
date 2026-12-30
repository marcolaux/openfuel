// The routed road network of the loaded world, for the GPS route.
#include "fuelgx/gps_route.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"

#include <algorithm>
#include <cmath>

namespace fuelgx
{
namespace
{

class TerrainRouteRoads final : public RouteRoads
{
public:
    explicit TerrainRouteRoads(const WorldTerrain& terrain) : terrain_(terrain) {}

    bool Nearest(RouteVec p, float radius, uint32_t* line, uint32_t* segment, RouteVec* on) const override
    {
        const retail_ground::RoadNetwork* network = Network();
        if (!network)
            return false;
        // A small area first: most of the time the road is right there.
        for (float reach = std::min(radius, 80.0f);; reach = std::min(radius, reach * 5.0f))
        {
            network->Query(p.x - reach, p.z - reach, p.x + reach, p.z + reach, &found_);
            float best = reach * reach;
            bool any = false;
            for (uint32_t index : found_)
            {
                const retail_ground::RoadNetwork::Polyline& l = network->Line(index);
                if (l.separate || l.count < 2u)
                    continue;
                Vec2f a = network->Point(l, 0u);
                for (uint32_t i = 1u; i < l.count; ++i)
                {
                    const Vec2f b = network->Point(l, i);
                    const float ex = b.x - a.x, ez = b.y - a.y, sq = ex * ex + ez * ez;
                    float t = sq > 0.0f ? ((p.x - a.x) * ex + (p.z - a.y) * ez) / sq : 0.0f;
                    t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
                    const float x = a.x + ex * t, z = a.y + ez * t;
                    const float d = (x - p.x) * (x - p.x) + (z - p.z) * (z - p.z);
                    if (d <= best)
                    {
                        best = d;
                        any = true;
                        *line = index;
                        *segment = i - 1u;
                        *on = {x, z};
                    }
                    a = b;
                }
            }
            if (any || reach >= radius)
                return any;
        }
    }

    void Points(uint32_t line, std::vector<RouteVec>* out) const override
    {
        out->clear();
        const retail_ground::RoadNetwork* network = Network();
        if (!network || line >= network->LineCount())
            return;
        const retail_ground::RoadNetwork::Polyline& l = network->Line(line);
        for (uint32_t i = 0u; i < l.count; ++i)
        {
            const Vec2f p = network->Point(l, i);
            out->push_back({p.x, p.y});
        }
    }

    void AtEnd(uint32_t line, bool atLast, std::vector<uint32_t>* out) const override
    {
        out->clear();
        const retail_ground::RoadNetwork* network = Network();
        if (!network)
            return;
        network->AtNode(line, atLast, &found_);
        for (uint32_t index : found_)
            if (index != line && !network->Line(index).separate && network->Line(index).count >= 2u)
                out->push_back(index);
    }

    bool Passable(RouteVec a, RouteVec b) const override // 0x004A1F30
    {
        // Rivers only near the vehicle and where they are loaded: elsewhere the question makes the land around the point (up to
        // 65 ms on the Mac)
        constexpr float kStep = 10.0f, kClimb = 10.0f, kWet = 0.3f, kRivers = 100.0f;
        const float length = std::sqrt((b.x - a.x) * (b.x - a.x) + (b.z - a.z) * (b.z - a.z));
        float before = 0.0f;
        if (!SampleMarkerHeight(terrain_, a.x, a.z, &before))
            return true;
        float step = kStep, climb = kClimb;
        uint32_t tested = 0u;
        for (float at = step; at < length; at += step)
        {
            const float x = a.x + (b.x - a.x) * at / length, z = a.z + (b.z - a.z) * at / length;
            float y = before, water = 0.0f;
            SampleMarkerHeight(terrain_, x, z, &y);
            if (y - before > climb || ((at > kRivers ? SampleTerrainWater(terrain_, x, z, &water, true) : SampleMarkerWater(terrain_, x, z, &water)) &&
                                     water > y + kWet))
                return false;
            before = y;
            if (++tested % 50u == 0u)
                step *= 3.0f, climb *= 3.0f;
        }
        return true;
    }

private:
    const retail_ground::RoadNetwork* Network() const
    {
        return terrain_.ground ? &terrain_.ground->World()->roads : nullptr;
    }

    const WorldTerrain& terrain_;
    mutable std::vector<uint32_t> found_;
};

} // namespace

std::unique_ptr<RouteRoads> MakeTerrainRouteRoads(const WorldTerrain& terrain)
{
    return std::make_unique<TerrainRouteRoads>(terrain);
}

} // namespace fuelgx
