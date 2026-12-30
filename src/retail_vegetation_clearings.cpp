// The places the original keeps free of plants for its races and points of interest: call back 0x00557650 of the plant
// generator, tests 0x004F8A80 (races) and 0x004ED9E0 (points of interest).
#include "fuelgx/ingame_hud_menu.h"
#include "fuelgx/race_rtc.h"
#include "fuelgx/retail_vegetation.h"

namespace fuelgx {
namespace {

constexpr float kRaceGridCell = 156.25f;  // 10 km in 64 cells that repeat (0x004FCE40)
constexpr float kPoiGridCell = 5000.0f;   // 0x004ECF00
constexpr float kPoiGridOrigin = -70000.0f;
constexpr float kGateRadius = 25.0f;
constexpr float kPoiRadius = 25.0f;

// The starting grid: two cars side by side, 10 m per row (0x004F9080).
float GridRadius(int32_t opponents) { return static_cast<float>((opponents + 1) / 2 + 1) * 10.0f; }

} // namespace

void AppendCourseClearings(const std::vector<RaceCourse>& courses, const CareerCatalog& catalog,
                           std::vector<VegetationClearing>* out)
{
    for (const RaceCourse& course : courses)
    {
        // The course is entered in the grid with the opponents of its own definition. AddMissionParam (0x00575C6B)
        // replaces their number later, but not the entry.
        const int32_t defined = course.nbAiHint > 0 ? course.nbAiHint : 0;
        const MissionParamInfo* params = catalog.FindMissionParamByCrc(course.nameCrc);
        const int32_t opponents =
            params && !params->aiVehicleIds.empty() ? static_cast<int32_t>(params->aiVehicleIds.size()) : defined;
        VegetationClearing c;
        c.gridCell = kRaceGridCell;
        c.addsRoadWidth = true;
        c.radius = GridRadius(opponents);
        c.gridReach = GridRadius(defined);
        c.x = c.roadX = course.startPos.x;
        c.z = c.roadZ = course.startPos.z;
        out->push_back(c);
        if (course.hasFinishGate)
        {
            c.x = c.roadX = course.finishGate.nodePos.x;
            c.z = c.roadZ = course.finishGate.nodePos.z;
            out->push_back(c);
        }
        c.radius = c.gridReach = kGateRadius;
        for (const RaceCheckpointGate& gate : course.checkpoints)
        {
            c.x = gate.center.x;
            c.z = gate.center.z;
            c.roadX = gate.nodePos.x;
            c.roadZ = gate.nodePos.z;
            out->push_back(c);
        }
    }
}

void AppendPoiClearings(const CareerCatalog& catalog, std::vector<VegetationClearing>* out)
{
    for (const PoiInfo& poi : catalog.pois)
    {
        VegetationClearing c;
        c.x = poi.pos.x;
        c.z = poi.pos.z;
        c.radius = kPoiRadius;
        c.gridOrigin = kPoiGridOrigin;
        c.gridCell = kPoiGridCell;
        out->push_back(c);
    }
}

} // namespace fuelgx
