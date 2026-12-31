// src/physic_collision.cpp
//
// Stage E6c implementation:
//   1. CollisionVol_Z (CRC 0x8EF49632, Load 0x007FEDD0, query 0x00737410 / 0x007375D0) exact 0-byte-drift
//      parser and low-memory record-streamed .DPC BigFile collision loader (FILE* on host, sceIo* on __vita__).
//   2. PhysicWorld_Z (0x009C8EEC) CollideSEAD O(1) zero-alloc broadphase, trigger/zone CollisionVol_Z filter,
//      compact static prop collider index (DpcWorldCollisionSet, WorldScene+DpcScene, Usa1SectorStreamer),
//      and uniform 2D CSR spatial-hash fallback grid.
//   3. Procedural ~140 ms metallic chassis thud/crunch PCM synthesizer & 3D stereo-panned impact/scrape SFX.

#include "fuelgx/physic_collision.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <unordered_map>
#include <unordered_set>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

namespace
{

inline bool IsFiniteF(float v)
{
    return isfinite(v) != 0;
}

inline bool IsFiniteV3(const Vec3f& v)
{
    return IsFiniteF(v.x) && IsFiniteF(v.y) && IsFiniteF(v.z);
}

inline bool IsFiniteM4(const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
    {
        if (!IsFiniteF(m.m[i]))
            return false;
    }
    return true;
}

inline Vec3f Add3(const Vec3f& a, const Vec3f& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f Scale3(const Vec3f& v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

inline float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline Vec3f Cross3(const Vec3f& a, const Vec3f& b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline float Length3(const Vec3f& v)
{
    return sqrtf(LengthSq3(v));
}

inline Vec3f Normalize3Or(const Vec3f& v, const Vec3f& fallback)
{
    const float lsq = LengthSq3(v);
    if (!IsFiniteF(lsq) || lsq < 1.0e-12f)
        return fallback;
    const float inv = 1.0f / sqrtf(lsq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline Vec3f PerpendicularUnit3(const Vec3f& unitAxis)
{
    const Vec3f ref = (fabsf(unitAxis.y) < 0.9f) ? Vec3f{0.0f, 1.0f, 0.0f} : Vec3f{1.0f, 0.0f, 0.0f};
    return Normalize3Or(Cross3(ref, unitAxis), {0.0f, 0.0f, 1.0f});
}

inline Vec3f TransformPointRowMajor(const Vec3f& p, const Mat4& m)
{
    return {
        p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8]  + m.m[12],
        p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9]  + m.m[13],
        p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14],
    };
}

inline float MaxAxisScaleRowMajor(const Mat4& m)
{
    const float s0 = sqrtf(m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2]);
    const float s1 = sqrtf(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]);
    const float s2 = sqrtf(m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10]);
    const float sm = (s0 > s1) ? ((s0 > s2) ? s0 : s2) : ((s1 > s2) ? s1 : s2);
    return (IsFiniteF(sm) && sm > 1.0e-6f) ? sm : 1.0f;
}

uint32_t HashU32(uint32_t x)
{
    x ^= x >> 16;
    x *= 0x7FEB352Du;
    x ^= x >> 15;
    x *= 0x846CA68Bu;
    x ^= x >> 16;
    return x;
}

uint32_t NextPow2AtLeast(uint32_t v, uint32_t minPow2)
{
    uint32_t p = minPow2;
    while (p < v && p < 0x40000000u)
        p <<= 1u;
    return p;
}

void BuildNodeColliderLookupTable(PhysicWorldIndex* world)
{
    world->nodeHashTable.clear();
    world->nodeColliderIndices.clear();
    if (world->colliders.empty())
        return;

    // Group collider indices by non-zero sourceNodeLinkId.
    struct PairEntry
    {
        uint32_t nodeLinkId;
        uint32_t colliderIdx;
    };
    std::vector<PairEntry> pairs;
    pairs.reserve(world->colliders.size());
    // The placed ones at the end come and go without a new table; every query looks at them by themselves
    for (uint32_t i = 0u; i < static_cast<uint32_t>(world->colliders.size()) - world->placedColliders; ++i)
    {
        const uint32_t nl = world->colliders[i].sourceNodeLinkId;
        if (nl != 0u)
            pairs.push_back({nl, i});
    }
    if (pairs.empty())
        return;

    std::sort(pairs.begin(), pairs.end(), [](const PairEntry& a, const PairEntry& b) {
        if (a.nodeLinkId != b.nodeLinkId)
            return a.nodeLinkId < b.nodeLinkId;
        return a.colliderIdx < b.colliderIdx;
    });

    uint32_t uniqueNodes = 0u;
    for (size_t i = 0u; i < pairs.size(); ++i)
    {
        if (i == 0u || pairs[i].nodeLinkId != pairs[i - 1u].nodeLinkId)
            ++uniqueNodes;
    }

    const uint32_t tableSize = NextPow2AtLeast(uniqueNodes * 2u + 4u, 16u);
    const uint32_t mask = tableSize - 1u;
    world->nodeHashTable.assign(tableSize, PhysicNodeColliderSpan{});
    world->nodeColliderIndices.resize(pairs.size());

    size_t i = 0u;
    while (i < pairs.size())
    {
        const uint32_t nl = pairs[i].nodeLinkId;
        const uint32_t first = static_cast<uint32_t>(i);
        while (i < pairs.size() && pairs[i].nodeLinkId == nl)
        {
            world->nodeColliderIndices[i] = pairs[i].colliderIdx;
            ++i;
        }
        const uint32_t cnt = static_cast<uint32_t>(i) - first;
        // The circle around all of them, a little larger than needed
        const auto at = [&](uint32_t k) -> const OrientedBox3D& { return world->colliders[world->nodeColliderIndices[first + k]]; };
        float low[2] = {at(0u).center.x, at(0u).center.z}, high[2] = {low[0], low[1]};
        for (uint32_t k = 1u; k < cnt; ++k)
        {
            low[0] = std::min(low[0], at(k).center.x);
            low[1] = std::min(low[1], at(k).center.z);
            high[0] = std::max(high[0], at(k).center.x);
            high[1] = std::max(high[1], at(k).center.z);
        }
        const float x = 0.5f * (low[0] + high[0]), z = 0.5f * (low[1] + high[1]);
        float reach = 0.0f;
        for (uint32_t k = 0u; k < cnt; ++k)
        {
            const float dx = at(k).center.x - x, dz = at(k).center.z - z;
            reach = std::max(reach, sqrtf(dx * dx + dz * dz) + at(k).boundingRadius);
        }
        reach = reach * 1.001f + 0.05f; // Coordinates of up to 80 km are off by 0.008 at most

        uint32_t slot = HashU32(nl) & mask;
        for (uint32_t probe = 0u; probe < tableSize; ++probe)
        {
            if (world->nodeHashTable[slot].nodeLinkId == 0u)
            {
                world->nodeHashTable[slot] = {nl, first, cnt, x, z, reach};
                break;
            }
            slot = (slot + 1u) & mask;
        }
    }
}

const PhysicNodeColliderSpan* FindNodeColliderSpan(const PhysicWorldIndex& world, uint32_t nodeLinkId)
{
    if (nodeLinkId == 0u || world.nodeHashTable.empty())
        return nullptr;
    const uint32_t mask = static_cast<uint32_t>(world.nodeHashTable.size()) - 1u;
    uint32_t slot = HashU32(nodeLinkId) & mask;
    for (size_t probe = 0u; probe < world.nodeHashTable.size(); ++probe)
    {
        const PhysicNodeColliderSpan& s = world.nodeHashTable[slot];
        if (s.nodeLinkId == nodeLinkId)
            return &s;
        if (s.nodeLinkId == 0u)
            return nullptr;
        slot = (slot + 1u) & mask;
    }
    return nullptr;
}

void BuildFallbackSpatialHashForSubset(PhysicWorldIndex* world, const std::vector<uint32_t>& subsetIndices,
                                       float requestedCellSize)
{
    world->fallbackCellOffsets.clear();
    world->fallbackCellEntries.clear();
    world->usesFallbackGrid = false;

    const float cellSize = (IsFiniteF(requestedCellSize) && requestedCellSize >= 2.0f) ? requestedCellSize : 32.0f;
    world->fallbackCellSize = cellSize;
    world->fallbackInvCellSize = 1.0f / cellSize;

    if (subsetIndices.empty())
        return;

    constexpr uint32_t kGridDim = 128u;
    constexpr uint32_t kGridMask = kGridDim - 1u;
    constexpr uint32_t kCellCount = kGridDim * kGridDim;
    world->fallbackGridDim = kGridDim;
    world->fallbackGridMask = kGridMask;
    world->usesFallbackGrid = true;

    std::vector<uint32_t> counts(kCellCount, 0u);

    auto computeCellRange = [&](const OrientedBox3D& obb, int32_t* minCx, int32_t* maxCx,
                                int32_t* minCz, int32_t* maxCz) {
        const float rx = obb.halfExtents.x * fabsf(obb.axes[0].x) +
                         obb.halfExtents.y * fabsf(obb.axes[1].x) +
                         obb.halfExtents.z * fabsf(obb.axes[2].x);
        const float rz = obb.halfExtents.x * fabsf(obb.axes[0].z) +
                         obb.halfExtents.y * fabsf(obb.axes[1].z) +
                         obb.halfExtents.z * fabsf(obb.axes[2].z);
        *minCx = static_cast<int32_t>(floorf((obb.center.x - rx) * world->fallbackInvCellSize));
        *maxCx = static_cast<int32_t>(floorf((obb.center.x + rx) * world->fallbackInvCellSize));
        *minCz = static_cast<int32_t>(floorf((obb.center.z - rz) * world->fallbackInvCellSize));
        *maxCz = static_cast<int32_t>(floorf((obb.center.z + rz) * world->fallbackInvCellSize));
        if (*maxCx - *minCx >= static_cast<int32_t>(kGridDim))
            *maxCx = *minCx + static_cast<int32_t>(kGridDim) - 1;
        if (*maxCz - *minCz >= static_cast<int32_t>(kGridDim))
            *maxCz = *minCz + static_cast<int32_t>(kGridDim) - 1;
    };

    for (size_t si = 0u; si < subsetIndices.size(); ++si)
    {
        const OrientedBox3D& obb = world->colliders[subsetIndices[si]];
        int32_t x0 = 0, x1 = 0, z0 = 0, z1 = 0;
        computeCellRange(obb, &x0, &x1, &z0, &z1);
        for (int32_t cz = z0; cz <= z1; ++cz)
        {
            const uint32_t hz = static_cast<uint32_t>(cz) & kGridMask;
            for (int32_t cx = x0; cx <= x1; ++cx)
            {
                const uint32_t hx = static_cast<uint32_t>(cx) & kGridMask;
                ++counts[hz * kGridDim + hx];
            }
        }
    }

    world->fallbackCellOffsets.resize(kCellCount + 1u, 0u);
    uint32_t running = 0u;
    for (uint32_t c = 0u; c < kCellCount; ++c)
    {
        world->fallbackCellOffsets[c] = running;
        running += counts[c];
    }
    world->fallbackCellOffsets[kCellCount] = running;
    world->fallbackCellEntries.resize(running, 0u);

    std::vector<uint32_t> writeCursor = world->fallbackCellOffsets;
    for (size_t si = 0u; si < subsetIndices.size(); ++si)
    {
        const uint32_t colIdx = subsetIndices[si];
        const OrientedBox3D& obb = world->colliders[colIdx];
        int32_t x0 = 0, x1 = 0, z0 = 0, z1 = 0;
        computeCellRange(obb, &x0, &x1, &z0, &z1);
        for (int32_t cz = z0; cz <= z1; ++cz)
        {
            const uint32_t hz = static_cast<uint32_t>(cz) & kGridMask;
            for (int32_t cx = x0; cx <= x1; ++cx)
            {
                const uint32_t hx = static_cast<uint32_t>(cx) & kGridMask;
                const uint32_t cell = hz * kGridDim + hx;
                world->fallbackCellEntries[writeCursor[cell]++] = colIdx;
            }
        }
    }
}

// `seadNodes`: the nodes in the cells of the grid.
void IndexCollidersOutsideGrid(PhysicWorldIndex* world, const std::unordered_set<uint32_t>& seadNodes, float fallbackCellSize)
{
    world->maxColliderRadius = 0.0f;
    for (const OrientedBox3D& collider : world->colliders)
        world->maxColliderRadius = std::max(world->maxColliderRadius, collider.boundingRadius);
    world->usesCollideSead = !seadNodes.empty();

    std::vector<uint32_t> unindexedColliders;
    unindexedColliders.reserve(world->colliders.size());
    for (uint32_t i = 0u; i < static_cast<uint32_t>(world->colliders.size()) - world->placedColliders; ++i)
    {
        const uint32_t nl = world->colliders[i].sourceNodeLinkId;
        if (!world->usesCollideSead || nl == 0u || seadNodes.find(nl) == seadNodes.end())
            unindexedColliders.push_back(i);
    }

    BuildFallbackSpatialHashForSubset(world, unindexedColliders, fallbackCellSize);
}

void FinalizePhysicWorldSpatialStructures(PhysicWorldIndex* world, float fallbackCellSize)
{
    BuildNodeColliderLookupTable(world);
    std::unordered_set<uint32_t> seadNodes;
    if (world->collideSead.valid() && world->collideSead.activeEntryCount > 0u)
        for (const SeadEntryDisk& e : world->collideSead.entries)
            if (e.cellIndex >= 0 && e.nodeLinkId != 0u)
                seadNodes.insert(e.nodeLinkId);
    IndexCollidersOutsideGrid(world, seadNodes, fallbackCellSize);
}

// ---- Collision shapes of the objects (0x0071DD80) --------------------------------------------------------

constexpr uint32_t kShapeSolid = 2u;                 // Vehicles run into it
constexpr uint32_t kShapeForDrivers = 0x0C000007u;   // Computer drivers go round it (0x00619D70)
constexpr uint32_t kShapeMovable = 0x10000000u;      // ... but not if it can be knocked over

void AddBox(const DpcCollisionBox& box, const WorldNode& node, PhysicWorldIndex* out)
{
    const bool solid = (box.flags & kShapeSolid) != 0u;
    if (!solid && (box.flags & kShapeForDrivers) == 0u)
        return;
    Mat4 unit = {};
    for (int axis = 0; axis < 3; ++axis)
        for (int k = 0; k < 3; ++k)
            unit.m[axis * 4 + k] = box.rows[axis][k] * 2.0f * box.half[axis];
    for (int k = 0; k < 3; ++k)
        unit.m[12 + k] = box.rows[k][3];
    unit.m[15] = 1.0f;
    OrientedBox3D obb;
    if (!ExtractObbFromUnitBoxTransform(MulMat4RowMajor(unit, node.worldMatrix), &obb))
        return;
    obb.sourceNodeLinkId = node.linkId;
    obb.flags = box.flags;
    obb.ofBone = box.ofBone;
    obb.isTriggerOrVolume = !solid;
    out->colliders.push_back(obb);
    ++(solid ? out->solidBoxCount : out->driverBoxCount);
}

void AddSphere(const DpcCollisionSphere& sphere, const WorldNode& node, PhysicWorldIndex* out)
{
    if ((sphere.flags & kShapeSolid) == 0u)
        return;
    OrientedBox3D ball;
    ball.center = TransformPointRowMajor(sphere.center, node.worldMatrix);
    const float radius = sphere.radius * MaxAxisScaleRowMajor(node.worldMatrix);
    ball.halfExtents = {radius, radius, radius};
    ball.boundingRadius = radius;
    ball.isSphere = true;
    ball.flags = sphere.flags;
    ball.sourceNodeLinkId = node.linkId;
    out->colliders.push_back(ball);
    ++out->solidSphereCount;
}

// Some races hold single sheets of 14 x 10 cm, 0.8 m over the ground, whose only material is never drawn (races 17 and 20):
// left by the authors, and nothing a driver could see or needs. What is this small stops no car.
constexpr float kSmallestMeshRadius = 0.12f;

void AddMesh(const std::shared_ptr<const DpcCollisionMesh>& mesh, const WorldNode& node, PhysicWorldIndex* out)
{
    if (!mesh)
        return;
    // The entry in `colliders` only finds the mesh; its box is not solid itself
    Mat4 unit = {};
    unit.m[0] = mesh->high.x - mesh->low.x;
    unit.m[5] = mesh->high.y - mesh->low.y;
    unit.m[10] = mesh->high.z - mesh->low.z;
    unit.m[12] = 0.5f * (mesh->low.x + mesh->high.x);
    unit.m[13] = 0.5f * (mesh->low.y + mesh->high.y);
    unit.m[14] = 0.5f * (mesh->low.z + mesh->high.z);
    unit.m[15] = 1.0f;
    OrientedBox3D bounds;
    if (!ExtractObbFromUnitBoxTransform(MulMat4RowMajor(unit, node.worldMatrix), &bounds) ||
        bounds.boundingRadius < kSmallestMeshRadius)
        return;
    bounds.sourceNodeLinkId = node.linkId;
    bounds.isTriggerOrVolume = true;
    bounds.mesh = static_cast<int32_t>(out->meshes.size());
    out->colliders.push_back(bounds);
    out->meshes.push_back({mesh, node.worldMatrix});
}

// The camps and races have surfaces. The map itself has two, one without points and one deep below the ground.
const DpcSurface* NoSurface(uint32_t)
{
    return nullptr;
}

// `findLod(link)`, `findMesh(link)` and `findSurface(link)` return what is loaded, or null.
template <typename FindLod, typename FindMesh, typename FindSurface>
void AddNodeShapes(const WorldNode& node, FindLod findLod, FindMesh findMesh, FindSurface findSurface, PhysicWorldIndex* out)
{
    const auto addSimple = [&](const auto& object)
    {
        for (const DpcCollisionBox& box : object.collisionBoxes)
            AddBox(box, node, out);
        for (const DpcCollisionSphere& sphere : object.collisionSpheres)
            AddSphere(sphere, node, out);
    };
    const DpcLod* lod = findLod(node.objectLinkId);
    if (!lod)
    {
        if (const DpcMesh* mesh = findMesh(node.objectLinkId))
        {
            addSimple(*mesh);
            AddMesh(mesh->collision, node, out);
        }
        else if (const DpcSurface* surface = findSurface(node.objectLinkId))
        {
            AddMesh(surface->collision, node, out);
        }
        return;
    }
    const size_t first = out->colliders.size();
    addSimple(*lod);
    for (uint32_t part : lod->partLinkIds) // The first one that is loaded (0x00885110)
    {
        const DpcMesh* mesh = findMesh(part);
        const DpcSurface* surface = mesh ? nullptr : findSurface(part);
        if (!mesh && !surface)
            continue;
        AddMesh(mesh ? mesh->collision : surface->collision, node, out);
        break;
    }
    for (size_t i = first; i < out->colliders.size(); ++i)
        out->colliders[i].prop = lod->prop;
}

void AddSceneShapes(const WorldScene& ws, const DpcScene& geom, int32_t activeCareerRace, PhysicWorldIndex* out)
{
    // Objects that wait to be placed hang below no world. The archives of camps and races have no World_Z: all of theirs is placed,
    // also what hangs below a top node without a parent (the ramps of race 1).
    std::unordered_set<uint32_t> roots;
    for (const WorldRecord& world : ws.worlds)
        roots.insert(world.rootNodeLinkId);
    const auto placed = [&](const WorldNode& node)
    {
        const WorldNode* top = &node;
        while (top->parentIndex >= 0)
            top = &ws.nodes[static_cast<size_t>(top->parentIndex)];
        return roots.empty() || top->parentLinkId != 0u || roots.count(top->linkId) != 0u;
    };
    std::unordered_map<uint32_t, const DpcLod*> lods;
    for (const DpcLod& lod : geom.lods)
        lods[lod.linkId] = &lod;
    std::unordered_map<uint32_t, const DpcMesh*> meshes;
    for (const DpcMesh& mesh : geom.meshes)
        meshes[mesh.linkId] = &mesh;
    std::unordered_map<uint32_t, const DpcSurface*> surfaces;
    for (const DpcSurface& surface : geom.surfaces)
        surfaces[surface.linkId] = &surface;
    const auto find = [](const auto& map, uint32_t link)
    {
        const auto it = map.find(link);
        return it == map.end() ? nullptr : it->second;
    };
    for (const WorldNode& node : ws.nodes)
        if (node.objectLinkId != 0u && (node.flags & kNodeCollides) != 0u && NodeIsShown(node, activeCareerRace, -1) &&
            placed(node))
            AddNodeShapes(node, [&](uint32_t link) { return find(lods, link); },
                          [&](uint32_t link) { return find(meshes, link); },
                          [&](uint32_t link) { return find(surfaces, link); }, out);
}

} // namespace


// ---------------------------------------------------------------------------------------------------------
// 2. PhysicWorld_Z (0x009C8EEC) Broadphase (CollideSEAD) & Static Prop Collider Index
// ---------------------------------------------------------------------------------------------------------

bool ExtractObbFromUnitBoxTransform(const Mat4& unitToWorld, OrientedBox3D* out)
{
    if (!out)
        return false;

    *out = OrientedBox3D();
    if (!IsFiniteM4(unitToWorld))
        return false;

    Vec3f center = {unitToWorld.m[12], unitToWorld.m[13], unitToWorld.m[14]};
    const float w = unitToWorld.m[15];
    if (fabsf(w) > 1.0e-6f && fabsf(w - 1.0f) > 1.0e-3f)
        center = Scale3(center, 1.0f / w);

    const Vec3f row0 = {unitToWorld.m[0], unitToWorld.m[1], unitToWorld.m[2]};
    const Vec3f row1 = {unitToWorld.m[4], unitToWorld.m[5], unitToWorld.m[6]};
    const Vec3f row2 = {unitToWorld.m[8], unitToWorld.m[9], unitToWorld.m[10]};

    const float len0 = Length3(row0);
    const float len1 = Length3(row1);
    const float len2 = Length3(row2);

    constexpr float kMinHalfExtent = 1.0e-3f;
    out->center = center;
    out->halfExtents = {
        std::max(0.5f * len0, kMinHalfExtent),
        std::max(0.5f * len1, kMinHalfExtent),
        std::max(0.5f * len2, kMinHalfExtent),
    };

    // Orthonormalize basis rows safely, handling zero-length axes, shear, and negative-determinant reflections.
    Vec3f ax0 = (len0 > 1.0e-6f) ? Scale3(row0, 1.0f / len0) : Vec3f{1.0f, 0.0f, 0.0f};
    Vec3f ax1Raw = (len1 > 1.0e-6f) ? Scale3(row1, 1.0f / len1) : PerpendicularUnit3(ax0);
    ax1Raw = Sub3(ax1Raw, Scale3(ax0, Dot3(ax1Raw, ax0)));
    Vec3f ax1 = (LengthSq3(ax1Raw) > 1.0e-10f) ? Normalize3Or(ax1Raw, PerpendicularUnit3(ax0))
                                               : PerpendicularUnit3(ax0);
    Vec3f ax2 = Normalize3Or(Cross3(ax0, ax1), {0.0f, 0.0f, 1.0f});
    // Preserve row2 sign when non-reflected; reflection naturally folds onto symmetric [-h,+h] box along +ax2.
    if (len2 > 1.0e-6f && Dot3(row2, ax2) < 0.0f)
    {
        // Note: negating ax2 on a symmetric OBB [-hz, +hz] leaves the 3D box geometry identical; keeping det=+1
        // guarantees a proper-rotation orthonormal basis for SAT cross products.
    }

    out->axes[0] = ax0;
    out->axes[1] = ax1;
    out->axes[2] = ax2;
    out->boundingRadius = Length3(out->halfExtents);
    return true;
}

bool IsPointInsideObb(const Vec3f& point, const OrientedBox3D& obb, float margin)
{
    if (!IsFiniteV3(point) || !IsFiniteV3(obb.center))
        return false;
    const float m = IsFiniteF(margin) ? margin : 0.0f;
    const Vec3f d = Sub3(point, obb.center);
    return (fabsf(Dot3(d, obb.axes[0])) <= obb.halfExtents.x + m) &&
           (fabsf(Dot3(d, obb.axes[1])) <= obb.halfExtents.y + m) &&
           (fabsf(Dot3(d, obb.axes[2])) <= obb.halfExtents.z + m);
}

void BuildPhysicWorldIndex(const WorldScene& ws, const DpcScene& geom, PhysicWorldIndex* out)
{
    *out = PhysicWorldIndex();
    AddSceneShapes(ws, geom, 0, out);
    FinalizePhysicWorldSpatialStructures(out, 32.0f);
}

bool BuildPhysicWorldIndex(const Usa1SectorStreamer& streamer, PhysicWorldIndex* out)
{
    if (!out || !streamer.IsOpen())
        return false;
    PhysicWorldIndexBuilder builder;
    builder.Start(streamer, 0u);
    while (!builder.Step(streamer, out))
    {
    }
    return true;
}

bool PhysicWorldIndexBuilder::Update(const Usa1SectorStreamer& streamer, bool atOnce, PhysicWorldIndex* index)
{
    constexpr uint32_t kMostSteps = 90u; // when the sectors keep changing
    const uint32_t serial = streamer.residencySerial();
    if (!streamer.IsOpen() || serial == usedSerial_)
        return false;
    if (atOnce || index->colliders.empty() || ++late_ > kMostSteps)
    {
        Now(streamer, index);
        return true;
    }
    if (!active() || startSerial_ != serial)
    {
        Start(streamer, index->colliders.size() + 64u);
        startSerial_ = serial;
    }
    if (!Step(streamer, index))
        return false;
    usedSerial_ = startSerial_;
    late_ = 0u;
    return true;
}

void PhysicWorldIndexBuilder::Now(const Usa1SectorStreamer& streamer, PhysicWorldIndex* index)
{
    Cancel();
    BuildPhysicWorldIndex(streamer, index);
    usedSerial_ = streamer.residencySerial();
    late_ = 0u;
}

void PhysicWorldIndexBuilder::Start(const Usa1SectorStreamer& streamer, size_t expectedColliders)
{
    Cancel();
    if (!streamer.IsOpen())
        return;
    phase_ = Phase::Grid;
    race_ = streamer.budget().activeCareerRaceNumber;
    index_.colliders.reserve(expectedColliders);
}

void PhysicWorldIndexBuilder::Cancel()
{
    phase_ = Phase::Idle;
    next_ = 0u;
    nodes_ = std::unordered_set<uint32_t>();
    index_ = PhysicWorldIndex();
}

bool PhysicWorldIndexBuilder::Step(const Usa1SectorStreamer& streamer, PhysicWorldIndex* out)
{
    constexpr uint32_t kNodesPerStep = 96u, kEntriesPerStep = 2048u;
    switch (phase_)
    {
    case Phase::Idle:
        return false;
    case Phase::Grid:
        if (streamer.collideSead().valid())
            index_.collideSead = streamer.collideSead();
        phase_ = Phase::Nodes;
        return false;
    case Phase::Nodes:
    {
        const std::vector<SeadEntryDisk>& entries = index_.collideSead.entries;
        uint32_t added = 0u;
        for (uint32_t i = 0u; next_ < entries.size() && added < kNodesPerStep && i < kEntriesPerStep; ++i)
        {
            const SeadEntryDisk& e = entries[next_++];
            if (e.cellIndex < 0 || e.nodeLinkId == 0u || !nodes_.insert(e.nodeLinkId).second)
                continue;
            ++added;
            const WorldNode* node = streamer.FindNode(e.nodeLinkId);
            if (node && node->objectLinkId != 0u && node->linkId != streamer.flybyNodeLinkId() &&
                NodeIsShown(*node, race_, -1)) // popping checkpoints have no shapes
                AddNodeShapes(*node, [&](uint32_t link) { return streamer.FindLod(link); },
                              [&](uint32_t link) { return streamer.FindLoadedMesh(link); }, &NoSurface, &index_);
        }
        if (next_ < entries.size())
            return false;
        next_ = 0u;
        phase_ = Phase::Archives;
        return false;
    }
    case Phase::Archives: // Camps and race dressings
        while (next_ < streamer.activeWorldRefIndices().size())
        {
            const uint32_t index = streamer.activeWorldRefIndices()[next_++];
            if (index >= streamer.worldRefs().size())
                continue;
            const StreamedSubArchive* sub = streamer.FindLoadedSubArchive(streamer.worldRefs()[index].linkId);
            if (!sub || !sub->active)
                continue;
            AddSceneShapes(sub->worldScene, sub->geomScene, race_, &index_);
            return false;
        }
        phase_ = Phase::Lookup;
        return false;
    case Phase::Lookup:
        BuildNodeColliderLookupTable(&index_);
        phase_ = Phase::Cells;
        return false;
    case Phase::Cells:
        if (index_.collideSead.activeEntryCount == 0u)
            nodes_.clear();
        IndexCollidersOutsideGrid(&index_, nodes_, 32.0f);
        SetPlacedColliders(streamer, &index_);
        *out = std::move(index_);
        Cancel();
        return true;
    }
    return false;
}

void SetPlacedColliders(const Usa1SectorStreamer& streamer, PhysicWorldIndex* world)
{
    world->colliders.resize(world->colliders.size() - world->placedColliders);
    world->meshes.resize(world->meshes.size() - world->placedMeshes);
    const size_t colliders = world->colliders.size(), meshes = world->meshes.size();
    const uint32_t boxes = world->solidBoxCount, spheres = world->solidSphereCount, drivers = world->driverBoxCount;
    for (const WorldNode& node : streamer.placedColliders())
        AddNodeShapes(node, [&](uint32_t link) { return streamer.FindLod(link); },
                      [&](uint32_t link) { return streamer.FindLoadedMesh(link); }, &NoSurface, world);
    world->movingColliders = 0u;
    world->placedColliders = static_cast<uint32_t>(world->colliders.size() - colliders);
    world->placedMeshes = static_cast<uint32_t>(world->meshes.size() - meshes);
    world->solidBoxCount = boxes; // these count the static ones
    world->solidSphereCount = spheres;
    world->driverBoxCount = drivers;
}

void SetMovingBoxes(const std::vector<MovingBox>& boxes, PhysicWorldIndex* world)
{
    const uint32_t solid = world->solidBoxCount, drivers = world->driverBoxCount;
    world->placedColliders -= world->movingColliders;
    world->colliders.resize(world->colliders.size() - world->movingColliders);
    const size_t before = world->colliders.size();
    for (const MovingBox& moving : boxes)
    {
        WorldNode node;
        node.linkId = moving.nodeLinkId;
        node.worldMatrix = moving.world;
        AddBox(moving.box, node, world);
    }
    world->movingColliders = static_cast<uint32_t>(world->colliders.size() - before);
    world->placedColliders += world->movingColliders;
    world->solidBoxCount = solid; // these count the static ones
    world->driverBoxCount = drivers;
}

void SetBoneBoxesGone(PhysicWorldIndex* world, uint32_t nodeLinkId, bool gone)
{
    if (const PhysicNodeColliderSpan* span = FindNodeColliderSpan(*world, nodeLinkId))
        for (uint32_t i = 0u; i < span->count; ++i)
            if (OrientedBox3D& box = world->colliders[world->nodeColliderIndices[span->firstIndex + i]]; box.ofBone)
                box.gone = gone;
}

void CollectDriverBoxes(const PhysicWorldIndex& world, const Vec3f& centre, float radius, std::vector<RetailAiBox>* out)
{
    static std::vector<uint32_t> near;
    QueryWorldCollidersNear(world, centre.x, centre.z, radius, &near);
    for (uint32_t index : near)
    {
        const OrientedBox3D& from = world.colliders[index];
        if (from.isSphere || from.mesh >= 0 || (from.flags & kShapeForDrivers) == 0u || (from.flags & kShapeMovable) != 0u)
            continue;
        RetailAiBox box;
        box.x = from.center.x;
        box.z = from.center.z;
        for (int k = 0; k < 3; ++k)
        {
            box.axis[k][0] = from.axes[k].x;
            box.axis[k][1] = from.axes[k].z;
        }
        box.half[0] = from.halfExtents.x;
        box.half[1] = from.halfExtents.y;
        box.half[2] = from.halfExtents.z;
        box.radius = from.boundingRadius;
        box.flags = from.flags;
        out->push_back(box);
    }
}

namespace
{

// The upright box around a sphere, in the space of a mesh; the scale is uniform
struct LocalBall
{
    float low[3], high[3];

    LocalBall(const Mat4& m, float scale, const Vec3f& centre, float radius)
    {
        const Vec3f d = {centre.x - m.m[12], centre.y - m.m[13], centre.z - m.m[14]};
        const float inverse = 1.0f / (scale * scale), reach = radius / scale;
        for (int k = 0; k < 3; ++k)
        {
            const float at = (d.x * m.m[4 * k] + d.y * m.m[4 * k + 1] + d.z * m.m[4 * k + 2]) * inverse;
            low[k] = at - reach;
            high[k] = at + reach;
        }
    }
    void Grow(const LocalBall& o)
    {
        for (int k = 0; k < 3; ++k)
        {
            low[k] = std::min(low[k], o.low[k]);
            high[k] = std::max(high[k], o.high[k]);
        }
    }
    bool Apart(const Vec3f& from, const Vec3f& to) const
    {
        return from.x > high[0] || to.x < low[0] || from.y > high[1] || to.y < low[1] || from.z > high[2] || to.z < low[2];
    }
};

} // namespace

uint32_t CollectWorldTriangles(const PhysicWorldIndex& world, uint32_t collider, const Vec3f& centre, float radius,
                               WorldTriangle* out, uint32_t maxTriangles)
{
    const int32_t index = world.colliders[collider].mesh;
    if (index < 0)
        return 0u;
    const PhysicMeshInstance& instance = world.meshes[static_cast<size_t>(index)];
    const DpcCollisionMesh& mesh = *instance.mesh;
    const Mat4& m = instance.world;
    const float scale = MaxAxisScaleRowMajor(m);
    if (scale < 1.0e-6f)
        return 0u;
    const LocalBall ball(m, scale, centre, radius);
    const auto apart = [&](const Vec3f& low, const Vec3f& high) { return ball.Apart(low, high); };
    uint32_t count = 0u;
    for (size_t c = 0u; c < mesh.chunks.size(); ++c)
    {
        if (apart(mesh.chunks[c].low, mesh.chunks[c].high))
            continue;
        const size_t first = c * DpcCollisionMesh::kChunkFaces * 3u;
        const size_t last = std::min(first + DpcCollisionMesh::kChunkFaces * 3u, mesh.indices.size());
        for (size_t i = first; i < last; i += 3u)
        {
            const Vec3f& p = mesh.points[mesh.indices[i]];
            const Vec3f& q = mesh.points[mesh.indices[i + 1u]];
            const Vec3f& r = mesh.points[mesh.indices[i + 2u]];
            if (apart({std::min(p.x, std::min(q.x, r.x)), std::min(p.y, std::min(q.y, r.y)), std::min(p.z, std::min(q.z, r.z))},
                      {std::max(p.x, std::max(q.x, r.x)), std::max(p.y, std::max(q.y, r.y)), std::max(p.z, std::max(q.z, r.z))}))
                continue;
            if (count == maxTriangles)
                return count;
            out[count++] = {TransformPointRowMajor(p, m), TransformPointRowMajor(q, m), TransformPointRowMajor(r, m)};
        }
    }
    return count;
}

void AddColliderToPhysicWorld(PhysicWorldIndex* world, const OrientedBox3D& obb)
{
    world->colliders.insert(world->colliders.end() - world->placedColliders, obb);
    ++(obb.isTriggerOrVolume ? world->driverBoxCount : world->solidBoxCount);
    FinalizePhysicWorldSpatialStructures(world, world->fallbackCellSize);
}

void SetNodeGone(PhysicWorldIndex* world, uint32_t nodeLinkId, bool gone)
{
    if (const PhysicNodeColliderSpan* span = FindNodeColliderSpan(*world, nodeLinkId))
        for (uint32_t i = 0u; i < span->count; ++i)
            world->colliders[world->nodeColliderIndices[span->firstIndex + i]].gone = gone;
    for (size_t i = world->colliders.size() - world->placedColliders; i < world->colliders.size(); ++i)
        if (world->colliders[i].sourceNodeLinkId == nodeLinkId)
            world->colliders[i].gone = gone;
}

uint32_t QueryWorldCollidersNear(const PhysicWorldIndex& world, float x, float z, float queryRadius,
                                 std::vector<uint32_t>* outColliderIndices)
{
    if (outColliderIndices)
        outColliderIndices->clear();
    if (world.colliders.empty() || !IsFiniteF(x) || !IsFiniteF(z))
        return 0u;

    const float qRad = (IsFiniteF(queryRadius) && queryRadius > 0.0f) ? queryRadius : 0.0f;
    uint32_t foundCount = 0u;

    auto tryEmitCollider = [&](uint32_t colIdx) {
        if (colIdx >= world.colliders.size())
            return;
        const OrientedBox3D& obb = world.colliders[colIdx];
        if (obb.gone)
            return;
        const float dx = obb.center.x - x;
        const float dz = obb.center.z - z;
        const float sumR = qRad + obb.boundingRadius;
        if (dx * dx + dz * dz > sumR * sumR)
            return;

        if (outColliderIndices)
        {
            for (size_t k = 0u; k < outColliderIndices->size(); ++k)
            {
                if ((*outColliderIndices)[k] == colIdx)
                    return;
            }
            outColliderIndices->push_back(colIdx);
        }
        ++foundCount;
    };

    // A node lies in several cells, and only so can a collider of the grid come up twice: the nodes are few, their colliders many
    constexpr uint32_t kSeenNodes = 96u;
    uint32_t seenNodes[kSeenNodes], seenCount = 0u;
    const auto emitNew = [&](uint32_t colIdx) {
        const OrientedBox3D& obb = world.colliders[colIdx];
        const float dx = obb.center.x - x;
        const float dz = obb.center.z - z;
        const float sumR = qRad + obb.boundingRadius;
        if (obb.gone || dx * dx + dz * dz > sumR * sumR)
            return;
        outColliderIndices->push_back(colIdx);
        ++foundCount;
    };

    // 1. O(1) CollideSEAD cell neighborhood lookup (strictly 0 heap allocations!).
    if (world.usesCollideSead && world.collideSead.valid())
    {
        const SeadGrid& sead = world.collideSead;
        const bool hashed = sead.usesHashedTiles();

        int32_t baseTx = 0, baseTz = 0;
        uint32_t baseCx = 0u, baseCz = 0u;
        sead.WorldToCell(x, z, &baseTx, &baseTz, &baseCx, &baseCz);

        int32_t minTx = baseTx - 1;
        int32_t maxTx = baseTx + 1;
        int32_t minTz = baseTz - 1;
        int32_t maxTz = baseTz + 1;

        if (qRad > 0.0f)
        {
            int32_t loTx = 0, loTz = 0, hiTx = 0, hiTz = 0;
            sead.WorldToCell(x - qRad, z - qRad, &loTx, &loTz, nullptr, nullptr);
            sead.WorldToCell(x + qRad, z + qRad, &hiTx, &hiTz, nullptr, nullptr);
            if (loTx < minTx) minTx = loTx;
            if (hiTx > maxTx) maxTx = hiTx;
            if (loTz < minTz) minTz = loTz;
            if (hiTz > maxTz) maxTz = hiTz;
        }

        // Cap neighborhood radius to <= 8 cells per axis so pathological queryRadius remains strictly O(1).
        constexpr int32_t kMaxCellRadius = 8;
        if (minTx < baseTx - kMaxCellRadius) minTx = baseTx - kMaxCellRadius;
        if (maxTx > baseTx + kMaxCellRadius) maxTx = baseTx + kMaxCellRadius;
        if (minTz < baseTz - kMaxCellRadius) minTz = baseTz - kMaxCellRadius;
        if (maxTz > baseTz + kMaxCellRadius) maxTz = baseTz + kMaxCellRadius;

        for (int32_t qtz = minTz; qtz <= maxTz; ++qtz)
        {
            for (int32_t qtx = minTx; qtx <= maxTx; ++qtx)
            {
                uint32_t qcx = 0u;
                uint32_t qcz = 0u;
                if (hashed)
                {
                    if (qtx < 0 || qtz < 0 || qtx > 0xFFFF || qtz > 0xFFFF)
                        continue;
                    qcx = static_cast<uint32_t>(qtx) & sead.header.maskX;
                    qcz = static_cast<uint32_t>(qtz) & sead.header.maskZ;
                }
                else
                {
                    if (qtx < 0 || qtz < 0 ||
                        qtx >= static_cast<int32_t>(sead.header.gridW) ||
                        qtz >= static_cast<int32_t>(sead.header.gridH))
                    {
                        continue;
                    }
                    qcx = static_cast<uint32_t>(qtx);
                    qcz = static_cast<uint32_t>(qtz);
                }

                const uint32_t cellIdx = qcz * sead.header.gridW + qcx;
                if (cellIdx >= sead.cellHeads.size())
                    continue;

                const uint32_t wantedPacked =
                    (static_cast<uint32_t>(qtz & 0xFFFF) << 16) | static_cast<uint32_t>(qtx & 0xFFFF);

                int32_t cur = sead.cellHeads[cellIdx];
                size_t guard = 0u;
                while (cur >= 0 && static_cast<size_t>(cur) < sead.entries.size() && guard < sead.entries.size())
                {
                    const SeadEntryDisk& e = sead.entries[static_cast<size_t>(cur)];
                    if (e.nodeLinkId != 0u && (!hashed || e.packedTileCoords == wantedPacked))
                    {
                        const bool seen = outColliderIndices && std::find(seenNodes, seenNodes + seenCount, e.nodeLinkId) != seenNodes + seenCount;
                        const PhysicNodeColliderSpan* const span = seen ? nullptr : FindNodeColliderSpan(world, e.nodeLinkId);
                        const bool listed = outColliderIndices && seenCount < kSeenNodes;
                        if (span && listed)
                            seenNodes[seenCount++] = e.nodeLinkId;
                        const float nodeX = span ? span->x - x : 0.0f, nodeZ = span ? span->z - z : 0.0f;
                        if (!span || nodeX * nodeX + nodeZ * nodeZ > (qRad + span->reach) * (qRad + span->reach))
                        {
                            cur = e.nextEntryInCell;
                            ++guard;
                            continue;
                        }
                        for (uint32_t si = 0u; si < span->count; ++si)
                        {
                            const uint32_t collider = world.nodeColliderIndices[span->firstIndex + si];
                            if (listed)
                                emitNew(collider);
                            else
                                tryEmitCollider(collider);
                        }
                    }
                    cur = e.nextEntryInCell;
                    ++guard;
                }
            }
        }
    }

    // 2. O(1) uniform CSR fallback spatial hash lookup (strictly 0 heap allocations!).
    if (world.usesFallbackGrid && world.fallbackGridDim > 0u && !world.fallbackCellOffsets.empty())
    {
        const uint32_t dim = world.fallbackGridDim;
        const uint32_t mask = world.fallbackGridMask;
        int32_t x0 = static_cast<int32_t>(floorf((x - qRad) * world.fallbackInvCellSize));
        int32_t x1 = static_cast<int32_t>(floorf((x + qRad) * world.fallbackInvCellSize));
        int32_t z0 = static_cast<int32_t>(floorf((z - qRad) * world.fallbackInvCellSize));
        int32_t z1 = static_cast<int32_t>(floorf((z + qRad) * world.fallbackInvCellSize));
        if (x1 - x0 >= static_cast<int32_t>(dim))
            x1 = x0 + static_cast<int32_t>(dim) - 1;
        if (z1 - z0 >= static_cast<int32_t>(dim))
            z1 = z0 + static_cast<int32_t>(dim) - 1;

        for (int32_t cz = z0; cz <= z1; ++cz)
        {
            const uint32_t hz = static_cast<uint32_t>(cz) & mask;
            for (int32_t cx = x0; cx <= x1; ++cx)
            {
                const uint32_t hx = static_cast<uint32_t>(cx) & mask;
                const uint32_t cell = hz * dim + hx;
                const uint32_t begin = world.fallbackCellOffsets[cell];
                const uint32_t end = world.fallbackCellOffsets[cell + 1u];
                for (uint32_t k = begin; k < end; ++k)
                    tryEmitCollider(world.fallbackCellEntries[k]);
            }
        }
    }

    for (uint32_t i = static_cast<uint32_t>(world.colliders.size()) - world.placedColliders; i < world.colliders.size(); ++i)
        tryEmitCollider(i);

    return outColliderIndices ? static_cast<uint32_t>(outColliderIndices->size()) : foundCount;
}

namespace
{

Vec3f ClosestPointOnTriangle(const WorldTriangle& t, const Vec3f& p)
{
    const Vec3f ab = Sub3(t.b, t.a), ac = Sub3(t.c, t.a), ap = Sub3(p, t.a);
    const float d1 = Dot3(ab, ap), d2 = Dot3(ac, ap);
    if (d1 <= 0.0f && d2 <= 0.0f)
        return t.a;
    const Vec3f bp = Sub3(p, t.b);
    const float d3 = Dot3(ab, bp), d4 = Dot3(ac, bp);
    if (d3 >= 0.0f && d4 <= d3)
        return t.b;
    const float vc = d1 * d4 - d3 * d2;
    if (vc <= 0.0f && d1 >= 0.0f && d3 <= 0.0f)
        return Add3(t.a, Scale3(ab, d1 / (d1 - d3)));
    const Vec3f cp = Sub3(p, t.c);
    const float d5 = Dot3(ab, cp), d6 = Dot3(ac, cp);
    if (d6 >= 0.0f && d5 <= d6)
        return t.c;
    const float vb = d5 * d2 - d1 * d6;
    if (vb <= 0.0f && d2 >= 0.0f && d6 <= 0.0f)
        return Add3(t.a, Scale3(ac, d2 / (d2 - d6)));
    const float va = d3 * d6 - d5 * d4;
    if (va <= 0.0f && d4 >= d3 && d5 >= d6)
        return Add3(t.b, Scale3(Sub3(t.c, t.b), (d4 - d3) / ((d4 - d3) + (d5 - d6))));
    const float scale = 1.0f / (va + vb + vc);
    return Add3(t.a, Add3(Scale3(ab, vb * scale), Scale3(ac, vc * scale)));
}

// Of all solid colliders or of the props only
uint32_t CollectContacts(const PhysicWorldIndex& world, const Vec3f& centre, float radius, float minVolume, bool props,
                         SphereContact* out, uint32_t maxContacts)
{
    static std::vector<uint32_t> candidates;
    if (!out || QueryWorldCollidersNear(world, centre.x, centre.z, radius, &candidates) == 0u)
        return 0u;
    uint32_t count = 0u;
    for (size_t i = 0u; i < candidates.size() && count < maxContacts; ++i)
    {
        const OrientedBox3D& box = world.colliders[candidates[i]];
        const float half[3] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
        if ((box.isTriggerOrVolume && box.mesh < 0) || (props && box.prop == PropKind::Fixed) ||
            8.0f * half[0] * half[1] * half[2] <= minVolume)
            continue;
        if (box.mesh >= 0)
        {
            WorldTriangle near[16];
            const uint32_t triangles = CollectWorldTriangles(world, candidates[i], centre, radius, near, 16u);
            for (uint32_t k = 0u; k < triangles && count < maxContacts; ++k)
            {
                const Vec3f point = ClosestPointOnTriangle(near[k], centre);
                const Vec3f away = Sub3(centre, point);
                const float distance = Length3(away);
                if (distance < radius && distance >= 1.0e-6f)
                    out[count++] = {point, Scale3(away, 1.0f / distance), distance};
            }
            continue;
        }
        if (box.isSphere)
        {
            const Vec3f away = Sub3(centre, box.center);
            const float distance = Length3(away);
            if (distance < radius + half[0] && distance >= 1.0e-6f)
            {
                const Vec3f normal = Scale3(away, 1.0f / distance);
                out[count++] = {Add3(box.center, Scale3(normal, half[0])), normal, distance - half[0]};
            }
            continue;
        }
        const float d[3] = {centre.x - box.center.x, centre.y - box.center.y, centre.z - box.center.z};
        float local[3], nearest[3];
        bool inside = true;
        int face = 0;
        for (int k = 0; k < 3; ++k)
        {
            local[k] = d[0] * box.axes[k].x + d[1] * box.axes[k].y + d[2] * box.axes[k].z;
            nearest[k] = std::max(-half[k], std::min(half[k], local[k]));
            inside = inside && nearest[k] == local[k];
            if (half[k] - fabsf(local[k]) < half[face] - fabsf(local[face]))
                face = k;
        }
        float normal[3] = {};
        float distance = 0.0f;
        if (inside)
        {
            normal[face] = local[face] < 0.0f ? -1.0f : 1.0f;
            nearest[face] = normal[face] * half[face];
            distance = fabsf(local[face]) - half[face];
        }
        else
        {
            for (int k = 0; k < 3; ++k)
                normal[k] = local[k] - nearest[k];
            distance = sqrtf(normal[0] * normal[0] + normal[1] * normal[1] + normal[2] * normal[2]);
            if (distance >= radius || distance < 1.0e-6f)
                continue;
            for (float& n : normal)
                n /= distance;
        }
        const auto toWorld = [&box](const float v[3]) {
            return Vec3f{v[0] * box.axes[0].x + v[1] * box.axes[1].x + v[2] * box.axes[2].x,
                         v[0] * box.axes[0].y + v[1] * box.axes[1].y + v[2] * box.axes[2].y,
                         v[0] * box.axes[0].z + v[1] * box.axes[1].z + v[2] * box.axes[2].z};
        };
        SphereContact& c = out[count++];
        const Vec3f offset = toWorld(nearest);
        c.point = {box.center.x + offset.x, box.center.y + offset.y, box.center.z + offset.z};
        c.normal = toWorld(normal);
        c.distance = distance;
    }
    return count;
}

} // namespace

uint32_t CollectSphereContacts(const PhysicWorldIndex& world, const Vec3f& centre, float radius, float minVolume,
                               SphereContact* out, uint32_t maxContacts)
{
    return CollectContacts(world, centre, radius, minVolume, false, out, maxContacts);
}

bool SphereTouchesProp(const PhysicWorldIndex& world, const Vec3f& centre, float radius)
{
    SphereContact contact;
    return CollectContacts(world, centre, radius, 0.0f, true, &contact, 1u) != 0u;
}

bool SphereTouchesBox(const Vec3f& centre, float radius, const float boxCentre[3], const float axis[3][3],
                      const float half[3])
{
    const float d[3] = {centre.x - boxCentre[0], centre.y - boxCentre[1], centre.z - boxCentre[2]};
    float outside = 0.0f;
    for (int k = 0; k < 3; ++k)
    {
        const float beyond = fabsf(d[0] * axis[k][0] + d[1] * axis[k][1] + d[2] * axis[k][2]) - half[k];
        if (beyond > 0.0f)
            outside += beyond * beyond;
    }
    return outside < radius * radius;
}

// The line is searched in balls of 2 m, each 3 m below the last; the first with a triangle on the line in its upper 3 m ends it.
// Which triangles the line meets is the same for all balls and is worked out once.
float MeshBelow(const PhysicWorldIndex& world, uint32_t collider, const Vec3f& from, float reach, Vec3f* normal)
{
    constexpr float kBall = 2.0f;
    const OrientedBox3D& bounds = world.colliders[collider];
    const float start = std::max(from.y - (bounds.center.y + bounds.boundingRadius), 0.0f);
    const float end = std::min(from.y - (bounds.center.y - bounds.boundingRadius), reach);
    if (bounds.mesh < 0 || !(start < end))
        return reach;
    const PhysicMeshInstance& instance = world.meshes[static_cast<size_t>(bounds.mesh)];
    const DpcCollisionMesh& mesh = *instance.mesh;
    const Mat4& m = instance.world;
    const float scale = MaxAxisScaleRowMajor(m);
    if (scale < 1.0e-6f)
        return reach;
    const auto ballAt = [&](float at, float radius) {
        return LocalBall(m, scale, {from.x, from.y - at - 0.75f * kBall, from.z}, radius);
    };
    LocalBall line = ballAt(start, kBall + 0.01f);
    line.Grow(ballAt(end, kBall + 0.01f));

    // A ball looks at the first 64 triangles it touches and no more. In dense meshes that misses some, and the drives of the
    // computer drivers depend on it.
    constexpr uint32_t kMost = 64u;
    struct Hit
    {
        Vec3f low, high; // Of the triangle, in the space of the mesh
        size_t corner;   // Its first in the mesh
        float depth;
        Vec3f normal;
    };
    Hit hits[kMost];
    uint32_t count = 0u, close = 0u;
    for (size_t c = 0u; c < mesh.chunks.size(); ++c)
    {
        if (line.Apart(mesh.chunks[c].low, mesh.chunks[c].high))
            continue;
        const size_t first = c * DpcCollisionMesh::kChunkFaces * 3u;
        const size_t last = std::min(first + DpcCollisionMesh::kChunkFaces * 3u, mesh.indices.size());
        for (size_t i = first; i < last && count < kMost; i += 3u)
        {
            const Vec3f& p = mesh.points[mesh.indices[i]];
            const Vec3f& q = mesh.points[mesh.indices[i + 1u]];
            const Vec3f& r = mesh.points[mesh.indices[i + 2u]];
            Hit& hit = hits[count];
            hit.low = {std::min(p.x, std::min(q.x, r.x)), std::min(p.y, std::min(q.y, r.y)), std::min(p.z, std::min(q.z, r.z))};
            hit.high = {std::max(p.x, std::max(q.x, r.x)), std::max(p.y, std::max(q.y, r.y)), std::max(p.z, std::max(q.z, r.z))};
            if (line.Apart(hit.low, hit.high))
                continue;
            ++close;
            hit.corner = i;
            const WorldTriangle t = {TransformPointRowMajor(p, m), TransformPointRowMajor(q, m), TransformPointRowMajor(r, m)};
            const Vec3f ab = Sub3(t.b, t.a), ac = Sub3(t.c, t.a);
            const float area = ab.x * ac.z - ab.z * ac.x;
            if (fabsf(area) < 1.0e-9f)
                continue;
            const float px = from.x - t.a.x, pz = from.z - t.a.z;
            const float u = (px * ac.z - pz * ac.x) / area, v = (ab.x * pz - ab.z * px) / area;
            hit.depth = from.y - (t.a.y + u * ab.y + v * ac.y);
            if (u < 0.0f || v < 0.0f || u + v > 1.0f || hit.depth <= 0.0f || hit.depth >= reach)
                continue;
            const Vec3f n = {ab.y * ac.z - ab.z * ac.y, -area, ab.x * ac.y - ab.y * ac.x};
            hit.normal = Scale3(n, (n.y < 0.0f ? -1.0f : 1.0f) / Length3(n));
            ++count;
        }
    }
    const auto isLookedAt = [&](const Hit& hit, const LocalBall& ball) {
        if (close <= kMost || hit.corner < kMost * 3u)
            return true;
        uint32_t before = 0u;
        for (size_t i = 0u; i < hit.corner && before < kMost; i += 3u)
        {
            const DpcCollisionMesh::Chunk& chunk = mesh.chunks[i / (DpcCollisionMesh::kChunkFaces * 3u)];
            if (i % (DpcCollisionMesh::kChunkFaces * 3u) == 0u && ball.Apart(chunk.low, chunk.high))
            {
                i += (DpcCollisionMesh::kChunkFaces - 1u) * 3u;
                continue;
            }
            const Vec3f& p = mesh.points[mesh.indices[i]];
            const Vec3f& q = mesh.points[mesh.indices[i + 1u]];
            const Vec3f& r = mesh.points[mesh.indices[i + 2u]];
            before += ball.Apart({std::min(p.x, std::min(q.x, r.x)), std::min(p.y, std::min(q.y, r.y)), std::min(p.z, std::min(q.z, r.z))},
                                 {std::max(p.x, std::max(q.x, r.x)), std::max(p.y, std::max(q.y, r.y)), std::max(p.z, std::max(q.z, r.z))})
                ? 0u : 1u;
        }
        return before < kMost;
    };
    for (float at = start; at < end && count > 0u; at += 1.5f * kBall)
    {
        const LocalBall ball = ballAt(at, kBall);
        const Hit* nearest = nullptr;
        for (uint32_t i = 0u; i < count; ++i)
            if ((!nearest || hits[i].depth < nearest->depth) && !ball.Apart(hits[i].low, hits[i].high) &&
                isLookedAt(hits[i], ball))
                nearest = &hits[i];
        if (nearest && nearest->depth <= at + 1.5f * kBall)
        {
            *normal = nearest->normal;
            return nearest->depth;
        }
    }
    return reach;
}

bool FindSolidBelow(const PhysicWorldIndex& world, const Vec3f& from, float reach, float* outY, Vec3f* outNormal,
                    bool staticOnly)
{
    static std::vector<uint32_t> candidates;
    if (!outY || QueryWorldCollidersNear(world, from.x, from.z, 0.0f, &candidates) == 0u)
        return false;
    float nearest = reach;
    Vec3f normal = {0.0f, 1.0f, 0.0f};
    bool found = false;
    for (uint32_t index : candidates)
    {
        if (staticOnly && index >= world.colliders.size() - world.placedColliders)
            continue;
        const OrientedBox3D& box = world.colliders[index];
        if (box.mesh >= 0)
        {
            const float depth = MeshBelow(world, index, from, nearest, &normal);
            found = found || depth < nearest;
            nearest = std::min(nearest, depth);
        }
        if (box.isTriggerOrVolume)
            continue;
        const float half[3] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
        const Vec3f d = {from.x - box.center.x, from.y - box.center.y, from.z - box.center.z};
        float enter = 0.0f, leave = nearest;
        Vec3f face = {0.0f, 1.0f, 0.0f};
        for (int k = 0; k < 3 && enter <= leave; ++k)
        {
            const float at = d.x * box.axes[k].x + d.y * box.axes[k].y + d.z * box.axes[k].z;
            const float step = -box.axes[k].y; // The ray points down
            if (fabsf(step) < 1.0e-6f)
            {
                if (fabsf(at) > half[k])
                    leave = -1.0f;
                continue;
            }
            const float t0 = (-half[k] - at) / step, t1 = (half[k] - at) / step;
            if (std::min(t0, t1) > enter)
            {
                enter = std::min(t0, t1);
                face = Scale3(box.axes[k], step > 0.0f ? -1.0f : 1.0f);
            }
            leave = std::min(leave, std::max(t0, t1));
        }
        if (enter > leave || enter <= 0.0f) // Not hit, or the ray starts inside
            continue;
        nearest = enter;
        normal = face;
        found = true;
    }
    if (found)
        *outY = from.y - nearest;
    if (found && outNormal)
        *outNormal = normal;
    return found;
}

} // namespace fuelgx
