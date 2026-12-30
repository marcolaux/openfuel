// Objects that vehicles knock over or break: which ones (clone.tsc), how a moved one is drawn, and, when the game data
// is there, driving at the ones of the real map.
#include "fuelgx/loose_objects.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <new>
#include <string>

#include "fuelgx/ai_traffic.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/world_streaming.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"
#include "retail_test_vehicle.h"

using namespace fuelgx;

static unsigned g_allocations = 0u;

void* operator new(size_t size)
{
    ++g_allocations;
    void* p = malloc(size > 0u ? size : 1u);
    if (!p)
        abort();
    return p;
}

void operator delete(void* p) noexcept
{
    free(p);
}

void operator delete(void* p, size_t) noexcept
{
    free(p);
}

namespace
{

int g_failures = 0;
unsigned g_heard = 0u, g_hard = 0u; // Sounds of hit objects

void Check(bool ok, const char* what)
{
    if (!ok)
    {
        fprintf(stderr, "FAIL: %s\n", what);
        ++g_failures;
    }
}

bool Near(const Vec3f& a, const Vec3f& b, float tolerance = 1.0e-4f)
{
    return fabsf(a.x - b.x) <= tolerance && fabsf(a.y - b.y) <= tolerance && fabsf(a.z - b.z) <= tolerance;
}

void TestCloneClasses()
{
    const char text[] = "// cloneclass Comment IT_DYNOBJ_G\r\n"
                        "cloneclass Fence.TLOD IT_DECORDYNMESH_G\r\n"
                        "\tcloneclass  Barrel.TLOD\tIT_DYNOBJ_G extra\n"
                        "cloneclass House.TLOD IT_DECOR_G\n"
                        "cloneclass Last.TLOD IT_DYNOBJ_G";
    PropKinds kinds;
    ParseCloneClasses(text, sizeof(text) - 1u, &kinds);
    Check(kinds.size() == 3u, "only breakable and loose objects are listed");
    Check(kinds[DpcNameId("Fence.TLOD")] == PropKind::Breaks, "breakable object");
    Check(kinds[DpcNameId("Barrel.TLOD")] == PropKind::Loose && kinds[DpcNameId("Last.TLOD")] == PropKind::Loose,
          "loose objects");
}

void TestShape()
{
    DpcLod lod;
    lod.density = 80.0f;
    RetailLooseShape shape;
    Check(!MakeLooseShape(lod, 1.0f, &shape), "no shapes, no body");
    DpcCollisionBox box = {};
    box.flags = 2u;
    for (int r = 0; r < 3; ++r)
    {
        box.rows[r][r] = 1.0f;
        box.half[r] = 0.5f;
    }
    box.rows[1][3] = 0.5f;
    lod.collisionBoxes.push_back(box);
    box.flags = 1u;
    box.half[0] = 9.0f;
    lod.collisionBoxes.push_back(box);
    Check(MakeLooseShape(lod, 2.0f, &shape) && shape.boxCount == 1, "only the solid box counts");
    Check(fabsf(shape.mass - 80.0f * 8.0f) < 1.0f && fabsf(shape.centreOfMass[1] - 1.0f) < 1.0e-4f, "mass at double size");
}

void TestMovedPose()
{
    MovedObjects moved;
    MovedObjects::Pose pose = {};
    pose.from = {10.0f, 0.0f, 5.0f};
    pose.to = {20.0f, 1.0f, 5.0f};
    pose.turn[0][2] = 1.0f; // x to z, z to -x
    pose.turn[1][1] = 1.0f;
    pose.turn[2][0] = -1.0f;
    moved.Add(0x12345u, pose);
    Check(moved.Find(0x12345u) && !moved.Find(0x12346u) && !moved.Find(0x12345u + 512u), "found by its node only");
    Check(Near(MovedPoint(pose, {11.0f, 2.0f, 5.0f}), {20.0f, 3.0f, 6.0f}), "moved point");
    Mat4 world = Mat4();
    world.m[0] = world.m[5] = world.m[10] = 2.0f;
    world.m[12] = 10.0f;
    world.m[14] = 5.0f;
    world.m[15] = 1.0f;
    const Mat4 out = MovedMatrix(pose, world);
    Check(Near({out.m[0], out.m[1], out.m[2]}, {0.0f, 0.0f, 2.0f}) && Near({out.m[12], out.m[13], out.m[14]}, pose.to),
          "moved matrix");
    moved.Clear();
    Check(!moved.Find(0x12345u), "nothing after Clear");
}

struct StaticWall
{
    bool faces = false;
};

// A wall across +x at x = 5: a box 0.4 m thick, or two triangles seen from the side of the object
int WallObstacle(void* user, const VehicleState*, const Vec3f&, float, RetailObstacle* out, int)
{
    static RetailTriangle triangles[2] = {{{5.0f, -1.0f, -6.0f}, {5.0f, 4.0f, 6.0f}, {5.0f, 4.0f, -6.0f}},
                                          {{5.0f, -1.0f, -6.0f}, {5.0f, -1.0f, 6.0f}, {5.0f, 4.0f, 6.0f}}};
    out[0] = RetailObstacle();
    out[0].id = kObstacleWorld;
    if (static_cast<const StaticWall*>(user)->faces)
    {
        out[0].shape = RetailShape::kFaces;
        out[0].faces = triangles;
        out[0].faceCount = 2;
        return 1;
    }
    out[0].centre[0] = 5.2f;
    out[0].centre[1] = 1.5f;
    out[0].half[0] = 0.2f;
    out[0].half[1] = 2.5f;
    out[0].half[2] = 6.0f;
    for (int k = 0; k < 3; ++k)
        out[0].axis[k][k] = 1.0f;
    return 1;
}

void Level(float, float, float* y, Vec3f* normal, bool* onRoad, void*)
{
    if (y)
        *y = 0.0f;
    if (normal)
        *normal = {0.0f, 1.0f, 0.0f};
    if (onRoad)
        *onRoad = true;
}

// A body slid at a fixed object is stopped by it, as vehicles are (0x0071DD80 asks one list for both)
void TestStaticCollision()
{
    DpcLod lod;
    lod.density = 50.0f;
    DpcCollisionBox box = {};
    box.flags = 2u;
    for (int r = 0; r < 3; ++r)
    {
        box.rows[r][r] = 1.0f;
        box.half[r] = 0.5f;
    }
    lod.collisionBoxes.push_back(box);
    RetailLooseShape shape;
    Check(MakeLooseShape(lod, 1.0f, &shape), "a box of 1 m");
    for (const bool faces : {false, true})
    {
        StaticWall wall;
        wall.faces = faces;
        RetailSurfaceBlend asphalt = {};
        asphalt.weights[0] = 1.0f;
        RetailSurfaceSource surfaces = UniformRetailSurface(&asphalt);
        surfaces.user = &wall;
        surfaces.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out)
        {
            *out = RetailSurfaceBlend();
            out->weights[0] = 1.0f;
        };
        surfaces.obstacles = &WallObstacle;
        RetailVehicleSetup setup;
        setup.loose = &shape;
        RetailVehicleDynamics body;
        const float place[3] = {0.0f, 0.02f, 0.0f}, upright[4] = {0.0f, 0.0f, 0.0f, 1.0f};
        InitRetailLoose(&body, shape, place, upright, false);
        body.frozen = -1.0f; // as after a hit (0x0070CE10)
        body.restTime = 0.0f;
        body.velocity[0] = 15.0f;
        float farthest = 0.0f;
        for (int i = 0; i < 120; ++i)
        {
            VehicleStepBatch batch;
            batch.AddLoose(kObstacleWorld + 1, &body, &setup, &Level, nullptr, &surfaces);
            batch.Run(1.0f / 60.0f);
            farthest = std::max(farthest, body.position[0]);
        }
        printf("  a loose box at 15 m/s against %s: farthest x %.2f, at the end %.2f\n", faces ? "faces" : "a box",
               static_cast<double>(farthest), static_cast<double>(body.position[0]));
        Check(farthest > 3.5f && farthest < 4.9f, faces ? "stopped by faces" : "stopped by a box");
    }
}

struct Scene
{
    Usa1SectorStreamer streamer;
    PhysicWorldIndex world;
    LooseObjects objects;
    uint32_t target = 0u;
    float ground = 0.0f;
};

void Flat(float, float, float* y, Vec3f* normal, bool* onRoad, void* user)
{
    if (y)
        *y = static_cast<const Scene*>(user)->ground;
    if (normal)
        *normal = {0.0f, 1.0f, 0.0f};
    if (onRoad)
        *onRoad = true;
}

// Only the object the car drives at
int Obstacles(void* user, const VehicleState*, const Vec3f&, float, RetailObstacle* out, int maxObstacles)
{
    Scene& scene = *static_cast<Scene*>(user);
    int count = 0;
    for (const OrientedBox3D& box : scene.world.colliders)
    {
        if (box.sourceNodeLinkId != scene.target || box.gone || box.isTriggerOrVolume || box.mesh >= 0 ||
            count >= maxObstacles || scene.objects.IsBody(scene.target))
            continue;
        RetailObstacle& o = out[count++];
        o = RetailObstacle();
        o.breaks = box.prop == PropKind::Breaks;
        o.id = scene.objects.BreakId(box.sourceNodeLinkId);
        const Vec3f* const vectors[] = {&box.center, &box.halfExtents, &box.axes[0], &box.axes[1], &box.axes[2]};
        float* const to[] = {o.centre, o.half, o.axis[0], o.axis[1], o.axis[2]};
        for (int i = 0; i < 5; ++i)
            memcpy(to[i], vectors[i], 3u * sizeof(float));
        if (box.isSphere)
            o.shape = RetailShape::kSphere;
    }
    return count;
}

// How far the lowest point of a moved object is above the ground, as it is drawn
float DrawnHeight(const Scene& scene, const MovedObjects::Pose& pose)
{
    float lowest = 1.0e9f;
    for (const OrientedBox3D& box : scene.world.colliders)
    {
        if (box.sourceNodeLinkId != scene.target || box.isTriggerOrVolume || box.mesh >= 0)
            continue;
        const Vec3f middle = MovedPoint(pose, box.center);
        float below = box.halfExtents.x;
        if (!box.isSphere)
        {
            below = 0.0f;
            const float half[3] = {box.halfExtents.x, box.halfExtents.y, box.halfExtents.z};
            for (int k = 0; k < 3; ++k)
            {
                const Vec3f& axis = box.axes[k];
                below += half[k] * fabsf(axis.x * pose.turn[0][1] + axis.y * pose.turn[1][1] + axis.z * pose.turn[2][1]);
            }
        }
        lowest = std::min(lowest, middle.y - below);
    }
    return lowest - scene.ground;
}

// Drives a car at 20 m/s at an object from -Z, `side` metres beside its middle. Whether it broke or moved, as its kind should.
bool DriveAt(Scene& scene, const OrientedBox3D& shape, float side, float ground, const VehicleSpecEntry& spec,
             size_t* mostBodies, float* height)
{
    RetailSurfaceBlend asphalt = {};
    asphalt.weights[0] = 1.0f;
    RetailSurfaceSource surfaces = UniformRetailSurface(&asphalt);
    surfaces.user = &scene;
    surfaces.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out)
    {
        *out = RetailSurfaceBlend();
        out->weights[0] = 1.0f;
    };
    surfaces.obstacles = &Obstacles;
    const VehicleModel model;
    scene.target = shape.sourceNodeLinkId;
    scene.ground = ground;
    const float depth = shape.halfExtents.x * fabsf(shape.axes[0].z) + shape.halfExtents.y * fabsf(shape.axes[1].z) +
        shape.halfExtents.z * fabsf(shape.axes[2].z);
    VehicleState car;
    car.position = {shape.center.x + side, ground, shape.center.z - 4.0f - depth};
    car.velocity = {0.0f, 0.0f, 20.0f};
    car.speedMps = 20.0f;
    const MovedObjects& moved = scene.objects.moved();
    static VehicleStepBatch batch;
    static bool warm = false;
    static std::map<uint32_t, int> last; // Object, step of its latest sound
    last.clear();
    for (int i = 0; i < 900; ++i)
    {
        const uint32_t bodies = scene.objects.bodyCount(), broken = scene.objects.brokenCount();
        const size_t known = moved.nodes.size();
        const unsigned before = g_allocations;
        batch.AddDriven(0, &car, &model, &spec, VehicleInput(), &Flat, &scene, &surfaces);
        scene.objects.Gather(scene.streamer, scene.world, &Flat, &scene, &surfaces, 1.0f / 60.0f, &batch);
        const unsigned atRun = g_allocations;
        batch.Run(1.0f / 60.0f);
        const unsigned afterRun = g_allocations;
        scene.objects.Finish(scene.streamer, car.position, &scene.world);
        const unsigned atHits = g_allocations;
        for (const LooseHit& hit : scene.objects.hits())
        {
            ++g_heard;
            g_hard += hit.speed > kLooseHardHitSpeed ? 1u : 0u;
            const auto it = last.find(hit.object);
            Check(it == last.end() || i - it->second >= 30, "an object rests half a second after its sound");
            Check(hit.soundLinkId != 0u && hit.speed > kLooseHitSpeed, "a hit with a sound");
            last[hit.object] = i;
        }
        scene.objects.ClearHits();
        g_allocations = atHits; // The test's own
        Check(!warm || afterRun == atRun, "the vehicle step takes no memory");
        // Only an object that is touched for the first time or breaks does
        Check(!warm || g_allocations == before || scene.objects.bodyCount() != bodies ||
                  scene.objects.brokenCount() != broken || moved.nodes.size() != known,
              "nor does looking for loose objects");
        warm = warm || scene.objects.steppedCount() > 0u; // The lists are taken with their first use
        for (int w = 0; i == 0 && w < car.retail.wheelCount; ++w) // Rolling from the start
            car.retail.wheels[w].jointSpeed = 20.0f;
        *mostBodies = std::max(*mostBodies, static_cast<size_t>(scene.objects.bodyCount()));
    }
    const MovedObjects::Pose* pose = moved.Find(scene.target);
    *height = pose && !pose->gone ? DrawnHeight(scene, *pose) : 0.0f;
    const bool breaks = shape.prop == PropKind::Breaks;
    return pose && pose->gone == breaks && std::isfinite(car.position.z) &&
        (breaks ? !moved.pieces.empty() : !Near(pose->from, pose->to, 0.05f));
}

void TestPlacedProps(Scene& scene, const VehicleSpecEntry& spec);

void TestRealMap(const std::string& game)
{
    static Scene scene;
    if (!scene.streamer.Open((game + "/WORLD/USA1.DPC").c_str(), (game + "/WORLD").c_str()))
    {
        printf("loose_objects_test: no game data, the map is not tested\n");
        return;
    }
    VehicleSpecEntry spec = retail_test::CarSpec();
    spec.retailParams[575] = 5.0f;

    int tried[2] = {}, met[2] = {};
    size_t mostBodies = 0u;
    for (const WorldRefDesc& camp : scene.streamer.worldRefs())
    {
        if (tried[0] >= 100 && tried[1] >= 100)
            break;
        scene.streamer.UpdateAtPosition(camp.centerX, camp.centerZ);
        BuildPhysicWorldIndex(scene.streamer, &scene.world);
        std::map<uint32_t, OrientedBox3D> props; // The first shape of each
        for (const OrientedBox3D& box : scene.world.colliders)
            if (box.prop != PropKind::Fixed && !box.isTriggerOrVolume && box.mesh < 0)
                props.emplace(box.sourceNodeLinkId, box);
        int here[2] = {};
        for (const auto& prop : props)
        {
            const int kind = prop.second.prop == PropKind::Breaks ? 0 : 1;
            const WorldNode* node = nullptr;
            const DpcLod* lod = nullptr;
            const bool found = scene.streamer.FindObject(prop.first, &node, &lod);
            Check(found, "the object of a shape is found");
            if (!found || (kind == 0 && lod->pieceLinkIds.empty()) || here[kind]++ >= 4)
                continue;
            ++tried[kind];
            float height = 0.0f;
            bool ok = DriveAt(scene, prop.second, 0.0f, node->worldMatrix.m[13], spec, &mostBodies, &height);
            if (!ok) // A low one, like the 7 m trunk of the first camp, fits between the wheels: put a wheel on it
            {
                scene.objects.Reset(&scene.world);
                ok = DriveAt(scene, prop.second, 0.8f, node->worldMatrix.m[13], spec, &mostBodies, &height);
            }
            met[kind] += ok;
            Check(fabsf(height) < 0.1f, "what was moved comes to lie on the ground");
            scene.objects.Reset(&scene.world);
            bool back = scene.objects.moved().nodes.empty() && scene.objects.bodyCount() == 0u;
            for (const OrientedBox3D& box : scene.world.colliders)
                back = back && !box.gone;
            Check(back, "a reset puts everything back");
        }
    }
    printf("loose_objects_test: broke %d of %d, moved %d of %d, at most %zu bodies\n", met[0], tried[0], met[1], tried[1],
           mostBodies);
    printf("loose_objects_test: %u hits heard, %u of them hard\n", g_heard, g_hard);
    Check(g_heard >= 40u && g_hard >= 10u, "objects that are driven into are heard");
    Check(tried[0] >= 40 && tried[1] >= 40, "the map has objects of both kinds");
    Check(met[0] == tried[0] && met[1] == tried[1], "a car at 20 m/s breaks or moves them");
    TestPlacedProps(scene, spec);
}

// The generator's props are of the same classes as the objects of the map (0x00778650 creates their agents)
void TestPlacedProps(Scene& scene, const VehicleSpecEntry& spec)
{
    const Vec3f camp = {scene.streamer.worldRefs()[0].centerX, 0.0f, scene.streamer.worldRefs()[0].centerZ};
    const char* const names[] = {"Voiture02_DYN", "BarriereGrillage", "Bobine01", "PanneauDivers01"};
    std::vector<Usa1SectorStreamer::PlacedObject> list;
    for (const char* name : names)
    {
        Usa1SectorStreamer::PlacedObject object;
        object.object = scene.streamer.FindNamedObject(name).index;
        Check(object.object != Usa1SectorStreamer::kNoObject, name);
        for (int k = 0; k < 3; ++k)
            object.axes[k][k] = 1.0f;
        object.position = {camp.x + 10.0f * static_cast<float>(list.size()), 0.0f, camp.z};
        list.push_back(object);
    }
    const auto place = [&](bool loadAll)
    {
        scene.streamer.SetPlacedObjects(list);
        scene.streamer.SetPlacedView(camp, loadAll);
        scene.streamer.UpdateAtPosition(camp.x, camp.z);
        SetPlacedColliders(scene.streamer, &scene.world);
        scene.objects.Apply(&scene.world);
    };
    scene.streamer.UpdateAtPosition(camp.x, camp.z);
    BuildPhysicWorldIndex(scene.streamer, &scene.world);
    place(true);
    std::map<uint32_t, OrientedBox3D> props;
    for (size_t i = scene.world.colliders.size() - scene.world.placedColliders; i < scene.world.colliders.size(); ++i)
        if (const OrientedBox3D& box = scene.world.colliders[i];
            box.prop != PropKind::Fixed && !box.isTriggerOrVolume && box.mesh < 0)
            props.emplace(box.sourceNodeLinkId, box);
    int kinds[2] = {};
    size_t mostBodies = 0u;
    for (const auto& prop : props)
    {
        ++kinds[prop.second.prop == PropKind::Loose];
        float height = 0.0f;
        scene.objects.ClearTouched();
        Check(DriveAt(scene, prop.second, 0.0f, 0.0f, spec, &mostBodies, &height), "a car breaks or moves a generated prop");
        const std::vector<LooseTouch>& touched = scene.objects.touched();
        const Usa1SectorStreamer::ActiveNodeDraw* const part = scene.streamer.PlacedPart(prop.first);
        Check(part && std::count_if(touched.begin(), touched.end(),
                                    [&](const LooseTouch& t) {
                                        return t.node == prop.first && std::fabs(t.at.x - part->world.m[12]) < 0.01f &&
                                               std::fabs(t.at.z - part->world.m[14]) < 0.01f;
                                    }) == 1,
              "it is named once, with the place it stood at");
        place(false);
        int shapes = 0;
        bool gone = true;
        for (const OrientedBox3D& box : scene.world.colliders)
            if (box.sourceNodeLinkId == prop.first)
            {
                ++shapes;
                gone = gone && box.gone;
            }
        Check(shapes > 0 && gone, "its place stays empty when the list is made again");
        scene.objects.Reset(&scene.world);
        for (const OrientedBox3D& box : scene.world.colliders)
            gone = gone && !(box.sourceNodeLinkId == prop.first && box.gone);
        Check(gone, "a reset puts it back");
        // Taken away by something else, as a collected barrel
        const auto near = [&]() {
            std::vector<uint32_t> found;
            QueryWorldCollidersNear(scene.world, prop.second.center.x, prop.second.center.z, 3.0f, &found);
            return std::any_of(found.begin(), found.end(), [&](uint32_t i) {
                return scene.world.colliders[i].sourceNodeLinkId == prop.first && !scene.world.colliders[i].gone;
            });
        };
        Check(near(), "solid before it is removed");
        scene.objects.Remove(prop.first, &scene.world);
        const MovedObjects::Pose* const pose = scene.objects.moved().Find(prop.first);
        Check(!near() && pose && pose->gone, "removed: neither solid nor drawn, at once");
        place(false);
        Check(!near(), "removed: not when the list is made again");
        scene.objects.Reset(&scene.world);
        Check(near(), "removed: until a reset");
        Check(DriveAt(scene, prop.second, 0.0f, 0.0f, spec, &mostBodies, &height) && !near(), "hit again");
        scene.objects.Restore(prop.first, &scene.world);
        Check(near() && !scene.objects.moved().Find(prop.first), "restored: solid and drawn at its place");
        scene.objects.Reset(&scene.world);
    }
    printf("loose_objects_test: generated props: %d break, %d are loose\n", kinds[0], kinds[1]);
    Check(kinds[0] >= 2 && kinds[1] >= 2, "generated props of both kinds");

    // What breaks and what is placed while the next index is built in portions
    PhysicWorldIndexBuilder builder;
    builder.Now(scene.streamer, &scene.world);
    const uint32_t serial = scene.streamer.residencySerial();
    for (float dx = 500.0f; dx < 90000.0f && scene.streamer.residencySerial() == serial; dx += 500.0f)
        scene.streamer.UpdateAtPosition(camp.x + (camp.x > 0.0f ? -dx : dx), camp.z);
    scene.streamer.UpdateAtPosition(camp.x, camp.z);
    Check(scene.streamer.residencySerial() != serial, "other sectors");
    Check(!builder.Update(scene.streamer, false, &scene.world) && builder.active(), "the index is on its way");
    float height = 0.0f;
    Check(!props.empty() && DriveAt(scene, props.begin()->second, 0.0f, 0.0f, spec, &mostBodies, &height),
          "a prop breaks during the build");
    list.resize(3);
    scene.streamer.SetPlacedObjects(list);
    scene.streamer.SetPlacedView(camp, true);
    for (int i = 0; i < 100 && !builder.Update(scene.streamer, false, &scene.world); ++i)
    {
    }
    Check(!builder.active(), "the index is there");
    scene.objects.Apply(&scene.world);
    PhysicWorldIndex whole;
    BuildPhysicWorldIndex(scene.streamer, &whole);
    Check(scene.world.placedColliders == whole.placedColliders, "with the objects placed at its last step");
    int shapes = 0, there = 0;
    for (const OrientedBox3D& box : scene.world.colliders)
        if (box.sourceNodeLinkId == props.begin()->first)
        {
            ++shapes;
            there += !box.gone;
        }
    Check(shapes > 0 && there == 0, "what broke during the build stays broken");
    scene.objects.Reset(&scene.world);
    scene.streamer.SetPlacedObjects({});

    // The signs of a race are added by their Lod_Z and are solid where the model is.
    std::vector<MovedObjects::Piece> signs(1u);
    scene.streamer.SetAddedObjects(&signs);
    for (const char* name : {"CHECKPOINT_FLAG_LEFT", "CHECKPOINT_FLAG_LIGHT", "MISSIONSTARTLEFT", "MISSIONSTARTMIDDLE"})
    {
        signs[0].lodLinkId = scene.streamer.FindLodByName(name);
        signs[0].world = {};
        signs[0].world.m[0] = signs[0].world.m[5] = signs[0].world.m[10] = signs[0].world.m[15] = 1.0f;
        signs[0].world.m[12] = camp.x;
        signs[0].world.m[14] = camp.z;
        for (int i = 0; i < 20; ++i)
        {
            scene.streamer.SetPlacedView(camp, true);
            scene.streamer.UpdateAtPosition(camp.x, camp.z);
        }
        SetPlacedColliders(scene.streamer, &scene.world);
        printf("  sign %s: %u colliders\n", name, static_cast<unsigned>(scene.world.placedColliders));
        // The flags have collision shapes; the lamps and the gantry between the start flags have none
        const bool flag = std::strstr(name, "LEFT") != nullptr;
        Check(signs[0].lodLinkId != 0u && (scene.world.placedColliders > 0u) == flag, name);
    }
    signs.clear();
    const Usa1StreamTelemetry before = scene.streamer.telemetry();
    // The helicopter of a Chopper Chase: added in the same way, but nothing hits it, although its model has a sphere.
    MovedObjects::Piece helicopter;
    helicopter.lodLinkId = scene.streamer.FindLodByName("IT_HELICO");
    helicopter.flies = true;
    helicopter.world.m[0] = helicopter.world.m[5] = helicopter.world.m[10] = helicopter.world.m[15] = 1.0f;
    helicopter.world.m[12] = camp.x;
    helicopter.world.m[14] = camp.z;
    for (const bool there : {false, true})
    {
        signs.assign(there ? 1u : 0u, helicopter);
        for (int i = 0; i < 20; ++i)
        {
            scene.streamer.SetPlacedView(camp, true);
            scene.streamer.UpdateAtPosition(camp.x, camp.z);
        }
        SetPlacedColliders(scene.streamer, &scene.world);
        Check(scene.world.placedColliders == 0u, there ? "the helicopter hits nothing" : "no signs, no colliders");
    }
    const DpcLod* const model = scene.streamer.FindLod(helicopter.lodLinkId);
    Check(model && model->collisionSpheres.size() == 1u && model->clipLinkIds.size() == 1u, "IT_HELICO with one clip");
    Check(model && scene.streamer.FindLoadedMesh(0x4D0978FAu) && scene.streamer.FindLoadedMesh(0xC36FDEB7u),
          "both parts of the helicopter are loaded");
    for (const uint32_t texture : {0x26168B47u, 0x364590E5u, 0x85DFDF38u, 0xB650919Bu})
        Check(scene.streamer.FindLoadedBitmap(texture) != nullptr, "a texture of the helicopter");
    const Usa1StreamTelemetry& after = scene.streamer.telemetry();
    printf("  helicopter: meshes %d KiB, textures %d KiB (resident, after - before)\n",
           static_cast<int>(after.residentMeshBytes - before.residentMeshBytes) / 1024,
           static_cast<int>(after.residentBitmapBytes - before.residentBitmapBytes) / 1024);
    signs.clear();
    scene.streamer.SetAddedObjects(nullptr);
}

void GroundOf(float x, float z, float* y, Vec3f* normal, bool* onRoad, void* user)
{
    const WorldTerrain& t = *static_cast<const WorldTerrain*>(user);
    const float height = normal ? t.ground->HeightNormal(x, z, normal) : t.ground->Height(x, z);
    if (y)
        *y = height;
    if (onRoad)
        *onRoad = false;
}

// Loads the surroundings of `at` in a career race; the largest object there that breaks, null without the game
const OrientedBox3D* OpenStand(const std::string& game, int race, const Vec3f& at, WorldTerrain* terrain, Scene* scene, size_t* pieces)
{
    WorldTerrainBuildOptions options;
    options.hasExplicitFocus = true;
    options.explicitFocus = at;
    const std::string map = game + "/WORLD/USA1.DPC";
    if (!scene->streamer.Open(map.c_str(), (game + "/WORLD").c_str()))
        return nullptr;
    scene->streamer.SetActiveCareerRaceNumber(race);
    const bool there = LoadWorldTerrainFromFile(map.c_str(), terrain, &options) && terrain->ground;
    Check(there, "the ground of the race");
    if (!there)
        return nullptr;
    for (int i = 0; i < 100; ++i)
        scene->streamer.UpdateAtPosition(at.x, at.z);
    BuildPhysicWorldIndex(scene->streamer, &scene->world);
    const OrientedBox3D* stand = nullptr;
    float volume = 0.0f;
    for (const OrientedBox3D& box : scene->world.colliders)
    {
        const WorldNode* node = nullptr;
        const DpcLod* lod = nullptr;
        if (box.prop != PropKind::Breaks || box.isTriggerOrVolume || box.mesh >= 0 || hypotf(box.center.x - at.x, box.center.z - at.z) > 15.0f ||
            !scene->streamer.FindObject(box.sourceNodeLinkId, &node, &lod))
            continue;
        const float size = box.halfExtents.x * box.halfExtents.y * box.halfExtents.z;
        if (size <= volume)
            continue;
        volume = size;
        stand = &box;
        *pieces = lod->pieceLinkIds.size();
    }
    Check(stand != nullptr, "a stand that breaks");
    return stand;
}

// CR57: the pieces of a stand came to lie on one another and trembled for up to two minutes just above the rest limit of the
// original (docs/VEHICLE_DYNAMICS.md). A car breaks it on many lines; each time all must sleep soon.
void TestPiecesThatTremble(const std::string& game)
{
    static WorldTerrain terrain;
    static Scene scene;
    size_t pieces = 0u;
    const OrientedBox3D* const stand = OpenStand(game, 57, {40193.0f, 0.0f, -22449.0f}, &terrain, &scene, &pieces);
    if (!stand)
        return;
    RetailSurfaceBlend hard = {};
    hard.weights[0] = 1.0f;
    RetailSurfaceSource surfaces = UniformRetailSurface(&hard);
    surfaces.user = &scene;
    surfaces.obstacles = &Obstacles;
    surfaces.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out)
    {
        *out = RetailSurfaceBlend();
        out->weights[0] = 1.0f;
    };
    surfaces.groundId = TerrainGroundId(terrain);
    VehicleSpecEntry spec = retail_test::CarSpec();
    spec.retailParams[575] = 5.0f;
    const VehicleModel model;
    scene.target = stand->sourceNodeLinkId;
    VehicleInput input;
    input.throttle = 1.0f;
    constexpr int kLines = 24, kSteps = 2400;
    float usual = 0.0f; // the highest any piece lies at the end, as the original computes them
    for (const bool saving : {false, true})
    {
        SetRetailLooseSaving(saving);
        float longest = 0.0f, sum = 0.0f, highest = 0.0f;
        uint32_t work = RetailWorkDone().loose, contacts = RetailWorkDone().contacts;
        for (int line = 0; line < kLines; ++line)
        {
            VehicleState car;
            const float speed = 12.0f + 4.0f * static_cast<float>(line % 6);
            car.position = {stand->center.x - 3.0f + 2.0f * static_cast<float>(line / 6), 0.0f, stand->center.z - 12.0f};
            car.position.y = terrain.ground->Height(car.position.x, car.position.z);
            car.velocity = {0.0f, 0.0f, speed};
            car.speedMps = speed;
            int last = 0;
            for (int i = 0; i < kSteps; ++i)
            {
                VehicleStepBatch batch;
                if (i < 180) // Then it is gone
                    batch.AddDriven(0, &car, &model, &spec, input, &GroundOf, &terrain, &surfaces);
                const uint32_t before = RetailWorkDone().loose;
                scene.objects.Gather(scene.streamer, scene.world, &GroundOf, &terrain, &surfaces, 1.0f / 60.0f, &batch);
                batch.Run(1.0f / 60.0f);
                scene.objects.Finish(scene.streamer, stand->center, &scene.world);
                for (int w = 0; i == 0 && w < car.retail.wheelCount; ++w)
                    car.retail.wheels[w].jointSpeed = speed;
                if (RetailWorkDone().loose != before)
                    last = i;
            }
            const float awake = static_cast<float>(last) / 60.0f;
            longest = std::max(longest, awake);
            sum += awake;
            for (const MovedObjects::Piece& piece : scene.objects.moved().pieces)
                highest = std::max(highest, piece.world.m[13] - terrain.ground->Height(piece.world.m[12], piece.world.m[14]));
            scene.objects.Reset(&scene.world);
        }
        printf("loose_objects_test: CR57 stand of %u pieces, broken on %d lines%s: all asleep after %.1f s at most, %.1f s on average, "
               "%u moves of pieces, %u contacts, the highest lies at %.1f m\n",
               static_cast<unsigned>(pieces), kLines, saving ? ", loosesave" : "", static_cast<double>(longest),
               static_cast<double>(sum / kLines), RetailWorkDone().loose - work, RetailWorkDone().contacts - contacts,
               static_cast<double>(highest));
        Check(longest < (saving ? 8.0f : 12.0f), "no piece trembles on"); // 17.5 s before the rule for creeping pieces
        if (saving)
            Check(highest < usual + 0.5f, "none falls asleep in the air");
        usual = highest;
    }
    SetRetailLooseSaving(false);
}

// The stand between checkpoints 4 and 6 of CR2, whose pieces made the step of the vehicles 12 to 36 ms on the console: its eight
// large pieces come to lie on a slope, and all of them were worked on as long as one still crept.
void TestPiecesComeToRest(const std::string& game)
{
    static WorldTerrain terrain;
    static Scene scene;
    size_t pieces = 0u;
    const OrientedBox3D* const stand = OpenStand(game, 2, {-39006.0f, 0.0f, -27192.0f}, &terrain, &scene, &pieces);
    const TerrainSampleFn ground = &GroundOf;
    if (!stand)
        return;
    Check(pieces == 8u, "the stand of eight pieces");

    RetailSurfaceBlend loose = {};
    loose.weights[0] = 1.0f;
    RetailSurfaceSource surfaces = UniformRetailSurface(&loose);
    surfaces.user = &scene;
    surfaces.obstacles = &Obstacles;
    surfaces.sample = [](void*, const Vec3f&, RetailSurfaceBlend* out)
    {
        *out = RetailSurfaceBlend();
        out->weights[0] = 1.0f;
    };
    surfaces.groundId = TerrainGroundId(terrain);
    VehicleSpecEntry spec = retail_test::CarSpec();
    spec.retailParams[575] = 5.0f;
    const VehicleModel model;
    scene.target = stand->sourceNodeLinkId;
    VehicleState car;
    car.position = {stand->center.x, 0.0f, stand->center.z - 12.0f};
    car.position.y = terrain.ground->Height(car.position.x, car.position.z);
    car.velocity = {0.0f, 0.0f, 20.0f};
    car.speedMps = 20.0f;
    VehicleInput input;
    input.throttle = 1.0f;

    const RetailStepWork start = RetailWorkDone();
    RetailStepWork before = start;
    uint32_t mostTests = 0u, mostImpulses = 0u, lastMoving = 0u;
    for (uint32_t i = 0u; i < 900u; ++i)
    {
        VehicleStepBatch batch;
        if (i < 180u) // Then it is gone
            batch.AddDriven(0, &car, &model, &spec, input, ground, &terrain, &surfaces);
        scene.objects.Gather(scene.streamer, scene.world, ground, &terrain, &surfaces, 1.0f / 60.0f, &batch);
        batch.Run(1.0f / 60.0f);
        scene.objects.Finish(scene.streamer, stand->center, &scene.world);
        for (int w = 0; i == 0u && w < car.retail.wheelCount; ++w)
            car.retail.wheels[w].jointSpeed = 20.0f;
        const RetailStepWork now = RetailWorkDone();
        mostTests = std::max(mostTests, now.separations - before.separations);
        mostImpulses = std::max(mostImpulses, now.impulses - before.impulses);
        if (now.loose != before.loose)
            lastMoving = i;
        before = now;
    }
    const uint32_t bodySteps = before.loose - start.loose;
    printf("loose_objects_test: CR2 stand: %u bodies, %u moves of pieces, the last after %.1f s, at most %u box tests and %u impulses a step\n",
           scene.objects.bodyCount(), bodySteps, static_cast<double>(lastMoving) / 60.0, mostTests, mostImpulses);
    Check(scene.objects.bodyCount() == 8u, "it broke into eight pieces");
    Check(before.contacts > start.contacts && bodySteps > 0u, "the work is counted");
    // With the whole pile computed until its last piece lies still: 2,934 moves, 6.5 s, 1,090 impulses.
    Check(bodySteps < 2200u && lastMoving < 330u, "pieces that lie still cost nothing");
    Check(mostTests < 500u && mostImpulses < 850u, "the work of one step");
    scene.objects.Reset(&scene.world);

    // The tornado breaks it too, one object a call, and the pieces stand until something touches them
    const auto step = [&](const RetailSurfaceSource& with)
    {
        VehicleStepBatch batch;
        scene.objects.Gather(scene.streamer, scene.world, ground, &terrain, &with, 1.0f / 60.0f, &batch);
        batch.Run(1.0f / 60.0f);
        scene.objects.Finish(scene.streamer, stand->center, &scene.world);
    };
    const Vec3f middle = stand->center;
    Check(!scene.objects.BreakWithin(scene.streamer, middle, 5.0f, 0u, &scene.world), "no room for pieces");
    Check(scene.objects.BreakWithin(scene.streamer, middle, 5.0f, 96u, &scene.world) && scene.objects.brokenCount() == 1u &&
              scene.objects.bodyCount() == 8u, "broken by the tornado");
    const Mat4 before0 = scene.objects.moved().pieces[0].world;
    RetailStorm storm;
    storm.at[0] = middle.x + 20.0f;
    storm.at[1] = middle.y;
    storm.at[2] = middle.z;
    RetailSurfaceSource stormy = surfaces;
    stormy.storm = &storm;
    for (int i = 0; i < 60; ++i)
        step(stormy);
    Check(memcmp(&before0, &scene.objects.moved().pieces[0].world, sizeof(Mat4)) == 0, "untouched pieces stand in the storm");
    scene.objects.Reset(&scene.world);

    // Thrown at a player: solid, drawn as far as something that flies, on the ground after a second, gone after ten
    const uint32_t thrown = scene.streamer.FindLodByName("IT_DYN_VoitureThrow");
    const float from[3] = {middle.x, middle.y + 20.0f, middle.z}, turn[4] = {0.0f, 0.0f, 0.0f, 1.0f}, velocity[3] = {0.0f, -10.0f, 5.0f},
                spin[3] = {1.0f, 0.0f, 0.0f};
    scene.objects.Prepare(scene.streamer, &thrown, 1u);
    const unsigned allocations = g_allocations;
    Check(thrown != 0u && scene.objects.Throw(scene.streamer, thrown, from, turn, velocity, spin, false) && scene.objects.thrownCount() == 1u,
          "a car is thrown");
    Check(g_allocations == allocations, "without taking memory");
    scene.objects.ClearHits();
    for (int i = 0; i < 180; ++i)
        step(stormy);
    // Keys the other way round: the sound of a hard hit is that of key 132
    const DpcLod* const thrownLod = scene.streamer.FindLod(thrown);
    const std::vector<LooseHit>& heard = scene.objects.hits();
    Check(!heard.empty() && heard[0].thrown && heard[0].speed > kLooseHardHitSpeed && heard[0].speed < 45.0f && heard[0].soundLinkId == thrownLod->hitSoundLinkIds[0],
          "it is heard when it hits the ground");
    Check(heard.size() < 8u, "and not all the time while it lies there");
    const std::vector<MovedObjects::Piece>& flying = scene.objects.moved().pieces;
    Check(flying.size() == 1u && flying[0].flies && fabsf(flying[0].world.m[13] - middle.y) < 8.0f && fabsf(flying[0].world.m[12] - from[0]) < 25.0f,
          "it lies on the ground, the tornado has no hold on it");
    for (int i = 0; i < 60 * 9; ++i)
        step(surfaces);
    Check(scene.objects.thrownCount() == 0u && scene.objects.bodyCount() == 0u, "and is gone");
    scene.objects.Reset(&scene.world);
}

} // namespace

int main()
{
    TestCloneClasses();
    TestShape();
    TestMovedPose();
    TestStaticCollision();
    const char* game = getenv("FUEL_GAME_DIR");
    const char* home = getenv("HOME");
    TestRealMap(game && *game ? std::string(game) : std::string(home ? home : "") + "/Projects/fuel-game");
    TestPiecesComeToRest(game && *game ? std::string(game) : std::string(home ? home : "") + "/Projects/fuel-game");
    TestPiecesThatTremble(game && *game ? std::string(game) : std::string(home ? home : "") + "/Projects/fuel-game");
    if (g_failures == 0)
        printf("loose_objects_test OK\n");
    return g_failures == 0 ? 0 : 1;
}
