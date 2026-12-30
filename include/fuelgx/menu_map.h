#pragma once
// The MAP tab: what it shows (MenuMapData) and the arithmetic behind it. Portable, no drawing API. The pages themselves
// are MenuScreens members in menu_map_page.cpp. Sources, addresses and assumptions: docs/MENUS.md, "Map".

#include <cstddef>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace fuelgx
{

constexpr uint32_t kMapZones = 19u;          // order of hubinfos.tsc "SetHubTargetInfos"
constexpr float kMapHalf = 70000.0f;         // the clip maps cover -70000..70000 m (0x004AE7D0); north is -Z
constexpr float kMapOverviewExtent = 140000.0f; // Param/pp001.tsc PP 320
constexpr float kMapCloseExtent = 1500.0f;   // PP 340
constexpr float kMapPoiExtent = 70000.0f;    // wider than this shows camps only (own choice, as the PC pictures look)

struct MapPoint
{
    float x = 0.0f, z = 0.0f; // world metres
};

// PP 321..339: how much of the world the map shows up and down when zoomed on a zone.
float MapZoneExtent(uint32_t zone);
// Zone borders: the regions of GenWorld_Z once set (MapSetZoneOutline), else what was measured from the PC's map picture.
void MapSetZoneOutline(uint32_t zone, const std::vector<MapPoint>& points);
// The closed outline of a region given as loose edges, in any order; false when they do not close into one loop.
bool MapOutlineFromEdges(const std::vector<std::pair<MapPoint, MapPoint>>& edges, std::vector<MapPoint>* out);
size_t MapZoneOutline(uint32_t zone, const MapPoint** points);
MapPoint MapZoneCentre(uint32_t zone); // of the outline's bounding box
int32_t MapZoneAt(MapPoint p);         // -1 outside all zones
// Triangles that fill the zone, as triples of outline points.
void MapZoneTriangles(uint32_t zone, std::vector<MapPoint>* out);

// Clips a convex polygon of up to 8 points to a rectangle; `out` holds 16. Returns the number of points.
size_t MapClipPolygon(const MapPoint* in, size_t n, float x0, float z0, float x1, float z1, MapPoint* out);

struct MapTile
{
    uint8_t level = 0; // 0..4: 1, 2, 4, 8, 16 tiles a side
    uint8_t col = 0, row = 0;
    bool operator==(const MapTile& o) const { return level == o.level && col == o.col && row == o.row; }
};

constexpr uint32_t kMapLevels = 5u;
constexpr size_t kMapMaxTiles = 12u; // resident at once; 256 KB each at the most
inline float MapTileSize(uint32_t level) { return 2.0f * kMapHalf / static_cast<float>(1u << level); }
// Number of the material "CLIPMAPS_<n>" (row major, north first).
uint32_t MapTileNumber(const MapTile& t);
uint32_t MapTileMaterial(const MapTile& t); // its name id
// The coarsest level with about a texel per screen pixel.
uint32_t MapTileLevel(float pixelsPerMetre);
// The tiles of `level` that show in the rectangle, at most `max`, the middle first.
void MapVisibleTiles(uint32_t level, float x0, float z0, float x1, float z1, size_t max, std::vector<MapTile>* out);
// One step of loading: adds at most `add` missing tiles of `wanted` to `resident`, dropping what is no longer wanted when
// there is no room, and everything else once all of `wanted` is there. The tile of level 0 always stays. True on change.
bool MapStepTiles(const std::vector<MapTile>& wanted, size_t add, std::vector<MapTile>* resident);

enum class MapItemKind : uint8_t
{
    Camp,
    Heliport,
    Career,
    Challenge,
    Vista,
    Livery,
    Doppler,
    Maverick,
    Checkpoint, // the gates of the race that runs
    Finish,
};

struct MapItem
{
    MapItemKind kind = MapItemKind::Camp;
    uint8_t zone = 0;
    MapPoint pos;
    int32_t nameTt = -1;
    std::string name;       // when there is no text
    int32_t medal = 3;      // career: 0 gold, 1 silver, 2 bronze, 3 none
    int32_t stars = 0;      // career: stars won
    float bestTime = 0.0f;  // seconds, 0 none
    bool done = false;      // challenge won; vista point or livery found (else only known from a caught truck)
    uint8_t truck = 0;      // Doppler: 0 vista points, 1 liveries, 2 challenges
    uint8_t number = 0;     // Doppler, Maverick: its bit in the profile
    bool placed = true;     // false until the position of a truck or Maverick is known
};

struct MapZoneInfo
{
    bool open = false;
    int32_t starsNeeded = 0; // still missing
    int32_t careerStars = 0, careerStarsMax = 0;
    int32_t challenges = 0, challengesMax = 0;
    int32_t vistas = 0, vistasMax = 0;
    int32_t liveries = 0, liveriesMax = 0;
    int32_t doppler = 0, dopplerMax = 0;
};

struct MenuMapData
{
    MapZoneInfo zones[kMapZones];
    std::vector<MapItem> items; // camps of all zones; the rest only in open zones and only what is known
    bool hasPlayer = false;
    MapPoint player;
    float playerYaw = 0.0f; // atan2(forward.x, forward.z)
    bool hasTarget = false;
    MapPoint target; // the GPS target
};

struct MapView
{
    MapPoint centre;
    float extent = kMapOverviewExtent; // metres from the top to the bottom edge of the map's frame
};

constexpr float kMapFollowExtent = 57245.0f; // the widest zone zoom
// Where the view goes for a zoom and a cursor: the middle of the world at the overview, the cursor at every zone zoom.
MapView MapViewFor(float extent, MapPoint cursor);
// Index into `items` of the nearest item within `radius`, -1. Camps only unless `all`.
int32_t MapItemAt(const MenuMapData& data, MapPoint p, float radius, bool all);

} // namespace fuelgx
