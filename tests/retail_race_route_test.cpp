// The way of the computer drivers over a small made-up road network.
#include "retail_race_route.h"

#include <cmath>
#include <cstdio>

using namespace fuelgx;

namespace
{

int g_failures = 0;

void Check(bool ok, const char* what)
{
    if (ok)
        return;
    ++g_failures;
    printf("FAIL %s\n", what);
}

struct Roads
{
    std::vector<uint8_t> data = std::vector<uint8_t>(20u, 0u);

    void Add(uint8_t type, std::initializer_list<Vec2f> points)
    {
        ++data[0];
        data.push_back(type);
        data.push_back(static_cast<uint8_t>(points.size()));
        data.push_back(0u);
        for (const Vec2f& p : points)
        {
            // Two signed 20-bit numbers, quarter metres
            const uint32_t x = static_cast<uint32_t>(static_cast<int32_t>(p.x * 4.0f)) & 0xFFFFFu;
            const uint32_t z = static_cast<uint32_t>(static_cast<int32_t>(p.y * 4.0f)) & 0xFFFFFu;
            const uint64_t v = (static_cast<uint64_t>(x) << 20) | z;
            for (int shift = 32; shift >= 0; shift -= 8)
                data.push_back(static_cast<uint8_t>(v >> shift));
        }
    }
};

struct Hill final : retail_ground::BaseHeightSource
{
    // Only the direct road climbs, by 20 %
    float BaseHeight(float x, float z) override { return std::fabs(z) < 1.0f ? 0.2f * x : 0.0f; }
};

bool Is(const std::vector<uint32_t>& a, std::initializer_list<uint32_t> b) { return a == std::vector<uint32_t>(b); }

RaceTrackPiece Straight(float x0, float x1, float z)
{
    RaceTrackPiece piece;
    for (int k = 0; k < 9; ++k)
        piece.samples[k] = {x0 + (x1 - x0) * static_cast<float>(k) / 8.0f, 0.0f, z};
    return piece;
}

// A straight track 12 m wide with its middle line 2 m off, driven to the east: the right border is at z = 8
void CheckTrack()
{
    std::vector<RaceTrackPiece> pieces;
    for (const float z : {8.0f, 0.0f, -4.0f})
    {
        pieces.push_back(Straight(0.0f, 100.0f, z));
        pieces.push_back(Straight(200.0f, 100.0f, z)); // Stored the other way
        pieces.push_back(Straight(200.0f, 300.0f, z));
    }
    const RaceRouteGate start = {20.0f, 0.0f, 1.0f, 0.0f}, end = {280.0f, 1.0f, 1.0f, 0.0f};
    RaceTrack track;
    std::vector<RaceRoutePoint> way;
    Check(!track.AppendLeg(start, end, 10.0f, 10.0f, &way) && way.empty(), "no track");
    Check(!track.Build(pieces, start, 2.0f), "gate too narrow for the borders");
    Check(track.Build(pieces, start, 10.0f), "track");
    Check(track.AppendLeg(start, end, 10.0f, 10.0f, &way) && way.size() >= 26u && way.size() <= 27u, "leg on the track");
    for (size_t i = 0u; i < way.size(); ++i)
        Check(std::fabs(way[i].x - (20.0f + 10.0f * static_cast<float>(i))) < 0.01f && std::fabs(way[i].z - 2.0f) < 0.01f &&
                  std::fabs(way[i].halfWidth - 6.0f) < 0.01f && way[i].onTrack,
              "middle between the borders");

    const RaceRouteGate back = {280.0f, 0.0f, -1.0f, 0.0f}, home = {20.0f, 0.0f, -1.0f, 0.0f};
    way.clear();
    Check(!track.AppendLeg(back, home, 10.0f, 10.0f, &way) && way.empty(), "against the direction of the start");
    Check(!track.AppendLeg(start, {280.0f, 60.0f, 1.0f, 0.0f}, 10.0f, 10.0f, &way) && way.empty(), "gate beside the track");
}

} // namespace

int main()
{
    Roads made;
    made.Add(8u, {{0.0f, 0.0f}, {100.0f, 0.0f}});                                      // 0
    made.Add(8u, {{100.0f, 0.0f}, {200.0f, 0.0f}, {300.0f, 0.0f}});                    // 1: direct
    made.Add(8u, {{100.0f, 0.0f}, {100.0f, 20.0f}, {300.0f, 20.0f}, {300.0f, 0.0f}});  // 2: 40 m longer
    made.Add(8u, {{400.0f, 0.0f}, {300.0f, 0.0f}});                                    // 3: runs the other way
    made.Add(14u, {{0.0f, 3.0f}, {400.0f, 3.0f}});                                     // 4: river beside it
    made.Add(8u, {{0.0f, 900.0f}, {100.0f, 900.0f}});                                  // 5: not connected
    retail_ground::RoadNetwork roads;
    Check(roads.Parse(made.data.data(), made.data.size()) && roads.LineCount() == 6u, "network");

    std::vector<RaceRoutePoint> way;
    std::vector<uint32_t> lines;
    Check(AppendRaceRouteLeg(roads, nullptr, {20.0f, 2.0f}, {380.0f, 2.0f}, &way, &lines), "leg on roads");
    Check(Is(lines, {0u, 1u, 3u}), "shortest way");
    Check(way.front().x == 20.0f && way.front().z == 2.0f && way.back().x == 380.0f, "both ends");
    for (size_t i = 1u; i < way.size(); ++i)
        Check(way[i].x >= way[i - 1u].x && way[i].onRoad && way[i].halfWidth == retail_ground::RoadType(8u).roadHalf,
              "point on the way");

    Hill hill;
    way.clear();
    AppendRaceRouteLeg(roads, &hill, {20.0f, 0.0f}, {380.0f, 0.0f}, &way, &lines);
    Check(Is(lines, {0u, 2u, 3u}), "around the climb");
    way.clear();
    AppendRaceRouteLeg(roads, &hill, {380.0f, 0.0f}, {20.0f, 0.0f}, &way, &lines);
    Check(Is(lines, {3u, 1u, 0u}), "downhill is free");

    way.clear();
    Check(AppendRaceRouteLeg(roads, nullptr, {80.0f, 0.0f}, {30.0f, 0.0f}, &way, &lines) && Is(lines, {0u}) &&
              way.size() == 2u, "backwards on one road");

    // An object closes the nearest road within 10 m; without another way the closed one is taken after all
    const std::vector<uint32_t> closed = BlockedRoadLines(roads, {{200.0f, 8.0f}, {50.0f, 40.0f}});
    Check(Is(closed, {1u}), "closed road");
    way.clear();
    AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {380.0f, 0.0f}, &way, &lines, closed);
    Check(Is(lines, {0u, 2u, 3u}), "around the closed road");
    way.clear();
    Check(AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {380.0f, 0.0f}, &way, &lines, {1u, 2u}) && lines.size() == 3u,
          "all closed");

    // A trail (type 3) costs a fifteenth: 12 times the distance is still worth it
    made.Add(3u, {{100.0f, 0.0f}, {100.0f, -500.0f}, {300.0f, -500.0f}, {300.0f, 0.0f}}); // 6
    roads.Parse(made.data.data(), made.data.size());
    way.clear();
    AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {380.0f, 0.0f}, &way, &lines);
    Check(Is(lines, {0u, 6u, 3u}), "race trail");
    for (const RaceRoutePoint& p : way)
        if (p.z < -1.0f)
            Check(p.halfWidth == retail_ground::RoadType(3u).roadHalf, "room of the trail");
    Check(way.back().halfWidth == retail_ground::RoadType(8u).roadHalf, "room of the last road");
    way.clear();
    Vec2f arrival;
    AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {380.0f, 0.0f}, &way, &lines, {}, false, &arrival);
    Check(Is(lines, {0u, 1u, 3u}), "without short cuts");
    Check(arrival.x > 0.0f && arrival.y == 0.0f, "arrival");
    way.clear();
    AppendRaceRouteLeg(roads, nullptr, {380.0f, 0.0f}, {20.0f, 0.0f}, &way, &lines, {}, false, &arrival);
    Check(arrival.x < 0.0f, "arrival the other way");

    way.clear();
    Check(!AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {50.0f, 900.0f}, &way, &lines), "no connection");
    Check(way.size() > 80u && way.front().halfWidth == 30.0f && !way.front().onRoad, "straight line instead");
    way.clear();
    Check(!AppendRaceRouteLeg(roads, nullptr, {20.0f, 0.0f}, {380.0f, 40.0f}, &way), "too far from a road");

    const float hard = retail_ground::RoadType(8u).hardHalf;
    Check(RaceGateHalfWidth(roads, 50.0f, 0.0f) == std::fmax(8.0f, hard + 2.0f), "gate on a road");
    Check(RaceGateHalfWidth(roads, 50.0f, -6.0f) == 10.0f, "gate beside a road");
    Check(RaceGateHalfWidth(roads, 50.0f, -5000.0f) == 10.0f, "gate far from everything");

    CheckTrack();

    printf("retail_race_route_test: %s\n", g_failures ? "FAILED" : "ok");
    return g_failures ? 1 : 0;
}
