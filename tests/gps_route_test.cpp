// The GPS route: the search over pieces of road, the track of a race and the chevrons over the way.
#include "fuelgx/gps_route.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

namespace
{
int checks = 0, failures = 0;
#define CHECK(x) \
    do \
    { \
        ++checks; \
        if (!(x)) \
        { \
            ++failures; \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); \
        } \
    } while (0)

// A ring of roads around a square of 1000 m, with a second way missing: from the middle of the bottom edge to the middle
// of the top edge leads over one side.
struct SquareRoads final : RouteRoads
{
    std::vector<std::vector<RouteVec>> lines = {
        {{0.0f, 0.0f}, {500.0f, 0.0f}, {1000.0f, 0.0f}},  // bottom
        {{1000.0f, 0.0f}, {1000.0f, 1000.0f}},            // right
        {{0.0f, 1000.0f}, {1000.0f, 1000.0f}},            // top, stored left to right
        {{5000.0f, 5000.0f}, {6000.0f, 5000.0f}},         // an island
    };
    bool Nearest(RouteVec p, float radius, uint32_t* line, uint32_t* segment, RouteVec* on) const override
    {
        float best = radius;
        bool any = false;
        for (uint32_t l = 0u; l < lines.size(); ++l)
            for (uint32_t i = 1u; i < lines[l].size(); ++i)
            {
                const RouteVec a = lines[l][i - 1u], b = lines[l][i];
                const float ex = b.x - a.x, ez = b.z - a.z;
                float t = ((p.x - a.x) * ex + (p.z - a.z) * ez) / (ex * ex + ez * ez);
                t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
                const RouteVec q = {a.x + ex * t, a.z + ez * t};
                const float d = std::hypot(q.x - p.x, q.z - p.z);
                if (d <= best)
                    best = d, any = true, *line = l, *segment = i - 1u, *on = q;
            }
        return any;
    }
    void Points(uint32_t line, std::vector<RouteVec>* out) const override { *out = lines[line]; }
    void AtEnd(uint32_t line, bool atLast, std::vector<uint32_t>* out) const override
    {
        out->clear();
        const RouteVec at = atLast ? lines[line].back() : lines[line].front();
        for (uint32_t l = 0u; l < lines.size(); ++l)
            if (l != line && (std::hypot(lines[l].front().x - at.x, lines[l].front().z - at.z) < 1.0f ||
                              std::hypot(lines[l].back().x - at.x, lines[l].back().z - at.z) < 1.0f))
                out->push_back(l);
    }
    bool wall = false; // nothing passes z = 100
    bool Passable(RouteVec a, RouteVec b) const override { return !wall || (a.z < 100.0f) == (b.z < 100.0f); }
};

bool Has(const std::vector<RouteVec>& route, float x, float z)
{
    for (RouteVec p : route)
        if (std::hypot(p.x - x, p.z - z) < 1.0f)
            return true;
    return false;
}

bool NoJump(const std::vector<RouteVec>& route, float most)
{
    for (size_t i = 1u; i < route.size(); ++i)
        if (std::hypot(route[i].x - route[i - 1u].x, route[i].z - route[i - 1u].z) > most)
            return false;
    return true;
}

// How far the farthest chevron lies from the line, and whether each points along it.
float OffLine(const RouteChevron* c, uint32_t count, const std::vector<Vec3f>& line, bool* along)
{
    float worst = 0.0f;
    *along = true;
    for (uint32_t k = 0u; k < count; ++k)
    {
        float best = 1.0e9f, facing = 0.0f;
        for (size_t i = 1u; i < line.size(); ++i)
        {
            const Vec3f a = line[i - 1u], b = line[i];
            const float ex = b.x - a.x, ez = b.z - a.z, ll = ex * ex + ez * ez;
            float t = ((c[k].at.x - a.x) * ex + (c[k].at.z - a.z) * ez) / ll;
            t = t < 0.0f ? 0.0f : t > 1.0f ? 1.0f : t;
            const float d = std::hypot(a.x + ex * t - c[k].at.x, a.z + ez * t - c[k].at.z);
            if (d < best)
                best = d, facing = (ex * c[k].forward.x + ez * c[k].forward.z) / std::sqrt(ll);
        }
        worst = std::fmax(worst, best);
        *along = *along && facing > 0.9f;
    }
    return worst;
}

// A round track of 200 m radius, three laps, gates at each quarter: the first at 90 degrees, the last at the start line.
void TestRace(SquareRoads& roads)
{
    std::vector<Vec3f> ring;
    std::vector<uint32_t> gates;
    const auto at = [](float degrees) {
        const float a = degrees * 3.14159265f / 180.0f;
        return Vec3f{200.0f * std::sin(a), 0.0f, 2000.0f + 200.0f * std::cos(a)};
    };
    for (int d = 0; d <= 450; d += 5)
    {
        if (d > 0 && d % 90 == 0 && d <= 360)
            gates.push_back(static_cast<uint32_t>(ring.size()));
        ring.push_back(at(static_cast<float>(d)));
    }
    RouteTrack track;
    track.points = ring.data(), track.count = ring.size();
    track.gates = gates.data(), track.gateCount = gates.size();
    track.closed = true;
    const auto ahead = [](float degrees) { // the way a vehicle on the track faces
        const float a = degrees * 3.14159265f / 180.0f;
        return RouteVec{std::cos(a), -std::sin(a)};
    };
    const auto place = [&](float degrees, float outside = 0.0f) {
        const Vec3f p = at(degrees);
        return RouteVec{p.x * (200.0f + outside) / 200.0f, 2000.0f + (p.z - 2000.0f) * (200.0f + outside) / 200.0f};
    };
    const auto Metres = [](const std::vector<RouteVec>& r) {
        float m = 0.0f;
        for (size_t i = 1u; i < r.size(); ++i)
            m += std::hypot(r[i].x - r[i - 1u].x, r[i].z - r[i - 1u].z);
        return m;
    };
    constexpr float kDegree = 400.0f * 3.14159265f / 360.0f; // metres of the track
    RouteChevron c[kRouteChevrons];
    GpsGuide guide;
    bool along = false;

    // Three laps: always along the ring, also across the gates and the start line, and never to a road
    for (int d = 0; d < 3 * 360 - 25; d += 2)
    {
        const RouteTrackPlace now = {static_cast<uint32_t>(d / 90 % 4), static_cast<uint32_t>(d / 360 + 1), 3u};
        guide.UpdateRace(&roads, place(static_cast<float>(d)), track, now, 0.033f);
        const uint32_t count = guide.Chevrons(ahead(static_cast<float>(d)), c);
        const float left = (3.0f * 360.0f - static_cast<float>(d)) * kDegree;
        CHECK(left > 97.0f ? count == kRouteChevrons : count > 0u);
        CHECK(OffLine(c, count, ring, &along) < 4.0f && along);
        CHECK(Metres(guide.Ahead()) < left + 3.0f && Metres(guide.Ahead()) > std::fmin(left - 3.0f, 1490.0f));
    }
    // The last gate of the last lap ends it
    CHECK(std::hypot(guide.Ahead().back().x - at(0.0f).x, guide.Ahead().back().z - at(0.0f).z) < 0.1f);

    // The next gate was missed: back to it, not on along the track
    guide.UpdateRace(nullptr, place(85.0f), track, {0u, 1u, 3u}, 0.033f);
    for (int i = 0; i < 30; ++i)
        guide.UpdateRace(nullptr, place(100.0f), track, {0u, 1u, 3u}, 0.033f);
    CHECK(guide.Ahead().size() == 2u && std::hypot(guide.Ahead()[1].x - at(90.0f).x, guide.Ahead()[1].z - at(90.0f).z) < 0.1f);

    // Beside the track: straight to a point further on, and then along it. A circuit leads to the nearest point.
    guide.Clear();
    for (int i = 0; i < 30; ++i)
        guide.UpdateRace(nullptr, place(20.0f, 60.0f), track, {0u, 1u, 3u}, 0.033f);
    CHECK(guide.Ahead()[1].x > at(25.0f).x && guide.Ahead()[1].x < at(90.0f).x + 0.1f);
    track.curves = true;
    guide.Clear();
    guide.UpdateRace(nullptr, place(20.0f, 60.0f), track, {0u, 1u, 3u}, 0.033f);
    CHECK(std::hypot(guide.Ahead()[1].x - at(20.0f).x, guide.Ahead()[1].z - at(20.0f).z) < 1.0f);

    // The vehicle faces away: the chevrons lead round to the track from where it faces
    track.curves = false;
    guide.Clear();
    guide.UpdateRace(nullptr, place(10.0f), track, {0u, 1u, 3u}, 0.033f);
    CHECK(guide.Chevrons({-ahead(10.0f).z, ahead(10.0f).x}, c) == kRouteChevrons);
    CHECK(c[0].forward.x * ahead(20.0f).x + c[0].forward.z * ahead(20.0f).z > 0.3f && OffLine(c + 6, 1u, ring, &along) < 5.0f && along);

    // A circuit over 200 m away: none
    track.curves = true;
    guide.Clear();
    guide.UpdateRace(nullptr, place(10.0f, 150.0f), track, {0u, 1u, 3u}, 0.6f);
    CHECK(guide.Chevrons({0.0f, -1.0f}, c) == kRouteChevrons);
    guide.UpdateRace(nullptr, place(10.0f, 400.0f), track, {0u, 1u, 3u}, 0.6f);
    CHECK(guide.Chevrons({0.0f, -1.0f}, c) == 0u);

    // On a road beside the track: along the road if that is no long way round to the gate, else back to the track
    const std::vector<Vec3f> cut = {{0.0f, 0.0f, 0.0f}, {500.0f, 0.0f, 130.0f}, {960.0f, 0.0f, 300.0f}, {1000.0f, 0.0f, 1000.0f}};
    const std::vector<uint32_t> finish = {3u};
    RouteTrack across;
    across.points = cut.data(), across.count = cut.size();
    across.gates = finish.data(), across.gateCount = 1u;
    for (const float x : {600.0f, 800.0f})
    {
        guide.Clear();
        for (int i = 0; i < 200; ++i)
            guide.UpdateRace(&roads, {x, 2.0f}, across, {0u, 1u, 1u}, 0.033f);
        CHECK(Has(guide.Ahead(), 1000.0f, 0.0f) == (x > 700.0f) && Has(guide.Ahead(), 1000.0f, 1000.0f));
    }
    // Off the road: to a point further on, unless something is in the way
    guide.Clear();
    guide.UpdateRace(&roads, {400.0f, 40.0f}, across, {0u, 1u, 1u}, 0.033f);
    CHECK(guide.Ahead()[1].x > 410.0f);
    roads.wall = true;
    guide.Clear();
    guide.UpdateRace(&roads, {400.0f, 40.0f}, across, {0u, 1u, 1u}, 0.033f);
    CHECK(guide.Ahead()[1].x < 390.0f);
    roads.wall = false;
}
} // namespace

int main()
{
    SquareRoads roads;
    RouteSearch s;
    s.Start(roads, {400.0f, 10.0f}, {600.0f, 990.0f});
    CHECK(s.state() == RouteSearch::State::Searching);
    for (int i = 0; i < 20 && s.Step(roads, 1u) != RouteSearch::State::Done; ++i)
    {
    }
    CHECK(s.state() == RouteSearch::State::Done);
    std::vector<RouteVec> r = s.Route();
    CHECK(Has(r, 400.0f, 0.0f) && Has(r, 1000.0f, 0.0f) && Has(r, 1000.0f, 1000.0f) && Has(r, 600.0f, 1000.0f));
    CHECK(Has(r, 600.0f, 990.0f) && !Has(r, 0.0f, 0.0f) && NoJump(r, 1001.0f));

    // Back again: every piece is driven the other way.
    s.Start(roads, {600.0f, 990.0f}, {400.0f, 10.0f});
    s.Step(roads, 100u);
    r = s.Route();
    CHECK(s.state() == RouteSearch::State::Done && Has(r, 1000.0f, 1000.0f) && Has(r, 1000.0f, 0.0f) && Has(r, 500.0f, 0.0f));

    // No road leads to the island: as far as the roads go, then straight.
    s.Start(roads, {400.0f, 10.0f}, {5500.0f, 5010.0f});
    s.Step(roads, 100u);
    CHECK(s.state() == RouteSearch::State::Done && Has(s.Route(), 5500.0f, 5010.0f) && Has(s.Route(), 1000.0f, 1000.0f));
    // No road near: straight.
    s.Start(roads, {400.0f, 500.0f}, {-3000.0f, 500.0f});
    CHECK(s.state() == RouteSearch::State::Done && s.Route().size() == 2u);

    GpsGuide guide;
    for (int i = 0; i < 4; ++i)
        guide.Update(&roads, {400.0f, 0.0f}, {600.0f, 1000.0f}, 0.033f);
    RouteChevron c[kRouteChevrons];
    CHECK(guide.Chevrons({1.0f, 0.0f}, c) == kRouteChevrons);
    CHECK(std::fabs(c[0].at.x - 435.0f) < 1.0f && c[0].forward.x > 0.99f && std::fabs(c[1].at.x - 445.0f) < 1.0f);
    // Driven on: the chevrons move with the vehicle, round the corner.
    guide.Update(&roads, {990.0f, 0.0f}, {600.0f, 1000.0f}, 0.033f);
    CHECK(guide.Chevrons({1.0f, 0.0f}, c) == kRouteChevrons && c[6].forward.z > 0.99f);
    // Far off the way: searched again after two seconds, from where the vehicle is.
    for (int i = 0; i < 100; ++i)
        guide.Update(&roads, {0.0f, 900.0f}, {600.0f, 1000.0f}, 0.033f);
    CHECK(Has(guide.Ahead(), 0.0f, 1000.0f) && !Has(guide.Ahead(), 1000.0f, 0.0f));
    guide.Clear();
    CHECK(guide.Ahead().empty());
    // Without roads: the straight line.
    guide.Update(nullptr, {0.0f, 0.0f}, {0.0f, 100.0f}, 0.033f);
    CHECK(guide.Chevrons({0.0f, 1.0f}, c) == kRouteChevrons && c[0].forward.z > 0.99f);

    TestRace(roads);

    std::printf("gps_route_test: %d checks, %d failures\n", checks, failures);
    return failures ? 1 : 0;
}
