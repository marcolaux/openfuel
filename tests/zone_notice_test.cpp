// Host test: the region lookup and the notice above the minimap (zone_notice.h). With the retail island file present
// the 19 regions are checked against the hubs' names.
#include "fuelgx/zone_notice.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/vita_platform.h"
#include "retail_path.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

using namespace fuelgx;

static int g_checks = 0;
static int g_failures = 0;
#define CHECK(c)                                                  \
    do                                                            \
    {                                                             \
        ++g_checks;                                               \
        if (!(c))                                                 \
        {                                                         \
            ++g_failures;                                         \
            std::printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); \
        }                                                         \
    } while (0)

static GenWorldRegion Named(const char* name)
{
    GenWorldRegion r;
    std::memcpy(r.header, name, std::strlen(name));
    return r;
}

static void Synthetic()
{
    GenWorldInfo gen;
    // An L-shaped region and a square filling its corner; the edges are deliberately out of order.
    gen.regionVertices = {{0, 0}, {20, 0}, {20, 10}, {10, 10}, {10, 20}, {0, 20}, {20, 20}};
    gen.regionEdges = {{0, 1}, {1, 2}, {2, 3}, {3, 4}, {4, 5}, {5, 0}, {4, 6}, {6, 2}};
    gen.regions = {Named("Yellowstone"), Named("Lake")};
    gen.regions[0].edges = {3, 0, 5, 1, 4, 2};
    gen.regions[1].edges = {2, 7, 6, 3};
    CHECK(WorldRegionAt(gen, 5, 5) == 0);
    CHECK(WorldRegionAt(gen, 15, 5) == 0);
    CHECK(WorldRegionAt(gen, 5, 15) == 0);
    CHECK(WorldRegionAt(gen, 15, 15) == 1);
    CHECK(WorldRegionAt(gen, 25, 5) == -1);
    CHECK(WorldRegionAt(gen, -1, 5) == -1);

    CareerCatalog career;
    HubInfo hub;
    hub.name = "YellowStone"; // the hub file writes it otherwise than the region
    hub.uid = 1071u;
    career.hubs.push_back(hub);
    CHECK(WorldRegionNameTt(gen, 0, career) == 1071u);
    CHECK(WorldRegionNameTt(gen, 1, career) == kTextOutOfArea);
    CHECK(WorldRegionNameTt(gen, -1, career) == kTextOutOfArea);

    CHECK(ZoneNoticeStatusTt(false, false, false) == 958u);
    CHECK(ZoneNoticeStatusTt(true, false, false) == 960u);
    CHECK(ZoneNoticeStatusTt(true, true, false) == 5988u);
    CHECK(ZoneNoticeStatusTt(true, true, true) == 5996u);

    ZoneNotice n;
    float start = 100.0f;
    CHECK(StepZoneNotice(&n, 0, false, 101.0f, &start) == 1.0f && start == 100.0f);
    CHECK(StepZoneNotice(&n, 0, false, 103.5f, &start) == 0.5f);
    CHECK(StepZoneNotice(&n, 0, false, 105.0f, &start) == 0.0f);
    CHECK(StepZoneNotice(&n, 1, false, 106.0f, &start) == 1.0f && start == 106.0f); // another region: again
    CHECK(StepZoneNotice(&n, -1, false, 120.0f, &start) == 1.0f);                   // outside: stays
    CHECK(StepZoneNotice(&n, -1, false, 140.0f, &start) == 1.0f);
    CHECK(StepZoneNotice(&n, 1, false, 141.0f, &start) == 1.0f);
    CHECK(StepZoneNotice(&n, 1, false, 146.0f, &start) == 0.0f);
    // The count of a race: hidden, and one second of fading at the start signal.
    CHECK(StepZoneNotice(&n, 1, true, 200.0f, &start) == 0.0f);
    CHECK(StepZoneNotice(&n, 1, false, 200.25f, &start) == 0.75f);
    CHECK(StepZoneNotice(&n, 1, false, 201.0f, &start) == 0.0f);
}

static void Retail()
{
    const std::string path = RetailPath("WORLD/USA1.DPC");
    dpc::ResourceRegistry reg;
    const dpc::Archive* arc = nullptr;
    const char* why = "";
    if (!reg.LoadArchiveFromFile(path.c_str(), &arc, &why))
    {
        std::printf("zone_notice_test: retail island file not loaded (%s), skipped\n", why);
        return;
    }
    GenWorldInfo gen;
    for (uint32_t i = 0; i < arc->objectCount; ++i)
        if (arc->objects[i]->classCrc == DpcNameId("GenWorld_Z"))
            CHECK(ParseGenWorldPayload(arc->objects[i]->bodyData, arc->objects[i]->unpackedSize, &gen));
    CHECK(gen.regions.size() == 19u);
    // Where the port's first camp and the CR1 start line are.
    const int region = WorldRegionAt(gen, -53573.5f, -28864.4f);
    CHECK(region >= 0 && std::strcmp(reinterpret_cast<const char*>(gen.regions[region].header), "YellowStone") == 0);
    CHECK(WorldRegionAt(gen, 65600.0f, 70000.0f) == -1);
}

int main()
{
    Synthetic();
    Retail();
    std::printf("zone_notice_test: %d checks, %d failures\n", g_checks, g_failures);
    return g_failures ? 1 : 0;
}
