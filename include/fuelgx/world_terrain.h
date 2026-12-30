// fuelgx/world_terrain.h
//
// Loader of the GenWorld data of the .DPC worlds, the terrain queries of the game (height, driving surface, water),
// and the drivable roads around the player. The ground is src/retail_ground*.
//   - GenWorld_Z (0x0077C690, CRC 0x31FA94AE): world binary/bitmap/material link tables, regions, locators
//   - Binary_Z (0x007C1DA0, CRC 0x86B29C80): Format-6 4x4 dictionary-delta compressed continental & layer grids
//     (0x0069B620 / 0x0069BFC0 / 0x0077BB80, 140 km x 140 km world span, 10000 m vertical range)
//   - GwRoad_Z (0x007C41B0, CRC 0xE53AC75F): packed 5-byte big-endian signed 20-bit (0.25 m) road polylines
//   - Spline_Z (0x00777D00, CRC 0x43A9B06F) & SplineGraph_Z (0x00814250, CRC 0x71E0C01C): 3D cubic splines
//   - MaterialAnim_Z (0x00800570, CRC 0xE48C96A6) -> Material_Z link resolution & Node_Z (0x00771D20) world anchors
//
// Compiles cleanly on both 64-bit host and 32-bit PS Vita (-std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "fuelgx/big_block.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/renderer.h"
#include "fuelgx/world_lod.h"
#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#endif

namespace fuelgx
{

class SharedArchiveCatalog;
struct WeatherMapSample;

namespace retail_ground
{
class Ground;
}

// ---------------------------------------------------------------------------------------------------------
// 1. World / terrain class-name CRCs (DpcNameId("<ClassName>"))
// ---------------------------------------------------------------------------------------------------------

#ifndef FUELGX_WORLD_TERRAIN_CLASS_CRCS_DEFINED
#define FUELGX_WORLD_TERRAIN_CLASS_CRCS_DEFINED
constexpr uint32_t kClassCrcGenWorldZ     = 0x31FA94AEu; // "GenWorld_Z"
constexpr uint32_t kClassCrcBinaryZ       = 0x86B29C80u; // "Binary_Z"
constexpr uint32_t kClassCrcGwRoadZ       = 0xE53AC75Fu; // "GwRoad_Z"
constexpr uint32_t kClassCrcSplineZ       = 0x43A9B06Fu; // "Spline_Z"
constexpr uint32_t kClassCrcSplineGraphZ  = 0x71E0C01Cu; // "SplineGraph_Z"
constexpr uint32_t kClassCrcNodeZ         = 0x85D02528u; // "Node_Z"
constexpr uint32_t kClassCrcUserDefineZ   = 0x52F79F96u; // "UserDefine_Z": text scripts
constexpr uint32_t kClassCrcMaterialAnimZ = 0xE48C96A6u; // "MaterialAnim_Z"
#endif

// Continental world-coordinate constants established from GenWorld_Z::Load / height sampler (0x0077BCA2, 0x0069B620).
constexpr float kFuelContinentSpanMeters     = 140000.0f; // [-70000, +70000] m in X and Z (1 / 140000 = 0x009DCD48)
constexpr float kFuelContinentVerticalMeters = 10000.0f;  // [0, 10000] m full quantization scale (0x00A2A4E0)

// VertexGouraud_Z (shaderId = 9, decl = 9, 40-byte stride: pos + tangent + normal + uv0 + uv1 + D3DCOLOR COLOR0).
constexpr uint16_t kTerrainVertexGouraudShaderId = 9u;
constexpr uint32_t kTerrainVertexGouraudStride   = 40u;

// Procedural bitmaps.

constexpr uint32_t kGroundColourScriptId = 0x14E3AAF5u; // link 1 of GenWorld_Z: UserDefine_Z "GenWorld Colors"
constexpr uint32_t kGroundGridSlotCount = 31u; // slots of GenWorld_Z::binaryLinkIds the ground generator reads
constexpr uint32_t kTerrainSurfaceSpCount      = 18u; // SP_TARMAC (0) .. SP_SOFTSNOW (17)
constexpr uint32_t kPlaceholderTerrainBitmapLinkId = 0x5531E9F1u; // 64x64 default engine placeholder bitmap

enum TerrainSurfaceSpId : uint32_t
{
    kTerrainSpTarmac        = 0u,  // SP_TARMAC
    kTerrainSpFlatDirtRoad  = 1u,  // SP_FLATDIRTROAD
    kTerrainSpRoughDirtRoad = 2u,  // SP_ROUGHDIRTROAD
    kTerrainSpFlatEarth     = 3u,  // SP_FLATEARTH
    kTerrainSpRoughEarth    = 4u,  // SP_ROUGHEARTH
    kTerrainSpFlatRock      = 5u,  // SP_FLATROCK
    kTerrainSpRoughRock     = 6u,  // SP_ROUGHROCK
    kTerrainSpSmallStones   = 7u,  // SP_SMALLSTONES
    kTerrainSpBigStones     = 8u,  // SP_BIGSTONES
    kTerrainSpFlatSand      = 9u,  // SP_FLATSAND
    kTerrainSpRoughSand     = 10u, // SP_ROUGHSAND
    kTerrainSpFlatGrass     = 11u, // SP_FLATGRASS
    kTerrainSpRoughGrass    = 12u, // SP_ROUGHGRASS
    kTerrainSpFlatIce       = 13u, // SP_FLATICE
    kTerrainSpRoughIce      = 14u, // SP_ROUGHICE
    kTerrainSpFlatHardSnow  = 15u, // SP_FLATHARDSNOW
    kTerrainSpRoughHardSnow = 16u, // SP_ROUGHHARDSNOW
    kTerrainSpSoftSnow      = 17u, // SP_SOFTSNOW
};

const char* GetTerrainSurfaceSpName(uint32_t spIndex);

// ---------------------------------------------------------------------------------------------------------
// 2. Binary_Z Format-6 grid, GenWorld_Z metadata, GwRoad_Z / Spline_Z road paths, and 3D chunks
// ---------------------------------------------------------------------------------------------------------

struct TerrainBinaryGridInfo
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t payloadBytes = 0;
    uint32_t width = 0;
    uint32_t height = 0;
    float bytesPerSampleHint = 0.0f;
    uint32_t formatTag = 0;
    float maxQuantValue = 0.0f;
    uint32_t count4BitBlocks = 0;
    uint32_t dictWords = 0;
    bool validFormat6 = false;
};

// Retains a Format-6 4x4 dictionary-delta grid in its compact compressed representation (~7.0 MB for 4668x4668
// vs 87 MB uncompressed floats) and supports direct O(1) texel & bilinear world-elevation queries.
struct Format6ElevationGrid
{
    TerrainBinaryGridInfo info;
    uint32_t blockCols = 0;
    uint32_t blockRows = 0;
    uint32_t dict4Offset = 0;
    uint32_t dict8Offset = 0;
    uint32_t dict8BlockCount = 0;
    uint32_t blockTableOffset = 0;
    // Format-6 stream bytes (payload after the 20-byte grid header), shared by copies of the grid.
    std::shared_ptr<const BigBytes> stream;

    bool IsValid() const { return info.validFormat6 && blockCols > 0u && blockRows > 0u && stream != nullptr; }
    uint32_t SampleRawTexel(uint32_t ix, uint32_t iz) const;
    float SampleWorldMeters(float worldX, float worldZ) const;
};

struct TerrainMaterialAnimLink
{
    uint32_t animLinkId = 0;
    uint32_t materialLinkId = 0;
};

struct WorldNodeAnchor
{
    uint32_t linkId = 0;
    Vec3f worldPos = {0.0f, 0.0f, 0.0f};
};

struct SplineSegmentRecord
{
    uint16_t p0 = 0;
    uint16_t p1 = 0;
    uint16_t ctrl0 = 0;
    uint16_t ctrl1 = 0;
    uint32_t flags = 0;
    float declaredLength = 0.0f;
    Vec3f samples[9] = {}; // The curve in eight straight pieces, as stored
};

struct WorldSpline
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    bool isGraph = false;
    float declaredTotalLength = 0.0f;
    std::vector<Vec3f> points;
    std::vector<SplineSegmentRecord> segments;
};

// One region of the island, the original's "hub": a polygon given as a list of edges, each edge two vertex indices.
struct GenWorldRegion
{
    uint32_t header[8] = {};
    std::vector<uint32_t> edges;
};

struct GenWorldInfo
{
    uint32_t linkId = 0;
    DpcObjectHeader header;
    uint32_t subRootNodeLinkId = 0;
    uint32_t configBinaryLinkId = 0;
    uint32_t gwRoadLinkId = 0;
    std::vector<uint8_t> flatPlaceRecords; // 0x83-byte records, consumed by retail_ground::GroundWorld
    uint32_t noiseSeed = 0;
    std::vector<uint32_t> binaryLinkIds;
    std::vector<uint32_t> sharedBitmapLinkIds;
    std::vector<uint32_t> materialLinkIds;
    std::vector<uint32_t> treeNodeLinkIds; // LOD group "TREES": Node_Z of each tree type
    std::vector<uint32_t> bushNodeLinkIds; // LOD group "BUSHES"
    std::vector<Vec3f> locatorPositions;
    std::vector<std::array<float, 16>> clearingBoxes; // row major rotation + position, half extents in [12..14]
    std::vector<Vec2f> regionVertices;
    std::vector<std::array<uint32_t, 2>> regionEdges; // vertex indices
    std::vector<GenWorldRegion> regions;
    bool loaded = false;
};

struct RoadPolyline
{
    uint8_t roadType = 0;
    bool flag80 = false;
    bool closedLoop = false;
    float widthMeters = 9.0f;
    float totalLengthMeters = 0.0f;
    std::vector<Vec3f> points;            // centre line; y is the bare landscape, SampleRoadCenterline gives the road
    std::vector<float> cumulativeLengths; // Monotonic arc-length table matching `points`
    Vec3f bboxMin = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMax = {0.0f, 0.0f, 0.0f};
};

// Lightweight type-erased bridge for `const SharedArchiveCatalog*` so translation units that do not link
// `world_streaming.cpp` compile and link cleanly with zero undefined symbols when `sharedCatalog` is omitted/null.
struct TerrainCatalogBridge
{
    const void* ctx = nullptr;
    uint32_t (*resolveMaterialAnim)(const void* ctx, uint32_t linkIdOrAnimId) = nullptr;
    bool (*findMaterial)(const void* ctx, uint32_t linkIdOrAnimId, DpcMaterial* out) = nullptr;
    bool (*hasBitmap)(const void* ctx, uint32_t linkId) = nullptr;
    bool (*fetchBitmap)(const void* ctx, uint32_t linkId, DpcBitmap* out) = nullptr;
    bool (*fetchStreamedObject)(const void* ctx, uint32_t linkId, uint32_t* outClassCrc,
                                std::vector<uint8_t>* outBody) = nullptr;

    bool IsValid() const { return ctx != nullptr && findMaterial != nullptr && fetchBitmap != nullptr; }
};

template <typename CatalogT>
inline TerrainCatalogBridge MakeTerrainCatalogBridge(const CatalogT* cat)
{
    TerrainCatalogBridge b;
    if (!cat)
        return b;
    b.ctx = static_cast<const void*>(cat);
    b.resolveMaterialAnim = [](const void* c, uint32_t id) -> uint32_t {
        return static_cast<const CatalogT*>(c)->ResolveMaterialAnimLinkId(id);
    };
    b.findMaterial = [](const void* c, uint32_t id, DpcMaterial* out) -> bool {
        return static_cast<const CatalogT*>(c)->FindMaterialByLinkId(id, out);
    };
    b.hasBitmap = [](const void* c, uint32_t id) -> bool {
        return static_cast<const CatalogT*>(c)->HasBitmap(id);
    };
    b.fetchBitmap = [](const void* c, uint32_t id, DpcBitmap* out) -> bool {
        return static_cast<const CatalogT*>(c)->FetchBitmapByLinkId(id, out);
    };
    b.fetchStreamedObject = [](const void* c, uint32_t id, uint32_t* crc, std::vector<uint8_t>* body) -> bool {
        return static_cast<const CatalogT*>(c)->FetchStreamedObjectByLinkId(id, crc, body);
    };
    return b;
}

struct WorldTerrainBuildOptions
{
    bool fallbackToProcedural = false;
    bool hasExplicitFocus = false;
    Vec3f explicitFocus = {0.0f, 0.0f, 0.0f};
    float playZoneHalfExtentMeters = 2048.0f; // roads are laid out in this square around the focus
    uint32_t maxRoadCount = 48u;
};

struct RoadSpatialSegRef
{
    uint16_t roadIndex = 0;
    uint16_t segIndex = 0;
};

struct WorldTerrain
{
    bool hasTerrain = false;
    bool hasGenWorld = false;
    bool isProcedural = false;

    // Container & object parse telemetry
    uint32_t blockCount = 0;
    uint32_t totalObjects = 0;
    uint32_t landscapeMicros = 0; // load time of the landscape and, beside it, of the roads
    uint32_t roadsMicros = 0;
    uint32_t streamedObjects = 0;
    uint32_t binaryGridCount = 0;
    uint32_t rawRoadSegmentCount = 0;
    uint32_t splineCount = 0;
    uint32_t nodeCount = 0;
    uint32_t materialCount = 0;
    uint32_t materialAnimCount = 0;
    uint32_t bitmapCount = 0;
    uint32_t framingErrors = 0;
    uint32_t decompressionErrors = 0;
    uint32_t payloadParseErrors = 0;

    // Parsed world definitions & links
    GenWorldInfo genWorld;
    std::vector<TerrainBinaryGridInfo> binaryGrids;
    Format6ElevationGrid continentalGrid;
    std::string groundColourScript; // "GenWorld Colors", consumed by retail_ground::GroundWorld
    Format6ElevationGrid groundGrids[kGroundGridSlotCount]; // GenWorld_Z binaries by slot; 0 = height
    std::shared_ptr<retail_ground::Ground> ground;           // src/retail_ground.h; null for synthetic worlds
    std::vector<TerrainMaterialAnimLink> materialAnimLinks;
    std::vector<WorldNodeAnchor> nodeAnchors;
    std::vector<WorldSpline> splines;

    uint32_t gwRoadLinkId = 0;
    uint32_t gwRoadGenWorldLinkId = 0;
    Vec2f gwRoadBoundsMin = {0.0f, 0.0f};
    Vec2f gwRoadBoundsMax = {0.0f, 0.0f};

    // Focus of the laid out roads
    Vec3f focusCenter = {0.0f, 0.0f, 0.0f};
    Vec3f worldMin = {0.0f, 0.0f, 0.0f};
    Vec3f worldMax = {0.0f, 0.0f, 0.0f};
    // Height grid of procedural worlds
    float localOriginX = 0.0f;
    float localOriginZ = 0.0f;
    float localStepMeters = 8.0f;
    uint32_t localWidth = 0;  // Number of grid samples along X (localSpanX = (localWidth - 1) * localStepMeters)
    uint32_t localHeight = 0; // Number of grid samples along Z
    std::vector<float> localHeights;

    // Active drivable 3D roads & their 2D spatial hash
    std::vector<RoadPolyline> roads;
    float roadHashOriginX = 0.0f;
    float roadHashOriginZ = 0.0f;
    float roadHashCellMeters = 64.0f;
    uint32_t roadHashCols = 0;
    uint32_t roadHashRows = 0;
    std::vector<uint32_t> roadHashCellOffsets; // Size = roadHashCols * roadHashRows + 1 (CSR layout)
    std::vector<RoadSpatialSegRef> roadHashEntries;

    // Resolves a MaterialAnim_Z linkId to its target Material_Z linkId (or returns `linkId` unchanged).
    uint32_t ResolveMaterialLinkId(uint32_t linkId) const;

    // Grid of a GenWorld_Z::binaryLinkIds slot, null when it is absent.
    const Format6ElevationGrid* GetBiomeGridBySlot(uint32_t genWorldBinarySlot) const;
};

// ---------------------------------------------------------------------------------------------------------
// 3. Direct binary payload parsers, streamed .DPC world loaders, and the procedural fallback
// ---------------------------------------------------------------------------------------------------------

bool ParseBinaryGridPayload(const uint8_t* data, size_t size, TerrainBinaryGridInfo* infoOut,
                            Format6ElevationGrid* gridOut = nullptr);
bool ParseGenWorldPayload(const uint8_t* data, size_t size, GenWorldInfo* out);
bool ParseMaterialAnimPayload(const uint8_t* data, size_t size, uint32_t* outMaterialLinkId);
bool ParseSplinePayload(const uint8_t* data, size_t size, WorldSpline* out, bool allowTrailingGraph = false);
void DecodeGwRoadPackedVertex(const uint8_t packed5[5], int32_t* outIx, int32_t* outIz,
                              float* outWorldX = nullptr, float* outWorldZ = nullptr);

// Streams one BigFile block at a time from disk (FILE* on host, sceIo* on PS Vita) for low peak RAM.
bool LoadWorldTerrainFromFile(const char* path, WorldTerrain* out, const WorldTerrainBuildOptions* opts = nullptr);
bool LoadWorldTerrainFromMemory(const uint8_t* data, size_t size, WorldTerrain* out,
                                const WorldTerrainBuildOptions* opts = nullptr);

// Generates a realistic off-road canyon/mesa desert terrain + a closed drivable road loop, for tests and missing data.
bool BuildProceduralTerrain(const Vec3f& center, float halfExtentMeters, uint32_t seed, WorldTerrain* out);

// Whether the world has a GwRoad_Z network.
bool HasRetainedRoadNetwork(const WorldTerrain& terrain);

// Lays out `roads` around a new focus.
bool RecenterWorldTerrain(WorldTerrain* terrain, const Vec3f& newFocusXZ,
                          const WorldTerrainBuildOptions* opts = nullptr);
// The same in two steps, for a thread: recentre a copy (it holds only what that takes), then take over its layout.
std::shared_ptr<WorldTerrain> CopyForRecenter(const WorldTerrain& terrain);
void AdoptRecentered(WorldTerrain* terrain, WorldTerrain* copy);

// ---------------------------------------------------------------------------------------------------------
// 4. Fast runtime queries for vehicle physics, automated drivers, and spawn placement
// ---------------------------------------------------------------------------------------------------------

// The visible water level over (x, z), when it lies above the ground there. `distant` leaves the rivers out.
bool SampleTerrainWater(const WorldTerrain& t, float x, float z, float* outWaterY, bool distant = false);

// Height of the drawn ground, its upward unit normal, and whether a road or track runs over the point.
bool SampleTerrainHeight(const WorldTerrain& t, float x, float z, float* outY,
                         Vec3f* outNormal = nullptr, bool* outOnRoad = nullptr);

// Height for markers and routes at any distance: that of the drawn ground where it is loaded, elsewhere the landscape
// without roads and places. SampleTerrainHeight would generate the neighbourhood of every far point.
bool SampleMarkerHeight(const WorldTerrain& t, float x, float z, float* outY);

// The water for markers and routes: with the rivers where the ground is loaded, elsewhere the lakes alone. SampleTerrainWater
// would make the roads and rivers of the neighbourhood there and then. `outLoaded` may be null.
bool SampleMarkerWater(const WorldTerrain& t, float x, float z, float* outWaterY, bool* outLoaded = nullptr);
// Upward unit normal from the marker heights one metre to each side (0x0064E130). Straight up without a terrain.
Vec3f SampleMarkerNormal(const WorldTerrain& t, float x, float z);
// Right, up and forward of a thing without a heading of its own set on ground with this normal: the shortest turn that takes
// "up" there (0x006443A0).
inline void AxesOnGround(const Vec3f& n, float axis[3][3])
{
    const float k = 1.0f / (1.0f + n.y);
    axis[0][0] = 1.0f - n.x * n.x * k, axis[0][1] = -n.x, axis[0][2] = -n.x * n.z * k;
    axis[1][0] = n.x, axis[1][1] = n.y, axis[1][2] = n.z;
    axis[2][0] = axis[0][2], axis[2][1] = -n.z, axis[2][2] = 1.0f - n.z * n.z * k;
}
// The bare height map without relief, cliffs, roads and places, which the original bases the fog on.
bool SampleMapHeight(const WorldTerrain& t, float x, float z, float* outY);
// The weather maps of the world (race_weather.h). False and nothing written where the world has none.
bool SampleWeatherMaps(const WorldTerrain& t, float x, float z, WeatherMapSample* out, bool raw = false);
// The humidity map (0x004DDE20), 0..1; 1 without the world of the original.
float SampleHumidity(const WorldTerrain& t, float x, float z);

// Shares of the SP_* driving surfaces (their sum is 1) and the depth of the water standing there. The shares are
// refreshed once the query has moved 5 m, as in the game.
void SampleTerrainSurfaceBlend17(const WorldTerrain& terrain, float worldX, float worldZ,
                                 float outSurfaceWeights[18],
                                 float* outWaterDepthMeters = nullptr,
                                 float* outTerrainY = nullptr,
                                 bool* outOnRoad = nullptr);

// What a wheel at `position` drives on: SP_* weights summing to 1 and the depth of the water there. Without the ground
// of the original it is tarmac on roads and flat earth elsewhere. `outColour` receives the colour of the ground.
void SampleDriveSurface(const WorldTerrain& terrain, const Vec3f& position, float outSurfaceWeights[18],
                        float* outWaterDepthMeters, Vec3f* outColour = nullptr);
// Unevenness of loose ground felt through the wheels, 0..1.
float SampleDriveNoise(const WorldTerrain& terrain, float worldX, float worldZ);
// For RetailSurfaceSource::groundId: another number for every loaded world, 0 for synthetic ones.
uint32_t TerrainGroundId(const WorldTerrain& terrain);

// The nearest point of a road's centre line within `reach` metres and the direction of the road there.
bool NearestRoadPoint(const WorldTerrain& t, float x, float z, float reach, Vec2f* point, Vec2f* direction);

// Continuous arc-length parameterized query along `roadIndex` (clamped for open roads, wrapped for closed loops).
// The height is that of SampleMarkerHeight.
bool SampleRoadCenterline(const WorldTerrain& t, uint32_t roadIndex, float distanceAlongMeters,
                          Vec3f* outPos, Vec3f* outTangent = nullptr);

// Clean vehicle spawn position & heading (`atan2f(forward.x, forward.z)`) on a drivable road, or flattest scenic
// terrain start near `focusCenter` when no roads exist.
bool GetRoadSpawnPose(const WorldTerrain& t, uint32_t roadIndex, float distanceAlongMeters,
                      Vec3f* outPos, float* outYawRad, Vec3f* outForward = nullptr);

// Searches `terrain.roads` for the closest road centerline point within `maxSearchRadiusMeters` of `(targetPos.x, targetPos.z)`
// and returns its 3D pose (`SampleTerrainHeight` and tangent heading `atan2f(fwd.x, fwd.z)`).
bool FindNearestDrivableRoadPose(const WorldTerrain& terrain, const Vec3f& targetPos, float maxSearchRadiusMeters,
                                 Vec3f* outPos, float* outYawRad, uint32_t* outRoadIndex = nullptr,
                                 float* outDistanceAlong = nullptr);

// Snaps `targetPos` to the nearest drivable road within `maxRoadSearchRadiusMeters`, or falls back cleanly to a
// flat/safe local terrain surface pose near `(targetPos.x, targetPos.z)`.
bool SnapPoseToTerrainOrRoad(const WorldTerrain& terrain, const Vec3f& targetPos, float maxRoadSearchRadiusMeters,
                             Vec3f* outPos, float* outYawRad, bool* outSnappedToRoad = nullptr);

// ---------------------------------------------------------------------------------------------------------
// 5. PS Vita: textures drawn by code, and the layout of the roads beside the game
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__


struct TerrainRecenterJob;

// Lays out the roads anew once `focusPos` is `recenterThresholdMeters` away from the last focus. With `background` a
// thread does it, kept in `worker`, and a later call puts the result in place.
bool UpdateContinentalTerrain(WorldTerrain* terrain, std::shared_ptr<TerrainRecenterJob>* worker, const Vec3f& focusPos,
                              float recenterThresholdMeters, const WorldTerrainBuildOptions* opts, bool background,
                              bool* outRecentered = nullptr);

#endif // __vita__

} // namespace fuelgx
