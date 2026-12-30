#pragma once
// The GPS route of the navigator and the chevrons over it: in a race the track the computer drivers take, to a target
// pinned on the map a way along the roads, searched a few road pieces per frame. Portable. docs/INTERFACE.md, "GPS route".

#include <cstdint>
#include <memory>
#include <unordered_map>
#include <vector>

#include "fuelgx/renderer.h"

namespace fuelgx
{

struct RouteVec
{
    float x = 0.0f, z = 0.0f;
};

// The routed road network: pieces that meet at their ends.
struct RouteRoads
{
    virtual ~RouteRoads() = default;
    // The routed piece nearest to `p` within `radius` metres: the piece, the point of it (`*segment` and the point on that
    // segment), false when there is none.
    virtual bool Nearest(RouteVec p, float radius, uint32_t* line, uint32_t* segment, RouteVec* on) const = 0;
    virtual void Points(uint32_t line, std::vector<RouteVec>* out) const = 0;
    // Routed pieces meeting `line` at its first or last point, `line` itself not among them.
    virtual void AtEnd(uint32_t line, bool atLast, std::vector<uint32_t>* out) const = 0;
    // Whether a vehicle off the route can go straight from a to b: no steep climb, no water.
    virtual bool Passable(RouteVec, RouteVec) const { return true; }
};

// The track of a race (AiCorridorPath): start, gates, finish; after the last gate the way back to the first one, if laps
// are driven.
struct RouteTrack
{
    const Vec3f* points = nullptr;
    size_t count = 0u;
    const uint32_t* gates = nullptr; // the point of each gate
    size_t gateCount = 0u;
    bool closed = false;
    bool curves = false; // a circuit with a track of its own, not on the road network
};
struct RouteTrackPlace
{
    uint32_t nextGate = 0u;
    uint32_t lap = 1u, laps = 1u;
};

// One search (A* over the pieces), in steps.
class RouteSearch
{
public:
    enum class State : uint8_t
    {
        Idle,
        Searching,
        Done, // Route() holds a way; straight where no road leads
    };

    void Start(const RouteRoads& roads, RouteVec from, RouteVec to, float reach = 400.0f);
    // Up to `pieces` pieces more.
    State Step(const RouteRoads& roads, uint32_t pieces);
    State state() const { return state_; }
    std::vector<RouteVec>& Route() { return route_; }
    bool Found() const { return found_; } // the way arrives over the roads
    void Release(); // the memory of the search, not the route

private:
    struct Entry // a piece entered at one end: key = piece * 2 + (1: entered at the last point)
    {
        float cost;
        uint32_t parent;
        bool closed;
    };
    struct Open
    {
        float estimate;
        uint32_t key;
    };
    void Push(uint32_t key, float cost, uint32_t parent, RouteVec exit);
    void Finish(const RouteRoads& roads, uint32_t lastKey, bool found);

    State state_ = State::Idle;
    RouteVec from_, to_, fromOn_, toOn_;
    uint32_t fromLine_ = 0u, fromSegment_ = 0u, toLine_ = 0u, toSegment_ = 0u;
    std::unordered_map<uint32_t, Entry> entries_;
    std::vector<Open> open_; // a heap, smallest estimate first
    std::vector<RouteVec> route_, scratch_;
    std::vector<uint32_t> near_;
    uint32_t bestKey_ = 0u; // the entry that came closest, for a way that does not arrive
    float bestLeft_ = 0.0f;
    bool found_ = false;
};

struct RouteChevron
{
    RouteVec at;
    RouteVec forward; // unit length
};
constexpr uint32_t kRouteChevrons = 7u;

// Keeps the route up to date while the vehicle drives.
class GpsGuide
{
public:
    void Clear();
    // Once a frame, to a target. `roads` may be null: the route is the straight line.
    void Update(const RouteRoads* roads, RouteVec vehicle, RouteVec target, float dt);
    // Once a frame in a race: along the track to the next gate and on. The place on it never passes the next gate.
    void UpdateRace(const RouteRoads* roads, RouteVec vehicle, const RouteTrack& track, const RouteTrackPlace& place, float dt);
    // The route still ahead of the vehicle; it starts at the vehicle. In a race it reaches kRouteBeyond past the next gate.
    const std::vector<RouteVec>& Ahead() const { return ahead_; }
    // Up to kRouteChevrons over the route: from 35 m ahead every 10 m. When the vehicle (`forward`: unit length) does not
    // face the route they lead round to it from where it faces.
    uint32_t Chevrons(RouteVec forward, RouteChevron (&out)[kRouteChevrons]) const;

private:
    void TakeTrack(const RouteTrack& track, const RouteTrackPlace& place);
    void Follow(const RouteRoads* roads, RouteVec vehicle, float dt);
    RouteVec Rejoin(const RouteRoads* roads, RouteVec vehicle, RouteVec on, size_t* segment) const;
    bool FollowDetour(const RouteRoads* roads, RouteVec vehicle, RouteVec on);

    RouteSearch search_;
    std::vector<RouteVec> route_, detour_, ahead_;
    RouteVec target_;
    size_t passed_ = 0u;  // the segment of route_ the vehicle is at
    size_t end_ = 0u;     // it does not go past this point of route_: the next gate, or the end
    float sinceSearch_ = 0.0f, sinceLook_ = 0.0f, sinceRejoin_ = 0.0f;
    float off_ = 0.0f;    // from the vehicle to the route
    RouteVec rejoin_;     // where a vehicle off the route is led back to it
    size_t rejoinSegment_ = 0u;
    bool active_ = false, race_ = false, curves_ = false, look_ = false;
    const Vec3f* track_ = nullptr;
    size_t trackCount_ = 0u;
    uint32_t gate_ = 0u, lap_ = 0u;
};

struct WorldTerrain;
std::unique_ptr<RouteRoads> MakeTerrainRouteRoads(const WorldTerrain& terrain); // gps_route_roads.cpp

} // namespace fuelgx
