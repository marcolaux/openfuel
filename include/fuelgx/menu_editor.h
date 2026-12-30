#pragma once
// The race editor of the menu: the rules of the original and the route on the map. Portable. docs/MENUS.md, "Race editor".

#include "fuelgx/gps_route.h"
#include "fuelgx/menu_map.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace fuelgx
{

constexpr uint32_t kEditorSlots = 10u;     // text 5955
constexpr uint32_t kEditorMaxPoints = 32u; // as the original
constexpr int32_t kEditorMaxKm = 150;      // 0x00475DD6
constexpr size_t kEditorRoadSegments = 5000u; // of the roads drawn at once

enum class EditorMode : uint8_t // order of the entries of the page and of its subtitles
{
    Create,
    Edit,
    Delete,
    Try,
};

struct EditorRaceInfo
{
    bool used = false;
    bool loop = false; // a circuit of the port's earlier editor: closed at the start
    std::string name;
    std::vector<MapPoint> points;
};

// The road network of the world, as far as the editor needs it.
struct EditorRoads
{
    virtual ~EditorRoads() = default;
    // Lines of the roads of zoom level `level` (EditorRoadLevel) touching the rectangle, within `minStep` metres of the road: `counts[i]` points each, one after
    // the other, about `maxSegments` segments at most.
    virtual void Collect(float x0, float z0, float x1, float z1, uint32_t level, float minStep, size_t maxSegments,
                         std::vector<MapPoint>* points, std::vector<uint32_t>* counts) const = 0;
    // The roads to measure a race along; none: straight lines.
    virtual const RouteRoads* Route() const { return nullptr; }
    // The point of a road a race point can be put on, within `radius` metres of `p`: none at or close to a junction.
    virtual bool Nearest(MapPoint p, float radius, MapPoint* out) const = 0;
};

struct MenuEditorData
{
    EditorRaceInfo races[kEditorSlots];
    std::shared_ptr<const EditorRoads> roads; // none: points go anywhere
};

// The race being edited.
struct EditorSession
{
    EditorMode mode = EditorMode::Create;
    uint32_t slot = 0u;
    bool loop = false;
    bool full = false;    // more than a race can hold was asked for
    int32_t picked = -1;  // point taken up with "select", carried by the cursor
    std::vector<MapPoint> points;
};

// The zoom level of the original's map at a view `viewMeters` high (0x0049F9B0, 0x004AC3D0), 0 close to 4 far, and
// whether it draws a road of a type there (the table set up by 0x006F24A0).
uint32_t EditorRoadLevel(float viewMeters);
bool EditorRoadShown(uint32_t roadType, uint32_t level);

// The estimated length of a race (0x004608A0): from each point to the next along the roads, straight where no road
// leads. The ways are searched a few road pieces at a time; a leg not yet searched counts straight.
class EditorLength
{
public:
    void Clear();
    // Searches up to `pieces` road pieces further (all of them: UINT32_MAX) and returns the length in metres.
    float Update(const RouteRoads* roads, const std::vector<MapPoint>& points, bool loop, uint32_t pieces);

private:
    struct Leg
    {
        MapPoint a, b;
        float meters;
    };
    std::vector<Leg> known_;
    RouteSearch search_;
    Leg next_ = {};
    bool searching_ = false;
};
// As the original shows it: whole kilometres, rounded at 500 m (0x00475D80), miles cut off from those.
int32_t EditorLengthKm(float meters);
int32_t EditorLengthMiles(int32_t km);

enum class EditorCheck : uint8_t
{
    Valid,   // save or not
    Invalid, // too long or no start and finish
    Empty,   // nothing placed in a new race: leave at once
};
EditorCheck CheckEditorRace(const EditorSession& s, float lengthMeters);

// The point of the race within `radius` of `p`, or -1.
int32_t EditorPointAt(const EditorSession& s, MapPoint p, float radius);
// The keys of the original's map (0x004651F0). `radius` finds a road, `hitRadius` a point of the race.
// Cross: a new point on a road near `cursor`. Nothing while a point is carried, on another point, or when the race is
// full; on the start, the new point goes exactly there.
bool EditorPlace(EditorSession* s, const EditorRoads* roads, MapPoint cursor, float radius, float hitRadius);
// Square: the carried point, else the one under the cursor, else the last one.
bool EditorRemove(EditorSession* s, MapPoint cursor, float hitRadius);
// Triangle: takes up the point under the cursor; with one in hand, puts it down on a road near `cursor`.
bool EditorSelect(EditorSession* s, const EditorRoads* roads, MapPoint cursor, float radius, float hitRadius);

struct WorldTerrain;
struct PlayerProfileSave;
struct CareerCatalog;

// menu_editor_data.cpp: the slots of the profile and back. A saved race keeps what the pages do not show (rules, laps,
// opponents, weather); a new one is a run from start to finish with five opponents.
void FillEditorRaces(const PlayerProfileSave& profile, MenuEditorData* out);
bool StoreEditedRace(const EditorRaceInfo& race, uint32_t slot, const CareerCatalog& career, PlayerProfileSave* profile);
std::shared_ptr<const EditorRoads> MakeTerrainEditorRoads(const WorldTerrain& terrain); // menu_editor_roads.cpp

} // namespace fuelgx
