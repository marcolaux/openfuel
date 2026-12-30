// Free-ride traffic of the original (TrafficManipulator_G, FUEL.exe 0x005C3010): cars go round closed loops of
// roads, one loop per 2 km cell around the camera, and only the five nearest ones within reach exist as vehicles.
#pragma once

#include <cstdint>
#include <vector>

#include "fuelgx/renderer.h"

namespace fuelgx
{
namespace retail_ground
{
class RoadNetwork;
}

namespace retail_traffic
{

constexpr float kCellMeters = 2000.0f;
constexpr int32_t kCellsAcross = 4;      // Cells -2 .. +1 around that of the camera
constexpr float kSpeedMps = 17.0f;       // 0x009DC064
constexpr float kLookAheadMeters = 10.0f; // 0x006DB7C0
constexpr uint32_t kMaxCarsPerLoop = 16u;
constexpr uint32_t kMaxPlaces = 5u; // 0x005C33F0

struct Loop
{
    struct Leg
    {
        uint32_t line;
        bool backwards; // From the last point of the line to the first
        float start;    // Metres from the start of the loop
        Vec2f from;     // Where the leg starts
    };
    std::vector<Leg> legs;
    float length = 0.0f;
};

struct LoopPoint
{
    Vec2f at = {0.0f, 0.0f};
    Vec2f direction = {0.0f, 1.0f};
    float roadHalf = 0.0f; // Half the width of the road
};

// The closed way over the roads of a rectangle that the original picks (0x006DAFF0); false without one.
bool FindLoop(const retail_ground::RoadNetwork& network, Vec2f min, Vec2f max, Loop* out);
// `distance` may lie outside the loop by any amount.
bool PointOnLoop(const retail_ground::RoadNetwork& network, const Loop& loop, float distance, LoopPoint* out);
// One car per 600 m of road, 1 .. 16.
uint32_t CarsOnLoop(const Loop& loop);

// Rectangle in which a single special vehicle drives (AddHubTrafficVehicle)
struct Zone
{
    float minX, minZ, maxX, maxZ;
};

// A car within reach
struct Place
{
    uint32_t key = 0u; // The same car keeps its key
    int32_t zone = -1; // >= 0: the special vehicle of this zone
    Vec2f at = {0.0f, 0.0f};    // In the right-hand lane
    Vec2f ahead = {0.0f, 0.0f}; // The same 10 m further on
    float distanceSq = 0.0f;    // To the camera
    float noise = 0.0f;         // LoopCarNoise, of the cars of the loops only
};

// The number 0 .. 1 that decides type and paint of a car of a loop, from the 2 km cell of the loop and the car's number
// in it (0x005C3D70). The same car is the same vehicle whenever it comes within reach.
float LoopCarNoise(int32_t cellX, int32_t cellZ, uint32_t car);
// Above 0.5 the big truck, else the jeep; and the paint 0 .. 9, cut off.
inline bool IsTruck(float noise) { return noise > 0.5f; }
inline uint8_t PaintOfNoise(float noise)
{
    const int paint = static_cast<int>(10.0f * noise);
    return static_cast<uint8_t>(paint < 9 ? paint : 9);
}

class Traffic
{
public:
    // Every loop goes by the running time of the game (0x005C3010, 0x004E0CF0), so where a car is depends on that alone. To be
    // called before the first step.
    void StartAt(double gameSeconds) { m_seconds = gameSeconds; }
    // Moves all cars and picks those that exist. At most one loop is searched per call unless `searchAll`.
    void Step(const retail_ground::RoadNetwork& network, const Vec3f& eye, const Vec3f& view, const Zone* zones,
              uint32_t zoneCount, float dt, bool searchAll);
    // A loop waits while the vehicle of one of its cars is more than 5 m from its place, then catches up.
    void ReportVehicle(uint32_t key, bool behind);
    // Where the vehicle of zone `index` is now, near the camera or not (for the map). A zone's loop is searched when it
    // is first asked for, if `maySearch`, which the search clears. False when nothing is known.
    bool ZonePlace(const retail_ground::RoadNetwork& network, const Zone& zone, uint32_t index, bool* maySearch, Vec2f* at);

    const Place* Places() const { return m_places; }
    uint32_t PlaceCount() const { return m_placeCount; }

private:
    // Time of a loop: that of the game, or behind it (0x005C3530)
    struct Clock
    {
        enum class State : uint8_t
        {
            OnTime,
            Waiting,
            CatchingUp,
            Unseen
        };
        State state = State::OnTime;
        double seconds = 0.0;
        float rate = 1.0f;
        void Step(double gameSeconds, float dt);
    };
    struct Round
    {
        bool searched = false;
        int32_t x = 0, z = 0; // Cell, or zone and 0
        uint32_t cars = 0u;
        Loop loop;
        Clock clock;
    };
    void Offer(const retail_ground::RoadNetwork& network, const Round& round, float distance, const Place& place);

    double m_seconds = 0.0;
    Round m_cells[kCellsAcross * kCellsAcross];
    std::vector<Round> m_zones; // Those near the camera
    std::vector<Round> m_asked; // Loops searched for the map
    Place m_places[kMaxPlaces];
    uint32_t m_placeCount = 0u;
};

} // namespace retail_traffic
} // namespace fuelgx
