// Host test of the retail props: the rules of AutoMesh.txt, the draw cut of the terrain tree and, with the retail data,
// the props of the D3D9 trace of the first camp (docs/WORLD_OBJECTS.md).
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_automesh.h"
#include "fuelgx/prop_circles.h"
#include "fuelgx/retail_props.h"
#include "fuelgx/retail_vegetation.h"
#include "fuelgx/tunable.h"
#include "fuelgx/world_streaming.h"

#include <algorithm>
#include <chrono>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <string>
#include <vector>

using namespace fuelgx;

namespace
{

int g_checks = 0, g_failures = 0;

#define CHECK(cond, ...)                                        \
    do                                                          \
    {                                                           \
        ++g_checks;                                             \
        if (!(cond))                                            \
        {                                                       \
            ++g_failures;                                       \
            printf("FAIL %s:%d: ", __FILE__, __LINE__);         \
            printf(__VA_ARGS__);                                \
            printf("\n");                                       \
        }                                                       \
    } while (0)

std::string GameRoot()
{
    if (const char* dir = getenv("FUEL_GAME_DIR"))
        return dir;
    const char* home = getenv("HOME");
    return home ? std::string(home) + "/Projects/fuel-game" : std::string();
}

std::string ReadText(const std::string& path)
{
    std::string text;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        char buffer[65536];
        for (size_t got; (got = fread(buffer, 1, sizeof(buffer), f)) > 0;)
            text.append(buffer, got);
        fclose(f);
    }
    return text;
}

void TestRules()
{
    const std::string land = "; a comment\r\n"
                             "ADDMESH:    Pebble Probability50 OnRockyArea MaxDistToRoad30 GroundNormal ; the rest is a comment NoHub\r\n"
                             "ADDMESH:    House probability5 OnTerraMiddleMin25 OnTerraMiddleMax50 NoOcclusion\n"
                             "ADDMESH:    Boulder Probability100 NoOcclusion\n"
                             "ADDMESH:    Missing Probability100\n"
                             "OTHER: Boulder\n"
                             "ADDMESH:    Pebble Probability1";
    const std::string roads = "ADDMESH: Pebble Frequency50 ParalelRoad\n";
    RetailAutoMesh props;
    props.LoadRules(land.data(), land.size(), roads.data(), roads.size(), [](const std::string& name) {
        return name == "Pebble" ? PropObject{2.0f, 80.0f} : name == "Boulder" ? PropObject{15.0f, 700.0f}
                                                        : name == "House"   ? PropObject{12.0f, -1.0f}
                                                                            : PropObject();
    });
    const auto& small = props.Rules(kPropSmall);
    CHECK(small.size() == 2u && props.Rules(kPropLarge).size() == 1u && props.Rules(kPropPlace).size() == 1u &&
              props.Rules(kPropRoad).size() == 1u,
          "the size and the place decide the list: %zu %zu %zu %zu", small.size(), props.Rules(kPropLarge).size(),
          props.Rules(kPropPlace).size(), props.Rules(kPropRoad).size());
    CHECK(small.size() == 2u && fabsf(small[0].probability - 0.5f) < 1e-6f && small[0].maxRoad == 30.0f &&
              small[0].Has(PropRule::kOnRockyArea) && small[0].Has(PropRule::kGroundNormal) && !small[0].Has(PropRule::kNoHub),
          "keywords of the first rule");
    CHECK(small.size() == 2u && small[1].shift > small[0].shift, "each rule reads the noise elsewhere");
    CHECK(props.Rules(kPropRoad).size() == 1u && props.Rules(kPropRoad)[0].Has(PropRule::kParallelRoad), "spelled as in the file");
    CHECK(!props.Ready(), "no world yet");
}

void TestLeaves()
{
    const Vec3f eye = {100.0f, 0.0f, 100.0f};
    CHECK(PropLeafMeters(eye, 101.0f, 99.0f) == 24.0f, "the smallest leaf under the viewer");
    float last = 0.0f;
    for (float d = 0.0f; d < 5000.0f; d += 10.0f)
    {
        const float leaf = PropLeafMeters(eye, eye.x + d, eye.z);
        CHECK(leaf >= last * 0.5f, "leaves grow with the distance");
        last = std::max(last, leaf);
    }
    PropRule rock;
    rock.radius = 2.0f;
    rock.viewRange = 1000.0f;
    CHECK(RetailAutoMesh::Shows(kPropSmall, rock, 48.0f) && !RetailAutoMesh::Shows(kPropSmall, rock, 96.0f), "2 m needs a leaf below 61 m");
    rock.flags |= uint64_t{1} << PropRule::kNoOcclusion;
    CHECK(RetailAutoMesh::Shows(kPropSmall, rock, 96.0f) && !RetailAutoMesh::Shows(kPropSmall, rock, 192.0f), "NoOcclusion up to the limit of the list");
}

struct TraceProp
{
    const char* name;
    float x, z;
};
// WORLD_MAT + VIEW_TRANS of the draws; the pictures are not in the repository.
constexpr TraceProp kTrace[] = {
    {"GraniteChaosG", -50844.0f, -30241.0f},      {"GraniteChaosG", -50641.0f, -30137.0f},
    {"BillboardSupCR10_S", -51341.0f, -31046.0f}, {"IndusSystem01", -51318.6f, -31055.1f},
    {"PinDebrisCasse01", -51394.0f, -30289.0f},   {"PinDebrisSecCasse02", -51437.0f, -30290.0f},
    {"PinDebrisSecCasse03", -51389.0f, -30397.0f},
};
// The generator puts these on a race course or a point of interest, where the original shows none.
constexpr TraceProp kCleared[] = {{"PinDebrisCasse01", -51337.0f, -30338.0f}, {"GraniteChaosM", -51292.0f, -30385.0f}};

bool Contains(const RetailProps& props, const TraceProp& p)
{
    for (const Prop& q : props.Props())
        if (hypotf(q.pos.x - p.x, q.pos.z - p.z) < 1.0f && props.Generator().RuleOf(q).name == p.name)
            return true;
    return false;
}

std::vector<std::string> Sorted(const RetailProps& props)
{
    std::vector<std::string> lines;
    for (const Prop& p : props.Props())
    {
        char line[128];
        snprintf(line, sizeof(line), "%d %d %.3f %.3f %.3f %.4f", p.kind, p.rule, p.pos.x, p.pos.y, p.pos.z, p.rows[0][0]);
        lines.push_back(line);
    }
    std::sort(lines.begin(), lines.end());
    return lines;
}

void TestCircles()
{
    std::vector<Vec2f> circles;
    AddPropCircle(&circles, 10.0f, 10.0f);
    AddPropCircle(&circles, 10.6f, 10.6f);
    CHECK(circles.size() == 1u && InPropCircle(circles, 10.9f, 10.0f) && !InPropCircle(circles, 11.0f, 10.0f), "a place in a circle makes none");
    for (int i = 1; i < 128; ++i)
        AddPropCircle(&circles, static_cast<float>(-20 * i), 0.0f);
    CHECK(circles.size() == 128u && InPropCircle(circles, 10.0f, 10.0f), "128 circles");
    std::vector<Vec2f> sorted = circles;
    std::sort(sorted.begin(), sorted.end(), [](const Vec2f& a, const Vec2f& b) { return a.x < b.x; });
    bool same = true;
    for (int i = 0; i < 5200; ++i)
    {
        const float x = -2590.0f + 0.5f * static_cast<float>(i), z = i % 3 == 0 ? 0.3f : 10.2f;
        same = same && InPropCircle(circles, x, z) == InSortedPropCircle(sorted, x, z);
    }
    CHECK(same, "sorted circles say the same");
    AddPropCircle(&circles, 500.0f, 0.0f);
    CHECK(circles.size() == 128u && !InPropCircle(circles, 10.0f, 10.0f) && InPropCircle(circles, -20.0f, 0.0f), "the oldest goes");
}

// What was hit goes 500 m away and does not come back, as long as its circle is one of the last 128.
void TestHitProps(const std::string& land, const std::string& roads, const RetailVegetation& world, Usa1SectorStreamer* streamer,
                  const Vec3f& camp)
{
    RetailProps props;
    CHECK(props.Init(land, roads, world, streamer), "generator");
    props.Update(camp);
    LooseTouch touch;
    for (const Prop& p : props.Props())
    {
        if (touch.node != 0u || Distance(p.pos, camp) > 300.0f)
            continue;
        streamer->UpdateAtPosition(p.pos.x, p.pos.z);
        for (const WorldNode& node : streamer->placedColliders())
            if (const float* const m = node.worldMatrix.m; hypotf(m[12] - p.pos.x, m[14] - p.pos.z) < 0.1f)
                touch = {node.linkId, {m[12], m[13], m[14]}};
    }
    CHECK(touch.node != 0u, "something solid at the camp");
    const auto stands = [&]() { return streamer->PlacedPart(touch.node) != nullptr; };
    const auto drive = [&](float from, float to) {
        bool forgotten = false;
        for (float x = from; fabsf(to - x) > 1.0f; x += to > x ? 100.0f : -100.0f)
        {
            props.Update({camp.x + x, camp.y, camp.z});
            for (const uint32_t id : props.Forgotten())
                forgotten = forgotten || id == touch.node;
        }
        for (int i = 0; i < 3; ++i)
        {
            props.Update({camp.x + to, camp.y, camp.z});
            for (const uint32_t id : props.Forgotten())
                forgotten = forgotten || id == touch.node;
        }
        return forgotten;
    };
    CHECK(stands(), "stands");
    props.Hit({touch});
    CHECK(!drive(0.0f, 0.0f) && stands(), "stays where it was hit");
    CHECK(!drive(0.0f, 400.0f) && stands(), "stays 400 m away");
    CHECK(!drive(400.0f, 0.0f) && stands(), "still there on the way back");
    CHECK(drive(0.0f, 1500.0f) && !stands(), "goes 500 m away, and the loose object is told");
    CHECK(!drive(1500.0f, 0.0f) && !stands(), "nothing is made in its circle");
    // 128 others: the ground has to be made anew first
    std::vector<LooseTouch> others;
    for (int i = 0; i < 128; ++i)
        others.push_back({1u, {0.0f, 0.0f, 10.0f * static_cast<float>(i)}});
    props.Hit(others);
    CHECK(!drive(0.0f, 0.0f) && !stands(), "not back before the eyes");
    drive(0.0f, 1500.0f);
    drive(1500.0f, 0.0f);
    CHECK(stands(), "back after 128 others and a way");
    // Being set down
    props.Hit({touch});
    drive(0.0f, 1500.0f);
    drive(1500.0f, 0.0f);
    CHECK(!stands(), "gone again");
    props.Update({camp.x + 350.0f, camp.y, camp.z});
    props.Update(camp);
    CHECK(!stands(), "a jump of 350 m does not help");
    props.Update({camp.x + 5000.0f, camp.y, camp.z});
    props.Update(camp);
    CHECK(stands(), "back after being set down far away");
    props.Hit({touch});
    props.Forgotten();
    CHECK(props.Ahead({camp.x + 5000.0f, camp.y, camp.z}), "ahead");
    const std::vector<uint32_t> told = props.Forgotten();
    CHECK(told.size() == 1u && told[0] == touch.node, "the loose object is told before the new place");
}

// RotShape_Z of the props: which, how many, how far
void TestCards(Usa1SectorStreamer* streamer)
{
    const struct
    {
        const char* name;
        size_t cards;
        float fade, nearFade;
    } known[] = {{"HerbeHaute01", 4u, 20.0f, 0.0f}, {"FX_CourseLoin", 5u, 400.0f, 300.0f}, {"FX_IncendieFake01", 1u, 0.0f, 200.0f}};
    for (const auto& k : known)
    {
        Usa1SectorStreamer::PlacedObject object;
        object.object = streamer->FindNamedObject(k.name).index;
        CHECK(object.object != Usa1SectorStreamer::kNoObject, "%s", k.name);
        for (int i = 0; i < 3; ++i)
            object.axes[i][i] = 1.0f;
        object.position = {100.0f, 5.0f, 200.0f};
        object.colour = {0.5f, 0.6f, 0.7f};
        Usa1SectorStreamer::PlacedList list;
        streamer->ListPlacedParts({object}, -1, &list);
        CHECK(list.cards.size() == k.cards, "%s: %zu cards", k.name, list.cards.size());
        for (const auto& cards : list.cards)
        {
            CHECK(cards.shape && !cards.shape->materialLinkIds.empty() && cards.shape->nearFade == k.nearFade &&
                      (k.fade == 0.0f || cards.shape->header.fadeDistance == k.fade),
                  "%s: fade %.0f, near %.0f", k.name, cards.shape->header.fadeDistance, cards.shape->nearFade);
            CHECK(hypotf(cards.world.m[12] - 100.0f, cards.world.m[14] - 200.0f) < 200.0f && cards.colour.y == 0.6f, "%s: place", k.name);
        }
        std::vector<uint32_t> ids;
        for (const auto& cards : list.cards)
            ids.push_back(cards.nodeLinkId);
        std::sort(ids.begin(), ids.end());
        CHECK(std::adjacent_find(ids.begin(), ids.end()) == ids.end(), "%s: a name for each", k.name);
    }
    // Dust 300 units near: an eighth of it half way (0x00672950)
    const float whole = 300.0f * 3.972f;
    CHECK(fabsf(ObjectFade(400.0f, DpcDrawRange{300.0f}, 1.0f, 0.5f * whole) - 0.125f) < 0.001f, "dust near by");
}

void TestRetailWorld(const std::string& root)
{
    const std::string usa1 = root + "/WORLD/USA1.DPC", story = root + "/GameTsc/Story/";
    SharedArchiveCatalog catalog;
    CHECK(catalog.AddArchive(usa1.c_str()) && catalog.AddArchive((root + "/DATAS/SHARED.DPC").c_str()), "archives");
    const Vec3f camp = {-51235.2f, 755.4f, -30272.6f};
    WorldTerrainBuildOptions opts;
    opts.hasExplicitFocus = true;
    opts.explicitFocus = camp;
    WorldTerrain terrain;
    CHECK(LoadWorldTerrainFromFile(usa1.c_str(), &terrain, &opts), "terrain");
    RetailVegetation world;
    CHECK(world.Load(terrain, MakeTerrainCatalogBridge(&catalog)), "vegetation");

    CareerCatalog career;
    const std::string hubs = ReadText(story + "hubinfos.tsc"), pois = ReadText(story + "poi.tsc");
    ParseHubInfosFromTscText(hubs.data(), hubs.size(), &career);
    ParsePoiFromTscText(pois.data(), pois.size(), &career);
    std::vector<VegetationClearing> clearings;
    std::vector<RaceCourse> courses;
    for (const char* name : {"miss_official.tsc", "missChallenge.tsc"})
    {
        ParseEmdCoursesFromTscFile((story + name).c_str(), &courses);
        AppendCourseClearings(courses, career, &clearings);
    }
    ExtractMissionCoursesFromDpcFile(usa1.c_str(), &courses);
    {
        // The game takes courses and hub spawns from one walk: the same spawns as from their own.
        std::vector<Usa1HubCampSpawn> own, shared;
        WorldScene scene;
        RaceCourseObjects objects;
        CHECK(ExtractUsa1HubCampSpawnsFromFile(usa1.c_str(), &own) == 19u &&
                  LoadCourseSceneFromDpcFile(usa1.c_str(), &scene, &objects) &&
                  ExtractUsa1HubCampSpawnsFromWorldScene(scene, &shared) == 19u,
              "hub spawns");
        bool same = own.size() == shared.size();
        for (size_t k = 0u; same && k < own.size(); ++k)
            same = own[k].hubName == shared[k].hubName && own[k].hubNameCrc == shared[k].hubNameCrc &&
                   own[k].hasCamera == shared[k].hasCamera &&
                   memcmp(&own[k].startPos, &shared[k].startPos, sizeof(Vec3f)) == 0 &&
                   memcmp(&own[k].startYawRad, &shared[k].startYawRad, sizeof(float)) == 0 &&
                   memcmp(&own[k].cameraPos, &shared[k].cameraPos, sizeof(Vec3f)) == 0 &&
                   memcmp(&own[k].cameraTarget, &shared[k].cameraTarget, sizeof(Vec3f)) == 0;
        CHECK(same, "the shared scene gives the same spawns");
        // The small map reaches 1 km at most and shows the emblem of the nearest camp only.
        float apart = 1.0e9f;
        for (size_t k = 0u; k < own.size(); ++k)
            for (size_t j = 0u; j < k; ++j)
                apart = std::min(apart, hypotf(own[k].startPos.x - own[j].startPos.x, own[k].startPos.z - own[j].startPos.z));
        CHECK(apart > 2000.0f, "two camps %.0f m apart", apart);
    }
    AppendCourseClearings(courses, career, &clearings);
    AppendPoiClearings(career, &clearings);
    world.SetClearings(std::move(clearings));

    Usa1SectorStreamer streamer;
    CHECK(streamer.Open(usa1.c_str(), (root + "/WORLD").c_str(), &catalog), "streamer");
    // Radius and view range as the original finds them (0x0067A060, 0x0067A1E0).
    const Usa1SectorStreamer::NamedObject granite = streamer.FindNamedObject("GraniteChaosG");
    CHECK(fabsf(granite.radius - 15.66f) < 0.02f && fabsf(granite.viewRange - 735.0f) < 0.2f, "GraniteChaosG %.2f %.1f",
          granite.radius, granite.viewRange);
    const Usa1SectorStreamer::NamedObject board = streamer.FindNamedObject("BillboardSupCR10_S");
    CHECK(fabsf(board.radius - 21.59f) < 0.02f && fabsf(board.viewRange - 814.4f) < 0.2f, "a pole with a board: %.2f %.1f",
          board.radius, board.viewRange);
    CHECK(streamer.FindNamedObject("RouteFermee02").radius < 0.0f, "not in the archive");
    TestCards(&streamer);

    const std::string land = ReadText(root + "/AutoMesh/AutoMesh.txt"), roads = ReadText(root + "/AutoMesh/RoadMesh.txt");
    RetailProps props;
    CHECK(props.Init(land, roads, world, &streamer), "generator");
    const auto start = std::chrono::steady_clock::now();
    props.Update(camp);
    const double seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - start).count();
    for (const TraceProp& p : kTrace)
        CHECK(Contains(props, p), "%s of the trace at %.0f %.0f", p.name, p.x, p.z);
    for (const Prop& p : props.Props())
    {
        // GOURAUD_DFLT of both GraniteChaosG in the trace
        const bool stone = props.Generator().RuleOf(p).name == "GraniteChaosG" && p.pos.x < -50600.0f;
        const float r = roundf(p.colour.x * 255.0f), g = roundf(p.colour.y * 255.0f), b = roundf(p.colour.z * 255.0f);
        CHECK(!stone || (r == 68.0f && g == 76.0f && b == 78.0f), "colour of the rock at %.0f %.0f: %.0f %.0f %.0f", p.pos.x,
              p.pos.z, r, g, b);
        CHECK(props.Generator().RuleOf(p).Has(PropRule::kTakeStoneColor) || r + g + b == 765.0f, "the others keep their colours");
    }
    for (const TraceProp& p : kCleared)
        CHECK(!Contains(props, p), "%s at %.0f %.0f is on a cleared place", p.name, p.x, p.z);
    streamer.UpdateAtPosition(camp.x, camp.z);
    const PlacedObjectStats& stats = streamer.placedStats();
    CHECK(stats.objects == props.Props().size() && stats.meshes > 0u && stats.missingMeshes == 0u && stats.missingBitmaps == 0u,
          "loaded at once after a jump: %u of %u meshes missing, %u textures", stats.missingMeshes, stats.meshes, stats.missingBitmaps);
    printf("[retail_automesh_test] camp: %u props, %u parts, %u meshes of %u KiB, generated in %.2f s\n", stats.objects,
           stats.parts, stats.meshes, stats.meshBytes / 1024u, seconds);

    // Nothing stands where dunes raise the ground by more than a metre (0x007A27C0): west of the Sand Dunes camp a board stood at
    // (3815, 35509), and the PC has none.
    {
        Prop board;
        CHECK(!props.Generator().CellProp(kPropLarge, 76, 710, &board), "%s on a dune at %.0f %.0f",
              props.Generator().RuleOf(board).name.c_str(), board.pos.x, board.pos.z);
        // Nor does its solid shape stay: a block of granite in the dunes at (3, 23309), with the switch off and on.
        Vec3f eye = {};
        for (int rule = 0; rule < 2; ++rule)
        {
            tune::Set("propdunes", rule, false);
            Prop rock;
            const bool made = props.Generator().CellProp(kPropSmall, 0, 1165, &rock);
            if (made)
                eye = {rock.pos.x, rock.pos.y + 2.0f, rock.pos.z};
            props.Update({40000.0f, 0.0f, 0.0f}); // a jump away and back makes the list anew
            props.Update(eye);
            streamer.UpdateAtPosition(eye.x, eye.z);
            uint32_t solid = 0u;
            for (const WorldNode& node : streamer.placedColliders())
                solid += hypotf(node.worldMatrix.m[12] - eye.x, node.worldMatrix.m[14] - eye.z) < 3.0f ? 1u : 0u;
            CHECK(made == (rule == 0) && solid == (rule == 0 ? 1u : 0u), "propdunes %d: made %d, %u solid parts", rule, made, solid);
        }
        props.Update(camp);
        streamer.UpdateAtPosition(camp.x, camp.z);
    }

    // The way does not matter: a drive ends with what a jump to its end shows.
    Vec3f eye = camp;
    for (int i = 0; i < 40; ++i)
    {
        eye.x += 15.0f;
        eye.z += 12.0f;
        props.Update(eye);
    }
    props.Update(eye); // takes the list of the last step over
    const std::vector<std::string> driven = Sorted(props);
    RetailProps fresh;
    CHECK(fresh.Init(land, roads, world, &streamer), "second generator");
    fresh.Update(eye);
    CHECK(driven == Sorted(fresh) && !driven.empty(), "driven %zu, fresh %zu props", driven.size(), Sorted(fresh).size());

    // A jump in two halves: nothing of the old place stays, a place given up leaves no trace, and the list is the same.
    {
        RetailProps halves;
        CHECK(halves.Init(land, roads, world, &streamer), "third generator");
        halves.Update(camp);
        CHECK(!halves.Props().empty() && !halves.Ahead(camp) && !halves.Waiting(), "already there");
        CHECK(halves.Ahead({camp.x + 9000.0f, camp.y, camp.z}) && halves.Waiting() && halves.Props().empty() &&
                  streamer.placedStats().objects == 0u, "the old place is gone: %zu props", halves.Props().size());
        CHECK(halves.Ahead(eye) && halves.Ahead(eye) && halves.AheadEye().x == eye.x, "another place");
        halves.Update(eye);
        CHECK(!halves.Waiting() && Sorted(halves) == driven && streamer.placedStats().objects == driven.size(),
              "in halves %zu, at once %zu props", halves.Props().size(), driven.size());
        CHECK(halves.Ahead({camp.x - 9000.0f, camp.y, camp.z}), "a place nobody arrives at");
        halves.Update(eye);
        CHECK(!halves.Waiting() && Sorted(halves) == driven, "back without arriving: %zu props", halves.Props().size());
    }

    // Several threads make the same list as one, in the same order: far jumps and short ones that
    // keep a part of the cells.
    {
        const Vec3f way[] = {camp, {camp.x + 420.0f, camp.y, camp.z + 150.0f}, {-51735.0f, 886.0f, -38773.0f}, {-20000.0f, 0.0f, 15000.0f},
                             {31000.0f, 0.0f, -8000.0f}, {5000.0f, 0.0f, 42000.0f}, {5030.0f, 0.0f, 42020.0f}, camp};
        const auto same = [](const Prop& a, const Prop& b) {
            return a.kind == b.kind && a.rule == b.rule && memcmp(a.rows, b.rows, sizeof(a.rows)) == 0 &&
                   memcmp(&a.pos, &b.pos, sizeof(a.pos)) == 0 && memcmp(&a.colour, &b.colour, sizeof(a.colour)) == 0;
        };
        std::vector<std::vector<Prop>> lists;
        for (const char* threads : {"propsthreads=1", "propsthreads=2", "propsthreads=3", "propsthreads=4"})
        {
            tune::SetSegment(threads);
            RetailProps made;
            CHECK(made.Init(land, roads, world, &streamer), "%s", threads);
            size_t place = 0u, count = 0u;
            uint32_t micros = 0u;
            for (const Vec3f& to : way)
            {
                if (place % 2u == 1u)
                    made.Ahead(to);
                made.Update(to);
                micros += made.ListMicros();
                made.Update(to);
                const std::vector<Prop>& props = made.Props();
                if (lists.size() <= place)
                    lists.push_back(props);
                const std::vector<Prop>& one = lists[place];
                CHECK(props.size() == one.size() && std::equal(props.begin(), props.end(), one.begin(), same),
                      "%s, place %zu: %zu props, one thread %zu", threads, place, props.size(), one.size());
                count += props.size();
                ++place;
            }
            CHECK(count > 300u, "%zu props", count);
            printf("[retail_automesh_test] %s: %zu props at %zu places in %.2f s\n", threads, count, place, micros * 1.0e-6);
        }
        tune::ClearSegment();
    }

    // While driving the props load beside the frame loop, the nearest first, and never past the budget.
    Usa1StreamBudget game, tight;
    game.maxResidentBitmapBytes = 6u * 1024u * 1024u;  // as the game: the camp needs 4.4 MiB
    tight.maxResidentBitmapBytes = 3u * 1024u * 1024u;
    for (const bool enough : {true, false})
    {
        Usa1SectorStreamer other;
        CHECK(other.Open(usa1.c_str(), (root + "/WORLD").c_str(), &catalog, enough ? &game : &tight), "another streamer");
        RetailProps slow;
        CHECK(slow.Init(land, roads, world, &other), "another generator");
        slow.Update(camp);
        slow.Update(camp); // no jump: the streamer must not load everything at once
        for (int i = 0; i < 40 * 15; ++i)
            if (i % 15 == 0)
                other.UpdateAtPosition(camp.x, camp.z);
            else
                other.PumpReader();
        const PlacedObjectStats late = other.placedStats();
        const uint32_t loads = other.telemetry().totalStreamedBitmapLoads;
        other.UpdateAtPosition(camp.x, camp.z);
        CHECK(late.meshes == stats.meshes && late.missingMeshes == 0u && (late.missingBitmaps == 0u) == enough,
              "after 40 steps: %u meshes, %u and %u textures missing", late.meshes, late.missingMeshes, late.missingBitmaps);
        CHECK(other.telemetry().totalStreamedBitmapLoads == loads, "nothing is read over and over");
        CHECK(other.telemetry().residentBitmapBytes <= (enough ? game : tight).maxResidentBitmapBytes, "within the budget");
    }

    // Burnt places: the rules OnIncinerated put trunks there, and four of the objects carry the loop of the fire.
    {
        props.Update(camp);
        streamer.UpdateAtPosition(camp.x, camp.z);
        CHECK(streamer.placedFires().empty(), "nothing burns at the camp: %zu", streamer.placedFires().size());
        const Vec3f burnt = {-51735.0f, 886.0f, -38773.0f};
        props.Update(burnt);
        streamer.UpdateAtPosition(burnt.x, burnt.z);
        uint32_t trunks = 0u;
        bool found = false;
        for (const Prop& p : props.Props())
            trunks += props.Generator().RuleOf(p).name.compare(0u, 9u, "DebrisFeu") == 0;
        for (const Vec3f& fire : streamer.placedFires())
            found = found || hypotf(fire.x + 51728.0f, fire.z + 38746.0f) < 0.5f;
        CHECK(trunks > 20u && streamer.placedFires().size() > 20u, "%u trunks, %zu fires", trunks, streamer.placedFires().size());
        CHECK(found, "the stump at -51728 -38746 burns");
    }

    TestHitProps(land, roads, world, &streamer, camp);

    // Barrels
    const Prop* barrel = nullptr;
    Vec3f at = camp;
    for (int i = 0; i < 200 && !barrel; ++i)
    {
        at.x += 350.0f;
        fresh.Update(at);
        for (const Prop& p : fresh.Props())
            if (fresh.Generator().RuleOf(p).name == "IT_Fuel01")
                barrel = &p;
    }
    CHECK(barrel != nullptr, "a fuel barrel within 70 km");
    if (barrel)
    {
        const Vec3f pos = barrel->pos;
        const size_t before = fresh.Props().size();
        std::vector<uint32_t> nodes;
        CHECK(fresh.CollectBarrels({pos.x + 6.0f, pos.y, pos.z}, 2.5f, &nodes).fuel == 0u, "out of reach");
        const FuelDrumsTaken found = fresh.CollectBarrels({pos.x + 2.0f, pos.y, pos.z}, 2.5f, &nodes);
        CHECK(found.fuel == 100u && found.drums == 1u, "%u fuel for %u drums", found.fuel, found.drums);
        CHECK(fresh.Props().size() < before && fresh.CollectBarrels(pos, 2.5f, &nodes).fuel == 0u, "gone");

        // What stays is what a new list without the barrel has, also when the job was busy with an older one.
        const std::vector<std::string> without = Sorted(fresh);
        const uint32_t parts = streamer.placedStats().parts, objects = streamer.placedStats().objects;
        CHECK(objects == without.size() && without.size() < before && parts > 0u, "%u props, %u parts", objects, parts);
        RetailProps ride;
        CHECK(ride.Init(land, roads, world, &streamer), "generator of the ride");
        ride.Update(at);
        // The streamer keeps the solid shapes of the barrel until its next step: `nodes` has to name them all.
        streamer.UpdateAtPosition(pos.x, pos.z);
        const auto solidAt = [&](bool named) {
            size_t count = 0u;
            for (const WorldNode& node : streamer.placedColliders())
                if (hypotf(node.worldMatrix.m[12] - pos.x, node.worldMatrix.m[14] - pos.z) < 2.0f)
                    count += !named || std::find(nodes.begin(), nodes.end(), node.linkId) != nodes.end();
            return count;
        };
        nodes.clear();
        const size_t solid = solidAt(false);
        {
            // A long truck gets it before its nose is there, a short car at 5 m not yet.
            RetailProps truck;
            CHECK(truck.Init(land, roads, world, &streamer), "generator of the truck");
            truck.Update(at);
            CHECK(truck.CollectBarrels({pos.x + 5.0f, pos.y, pos.z}, 2.5f, &nodes).fuel == 0u, "5 m before a car");
            CHECK(truck.CollectBarrels({pos.x + 5.0f, pos.y, pos.z}, 3.9f, &nodes).fuel == 100u, "5 m before a truck");
            nodes.clear();
        }
        CHECK(solid > 0u, "the barrel is solid");
        ride.Update(at); // a list with the barrel waits to be taken over
        CHECK(ride.CollectBarrels({pos.x + 2.0f, pos.y, pos.z}, 2.5f, &nodes).fuel == 100u && Sorted(ride) == without &&
                  streamer.placedStats().parts == parts && streamer.placedStats().objects == objects, "at once");
        CHECK(solidAt(false) == solid && solidAt(true) == solid, "%zu of %zu solid nodes named", solidAt(true), solid);
        streamer.UpdateAtPosition(pos.x, pos.z);
        CHECK(solidAt(false) == 0u, "no longer solid after the next step");
        ride.Update(at);
        CHECK(Sorted(ride) == without && streamer.placedStats().parts == parts && streamer.placedStats().objects == objects &&
                  ride.CollectBarrels(pos, 2.5f, &nodes).fuel == 0u, "the older list brings it back");

        // Driving 1.5 km away and back does not bring it back
        for (int step = 1; step <= 20; ++step)
        {
            const float away = 150.0f * static_cast<float>(step <= 10 ? step : 20 - step);
            ride.Update({at.x + away, at.y, at.z});
        }
        ride.Update(at); // the list made at the last step
        ride.Update(at);
        CHECK(ride.CollectBarrels(pos, 2.5f, &nodes).fuel == 0u, "driving brings it back");
        // Neither does being set down 350 m away, but 400 m do
        ride.Update({at.x + 350.0f, at.y, at.z});
        ride.Update(at);
        CHECK(ride.CollectBarrels(pos, 2.5f, &nodes).fuel == 0u, "a short jump brings it back");
        ride.Update({at.x + 5000.0f, at.y, at.z});
        ride.Update(at);
        CHECK(Sorted(ride).size() == before && ride.CollectBarrels(pos, 2.5f, &nodes).fuel == 100u, "not back after a camp change");

        // A group
        const Prop* group = nullptr;
        for (int i = 0; i < 400 && !group; ++i)
        {
            at.x += i % 100 == 99 ? -34650.0f : 350.0f;
            at.z += i % 100 == 99 ? 1500.0f : 0.0f;
            fresh.Update(at);
            for (const Prop& p : fresh.Props())
                if (fresh.Generator().RuleOf(p).name == "IT_Fuel02")
                    group = &p;
        }
        CHECK(group != nullptr, "a group of fuel drums");
        if (group)
        {
            const FuelDrumsTaken four = fresh.CollectBarrels(Vec3f(group->pos), 2.5f, &nodes);
            CHECK(four.fuel == 400u && four.drums == 4u, "%u fuel for %u drums of a group", four.fuel, four.drums);
        }
    }
}

} // namespace

int main()
{
    TestRules();
    TestLeaves();
    TestCircles();
    const std::string root = GameRoot();
    if (FILE* f = fopen((root + "/WORLD/USA1.DPC").c_str(), "rb"))
    {
        fclose(f);
        tune::Set("ringstep", 2, false); // the cells of the props found both ways
        TestRetailWorld(root);
        CHECK(g_propCellsWrong == 0u, "%u cells of the props found wrong", g_propCellsWrong.load());
    }
    else
        printf("[retail_automesh_test] retail data not found; skipped\n");
    printf("[retail_automesh_test] %d/%d checks passed\n", g_checks - g_failures, g_checks);
    return g_failures ? 1 : 0;
}
