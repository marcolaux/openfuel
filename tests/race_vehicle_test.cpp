// Which vehicle a race gives the player, and that it is loaded once: forced, not forced, restarts, and the way back.
#include "fuelgx/race_vehicle.h"

#include <cstdio>
#include <set>
#include <vector>

using namespace fuelgx;

static int g_failures = 0;
#define CHECK(c) ((c) ? (void)0 : (void)(std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c), ++g_failures))

namespace
{
struct Entry
{
    std::string vehClass, terrainType, meshId;
};
const std::vector<Entry> kTable = {
    {"BUGGY", "OFF", "MESH_ID_BUGGY_OFF_3"}, // 0, the player's
    {"BIKE", "OFF", "MESH_ID_BIKE_OFF_1"},   // 1
    {"BIKE", "ROAD", "MESH_ID_BONUS_ROAD_3"}, // 2, the Damocles
    {"BIKE", "ROAD", "MESH_ID_BIKE_ROAD_1"}, // 3
    {"BIKE", "ROAD", "MESH_ID_BIKE_ROAD_2"}, // 4, the player's too
    {"SUV", "ALL", "MESH_ID_SUV_ALL_1"},     // 5
};

// As ActivatePlayableEvent does it, with a slot that counts what it loads.
struct Game
{
    std::set<uint32_t> owned = {0u, 4u};
    uint32_t selected = 0u;
    int32_t before = -1, slot = 0;
    uint32_t loads = 0u;

    void Load(uint32_t v)
    {
        loads += static_cast<int32_t>(v) != slot ? 1u : 0u;
        slot = static_cast<int32_t>(v);
        selected = v;
    }
    void Go(const MissionNeededVehicleInfo* needed, bool damocles = false)
    {
        loads = 0u;
        if (before >= 0)
            selected = static_cast<uint32_t>(before);
        before = -1;
        const uint32_t drives = VehicleForRace(needed, selected, static_cast<uint32_t>(kTable.size()), damocles,
                                               [](uint32_t i) { return i < kTable.size() ? &kTable[i] : nullptr; },
                                               [this](uint32_t i) { return owned.count(i) != 0u; });
        if (drives != selected)
            before = static_cast<int32_t>(selected);
        Load(drives);
    }
    uint32_t Saved() const { return before >= 0 ? static_cast<uint32_t>(before) : selected; }
};

MissionNeededVehicleInfo Rule(const char* mesh, const char* terrain, const char* vehClass)
{
    MissionNeededVehicleInfo n;
    n.exactMeshId = mesh, n.terrainFilter = terrain, n.classFilter = vehClass;
    return n;
}
} // namespace

int main()
{
    const MissionNeededVehicleInfo bikeRoad = Rule("", "ROAD", "BIKE"), buggy = Rule("", "", "BUGGY"), any = Rule("", "", ""),
                                   all = Rule("", "ALL", ""), offAll = Rule("", "OFF_ALL", ""), exact = Rule("MESH_ID_BIKE_OFF_1", "", ""),
                                   nobody = Rule("", "", "QUAD"), damocles = Rule("MESH_ID_BONUS_ROAD_3", "", "");
    for (const MissionNeededVehicleInfo* rule : {static_cast<const MissionNeededVehicleInfo*>(nullptr), &any, &buggy, &offAll, &nobody})
    {
        Game g; // the player's own stays, also when no vehicle fits
        g.Go(rule);
        CHECK(g.slot == 0 && g.loads == 0u && g.before < 0);
        g.Go(rule);
        CHECK(g.slot == 0 && g.loads == 0u && g.Saved() == 0u);
    }
    const struct { const MissionNeededVehicleInfo* rule; int32_t gives; bool damocles; } forced[] = {
        {&bikeRoad, 4, false},  // the player's own comes before the first of the table
        {&exact, 1, false},     // nobody's: the first of all
        {&all, 5, false},       // ALL is a kind of its own
        {&damocles, 2, true},
    };
    for (const auto& f : forced)
    {
        Game g;
        g.Go(f.rule, f.damocles);
        CHECK(g.slot == f.gives && g.loads == 1u && g.Saved() == 0u);
        for (int restart = 0; restart < 2; ++restart)
        {
            g.Go(f.rule, f.damocles);
            CHECK(g.slot == f.gives && g.loads == 0u && g.Saved() == 0u);
        }
        g.Go(&bikeRoad); // another race: from the player's own again, not from the one forced before
        CHECK(g.slot == 4 && g.loads == (f.gives == 4 ? 0u : 1u) && g.Saved() == 0u);
        g.Go(nullptr); // a camp
        CHECK(g.slot == 0 && g.loads == 1u && g.before < 0);
    }
    Game g; // the Damocles is for its race only
    g.owned.clear();
    g.Go(&bikeRoad);
    CHECK(g.slot == 3);
    g.Go(&damocles);
    CHECK(g.slot == 0 && g.before < 0);

    std::printf("race_vehicle_test: %s\n", g_failures ? "FAIL" : "PASS");
    return g_failures ? 1 : 0;
}
