// tests/physic_collision_test.cpp
//
// Host unit & retail archive verification test for Stage E6c (fuelgx/physic_collision.h):
//   1. Boxes, spheres and faces of Lod_Z and Mesh_Z: which are solid, which objects are placed, queries without
//      a heap allocation
//   2. ExtractObbFromUnitBoxTransform (what the boxes do to a vehicle: vehicle_specs_test)
//   3. The collision shapes of WORLD/CHALGE1.DPC and WORLD/USA1.DPC (Usa1SectorStreamer) when present at $FUEL_GAME_DIR or $HOME/Projects/fuel-game (skipping cleanly if absent)
//
// Zero retail game bytes, strings, or extracted assets are embedded in this file.

#include "fuelgx/physic_collision.h"

#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <algorithm>
#include <atomic>
#include <new>
#include <string>
#include <vector>
#include "retail_path.h"

// Global allocation counter used to prove QueryWorldCollidersNear performs 0 heap allocations when pre-reserved.
static std::atomic<uint64_t> g_heapAllocCount{0};

void* operator new(size_t sz)
{
    g_heapAllocCount.fetch_add(1u, std::memory_order_relaxed);
    void* p = malloc(sz > 0u ? sz : 1u);
    if (!p)
        abort();
    return p;
}

void* operator new[](size_t sz)
{
    g_heapAllocCount.fetch_add(1u, std::memory_order_relaxed);
    void* p = malloc(sz > 0u ? sz : 1u);
    if (!p)
        abort();
    return p;
}

void operator delete(void* p) noexcept
{
    free(p);
}

void operator delete[](void* p) noexcept
{
    free(p);
}

void operator delete(void* p, size_t) noexcept
{
    free(p);
}

void operator delete[](void* p, size_t) noexcept
{
    free(p);
}

namespace
{

using namespace fuelgx;

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                           \
    do                                                                             \
    {                                                                              \
        ++g_checks;                                                                \
        if (!(cond))                                                               \
        {                                                                          \
            fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                 \
            fprintf(stderr, __VA_ARGS__);                                          \
            fprintf(stderr, "\n");                                                 \
            ++g_failures;                                                          \
        }                                                                          \
    } while (0)

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

std::string FindRetailGameDir()
{
    if (const char* env = getenv("FUEL_GAME_DIR"))
    {
        if (env[0] != '\0' && DirExists(env))
            return std::string(env);
    }
    const std::string defaultPath = RetailRoot();
    if (DirExists(defaultPath))
        return defaultPath;
    if (const char* home = getenv("HOME"))
    {
        const std::string homePath = std::string(home) + "/Projects/fuel-game";
        if (DirExists(homePath))
            return homePath;
    }
    return std::string();
}

Mat4 MakeDiagTransMat4(float sx, float sy, float sz, float tx, float ty, float tz)
{
    Mat4 m = {};
    m.m[0]  = sx;
    m.m[5]  = sy;
    m.m[10] = sz;
    m.m[12] = tx;
    m.m[13] = ty;
    m.m[14] = tz;
    m.m[15] = 1.0f;
    return m;
}

void AppendVertex(DpcVertexStream* vb, const Vec3f& p)
{
    const size_t at = vb->bytes.size();
    vb->bytes.resize(at + 12u);
    memcpy(vb->bytes.data() + at, &p, 12u);
    vb->stride = 12u;
    ++vb->vertexCount;
}

WorldNode MakeNode(uint32_t link, uint32_t parent, uint32_t object, const Vec3f& at, uint32_t flags)
{
    WorldNode n;
    n.linkId = link;
    n.parentLinkId = parent;
    n.objectLinkId = object;
    n.localTranslation = at;
    n.flags = flags;
    n.worldMatrix = MakeDiagTransMat4(1.0f, 1.0f, 1.0f, at.x, at.y, at.z);
    return n;
}

// ---------------------------------------------------------------------------------------------------------
// Test 1: Boxes, spheres and faces of objects as the game reads them
// ---------------------------------------------------------------------------------------------------------

void TestCollisionShapes()
{
    constexpr uint32_t kCollides = 0x08000000u;
    DpcScene geom;
    DpcLod lod;
    lod.linkId = 0x301u;
    DpcCollisionBox box; // 2 x 1 x 6 m, turned so that its long side runs along x
    box.rows[0][2] = 1.0f;
    box.rows[1][1] = 1.0f;
    box.rows[2][0] = -1.0f;
    box.rows[0][3] = 10.0f;
    box.rows[1][3] = 0.5f;
    box.half[0] = 1.0f, box.half[1] = 0.5f, box.half[2] = 3.0f;
    box.flags = 7u;
    DpcCollisionBox skew = box; // The rows are the axes: this long side points to (0.6, 0, 0.8)
    const float turned[3][4] = {{0.8f, 0.0f, -0.6f, -40.0f}, {0.0f, 1.0f, 0.0f, 0.5f}, {0.6f, 0.0f, 0.8f, 0.0f}};
    std::copy(&turned[0][0], &turned[0][0] + 12, &skew.rows[0][0]);
    lod.collisionBoxes = {box, box, box, skew};
    lod.collisionBoxes[1].flags = 0x08000000u; // For the drivers only
    lod.collisionBoxes[2].flags = 0x20u;       // For neither
    DpcCollisionSphere ball;
    ball.center = {-5.0f, 1.0f, 0.0f};
    ball.radius = 2.0f;
    ball.flags = 7u;
    lod.collisionSpheres = {ball, ball};
    lod.collisionSpheres[1].flags = 0u;
    lod.partLinkIds = {0x400u, 0x401u}; // The first one is not loaded
    geom.lods.push_back(lod);

    // A ramp of two triangles; the faces of the second material let everything through
    DpcMesh mesh;
    mesh.linkId = 0x401u;
    mesh.collisionPoints = {{99.0f, 99.0f, 99.0f}, // Belongs to no face
                            {0.0f, 0.0f, 20.0f}, {4.0f, 0.0f, 20.0f}, {0.0f, 2.0f, 24.0f}, {4.0f, 2.0f, 24.0f}};
    mesh.vbs.resize(1u); // The drawn vertices have another order
    for (int i = 0; i < 12; ++i)
        AppendVertex(&mesh.vbs[0], {50.0f * i, 0.0f, 0.0f});
    mesh.materialLinkIds = {0x501u, 0x502u};
    const uint16_t faces[4][4] = {{1, 2, 3, 0}, {2, 4, 3, 0}, {0, 1, 2, 1}, {1, 2, 9, 0}};
    for (const auto& f : faces)
    {
        DpcCollisionFace face;
        std::copy(f, f + 3, face.points);
        face.material = f[3];
        mesh.collisionFaces.push_back(face);
    }
    BuildCollisionMesh(&mesh, [](void*, uint32_t material) { return material == 0x501u; }, nullptr);
    CHECK(mesh.collisionFaces.empty() && mesh.collision && mesh.collision->indices.size() == 6u &&
              mesh.collision->points.size() == 4u && mesh.collision->chunks.size() == 1u,
          "faces of solid materials with points that exist");
    CHECK(mesh.collision && mesh.collision->high.y == 2.0f && mesh.collision->high.z == 24.0f, "bounds of the solid faces");
    geom.meshes.push_back(mesh);

    WorldScene ws;
    WorldRecord world;
    world.rootNodeLinkId = 0x100u;
    ws.worlds.push_back(world);
    ws.nodes.push_back(MakeNode(0x100u, 0u, 0u, {0.0f, 0.0f, 0.0f}, 0u));
    ws.nodes.push_back(MakeNode(0x101u, 0x100u, 0x301u, {100.0f, 0.0f, 50.0f}, kCollides));
    ws.nodes.push_back(MakeNode(0x102u, 0x100u, 0x301u, {300.0f, 0.0f, 50.0f}, 0u)); // Does not collide
    ws.nodes.push_back(MakeNode(0x200u, 0u, 0x301u, {0.0f, 0.0f, 0.0f}, kCollides)); // Waits to be placed
    ws.nodes[1].parentIndex = ws.nodes[2].parentIndex = 0;

    PhysicWorldIndex index;
    BuildPhysicWorldIndex(ws, geom, &index);
    CHECK(index.solidBoxCount == 2u && index.driverBoxCount == 1u && index.solidSphereCount == 1u && index.meshes.size() == 1u &&
              index.colliders.size() == 5u,
          "two boxes, one driver box, one sphere and one mesh, got %u %u %u %u", index.solidBoxCount, index.driverBoxCount,
          index.solidSphereCount, static_cast<unsigned>(index.meshes.size()));

    std::vector<uint32_t> hits;
    hits.reserve(16u);
    WorldTriangle near[8];
    const uint64_t before = g_heapAllocCount.load(std::memory_order_relaxed);
    const uint32_t boxes = QueryWorldCollidersNear(index, 110.0f, 50.0f, 0.5f, &hits);
    const uint32_t none = QueryWorldCollidersNear(index, 310.0f, 50.0f, 5.0f, &hits) +
                          QueryWorldCollidersNear(index, 10.0f, 0.0f, 5.0f, &hits);
    uint32_t onRamp = 0u, beside = 0u;
    for (uint32_t i = 0u; i < index.colliders.size(); ++i)
    {
        onRamp += CollectWorldTriangles(index, i, {101.0f, 0.5f, 71.0f}, 0.4f, near, 8u);
        beside += CollectWorldTriangles(index, i, {101.0f, 0.5f, 60.0f}, 2.0f, near, 8u);
    }
    CHECK(g_heapAllocCount.load(std::memory_order_relaxed) == before, "queries must not allocate");
    CHECK(boxes == 2u && none == 0u, "found %u near the boxes and %u elsewhere", boxes, none);
    CHECK(onRamp == 2u && beside == 0u, "triangles by their bounds: %u and %u", onRamp, beside);

    // The camera sees the same shapes; the boxes for drivers are not solid
    SphereContact c[4];
    CHECK(CollectSphereContacts(index, {110.0f, 0.5f, 51.2f}, 0.5f, 1.0f, c, 4u) == 1u && fabsf(c[0].distance - 0.2f) < 1e-4f,
          "short side of the turned box");
    CHECK(CollectSphereContacts(index, {95.0f, 3.5f, 50.0f}, 1.0f, 1.0f, c, 4u) == 1u && fabsf(c[0].distance - 0.5f) < 1e-4f &&
              c[0].normal.y > 0.999f,
          "above the sphere");
    CHECK(CollectSphereContacts(index, {102.0f, 1.5f, 72.0f}, 0.6f, 1.0f, c, 4u) == 2u &&
              fabsf(std::min(c[0].distance, c[1].distance) - 0.5f * cosf(atanf(0.5f))) < 1e-4f,
          "above the ramp: %.3f %.3f", c[0].distance, c[1].distance);
    float top = 0.0f;
    CHECK(FindSolidBelow(index, {101.0f, 50.0f, 72.0f}, 100.0f, &top) && fabsf(top - 1.0f) < 1e-4f, "ramp below: %.3f", top);
    Vec3f facing;
    CHECK(FindSolidBelow(index, {101.0f, 50.0f, 72.0f}, 100.0f, &top, &facing) && fabsf(facing.y - cosf(atanf(0.5f))) < 1e-4f &&
              FindSolidBelow(index, {61.6f, 50.0f, 52.1f}, 100.0f, &top, &facing) && facing.y > 0.999f,
          "normals of the ramp and of the box");
    CHECK(!FindSolidBelow(index, {106.0f, 50.0f, 72.0f}, 100.0f, &top), "beside the ramp");
    CHECK(FindSolidBelow(index, {61.6f, 50.0f, 52.1f}, 100.0f, &top) && fabsf(top - 1.0f) < 1e-4f &&
              !FindSolidBelow(index, {58.4f, 50.0f, 52.1f}, 100.0f, &top),
          "the skew box lies along its third row");

    // What the computer drivers look at: boxes with any of the flags 0x0C000007 that cannot be knocked over
    std::vector<RetailAiBox> seen;
    CollectDriverBoxes(index, {110.0f, 0.0f, 50.0f}, 20.0f, &seen);
    CHECK(seen.size() == 2u && fabsf(seen[0].half[2] - 3.0f) < 1e-4f && fabsf(fabsf(seen[0].axis[2][0]) - 1.0f) < 1e-4f,
          "boxes for the drivers, got %u", static_cast<unsigned>(seen.size()));

    index = PhysicWorldIndex();
    ws.nodes[1].shownInRace = 5;
    BuildPhysicWorldIndex(ws, geom, &index);
    CHECK(index.colliders.empty(), "objects of a career race stay away in the free ride");

    // An archive of a race or camp has no World_Z: its top node hangs below nothing, and all below it is placed
    WorldScene archive;
    archive.nodes = {MakeNode(0x100u, 0u, 0u, {0.0f, 0.0f, 0.0f}, kCollides),
                     MakeNode(0x101u, 0x100u, 0x301u, {100.0f, 0.0f, 50.0f}, kCollides)};
    archive.nodes[1].parentIndex = 0;
    BuildPhysicWorldIndex(archive, geom, &index);
    CHECK(index.solidBoxCount == 2u && index.solidSphereCount == 1u && index.meshes.size() == 1u &&
              FindSolidBelow(index, {101.0f, 50.0f, 72.0f}, 100.0f, &top),
          "objects of an archive without a world are solid, got %u boxes", index.solidBoxCount);
}

// The deck of a bridge that is a Surface_Z (0x00811BC0): one patch, 10 m x 20 m, 5 m up, with a hump of 3 m in the middle
void TestSurfaceShapes()
{
    constexpr uint32_t kCollides = 0x08000000u;
    DpcScene geom;
    DpcSurface deck;
    deck.linkId = 0x401u;
    const Vec3f corner[4] = {{0.0f, 5.0f, 0.0f}, {0.0f, 5.0f, 20.0f}, {10.0f, 5.0f, 20.0f}, {10.0f, 5.0f, 0.0f}};
    deck.points.assign(corner, corner + 4);
    DpcSurfacePatch patch;
    patch.materialLinkId = 0x501u;
    patch.flags = 1u << 7 | 1u << 9; // Two cells either way
    for (uint16_t k = 0u; k < 4u; ++k)
    {
        const Vec3f a = corner[k], b = corner[(k + 1u) % 4u];
        const float up = k % 2u == 0u ? 4.0f : 0.0f; // The long edges are bent: 3/4 of it at their middle
        for (const float t : {1.0f / 3.0f, 2.0f / 3.0f})
            deck.points.push_back({a.x + (b.x - a.x) * t, a.y + up, a.z + (b.z - a.z) * t});
        const uint16_t first = static_cast<uint16_t>(4u + 2u * k);
        const bool back = k == 1u || k == 2u;
        DpcSurfaceEdge edge;
        edge.p0 = back ? static_cast<uint16_t>((k + 1u) % 4u) : k;
        edge.p1 = back ? k : static_cast<uint16_t>((k + 1u) % 4u);
        edge.ctrl0 = back ? static_cast<uint16_t>(first + 1u) : first;
        edge.ctrl1 = back ? first : static_cast<uint16_t>(first + 1u);
        deck.edges.push_back(edge);
        patch.edgeIndices[k] = k;
        patch.flags |= back ? static_cast<uint16_t>(2u << k) : 0u;
    }
    DpcSurfacePatch air = patch;
    air.materialLinkId = 0x502u;
    deck.patches = {air, patch};
    BuildSurfaceCollision(&deck, [](void*, uint32_t material) { return material == 0x501u; }, nullptr);
    CHECK(deck.collision && deck.collision->indices.size() == 24u && deck.collision->points.size() == 9u, "two by two cells of two faces");
    CHECK(deck.collision && deck.collision->low.y == 5.0f && fabsf(deck.collision->high.y - 8.0f) < 1e-4f && deck.collision->high.x == 10.0f &&
              deck.collision->high.z == 20.0f,
          "bounds of the deck");
    geom.surfaces.push_back(deck);
    DpcLod lod;
    lod.linkId = 0x301u;
    lod.partLinkIds = {0x400u, 0x401u}; // The first one is not loaded
    geom.lods.push_back(lod);

    WorldScene ws;
    WorldRecord world;
    world.rootNodeLinkId = 0x100u;
    ws.worlds.push_back(world);
    ws.nodes.push_back(MakeNode(0x100u, 0u, 0u, {0.0f, 0.0f, 0.0f}, 0u));
    ws.nodes.push_back(MakeNode(0x101u, 0x100u, 0x401u, {100.0f, 0.0f, 50.0f}, kCollides));
    ws.nodes.push_back(MakeNode(0x102u, 0x100u, 0x301u, {300.0f, 0.0f, 50.0f}, kCollides));
    ws.nodes[1].parentIndex = ws.nodes[2].parentIndex = 0;
    PhysicWorldIndex index;
    BuildPhysicWorldIndex(ws, geom, &index);
    for (uint32_t i = 1u; i < 3u; ++i)
    {
        // MakeNode turns the node; its middle and one corner
        const Mat4& m = ws.nodes[i].worldMatrix;
        const Vec3f at = {5.0f * m.m[0] + 10.0f * m.m[8] + m.m[12], 0.0f, 5.0f * m.m[2] + 10.0f * m.m[10] + m.m[14]};
        float y = 0.0f;
        Vec3f normal;
        CHECK(FindSolidBelow(index, {at.x, 10.0f, at.z}, 100.0f, &y, &normal) && fabsf(y - 8.0f) < 1e-3f && normal.y > 0.7f,
              "node %u: the deck is at %.2f", i, y);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Test 2: ExtractObbFromUnitBoxTransform
// ---------------------------------------------------------------------------------------------------------

void TestObbExtraction()
{
    // Rotated + non-uniformly scaled unit cube [-0.5, +0.5]^3 (lengths 6, 4, 10 -> halfExtents 3, 2, 5)
    const float ang = 0.62f;
    const float ca = cosf(ang);
    const float sa = sinf(ang);
    Mat4 m = {};
    m.m[0] =  6.0f * ca; m.m[1] = 0.0f; m.m[2]  = -6.0f * sa;
    m.m[4] =  0.0f;      m.m[5] = 4.0f; m.m[6]  =  0.0f;
    m.m[8] = 10.0f * sa; m.m[9] = 0.0f; m.m[10] = 10.0f * ca;
    m.m[12] = 12.5f;     m.m[13] = 3.25f; m.m[14] = -8.75f; m.m[15] = 1.0f;

    OrientedBox3D obb;
    CHECK(ExtractObbFromUnitBoxTransform(m, &obb), "ExtractObbFromUnitBoxTransform failed");
    CHECK(fabsf(obb.center.x - 12.5f) < 1e-4f && fabsf(obb.center.y - 3.25f) < 1e-4f &&
              fabsf(obb.center.z + 8.75f) < 1e-4f,
          "Extracted OBB center mismatch");
    CHECK(fabsf(obb.halfExtents.x - 3.0f) < 1e-4f && fabsf(obb.halfExtents.y - 2.0f) < 1e-4f &&
              fabsf(obb.halfExtents.z - 5.0f) < 1e-4f,
          "Extracted OBB halfExtents mismatch");

    // Reflection + zero-length degeneracy handling
    Mat4 degen = MakeDiagTransMat4(-4.0f, 0.0f, 2.0f, 1.0f, 2.0f, 3.0f);
    OrientedBox3D degenObb;
    CHECK(ExtractObbFromUnitBoxTransform(degen, &degenObb), "Degenerate OBB extraction failed");
    CHECK(degenObb.halfExtents.x > 0.0f && degenObb.halfExtents.y > 0.0f && degenObb.halfExtents.z > 0.0f,
          "Degenerate halfExtents must stay strictly positive");
}

// ---------------------------------------------------------------------------------------------------------
// Test 3: The collision shapes of the retail worlds, if they are there
// ---------------------------------------------------------------------------------------------------------

void TestRetailWorlds()
{
    const std::string gameDir = FindRetailGameDir();
    const std::string challenge = gameDir + "/WORLD/CHALGE1.DPC", usa1 = gameDir + "/WORLD/USA1.DPC";
    if (gameDir.empty() || !FileExists(challenge) || !FileExists(usa1))
    {
        printf("[physic_collision_test] retail worlds not found; skipped\n");
        return;
    }
    {
        // Every object with shapes waits to be placed
        WorldScene ws;
        DpcScene geom;
        PhysicWorldIndex index;
        CHECK(LoadWorldSceneFromFile(challenge.c_str(), &ws) && LoadDpcSceneFromFile(challenge.c_str(), &geom), "CHALGE1.DPC");
        BuildPhysicWorldIndex(ws, geom, &index);
        CHECK(index.colliders.empty(), "CHALGE1.DPC places nothing solid, got %u", static_cast<unsigned>(index.colliders.size()));
    }
    Usa1SectorStreamer streamer;
    CHECK(streamer.Open(usa1.c_str(), (gameDir + "/WORLD").c_str()), "USA1.DPC");
    streamer.UpdateAtPosition(-51232.0f, -30272.0f); // First camp
    PhysicWorldIndex index;
    CHECK(BuildPhysicWorldIndex(streamer, &index), "USA1.DPC index");
    printf("[physic_collision_test] USA1.DPC: %u boxes, %u for drivers, %u spheres, %u meshes\n", index.solidBoxCount,
           index.driverBoxCount, index.solidSphereCount, static_cast<unsigned>(index.meshes.size()));
    CHECK(index.usesCollideSead && index.solidBoxCount > 1000u && index.driverBoxCount > 10u && index.solidSphereCount > 10u &&
              !index.meshes.empty(),
          "boxes, driver boxes, spheres and meshes are all there");
    // The hand-sized sheets that are never drawn are left out (kSmallestMeshRadius)
    const uint32_t tiny = static_cast<uint32_t>(std::count_if(index.colliders.begin(), index.colliders.end(), [](const OrientedBox3D& box) {
        return box.mesh >= 0 && box.boundingRadius < 0.12f;
    }));
    CHECK(tiny == 0u, "%u meshes too small to see", tiny);
    // Boxes on the bones of a skin (Ferme02 of the races), without those the object has itself (a camp flag)
    const DpcLod* barn = streamer.FindLod(0x6C3C3628u);
    const DpcLod* flag = streamer.FindLod(0x08EACB4Au);
    CHECK(barn && barn->collisionBoxes.size() == 4u && flag && flag->collisionBoxes.size() == 4u, "boxes on bones");
    // The posts of popping checkpoints have no shapes, so the colliders do not change with the gates
    streamer.SetActiveCareerRaceNumber(3);
    for (int i = 0; i < 2; ++i)
        streamer.UpdateAtPosition(-51400.0f, -30250.0f);
    for (int gate = -1; gate < 8; ++gate)
    {
        uint32_t shown = 0u, shapes = 0u;
        for (const WorldNode& n : streamer.nodes())
            if (n.shownAtGate >= 0 && NodeIsShown(n, 3, gate))
            {
                ++shown;
                const DpcLod* lod = streamer.FindLod(n.objectLinkId);
                const DpcMesh* mesh = lod && !lod->partLinkIds.empty() ? streamer.FindLoadedMesh(lod->partLinkIds[0]) : nullptr;
                shapes += lod && (!mesh || mesh->collision || !lod->collisionBoxes.empty() || !lod->collisionSpheres.empty()) ? 1u : 0u;
            }
        CHECK(shown == (gate >= 0 && gate < 7 ? 3u : 0u) && shapes == 0u, "gate %d: the check and its two posts, got %u", gate,
              shown);
    }
    streamer.SetActiveCareerRaceNumber(-1);

    // The F14 is placed at the origin and hidden there until it flies; then it is loaded wherever it is
    const uint32_t f14 = streamer.flybyNodeLinkId();
    CHECK(f14 == 0x724BF776u && !NodeIsShown(*streamer.FindNode(f14), -1, -1), "F14 %08x", f14);
    Mat4 sky = MakeDiagTransMat4(1.0f, 1.0f, 1.0f, -51300.0f, 700.0f, -30200.0f);
    // The mesh is there before the flight starts: nothing is read for it in the step that shows it
    CHECK(streamer.FindLoadedMesh(0xFEA1F0C2u) != nullptr, "F14 loaded before it flies");
    streamer.SetFlyby(&sky);
    streamer.UpdateAtPosition(-51232.0f, -30272.0f);
    CHECK(streamer.FindLoadedMesh(0xFEA1F0C2u) && NodeIsShown(*streamer.FindNode(f14), -1, -1), "F14 in flight");
    streamer.SetFlyby(nullptr);
    CHECK(!NodeIsShown(*streamer.FindNode(f14), -1, -1), "F14 is gone");
    BuildPhysicWorldIndex(streamer, &index);

    // In portions: the same index, and the old one until the last step. When the sectors change meanwhile it starts again.
    {
        const auto same = [](const PhysicWorldIndex& a, const PhysicWorldIndex& b)
        {
            return a.colliders.size() == b.colliders.size() && a.meshes.size() == b.meshes.size() &&
                   a.solidBoxCount == b.solidBoxCount && a.placedColliders == b.placedColliders &&
                   a.nodeColliderIndices == b.nodeColliderIndices && a.fallbackCellEntries == b.fallbackCellEntries &&
                   a.fallbackCellOffsets == b.fallbackCellOffsets &&
                   std::equal(a.colliders.begin(), a.colliders.end(), b.colliders.begin(),
                              [](const OrientedBox3D& x, const OrientedBox3D& y)
                              { return x.sourceNodeLinkId == y.sourceNodeLinkId && x.mesh == y.mesh && x.center.x == y.center.x &&
                                       x.center.z == y.center.z; });
        };
        PhysicWorldIndexBuilder builder;
        PhysicWorldIndex portions, whole;
        CHECK(builder.Update(streamer, false, &portions) && same(portions, index), "an empty index is built at once");
        CHECK(!builder.Update(streamer, false, &portions), "nothing to do while the sectors stay");
        uint32_t places = 0u; // nothing is evicted here, so other sectors means a place not seen yet
        const auto change = [&]()
        {
            const uint32_t before = streamer.residencySerial();
            for (int i = 0; i < 60 && streamer.residencySerial() == before; ++i, ++places)
                streamer.UpdateAtPosition(-55000.0f + 2500.0f * static_cast<float>(places % 44u),
                                          -45000.0f + 9000.0f * static_cast<float>(places / 44u));
            CHECK(streamer.residencySerial() != before, "other sectors at place %u", places);
        };
        change();
        const size_t old = portions.colliders.size();
        for (uint32_t i = 0u; i < 5u; ++i)
            CHECK(!builder.Update(streamer, false, &portions) && builder.active() && portions.colliders.size() == old,
                  "the old index until the last step");
        change();
        BuildPhysicWorldIndex(streamer, &whole);
        uint32_t steps = 1u;
        for (; !builder.Update(streamer, false, &portions) && steps < 100u; ++steps)
            CHECK(portions.colliders.size() == old, "the old index until the last step");
        CHECK(steps > 5u && steps < 60u && !builder.active() && same(portions, whole), "after a restart: %u portions", steps);
        CHECK(!builder.Update(streamer, false, &portions), "up to date after the restart");
        printf("[physic_collision_test] index in %u portions\n", steps);
        // Sectors that keep changing before a build is done: the index comes all the same
        bool built = false;
        for (steps = 0u; steps < 120u && !built; ++steps)
        {
            if (steps % 5u == 0u)
                change();
            built = builder.Update(streamer, false, &portions);
        }
        BuildPhysicWorldIndex(streamer, &whole);
        CHECK(built && steps == 91u && same(portions, whole), "sectors that keep changing: %u steps", steps);
    }

    // Large meshes ask for no more triangles than the vehicle step takes
    static WorldTriangle near[2048];
    uint32_t most = 0u;
    for (uint32_t i = 0u; i < index.colliders.size(); ++i)
        if (const int32_t m = index.colliders[i].mesh; m >= 0 && index.colliders[i].boundingRadius > 3.0f)
            for (size_t p = 0u; p < index.meshes[static_cast<size_t>(m)].mesh->points.size(); p += 7u)
            {
                const PhysicMeshInstance& mesh = index.meshes[static_cast<size_t>(m)];
                const Vec3f& v = mesh.mesh->points[p];
                const float* m4 = mesh.world.m;
                const Vec3f at = {v.x * m4[0] + v.y * m4[4] + v.z * m4[8] + m4[12], v.x * m4[1] + v.y * m4[5] + v.z * m4[9] + m4[13],
                                  v.x * m4[2] + v.y * m4[6] + v.z * m4[10] + m4[14]};
                const uint32_t n = CollectWorldTriangles(index, i, at, 3.5f, near, 2048u);
                most = std::max(most, n);
            }
    CHECK(most > 10u && most < 4096u, "at most %u triangles within 3.5 m", most);
    // A mesh placed without a Lod_Z has the boxes of its header (camp in the valley)
    for (int i = 0; i < 4; ++i)
        streamer.UpdateAtPosition(23747.0f, -50639.0f);
    CHECK(BuildPhysicWorldIndex(streamer, &index), "USA1.DPC index in the valley");
    CHECK(std::count_if(index.colliders.begin(), index.colliders.end(),
                        [](const OrientedBox3D& c) { return c.sourceNodeLinkId == 0x7AB29FB9u && c.mesh < 0; }) == 3,
          "boxes of a placed mesh");
    // A canyon bridge (far-visible node, outside the DisplaySEAD): solid at the height of its deck.
    for (int i = 0; i < 4; ++i)
        streamer.UpdateAtPosition(22830.0f, 62485.0f);
    CHECK(BuildPhysicWorldIndex(streamer, &index), "USA1.DPC index at the bridge");
    uint32_t bridgeTriangles = 0u;
    WorldTriangle found[256];
    for (uint32_t c = 0u; c < index.colliders.size(); ++c)
        bridgeTriangles += CollectWorldTriangles(index, c, {22830.0f, 1341.0f, 62485.0f}, 60.0f, found, 256u);
    CHECK(bridgeTriangles > 50u, "bridge without collision");

    // The scenery of race 1 with its ramps, below a top node without a parent: in version 1.0 all of it was drawn and none solid
    streamer.SetActiveCareerRaceNumber(1);
    for (int i = 0; i < 4; ++i)
        streamer.UpdateAtPosition(-52038.0f, -29715.0f);
    CHECK(BuildPhysicWorldIndex(streamer, &index), "USA1.DPC index in race 1");
    const StreamedSubArchive* scenery = nullptr;
    for (const uint32_t at : streamer.activeWorldRefIndices())
        if (streamer.worldRefs()[at].archiveBasename.rfind("USA1_REGION_HABILLAGE_CR1_", 0u) == 0u)
            scenery = streamer.FindLoadedSubArchive(streamer.worldRefs()[at].linkId);
    CHECK(scenery != nullptr, "the scenery of race 1 is loaded");
    uint32_t solid = 0u, ramps = 0u;
    for (size_t i = 0u; scenery && i < scenery->worldScene.nodes.size(); ++i)
    {
        const WorldNode& n = scenery->worldScene.nodes[i];
        const auto ofNode = [&n](const OrientedBox3D& c) { return c.sourceNodeLinkId == n.linkId; };
        solid += n.objectLinkId != 0u && std::any_of(index.colliders.begin(), index.colliders.end(), ofNode) ? 1u : 0u;
        float top = 0.0f;
        for (const uint32_t ramp : {0xA07A0127u, 0xB33B5153u, 0x5AAD6BA5u, 0x49EC3BD1u})
            ramps += n.linkId == ramp && FindSolidBelow(index, {n.worldMatrix.m[12], n.worldMatrix.m[13] + 5.0f, n.worldMatrix.m[14]}, 6.0f, &top)
                         ? 1u : 0u;
    }
    CHECK(solid > 200u && ramps == 4u, "race 1: %u solid objects of its scenery, %u of 4 ramps", solid, ramps);
    streamer.Close();
}

void TestCameraQueries()
{
    PhysicWorldIndex world;
    OrientedBox3D box; // 4 x 2 x 1 m, turned by 90 degrees: 1 m along x, 4 m along z
    box.center = {10.0f, 1.0f, 0.0f};
    box.axes[0] = {0.0f, 0.0f, 1.0f};
    box.axes[2] = {-1.0f, 0.0f, 0.0f};
    box.halfExtents = {2.0f, 1.0f, 0.5f};
    box.boundingRadius = 2.3f;
    AddColliderToPhysicWorld(&world, box);

    SphereContact c[4];
    CHECK(CollectSphereContacts(world, {9.0f, 1.0f, 1.5f}, 0.8f, 1.0f, c, 4u) == 1u, "the sphere touches the box");
    CHECK(fabsf(c[0].distance - 0.5f) < 1e-5f && fabsf(c[0].normal.x + 1.0f) < 1e-5f && fabsf(c[0].point.x - 9.5f) < 1e-5f &&
              fabsf(c[0].point.z - 1.5f) < 1e-5f,
          "contact at %.3f %.3f %.3f, distance %.3f", c[0].point.x, c[0].point.y, c[0].point.z, c[0].distance);
    CHECK(CollectSphereContacts(world, {9.0f, 1.0f, 3.0f}, 0.8f, 1.0f, c, 4u) == 0u, "past the end of the box");
    CHECK(CollectSphereContacts(world, {9.0f, 1.0f, 1.5f}, 0.8f, 10.0f, c, 4u) == 0u, "smaller than the volume limit");

    float top = 0.0f;
    CHECK(FindSolidBelow(world, {10.2f, 5.0f, 1.0f}, 100.0f, &top) && fabsf(top - 2.0f) < 1e-5f, "top of the box: %.3f", top);
    CHECK(!FindSolidBelow(world, {10.2f, 5.0f, 1.0f}, 2.5f, &top), "too far down");
    CHECK(!FindSolidBelow(world, {11.0f, 5.0f, 1.0f}, 100.0f, &top), "beside the box");
    CHECK(!FindSolidBelow(world, {10.2f, 0.5f, 1.0f}, 100.0f, &top), "from inside");
    world.placedColliders = 1u; // the box is a placed object now
    CHECK(FindSolidBelow(world, {10.2f, 5.0f, 1.0f}, 100.0f, &top), "a placed object holds");
    CHECK(!FindSolidBelow(world, {10.2f, 5.0f, 1.0f}, 100.0f, &top, nullptr, true), "but not what stands on the map only");
}

} // namespace

int main()
{
    TestCollisionShapes();
    TestSurfaceShapes();
    TestObbExtraction();
    TestRetailWorlds();
    TestCameraQueries();

    printf("[physic_collision_test] Completed %d checks with %d failures.\n", g_checks, g_failures);
    return (g_failures == 0) ? 0 : 1;
}
