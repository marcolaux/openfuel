// fuelgx/loose_objects.h
//
// Objects of the map that vehicles knock over or break. clone.tsc says which: IT_DYNOBJ_G is a loose body as it stands,
// IT_DECORDYNMESH_G breaks into pieces that are loose bodies (their names are in its UserDefine_Z).
#pragma once

#include <stdint.h>

#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/retail_vehicle_dynamics.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/world_scene.h"

namespace fuelgx
{

class Usa1SectorStreamer;
class VehicleStepBatch;
struct PhysicWorldIndex;
struct RetailSurfaceSource;

// The solid boxes and spheres of an object. False when it has none.
bool MakeLooseShape(const DpcLod& lod, float scale, RetailLooseShape* out);

// An object that was hit and is to be heard (0x00531710).
struct LooseHit
{
    uint32_t object = 0u;   // Tells the objects apart
    uint32_t soundLinkId = 0u;
    float at[3] = {};
    float speed = 0.0f;     // m/s, over 1
    float scale = 1.0f;
    bool thrown = false;    // Wreckage of the tornado (0x005341F0): heard much farther
};
// A node that a vehicle or another object moved or broke for the first time, and the place it stood at.
struct LooseTouch
{
    uint32_t node = 0u;
    Vec3f at = {};
};
constexpr float kLooseHitSpeed = 1.0f;      // Heard above this,
constexpr float kLooseHardHitSpeed = 5.0f;  // with the other sound above this,
constexpr float kLooseHitRestSec = 0.5f;    // and then not again for this long

class LooseObjects
{
public:
    static constexpr size_t kMaxHits = 8u, kMaxSpare = 24u;

    // The step of a frame: vehicles into the batch, Gather, batch.Run, Finish.
    // Adds the objects that `batch` or another moving object may touch.
    void Gather(const Usa1SectorStreamer& streamer, const PhysicWorldIndex& world, TerrainSampleFn terrainFn,
                void* terrainUser, const RetailSurfaceSource* surfaces, float dt, VehicleStepBatch* batch);
    // Breaks what these vehicles and the loose objects hit, and forgets pieces far from `eye`.
    void Finish(const Usa1SectorStreamer& streamer, const Vec3f& eye, PhysicWorldIndex* world);
    // The tornado breaks one breakable object within `radius` of its foot; the pieces stand until something touches them
    // (0x00516570). The original breaks all of them at once. False when there is none, or too many pieces lie about.
    bool BreakWithin(const Usa1SectorStreamer& streamer, const Vec3f& foot, float radius, uint32_t mostBodies,
                     PhysicWorldIndex* world);
    // Before a race with a tornado: shapes of these models and memory for bodies, so that nothing takes any while riding.
    void Prepare(const Usa1SectorStreamer& streamer, const uint32_t* lodLinkIds, uint32_t count);
    // A piece of the model `lodLinkId` that the tornado throws, solid for vehicles; gone after a while (tornado.h, WreckageLife).
    // False without room or shape.
    bool Throw(const Usa1SectorStreamer& streamer, uint32_t lodLinkId, const float at[3], const float turn[4], const float velocity[3],
               const float spin[3], bool large);
    uint32_t thrownCount() const;
    // Everything back in its place, as at the end of a mission (0x00515BE0, 0x0051DF10).
    void Reset(PhysicWorldIndex* world);
    // After `world` was built anew
    void Apply(PhysicWorldIndex* world) const;
    // A node that something else took away: from now on neither solid nor drawn, whatever list still has it.
    void Remove(uint32_t nodeLinkId, PhysicWorldIndex* world);
    // Forgets what happened to a node: whatever list has it shows it at its place again.
    void Restore(uint32_t nodeLinkId, PhysicWorldIndex* world);
    // Since the last ClearTouched; a Reset leaves them.
    const std::vector<LooseTouch>& touched() const { return touched_; }
    void ClearTouched() { touched_.clear(); }

    // RetailObstacle::id of a breakable node; valid until Finish.
    int BreakId(uint32_t nodeLinkId);
    // Whether the simulation moves this node, so that it is no obstacle.
    bool IsBody(uint32_t nodeLinkId) const { return nodes_.count(nodeLinkId) != 0u; }

    // Whether a body touches a sphere
    bool Touches(const Vec3f& centre, float radius) const;

    const MovedObjects& moved() const { return moved_; }
    // Hits since the last ClearHits
    const std::vector<LooseHit>& hits() const { return hits_; }
    void ClearHits() { hits_.clear(); }

    uint32_t bodyCount() const { return static_cast<uint32_t>(bodies_.size()); }
    uint32_t steppedCount() const { return stepped_; }
    uint32_t brokenCount() const { return broken_; }

private:
    // Where a body was at the start of the span LayDownCreeping looks at
    struct Stay
    {
        float time = 0.0f, from[3] = {}, turn[4] = {};
    };
    struct Body
    {
        RetailVehicleDynamics state;
        RetailVehicleSetup setup;
        uint32_t node = 0u; // 0 = a piece of something that broke
        uint32_t lod = 0u;
        float scale = 1.0f;
        float place[3] = {};       // Where the map has it
        float orientation[4] = {};
        uint32_t idle = 0u;        // Frames since something could touch it
        uint32_t serial = 0u;
        uint32_t sounds[2] = {};   // DpcLod::hitSoundLinkIds
        float quiet = 0.0f;        // Seconds of rest after a hit
        bool thrown = false, large = false;
        float before[3] = {};      // Velocity after the last step, of thrown ones
        float age = 0.0f, life = 30.0f; // Of thrown ones
        bool slept = false; // and has not been awake for long yet
        Stay creep, still; // What LayDownCreeping compares with
    };

    const RetailLooseShape* ShapeOf(const DpcLod& lod, float scale);
    void Forget(size_t index);
    Body* Add(const DpcLod& lod, uint32_t node, const Mat4& world, bool spawned);
    void SoundHit(Body* body);
    void LayDownCreeping(Body* body);
    void Break(const Usa1SectorStreamer& streamer, uint32_t node, PhysicWorldIndex* world);
    void RefreshMoved(PhysicWorldIndex* world);

    std::vector<std::unique_ptr<Body>> bodies_, spare_; // `spare_`: used before, up to kMaxSpare
    std::vector<uint32_t> near_; // Of BreakWithin
    std::unordered_set<uint32_t> nodes_; // Of the bodies that stand in the map
    std::unordered_map<uint64_t, std::unique_ptr<RetailLooseShape>> shapes_;
    std::vector<uint32_t> breakable_; // Nodes by BreakId
    std::vector<const RetailVehicleDynamics*> vehicles_; // Of this frame
    MovedObjects moved_;
    uint32_t stepped_ = 0u, broken_ = 0u; // Moved this frame; broken since the last Reset
    std::vector<LooseHit> hits_;
    std::vector<LooseTouch> touched_;
    uint32_t serial_ = 0u;
    float dt_ = 0.0f;                     // Of the step in work
};

// The objects of the map near a sphere as the vehicle step wants them, after the `count` that `out` has already; returns how many it has
// then. Their faces stay valid until the next call.
int CollectWorldObstacles(const PhysicWorldIndex& world, LooseObjects* loose, const Vec3f& centre, float radius, RetailObstacle* out,
                          int count, int maxObstacles);

} // namespace fuelgx
