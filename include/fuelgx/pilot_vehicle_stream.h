// fuelgx/pilot_vehicle_stream.h
//
// Stage E8a: Portable C++17 & PS Vita GXM module for:
//   1. DATAS/PILOT.DPC Rider/Driver Skinning (IT_Pilot 0x009C4854, IT_DynPilotMove_G 0x009B00CC):
//      - Low-memory StreamIndex_Z (+0x720) O(1) modular 3-part outfit streamer (Legs + TorsoArms + Helmet
//        from the 17 modular Skin_Z bindings of IT_PILOT_SKIN Lod_Z 0x9A9C3E61 across LOD0/LOD1/LOD2)
//      - Animation_Z clips and the pose of the driver in each vehicle class (pilot_pose.h)
//   2. Multi-Category Retail Vehicle .DPC Streaming (DATAS/{BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC):
//      - MultiCategoryVehicleBank indexing resident headers, Skel_Z UserDefine_Z
//        bone-attachment scripts (V:WHEEL / V:LINK / V:LINKR / V:LINKB / V:LINKM), and +0x720 StreamIndex_Z
//        across all 6 category .DPCs (70+ matched retail VehicleSpecEntry records) in < 3 MiB RAM
//      - Complete bind-pose Vertex1Blend_Z (shaderId = 2) chassis + wheel + fork/suspension assembly so
//        BuildVehicleCatalog, EvalVehicleBonePalette, and EnqueueVehicleDraws render complete articulated
//        motorcycles, ATV quads, open-rollcage buggies, off-road trucks, muscle cars, and SUVs
//      - BuildMultiCategoryShowcaseScene (<= 14 MiB total mesh+texture budget) & StreamSingleCategoryVehicle
//   3. DATAS/SHARED.DPC Environment Cubemap (0xD971E273) Reflections (sGlobalCube & sEnvmap):
//      - 256x256 6-face DXT1 cubemap fetcher, texture planner, GXM EngineBitmap (kSharedEnvCubemapHandle)
//        slot pre-warmer, QueueItem::setSpecialBitmap(5, ...) binder, and EngineMaterial sEnvmap patcher.
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host and
// 32-bit PS Vita (__vita__).
#pragma once

#include <atomic>
#include <stddef.h>
#include <stdint.h>

#include <string>
#include <unordered_map>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/pilot_motion.h"
#include "fuelgx/pilot_pose.h"
#include "fuelgx/vehicle_specs.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. DATAS/PILOT.DPC Rider/Driver Skinning (IT_Pilot 0x009C4854, IT_DynPilotMove_G 0x009B00CC)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kPilotSkinNameCrc      = 0x3E43A9C9u; // DpcNameId("IT_PILOT_SKIN")
constexpr uint32_t kPilotSkinLodLinkId    = 0x9A9C3E61u; // Resident Lod_Z in DATAS/PILOT.DPC
constexpr uint32_t kPilotSkelLinkId       = 0xD1AB9557u; // Resident 57-bone Skel_Z in DATAS/PILOT.DPC
constexpr uint32_t kPilotSkinPartLod0Link = 0xCF62E3C5u; // High-detail Skin_Z (17 modular bindings)
constexpr uint32_t kPilotSkinPartLod1Link = 0x17F41DB5u; // Medium-detail Skin_Z (~1,550 verts / 3-part outfit)
constexpr uint32_t kPilotSkinPartLod2Link = 0x33E4D096u; // Low-detail Skin_Z (~400 verts / 3-part outfit)
constexpr uint32_t kMaxPilotSkelBones     = 64u;

// The three parts of an outfit. Every mesh names its slot in its painted materials: "LIVERY_XX_LEGS<n>",
// "LIVERY_XX_CHEST<n>" or "LIVERY_XX_HEAD<n>" (and "LIVERY_XX_BODY" for the suit) [D 0x005DCD40].
enum class PilotOutfitPartKind : uint8_t
{
    Legs      = 0,
    TorsoArms = 1,
    Helmet    = 2,
    Unknown   = 3,
};

enum class PilotLodTier : uint8_t
{
    HighLod0   = 0, // parts[0] = 0xCF62E3C5
    MediumLod1 = 1, // parts[1] = 0x17F41DB5 (ideal for PS Vita player & close vehicles)
    LowLod2    = 2, // parts[2] = 0x33E4D096 (ideal for AI riders)
};

// Driver animation set of a VehicleSpecEntry::category; None for unknown names.
DriverClass DriverClassOf(const std::string& animSet);

struct PilotSectionPaletteMap
{
    uint32_t meshLinkId = 0u;
    uint32_t localMeshIndex = 0u;
    uint32_t groupIndex = 0u;
    int32_t slotToBone[kMaxVehicleBonePalette] = {};
};

struct PilotRig
{
    PilotSkeleton skeleton;
    std::vector<PilotSectionPaletteMap> sectionPalettes;
    std::shared_ptr<const PilotClipSet> clips; // Shared by all outfits of a streamer

    uint32_t boneCount() const { return static_cast<uint32_t>(skeleton.bones.size()); }
};

struct PilotOutfitDescriptor
{
    uint32_t legsVariant   = 0u;
    uint32_t torsoVariant  = 0u;
    uint32_t helmetVariant = 0u;
    uint32_t livery[3] = {1u, 1u, 1u}; // head, chest, legs: number in "LIVERY_<n>_<part><type>"
    uint32_t skin = 1u;                // 1..3; chest type 1 is bare, its livery is a tattoo
    PilotLodTier lodTier   = PilotLodTier::MediumLod1;
};

struct PilotOutfitBindingInfo
{
    uint32_t bindingIndex = 0u;
    PilotOutfitPartKind partKind = PilotOutfitPartKind::Unknown;
    uint32_t meshLinkIdsByLod[3] = {};
};

struct PilotOutfitAsset
{
    PilotOutfitDescriptor desc;
    uint32_t chosenBindingIndices[3] = {}; // [0] = Legs, [1] = TorsoArms, [2] = Helmet
    DpcScene scene;
    PilotRig rig;
    uint32_t totalVertices = 0u;
    uint32_t totalTriangles = 0u;
    uint32_t meshBytes = 0u;
    uint32_t bitmapBytes = 0u;
    uint32_t totalBytes = 0u;
    uint32_t backfilledBitmaps = 0u;
#ifdef __vita__
    GxmUploadedScene gpuScene;
    bool gpuUploaded = false;
#endif
};

// Resolves the 21-slot BlendMatPacket_Z bone palette for `(localMeshIndex, groupIndex)` of a pilot outfit.
void ResolvePilotSectionBonePalette21(const PilotRig& rig,
                                      uint32_t localMeshIndex,
                                      uint32_t groupIndex,
                                      const Mat4* skinMatrices,
                                      uint32_t skinMatrixCount,
                                      Mat4 outPalette21[kMaxVehicleBonePalette]);

// World matrix of the driver: the chassis moved to the seat.
Mat4 BuildPilotWorldMatrix(const VehicleModel& vehModel, const VehicleState& vehState);

// What a driver reacts to in the vehicle's simulation (inputs of 0x005D46B0). `spec` may be null.
PilotMotionInput ReadPilotInput(const VehicleState& state, const VehicleSpecEntry* spec, float wetness, PilotRace race,
                                bool player, PilotMotion* motion, float dt);

// Skinning matrices (rest pose -> driver space) of the driver of `vehModel`, moving as `motion` says; `outSkin` holds `rig.boneCount()`.
// Returns false if the vehicle has no driver.
bool EvalPilotSkin(const PilotRig& rig, const VehicleModel& vehModel, const VehicleState& vehState,
                   PilotMotion* motion, Mat4* outSkin);

// The poses of a picture's drivers. A worker computes them ahead in Run while the picture is built; Get computes the ones
// that nobody has begun, so that it never waits for more than one. Clear and Add only while no Run is under way; what
// they were given must stay as it is until Run has ended.
class PilotSkinSet
{
public:
    void Clear() { m_count = 0u; }
    void Add(const PilotRig& rig, const VehicleModel& model, const VehicleState& state, PilotMotion* motion);
    void Run();
    // False: `motion` was not added. `*outSkin` is null for a vehicle without a driver.
    bool Get(const PilotMotion* motion, const Mat4** outSkin);

private:
    enum : uint32_t { kOpen, kTaken, kDone };
    struct Entry
    {
        const PilotRig* rig;
        const VehicleModel* model;
        const VehicleState* state;
        PilotMotion* motion;
        std::vector<Mat4> skin;
        bool posed;
        uint32_t stage; // atomic
    };
    static bool Compute(Entry* e); // false: another thread has it
    std::vector<Entry> m_entries;  // keep their memory from picture to picture
    size_t m_count = 0u;
};

class PilotArchiveStreamer
{
public:
    PilotArchiveStreamer() = default;
    ~PilotArchiveStreamer();

    PilotArchiveStreamer(const PilotArchiveStreamer&) = delete;
    PilotArchiveStreamer& operator=(const PilotArchiveStreamer&) = delete;

    // Indexes resident blocks + +0x720 StreamIndex_Z of `DATAS/PILOT.DPC` without reading the 53.55 MB body.
    bool Open(const char* pilotDpcPath, const SharedArchiveCatalog* sharedCat = nullptr);
    void Close();
    bool IsOpen() const { return isOpen_; }

    const StreamIndexTable& streamIndex() const { return streamIndex_; }
    const DpcSkel& pilotSkel() const { return pilotSkel_; }
    const std::vector<int32_t>& skelTrueParents() const { return skelTrueParents_; }
    const std::vector<uint32_t>& skelTrueBoneCrcs() const { return skelTrueBoneCrcs_; }

    uint32_t totalBindingCount() const { return static_cast<uint32_t>(bindings_.size()); }
    const std::vector<PilotOutfitBindingInfo>& bindings() const { return bindings_; }
    uint32_t variantCount(PilotOutfitPartKind kind) const;
    size_t estimatedIndexMemoryBytes() const;

    // Streams a complete 3-part modular pilot outfit (1 Legs + 1 TorsoArms + 1 Helmet) + linked DpcMaterial
    // and streamed DpcBitmap textures (backfilling external textures from `sharedCat` and capping mip sizes
    // to `maxTextureDim`).
    bool StreamOutfit(const PilotOutfitDescriptor& desc,
                      PilotOutfitAsset* outAsset,
                      uint32_t maxTextureDim = 512u) const;

private:
    struct BitmapStub
    {
        DpcBitmap header;
        bool hasInlineBody = false;
        uint64_t inlineBodyOff = 0u;
        uint32_t inlineUnpSize = 0u;
        uint32_t inlineCmpSize = 0u;
    };

    bool FetchPilotMesh(uint32_t meshLinkId, DpcMesh* outMesh) const;
    bool FetchPilotBitmap(uint32_t bmpLinkId, uint32_t maxDim, DpcBitmap* outBmp) const;
    void BuildRig(const DpcScene& outfit, PilotRig* out) const;

    bool isOpen_ = false;
    StreamArchiveFile file_;
    StreamIndexTable streamIndex_;
    const SharedArchiveCatalog* sharedCat_ = nullptr;

    DpcLod pilotLod_;
    DpcSkin lodSkins_[3]; // [0] = LOD0, [1] = LOD1, [2] = LOD2
    bool hasLodSkin_[3] = {false, false, false};
    DpcSkel pilotSkel_;
    std::vector<int32_t> skelTrueParents_;
    std::vector<uint32_t> skelTrueBoneCrcs_;

    std::unordered_map<uint32_t, DpcObjectHeader> meshHeaders_;
    std::unordered_map<uint32_t, DpcMaterial> materials_;
    std::unordered_map<uint32_t, uint32_t> materialNameToLink_;
    std::unordered_map<uint32_t, uint32_t> materialAnims_;
    std::unordered_map<uint32_t, uint32_t> liveries_; // DpcNameId("LIVERY_<nn>_<slot><n>") -> Material_Z
    std::unordered_map<uint32_t, BitmapStub> bitmapStubs_;
    std::shared_ptr<PilotClipSet> clips_;

    std::vector<PilotOutfitBindingInfo> bindings_;
    std::vector<uint32_t> legsBindingIndices_;
    std::vector<uint32_t> torsoBindingIndices_;
    std::vector<uint32_t> helmetBindingIndices_;
};

#ifdef __vita__
bool UploadPilotOutfitToGxm(Renderer* r, PilotOutfitAsset* asset, uint32_t handleBase = 0x0A000000u);
void ReleasePilotOutfitGxm(Renderer* r, PilotOutfitAsset* asset);

// Draws the three outfit parts in the driver's pose with the scattering techniques of the vehicles (variant 7 when
// `receiveShadows`, else 6). Returns false if the vehicle has no driver.
bool EnqueuePilotDraws(Renderer* r,
                       const PilotOutfitAsset& outfit,
                       const VehicleModel& vehModel,
                       const VehicleState& vehState,
                       PilotMotion* motion,
                       const EngineMaterial* fallbackMat = nullptr,
                       uint32_t* outSubmeshesDrawn = nullptr,
                       bool receiveShadows = false,
                       bool shadowCasterPass = false,
                       PilotSkinSet* skins = nullptr); // may hold the pose already
// The driver standing, as in the garage; `world` places his feet.
bool EnqueueStandingPilotDraws(Renderer* r, const PilotOutfitAsset& outfit, const Mat4& world, float animTimeSec);
#endif

// ---------------------------------------------------------------------------------------------------------
// 2. Multi-Category Retail Vehicle .DPC Streaming (DATAS/{BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC)
// ---------------------------------------------------------------------------------------------------------

enum class VehicleArchiveCategory : uint8_t
{
    Bike   = 0,
    Quad   = 1,
    Buggy  = 2,
    Truck  = 3,
    Muscle = 4,
    Suv    = 5,
    Count  = 6,
};

constexpr uint32_t kVehicleArchiveCategoryCount = static_cast<uint32_t>(VehicleArchiveCategory::Count);

enum class CategoryVehicleLod : uint8_t
{
    HighDetailLod1   = 1,
    MediumDetailLod2 = 2,
    VitaShowcaseLod3 = 3,
    FarProxyLod4     = 4,
    Lod1             = 1,
    Lod2             = 2,
    Lod3             = 3,
    Lod4             = 4,
};

const char* GetVehicleArchiveCategoryName(VehicleArchiveCategory cat);
const char* GetVehicleArchiveCategoryRelPath(VehicleArchiveCategory cat);

// Command of one UserDefine_Z line of a vehicle bone.
enum class VehicleBoneCommand : uint8_t
{
    Wheel,     // V:WHEEL "part"
    Link,      // V:LINK "bone" "part" [AxeX|AxeZ]
    LinkB,     // V:LINKB "part[+point]" "part" [AxeX|AxeZ]
    LinkR,     // V:LINKR "bone" "part" ["bone"]
    LinkM,     // V:LINKM "part+point" "part"
    LinkMM,    // V:LINKMM "part+point" "part" "part+point"
    LinkWheel, // V:LINKWHEEL "part+point": where the bone's wheel sits; names no part of its own
};

// "part+point" (or a bone name in `nameCrc`).
struct VehicleJointRef
{
    uint32_t nameCrc = 0u;
    uint32_t altNameCrc = 0u;
    uint32_t pointCrc = 0u;
};

struct CategoryBonePartRule
{
    uint16_t boneIndex = 0u;
    uint8_t lodNumber = 1u; // 1..4
    VehicleBoneCommand command = VehicleBoneCommand::Link;
    bool isWheel = false;
    bool aimAboutZ = false;       // AxeZ
    uint8_t looseNumber = 0u;     // DYN:n, see VehicleLooseRule
    uint32_t partNameCrc = 0u;    // 0 for V:LINKWHEEL
    uint32_t altPartNameCrc = 0u; // Suffix-tolerant (_LOD1..4 added/stripped) fallback CRC
    VehicleJointRef joint;        // First quoted name
    VehicleJointRef joint2;       // Third quoted name
};

// A part whose object is a Lod_Z with its own small Skel_Z (springs): the skeleton holds the joints and materials.
struct CategorySubSkinPart
{
    struct SkinMesh
    {
        uint32_t meshLinkId = 0u;
        uint32_t stretchSlots = 0u; // Palette slots bound to the HEAD bone
        std::vector<uint32_t> sectionMatLinkIds;
    };

    uint8_t lodNumber = 1u;
    uint32_t lodNameCrc = 0u;
    uint32_t skinNameCrc = 0u;
    std::vector<SkinMesh> skinMeshes;
    std::vector<DpcNamedPoint> namedPoints;
};

constexpr uint32_t kVehicleLiveryCount = 12u; // three sets of three, a fourth on the two vehicles that have one for a code

struct IndexedCategoryVehicle
{
    VehicleArchiveCategory category = VehicleArchiveCategory::Bike;
    uint32_t categoryIndex = 0u;
    uint32_t entryIndex = 0u;
    uint32_t gameObjLinkId = 0u;
    uint32_t gameObjNameCrc = 0u;
    uint32_t skelLodLinkId = 0u;
    uint32_t skelLinkId = 0u;
    int32_t matchedSpecIndex = -1;
    std::string specMeshId;
    DriverClass driverClass = DriverClass::None;

    DpcSkel skel;
    // Of the vehicle's livery library, see FindLiveryBitmap; 0 = the vehicle does not have it
    uint32_t liveryDiffuseBmpLinkIds[kVehicleLiveryCount] = {};
    std::vector<CategoryBonePartRule> boneRules;
    std::vector<VehicleLooseRule> looseRules;
    std::vector<CategorySubSkinPart> subSkinParts; // V:LINKB Lod_Z -> Skin_Z -> Mesh_Z shock/link parts
    std::vector<uint32_t> lodMeshLinkIds[4];       // [0]=LOD1, [1]=LOD2, [2]=LOD3, [3]=LOD4
};

struct MultiCategoryShowcaseOptions
{
    uint32_t maxTotalSceneBytes = 14u * 1024u * 1024u; // Strict <= 14 MiB total mesh + bitmap cap
    uint32_t maxDiffuseDim      = 512u;
    uint32_t maxAuxTextureDim   = 256u;
    CategoryVehicleLod preferredLod = CategoryVehicleLod::Lod1;
    const char* optionalBaseVehDpcPath = nullptr; // Optional DATAS/VEH.DPC to prepend before appending categories
    const int32_t* raceSpecs = nullptr;           // Vehicles of a race (indices of the spec database) instead of
    uint32_t raceSpecCount = 0u;                  // ... one of every category
    const char* const* trafficMeshIds = nullptr;  // Vehicles of BONUS1.DPC to append for the free-ride traffic
    uint32_t trafficMeshIdCount = 0u;
    const std::atomic<bool>* stop = nullptr;       // true: no longer wanted, asked before each vehicle
};

struct MultiCategoryShowcaseStats
{
    uint32_t categoriesStreamed = 0u;
    uint32_t totalVehiclesInCatalog = 0u;
    int32_t categoryCatalogIndices[kVehicleArchiveCategoryCount] = {-1, -1, -1, -1, -1, -1};
    uint32_t meshBytes = 0u;
    uint32_t bitmapBytes = 0u;
    uint32_t totalBytes = 0u;
    uint32_t backfilledSharedBitmaps = 0u;
};

constexpr uint32_t kDefaultPlayerVehicleMaxSceneBytes = 5120u * 1024u; // Player slot budget (meshes and bitmaps)
constexpr uint32_t kDefaultPlayerVehicleHandleBase    = 0x34000000u;

struct PlayableVehicleDescriptor
{
    uint32_t globalIdx = 0u;
    bool isBonus = false;
    VehicleArchiveCategory category = VehicleArchiveCategory::Bike;
    uint32_t localIdx = 0u;
    uint32_t meshIdNameCrc = 0u;
    int32_t specDbIndex = -1;
    std::string specMeshId;
    DriverClass driverClass = DriverClass::None;
    float objectRadius = 0.0f;     // of "<VEHICLE>_DYN": bounding sphere, and the mean of its collision spheres
    float collisionCenterZ = 0.0f;
};

// Sound table of a vehicle: at the end of its skeleton Lod_Z, `u32 count; {u32 key, u32 sound}[count]` and four more
// bytes; the keys are those of retail_vehicle_sound.h.
constexpr uint32_t kVehicleSoundTableKeys = 99u;
struct VehicleSoundSource
{
    struct Sound
    {
        uint32_t linkId = 0u; // 0 = the vehicle has no such sound
        uint32_t bytes = 0u;
        uint32_t sampleRate = 0u;
        uint16_t flags = 0u;  // SoundZFlags
    };
    const char* archivePath = nullptr;       // Both live as long as the bank
    const StreamIndexTable* index = nullptr;
    Sound sounds[kVehicleSoundTableKeys];
};

class MultiCategoryVehicleBank
{
public:
    MultiCategoryVehicleBank() = default;
    ~MultiCategoryVehicleBank();

    MultiCategoryVehicleBank(const MultiCategoryVehicleBank&) = delete;
    MultiCategoryVehicleBank& operator=(const MultiCategoryVehicleBank&) = delete;

    // Indexes resident headers, Skel_Z UserDefine_Z attachment rules, and +0x720 StreamIndex_Z across all
    // staged category archives under `gameRootDir` (`DATAS/{BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC`) in < 3 MiB RAM.
    bool OpenFromGameRoot(const char* gameRootDir,
                          const VehicleSpecDatabase* specDb = nullptr,
                          const SharedArchiveCatalog* sharedCat = nullptr);

    // Indexes a single explicit category archive path into `cat`.
    bool OpenCategoryArchive(VehicleArchiveCategory cat,
                             const char* dpcPath,
                             const VehicleSpecDatabase* specDb = nullptr,
                             const SharedArchiveCatalog* sharedCat = nullptr);

    void Close();

    // Copies the physics shape (wheel spheres, hull box) of every indexed `<VEHICLE>_DYN` object into the entry of
    // `db` that names it. Returns the number of entries filled.
    uint32_t AttachVehicleShapes(VehicleSpecDatabase* db) const;

    bool IsCategoryOpen(VehicleArchiveCategory cat) const;
    uint32_t openCategoryCount() const;
    uint32_t categoryVehicleCount(VehicleArchiveCategory cat) const;
    uint32_t categoryVehicleCount() const { return totalVehicleCount(); }
    uint32_t totalVehicleCount() const;
    uint32_t matchedSpecVehicleCount() const;
    size_t estimatedIndexMemoryBytes() const;

    const IndexedCategoryVehicle* GetVehicleEntry(VehicleArchiveCategory cat, uint32_t entryIdx) const;

    // Unified 78-vehicle global playable catalog (72 category + 6 BONUS1.DPC vehicles) & <= 3.5 MiB LOD1 player streamer.
    uint32_t playableVehicleCount() const { return categoryVehicleCount() + bonusVehicleCount(); }
    bool GetPlayableVehicleDescriptor(uint32_t globalIdx, PlayableVehicleDescriptor* out) const;
    int32_t FindPlayableVehicleBySpecIndex(int32_t specDbIndex) const;
    // False when the vehicle has no sound table.
    bool GetPlayableVehicleSounds(uint32_t globalIdx, VehicleSoundSource* out) const;
    int32_t FindPlayableVehicleByMeshCrc(uint32_t crc) const;
    bool StreamSinglePlayableVehicleScene(uint32_t globalIdx,
                                          DpcScene* outScene,
                                          VehicleCatalog* outCatalog,
                                          int32_t* outSpecIndex = nullptr,
                                          uint32_t maxSceneBytes = kDefaultPlayerVehicleMaxSceneBytes,
                                          CategoryVehicleLod preferredLod = CategoryVehicleLod::Lod1,
                                          uint32_t livery = 0u,
                                          uint32_t maxDiffuseDim = 1024u,
                                          uint32_t maxAuxTextureDim = 512u) const;

    // `scene` and `catalog` as StreamSinglePlayableVehicleScene has read them: the mesh in one piece, which only casts the shadow, is
    // replaced by the one of a coarser level of the same vehicle. Everything else stays. False: nothing has changed.
    bool CastFromLevel(uint32_t globalIdx, CategoryVehicleLod level, DpcScene* scene, VehicleCatalog* catalog) const;

    // Optional extra vehicle archive indexing/streaming for DATAS/BONUS1.DPC & DATAS/TRAFFIC_TM.DPC
    // (keeps `kVehicleArchiveCategoryCount = 6` 100% backward-compatible).
    bool OpenBonusAndTrafficArchives(const char* gameRootDir,
                                     const VehicleSpecDatabase* specDb = nullptr,
                                     const SharedArchiveCatalog* sharedCat = nullptr);
    bool IsBonusArchiveOpen() const { return bonusSlot_.isOpen; }
    bool HasTrafficArchive() const { return !trafficDpcPath_.empty(); }
    uint32_t bonusVehicleCount() const;
    const IndexedCategoryVehicle* GetBonusVehicleEntry(uint32_t entryIdx) const;
    bool StreamBonusVehicle(uint32_t entryIdx,
                            DpcScene* outScene,
                            VehicleCatalog* outCatalog,
                            CategoryVehicleLod preferredLod = CategoryVehicleLod::Lod1,
                            uint32_t maxDiffuseDim = 512u,
                            uint32_t maxAuxTextureDim = 256u) const;
    bool LoadTrafficArchiveCatalog(DpcScene* outScene,
                                   VehicleCatalog* outCatalog,
                                   uint32_t maxDiffuseDim = 512u) const;

    // Streams any single indexed retail vehicle `(cat, entryIdx)` on demand via StreamIndex_Z (< 25 ms),
    // assembling its complete 3D visual rig (chassis hull + all spinning/steering wheels + FORK/STEER/SUSP
    // sub-parts) into `outScene` + `outCatalog` (`outCatalog->vehicles[0]`).
    bool StreamSingleCategoryVehicle(VehicleArchiveCategory cat,
                                     uint32_t entryIdx,
                                     DpcScene* outScene,
                                     VehicleCatalog* outCatalog,
                                     CategoryVehicleLod preferredLod = CategoryVehicleLod::Lod1,
                                     uint32_t maxDiffuseDim = 512u,
                                     uint32_t maxAuxTextureDim = 256u) const;

    // Appends one streamed retail vehicle `(cat, entryIdx)` into an existing `inOutScene` (deduplicating
    // materials & bitmaps across vehicles and respecting `maxSceneBytes`).
    bool AppendCategoryVehicleToScene(VehicleArchiveCategory cat,
                                      uint32_t entryIdx,
                                      DpcScene* inOutScene,
                                      CategoryVehicleLod preferredLod = CategoryVehicleLod::Lod1,
                                      uint32_t maxDiffuseDim = 512u,
                                      uint32_t maxAuxTextureDim = 256u,
                                      uint32_t maxSceneBytes = 14u * 1024u * 1024u) const;

    // Streams 1 curated representative retail vehicle from each staged category (BIKE, QUAD, BUGGY, TRUCK,
    // MUSCLE, SUV — optionally prepending `options.optionalBaseVehDpcPath`) within `<= 14 MiB` total mesh +
    // texture bytes into a unified `outScene`, `outCatalog`, and matched `outSpecIndices`.
    bool BuildMultiCategoryShowcaseScene(DpcScene* outScene,
                                         VehicleCatalog* outCatalog,
                                         std::vector<int32_t>* outSpecIndices = nullptr,
                                         const MultiCategoryShowcaseOptions* options = nullptr,
                                         MultiCategoryShowcaseStats* outStats = nullptr) const;

private:
    struct CompactMeshStub
    {
        uint32_t linkId = 0u;
        uint32_t nameCrc = 0u;
        uint32_t objectFlags = 0u;
    };

    struct MeshPoint
    {
        uint32_t meshLinkId = 0u;
        DpcNamedPoint point;
    };
    struct MeshBox
    {
        uint32_t meshLinkId = 0u;
        DpcNamedBox box;
    };

    struct CompactMaterialAnim
    {
        uint32_t animLinkId = 0u;
        uint32_t matLinkId = 0u;
    };

    struct BitmapStub
    {
        uint32_t linkId = 0u;
        uint32_t nameCrc = 0u;
        uint8_t rawHeader28[0x1C] = {};
        bool hasInlineBody = false;
        uint32_t inlineBodyOff = 0u;
        uint32_t inlineUnpSize = 0u;
        uint32_t inlineCmpSize = 0u;
    };

    struct SoundStub
    {
        uint32_t linkId = 0u;
        uint32_t bytes = 0u;
        uint32_t sampleRate = 0u;
        uint16_t flags = 0u;
    };
    struct SoundTable
    {
        uint32_t lodLinkId = 0u;
        uint32_t links[kVehicleSoundTableKeys] = {};
    };

    struct NamedVehicleShape
    {
        uint32_t nameCrc = 0u; // "<VEHICLE>_DYN"
        RetailVehicleGeometry shape;
        float objectRadius = 0.0f; // bounding sphere
        float sphereZ = 0.0f;      // mean of the collision spheres
    };

    struct VehicleFootprint
    {
        uint32_t nameCrc = 0u; // "<VEHICLE>_SKEL"
        float width = 0.0f, length = 0.0f;
    };

    struct CategorySlot
    {
        bool isOpen = false;
        std::string path;
        StreamArchiveFile file;
        StreamIndexTable streamIndex;
        std::vector<CompactMeshStub> meshHeaders;      // Sorted by linkId
        std::vector<MeshPoint> meshPoints;             // Joints of the part meshes, sorted by meshLinkId
        std::vector<MeshBox> meshBoxes;                // Hand and foot targets of the driver
        std::vector<DpcMaterial> materials;            // Sorted by linkId
        std::vector<CompactMaterialAnim> materialAnims;// Sorted by animLinkId
        std::vector<BitmapStub> bitmapStubs;           // Sorted by linkId
        std::vector<IndexedCategoryVehicle> vehicles;
        std::vector<NamedVehicleShape> vehicleShapes;
        std::vector<VehicleFootprint> vehicleFootprints;
        std::vector<SoundStub> sounds;                 // Sorted by linkId
        std::vector<SoundTable> soundTables;           // Of `vehicles` only
    };

    static const CompactMeshStub* FindMeshStub(const CategorySlot& slot, uint32_t linkId);
    static const DpcMaterial* FindSlotMaterial(const CategorySlot& slot, uint32_t linkId);
    static uint32_t ResolveSlotMaterialAnim(const CategorySlot& slot, uint32_t linkOrAnimId);
    static const BitmapStub* FindSlotBitmapStub(const CategorySlot& slot, uint32_t linkId);

    bool IndexArchiveIntoSlot(CategorySlot* slot,
                              VehicleArchiveCategory catTag,
                              uint32_t catIdxTag,
                              const char* dpcPath) const;
    bool AppendSlotVehicleToScene(const CategorySlot& slot,
                                  uint32_t slotTag,
                                  uint32_t entryIdx,
                                  DpcScene* inOutScene,
                                  CategoryVehicleLod preferredLod,
                                  uint32_t maxDiffuseDim,
                                  uint32_t maxAuxTextureDim,
                                  uint32_t maxSceneBytes,
                                  uint32_t* outLodLinkId = nullptr,
                                  uint32_t livery = 0u) const;
    static std::vector<DpcNamedPoint> SlotMeshPoints(const CategorySlot& slot, uint32_t meshLinkId);
    static uint32_t FindLiveryBitmap(const CategorySlot& slot, const DpcScene& resident,
                                     const IndexedCategoryVehicle& veh, uint32_t livery);

    bool FetchSlotMesh(const CategorySlot& slot, uint32_t meshLinkId, DpcMesh* outMesh) const;
    bool FetchSlotBitmap(const CategorySlot& slot, uint32_t bmpLinkId, uint32_t maxDim, DpcBitmap* outBmp) const;

    CategorySlot slots_[kVehicleArchiveCategoryCount];
    CategorySlot bonusSlot_;
    std::string trafficDpcPath_;
    const VehicleSpecDatabase* specDb_ = nullptr;
    const SharedArchiveCatalog* sharedCat_ = nullptr;
};

// Computes total in-memory geometry (VBs + IBs + CPU points) and loaded bitmap pixel bytes in `scene`.
void ComputeDpcSceneMemoryFootprint(const DpcScene& scene,
                                    uint32_t* outMeshBytes,
                                    uint32_t* outBitmapBytes,
                                    uint32_t* outTotalBytes = nullptr);

// Losslessly trims top mip levels of a mipmapped 2D non-DDS DpcBitmap until `width <= maxDim && height <= maxDim`
// (or only 1 mip remains), updating `rawHeader28` so `bitmap::PlanTexture` validates cleanly.
bool TrimDpcBitmapToMaxDimension(DpcBitmap* bmp, uint32_t maxDim);

#ifdef __vita__
struct SharedEnvCubemap;

struct GxmPlayerVehicleSlot
{
    DpcScene scene;         // Retains lightweight Skel_Z / Skin_Z / Lod_Z metadata after GPU upload
    VehicleCatalog catalog; // catalog.vehicles[0] = active articulated hero LOD1 player vehicle
    GxmUploadedScene gpu;
    uint32_t loadedGlobalIdx = 0xFFFFFFFFu;
    uint32_t loadedLivery = 0u;
    int32_t specIndex = -1;
    uint32_t handleBase = kDefaultPlayerVehicleHandleBase;
    bool coarseShadow = false; // casts with fewer triangles (coarse_shadow.h); stays set when the vehicle changes

    // The dents of the vehicle, as a second vertex stream of its own (freed with `gpu`). Two buffers: one is drawn, the other gets the
    // next dents once no picture on its way can still read it.
    VehicleDents dents;
    VertexBuffer* dentBuffers[2] = {};
    uint32_t dentShown = 0u;    // which of them is drawn
    uint32_t dentPictures = 0u; // drawn with it
    bool dentsToWrite = false;
    EngineMeshStreams dentStreams;
    std::vector<EngineMesh> dentMeshes; // by submesh, stream0 only where the mesh can be dented
    VehicleLoose loose;                 // the state of rig.loose
};

// Works out the dents of the vehicle of `slot`, whose hull box is given in the chassis. Touches no buffer: the game steps run beside the submit
// thread. WritePlayerVehicleDents brings them into the picture: once a picture, after FinishSubmit.
void ShowPlayerVehicleDamage(GxmPlayerVehicleSlot* slot, const float (&damage)[kDamageParts], const Vec3f& bodyCenter,
                             const Vec3f& bodyHalf);
void WritePlayerVehicleDents(GxmPlayerVehicleSlot* slot);

bool ActivatePlayerVehicleOnGxm(Renderer* r,
                                const MultiCategoryVehicleBank& bank,
                                uint32_t globalIdx,
                                GxmPlayerVehicleSlot* slot,
                                const SharedEnvCubemap* envCube = nullptr,
                                uint32_t livery = 0u);

void ReleasePlayerVehicleSlot(Renderer* r, GxmPlayerVehicleSlot* slot);

// The part of ActivatePlayerVehicleOnGxm after reading: from slot->scene and slot->catalog to buffers and textures (those that
// UploadSceneBitmaps has not made yet), with the stream for dents; the read data is freed. False: release the slot.
bool UploadVehicleSlot(Renderer* r, GxmPlayerVehicleSlot* slot, const SharedEnvCubemap* envCube);

// EnqueueVehicleDraws for the vehicle of `slot`.
bool EnqueuePlayerVehicleSlotDraws(Renderer* r,
                                   const GxmPlayerVehicleSlot& slot,
                                   const VehicleState& physState,
                                   const EngineMaterial* fallbackMat = nullptr,
                                   uint32_t* outSubmeshesDrawn = nullptr,
                                   uint32_t paintIndex = 0u,
                                   bool receiveShadows = false,
                                   bool shadowCasterPass = false);
#endif

// ---------------------------------------------------------------------------------------------------------
// 3. DATAS/SHARED.DPC Environment Cubemap (0xD971E273) Reflections (sGlobalCube & sEnvmap)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kSharedEnvCubemapLinkId = 0xD971E273u;
constexpr uint32_t kSharedEnvCubemapHandle = 0x0F700030u;

struct SharedEnvCubemap
{
    bool loaded = false;
    uint32_t linkId = 0u;
    uint32_t handle = kSharedEnvCubemapHandle;
    DpcBitmap bitmap;

    bool planValid = false;
    bool planIsCube = false;
    uint32_t plannedFaceWidth = 0u;
    uint32_t plannedFaceHeight = 0u;
    uint32_t plannedMipCount = 0u;
    uint32_t plannedSourceBytes = 0u;

    alignas(16) uint8_t engineBitmapRec[0x34] = {};
#ifdef __vita__
    uint16_t gxmTextureSlot = 0xFFFFu;
#endif
};

// Validates a `DpcBitmap` as a 6-face GXM-compatible cubemap (`kind == 2`), populating `EngineBitmap`
// fields in `out->engineBitmapRec` and running `bitmap::PlanTexture`.
bool ValidateAndBuildEnvCubemapRecord(const DpcBitmap& cubemapBmp,
                                      SharedEnvCubemap* out,
                                      uint32_t handle = kSharedEnvCubemapHandle);

// Fetches `preferredLinkId` (`0xD971E273` `256x256` 6-face DXT1 cubemap, falling back to the first `kind == 2`
// cubemap in `catalog` if absent), validates its texture plan, builds `out->engineBitmapRec`, registers its
// handle for `ResolveSharedEnvCubemapHandle`, and under `__vita__` pre-warms its GXM cube texture slot when `r != nullptr`.
bool LoadSharedEnvCubemap(const SharedArchiveCatalog& catalog,
                          SharedEnvCubemap* out,
                          Renderer* r = nullptr,
                          uint32_t preferredLinkId = kSharedEnvCubemapLinkId,
                          uint32_t handle = kSharedEnvCubemapHandle);

void* ResolveSharedEnvCubemapHandle(uint32_t handle);

void ReleaseSharedEnvCubemap(Renderer* r, SharedEnvCubemap* envCube);

#ifdef __vita__
// Binds `envCube->engineBitmapRec` into `item->setSpecialBitmap(5, ...)` (`sGlobalCube`, defaulting to `CurrentQueueItem()`).
bool ApplySharedEnvCubemapToQueueItem(SharedEnvCubemap* envCube, QueueItem* item = nullptr);

// Patches unbound `sEnvmap` (`EngineMaterial + 0xA0`, slot 1) on vehicle/pilot materials in `gpuScene` that use
// environment reflection parameters (`+0x8C` / `+0x90`, or all eligible materials when `forceAllEligible == true`)
// whenever `gameshader::SelectTechnique` accepts the updated `materialBits`. Returns patched material count.
uint32_t PatchSceneMaterialsWithEnvCubemap(const DpcScene& scene,
                                           GxmUploadedScene* gpuScene,
                                           const SharedEnvCubemap& envCube,
                                           bool forceAllEligible = false);
#endif

} // namespace fuelgx
