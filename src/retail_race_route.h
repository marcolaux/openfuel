// The way computer drivers take through a race (FUEL.exe IAPathBlockManager, 0x00627590): from gate to gate over
// the road network. Besides roads the network holds the trails of the off-road races (types 0..3), which are nearly
// free for the search. Those of type 3 are short cuts: there is a second way without them.
#pragma once

#include <vector>

#include "retail_ground_roads.h"

namespace fuelgx
{

struct RaceRouteGate
{
    float x = 0.0f, z = 0.0f;
    float dirX = 0.0f, dirZ = 1.0f; // The way it is driven through
};

struct RaceRoutePoint
{
    float x, z;
    float halfWidth; // Room to either side
    bool onRoad;
    bool onTrack = false;
};

// Room at a gate (0x004FDEA0): the width of the road under it.
float RaceGateHalfWidth(const retail_ground::RoadNetwork& roads, float x, float z);

// Type of the road a point lies on, -1 beside the roads (0x006D1D70).
int RoadTypeAt(const retail_ground::RoadNetwork& roads, float x, float z);

// The roads that objects at `at` close: each the nearest one within 10 m (0x00514170). Sorted.
std::vector<uint32_t> BlockedRoadLines(const retail_ground::RoadNetwork& roads, const std::vector<Vec2f>& at);

// Appends the way from `from` to `to`, both ends included. False if the network does not connect them; the way is
// then a straight line (IAPathBlock) with 30 m to either side. Lines in `blocked` (sorted) are the last resort, and so
// are short cuts unless `shortCuts`. `arrival` is the direction the road is driven in at `to`, 0 without one.
bool AppendRaceRouteLeg(const retail_ground::RoadNetwork& roads, retail_ground::BaseHeightSource* ground,
                        const Vec2f& from, const Vec2f& to, std::vector<RaceRoutePoint>* out,
                        std::vector<uint32_t>* lines = nullptr, const std::vector<uint32_t>& blocked = {}, bool shortCuts = true,
                        Vec2f* arrival = nullptr);

// The track of a circuit (IAPathBlockSpline): its middle and both borders as curves of the race file. Drivers follow
// them instead of the roads.
struct RaceTrackPiece
{
    Vec3f samples[9];
};

class RaceTrack
{
public:
    // Finds the three curves at the start gate. False without them, or if the gate does not cross them.
    bool Build(const std::vector<RaceTrackPiece>& pieces, const RaceRouteGate& start, float halfWidth);
    // Appends the way from one gate to another; the half width is that of the wider one. False if a gate does not cross
    // all three curves.
    bool AppendLeg(const RaceRouteGate& from, const RaceRouteGate& to, float halfWidth, float spacing,
                   std::vector<RaceRoutePoint>* out) const;

private:
    enum Curve { kRight, kMiddle, kLeft, kCurveCount };
    struct Crossing
    {
        int piece = -1, sample = 0;
        bool forward = true;
        Vec2f point = {0.0f, 0.0f};
    };
    bool Cross(const RaceRouteGate& gate, float halfWidth, bool known, Crossing out[kCurveCount]) const;
    bool Follow(Curve curve, const Crossing& from, const Crossing& to, std::vector<Vec2f>* out) const;

    std::vector<RaceTrackPiece> pieces_;
    std::vector<uint8_t> curves_; // Bit per Curve
};

} // namespace fuelgx
