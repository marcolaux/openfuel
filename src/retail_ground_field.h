// The retail ground as a function of the world position: height, normal, the features carved into it and
// the composite surface (materials, colours, decals). Port of the GenWorld generator in FUEL.exe
// (height 0x00648650 / 0x0064D550, surface 0x007DCB00 / 0x006AC120).
//
// GroundWorld holds the immutable world data and is shared. GroundField evaluates it with private caches:
// use one per thread.
#pragma once

#include <memory>
#include <unordered_map>
#include <utility>
#include <vector>

#ifdef __vita__
#include <psp2/kernel/threadmgr.h>
#else
#include <mutex>
#endif

#include "fuelgx/world_terrain.h"
#include "retail_ground_noise.h"
#include "retail_ground_roads.h"

namespace fuelgx
{
namespace retail_ground
{

constexpr uint32_t kGroundMapCount = 31; // GenWorld binary slots; 0 = height

constexpr float kHeightRange = 10000.0f; // metres of a full-scale height map value
constexpr float kFormCellMetres = 256.0f; // cells of roads and places
constexpr uint32_t kMapOcclusion = 9; // light left in valleys

// A levelled place (camp, job site, lay-by); 0x0079C330, 0xB0 bytes in retail.
struct FlatPlace
{
    float x, y, z;
    float ux, uz, vx, vz; // half axes, scaled so that |d . u| = 1 on the edge
    float halfU, halfV;
    float edgeInv;
    float strength;
    float slopeX, slopeZ;
    float mapScale, mapOffset;
    float extra[4]; // +0x84, +0x90, +0x94, +0x98
    float stony;    // +0x9C
    int16_t mapSlot;
    uint8_t kind;     // +0xA2
    uint8_t priority; // +0xA3
    uint8_t flagA4;
    bool round;
    bool potholes;
    uint8_t flagA7;
    bool late; // applied after the roads

    float Radius() const;
    bool BoxOverlaps(float px, float pz, float reach) const;
    // Signed distance to the edge, positive inside, shrunk by `inset` (0x00799020).
    float Inside(float px, float pz, float inset) const;
};

struct GulchSegment
{
    float x0, z0, x1, z1;
    float dirX, dirZ, length;
    float perpOffset, alongOffset;
    float width;
    float y0, y1;
    float startDistance;
};

struct WorkBump
{
    float x0, z0, x1, z1;
    float dirX, dirZ, length;
    float perpOffset, alongOffset;
    float width;
    uint8_t kind; // 1..3
};

// The road next to a point (0x006FB3F0).
struct NearRoad
{
    float shoulder;     // distance to the nearest shoulder, 0 on a road
    bool found;
    float x, z;         // nearest point of the nearest centre line
    float dirX, dirZ;   // its direction
    uint32_t type, line;
};

// Cover of ground above the snow line, 0..1 (0x004DE850).
float SnowCover(float height, const Vec3f& normal);

// Everything of one 256 m cell that the ground is carved with. Immutable once published.
struct CorridorRoad
{
    float minX, minZ, maxX, maxZ; // where the segment has an influence
    const RoadPath* path;
    const RoadSegment* segment;
    uint32_t owner; // index into CorridorCell::paths
    bool Reaches(float x, float z) const { return x >= minX && x <= maxX && z >= minZ && z <= maxZ; }
};
struct CorridorCell
{
    std::vector<CorridorRoad> roads;
    std::vector<uint16_t> newestFirst; // indices into roads, in the order the game goes through them
    std::vector<std::shared_ptr<const RoadPath>> paths;
    std::vector<GulchSegment> gulches;
};
struct PlaceCell
{
    std::vector<FlatPlace> flats; // sorted by priority
    std::vector<WorkBump> bumps;
};
// The place generated at one lattice point beside a road, if any, clear of authored places and gulches.
struct SitePoint
{
    std::unique_ptr<const FlatPlace> site;
};

// Standing water: a level and the 100 m cells it fills (0x006FFDD0).
struct Lake
{
    float x, y, z, radius;
    float invCell;
    int32_t dim;
    std::vector<uint32_t> cells; // dim x dim bits, x first
    bool Covers(float px, float pz) const { return std::fabs(px - x) <= radius && CoversCell(px, pz); }
    bool CoversCell(float px, float pz) const;
};

constexpr uint32_t kGroundColourCount = 123;
struct GroundColour
{
    float r, g, b;
};
// Reads the "GenWorld Colors" script object into the order the generator uses.
bool ParseGroundColours(const char* text, size_t size, GroundColour* colours);

class GroundLock
{
public:
    GroundLock();
    ~GroundLock();
    GroundLock(const GroundLock&) = delete;
    GroundLock& operator=(const GroundLock&) = delete;
    void Lock();
    void Unlock();

private:
#ifdef __vita__
    SceKernelLwMutexWork m_mutex;
#else
    std::mutex m_mutex;
#endif
};

// Cells built by one thread are found by the others. The table is the ground around the player: a cell gives way to
// the one a table width further on.
template <typename Cell, int32_t kSide>
class SharedCells
{
public:
    SharedCells() : m_entries(static_cast<size_t>(kSide * kSide)) {}
    std::shared_ptr<const Cell> Find(int32_t cx, int32_t cz)
    {
        std::shared_ptr<const Cell> found;
        m_lock.Lock();
        const Entry& e = At(cx, cz);
        if (e.cx == cx && e.cz == cz)
            found = e.cell;
        m_lock.Unlock();
        return found;
    }
    void Store(int32_t cx, int32_t cz, std::shared_ptr<const Cell> cell)
    {
        m_lock.Lock();
        Entry& e = At(cx, cz);
        e.cx = cx;
        e.cz = cz;
        e.cell.swap(cell);
        m_lock.Unlock(); // the old cell is released outside the lock
    }

private:
    static_assert((kSide & (kSide - 1)) == 0, "power of two");
    struct Entry
    {
        int32_t cx = INT32_MIN, cz = INT32_MIN;
        std::shared_ptr<const Cell> cell;
    };
    Entry& At(int32_t cx, int32_t cz)
    {
        return m_entries[static_cast<size_t>((cz & (kSide - 1)) * kSide + (cx & (kSide - 1)))];
    }
    GroundLock m_lock;
    std::vector<Entry> m_entries;
};

class GroundWorld
{
public:
    static constexpr size_t kFlatPlaceBytes = 0x83u; // record of the GenWorld_Z object

    // `grids` are the GenWorld_Z binaries by slot; the streams are shared, not copied.
    void InitLandscape(uint32_t noiseSeed, const uint8_t* flatPlaceRecords, size_t flatPlaceCount,
                       const Format6ElevationGrid* grids, uint32_t gridCount);
    bool InitRoads(const uint8_t* gwRoadPayload, size_t size) { return roads.Parse(gwRoadPayload, size); }
    bool InitColours(const char* text, size_t size) { return ParseGroundColours(text, size, colours); }
    bool Ready() const { return maps[0].IsValid(); }
    // Depth of the point below the nearest lake surface; 0 on dry land (0x0065A390).
    float LakeDepth(float x, float y, float z) const;
    bool NearLake(float x, float z) const; // inside the cells a lake fills

    uint8_t permutation[256] = {};
    Format6ElevationGrid maps[kGroundMapCount];
    RoadNetwork roads;
    std::vector<FlatPlace> flats; // authored ones
    std::vector<Lake> lakes;
    GroundColour colours[kGroundColourCount] = {};

    // Wide enough for the tiles that show roads and places: 3 km around the player and the way ahead.
    mutable SharedCells<CorridorCell, 32> corridors; // 256 m
    mutable SharedCells<PlaceCell, 32> places;       // 256 m
    mutable SharedCells<SitePoint, 64> sites;        // 5 per 450 m
    // Whether the roads and places around a point are there already.
    bool FormsLoaded(float x, float z) const;
    std::shared_ptr<const RoadPath> FindPath(uint32_t line) const;
    void StorePath(uint32_t line, const std::shared_ptr<const RoadPath>& path) const;

private:
    void BuildLakes();
    mutable GroundLock m_pathLock;
    mutable std::unordered_map<uint32_t, std::weak_ptr<const RoadPath>> m_paths;
};

// Values the height evaluation leaves behind for the surface evaluation (the 0x80-byte retail record).
struct GroundPoint
{
    float x = 0.0f, z = 0.0f;
    float mapHeight = 0.0f;
    Vec3f mapNormal = {0.0f, 1.0f, 0.0f};
    float cliff = 0.0f;       // +0x18
    float mesaHeight = 0.0f;  // +0x1C
    float mesaMap = 0.0f;     // +0x24
    float flatten = 0.0f;     // +0x20 weight of the plain map height
    float noise15 = 0.0f;     // +0x28
    float noise4 = 0.0f;      // +0x2C
    float height = 0.0f;
    float gulchDepth = 0.0f; // carved here
    float gulchLevel = 0.0f; // bed level of the river
    bool onFlat = false, onGulch = false, onBump = false, onRoad = false;
    bool distant = false; // landscape only
};

constexpr uint8_t kNoLayer = 0xFFu;

// What covers the ground at a point (the 0x4C-byte record of 0x006AC120 and the values behind it).
struct GroundSurface
{
    GroundColour near = {0.0f, 0.0f, 0.0f}; // +0x08 ground below the grass
    GroundColour mid = {0.0f, 0.0f, 0.0f};  // +0x0C
    GroundColour far = {0.0f, 0.0f, 0.0f};  // +0x10 with the far grass mixed in
    GroundColour water = {0.0f, 0.0f, 0.0f};
    GroundColour soil = {0.0f, 0.0f, 0.0f}; // +0x18 grass / soil colour
    GroundColour road = {0.0f, 0.0f, 0.0f}; // +0x1C
    GroundColour stone = {0.0f, 0.0f, 0.0f}; // of dark rock, also where there is none
    float layerWeight[4] = {0.0f, 0.0f, 0.0f, 0.0f}; // heaviest first, sum <= 1
    uint8_t layerId[4] = {kNoLayer, kNoLayer, kNoLayer, kNoLayer}; // GenWorld material layers
    uint32_t field = 0;   // 0 none, 1 stubble, 2 crop
    float grass = 0.0f;   // climate and slope
    float turf = 0.0f, turfEdge = 0.0f;
    float tufts = 0.0f, tuftCover = 0.0f;
    float regionA = 0.0f; // share of the first climate region, makes the grass grow taller
    float rock = 0.0f, cliff = 0.0f;
    float occlusion = 1.0f;
    float snow = 0.0f, sand = 0.0f;
    float stony = 0.0f;
    float roadShare = 0.0f, tarmac = 0.0f, holes = 0.0f;
    uint16_t decal = kNoDecal;
    float decalAlpha = 0.0f, decalU = 0.0f, decalV = 0.0f;
    float gravel = 0.0f;                    // loose road surface
    float scree = 0.0f, boulders = 0.0f;
    float turfThin = 0.0f; // turf that shows in the colours
    float waterDepth = 0.0f;  // depth of the bed below the undisturbed level
    float waterShore = 2.0f;  // the visible water plane lies this far below that level
    float gulchShare = 0.0f;  // 1 river, 0 lake
};

constexpr uint32_t kSurfaceTypeCount = 18u;
constexpr float kNoWater = -10000.0f;

// Height of the visible water plane above the point, kNoWater on dry land.
float WaterLevel(const GroundPoint& point, const GroundSurface& surface);
// Shares of the SP_* driving surfaces, SP_TARMAC first; their sum is 1 (0x006B76A0).
void SurfaceTypes(const GroundPoint& point, const GroundSurface& surface, float (&weights)[kSurfaceTypeCount]);

class GroundField final : public BaseHeightSource
{
public:
    explicit GroundField(const GroundWorld* world);

    float MapHeight(float x, float z, Vec3f* normal) { return m_maps[0].EvalNormal(x, z, normal); }
    float Map(uint32_t slot, float x, float z) { return m_maps[slot].Eval(x, z); }
    // Landscape without roads, gulches and flat places (0x0064A2A0 with flags 3).
    float BaseHeight(float x, float z) override;
    // Final ground height (0x00648650).
    float Height(float x, float z);
    void Evaluate(float x, float z, GroundPoint* point);
    // The landscape as the tiles far away show it, without the detail relief. Retail knows the roads and
    // places of the streamed neighbourhood only (some 4 km); beyond it the ground is bare.
    void EvaluateDistant(float x, float z, GroundPoint* point);
    // Whether a gulch runs through the neighbourhood of the point.
    bool HasGulches(float x, float z);
    // Height of the cliffs at a point and how much cliff it is (0..1, 0x007A4C20).
    float CliffExact(float x, float z, const Vec3f& normal, float* mask);
    // Gulches, heaps of earth and flat places keep trees and bushes away (0x007831E0).
    bool ExcludesPlants(float x, float z);
    // Distance to the centre line of the road whose edge is nearest; `type` is its GwRoad_Z type. False when there
    // is none within `reach`.
    bool NearestRoad(float x, float z, float reach, float* distance, uint32_t* type);
    // Questions of the generator of props (retail_automesh.h).
    static constexpr uint32_t kAnyLine = UINT32_MAX;
    void NearestRoadLine(float x, float z, NearRoad* road);
    // Distance to the shoulder of the roads whose corridor holds the point, but `except`; 10000 outside of all
    // (0x006FA9A0, 0x006FAC40).
    float ShoulderDistance(float x, float z, uint32_t except);
    // The levelled place around a point, without its soft edge (0x0079BFD0).
    bool PlaceAt(float x, float z, FlatPlace* place);
    // The place whose centre is nearest to that of a rectangle it touches (0x0079BEA0).
    bool PlaceNear(float x0, float z0, float x1, float z1, FlatPlace* place);
    bool OnPlace(float x, float z); // 0x0079BDE0
    // Whether a gulch is carved here, and the nearest point of its centre line (0x007A0620).
    bool GulchAt(float x, float z, float* lineX, float* lineZ);
    bool FieldAt(float x, float z); // ploughed or sown (0x004DF670 with flag 0x80000)
    // How far a mesa or a dune field raises the ground there, 0 more than a metre above it (0x007A27C0).
    float DuneRise(const Vec3f& p);
    float LakeDepth(const Vec3f& p) const { return m_world->LakeDepth(p.x, p.y, p.z); }
    const GroundWorld& World() const { return *m_world; }
    // 0..1, the "roughness" and "rocky area" rules select by (0x006A6650, 0x006B7F10).
    float RoughnessClass(float x, float z);
    float RockyArea(float x, float z);

    // Materials and colours of an evaluated point; `normal` is the one of the final height and `canopyLight`
    // the light that reaches the ground below trees (1 = open).
    void Surface(const GroundPoint& point, const Vec3f& normal, float canopyLight, GroundSurface* out);

    // Indices into m_plasma; the numbers are the lattice size in metres.
    enum Noise : uint32_t
    {
        kHills15, kHills4, // detail relief
        kMat6, kMat200, kMat10a, kMat4, kMat10b, kMat50, kMat30, kMat100a, kMat3000, kMat100b, kMat100c,
        kMat100d, kMat100e, kMat500, kMat20000, kMat20333, kMat100f, kMat066, kMat10c, kMat3, kMat5000,
        kCliffMask, kCliffStep, kCliffRidge, kCliffEdge,
        kDune100, kDune50,
        kNoiseCount
    };
    float Plasma(Noise which, float x, float z) { return m_plasma[which].Eval(x, z); }

private:
    struct RoadCover
    {
        GroundColour colour = {0.0f, 0.0f, 0.0f};
        float edge = 0.0f, reach = 0.0f, level = 1e6f;
        float inside = 0.0f, crossing = 0.0f, holes = 0.0f, ditch = 0.0f, paved = 0.0f, gravel = 0.0f;
        uint16_t decal = kNoDecal;
        float decalAlpha = 0.0f, decalU = 0.0f, decalV = 0.0f;
    };
    struct RegionWeights
    {
        float a, b, c, d, rest, norm, variant;
    };
    GroundColour RegionColour(const RegionWeights& w, const uint8_t (&rows)[5]) const;
    float RoadSurface(const CorridorCell& cell, float x, float z, RoadCover* road);
    uint32_t FieldKind(float x, float z, float height, const Vec3f& normal, float grass, float grassMap,
                       float flatShare, float roadGap, GroundColour* colour);
    uint8_t MoundKind(const PlaceCell& cell, float x, float z);
    float BaseHeight(float x, float z, bool latticeCliffs, GroundPoint* point);
    float Cliff(float x, float z, float* mask);
    float Dunes(float x, float z, float offset, float amplitude);
    float MesaLevel(float x, float z, float mapHeight, float* map);
    float Roughness(float x, float z) { return (Plasma(kMat10c, x, z) + Plasma(kMat30, x, z)) * 0.5f; }
    float Potholes(float x, float z);
    const CorridorCell& Corridors(int32_t cx, int32_t cz);
    const PlaceCell& Places(int32_t cx, int32_t cz);
    const SitePoint& Site(int32_t px, int32_t pz);
    std::shared_ptr<const CorridorCell> BuildCorridors(int32_t cx, int32_t cz);
    std::shared_ptr<const PlaceCell> BuildPlaces(int32_t cx, int32_t cz);
    std::shared_ptr<const SitePoint> BuildSite(int32_t px, int32_t pz);
    // Height with roads but without flats and gulches (0x0064A2A0 with flags 5).
    float HeightWithRoads(float x, float z);
    float Hash(float x, float z, float shift) const;
    float NearestRoad(float x, float z, float reach, bool attractingOnly, const RoadSegment** segment,
                      std::shared_ptr<const RoadPath>* path);
    bool GulchNear(float x, float z, float reach);
    template <typename Use> void ForRoadsNear(float x, float z, float reach, const Use& use);
    // Half length of the place a lattice point would get, 0 = none.
    float SiteSize(float x, float z, float* density, float* pick);
    bool SiteCandidate(float x, float z, FlatPlace* site);
    const FlatPlace* AcceptedSite(int32_t px, int32_t pz, bool neighbours);
    bool SiteBlocked(int32_t px, int32_t pz, bool neighbours);
    bool CarveGulches(const CorridorCell& cell, float x, float z, GroundPoint* point, float* height,
                      const GulchSegment** nearest = nullptr);
    float ApplyFlats(const PlaceCell& cell, bool late, float x, float z, float* height);
    bool ApplyBumps(const PlaceCell& cell, float x, float z, float* height);
    float ApplyRoads(const CorridorCell& cell, float x, float z, float edgeCut, float bankAllowance, float* height,
                     bool* onRoad);

    struct CliffSample
    {
        int32_t ix = INT32_MIN, iz = INT32_MIN;
        float height = 0.0f, mask = 0.0f;
    };
    const CliffSample& CliffLattice(int32_t ix, int32_t iz);

    static constexpr int32_t kCliffCacheMask = 31;

    const GroundWorld* m_world;
    GroundMap m_maps[kGroundMapCount];
    std::vector<GroundPlasma> m_plasma;
    std::vector<CliffSample> m_cliffCache;
    std::unordered_map<uint64_t, bool> m_acceptedSites;
    // The cells this thread used last, to stay off the lock.
    template <typename Cell>
    struct Recent
    {
        int32_t cx = INT32_MIN, cz = INT32_MIN;
        std::shared_ptr<const Cell> cell;
    };
    static constexpr int32_t kRecentMask = 3, kRecentSites = 7;
    Recent<CorridorCell> m_corridors[(kRecentMask + 1) * (kRecentMask + 1)];
    Recent<PlaceCell> m_places[(kRecentMask + 1) * (kRecentMask + 1)];
    Recent<SitePoint> m_sites[(kRecentSites + 1) * (kRecentSites + 1)];
};

} // namespace retail_ground
} // namespace fuelgx
