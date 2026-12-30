// Career races driven on the host with everything the vehicle step meets on the console except trunks: the ground, the objects of the map
// and the generated props, all opponents and what is knocked over. Counts the work of every step and sums up the state of all vehicles
// bit by bit, so that a change that only makes the step cheaper can be told from one that changes a drive.
//   race_cost_test                      the test: a minute of CR57, once with the collision ground kept from step to step and once
//                                       with it made anew in every step: both end in the same bits. Then the searches in the
//                                       objects of the map against plain ones. Skipped without the game data.
//   race_cost_test drive OUT RACE SEC [old]   drives RACE (57) for SEC seconds, one line per step in OUT; old: without the
//                                       savings on loose objects (SetRetailLooseSaving)
#include "fuelgx/ai_traffic.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/loose_objects.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/pilot_vehicle_stream.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_props.h"
#include "fuelgx/retail_vegetation.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/world_streaming.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"
#include "retail_path.h"

#ifdef __APPLE__
#include <libproc.h>
#include <unistd.h>
#endif

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{

constexpr float kDt = 1.0f / 60.0f;

// Instructions this process has executed: hardly depends on what else the machine does. 0 where the system does not say.
uint64_t Instructions()
{
#ifdef __APPLE__
    rusage_info_v4 info = {};
    if (proc_pid_rusage(getpid(), RUSAGE_INFO_V4, reinterpret_cast<rusage_info_t*>(&info)) == 0)
        return info.ri_instructions;
#endif
    return 0u;
}

std::string ReadText(const std::string& path)
{
    std::ifstream in(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

struct Hash
{
    uint64_t value = 1469598103934665603ull;
    void Add(const void* data, size_t size)
    {
        for (size_t i = 0u; i < size; ++i)
            value = (value ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
    }
    void Add(const RetailVehicleDynamics& d)
    {
        Add(d.position, sizeof(d.position));
        Add(d.orientation, sizeof(d.orientation));
        Add(d.velocity, sizeof(d.velocity));
        Add(d.angularVelocity, sizeof(d.angularVelocity));
        Add(d.damage, sizeof(d.damage));
        Add(&d.engineRpm, sizeof(d.engineRpm));
        for (const RetailWheelState& wheel : d.wheels)
        {
            Add(&wheel.compression, sizeof(wheel.compression));
            Add(&wheel.jointSpeed, sizeof(wheel.jointSpeed));
        }
    }
};

void Ground(float x, float z, float* y, Vec3f* normal, bool* onRoad, void* user)
{
    SampleTerrainHeight(*static_cast<const WorldTerrain*>(user), x, z, y, normal, onRoad);
}

struct World
{
    WorldTerrain terrain;
    CareerCatalog catalog;
    std::vector<RaceCourse> courses;
    VehicleSpecDatabase specs;
    MultiCategoryVehicleBank bank;
    VehicleCatalog vehicles;
    std::vector<int32_t> specIndices;
    SharedArchiveCatalog shared;
    RetailVegetation plants;
    Usa1SectorStreamer streamer;
    RetailProps props;
    PhysicWorldIndex index;
    PhysicWorldIndexBuilder builder;
    LooseObjects loose;
    uint32_t placedSerial = 0u;

    bool Load()
    {
        const std::string story = RetailPath("GameTsc/Story/"), usa1 = RetailPath("WORLD/USA1.DPC");
        const std::string hubs = ReadText(story + "hubinfos.tsc"), pois = ReadText(story + "poi.tsc");
        if (hubs.empty())
            return false;
        ParseHubInfosFromTscText(hubs.data(), hubs.size(), &catalog);
        ParsePoiFromTscText(pois.data(), pois.size(), &catalog);
        std::vector<RaceCourse> circuits, challenges; // Each reader empties its list first
        ExtractMissionCoursesFromDpcFile(usa1.c_str(), &circuits);
        ParseEmdCoursesFromTscFile((story + "miss_official.tsc").c_str(), &courses);
        courses.insert(courses.end(), circuits.begin(), circuits.end());
        ApplyMissionTimes(catalog, &courses);
        ParseVehiclesParamFromTscText(ReadText(RetailPath("Param/VehiclesParam.tsc")), &specs);
        ParseVehiclesDefFromTscText(ReadText(RetailPath("GameTsc/Story/VehiclesDef.tsc")), &specs);
        const WorldTerrainBuildOptions options;
        if (!shared.AddArchive(usa1.c_str()) || !shared.AddArchive(RetailPath("DATAS/SHARED.DPC").c_str()) ||
            !LoadWorldTerrainFromFile(usa1.c_str(), &terrain, &options) || !plants.Load(terrain, MakeTerrainCatalogBridge(&shared)) ||
            !bank.OpenFromGameRoot(RetailPath("").c_str(), &specs, &shared))
            return false;
        bank.AttachVehicleShapes(&specs);
        std::vector<VegetationClearing> clearings;
        std::vector<RaceCourse> all = courses;
        ParseEmdCoursesFromTscFile((story + "missChallenge.tsc").c_str(), &challenges);
        all.insert(all.end(), challenges.begin(), challenges.end());
        AppendCourseClearings(all, catalog, &clearings);
        AppendPoiClearings(catalog, &clearings);
        plants.SetClearings(std::move(clearings));
        return streamer.Open(usa1.c_str(), RetailPath("WORLD").c_str(), &shared) &&
               props.Init(ReadText(RetailPath("AutoMesh/AutoMesh.txt")), ReadText(RetailPath("AutoMesh/RoadMesh.txt")), plants, &streamer);
    }

    // As StepWorldStreaming of the game
    void Stream(uint32_t tick, const Vec3f& at)
    {
        const bool jump = streamer.IsJump(at.x, at.z);
        if (jump || tick % 15u == 7u)
            props.Update(at);
        if (jump || tick % 15u == 0u)
            streamer.UpdateAtPosition(at.x, at.z);
        else
            streamer.PumpReader();
        const bool built = builder.Update(streamer, tick == 0u || jump, &index);
        if (!built && placedSerial != streamer.placedCollidersSerial())
            SetPlacedColliders(streamer, &index);
        if (built || placedSerial != streamer.placedCollidersSerial())
            loose.Apply(&index);
        placedSerial = streamer.placedCollidersSerial();
    }
};

struct Session
{
    World* world;
    AiRacePack pack;
    int mostFaces = 0, mostObstacles = 0; // of a call since the last step
};

int Obstacles(void* user, const VehicleState* self, const Vec3f& centre, float radius, RetailObstacle* out, int maxObstacles)
{
    Session& s = *static_cast<Session*>(user);
    int count = 0;
    for (uint32_t i = 0u; i < s.pack.activeCount && count < maxObstacles; ++i)
    {
        const AiOpponentState& ai = s.pack.opponents[i];
        const float x = ai.vehState.position.x - centre.x, z = ai.vehState.position.z - centre.z, reach = radius + 6.0f;
        if (!ai.active || &ai.vehState == self || ai.simulated || x * x + z * z > reach * reach)
            continue;
        out[count] = RetailObstacle();
        if (VehicleObstacle(ai.vehState, &s.world->specs.entries[static_cast<size_t>(s.world->specIndices[ai.vehicleModelIdx])],
                            &s.world->vehicles.vehicles[ai.vehicleModelIdx], &out[count]))
            out[count++].id = kObstacleRacer + static_cast<int>(i);
    }
    count = CollectWorldObstacles(s.world->index, &s.world->loose, centre, radius, out, count, maxObstacles);
    int faces = 0;
    for (int i = 0; i < count; ++i)
        faces += out[i].faceCount;
    s.mostFaces = std::max(s.mostFaces, faces);
    s.mostObstacles = std::max(s.mostObstacles, count);
    return count;
}

// The state of all vehicles after `seconds`; `out` may be null.
uint64_t DriveRace(World& w, const char* race, float seconds, FILE* out, bool keepGround = true)
{
    const std::string prefix = std::string("CR") + race + "-";
    size_t at = 0u;
    while (at < w.courses.size() && w.courses[at].name.compare(0u, prefix.size(), prefix) != 0)
        ++at;
    if (at == w.courses.size())
    {
        std::printf("race_cost_test: no race %s among %zu, the first is %s\n", race, w.courses.size(),
                    w.courses.empty() ? "" : w.courses[0].name.c_str());
        return 0u;
    }
    const RaceCourse& course = w.courses[at];
    const MissionParamInfo* mission = w.catalog.FindMissionParamByCrc(course.nameCrc);
    w.streamer.SetActiveCareerRaceNumber(std::atoi(race));
    w.loose.Reset(&w.index);
    w.vehicles.vehicles.assign(w.specs.entries.size(), VehicleModel());
    w.specIndices.clear();
    for (size_t i = 0u; i < w.specs.entries.size(); ++i)
        w.specIndices.push_back(static_cast<int32_t>(i));
    // The first vehicle of the bank that the race admits, as the game takes one
    const VehicleSpecEntry* spec = &w.specs.entries[static_cast<size_t>(std::max(0, w.specs.FindEntryByMeshId("MESH_ID_BUGGY_OFF_3")))];
    if (const MissionNeededVehicleInfo* needed = w.catalog.FindMissionNeededVehicleByCrc(course.nameCrc))
        for (uint32_t i = w.bank.playableVehicleCount(); i-- > 0u;)
        {
            PlayableVehicleDescriptor d;
            const VehicleSpecEntry* const may =
                w.bank.GetPlayableVehicleDescriptor(i, &d) && d.specDbIndex >= 0 ? w.specs.GetEntry(d.specDbIndex) : nullptr;
            if (may && may->retailShape.wheelCount > 0 &&
                DoesVehicleMatchMissionRequirement(*needed, may->vehClass.c_str(), may->terrainType.c_str(), may->meshId.c_str()))
                spec = may;
        }
    std::printf("race_cost_test: %s with %s, %zu opponents listed\n", course.name.c_str(), spec->meshId.c_str(),
                mission ? mission->aiVehicleIds.size() : 0u);

    static Session s;
    s = Session();
    s.world = &w;
    AiRacePack& pack = s.pack;
    RaceSession session;
    InitRaceSession(&session, course, 0.0f);
    InitAiRacePack(&pack, course, &w.terrain, w.vehicles, nullptr, 3u, &Ground, &w.terrain,
                   mission ? static_cast<uint32_t>(mission->aiVehicleIds.size()) : 0u);
    if (mission)
        AssignRaceVehicles(&pack, mission->aiVehicleIds, w.specs, w.specIndices);
    const MissionTimeInfo* times = w.catalog.FindMissionTimeByCrc(course.nameCrc);
    SetAiRacePackSchedule(&pack, course, 0u, times ? times->bronzeSec : 0.0f);
    const VehicleModel model;
    VehicleState player;
    InitVehicleState(&player, &model, pack.playerStart, course.startYawRad, &Ground, &w.terrain);
    AiOpponentState driver;
    StartPlayerDriver(pack, course, player, times ? times->goldSec : 0.0f, &driver);
    for (int i = 0; i < 8; ++i)
        w.Stream(0u, player.position);

    RetailSurfaceSource surfaces;
    surfaces.user = &s;
    surfaces.sample = [](void* user, const Vec3f& position, RetailSurfaceBlend* to)
    { SampleDriveSurface(static_cast<Session*>(user)->world->terrain, position, to->weights, &to->waterDepthMeters, &to->colour); };
    surfaces.noise = [](void* user, float x, float z) { return SampleDriveNoise(static_cast<Session*>(user)->world->terrain, x, z); };
    surfaces.obstacles = &Obstacles;
    surfaces.propNear = [](void* user, const VehicleState*, const Vec3f& centre, float radius)
    {
        const World& of = *static_cast<Session*>(user)->world;
        return SphereTouchesProp(of.index, centre, radius) || of.loose.Touches(centre, radius);
    };
    surfaces.groundId = keepGround ? TerrainGroundId(w.terrain) : 0u;
    ComputerVehicleContext context;
    context.specs = &w.specs;
    context.specIndices = &w.specIndices;
    context.surfaces = &surfaces;
    context.playerSpec = spec;
    context.playerDriver = &driver;
    context.driverBoxes = [](void* user, const Vec3f& centre, float radius, std::vector<RetailAiBox>* boxes)
    { CollectDriverBoxes(*static_cast<const PhysicWorldIndex*>(user), centre, radius, boxes); };
    context.solidBelow = [](void* user, const Vec3f& from, float reach, float* y, Vec3f* normal)
    { return FindSolidBelow(*static_cast<const PhysicWorldIndex*>(user), from, reach, y, normal); };
    context.driverBoxesUser = context.solidBelowUser = &w.index;
    context.hasView = true;

    if (out)
        std::fprintf(out, "step,x,z,racers,move,stream,obstacles,faces,bodies,loose,triangles,facetests,separations,contacts,impulses,rank,hash\n");
    Hash hash;
    const uint32_t steps = static_cast<uint32_t>(seconds * 60.0f);
    for (uint32_t tick = 0u; tick < steps && session.phase == RacePhase::Racing; ++tick)
    {
        const uint64_t streamed = Instructions();
        w.Stream(tick, player.position);
        if (driver.driver.resetWanted)
        {
            InitVehicleState(&player, &model, driver.corridorPoint,
                             std::atan2(driver.path.points[0].dirX, driver.path.points[0].dirZ), &Ground, &w.terrain);
            ResumePlayerDriver(&driver, player);
        }
        const Vec3f before = player.position;
        context.eye = {before.x - 6.0f * player.forward.x, before.y + 2.0f, before.z - 6.0f * player.forward.z};
        context.view = player.forward;
        static VehicleStepBatch batch;
        context.batch = &batch;
        s.mostFaces = s.mostObstacles = 0;
        const RetailStepWork was = RetailWorkDone();
        const uint64_t start = Instructions();
        batch.AddDriven(kObstaclePlayer, &player, &model, spec, DrivePlayer(driver, &player), &Ground, &w.terrain, &surfaces);
        StepAiRacePack(&pack, course, &w.terrain, w.vehicles, player, session, kDt, &Ground, &w.terrain, &context);
        const uint64_t middle = Instructions();
        w.loose.Gather(w.streamer, w.index, &Ground, &w.terrain, &surfaces, kDt, &batch);
        batch.Run(kDt);
        w.loose.Finish(w.streamer, context.eye, &w.index);
        const uint64_t end = Instructions();
        w.loose.ClearHits();
        player.retail.touchCount = 0;
        StepRaceSession(&session, course, before, player.position, player.headingRad, kDt);
        StepChallengeAiRules(&session, course, &pack, player, &w.terrain, kDt);
        EvaluateRaceStandings(pack, course, player, session, &pack.standings);

        hash.Add(player.retail);
        for (uint32_t i = 0u; i < pack.activeCount; ++i)
        {
            hash.Add(pack.opponents[i].vehState.retail);
            hash.Add(pack.opponents[i].driver.position, sizeof(pack.opponents[i].driver.position));
            hash.Add(&pack.opponents[i].progressScore, sizeof(float));
        }
        if (!out)
            continue;
        const RetailStepWork& now = RetailWorkDone();
        std::fprintf(out, "%u,%.1f,%.1f,%llu,%llu,%llu,%d,%d,%u,%u,%u,%u,%u,%u,%u,%u,%016llx\n", tick, static_cast<double>(player.position.x),
                     static_cast<double>(player.position.z), static_cast<unsigned long long>(middle - start),
                     static_cast<unsigned long long>(end - middle), static_cast<unsigned long long>(start - streamed), s.mostObstacles,
                     s.mostFaces, now.bodies - was.bodies, now.loose - was.loose, now.triangles - was.triangles,
                     now.faceTests - was.faceTests, now.separations - was.separations, now.contacts - was.contacts,
                     now.impulses - was.impulses, pack.standings.playerRank, static_cast<unsigned long long>(hash.value));
    }
    return hash.value;
}

// The search MeshBelow replaces: all triangles near every ball
float MeshBelowByBalls(const PhysicWorldIndex& world, uint32_t collider, const Vec3f& from, float reach)
{
    const OrientedBox3D& bounds = world.colliders[collider];
    const float start = std::max(from.y - (bounds.center.y + bounds.boundingRadius), 0.0f);
    const float end = std::min(from.y - (bounds.center.y - bounds.boundingRadius), reach);
    for (float at = start; at < end; at += 3.0f)
    {
        WorldTriangle near[64];
        const uint32_t count = CollectWorldTriangles(world, collider, {from.x, from.y - at - 1.5f, from.z}, 2.0f, near, 64u);
        float nearest = reach;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const Vec3f ab = {near[i].b.x - near[i].a.x, near[i].b.y - near[i].a.y, near[i].b.z - near[i].a.z};
            const Vec3f ac = {near[i].c.x - near[i].a.x, near[i].c.y - near[i].a.y, near[i].c.z - near[i].a.z};
            const float area = ab.x * ac.z - ab.z * ac.x;
            if (std::fabs(area) < 1.0e-9f)
                continue;
            const float px = from.x - near[i].a.x, pz = from.z - near[i].a.z;
            const float u = (px * ac.z - pz * ac.x) / area, v = (ab.x * pz - ab.z * px) / area;
            const float depth = from.y - (near[i].a.y + u * ab.y + v * ac.y);
            if (u >= 0.0f && v >= 0.0f && u + v <= 1.0f && depth > 0.0f && depth < nearest)
                nearest = depth;
        }
        if (nearest <= at + 3.0f)
            return nearest;
    }
    return reach;
}

// Lines down through all meshes of the loaded world, and queries around them
bool CheckSearches(const PhysicWorldIndex& world)
{
    uint32_t random = 1u, lines = 0u, met = 0u;
    const auto next = [&]() { // -1 .. 1
        random = random * 1103515245u + 12345u;
        return static_cast<float>(random >> 16 & 0x7FFFu) / 16383.5f - 1.0f;
    };
    std::vector<uint32_t> near;
    for (uint32_t i = 0u; i < world.colliders.size(); ++i)
    {
        const OrientedBox3D& box = world.colliders[i];
        for (int k = 0; k < 40 && box.mesh >= 0; ++k)
        {
            const float size = box.boundingRadius;
            const Vec3f from = {box.center.x + next() * size, box.center.y + next() * size + 2.0f, box.center.z + next() * size};
            Vec3f normal;
            const float depth = MeshBelow(world, i, from, 100.0f, &normal), balls = MeshBelowByBalls(world, i, from, 100.0f);
            if (std::fabs(depth - balls) > 1.0e-4f) // the compiler may round the two differently
            {
                std::printf("race_cost_test: FAILED, mesh %u lies %f below and %f by balls\n", i, static_cast<double>(depth),
                            static_cast<double>(balls));
                return false;
            }
            ++lines;
            met += depth < 100.0f ? 1u : 0u;
        }
        if (i % 16u != 0u)
            continue;
        QueryWorldCollidersNear(world, box.center.x, box.center.z, 5.0f + 5.0f * next(), &near);
        const bool itself = box.gone || std::find(near.begin(), near.end(), i) != near.end();
        std::sort(near.begin(), near.end());
        if (!itself || std::adjacent_find(near.begin(), near.end()) != near.end())
        {
            std::printf("race_cost_test: FAILED, collider %u %s\n", i, itself ? "has twice the same around it" : "is not found where it is");
            return false;
        }
    }
    std::printf("race_cost_test: %u lines through meshes, %u met, %zu colliders\n", lines, met, world.colliders.size());
    return met > 0u;
}

} // namespace

int main(int argc, char** argv)
{
    static World world;
    if (!world.Load())
    {
        std::printf("race_cost_test: no game data, skipped\n");
        return 0;
    }
    if (argc >= 5 && std::strcmp(argv[1], "drive") == 0)
    {
        SetRetailLooseSaving(argc == 5); // as the game
        FILE* const out = std::fopen(argv[2], "w");
        if (!out)
            return 1;
        const uint64_t state = DriveRace(world, argv[3], static_cast<float>(std::atof(argv[4])), out);
        std::fclose(out);
        std::printf("race_cost_test: CR%s, state %016llx\n", argv[3], static_cast<unsigned long long>(state));
        return 0;
    }
    // Nothing is knocked over in CR33: the savings on loose objects (SetRetailLooseSaving) must not change a bit there
    const uint64_t plain = DriveRace(world, "33", 40.0f, nullptr);
    const uint64_t kept = DriveRace(world, "57", 60.0f, nullptr);
    static World again; // What the first drives broke is whole
    const bool loaded = again.Load();
    SetRetailLooseSaving(true);
    const uint64_t saving = loaded ? DriveRace(again, "33", 40.0f, nullptr) : 0u;
    SetRetailLooseSaving(false);
    const uint64_t made = loaded ? DriveRace(again, "57", 60.0f, nullptr, false) : 0u;
    if (plain != saving)
    {
        std::printf("race_cost_test: FAILED, CR33 ends in %016llx with the savings and in %016llx without\n",
                    static_cast<unsigned long long>(saving), static_cast<unsigned long long>(plain));
        return 1;
    }
    if (kept != made)
    {
        std::printf("race_cost_test: FAILED, CR57 ends in %016llx with the ground kept and in %016llx without\n",
                    static_cast<unsigned long long>(kept), static_cast<unsigned long long>(made));
        return 1;
    }
    DriveRace(again, "20", 1.0f, nullptr); // Its start has bridges and buildings around it
    if (!CheckSearches(world.index) || !CheckSearches(again.index))
        return 1;
    std::printf("race_cost_test: PASS\n");
    return 0;
}
