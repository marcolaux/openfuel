// fuelgx/physic_collision.h
//
// The solid objects of the world:
//   - Boxes, spheres and triangles as the game stores them with its objects, found through CollideSEAD. CollisionVol_Z
//     objects are triggers and never solid (they inherit the empty query 0x004DFCA0).
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host and 32-bit PS Vita.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <unordered_set>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/fuel_audio.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/retail_ai_driver.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Solid objects: the collision shapes of Lod_Z and Mesh_Z in the cells of CollideSEAD
// ---------------------------------------------------------------------------------------------------------

struct OrientedBox3D
{
    Vec3f center = {0.0f, 0.0f, 0.0f};
    Vec3f axes[3] = {
        {1.0f, 0.0f, 0.0f},
        {0.0f, 1.0f, 0.0f},
        {0.0f, 0.0f, 1.0f},
    };
    Vec3f halfExtents = {0.5f, 0.5f, 0.5f};
    float boundingRadius = 0.8660254f;
    uint32_t sourceNodeLinkId = 0;
    bool isTriggerOrVolume = false; // Not solid: a box for the computer drivers only, or the bounds of a mesh
    bool isSphere = false;          // Of radius halfExtents.x
    PropKind prop = PropKind::Fixed;
    bool gone = false;              // Broken or knocked away: no query finds it
    uint32_t flags = 0;             // DpcCollisionBox::flags
    bool ofBone = false;            // DpcCollisionBox::ofBone
    int32_t mesh = -1;              // Into PhysicWorldIndex::meshes
};

// Extracts world center (row 3), orthonormal axis directions (rows 0..2), and `halfExtents = 0.5f * axisLengths`
// from a row-major D3D unit-cube (`[-0.5, +0.5]^3`) to world matrix, guarding zero-length/reflection degeneracies.
bool ExtractObbFromUnitBoxTransform(const Mat4& unitToWorld, OrientedBox3D* out);

// True if `point` lies inside `obb` expanded by `margin` meters along each local axis.
bool IsPointInsideObb(const Vec3f& point, const OrientedBox3D& obb, float margin = 0.0f);

struct PhysicNodeColliderSpan
{
    uint32_t nodeLinkId = 0;
    uint32_t firstIndex = 0;
    uint32_t count = 0;
    float x = 0.0f, z = 0.0f, reach = 0.0f; // Circle around all of them
};

struct PhysicMeshInstance
{
    std::shared_ptr<const DpcCollisionMesh> mesh;
    Mat4 world = {};
};

struct PhysicWorldIndex
{
    std::vector<OrientedBox3D> colliders;
    std::vector<PhysicMeshInstance> meshes;
    SeadGrid collideSead;
    bool usesCollideSead = false;
    bool usesFallbackGrid = false;
    // The last ones of `colliders` and `meshes` belong to placed objects near the car and are in no grid.
    // `movingColliders`: the very last of them, boxes of falling scenery.
    uint32_t placedColliders = 0, placedMeshes = 0, movingColliders = 0;

    uint32_t solidBoxCount = 0;
    uint32_t solidSphereCount = 0;
    uint32_t driverBoxCount = 0;
    float maxColliderRadius = 0.0f;

    // Pre-built flat open-addressed map: Node_Z linkId -> contiguous slice of `nodeColliderIndices` (0 allocs on query).
    std::vector<PhysicNodeColliderSpan> nodeHashTable;
    std::vector<uint32_t> nodeColliderIndices;

    // Uniform 2D hashed CSR spatial grid (used when CollideSEAD is empty or for extra procedural/sub-archive colliders).
    uint32_t fallbackGridDim = 0; // Power of two (e.g. 128 -> 16384 cells)
    uint32_t fallbackGridMask = 0;
    float fallbackCellSize = 32.0f;
    float fallbackInvCellSize = 1.0f / 32.0f;
    std::vector<uint32_t> fallbackCellOffsets; // Size = fallbackGridDim * fallbackGridDim + 1
    std::vector<uint32_t> fallbackCellEntries;
};

// What a scene places in its world; objects of other archives must be in `geom`.
void BuildPhysicWorldIndex(const WorldScene& ws, const DpcScene& geom, PhysicWorldIndex* out);

// USA1.DPC with the loaded meshes and the active camps.
bool BuildPhysicWorldIndex(const Usa1SectorStreamer& streamer, PhysicWorldIndex* out);

// Keeps the index of USA1.DPC up to date while the car drives. Built whole it costs 30 ms on the console, whenever the car comes
// near other sectors, so it is built in portions and the index of before stays in use meanwhile (it shares the ownership of
// its meshes). Portions are counted, not timed, so that a drive repeats itself. A new mesh is 1000 m and more away when it is
// loaded; at 60 m/s the portions take 50 m.
class PhysicWorldIndexBuilder
{
public:
    // Once per step of the game. True: `index` is new, with the placed objects of this moment; LooseObjects::Apply has to
    // follow. When the sectors change during a build it starts again. `atOnce`: behind a black screen and after a jump.
    bool Update(const Usa1SectorStreamer& streamer, bool atOnce, PhysicWorldIndex* index);
    // The whole index, whether the sectors have changed or not.
    void Now(const Usa1SectorStreamer& streamer, PhysicWorldIndex* index);
    bool active() const { return phase_ != Phase::Idle; }

private:
    friend bool BuildPhysicWorldIndex(const Usa1SectorStreamer& streamer, PhysicWorldIndex* out);
    void Start(const Usa1SectorStreamer& streamer, size_t expectedColliders);
    bool Step(const Usa1SectorStreamer& streamer, PhysicWorldIndex* out); // true: done, `out` is the new index
    void Cancel();

    enum class Phase : uint8_t { Idle, Grid, Nodes, Archives, Lookup, Cells };
    Phase phase_ = Phase::Idle;
    size_t next_ = 0u; // entry of the grid, then index of the archive
    int32_t race_ = -1;
    std::unordered_set<uint32_t> nodes_; // of the grid
    PhysicWorldIndex index_;
    // Usa1SectorStreamer::residencySerial() of the index in use and of the one being built, steps since they differ
    uint32_t usedSerial_ = 0xFFFFFFFFu, startSerial_ = 0u, late_ = 0u;
};

// A box on a bone of falling scenery: `box` as it lies at rest, `world` from there to where it is.
struct MovingBox
{
    uint32_t nodeLinkId = 0u;
    DpcCollisionBox box;
    Mat4 world = {};
};
void SetMovingBoxes(const std::vector<MovingBox>& boxes, PhysicWorldIndex* world);
// Takes the boxes on the bones of a node out of the queries, or back in; its others stay.
void SetBoneBoxesGone(PhysicWorldIndex* world, uint32_t nodeLinkId, bool gone);

// Replaces only the placed objects (retail_automesh.h); cheap. The moving boxes go and have to be set again.
void SetPlacedColliders(const Usa1SectorStreamer& streamer, PhysicWorldIndex* world);

// Appends a procedural/custom `OrientedBox3D` and rebuilds the uniform spatial hash.
void AddColliderToPhysicWorld(PhysicWorldIndex* world, const OrientedBox3D& obb);

// Takes the shapes of a node out of the queries, or back in.
void SetNodeGone(PhysicWorldIndex* world, uint32_t nodeLinkId, bool gone);

// O(1) broadphase query around `(x, z)` within `queryRadius` meters.
// Performs strictly ZERO heap allocations when `outColliderIndices` has sufficient pre-reserved capacity!
uint32_t QueryWorldCollidersNear(const PhysicWorldIndex& world, float x, float z, float queryRadius,
                                 std::vector<uint32_t>* outColliderIndices);

// Appends the boxes the computer drivers go round or through. Spheres, faces, trees and movable objects are none.
void CollectDriverBoxes(const PhysicWorldIndex& world, const Vec3f& centre, float radius, std::vector<RetailAiBox>* out);

struct WorldTriangle
{
    Vec3f a, b, c;
};

// Triangles of a mesh near a sphere; none for the other colliders.
uint32_t CollectWorldTriangles(const PhysicWorldIndex& world, uint32_t collider, const Vec3f& centre, float radius,
                               WorldTriangle* out, uint32_t maxTriangles);

struct SphereContact
{
    Vec3f point = {0.0f, 0.0f, 0.0f};  // On the collider
    Vec3f normal = {0.0f, 1.0f, 0.0f}; // Out of the collider
    float distance = 0.0f;             // From the centre of the sphere to `point`, < 0 inside
};

// Solid colliders of more than `minVolume` m3 that a sphere touches; returns how many contacts were written.
uint32_t CollectSphereContacts(const PhysicWorldIndex& world, const Vec3f& centre, float radius, float minVolume,
                               SphereContact* out, uint32_t maxContacts);

// Whether a sphere touches something that breaks or falls over (OrientedBox3D::prop).
bool SphereTouchesProp(const PhysicWorldIndex& world, const Vec3f& centre, float radius);
bool SphereTouchesBox(const Vec3f& centre, float radius, const float boxCentre[3], const float axis[3][3],
                      const float half[3]);

// How far below `from` the first triangle of the mesh of a collider lies, looking no further than `reach`; `reach` when there is none.
float MeshBelow(const PhysicWorldIndex& world, uint32_t collider, const Vec3f& from, float reach, Vec3f* normal);

// Highest solid surface straight below `from`, at most `reach` metres down, and its normal (upwards).
// `staticOnly`: without the placed objects.
bool FindSolidBelow(const PhysicWorldIndex& world, const Vec3f& from, float reach, float* outY, Vec3f* outNormal = nullptr,
                    bool staticOnly = false);

} // namespace fuelgx
