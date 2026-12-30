// fuelgx/world_streaming.h
//
// Portable C++17 Stage E4b streaming subsystem for retail FUEL (.DPC) archives:
//   - +0x720 StreamBigFileLoader_Z / StreamIndex_Z (0x007DA7A0 / 0x006DCBF0 / 0x007D8CA0) O(1) direct-seek loader
//   - Cross-archive SharedArchiveCatalog (DATAS/SHARED.DPC, WORLD/GLOBAL.DPC, WORLD/USA1.DPC, DATAS/VEH.DPC)
//     indexing resident headers/materials/MaterialObj_Z + +0x720 StreamIndex_Z in < 1 MiB RAM per archive
//   - World_Z SeadHandle_Z (0x00643740 / 0x006431D0) hashed tile grid + WorldRef_Z (0xAD3B9375, 0x00740910) parser
//   - Usa1SectorStreamer: continental DisplaySEAD + WorldRef_Z streaming with strict LRU memory caps
//   - Under __vita__: GXM external texture patching and zero-leak streamed sector upload / draw / eviction
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host and 32-bit PS Vita.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#include "fuelgx/occlusion.h"
#include "fuelgx/read_blocks.h"
#include "fuelgx/read_window.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/world_particles.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_terrain.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Low-memory random-access file wrapper (FILE* + fseeko on host, sceIo* on PS Vita)
// ---------------------------------------------------------------------------------------------------------

class StreamArchiveFile
{
public:
    StreamArchiveFile() = default;
    ~StreamArchiveFile();

    StreamArchiveFile(const StreamArchiveFile&) = delete;
    StreamArchiveFile& operator=(const StreamArchiveFile&) = delete;
    StreamArchiveFile(StreamArchiveFile&& other) noexcept;
    StreamArchiveFile& operator=(StreamArchiveFile&& other) noexcept;

    bool Open(const char* path);
    void Close();
    bool IsOpen() const;
    uint64_t Size() const { return size_; }
    const std::string& Path() const { return path_; }

    bool ReadAt(uint64_t offset, void* dst, size_t bytes) const;
    // For a walk over many small records: ReadAt takes them from windows of `bytes` read in one piece; 0 ends it.
    // Only while one thread reads the file.
    void ReadAhead(size_t bytes);
    // For many small records scattered over one part of the file: ReadAt takes them from at most so many blocks of 32 KiB, each
    // read once and kept until 0 is asked for. Only while one thread reads the file.
    void KeepBlocks(size_t blocks) { blocks_.Reset(blocks); }
    uint32_t DeviceReads() const { return deviceReads_; } // since Open()

private:
    bool ReadDevice(uint64_t offset, void* dst, size_t bytes) const;
    mutable ReadWindow window_;
    mutable ReadBlocks blocks_;
    mutable uint32_t deviceReads_ = 0;
#ifdef __vita__
    int fd_ = -1;
#else
    void* fp_ = nullptr; // FILE*
#endif
    uint64_t size_ = 0;
    std::string path_;
};

// ---------------------------------------------------------------------------------------------------------
// 2. +0x720 StreamIndex_Z (0x006DCBF0 / 0x007D8CA0) Direct-Seek Table
// ---------------------------------------------------------------------------------------------------------

struct StreamClusterDesc
{
    uint32_t startSector = 0;
    uint32_t endSector = 0;
    uint32_t firstClusterObjListIdx = 0;
    uint8_t runtimeState = 0;
    uint8_t archiveStreamId = 0;
    uint16_t objCountInCluster = 0;
    uint32_t padFF[3] = {};
};

struct StreamBlockHeaderInfo
{
    uint32_t objectCount = 0;
    uint32_t paddedBytes = 0;
    uint32_t dataBytes = 0;
    uint64_t fileOffset = 0;
};

struct StreamArchiveHeaderInfo
{
    char versionString[256] = {};
    bool isLegacy07 = false;
    uint32_t headerFlags = 0;
    uint32_t blockCount = 0;
    uint32_t streamIndexSectors = 0;     // +0x720
    uint32_t streamIndexStartSector = 0; // +0x724
    uint32_t maxClusterSectors = 0;      // +0x728
    uint32_t maxReadWindowSectors = 0;   // +0x72C
    uint32_t maxSingleObjectSectors = 0; // +0x730
    uint32_t declaredTotalFileBytes = 0; // +0x73C
    uint64_t actualFileBytes = 0;
    std::vector<StreamBlockHeaderInfo> blocks;
};

struct StreamIndexTable
{
    StreamArchiveHeaderInfo header;
    uint32_t streamBlockBytes = 0;
    uint32_t sectorBytes = 2048u;
    uint32_t streamMetric = 0;

    std::vector<uint32_t> clusterObjIndices;
    std::vector<uint32_t> streamedLinkIds;
    std::vector<uint32_t> objClusterRefCounts;
    std::vector<uint32_t> objSectorCounts;
    std::vector<uint32_t> objPrimaryCluster1Based;
    std::vector<StreamClusterDesc> clusters;

    std::unordered_map<uint32_t, uint32_t> linkToIndex;
    std::vector<uint32_t> resolvedObjectSectors;

    bool valid() const { return !streamedLinkIds.empty() && !clusters.empty(); }
    uint32_t objectCount() const { return static_cast<uint32_t>(streamedLinkIds.size()); }

    bool FindObjectIndex(uint32_t linkId, uint32_t* outIndex) const;
    bool ComputeObjectSectorByIndex(uint32_t objIndex, uint32_t* outSector) const;
    bool FindObjectSector(uint32_t linkId, uint32_t* outSector, uint32_t* outSectorCount = nullptr) const;
    size_t EstimatedMemoryBytes() const;
};

// Reads and validates the 2048-byte BigFile header sector without loading archive payload blocks.
bool ReadStreamArchiveHeader(const StreamArchiveFile& file, StreamArchiveHeaderInfo* out);
bool ParseStreamIndexBuffer(const uint8_t* data, size_t size, StreamIndexTable* out);
bool LoadStreamIndexFromFile(const char* path, StreamIndexTable* out);
bool LoadStreamIndexFromOpenFile(const StreamArchiveFile& file, StreamIndexTable* out);

// Direct O(1) seek to a single streamed object by linkId, verifying the 24-byte DPC record header and RS-decoding body.
bool ReadStreamedObjectRecord(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId,
                              uint32_t* outClassCrc, std::vector<uint8_t>* outHeader,
                              std::vector<uint8_t>* outBody);
bool ReadStreamedObjectBody(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId,
                            uint32_t* outClassCrc, std::vector<uint8_t>* outBody);
bool ReadStreamedObjectBody(const char* path, const StreamIndexTable& index, uint32_t linkId,
                            uint32_t* outClassCrc, std::vector<uint8_t>* outBody);

// `bytes` of the pixels of a streamed texture from `skip` on, straight from the card; `pixelBytes`: all it has.
// False: it is packed in the bank, or small: read it whole.
bool ReadUnpackedBitmapPart(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId, int32_t pixelBytes,
                            size_t skip, size_t bytes, std::vector<uint8_t>* out);

// ---------------------------------------------------------------------------------------------------------
// 3. Cross-Archive SharedArchiveCatalog (SHARED.DPC / GLOBAL.DPC / USA1.DPC / VEH.DPC)
// ---------------------------------------------------------------------------------------------------------

class SharedArchiveCatalog
{
public:
    SharedArchiveCatalog() = default;
    ~SharedArchiveCatalog() = default;

    SharedArchiveCatalog(const SharedArchiveCatalog&) = delete;
    SharedArchiveCatalog& operator=(const SharedArchiveCatalog&) = delete;

    void Clear();

    // Indexes resident headers/materials/MaterialAnim_Z/MaterialObj_Z + +0x720 StreamIndex_Z without loading pixels.
    bool AddArchive(const char* dpcPath, uint32_t* outProviderIndex = nullptr);

    // See StreamArchiveFile::KeepBlocks: for each of the archives, while many small objects are read.
    void KeepBlocks(size_t blocks);

    uint32_t providerCount() const { return static_cast<uint32_t>(providers_.size()); }
    uint32_t bitmapCount() const { return static_cast<uint32_t>(bitmapIndex_.size()); }
    uint32_t materialCount() const { return static_cast<uint32_t>(materialIndex_.size()); }
    uint32_t materialAnimCount() const { return static_cast<uint32_t>(materialAnimIndex_.size()); }
    uint32_t materialObjCount() const { return static_cast<uint32_t>(materialObjs_.size()); }
    uint32_t materialObjGroupCount() const { return static_cast<uint32_t>(materialObjGroupIndex_.size()); }
    size_t estimatedMemoryBytes() const;

    const StreamIndexTable* providerStreamIndex(uint32_t providerIdx) const;

    bool HasBitmap(uint32_t linkId) const;
    uint32_t FindFirstCubemapLinkId() const;
    // `maxDim` other than 0: the mips above it are not needed, and may be left out where that saves reading.
    bool FetchBitmapByLinkId(uint32_t linkId, DpcBitmap* out, int32_t maxDim = 0) const;

    // Material_Z behind a material name of the scripts (CRC of the name); 0 when there is none.
    uint32_t FindMaterialLinkByName(uint32_t nameCrc) const;
    uint32_t ResolveMaterialAnimLinkId(uint32_t linkIdOrAnimId) const;
    bool FindMaterialByLinkId(uint32_t linkIdOrAnimId, DpcMaterial* out) const;
    bool FindMaterialObjGroup(uint32_t groupNameCrc, std::vector<uint32_t>* outMaterialLinkIds) const;
    bool FindMaterialObjGroupByName(const char* groupName, std::vector<uint32_t>* outMaterialLinkIds) const;

    // Body of a streamed object, or of a resident Node_Z, Lod_Z, UserDefine_Z or Mesh_Z.
    bool FetchStreamedObjectByLinkId(uint32_t linkId, uint32_t* outClassCrc, std::vector<uint8_t>* outBody) const;

    // Scans targetScene->materials[*].textureLinkIds[0..7] for absent or header-only bitmaps and fetches them
    // on demand from registered providers within maxBitmapsToFetch and maxFetchBytes caps.
    uint32_t BackfillMissingSceneBitmaps(DpcScene* targetScene,
                                         uint32_t maxBitmapsToFetch = 0xFFFFFFFFu,
                                         uint32_t maxFetchBytes = 16u * 1024u * 1024u,
                                         uint32_t* outResolvedCount = nullptr,
                                         uint32_t* outBytesFetched = nullptr) const;

private:
    struct ResidentObject
    {
        uint32_t linkId = 0;
        uint32_t classCrc = 0;
        uint64_t bodyOffset = 0;
        uint32_t unpackedSize = 0;
        uint32_t compressedSize = 0;
    };

    struct ProviderArchive
    {
        std::string path;
        StreamArchiveFile file;
        StreamArchiveHeaderInfo header;
        StreamIndexTable streamIndex;
        bool hasStreamIndex = false;
        std::vector<ResidentObject> residentObjects; // sorted by link id
    };

    struct IndexedBitmap
    {
        uint32_t providerIdx = 0;
        uint32_t linkId = 0;
        uint32_t nameCrc = 0;
        uint16_t kind = 0;
        int32_t width = 0;
        int32_t height = 0;
        int32_t declaredDataSize = 0;
        uint8_t filterFlags = 4;
        float lodBias = 0.0f;
        uint8_t mipsMinusOne = 0;
        uint8_t formatCode = 0;
        uint8_t rawHeader28[0x1Cu] = {};
        bool isLegacy07 = false;
        bool hasInlineBody = false;
        uint64_t inlineBodyOffset = 0;
        uint32_t inlineUnpackedSize = 0;
        uint32_t inlineCompressedSize = 0;
    };

    struct IndexedMaterial
    {
        uint32_t linkId = 0;
        uint32_t nameCrc = 0;
        uint8_t rawParams[0x88u] = {};
        Vec3f diffuse = {1.0f, 1.0f, 1.0f};
        float opacity = 1.0f;
        Vec3f emissive = {0.0f, 0.0f, 0.0f};
        uint32_t flags = 0;
        uint32_t textureLinkIds[9] = {};
    };

    struct IndexedMaterialObjGroup
    {
        uint32_t materialObjIdx = 0;
        uint32_t entryIdx = 0;
    };

    std::vector<ProviderArchive*> providers_; // Heap-owned so StreamArchiveFile handles remain stable
    std::vector<IndexedBitmap> bitmaps_;
    std::unordered_map<uint32_t, uint32_t> bitmapIndex_;
    std::vector<IndexedMaterial> materials_;
    std::unordered_map<uint32_t, uint32_t> materialIndex_;
    std::unordered_map<uint32_t, uint32_t> materialAnimIndex_; // animLinkId -> matLinkId
    std::unordered_map<uint32_t, uint32_t> materialNameIndex_; // CRC of the name -> matLinkId
    std::vector<DpcMaterialObj> materialObjs_;
    std::unordered_map<uint32_t, IndexedMaterialObjGroup> materialObjGroupIndex_;
};

// ---------------------------------------------------------------------------------------------------------
// 4. World_Z SeadHandle_Z (0x00643740 / 0x006431D0) & WorldRef_Z (0xAD3B9375, 0x00740910)
// ---------------------------------------------------------------------------------------------------------

struct SeadDiskHeader
{
    float minX = 0.0f;
    float minZ = 0.0f;
    float firstTileMaxX = 0.0f;
    float firstTileMaxZ = 0.0f;
    float invSpanX = 0.0f;
    float invSpanZ = 0.0f;
    uint32_t gridW = 0;
    uint32_t gridH = 0;
    float subStepX = 0.0f;
    float subStepZ = 0.0f;
    float invSubStepX = 0.0f;
    float invSubStepZ = 0.0f;
    uint32_t maskX = 0;
    uint32_t maskZ = 0;
    int32_t firstFreeEntry = -1;
    uint32_t freeEntryCount = 0;
};

struct SeadEntryDisk
{
    int32_t nextEntryInCell = -1;  // +0x00: linked-list next entry in cell (-1 = tail)
    int32_t prevEntryInCell = -1;  // +0x04: linked-list prev entry in cell
    int32_t nextEntryOfNode = -1;  // +0x08: linked-list next entry for same node (or free list)
    int32_t cellIndex = -1;        // +0x0C: cell index in [0..gridCellCount-1], -1 when free
    uint32_t packedTileCoords = 0; // +0x10: (uint32_t(tileZ) << 16) | uint32_t(tileX)
    uint32_t nodeLinkId = 0;       // +0x14: Node_Z linkId
};

struct SeadGrid
{
    SeadDiskHeader header;
    std::vector<int32_t> cellHeads;
    std::vector<SeadEntryDisk> entries;
    uint32_t activeEntryCount = 0;

    bool valid() const { return header.gridW > 0u && header.gridH > 0u && !cellHeads.empty(); }
    bool usesHashedTiles() const
    {
        return header.invSubStepX > 0.0f && header.invSubStepZ > 0.0f &&
               header.firstTileMaxX > header.minX && header.firstTileMaxZ > header.minZ &&
               header.maskX == header.gridW - 1u && header.maskZ == header.gridH - 1u;
    }

    void WorldToCell(float x, float z, int32_t* outTileX, int32_t* outTileZ,
                     uint32_t* outCellX, uint32_t* outCellZ) const;

    // Queries unique active Node_Z linkIds in the `(2*radiusCells+1) x (2*radiusCells+1)` neighborhood around (x, z).
    uint32_t QueryNeighborhood(float x, float z, int32_t radiusCells,
                               std::vector<uint32_t>* outNodeLinkIds,
                               std::vector<uint32_t>* outActiveCellIndices = nullptr) const;
};

bool ParseSeadGridBuffer(const uint8_t* data, size_t size, size_t* inOutPos, SeadGrid* out);
bool ParseWorldSeadGrids(const uint8_t* worldBody, size_t size,
                         SeadGrid* outDisplaySead, SeadGrid* outCollideSead);

struct WorldRefDesc
{
    uint32_t linkId = 0;
    uint32_t nameCrc = 0;
    uint32_t obbCount = 0;
    float aabbMinX = 0.0f;
    float aabbMinZ = 0.0f;
    float aabbMaxX = 0.0f;
    float aabbMaxZ = 0.0f;
    float centerX = 0.0f;
    float centerZ = 0.0f;
    std::string commandText;
    std::string archiveRelPath;  // Normalized "WORLD/USA1_...DPC" parsed from OpenBF
    std::string archiveBasename; // Basename "USA1_...DPC"
    uint32_t tailWord = 0;
    uint32_t objectFlags = 0;   // object header: kWorldRefRegion
    int32_t streamedInRace = 0; // RaceThatStreams of its node; 0 = no race

    bool hasValidAabb() const { return aabbMaxX > aabbMinX && aabbMaxZ > aabbMinZ; }
    bool overlapsPoint(float x, float z, float margin) const
    {
        return hasValidAabb() &&
               x >= (aabbMinX - margin) && x <= (aabbMaxX + margin) &&
               z >= (aabbMinZ - margin) && z <= (aabbMaxZ + margin);
    }
};

bool ParseWorldRefPayload(const uint8_t* data, size_t size, uint32_t linkId, uint32_t nameCrc, WorldRefDesc* out);

// Object flag of the archives that are streamed by distance: the USA1_REGION_* ones (camps and dressings).
constexpr uint32_t kWorldRefRegion = 0x00800000u;
constexpr uint32_t kMaxRegionArchives = 2u;
constexpr float kRegionLoadDistance = 5000.0f;

// Retail streaming of the WorldRef_Z archives (0x0057CE60, race part 0x00513630). Of the region archives the two whose
// centre is nearest stay; one of them is loaded when it is at most 5 km away. A race archive is there exactly while its
// race runs, wherever the player is.
struct WorldRefSelection
{
    std::vector<uint32_t> keep; // indices that stay when they are loaded
    std::vector<uint32_t> load; // those of `keep` that have to be loaded, nearest first
};
// `jumped`: arrived from elsewhere. Then only region archives near enough to be loaded stay, as after a fresh start: the original
// keeps the camp left behind (16 MiB), which with a race archive beside it is more than the Vita has.
WorldRefSelection SelectWorldRefs(const std::vector<WorldRefDesc>& refs, float x, float z, int32_t activeRace, bool jumped = false);

// An effect that falling scenery has set off, at a bone of it; `id` from kSceneryEffectNode, no node of the map.
struct SceneryEffect
{
    uint32_t id = 0u;
    const ParticlesDef* def = nullptr;
    Mat4 world = {};
};
constexpr uint32_t kSceneryEffectNode = 0xFFFFFE00u, kSceneryEffectEnd = 0xFFFFFF00u;

// `cloneclass <object> <class>` lines of clone.tsc; objects by name (DpcNameId), Fixed ones left out.
using PropKinds = std::unordered_map<uint32_t, PropKind>;
void ParseCloneClasses(const char* text, size_t size, PropKinds* out);

// ---------------------------------------------------------------------------------------------------------
// 5. Usa1SectorStreamer (Continental USA1.DPC DisplaySEAD + WorldRef_Z Streamer)
// ---------------------------------------------------------------------------------------------------------

// Where the last UpdateAtPosition and UploadActiveSectorsToGxm spent their time, microseconds.
struct Usa1StepTimes
{
    uint32_t nodes = 0;    // the lists of what is near
    uint32_t meshes = 0;   // reading those of the map
    uint32_t textures = 0;
    uint32_t placed = 0;   // the generated props
    uint32_t archives = 0; // camps and race dressings
    uint32_t upload = 0;
};

struct Usa1StreamBudget
{
    uint32_t maxResidentMeshBytes = 10u * 1024u * 1024u;     // 10 MiB default
    uint32_t maxResidentBitmapBytes = 14u * 1024u * 1024u;   // 14 MiB default
    uint32_t maxSubArchiveBitmapBytes = 10u * 1024u * 1024u; // 10 MiB post-trim per sub-archive
    int32_t seadCellRadius = 2;                              // cells of 512 m: kObjectViewDistance in every direction
    uint32_t maxMeshesPerUpdate = 128u;
    uint32_t maxBitmapsPerUpdate = 128u;
    uint32_t maxArchivesPerUpdate = 3u; // 1: each is uploaded, and its pixels are gone, before the next one is read
    int32_t activeCareerRaceNumber = -1;                     // active CR<N> number when > 0
    int32_t raceGate = -1;                                   // next gate of the running race, within the lap
};

struct Usa1StreamTelemetry
{
    uint64_t updateSerial = 0;
    int32_t currentTileX = 0;
    int32_t currentTileZ = 0;
    uint32_t activeSeadCells = 0;
    uint32_t activeSeadNodes = 0;
    uint32_t activeWorldRefs = 0;
    uint32_t loadedSubArchives = 0;
    uint32_t streamedMeshesLoaded = 0;
    uint32_t streamedBitmapsLoaded = 0;
    uint32_t totalStreamedMeshLoads = 0;
    uint32_t totalStreamedBitmapLoads = 0;
    uint32_t totalSubArchiveLoads = 0;
    uint32_t subArchivesReadBeside = 0; // of them by the archive reader
    uint32_t evictedCount = 0;
    uint32_t evictedMeshes = 0;
    uint32_t evictedBitmaps = 0;
    uint32_t evictedSubArchives = 0;
    uint32_t residentMeshBytes = 0;
    uint32_t residentBitmapBytes = 0;
    uint32_t residentSubArchiveBytes = 0;
    uint32_t residentStreamBytes = 0; // residentMeshBytes + residentBitmapBytes
    uint32_t backfilledSubArchiveTextures = 0;
};

struct PlacedObjectStats
{
    uint32_t objects = 0, parts = 0;
    uint32_t meshes = 0, meshBytes = 0; // needed for the present view
    uint32_t missingMeshes = 0, missingBitmaps = 0;
    uint32_t drawnParts = 0, draws = 0, triangles = 0, vertices = 0; // of the last frame, main view
    uint32_t flyingDraws = 0; // of MovedObjects::Piece::flies, as well
    uint32_t cards = 0, cardDraws = 0; // of RotShape_Z
};

struct StreamedSubArchive
{
    uint32_t worldRefLinkId = 0;
    uint32_t worldRefIndex = 0;
    std::string archivePath;
    std::string companionArchivePath;
    DpcScene geomScene;
    WorldScene worldScene;
    uint32_t estimatedBytes = 0;
    uint32_t backfilledTextures = 0;
    uint32_t mergedCompanionNodes = 0;
    uint64_t lastUsedTick = 0;
    bool active = false;
    std::vector<uint32_t> largeTextures; // LargeObjectTextures that kept 512 when the archive was read
    uint32_t largeTextureBytes = 0;      // what they take more than with 256, since the upload
    std::vector<uint32_t> particleNodes; // indices of the nodes with a Particles_Z object
#ifdef __vita__
    GxmUploadedScene gpuScene;
    GxmWorldRenderPack renderPack;
    bool gpuUploaded = false; // all of it, from then on it is drawn
    enum class Upload : uint8_t { Waits, Scene, Lists, Copies, Done };
    Upload upload = Upload::Waits; // the step that comes next (UploadSubArchive)
    uint32_t handleBase = 0;
    std::unique_ptr<WorldPackWork> packWork; // while Lists is at work
    DrawGroupMeasures measures;              // from the reading to the end of the upload
    uint32_t uploadPictures = 0, uploadMicros[4] = {}; // the longest call that began with each step, for the log
#endif
};

// The diffuse maps of the objects with a radius of at least `metres` (dam, stadium, tanker), those of the largest object first. They
// keep kLargeTextureDim instead of 256: one of their texels would otherwise cover a metre of wall and more.
std::vector<uint32_t> LargeObjectTextures(const WorldScene& worldScene, const DpcScene& scene, float metres);
constexpr int32_t kLargeTextureDim = 512;
constexpr uint32_t kLargeTextureBytes = 1024u * 1024u; // most that all loaded archives together may take more for it

struct Usa1HubCampSpawn
{
    std::string hubName;
    uint32_t hubNameCrc = 0;
    Vec3f startPos = {0.0f, 0.0f, 0.0f};
    float startYawRad = 0.0f;
    Vec3f cameraPos = {0.0f, 0.0f, 0.0f};
    Vec3f cameraTarget = {0.0f, 0.0f, 0.0f};
    bool hasCamera = false;
    std::vector<Vec3f> ring; // HUB_BOUNDARIES: driving into it opens the camp
};

// Extracts all 19 retail Hub camp spawns (`UserDefine_Z` hub root -> `START1`, `END1`, `CAMERA_HUB`, `TARGET_HUB`).
// The rings need `splines`, those of the same walk.
uint32_t ExtractUsa1HubCampSpawnsFromWorldScene(const WorldScene& ws,
                                                std::vector<Usa1HubCampSpawn>* outSpawns,
                                                const std::vector<WorldSpline>* splines = nullptr);
uint32_t ExtractUsa1HubCampSpawnsFromFile(const char* usa1DpcPath,
                                          std::vector<Usa1HubCampSpawn>* outSpawns);

// Particles_Z of USA1.DPC, DpcNameId("FX_CAR_Damage01") and ("FX_CAR_Damage03"): white smoke, black smoke
constexpr uint32_t kDamageSmokeLinkIds[2] = {0x4D8C6059u, 0xB10A530Au};
constexpr uint32_t kMaxVehicleSmokes = 4u;
constexpr uint32_t kFlightDustLinkId = 0x0D09DA6Cu; // the Particles_Z of the name kFlightDustEffect
constexpr uint32_t kFlightDustNode = kVehicleSmokeNode + kMaxVehicleSmokes * 2u; // the dust under the transport helicopter

class Usa1SectorStreamer
{
public:
    Usa1SectorStreamer();
    ~Usa1SectorStreamer();

    Usa1SectorStreamer(const Usa1SectorStreamer&) = delete;
    Usa1SectorStreamer& operator=(const Usa1SectorStreamer&) = delete;

    bool Open(const char* usa1DpcPath, const char* worldDirPath,
              const SharedArchiveCatalog* sharedCat = nullptr,
              const Usa1StreamBudget* budget = nullptr);
    void Close();

    bool IsOpen() const { return isOpen_; }

    // Updates the active DisplaySEAD cells and far-visible nodes, WorldRef_Z sub-archives (SelectWorldRefs), on-demand
    // streamed meshes/bitmaps, and enforces LRU eviction + memory caps.
    bool UpdateAtPosition(float vehX, float vehZ);
    // The lists for an UpdateAtPosition of the same tick and place, which then finds them ready. Touches nothing that the
    // submit thread uses, so it may run before FinishSubmit. False: that update has to do it (a jump, an archive that goes).
    bool PrepareUpdate(float vehX, float vehZ);
    // Next gate within the lap, from the countdown to the finish; -1 otherwise. Shows its popping checkpoint.
    void SetRaceGate(int32_t gate) { budget_.raceGate = gate; }
    // Places the F14 (world_flyby.h); null: it is not there.
    void SetFlyby(const Mat4* world);
    uint32_t flybyNodeLinkId() const { return flybyNode_ >= 0 ? nodes_[static_cast<size_t>(flybyNode_)].linkId : 0u; }
    // Whether an update there reads everything at once instead of a few things per frame.
    bool IsJump(float x, float z) const;
    // Every frame: takes over what the reader has finished and gives it the next few things of the last update.
    void PumpReader();
    void SetActiveCareerRaceNumber(int32_t crNumber)
    {
        loadAll_ = loadAll_ || crNumber != budget_.activeCareerRaceNumber;
        budget_.activeCareerRaceNumber = crNumber;
    }
    // Where the loaded objects of the active career race close a road to the computer drivers (WorldNode::blocksRoad)
    void CollectRoadBlocks(std::vector<Vec2f>* out) const;

    const Usa1StreamTelemetry& telemetry() const { return telemetry_; }
    const Usa1StreamBudget& budget() const { return budget_; }
    const StreamIndexTable& streamIndex() const { return streamIndex_; }
    const SeadGrid& displaySead() const { return displaySead_; }
    const SeadGrid& collideSead() const { return collideSead_; }
    const std::vector<WorldRefDesc>& worldRefs() const { return worldRefs_; }
    const std::vector<WorldNode>& nodes() const { return nodes_; }

    const WorldNode* FindNode(uint32_t linkId) const;
    const DpcMesh* FindLoadedMesh(uint32_t linkId) const;
    const DpcLod* FindLod(uint32_t linkId) const;
    // A node of USA1.DPC, of a loaded sub-archive or of a placed object near the last update, with its Lod_Z. False when it is not loaded.
    bool FindObject(uint32_t nodeLinkId, const WorldNode** node, const DpcLod** lod) const;
    // Why an object of USA1.DPC is not drawn, for the log (solid_check.h)
    void DescribeMissing(uint32_t objectLinkId, char* text, size_t size) const;
    // Objects that vehicles moved or broke; must stay valid. Null = all as the map has them.
    void SetMovedObjects(const MovedObjects* moved) { moved_ = moved; }
    // Further objects that the map does not place, such as the signs of a race; must stay valid.
    void SetAddedObjects(const std::vector<MovedObjects::Piece>* added) { added_ = added; }
    // Objects that have started to fall, and their dust and smoke (falling_scenery.h); must stay valid.
    void SetFallenScenery(const FallenNodes* fallen, const std::vector<SceneryEffect>* effects)
    {
        fallen_ = fallen;
        sceneryEffects_ = effects;
    }
    const WorldSkinRig* FindSkinRig(uint32_t lodLinkId) const
    {
        const auto it = skinRigs_.find(lodLinkId);
        return it != skinRigs_.end() ? &it->second : nullptr;
    }
    const ParticlesDef* FindEffect(uint32_t nameCrc) const; // of USA1.DPC, by name
    // Effects that may begin at any moment: their textures are kept loaded.
    void ExpectEffects(std::vector<const ParticlesDef*> effects) { expectedEffects_.swap(effects); }
    uint32_t FindLodByName(const char* name) const; // Lod_Z link of USA1.DPC, 0 if there is none
    const DpcBitmap* FindLoadedBitmap(uint32_t linkId) const;
    const DpcMaterial* FindMaterial(uint32_t linkIdOrAnimId) const;
    const StreamedSubArchive* FindLoadedSubArchive(uint32_t worldRefLinkId) const;
    const std::vector<uint32_t>& activeSeadNodeIds() const { return activeNodeIds_; }
    const std::vector<uint32_t>& activeWorldRefIndices() const { return activeWorldRefIndices_; }
    // Changes whenever a mesh or sub-archive is loaded or evicted (what BuildPhysicWorldIndex depends on).
    uint32_t residencySerial() const { return residencySerial_; }

    // On-demand fetch of any USA1.DPC Bitmap_Z (resident header + inline or +0x720 streamed body).
    bool FetchUsa1BitmapByLinkId(uint32_t linkId, DpcBitmap* out, int32_t maxDim = 0) const; // as SharedArchiveCatalog

    // An object the game puts down by its name (retail_automesh.h): the first node with it, and all nodes below that.
    static constexpr uint16_t kNoObject = 0xFFFFu;
    struct NamedObject
    {
        uint16_t index = kNoObject;
        float radius = -1.0f;    // of the bounding sphere around the spheres of the nodes
        float viewRange = -1.0f; // metres at which its last part has faded out, -1 = never
    };
    NamedObject FindNamedObject(const std::string& name);

    struct ActiveNodeDraw;
    struct PlacedObject
    {
        uint16_t object = 0;                   // NamedObject::index
        float axes[3][3] = {};                 // in the world, unit length
        Vec3f position = {0.0f, 0.0f, 0.0f};
        Vec3f colour = {1.0f, 1.0f, 1.0f}; // times that of the materials
    };
    // Replaces the placed objects. Their meshes and textures are streamed by UpdateAtPosition as seen from `eye`: a few
    // per update, or all of them at once with `loadAll`.
    void SetPlacedObjects(const std::vector<PlacedObject>& objects);
    // The same in two halves. The first is the work and may run in another thread; `list` keeps the old parts.
    struct PlacedList;
    // order false: the caller calls OrderPlacedParts.
    void ListPlacedParts(const std::vector<PlacedObject>& objects, int32_t race, PlacedList* out, bool order = true) const;
    static void OrderPlacedParts(PlacedList* list); // makes list->order
    // For single parts more in an ordered list.
    static void AddPlacedPart(PlacedList* list, const ActiveNodeDraw& draw);
    // Takes the list over without allocating or freeing anything; the lists before go into *list, for the worker to reuse.
    void SetPlacedParts(PlacedList* list);
    void SetPlacedView(const Vec3f& eye, bool loadAll);
    // The part of a placed object that is in the list now; null: not there.
    const ActiveNodeDraw* PlacedPart(uint32_t nodeLinkId) const;
    static const ActiveNodeDraw* FindPlacedPart(const PlacedList& list, uint32_t nodeLinkId);
    bool PlacedObjectStands(const PlacedList& list, const PlacedObject& object) const; // one of its parts is in it
    const std::vector<WorldNode>& placedEffects() const { return placedEffects_; }
    struct PlacedCards;
    const std::vector<PlacedCards>& placedCards() const { return placedCards_; }
    const std::unordered_map<uint32_t, WorldRotShape>& rotShapes() const { return rotShapeMap_; }
    const MovedObjects* movedObjects() const { return moved_; }
    // Where the placed objects burn: the parts that carry kFireSoundLinkId.
    const std::vector<Vec3f>& placedFires() const { return placedFires_; }
    const Usa1StepTimes& stepTimes() const { return stepTimes_; }
    // The scales of the main view (WorldCullView): the parts of the placed objects are loaded for them.
    void SetPlacedLodScale(float lodScale, float largeLodScale, float fadeScale)
    {
        placedLargeLodScale_ = largeLodScale;
        placedLodScale_ = lodScale;
        placedFadeScale_ = fadeScale;
    }
    // Parts of placed objects near the last update that can be hit; the serial changes with the set.
    const std::vector<WorldNode>& placedColliders() const { return placedColliders_; }
    uint32_t placedCollidersSerial() const { return placedCollidersSerial_; }
    const PlacedObjectStats& placedStats() const { return placedStats_; }

    // Advances the placed particle effects within their draw distance of `eye`.
    // Particles and the clock of the skin clips. `view`: of the picture they are for; null: all are in it.
    void StepEffects(float dt, const Vec3f& eye, const WorldCullView* view = nullptr);
    const std::vector<WorldParticleInstance>& particleInstances() const { return particleInstances_; }

    // Smoke of a damaged vehicle at `at` (0x005CFDA0): stage 0 = none, 1 = FX_CAR_Damage01, 2 = FX_CAR_Damage03. A stage that
    // ends emits no more, what is in the air drifts off. Call it before StepEffects, in every frame that has a change.
    void SetVehicleSmoke(uint32_t index, uint32_t stage, const Vec3f& at);
    // The dust under the transport helicopter, at `world` while `on`. It ends like a smoke.
    void SetFlightDust(bool on, const Mat4& world);

#ifdef __vita__
    void BindRenderer(Renderer* r);
    void SetLightingState(const WorldLightingState& lighting);
    // At most one thing more than `maxBytes` of meshes and textures; the rest follows in the next calls.
    // An archive of a camp or a race comes in pieces as well and is drawn when all of it is there (`campslices`).
    uint32_t UploadActiveSectorsToGxm(Renderer* r, uint32_t maxBytes = UINT32_MAX);
    uint32_t EnqueueStreamedWorldDraws(Renderer* r, const WorldCullView& view, float maxDrawDist,
                                       WorldDrawStats* statsOut = nullptr);
    // What the draws of this view will show of great walls, before the workers begin (great_walls.h). `maxDrawDist` as below.
    void CollectGreatWalls(const WorldCullView& view, float maxDrawDist, GreatWalls* out);
    size_t WallBytes() const; // memory of the triangles kept for them
    uint32_t EnqueueParticleDraws(Renderer* r, const WorldCullView& view);
    void* ResolveStreamedBitmapHandle(uint32_t handle) const;
    void ReleaseAllGxmResources(Renderer* r);
#endif

#ifdef __vita__
    // Engine handle of an always resident bitmap (retail_water.h); 0 while it is not loaded.
    uint32_t ResidentBitmapHandle(uint32_t linkId);
#endif

private:
    struct InlineBodyLoc
    {
        uint64_t fileOffset = 0;
        uint32_t unpackedSize = 0;
        uint32_t compressedSize = 0;
    };

    struct MeshHeaderStub
    {
        uint32_t linkId = 0;
        DpcObjectHeader header;
        std::vector<DpcCollisionBox> collisionBoxes;
        std::vector<DpcCollisionSphere> collisionSpheres;
        bool hasInlineBody = false;
        InlineBodyLoc inlineLoc;
    };

    struct BitmapHeaderStub
    {
        uint32_t linkId = 0;
        uint32_t nameCrc = 0;
        uint16_t kind = 0;
        int32_t width = 0;
        int32_t height = 0;
        int32_t declaredDataSize = 0;
        uint8_t filterFlags = 4;
        float lodBias = 0.0f;
        uint8_t mipsMinusOne = 0;
        uint8_t formatCode = 0;
        uint8_t rawHeader28[0x1Cu] = {};
        bool hasInlineBody = false;
        InlineBodyLoc inlineLoc;
    };

    struct StreamedMeshEntry
    {
        DpcMesh mesh;
        uint32_t residentBytes = 0;
        uint64_t lastUsedTick = 0;
        bool placedOnly = false; // no node of the active cells has it
        bool waitsForTextures = false; // not drawn yet
#ifdef __vita__
        std::vector<VertexBuffer*> vbs;
        std::vector<IndexBuffer*> ibs;
        std::vector<GxmDrawSubmesh> submeshes;
        std::vector<GxmWorldCasterMesh> casterRuns; // of the solid groups
        std::vector<uint8_t> inCasterRuns;          // per submesh; empty: a diffuse map was not loaded yet
        std::vector<OccluderTriangle> walls;        // large triangles; after ResolveWalls only what hides things
        bool wallsResolved = false;
        Vec3f localCenter = {0.0f, 0.0f, 0.0f};
        float localRadius = 0.0f;
        bool gpuUploaded = false;
#endif
    };

    struct StreamedBitmapEntry
    {
        DpcBitmap bitmap;
        bool solid = false; // BitmapIsSolid
        uint32_t residentBytes = 0;
        uint64_t lastUsedTick = 0;
#ifdef __vita__
        int32_t gxmSlotPoolIndex = -1;
#endif
    };

#ifdef __vita__
    struct GxmBitmapPoolSlot
    {
        alignas(16) uint8_t record[0x30u] = {};
        std::vector<uint8_t> pixels;
        uint32_t linkId = 0;
        bool occupied = false;
        bool usable = false;
    };

    struct GxmMaterialCacheEntry
    {
        alignas(16) uint8_t record[0xC4u] = {};
        uint32_t linkId = 0;
        uint32_t materialFlags = 0;
        float opacity = 1.0f;
        uint32_t shaderIds = 0; // bit per vertex format that uses it
    };
    static constexpr uint16_t kKeepShaderIds = 0xFFFFu; // EnsureMaterialGpu: no further vertex format
#endif

    // An object: its Lod_Z parts (a plain mesh has one) and draw rules (world_lod.h).
    struct ObjectDraw
    {
        float fadeDistance = 0.0f;
        DpcDrawRange range;
        std::vector<std::vector<uint32_t>> partMeshes; // Mesh_Z links per part, empty when there is nothing to draw
        const WorldSkinRig* skinRig = nullptr;
#ifdef __vita__
        mutable uint32_t resolvedSerial = 0;
        mutable bool walls = false;         // a ready part may have some
        mutable float radius = 1.0e9f;      // of the largest ready mesh; not known yet: as large as can be
        mutable float reach = 0.0f;         // from the pivot to the far side of the ready meshes, 0: not known yet
        mutable uint32_t readyPartMask = 0; // bit pi: part pi has at least one uploaded mesh with submeshes
        mutable std::vector<PartLook> looks; // of the ready parts, by part; empty when no part of it needs to be kept (KeepLook)
        mutable std::vector<std::vector<StreamedMeshEntry*>> partReadyMeshes;
#endif
    };

public:
    // One place of it: an active DisplaySEAD node or a part of a placed object.
    struct ActiveNodeDraw
    {
        uint32_t nodeLinkId = 0;
        const ObjectDraw* object = nullptr;
        Mat4 world = {};
        float scale = 1.0f, alpha = 1.0f;
        float matrixScale = 1.0f;
        Vec3f colour = {1.0f, 1.0f, 1.0f}; // of a placed object
        uint32_t node = 0; // index in nodes_, of a placed object
        bool farVisible = false; // kNodeFarVisible, of a node of the world
        bool solid = false;      // kNodeCollides
        int16_t shownInRace = kNodeAlwaysShown, shownAtGate = -1; // as in WorldNode; both change between two updates
        mutable WorldClipClock clipClock;
        mutable int16_t currentPart = -1;              // part wanted last (switch hysteresis)
        mutable KeptLook keptLook;
    };

    struct PlacedKey // a draw's place in an order by nodeLinkId
    {
        uint32_t nodeLinkId = 0, index = 0;
    };
    struct PlacedCards // a RotShape_Z part of a placed object
    {
        uint32_t nodeLinkId = 0;
        const WorldRotShape* shape = nullptr;
        Mat4 world = {};
        float scale = 1.0f, alpha = 1.0f;
        Vec3f colour = {1.0f, 1.0f, 1.0f};
    };
    struct PlacedList
    {
        uint32_t objects = 0;
        std::vector<ActiveNodeDraw> draws;
        std::vector<PlacedKey> order; // of `draws`; the same id twice: the first one first
        std::vector<WorldNode> effects;
        std::vector<Vec3f> fires;
        std::vector<PlacedCards> cards;
    };

private:
    struct NamedObjectPart
    {
        uint32_t node = 0; // index in nodes_
        Mat4 local = {};   // relative to the first node without its scale
        const ObjectDraw* draw = nullptr;
        const WorldRotShape* cards = nullptr;
        bool particles = false;
        bool burns = false;
    };
    struct NamedObjectEntry
    {
        NamedObject info;
        std::vector<NamedObjectPart> parts;
    };

    // What the first half of an update hands to the second.
    struct NearLists
    {
        bool ready = false; // from PrepareUpdate
        float x = 0.0f, z = 0.0f;
        WorldRefSelection selection;
        std::vector<uint32_t> requiredMeshes, requiredBitmaps;            // of the map
        std::vector<uint32_t> placedMeshes, placedBitmaps, missingMeshes; // of the placed objects
        uint64_t bitmapBytesInUse = 0;
        bool meshRoom = false;
        bool jumped = false; // everything is loaded at once
    } near_;
    void ListNear(float vehX, float vehZ);
    bool HasRoomForBitmap(uint32_t link) const;
    bool FetchTrimmedBitmap(uint32_t link, DpcBitmap* out) const;
    void RequestRead(uint32_t link, uint32_t bytes, bool isMesh, bool ofMap);
    void StepSceneryEffects();
    void RefreshParticleInstances(float x, float z);
    const ObjectDraw* FindObjectDraw(uint32_t objectLinkId);
    const DpcObjectHeader* ObjectHeaderOf(uint32_t objectLink) const;
    void IndexObjectNames();
    bool CanBeDrawn(const ObjectDraw& object) const;
    void RefreshPlacedColliders(float x, float z);
    bool AdoptMesh(uint32_t link, DpcMesh&& mesh, bool placed);
    bool AdoptBitmap(uint32_t link, DpcBitmap&& bitmap, bool solid);
    static uint32_t TrimmedBytes(const BitmapHeaderStub& stub);
    bool FinishRead(bool wait);
    void RefreshWaiting();
    // Adds what the placed objects need for the present view, the nearest first.
    void CollectPlacedMeshes(std::vector<uint32_t>* meshes);
    void ClassifyProp(const std::string& userDefineText, DpcLod* lod) const;
    void CollectPieceMeshes(float vehX, float vehZ, std::vector<uint32_t>* lods) const;
    void ResolveMeshSkinMaterials(DpcMesh* mesh) const;
    const DpcSkel* FindSkeletonOfSkin(const DpcSkin& skin) const;
    void AddSkinBoxes(const DpcScene* scene, DpcLod* lod) const;
    void BuildSkinRigs(const std::unordered_map<uint32_t, InlineBodyLoc>& clips);
    bool LoadMeshOnDemand(uint32_t meshLinkId, DpcMesh* outMesh) const;
    bool EvictOneMeshLru(bool allowActive);
#ifdef __vita__
    void ResolveCasterRuns(StreamedMeshEntry* entry) const;
    void ResolveWalls(StreamedMeshEntry* entry) const;
    void EnterWalls(const WorldCullView& view, float maxDrawDistSq, GreatWalls* great) const; // `great`: only great ones, into it
#endif
    bool EvictOneBitmapLru(bool allowActive);
    void EvictSubArchiveByIndex(size_t idx);
    uint32_t BackfillSubArchiveScene(const WorldScene& worldScene, DpcScene* scene, bool here, std::vector<uint32_t>* large) const; // `here`: see ReadSubArchive

#ifdef __vita__
    void ReleaseStreamedMeshGpu(Renderer* r, StreamedMeshEntry* entry);
    void ReleaseStreamedBitmapGpu(Renderer* r, StreamedBitmapEntry* entry);
    bool UploadSubArchive(Renderer* r, StreamedSubArchive* sub, UploadPieces* pieces);
    uint32_t EnsureBitmapGpuHandle(StreamedBitmapEntry* entry);
    const EngineMaterial* EnsureMaterialGpu(uint32_t matLinkId, uint16_t shaderHint);
    void RefreshMaterialGpuTextures();
#endif

    bool isOpen_ = false;
    std::string usa1Path_;
    std::string worldDirPath_;
    StreamArchiveFile usa1File_;
    StreamArchiveHeaderInfo archiveHeader_;
    StreamIndexTable streamIndex_;
    const SharedArchiveCatalog* sharedCatalog_ = nullptr;
    Usa1StreamBudget budget_;
    Usa1StreamTelemetry telemetry_;

    SeadGrid displaySead_;
    SeadGrid collideSead_;
    std::vector<WorldRefDesc> worldRefs_;
    std::vector<WorldNode> nodes_;
    std::unordered_map<uint32_t, uint32_t> nodeLinkToIndex_;

    std::unordered_map<uint32_t, DpcLod> lodMap_;
    std::unordered_map<uint32_t, DpcSkin> skinMap_;
    std::unordered_map<uint32_t, DpcSkel> skelMap_;
    std::unordered_map<uint32_t, WorldSkinRig> skinRigs_; // by Lod_Z link; the draws keep pointers to them
    float worldTimeSec_ = 0.0f;                           // clock of the skin clips
    const FallenNodes* fallen_ = nullptr;
    const std::vector<SceneryEffect>* sceneryEffects_ = nullptr;
    std::vector<const ParticlesDef*> expectedEffects_;
    std::unordered_map<uint32_t, DpcMaterial> materialMap_;
    std::unordered_map<uint32_t, WorldRotShape> rotShapeMap_; // USA1.DPC RotShape_Z, instanced by the sub-archives
    std::vector<uint32_t> residentBitmapIds_; // textures of the RotShape_Z objects and of the water
    std::unordered_map<uint32_t, uint32_t> materialAnimMap_; // animLinkId -> matLinkId
    std::unordered_map<uint32_t, MeshHeaderStub> meshHeaderMap_;
    std::unordered_map<uint32_t, BitmapHeaderStub> bitmapHeaderMap_;

    std::unordered_map<uint32_t, StreamedMeshEntry> loadedMeshes_;
    std::unordered_map<uint32_t, StreamedBitmapEntry> loadedBitmaps_;
    std::vector<StreamedSubArchive*> loadedSubArchives_; // Heap-owned for stable GxmUploadedScene pointers

    std::unordered_map<uint32_t, ParticlesDef> particleDefs_;
    std::vector<WorldParticleInstance> particleInstances_; // of the active DisplaySEAD cells and loaded sub-archives

    std::vector<uint32_t> activeNodeIds_;
    std::vector<uint32_t> farNodeIds_; // kNodeFarVisible nodes with an object
    int32_t flybyNode_ = -1;           // index in nodes_ of the F14
    std::vector<ActiveNodeDraw> activeNodeDraws_;
    std::unordered_map<uint32_t, ObjectDraw> objectDraws_; // by object link; the draws keep pointers to them

    std::unordered_map<uint32_t, uint32_t> objectNodes_; // name of an object -> index of the node to copy
    std::unordered_map<std::string, uint16_t> namedObjectIndex_;
    std::vector<NamedObjectEntry> namedObjects_;
    std::vector<ActiveNodeDraw> placedDraws_;
    std::vector<PlacedKey> placedOrder_; // of placedDraws_
    std::vector<SearchPoint> searchPoints_; // of activeNodeDraws_, then placedDraws_; made anew when searchStale_
    bool searchStale_ = true;               // set wherever one of the two changes
#ifdef __vita__
    float searchFadeScale_ = 0.0f, searchMargin_ = 0.0f; // what their ends are for
    bool searchSolidSeen_ = false;
#endif
    Usa1StepTimes stepTimes_;
    std::vector<WorldNode> placedEffects_; // the particle nodes
    std::vector<PlacedCards> placedCards_;
#ifdef __vita__
    std::unordered_map<const WorldRotShape*, RetailRotShapeSet> cardSets_; // uploaded, of placedCards_
    uint32_t EnqueuePlacedCards(Renderer* r, const WorldCullView& view, float maxDrawDist);
#endif
    std::vector<Vec3f> placedFires_;
    std::vector<WorldNode> placedColliders_;
    uint32_t placedCollidersSerial_ = 0;
    std::unordered_set<uint32_t> unavailable_; // meshes and textures the archives do not have
    Vec3f placedEye_ = {0.0f, 0.0f, 0.0f};
    bool placedLoadAll_ = false;
    struct ReadRequest
    {
        uint32_t link = 0;
        uint32_t bytes = 0;  // of a texture
        bool isMesh = false;
        bool ofMap = false;  // a mesh that belongs to the static collision world
    };
    struct Reader;
    std::unique_ptr<Reader> reader_;
    struct ArchiveReader;
    std::unique_ptr<ArchiveReader> archiveReader_;
    bool archivesSettled_ = false; // since the last jump everything near has been loaded once
    // Everything of an archive that needs only the tables of Open(); null when it cannot be read or has no room. `here`: called by
    // the game thread, which may look into its own loaded meshes and textures. `loaded`: the files that are there already.
    StreamedSubArchive* ReadSubArchive(uint32_t worldRef, const std::vector<std::string>& loaded, bool here) const;
    std::vector<std::string> LoadedArchivePaths() const;
    void TakeSubArchive(StreamedSubArchive* sub);
    // Takes what the archive reader has finished, or throws it away when it is not in `keep` any more. False: still busy.
    bool FinishArchive(const std::vector<uint32_t>& keep, bool wait);
    std::vector<ReadRequest> readQueue_; // as of the last update, the most urgent last
    std::vector<uint32_t> usedMeshes_;   // of the present view
    int32_t jumpRace_ = -1;              // the race of the last update
    bool loadAll_ = true;                // until everything of the map is there: after a jump
    bool uploadsPending_ = false;        // meshes or textures came or went since the last upload was complete
    bool collisionChanged_ = false;      // meshes of the map came, more are on the way
    float lastX_ = 1.0e9f, lastZ_ = 1.0e9f;
    float placedLodScale_ = 1.0f, placedLargeLodScale_ = 1.0f, placedFadeScale_ = 1.0f;
    PlacedObjectStats placedStats_;
    PropKinds propKinds_;
    std::unordered_map<uint32_t, uint32_t> lodNameToLink_; // Of the objects in propKinds_
    const MovedObjects* moved_ = nullptr;
    const std::vector<MovedObjects::Piece>* added_ = nullptr;
    std::unordered_map<uint32_t, ActiveNodeDraw> pieceDraws_; // Of MovedObjects::pieces and added_, by Lod_Z link
    uint32_t residencySerial_ = 0;
    uint32_t signBitmapBytes_ = 0; // textures of the race signs, on top of the budget
    uint32_t BitmapBudget() const
    {
        return budget_.maxResidentBitmapBytes == 0u ? 0u : budget_.maxResidentBitmapBytes + signBitmapBytes_;
    }
    uint32_t meshTableSerial_ = 1;
    std::vector<uint32_t> activeWorldRefIndices_;
    uint64_t lruTick_ = 0;

#ifdef __vita__
    Renderer* boundRenderer_ = nullptr;
    uint32_t bitmapHandleBase_ = 0x40000000u;
    static constexpr uint32_t kSubArchiveHandleBase = 0x50000000u, kSubArchiveHandleStep = 0x00100000u,
                              kSubArchiveHandleEnd = 0x52000000u;
    uint32_t nextSubArchiveHandleBase_ = kSubArchiveHandleBase;
    std::vector<GxmBitmapPoolSlot*> bitmapGpuPool_; // Stable pointer per slot
    std::unordered_map<uint32_t, GxmMaterialCacheEntry*> materialGpuCache_;
    GxmParticlePack particlePack_;
    alignas(16) uint8_t fallbackMaterial_[0xC4u] = {};
    WorldLightingState defaultLighting_;
#endif
};

// ---------------------------------------------------------------------------------------------------------
// 6. Stage R2b IT_LIVERY 3D Field Wrecks (CarcasseLivery_DYN00..08)
// ---------------------------------------------------------------------------------------------------------

// One wreck is all of these around one origin: the body and its loose parts (clone.tsc: IT_DYNOBJ_G each).
constexpr uint32_t kLiveryWreckMeshLinkIdCount     = 9u;
constexpr uint32_t kLiveryWreckMeshLinkIds[kLiveryWreckMeshLinkIdCount] = {
    0x01F43B34u, // CarcasseLivery_DYN00 (USA1.DPC StreamIndex_Z Mesh_Z)
    0x25E4F617u, // CarcasseLivery_DYN01
    0xFD720867u, // CarcasseLivery_DYN02
    0xD962C544u, 0xA942D081u, 0x8D521DA2u, 0x55C4E3D2u, 0x71D42EF1u, 0x3AC0D957u, // 03 to 08
};
constexpr uint32_t kMaxLiveryWreckBankBytes        = 512u * 1024u; // Strictly < 512 KiB total
constexpr float    kLiveryWreckMaxDrawDistMeters   = 400.0f;
constexpr uint32_t kMaxLiveryWrecksPerFrame        = 8u;
constexpr float    kLiveryWreckPartsMeters         = 150.0f; // farther away only the body is drawn

struct LiveryWreckPoiTarget
{
    Vec3f worldPos = {0.0f, 0.0f, 0.0f};
    Vec3f up = {0.0f, 1.0f, 0.0f}; // normal of the ground it stands on
    uint32_t poiId = 0u;
    bool collected = false;
};

struct LiveryWreckMeshBank
{
    bool loaded = false;
    bool usedProceduralFallback = false;
    DpcScene scene; // the CarcasseLivery_DYN Mesh_Z parts, the body first + trimmed materials/bitmaps (< 512 KiB)
    uint32_t meshBytes = 0u;
    uint32_t bitmapBytes = 0u;
    uint32_t totalBytes = 0u;
    Vec3f lo = {0.0f, 0.0f, 0.0f}, hi = {0.0f, 0.0f, 0.0f}; // bounds of the whole wreck
};

// Streams the parts of the retail wreck CarcasseLivery_DYN00..08 from USA1.DPC
// via StreamIndex_Z + SharedArchiveCatalog materials (within maxBytes < 512 KiB), falling back cleanly to a
// procedural rusted-chassis 3D mesh when USA1.DPC is unavailable.
bool LoadLiveryWreckMeshBank(const char* usa1DpcPath, const SharedArchiveCatalog* sharedCatalog,
                             LiveryWreckMeshBank* outBank,
                             uint32_t maxBytes = kMaxLiveryWreckBankBytes);

#ifdef __vita__
struct GxmLiveryWreckRenderPack
{
    GxmUploadedScene gpuScene;
    uint32_t bodyLinkId = 0u; // the part drawn at any distance
    alignas(16) uint8_t fallbackWreckMaterial[0xC4u] = {};

    bool uploaded = false;
    uint32_t lastWrecksDrawn = 0u;
};

bool UploadLiveryWreckPackToGxm(Renderer* r, const LiveryWreckMeshBank& bank,
                                GxmLiveryWreckRenderPack* out,
                                uint32_t handleBase = 0x5F000000u);
uint32_t EnqueueLiveryWreckDraws(Renderer* r, GxmLiveryWreckRenderPack* pack,
                                 const LiveryWreckPoiTarget* targets, uint32_t targetCount,
                                 const Vec3f& camPos, const Vec3f& camForward,
                                 float maxDrawDist = kLiveryWreckMaxDrawDistMeters,
                                 uint32_t* outWrecksDrawn = nullptr);
void ReleaseGxmLiveryWreckRenderPack(Renderer* r, GxmLiveryWreckRenderPack* pack);
#endif

} // namespace fuelgx
