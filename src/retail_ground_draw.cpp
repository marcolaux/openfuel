#ifdef __vita__
#include "fuelgx/headlights.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#endif
#include "fuelgx/retail_ground_draw.h"

#ifdef __vita__

#include <string.h>

#include <algorithm>
#include <new>
#include <unordered_map>

#include <psp2/gxm.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "arena_check.h"
#include "bitmap_adapt.h"
#include "fuelgx/car_occlusion.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"
#include "fuelgx/great_walls.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/retail_light.h"
#include "fuelgx/thread_priority.h"
#include "fuelgx/tunable.h"
#include "fuelgx/world_terrain.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"
#include "rebase_indices.h"
#include "retail_ground.h"
#include "retail_ground_horizon.h"
#include "retail_ground_lake.h"
#include "retail_ground_pool.h"

namespace fuelgx
{

using namespace retail_ground;

namespace
{

// Before tiles that a picture may still show are given up.
void FinishGpu()
{
    const load_turn::Hold turn("GPU finish");
    sceGxmFinish(gxm::g_tt.ctx);
}

constexpr uint32_t kHandleBase = 0x53000000u;
constexpr uint32_t kMaterialRecordBytes = 0xC4u;
constexpr uint16_t kShaderGround = 0x22u;
constexpr int kGroundDecl = 13; // GroundVertex_Z::GetDecl()
constexpr uint32_t kBitmapSlots = 40u;

constexpr uint32_t kDrawVertices = 65535u; // what the 16-bit indices of a draw reach from its base vertex
constexpr uint32_t kVertices = 6u * kDrawVertices;
constexpr uint8_t kAnyBitmap = 0xFFu; // the texture has no weight
constexpr uint32_t kIndexBuffers = FUELGX_DISPLAY_BUFFERS + 1u;
constexpr uint32_t kIndicesPerFrame = 768u * 1024u; // main view, shadow slices and the headlights' pass
constexpr uint32_t kMaxBatches = 512u;

constexpr uint32_t kWorkers = 3u; // as many cores as a game has; they are idle most of the time
constexpr uint32_t kJobs = 8u;
constexpr uint32_t kCommitsPerFrame = 4u;
constexpr uint32_t kKeepFrames = 60u;       // unused tiles stay for a turn of the way
constexpr uint32_t kMinPartTriangles = 16u; // see GroundTileBuilder::SetMinPartTriangles
constexpr float kFarDistance = 50200.0f;    // far plane of the retail camera
// The reflection cube has 128 pixels for 90 degrees and is seen blurred or in small pieces: far fewer triangles do.
constexpr float kCubeSplit = 0.125f; // see TileSelection::Run
constexpr float kJumpMeters = 300.0f;
// The 768 m tiles are by far the most expensive: their few points spread over the roads and places of a square
// kilometre. After a jump the next coarser ones, which show the bare landscape, stand in for them.
constexpr uint32_t kSlowLevel = 5u;

tune::Tunable gGround1Bump("ground1bump", 0); // > 0: metres beyond which ground uses 1 bump map instead of 3
tune::Tunable gGroundNoBump("groundnobump", 0); // > 0: metres beyond which ground uses 0 bump maps (geometric normal)
tune::Tunable gGroundLod("groundlod", 0); // 0 = retail, 1..3 = min tile level (48/96/192 m) + tighter 1.6 split
tune::Tunable gGroundSplit("groundsplit", 100); // percent of ground quadtree split distance (40..150), crisp foreground
tune::Tunable gGroundFade("groundfade", 100); // percent of the length of the band in which a tile changes to the next level (10..100)
// 1 = blocks with rock keep the near materials up to the end of the 96 m tiles, see retail_ground::SteepTile
tune::Tunable gGroundRock("groundrock", 0);
tune::Tunable gFarView("farview", 0); // > 0: metres max ground/water horizon reach (0 = retail 50200 m)
tune::Tunable gGroundStrips("groundstrips", 0); // 1: triangles in strips of 3 cells, not 6; read when the ground starts
// Pieces per side of a block of 6 x 6 cells when the ground looks for what hills hide: 1 = the block as a whole, 3 (GroundHorizon)
tune::Tunable gHillPieces("hillpieces", 1);
// Walls down from the sides of tiles towards tiles of another size in front, against the gaps between them (GroundTile::edges): 1 = on,
// 2 = the new tiles have them, but they are not drawn (for flip). A change from or to 0 reaches the tiles generated after it.
tune::Tunable gGroundEdges("groundedges", 1);
// How the tiles are found (TileStore::lookup): 1 = in a table without a division, 0 = in the map, 2 = both, a difference is a line
// "FAIL groundfind", 3 = as 2 with a wrong answer.
tune::Tunable gGroundFind("groundfind", 1);
tune::Tunable gCubeDetail("cubedetail", 100); // percent of cube ground split factor (0 = sky dome only in cube)

struct Entry : StoredTile
{
    float minY = 0.0f, maxY = 0.0f;
    bool layered = false;
    uint32_t steep = 0u; // GroundTile::steep
    float blockMinY[kBlockCount], blockMaxY[kBlockCount];
    BlockPieces pieces[kBlockCount];
    struct PartMeta
    {
        uint8_t material;
        uint8_t bitmap[3];
    };
    bool wet = false; // some of `lake` has water
    BlockLake lake[kBlockCount];
    LakeTops tops;          // of `lake` with the sheet whose serial is `topsOf`
    uint32_t topsOf = 0u;
    std::vector<GroundPart> parts;
    std::vector<PartMeta> partMeta;
    std::vector<uint16_t> indices; // of the parts that do not have all triangles
    std::vector<uint16_t> edges;   // the same of GroundTile::edges
    bool hasEdges = false;
    uint32_t openSides = 0u; // of a tile of the view: sides without a neighbour of the same size, as in BlockSides
    std::vector<uint16_t> lattice; // GroundTile::lattice unless it is the one of a full grid
    // Every 4th, 2nd or each lattice point (4 m apart at the least), heightLow + height * heightStep, for SampleHeights
    std::vector<uint16_t> heights;
    float heightLow = 0.0f, heightStep = 0.0f;
    int32_t HeightStride() const { return key.level == 0u ? 4 : key.level == 1u ? 2 : 1; }
};

bool WriteVertices(VertexBuffer* buffer, uint32_t first, const std::vector<GroundVertex>& vertices)
{
    const uint32_t bytes = static_cast<uint32_t>(vertices.size() * sizeof(GroundVertex));
    return gxm::WriteUnusedVertices(buffer, first * static_cast<uint32_t>(sizeof(GroundVertex)), vertices.data(), bytes, kGroundDecl);
}

enum class BoxView { Outside, Partly, Inside };

BoxView ViewOfBox(const WorldCullView& view, const Vec3f& lo, const Vec3f& hi)
{
    BoxView result = BoxView::Inside;
    for (const Vec4f& p : view.planes)
    {
        const float farthest = p.x * (p.x > 0.0f ? hi.x : lo.x) + p.y * (p.y > 0.0f ? hi.y : lo.y) +
                               p.z * (p.z > 0.0f ? hi.z : lo.z) + p.w;
        if (farthest < 0.0f)
            return BoxView::Outside;
        const float nearest = p.x * (p.x > 0.0f ? lo.x : hi.x) + p.y * (p.y > 0.0f ? lo.y : hi.y) +
                              p.z * (p.z > 0.0f ? lo.z : hi.z) + p.w;
        if (nearest < 0.0f)
            result = BoxView::Partly;
    }
    return result;
}

uint32_t SwapRedBlue(uint32_t c) { return (c & 0xFF00FF00u) | ((c & 0xFFu) << 16) | ((c >> 16) & 0xFFu); }

} // namespace

struct RetailGroundRenderer::Impl
{
    enum JobState : uint32_t { kIdle, kQueued, kBuilding, kDone };
    struct Job
    {
        uint32_t state = kIdle; // atomic; the worker owns the rest from kBuilding to kDone
        TileKey key;
        bool edges = false; // GroundTileBuilder::SetEdges
        uint32_t order = 0; // the oldest is built first
        GroundTile tile;
        uint32_t micros = 0;
    };
    struct Worker
    {
        Impl* owner = nullptr;
        SceUID thread = -1;
        std::unique_ptr<GroundTileBuilder> builder;
    };
    struct Batch
    {
        uint32_t firstVertex, endVertex; // at most kDrawVertices
        uint8_t bitmap[3];
        uint8_t material;
        bool blended;
        bool underCar; // touches the occlusion box of the player's car
        uint8_t zone;  // 0: near shadows, 1: completely beyond their range, the shader without shadows, 2: reads slice 1 (farslice)
        bool dark;     // headcull: outside the headlight beam, drawn with the day program at night
        bool distant;  // beyond kHeadlightNear of the lamps: no relief in their light
        uint8_t tier;  // 0 = full 3-bump, 1 = 1-bump, 2 = 0-bump
        uint32_t indices, cursor;
        float distance;
    };
    struct Ref
    {
        const uint16_t* indices;
        uint32_t count;
        uint32_t firstVertex;
        uint16_t batch;
    };

    struct Caster
    {
        const Entry* tile;
        uint8_t step, bx, bz;
    };
    struct CasterDraw
    {
        uint32_t firstVertex, indices, cursor;
    };

    Renderer* renderer = nullptr;
    std::shared_ptr<const GroundWorld> world;
    GxmUploadedScene textures; // records only, the pixels are on the GPU
    uint8_t bitmapOfSlot[kBitmapSlots] = {};
    std::unordered_map<uint32_t, uint8_t> materialOfDecal; // material 0 has no texture

    VertexBuffer* vertices = nullptr;
    TileStore<Entry> store;
    std::vector<uint16_t> fullGrid; // indices of a part with all triangles, the same in every tile
    uint16_t fullGridEnd[kBlockCount] = {};
    std::vector<uint16_t> fullEdges;
    std::vector<uint16_t> fullLattice;

    IndexBuffer* indexBuffer[kIndexBuffers] = {};
    uint32_t indicesUsed = 0;
    EngineMesh meshes[kIndexBuffers][kMaxBatches];
    uint32_t meshesUsed = 0;
    struct Visible
    {
        const Entry* tile;
        uint32_t blocks; // bit set
    };
    std::vector<Visible> visible;
    std::vector<HorizonBlock> horizonBlocks;
    uint32_t behindWalls = 0u; // blocks FindVisible left out for them
    GroundHorizon horizon;
    const LakeSheet* lake = nullptr; // SetLake
    LakeBeds lakeBeds;
    std::vector<const LakeCells*> lakeNear;
    std::vector<Batch> batches;
    static constexpr uint32_t kBatchHashBuckets = 64u;
    int16_t batchHead[kBatchHashBuckets] = {};
    int16_t batchNext[kMaxBatches] = {};
    std::vector<Ref> refs;
    std::vector<Caster> casters;
    std::vector<CasterDraw> casterDraws;
    // Prepared per-frame state for worker-thread culling/index generation.
    WorldCullView prepMainView = {};
    WorldCullView prepShadowViews[4] = {};
    uint32_t prepShadowMask = 0u;
    uint16_t* prepOut = nullptr;
    uint32_t prepNewIndicesUsed = 0u;
    uint32_t prepDropped = 0u;
    bool prepLocked = false;
    bool prepMainReady = false;
    std::vector<CasterDraw> prepShadowDraws[4];
    uint32_t prepShadowTriangles[4] = {};

    uint32_t groundLod = 0;
    uint32_t groundSplit = 100u;
    uint32_t groundFade = 100u;
    float farDistance = kFarDistance;
    bool placed = false;
    bool fillNow = false;
    bool cubeWanted = true;
    Vec3f eye = {0.0f, 0.0f, 0.0f};
    float velocityX = 0.0f, velocityZ = 0.0f;
    uint64_t lastUpdate = 0;
    std::vector<Entry*> nowDrawn; // resolved once in Select
    std::vector<Entry*> cubeDrawn; // resolved once in Select / SelectCube
    GroundDrawStats stats;
    uint32_t heightsSerial = 0;

    Job jobs[kJobs];
    uint32_t dispatched = 0;
    Worker workers[kWorkers];
    SceUID wake = -1, done = -1;
    WorkerPriority priority;
    bool quit = false;

    bool LoadTextures(const WorldTerrain& terrain, const SharedArchiveCatalog& catalog);
    bool StartWorkers(CanopyLightFn canopyLight, void* canopyUser);
    void StopWorkers();
    static int WorkerMain(SceSize size, void* arg);
    bool Commit(Job* job, bool gpuIdle); // false while the tile waits for room
    void Select();
    void SelectCube();
    bool ReadyToShow(); // after a jump; replaces requests that can wait
    void Dispatch();
    void FindVisible(const WorldCullView& view, const std::vector<Entry*>& from, bool hiddenByGround);
    void LeaveLakeBeds(const WorldCullView& view, const std::vector<Entry*>& from);
    bool SightReaches(const Vec3f& eye, float x, float y, float z, float height) const;
    // false: no room for it in this frame. With `lightView`: what EnqueueLit draws.
    bool Enqueue(const WorldCullView& view, const TargetDescriptor* cubeFace, const WorldCullView* lightView = nullptr,
                 float lightRange = 0.0f);
    void CommitMainBatches(const WorldCullView& view, const TargetDescriptor* cubeFace);
    void CommitShadowDraws(const WorldCullView& view, const std::vector<CasterDraw>& draws, uint32_t shadowTris);
    void BuildShadowSlice(const WorldCullView& view, uint32_t slice, uint16_t* indices, uint32_t* cursorInOut,
                          uint32_t* meshesInOut, std::vector<CasterDraw>* outDraws, uint32_t* outTris,
                          uint32_t* outDropped);
    void Gather(const Entry& t, uint32_t blocks, const WorldCullView& view, bool baseOnly);
    uint16_t BatchOf(const Entry& t, const Entry::PartMeta& meta, bool blended, bool underCar, uint8_t zone, bool dark, bool distant,
                     uint8_t tier, float distance);
    EngineMesh& NextMesh(uint32_t firstVertex, uint32_t firstIndex, uint32_t indexCount)
    {
        const uint32_t slot = store.frame % kIndexBuffers;
        EngineMesh& mesh = meshes[slot][meshesUsed++];
        mesh = EngineMesh();
        mesh.stream0 = vertices;
        mesh.baseVertexIndex = static_cast<int32_t>(firstVertex);
        mesh.indices = indexBuffer[slot];
        mesh.primType = PrimitiveTriangleList;
        mesh.shaderId = kShaderGround;
        mesh.numVertices = kDrawVertices;
        mesh.startIndex = firstIndex;
        mesh.primCount = indexCount / 3u;
        mesh.stride = static_cast<uint16_t>(sizeof(GroundVertex));
        NoteArenaDraw(&watch, store.frame, mesh);
        return mesh;
    }
    ArenaWatch<kIndexBuffers> watch;

    // What is new since the last Update
    struct Changes
    {
        uint32_t lod, split, fade;
        float farDistance;
        bool jumped, lodChanged, farGrew;
    };
    Changes ChangesAt(const Vec3f& to) const
    {
        Changes c;
        c.lod = static_cast<uint32_t>(std::min(std::max(gGroundLod.get(), 0), 3));
        c.split = static_cast<uint32_t>(std::min(std::max(gGroundSplit.get(), 40), 150));
        c.fade = static_cast<uint32_t>(std::min(std::max(gGroundFade.get(), 10), 100));
        c.farDistance = GroundFarDistance(gFarView.get());
        const float dx = to.x - eye.x, dz = to.z - eye.z;
        c.jumped = !placed || dx * dx + dz * dz > kJumpMeters * kJumpMeters;
        c.lodChanged = c.lod != groundLod || c.split != groundSplit || c.fade != groundFade;
        c.farGrew = placed && c.farDistance > farDistance + 1.0f;
        return c;
    }
};

RetailGroundRenderer::RetailGroundRenderer() = default;
RetailGroundRenderer::~RetailGroundRenderer() { Release(); }

bool RetailGroundRenderer::Ready() const { return impl_ != nullptr; }

uint32_t RetailGroundRenderer::HeightsSerial() const { return impl_ ? impl_->heightsSerial : 0u; }

void RetailGroundRenderer::SampleHeights(float x, float z, float cell, int32_t side, int32_t rows, float* out) const
{
    if (!impl_)
        return;
    for (const Entry* t : impl_->nowDrawn)
    {
        if (!t || t->heights.empty())
            continue;
        const float size = t->key.Size();
        const float x0 = static_cast<float>(t->key.x) * size, z0 = static_cast<float>(t->key.z) * size;
        const int32_t i0 = std::max(static_cast<int32_t>(ceilf((x0 - x) / cell)), 0);
        const int32_t j0 = std::max(static_cast<int32_t>(ceilf((z0 - z) / cell)), 0);
        const int32_t i1 = std::min(static_cast<int32_t>(floorf((x0 + size - x) / cell)), side - 1);
        const int32_t j1 = std::min(static_cast<int32_t>(floorf((z0 + size - z) / cell)), rows - 1);
        if (i0 > i1 || j0 > j1)
            continue;
        const int32_t cells = kTileCells / t->HeightStride(), points = cells + 1;
        // The lattice begins at the edge with the highest x and z.
        const float scale = static_cast<float>(cells) / size, most = static_cast<float>(cells) - 0.001f;
        for (int32_t j = j0; j <= j1; ++j)
        {
            const float v = std::min(std::max((z0 + size - z - static_cast<float>(j) * cell) * scale, 0.0f), most);
            const int32_t row = static_cast<int32_t>(v);
            const float fv = v - static_cast<float>(row);
            const uint16_t* h = t->heights.data() + row * points;
            float* to = out + j * side;
            for (int32_t i = i0; i <= i1; ++i)
            {
                const float u = std::min(std::max((x0 + size - x - static_cast<float>(i) * cell) * scale, 0.0f), most);
                const int32_t column = static_cast<int32_t>(u);
                const float fu = u - static_cast<float>(column);
                const uint16_t *a = h + column, *b = a + points;
                const float near = static_cast<float>(a[0]) + fu * (static_cast<float>(a[1]) - static_cast<float>(a[0]));
                const float next = static_cast<float>(b[0]) + fu * (static_cast<float>(b[1]) - static_cast<float>(b[0]));
                to[i] = t->heightLow + t->heightStep * (near + fv * (next - near));
            }
        }
    }
}

const GroundDrawStats& RetailGroundRenderer::Stats() const
{
    static const GroundDrawStats kNone;
    return impl_ ? impl_->stats : kNone;
}

float RetailFarViewDistance() { return GroundFarDistance(gFarView.get()); }

// ---------------------------------------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------------------------------------

bool RetailGroundRenderer::Impl::LoadTextures(const WorldTerrain& terrain, const SharedArchiveCatalog& catalog)
{
    const GenWorldInfo& gen = terrain.genWorld;
    if (gen.sharedBitmapLinkIds.size() < kBitmapSlots)
        return false;
    std::vector<uint32_t> links;
    const auto recordOf = [&links](uint32_t link) {
        size_t i = 0;
        while (i < links.size() && links[i] != link)
            ++i;
        if (i == links.size())
            links.push_back(link);
        return static_cast<uint8_t>(i);
    };
    for (uint32_t slot = 0; slot < kBitmapSlots; ++slot)
        bitmapOfSlot[slot] = recordOf(gen.sharedBitmapLinkIds[slot]);

    std::vector<DpcMaterial> materials(1u);
    std::vector<uint8_t> diffuse(1u);
    for (uint32_t type = 0; type < kRoadTypeCount; ++type)
    {
        const RoadTypeParams& road = RoadType(type);
        for (const uint16_t decal : {road.decalId, road.decalIdWorn})
        {
            if (decal >= gen.materialLinkIds.size() || materialOfDecal.count(decal) != 0u)
                continue;
            DpcMaterial m;
            if (!catalog.FindMaterialByLinkId(gen.materialLinkIds[decal], &m) || m.textureLinkIds[0] == 0u)
            {
                FUELGX_LOG("ground: material %u (%08X) not found\n", static_cast<unsigned>(decal),
                           static_cast<unsigned>(gen.materialLinkIds[decal]));
                continue;
            }
            materialOfDecal[decal] = static_cast<uint8_t>(materials.size());
            diffuse.push_back(recordOf(m.textureLinkIds[0]));
            materials.push_back(m);
        }
    }

    textures.handleBase = kHandleBase;
    textures.bitmapLinkIds = links;
    textures.bitmapStorage.assign(links.size() * bitmap::kRecordBytes, 0u);
    textures.materialStorage.assign(materials.size() * kMaterialRecordBytes, 0u);
    const int16_t noSlot = -1;
    for (size_t i = 0; i < links.size(); ++i)
        memcpy(textures.bitmapStorage.data() + i * bitmap::kRecordBytes + bitmap::kOffSlot, &noSlot, 2u);
    uint32_t bytes = 0;
    for (size_t i = 0; i < links.size(); ++i)
    {
        DpcBitmap b;
        if (!catalog.FetchBitmapByLinkId(links[i], &b) || b.pixels.empty())
        {
            FUELGX_LOG("ground: bitmap %08X not found\n", static_cast<unsigned>(links[i]));
            return false;
        }
        bytes += static_cast<uint32_t>(b.pixels.size());
        uint8_t* rec = textures.bitmapStorage.data() + i * bitmap::kRecordBytes;
        const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b.pixels.data()));
        memcpy(rec + bitmap::kOffNameHash, &b.nameCrc, 4u);
        memcpy(rec + bitmap::kOffData, &data, 4u);
        memcpy(rec + bitmap::kOffKind, b.rawHeader28, sizeof(b.rawHeader28));
        // Creates the GPU copy now, the pixels go away with `b`.
        if (gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(rec), nullptr) == kNoTextureSlot)
            return false;
        const uint32_t gone = 0u;
        memcpy(rec + bitmap::kOffData, &gone, 4u);
    }
    for (size_t i = 0; i < materials.size(); ++i)
    {
        uint8_t* mat = textures.materialStorage.data() + i * kMaterialRecordBytes;
        const uint16_t diffuseOnly = 1u;
        memcpy(mat + 0x44u, &diffuseOnly, 2u);
        if (i == 0u)
            continue;
        const uint32_t handle = kHandleBase + diffuse[i];
        memcpy(mat + 0x04u, &materials[i].nameCrc, 4u);
        memcpy(mat + bitmap::kMatOffTextureHandle0, &handle, 4u);
        const uint32_t address = materials[i].flags & (bitmap::kMatFlagClampU | bitmap::kMatFlagClampV |
                                                       bitmap::kMatFlagBorderU | bitmap::kMatFlagBorderV);
        memcpy(mat + bitmap::kMatOffFlags, &address, 4u);
    }
    RegisterUploadedSceneHandles(&textures);
    FUELGX_LOG("ground: %u bitmaps (%u KiB), %u decal materials\n", static_cast<unsigned>(links.size()),
               static_cast<unsigned>(bytes / 1024u), static_cast<unsigned>(materials.size() - 1u));
    return true;
}

bool RetailGroundRenderer::Init(Renderer* r, const WorldTerrain& terrain, const SharedArchiveCatalog& catalog,
                                CanopyLightFn canopyLight, void* canopyUser)
{
    Release();
    if (!terrain.ground)
        return false;
    impl_.reset(new (std::nothrow) Impl());
    if (!impl_)
        return false;
    Impl& s = *impl_;
    s.renderer = r;
    s.world = terrain.ground->World();
    bool ok = s.LoadTextures(terrain, catalog);
    s.vertices = ok ? r->CreateVertexBuffer(kVertices * sizeof(GroundVertex),
                                            BufferPoolManaged | BufferDynamic | BufferWriteOnly)
                    : nullptr;
    gxm::MarkVertexBufferD3dColorSwapped(s.vertices, kGroundDecl); // as in VertexArena::Create: no tile takes a lock
    ok = ok && s.vertices;
    s.store.ranges.Reset(kVertices, FUELGX_DISPLAY_BUFFERS);
    for (IndexBuffer*& ib : s.indexBuffer)
    {
        ib = ok ? r->CreateIndexBuffer(kIndicesPerFrame, BufferPoolManaged | BufferDynamic | BufferWriteOnly) : nullptr;
        ok = ok && ib;
    }
    if (!ok || !s.StartWorkers(canopyLight, canopyUser))
    {
        FUELGX_LOG("ground: initialisation failed\n");
        Release();
        return false;
    }
    return true;
}

void RetailGroundRenderer::Release()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    s.StopWorkers();
    if (s.vertices)
        s.renderer->DestroyVertexBuffer(s.vertices);
    for (IndexBuffer* ib : s.indexBuffer)
        if (ib)
            s.renderer->DestroyIndexBuffer(ib);
    ReleaseUploadedScene(s.renderer, &s.textures);
    impl_.reset();
}

// ---------------------------------------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------------------------------------

int RetailGroundRenderer::Impl::WorkerMain(SceSize, void* arg)
{
    Worker& worker = **static_cast<Worker**>(arg);
    Impl& s = *worker.owner;
    while (sceKernelWaitSema(s.wake, 1, nullptr) >= 0 && !__atomic_load_n(&s.quit, __ATOMIC_ACQUIRE))
    {
        for (;;)
        {
            Job* oldest = nullptr;
            uint32_t oldestOrder = 0u;
            for (Job& job : s.jobs)
            {
                if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kQueued)
                    continue;
                const uint32_t order = __atomic_load_n(&job.order, __ATOMIC_RELAXED);
                if (oldest != nullptr && static_cast<int32_t>(order - oldestOrder) >= 0)
                    continue;
                oldest = &job;
                oldestOrder = order;
            }
            if (oldest == nullptr)
                break;
            Job& job = *oldest;
            uint32_t expected = kQueued;
            if (!__atomic_compare_exchange_n(&job.state, &expected, static_cast<uint32_t>(kBuilding), false, __ATOMIC_ACQUIRE,
                                             __ATOMIC_RELAXED))
                continue; // another thread took it
            const uint64_t start = sceKernelGetProcessTimeWide();
            worker.builder->SetEdges(job.edges);
            worker.builder->Build(job.key, &job.tile);
            for (GroundVertex& v : job.tile.vertices)
            {
                v.normal0 = SwapRedBlue(v.normal0);
                v.normal1 = SwapRedBlue(v.normal1);
                v.color0 = SwapRedBlue(v.color0);
                v.color1 = SwapRedBlue(v.color1);
            }
            job.micros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
            __atomic_store_n(&job.state, static_cast<uint32_t>(kDone), __ATOMIC_RELEASE);
            sceKernelSignalSema(s.done, 1);
            break;
        }
    }
    return 0;
}

bool RetailGroundRenderer::Impl::StartWorkers(CanopyLightFn canopyLight, void* canopyUser)
{
    wake = sceKernelCreateSema("fuelgx_ground_wake", 0, 0, kJobs + kWorkers, nullptr);
    done = sceKernelCreateSema("fuelgx_ground_done", 0, 0, kJobs + kWorkers, nullptr);
    if (wake < 0 || done < 0)
        return false;
    priority = WorkerPriority(fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 6);
    for (Worker& w : workers)
    {
        w.owner = this;
        w.builder.reset(new (std::nothrow) GroundTileBuilder(world.get()));
        if (!w.builder)
            return false;
        w.builder->SetCanopyLight(canopyLight, canopyUser);
        w.builder->SetMinPartTriangles(kMinPartTriangles);
        w.builder->SetNarrowStrips(gGroundStrips.get() > 0);
        // Below the game and the audio, on any core that is free.
        w.thread = sceKernelCreateThread("fuelgx_ground", WorkerMain, priority.Usual(), 256 * 1024, 0, 0, nullptr);
        fuelgx::perf::PlaceWorker(w.thread, "ground");
        Worker* self = &w;
        if (w.thread < 0 || sceKernelStartThread(w.thread, sizeof(self), &self) < 0)
            return false;
    }
    return true;
}

void RetailGroundRenderer::Impl::StopWorkers()
{
    __atomic_store_n(&quit, true, __ATOMIC_RELEASE);
    if (wake >= 0)
        sceKernelSignalSema(wake, kWorkers);
    for (Worker& w : workers)
    {
        if (w.thread < 0)
            continue;
        sceKernelWaitThreadEnd(w.thread, nullptr, nullptr);
        sceKernelDeleteThread(w.thread);
        w.thread = -1;
    }
    if (wake >= 0)
        sceKernelDeleteSema(wake);
    if (done >= 0)
        sceKernelDeleteSema(done);
    wake = done = -1;
}

bool RetailGroundRenderer::Impl::Commit(Job* job, bool gpuIdle)
{
    const GroundTile& built = job->tile;
    const TileUse use = store.UseOf(built.key);
    if (store.Find(built.key) != nullptr)
        return true;
    uint32_t first = 0u;
    const uint32_t count = static_cast<uint32_t>(built.vertices.size());
    const TileStore<Entry>::Room room = store.Place(built.key, count, use, gpuIdle, &first);
    if (room == TileStore<Entry>::Room::Later)
    {
        ++stats.waiting;
        return false;
    }
    if (room == TileStore<Entry>::Room::No)
    {
        ++stats.dropped;
        return true;
    }
    if (gpuIdle)
        watch.Idle();
    CheckArenaWrite(&watch, "ground", store.frame, vertices, first, count);
    std::unique_ptr<Entry> t(new (std::nothrow) Entry());
    if (!t || !WriteVertices(vertices, first, built.vertices))
    {
        store.ranges.Free(first, count, store.frame);
        return true;
    }
    t->key = built.key;
    t->firstVertex = first;
    t->vertexCount = count;
    memcpy(t->blockMinY, built.blockMinY, sizeof(t->blockMinY));
    memcpy(t->blockMaxY, built.blockMaxY, sizeof(t->blockMaxY));
    memcpy(t->pieces, built.pieces, sizeof(t->pieces));
    std::copy(built.lake, built.lake + kBlockCount, t->lake);
    t->wet = std::any_of(built.lake, built.lake + kBlockCount, [](const BlockLake& b) { return b.wet != 0u; });
    t->minY = *std::min_element(t->blockMinY, t->blockMinY + kBlockCount);
    t->maxY = *std::max_element(t->blockMaxY, t->blockMaxY + kBlockCount);
    t->parts = built.parts;
    t->partMeta.resize(t->parts.size());
    t->layered = false;
    t->steep = built.steep;
    t->hasEdges = !built.edges.empty();
    for (size_t pi = 0; pi < t->parts.size(); ++pi)
    {
        GroundPart& part = t->parts[pi];
        t->layered |= part.blended;
        Entry::PartMeta& meta = t->partMeta[pi];
        const auto decal = materialOfDecal.find(part.decal);
        meta.material = decal != materialOfDecal.end() ? decal->second : 0u;
        for (int k = 0; k < 3; ++k)
            meta.bitmap[k] = part.layer[k] < kBitmapSlots ? bitmapOfSlot[part.layer[k]] : kAnyBitmap;
        const uint16_t* in = built.indices.data() + part.firstIndex;
        const uint16_t* const wall = built.edges.data() + part.firstEdge;
        const uint32_t walls = part.edgeEnd[4 * kTileBlocks - 1];
        if (part.indexCount == kTileIndices && fullEdges.empty())
            fullEdges.assign(wall, wall + walls);
        part.firstEdge = static_cast<uint32_t>(t->edges.size());
        if (part.indexCount != kTileIndices)
            t->edges.insert(t->edges.end(), wall, wall + walls);
        if (part.indexCount == kTileIndices)
        {
            if (fullGrid.empty())
            {
                fullGrid.assign(in, in + part.indexCount);
                memcpy(fullGridEnd, part.blockEnd, sizeof(fullGridEnd));
            }
            continue;
        }
        part.firstIndex = static_cast<uint32_t>(t->indices.size());
        t->indices.insert(t->indices.end(), in, in + part.indexCount);
    }
    if (t->parts[0].indexCount == kTileIndices && !t->parts[0].blended)
    {
        if (fullLattice.empty())
            fullLattice.assign(built.lattice, built.lattice + kTileVertices);
    }
    else
        t->lattice.assign(built.lattice, built.lattice + kTileVertices);
    const int32_t stride = t->HeightStride();
    float low = INFINITY, high = -INFINITY;
    for (const uint16_t at : built.lattice)
    {
        low = std::min(low, built.vertices[at].pos0[1]);
        high = std::max(high, built.vertices[at].pos0[1]);
    }
    t->heightLow = low;
    t->heightStep = std::max(high - low, 0.01f) / 65535.0f;
    t->heights.reserve(static_cast<size_t>((kTileCells / stride + 1) * (kTileCells / stride + 1)));
    for (int32_t j = 0; j < kTileSide; j += stride)
        for (int32_t i = 0; i < kTileSide; i += stride)
        {
            const float y = built.vertices[built.lattice[j * kTileSide + i]].pos0[1];
            t->heights.push_back(static_cast<uint16_t>((y - low) / t->heightStep + 0.5f));
        }
    ++heightsSerial;
    ++stats.builtTiles;
    stats.buildMicros = std::max(stats.buildMicros, job->micros);
    store.Add(std::move(t), use);
    return true;
}

void RetailGroundRenderer::Impl::Select()
{
    if (store.foundWrong != 0u)
        FUELGX_LOG("FAIL groundfind: %u tiles found wrong\n", static_cast<unsigned>(store.foundWrong));
    store.foundWrong = 0u;
    store.lookup = gGroundFind.get();
    store.Select(eye.x, eye.z, velocityX, velocityZ, farDistance, groundLod, groundSplit);
    nowDrawn.clear();
    nowDrawn.reserve(store.now.drawn.size());
    for (const TileKey& key : store.now.drawn)
        nowDrawn.push_back(store.Find(key));
    if (gGroundEdges.get() != 1)
        return;
    const auto alone = [this](int32_t x, int32_t z, uint32_t level) {
        const Entry* t = store.Find({x, z, level});
        return !t || t->use != TileUse::Drawn || t->lastUsed != store.frame;
    };
    for (size_t i = 0; i < nowDrawn.size(); ++i)
    {
        const TileKey& key = store.now.drawn[i];
        uint32_t open = SidesTowards(key, eye.x, eye.z); // the others have their wall behind them
        for (uint32_t side = 0; side < 4u; ++side)
        {
            constexpr int32_t kNext[4][2] = {{1, 0}, {-1, 0}, {0, 1}, {0, -1}};
            if ((open & 1u << side) != 0u && !alone(key.x + kNext[side][0], key.z + kNext[side][1], key.level))
                open &= ~(1u << side);
        }
        store.Find(key)->openSides = open;
    }
}

// After Select and Dispatch: its tiles are generated only when the main view needs none.
void RetailGroundRenderer::Impl::SelectCube()
{
    const int pct = std::min(std::max(gCubeDetail.get(), 0), 100);
    if (pct <= 0 || !cubeWanted)
    {
        cubeDrawn.clear();
        store.SkipCube(cubeWanted);
        return;
    }
    store.SelectCube(eye.x, eye.z, farDistance, kCubeSplit * (static_cast<float>(pct) * 0.01f));
    cubeDrawn.clear();
    cubeDrawn.reserve(store.cube.drawn.size());
    for (const TileKey& key : store.cube.drawn)
        cubeDrawn.push_back(store.Find(key));
}

bool RetailGroundRenderer::Impl::ReadyToShow()
{
    std::vector<TileSelection::Request>& wanted = store.wanted;
    bool ready = store.now.complete;
    size_t kept = 0;
    for (TileSelection::Request request : wanted)
    {
        if (request.key.level == kSlowLevel)
        {
            request.key = {request.key.x >> 1, request.key.z >> 1, kSlowLevel + 1u};
            if (store.Find(request.key) != nullptr)
                continue;
        }
        else
            ready = false;
        const auto same = [&](const TileSelection::Request& r) { return r.key == request.key; };
        if (std::none_of(wanted.begin(), wanted.begin() + static_cast<ptrdiff_t>(kept), same))
            wanted[kept++] = request;
    }
    wanted.resize(kept);
    return ready;
}

void RetailGroundRenderer::Impl::Dispatch()
{
    const std::vector<TileSelection::Request>& wanted = store.wanted;
    size_t next = 0;
    for (Job& job : jobs)
    {
        if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != kIdle)
            continue;
        const auto underway = [this](const TileKey& key) {
            for (const Job& j : jobs)
                if (__atomic_load_n(&j.state, __ATOMIC_ACQUIRE) != kIdle && j.key == key)
                    return true;
            return false;
        };
        while (next < wanted.size() && underway(wanted[next].key))
            ++next;
        if (next == wanted.size())
            return;
        job.key = wanted[next++].key;
        job.edges = gGroundEdges.get() > 0;
        __atomic_store_n(&job.order, ++dispatched, __ATOMIC_RELAXED);
        __atomic_store_n(&job.state, static_cast<uint32_t>(kQueued), __ATOMIC_RELEASE);
        sceKernelSignalSema(wake, 1);
    }
}

bool RetailGroundRenderer::GoLast(bool on)
{
    bool set = true;
    if (impl_)
        for (const Impl::Worker& w : impl_->workers)
            set = impl_->priority.Set(w.thread, on ? 2 : 0) && set;
    return set;
}

void RetailGroundRenderer::FillNow()
{
    if (impl_)
        impl_->fillNow = true;
}

bool RetailGroundRenderer::CanUpdateAhead(const Vec3f& eye) const
{
    if (!impl_ || impl_->fillNow || !std::isfinite(eye.x) || !std::isfinite(eye.z))
        return false;
    const Impl::Changes c = impl_->ChangesAt(eye);
    return !c.jumped && !c.lodChanged && !c.farGrew;
}

void RetailGroundRenderer::Update(const Vec3f& eye, bool wait, bool finest)
{
    if (!impl_ || !std::isfinite(eye.x) || !std::isfinite(eye.z))
        return;
    Impl& s = *impl_;
    const uint64_t start = sceKernelGetProcessTimeWide();
    ++s.store.frame;
    s.indicesUsed = 0u;
    s.meshesUsed = 0u;
    s.stats.draws = s.stats.triangles = s.stats.shadowTriangles = s.stats.dropped = s.stats.cut = s.stats.waiting = 0u;

    const float dx = eye.x - s.eye.x, dz = eye.z - s.eye.z;
    const Impl::Changes now = s.ChangesAt(eye);
    const bool jumped = now.jumped, lodChanged = now.lodChanged, farGrew = now.farGrew;
    s.farDistance = now.farDistance;
    const float seconds = static_cast<float>(start - s.lastUpdate) * 1e-6f;
    s.velocityX = s.velocityZ = 0.0f;
    if (!jumped && !lodChanged && seconds > 0.001f && seconds < 0.5f)
    {
        // A cut of the camera is no movement.
        const float speed = std::sqrt(dx * dx + dz * dz) / seconds, keep = speed < 120.0f ? 1.0f / seconds : 0.0f;
        s.velocityX = dx * keep;
        s.velocityZ = dz * keep;
    }
    s.eye = eye;
    s.lastUpdate = start;
    s.placed = true;
    if (lodChanged)
    {
        // Drain worker jobs before changing builder morph settings and evicting all tiles.
        for (;;)
        {
            bool busy = false;
            for (Impl::Job& job : s.jobs)
            {
                const uint32_t st = __atomic_load_n(&job.state, __ATOMIC_ACQUIRE);
                if (st == Impl::kDone)
                    __atomic_store_n(&job.state, static_cast<uint32_t>(Impl::kIdle), __ATOMIC_RELEASE);
                else if (st != Impl::kIdle)
                    busy = true;
            }
            if (!busy)
                break;
            sceKernelWaitSema(s.done, 1, nullptr);
        }
        while (sceKernelPollSema(s.done, 1) >= 0)
        {
        }
        s.groundLod = now.lod;
        s.groundSplit = now.split;
        s.groundFade = now.fade;
        for (Impl::Worker& w : s.workers)
            w.builder->SetSplit(s.groundLod > 0u, s.groundSplit, s.groundLod, s.groundFade);
        FinishGpu();
        s.store.Evict(0u, true);
    }
    else if (jumped)
    {
        s.stats.builtTiles = s.stats.buildMicros = 0u;
        s.Select(); // keeps what both places share
        FinishGpu();
        s.store.Evict(1u, true);
    }
    else
        s.store.Evict(gArenaCheck.get() == 2 ? 2u : kKeepFrames, gArenaCheck.get() == 2);

    const bool syncBuild = jumped || lodChanged || farGrew || s.fillNow;
    s.fillNow = syncBuild && !wait; // goes on in the next call
    if (syncBuild && !jumped && !lodChanged)
        FinishGpu();
    for (uint32_t commits = 0;;)
    {
        for (Impl::Job& job : s.jobs)
        {
            if ((!syncBuild && commits >= kCommitsPerFrame) || __atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != Impl::kDone)
                continue;
            if (!s.Commit(&job, syncBuild))
                continue;
            ++commits;
            __atomic_store_n(&job.state, static_cast<uint32_t>(Impl::kIdle), __ATOMIC_RELEASE);
        }
        s.Select();
        const bool show = !syncBuild || (finest && !wait) || s.ReadyToShow();
        if (!syncBuild || s.stats.dropped == 0u)
            s.Dispatch();
        if (show || s.stats.dropped > 0u || !wait)
            break;
        sceKernelWaitSema(s.done, 1, nullptr);
    }
    while (sceKernelPollSema(s.done, 1) >= 0)
    {
    }
    s.SelectCube();
    s.Dispatch();
    s.stats.tiles = static_cast<uint32_t>(s.store.now.drawn.size());
    s.stats.missingTiles = static_cast<uint32_t>(s.store.now.missing.size());
    s.stats.complete = s.store.now.complete;
    s.stats.residentTiles = static_cast<uint32_t>(s.store.Size());
    s.stats.residentVertices = s.store.Vertices();
    s.stats.updateMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
    if (jumped)
        FUELGX_LOG("ground: %u tiles, %u vertices, %u built in %u ms (slowest %u us), dropped %u\n",
                   static_cast<unsigned>(s.stats.tiles), static_cast<unsigned>(s.stats.residentVertices),
                   static_cast<unsigned>(s.stats.builtTiles), static_cast<unsigned>(s.stats.updateMicros / 1000u),
                   static_cast<unsigned>(s.stats.buildMicros), static_cast<unsigned>(s.stats.dropped));
}

// ---------------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------------

uint16_t RetailGroundRenderer::Impl::BatchOf(const Entry& t, const Entry::PartMeta& meta, bool blended, bool underCar,
                                             uint8_t zone, bool dark, bool distant, uint8_t tier, float distance)
{
    Batch b = {};
    b.firstVertex = t.firstVertex;
    b.endVertex = t.firstVertex + t.vertexCount;
    b.blended = blended;
    b.underCar = underCar;
    b.zone = zone;
    b.dark = dark;
    b.distant = distant;
    b.tier = tier;
    b.distance = distance;
    b.material = meta.material;
    b.bitmap[0] = meta.bitmap[0];
    b.bitmap[1] = meta.bitmap[1];
    b.bitmap[2] = meta.bitmap[2];
    const uint32_t bucket =
        (static_cast<uint32_t>(b.material) * 31u + (blended ? 2u : 0u) + (underCar ? 1u : 0u) +
         zone * 4u + static_cast<uint32_t>(tier) * 16u + (dark ? 64u : 0u) + (distant ? 128u : 0u)) &
        (kBatchHashBuckets - 1u);
    for (int16_t idx = batchHead[bucket]; idx >= 0; idx = batchNext[idx])
    {
        Batch& o = batches[static_cast<size_t>(idx)];
        const uint32_t first = std::min(o.firstVertex, b.firstVertex), end = std::max(o.endVertex, b.endVertex);
        if (o.material != b.material || o.blended != b.blended || o.underCar != b.underCar ||
            o.zone != b.zone || o.dark != b.dark || o.distant != b.distant || o.tier != b.tier || end - first > kDrawVertices)
            continue;
        if ((o.bitmap[0] != b.bitmap[0] && o.bitmap[0] != kAnyBitmap && b.bitmap[0] != kAnyBitmap) ||
            (o.bitmap[1] != b.bitmap[1] && o.bitmap[1] != kAnyBitmap && b.bitmap[1] != kAnyBitmap) ||
            (o.bitmap[2] != b.bitmap[2] && o.bitmap[2] != kAnyBitmap && b.bitmap[2] != kAnyBitmap))
            continue;
        for (int k = 0; k < 3; ++k)
            o.bitmap[k] = std::min(o.bitmap[k], b.bitmap[k]);
        o.firstVertex = first;
        o.endVertex = end;
        o.distance = std::min(o.distance, distance);
        return static_cast<uint16_t>(idx);
    }
    const uint16_t id = static_cast<uint16_t>(batches.size());
    batches.push_back(b);
    if (id < kMaxBatches)
    {
        batchNext[id] = batchHead[bucket];
        batchHead[bucket] = static_cast<int16_t>(id);
    }
    return id;
}

// `hiddenByGround`: leaves out the blocks behind nearer ground. It costs more than drawing the few of the cube.
void RetailGroundRenderer::Impl::FindVisible(const WorldCullView& view, const std::vector<Entry*>& from, bool hiddenByGround)
{
    visible.clear();
    horizonBlocks.clear();
    for (const Entry* tp : from)
    {
        const Entry& t = *tp;
        const TileKey& key = t.key;
        const float size = key.Size(), block = size / static_cast<float>(kTileBlocks);
        const float x0 = static_cast<float>(key.x) * size, z0 = static_cast<float>(key.z) * size;
        const BoxView whole = ViewOfBox(view, {x0, t.minY, z0}, {x0 + size, t.maxY, z0 + size});
        if (whole == BoxView::Outside)
            continue;
        Visible v = {&t, 0u};
        const uint32_t visBase = static_cast<uint32_t>(visible.size()) * kBlockCount;
        for (uint32_t n = 0; n < kBlockCount; ++n)
        {
            const float bx = x0 + size - block * static_cast<float>(n % kTileBlocks + 1u);
            const float bz = z0 + size - block * static_cast<float>(n / kTileBlocks + 1u);
            const float minY = t.blockMinY[n], maxY = t.blockMaxY[n];
            if (whole == BoxView::Partly &&
                ViewOfBox(view, {bx, minY, bz}, {bx + block, maxY, bz + block}) == BoxView::Outside)
                continue;
            float bNearest = 0.0f, bFarthest = 0.0f;
            if (hiddenByGround || farDistance < kFarDistance)
                SquareDistance(bx, bz, block, view.eye.x, view.eye.z, &bNearest, &bFarthest);
            if (farDistance < kFarDistance && bNearest > farDistance)
                continue;
            if (hiddenByGround)
            {
                HorizonBlock b;
                b.x = bx;
                b.z = bz;
                b.size = block;
                b.minY = minY;
                b.maxY = maxY;
                b.nearest = bNearest;
                b.farthest = bFarthest;
                b.id = visBase + n;
                b.pieces = &t.pieces[n];
                horizonBlocks.push_back(b);
            }
            v.blocks |= 1u << n;
        }
        if (v.blocks != 0u)
            visible.push_back(v);
    }
    if (hiddenByGround)
    {
        // The planes left and right of the view point inwards.
        const Vec4f &left = view.planes[0], &right = view.planes[1];
        const Vec3f forward = {left.x + right.x, 0.0f, left.z + right.z};
        const auto hide = [this](uint32_t id) { visible[id / kBlockCount].blocks &= ~(1u << (id % kBlockCount)); };
        if (gHillPieces.get() > 1)
            horizon.RunPieces(view.eye, forward, horizonBlocks, hide);
        else
            horizon.Run(view.eye, forward, &horizonBlocks, hide);
        behindWalls = 0u;
        if (const OcclusionPicture* walls = view.greatWalls ? view.greatWalls->Picture() : nullptr)
            for (const HorizonBlock& b : horizonBlocks)
            {
                uint32_t& blocks = visible[b.id / kBlockCount].blocks;
                const uint32_t bit = 1u << (b.id % kBlockCount);
                if ((blocks & bit) == 0u || !walls->BoxHidden({b.x, b.minY, b.z}, {b.x + b.size, b.maxY, b.z + b.size}))
                    continue;
                blocks &= ~bit;
                ++behindWalls;
            }
        stats.lakeBed = 0u;
        stats.lakeMode = lake ? lake->mode : 0;
        if (lake && gGroundEdges.get() == 1) // or lines of sight slip under the ground between tiles of two sizes
            LeaveLakeBeds(view, from);
    }
    // So that the draws of a texture set follow each other through the vertex buffer.
    std::sort(visible.begin(), visible.end(),
              [](const Visible& a, const Visible& b) { return a.tile->firstVertex < b.tile->firstVertex; });
}

// For lakebed 2: does the line from the eye to a point of a bed come down to `height` where neither the drawn ground nor a lake is higher? By the
// place itself, not by the blocks LakeBeds goes by. lakebed 3 takes every second water tile for missing.
bool RetailGroundRenderer::Impl::SightReaches(const Vec3f& eye, float x, float y, float z, float height) const
{
    const float k = (eye.y - height) / (eye.y - y), qx = eye.x + (x - eye.x) * k, qz = eye.z + (z - eye.z) * k;
    for (const LakeCells& w : lake->tiles)
        if ((lake->mode != 3 || ((&w - lake->tiles.data()) & 1) == 0) && qx >= w.x0 && qx <= w.x0 + w.size && qz >= w.z0 && qz <= w.z0 + w.size && w.level > height && w.Covers(qx, qz, qx, qz))
            return false;
    for (const Entry* t : nowDrawn)
    {
        const float size = t->key.Size(), u = static_cast<float>(t->key.x + 1) * size - qx, v = static_cast<float>(t->key.z + 1) * size - qz;
        if (u < 0.0f || u > size || v < 0.0f || v > size)
            continue;
        const int32_t cells = kTileCells / t->HeightStride();
        const float scale = static_cast<float>(cells) / size;
        const int32_t i = std::min(static_cast<int32_t>(u * scale), cells - 1), j = std::min(static_cast<int32_t>(v * scale), cells - 1);
        const uint16_t *a = t->heights.data() + j * (cells + 1) + i, *b = a + cells + 1;
        return t->heightLow + t->heightStep * static_cast<float>(std::max(std::max(a[0], a[1]), std::max(b[0], b[1]))) < height; // the cell's highest corner
    }
    return true;
}

// Takes the blocks out of `visible` that lie below an opaque lake where no line of sight comes to them (retail_ground_lake.h).
void RetailGroundRenderer::Impl::LeaveLakeBeds(const WorldCullView& view, const std::vector<Entry*>& from)
{
    const auto corner = [](const TileKey& key, uint32_t n, float* x, float* z) {
        const float size = key.Size(), block = size / static_cast<float>(kTileBlocks);
        *x = static_cast<float>(key.x + 1) * size - block * static_cast<float>(n % kTileBlocks + 1u);
        *z = static_cast<float>(key.z + 1) * size - block * static_cast<float>(n / kTileBlocks + 1u);
        return block;
    };
    for (Entry* t : from)
        if (t->wet && t->topsOf != lake->serial)
        {
            FindLakeTops(t->key, t->lake, t->blockMinY, t->blockMaxY, lake->tiles, &lakeNear, &t->tops);
            t->topsOf = lake->serial;
        }
    lakeBeds.Begin(view.eye);
    float x, z;
    for (uint32_t i = 0; i < visible.size(); ++i)
    {
        const Entry& t = *visible[i].tile;
        const float size = t.key.Size();
        if (t.wet && (visible[i].blocks & t.tops.bed) != 0u)
            lakeBeds.AddTile(static_cast<float>(t.key.x) * size, static_cast<float>(t.key.z) * size, size);
        for (uint32_t bits = t.wet ? visible[i].blocks & t.tops.bed : 0u; bits != 0u; bits &= bits - 1u)
        {
            const uint32_t n = static_cast<uint32_t>(__builtin_ctz(bits));
            const float block = corner(t.key, n, &x, &z);
            lakeBeds.AddBed(x, z, block, t.blockMinY[n], t.blockMaxY[n], t.tops.level[n], i * kBlockCount + n);
        }
    }
    if (lakeBeds.Empty())
        return;
    // Lines of sight that matter stand between these heights over an open block; where the view does not show that, it matters to none.
    const float high = lakeBeds.Highest(), low = lakeBeds.Lowest();
    for (const Entry* t : from)
    {
        if (t->minY >= high)
            continue;
        const float size = t->key.Size(), x0 = static_cast<float>(t->key.x) * size, z0 = static_cast<float>(t->key.z) * size;
        const BoxView whole = ViewOfBox(view, {x0, low, z0}, {x0 + size, high, z0 + size});
        if (whole == BoxView::Outside)
            continue;
        const float* const tops = t->wet ? t->tops.top : t->blockMinY;
        for (uint32_t n = 0; n < kBlockCount; ++n)
        {
            if (tops[n] >= high)
                continue;
            const float block = corner(t->key, n, &x, &z);
            if (whole == BoxView::Inside || ViewOfBox(view, {x, low, z}, {x + block, high, z + block}) != BoxView::Outside)
                lakeBeds.AddOpen(x, z, block, tops[n]);
        }
    }
    lakeBeds.Run([&](uint32_t id) {
        const Entry& t = *visible[id / kBlockCount].tile;
        const uint32_t n = id % kBlockCount;
        visible[id / kBlockCount].blocks &= ~(1u << n);
        ++stats.lakeBed;
        if (lake->mode < 2)
            return;
        const float block = corner(t.key, n, &x, &z), height = t.tops.level[n] - kLakeWave - 0.05f;
        for (uint32_t k = 0; k < 9u; ++k)
            for (const float y : {t.blockMinY[n], t.blockMaxY[n]})
            {
                const float px = x + 0.5f * block * static_cast<float>(k % 3u), pz = z + 0.5f * block * static_cast<float>(k / 3u);
                const float slack = 0.02f * block;
                if (ViewOfBox(view, {px - slack, y, pz - slack}, {px + slack, y, pz + slack}) == BoxView::Outside)
                    continue;
                ++stats.lakeChecked;
                stats.lakeWrong += SightReaches(view.eye, px, y, pz, height);
            }
    });
}

// A 48 m tile has its near materials over the 100 m textures, a 384 m tile the 100 m textures over the 1000 m ones. The
// upper part fades out over the morph band of the tile: before it the lower one is hidden, after it the upper one.
// `baseOnly`: the 100 m textures alone, for fewer draws.
void RetailGroundRenderer::Impl::Gather(const Entry& t, uint32_t blocks, const WorldCullView& view, bool baseOnly)
{
    const Vec3f& viewer = view.eye;
    const float size = t.key.Size(), block = size / static_cast<float>(kTileBlocks);
    const float x0 = static_cast<float>(t.key.x) * size, z0 = static_cast<float>(t.key.z) * size;
    // A 96 m tile has near parts for its steep blocks alone.
    const uint32_t steep = gGroundRock.get() > 0 && !baseOnly && SteepTile(t.key.level, groundLod > 0u) ? t.steep : 0u;
    const bool layered = t.layered && (t.steep == 0u || t.key.level != 2u || steep != 0u);
    const float fadeEnd = MorphStart(t.key.level, groundLod > 0u, groundSplit, groundLod) + 0.5f * size;
    const float fadeBegin = fadeEnd - MorphBand(t.key.level, groundFade);

    enum : uint8_t { kLower = 1, kUpperOpaque = 2, kUpperBlended = 4 };
    uint8_t use[kBlockCount];
    bool underCar[kBlockCount] = {};
    bool anyUnderCar = false;
    uint8_t zone[kBlockCount] = {};
    uint32_t zoneMask = 0u;
    bool dark[kBlockCount] = {};
    bool anyDark = false;
    bool distant[kBlockCount] = {};
    bool anyDistant = false;
    uint8_t tier[kBlockCount] = {};
    uint32_t tierMask = 0u;
    const float oneBumpDist = static_cast<float>(std::max(gGround1Bump.get(), 0));
    const float noBumpDist = static_cast<float>(std::max(gGroundNoBump.get(), 0));
    float nearest, farthest;
    SquareDistance(x0, z0, size, viewer.x, viewer.z, &nearest, &farthest);
    const float tileDistance = nearest;
    const uint32_t sides = !baseOnly && gGroundEdges.get() == 1 && t.hasEdges ? t.openSides & SidesTowards(t.key, viewer.x, viewer.z) : 0u;
    const bool tileTouchesCar = CarOcclusionTouches({x0, t.minY, z0}, {x0 + size, t.maxY, z0 + size});
    for (uint32_t n = 0; n < kBlockCount; ++n)
    {
        use[n] = 0u;
        if ((blocks & (1u << n)) == 0u)
            continue;
        const float bx = x0 + size - block * static_cast<float>(n % kTileBlocks + 1u);
        const float bz = z0 + size - block * static_cast<float>(n / kTileBlocks + 1u);
        if (tileTouchesCar)
        {
            underCar[n] = CarOcclusionTouches({bx, t.blockMinY[n], bz}, {bx + block, t.blockMaxY[n], bz + block});
            anyUnderCar |= underCar[n];
        }
        const float depth = baseOnly ? 0.0f
                                     : NearestViewDepth(view, {bx, t.blockMinY[n], bz}, {bx + block, t.blockMaxY[n], bz + block});
        zone[n] = baseOnly ? 0u : depth > ShadowPlainDepth() ? 1u : depth > FarSliceDepth() ? 2u : 0u;
        zoneMask |= 1u << zone[n];
        tier[n] = baseOnly ? 0u : GroundShaderTier(depth, oneBumpDist, noBumpDist);
        tierMask |= 1u << tier[n];
        if (!baseOnly && HeadlightCullState().lamp)
        {
            const float half = 0.5f * block, tall = 0.5f * (t.blockMaxY[n] - t.blockMinY[n]);
            const Vec3f middle = {bx + half, t.blockMinY[n] + tall, bz + half};
            const float radius = sqrtf(2.0f * half * half + tall * tall);
            dark[n] = OutsideHeadlightBeam(middle, radius);
            anyDark |= dark[n];
            distant[n] = !dark[n] && BeyondHeadlightNear(middle, radius);
            anyDistant |= distant[n];
        }
        use[n] = kLower;
        if (!layered)
            continue;
        if (baseOnly)
        {
            use[n] = t.parts[0].pass == GroundPart::kBase ? kLower : kUpperOpaque;
            continue;
        }
        const bool rock = (steep & (1u << n)) != 0u;
        if (t.key.level == 2u && !rock)
            continue;
        SquareDistance(bx, bz, block, viewer.x, viewer.z, &nearest, &farthest);
        if (farthest <= fadeBegin || (rock && t.key.level == 1u))
            use[n] = kUpperOpaque;
        else if (nearest < fadeEnd)
            use[n] = kLower | kUpperBlended;
    }

    for (size_t pi = 0; pi < t.parts.size(); ++pi)
    {
        const GroundPart& part = t.parts[pi];
        const Entry::PartMeta& meta = t.partMeta[pi];
        const bool full = part.indexCount == kTileIndices;
        const uint16_t* indices = full ? fullGrid.data() : t.indices.data() + part.firstIndex;
        const uint16_t* end = full ? fullGridEnd : part.blockEnd;
        const uint16_t* walls = full ? fullEdges.data() : t.edges.data() + part.firstEdge;
        const uint8_t passes[2] = {part.blended ? static_cast<uint8_t>(kUpperOpaque) : static_cast<uint8_t>(kLower),
                                   kUpperBlended};
        const int passCount = part.blended ? 2 : 1;
        for (int p = 0; p < passCount; ++p)
        {
            const uint8_t pass = passes[p];
            for (uint8_t tr = 0u; tr < 3u; ++tr)
            {
                if ((tierMask & (1u << tr)) == 0u)
                    continue;
                for (uint32_t group = 0u; group < 24u; ++group)
                {
                    const bool car = (group & 1u) != 0u, unlit = (group & 2u) != 0u, away = (group & 4u) != 0u;
                    const uint8_t reads = static_cast<uint8_t>(group >> 3);
                    if ((car && !anyUnderCar) || !(zoneMask & (1u << reads)) || (unlit && !anyDark) || (away && !anyDistant))
                        continue;
                    uint32_t from = 0u, begin = 0u;
                    uint16_t batch = 0xFFFFu;
                    for (uint32_t n = 0; n <= kBlockCount; ++n)
                    {
                        const bool take = n < kBlockCount && (use[n] & pass) != 0u && underCar[n] == car &&
                                          zone[n] == reads && dark[n] == unlit && distant[n] == away &&
                                          tier[n] == tr;
                        for (uint32_t hang = take ? sides & BlockSides(n) : 0u, side = 0u; hang != 0u; hang >>= 1, ++side)
                        {
                            const uint32_t e = BlockEdge(n, side), first = e > 0u ? part.edgeEnd[e - 1u] : 0u, count = part.edgeEnd[e] - first;
                            if ((hang & 1u) == 0u || count == 0u)
                                continue;
                            if (batch == 0xFFFFu)
                                batch = BatchOf(t, meta, pass == kUpperBlended, car, reads, unlit, away, tr, tileDistance);
                            refs.push_back({walls + first, count, t.firstVertex + part.firstVertex, batch});
                            batches[batch].indices += count;
                        }
                        if (!take && from > begin)
                        {
                            if (batch == 0xFFFFu)
                                batch = BatchOf(t, meta, pass == kUpperBlended, car, reads, unlit, away, tr, tileDistance);
                            refs.push_back({indices + begin, from - begin,
                                            t.firstVertex + part.firstVertex, batch});
                            batches[batch].indices += from - begin;
                        }
                        if (n == kBlockCount)
                            break;
                        from = end[n];
                        if (!take)
                            begin = from;
                    }
                }
            }
        }
    }
}

namespace
{
// Identity object matrix and the eye the vertex morph is measured from; restores the queue state at the end.
class QueueState
{
public:
    QueueState(Renderer* r, const Vec3f& eye) : m_cur(CurrentQueueItem()), m_saved(m_cur)
    {
        if (uint8_t* camera = static_cast<uint8_t*>(r->AcquireStateBlock(0u)))
        {
            const float eye4[4] = {eye.x, eye.y, eye.z, 1.0f};
            memcpy(camera + 0x30u, eye4, sizeof(eye4));
        }
        Mat4 identity = {};
        identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
        r->SetObjectMatrix(identity);
    }
    ~QueueState()
    {
        m_cur.setKind(m_saved.kind());
        m_cur.setSort(m_saved.sortA(), m_saved.sortB(), m_saved.sortC());
        m_cur.setVariant(m_saved.variant());
        m_cur.setRenderFlags(m_saved.renderFlags());
        m_cur.setFeatureMaskOr(m_saved.featureMaskOr());
        m_cur.setFeatureMaskAnd(m_saved.featureMaskAnd());
        m_cur.setDepthKey(m_saved.depthKey());
        for (int k = 0; k < 3; ++k)
            m_cur.setSpecialBitmap(7 + k, m_saved.specialBitmap(7 + k));
    }

private:
    QueueItem& m_cur;
    const QueueItem m_saved;
};
} // namespace

void RetailGroundRenderer::Impl::BuildShadowSlice(const WorldCullView& view, uint32_t slice, uint16_t* indices,
                                                  uint32_t* cursorInOut, uint32_t* meshesInOut,
                                                  std::vector<CasterDraw>* outDraws, uint32_t* outTris,
                                                  uint32_t* outDropped)
{
    Impl& s = *this;
    outDraws->clear();
    *outTris = 0u;
    // A cell covers up to 2 - 6 texels of its slice; the depth bias is larger than the detail lost.
    constexpr float kCell[4] = {0.0f, 2.0f, 4.0f, 16.0f};
    s.casters.clear();
    for (const Entry* tp : s.nowDrawn)
    {
        const Entry& t = *tp;
        const TileKey& key = t.key;
        const float size = key.Size();
        const float x1 = static_cast<float>(key.x + 1) * size, z1 = static_cast<float>(key.z + 1) * size;
        const float lowest = t.minY, highest = t.maxY;
        const BoxView whole = ViewOfBox(view, {x1 - size, lowest, z1 - size}, {x1, highest, z1});
        if (whole == BoxView::Outside)
            continue;
        const float highestSpan = highest - lowest;
        if (view.receiverCount &&
            !ShadowReaches(view, {x1 - 0.5f * size, lowest + 0.5f * highestSpan, z1 - 0.5f * size},
                           0.5f * sqrtf(2.0f * size * size + highestSpan * highestSpan)))
            continue;
        int32_t step = 1;
        while (step < 8 && static_cast<float>(2 * step) * (size / kTileCells) <= kCell[slice] * view.casterCoarseness)
            step *= 2;
        const int32_t cells = CoarseBlockCells(step), side = kTileCells / cells, blocks = cells / kBlockCells;
        const float block = size / static_cast<float>(side);
        for (int32_t n = 0; n < side * side; ++n)
        {
            const int32_t bx = n % side, bz = n / side;
            if (whole == BoxView::Partly && side > 1)
            {
                float lo = highest, hi = lowest;
                for (int32_t k = 0; k < blocks * blocks; ++k)
                {
                    const int32_t at = (bz * blocks + k / blocks) * kTileBlocks + bx * blocks + k % blocks;
                    lo = std::min(lo, t.blockMinY[at]);
                    hi = std::max(hi, t.blockMaxY[at]);
                }
                const float hx = x1 - block * static_cast<float>(bx), hz = z1 - block * static_cast<float>(bz);
                if (ViewOfBox(view, {hx - block, lo, hz - block}, {hx, hi, hz}) == BoxView::Outside)
                    continue;
                if (view.receiverCount &&
                    !ShadowReaches(view, {hx - 0.5f * block, 0.5f * (lo + hi), hz - 0.5f * block},
                                   0.5f * sqrtf(2.0f * block * block + (hi - lo) * (hi - lo))))
                    continue;
            }
            s.casters.push_back({&t, static_cast<uint8_t>(step), static_cast<uint8_t>(bx), static_cast<uint8_t>(bz)});
        }
    }

    std::sort(s.casters.begin(), s.casters.end(), [](const Impl::Caster& a, const Impl::Caster& b) {
        return a.tile->firstVertex < b.tile->firstVertex;
    });
    const uint32_t baseCursor = *cursorInOut;
    uint32_t total = 0u;
    for (const Impl::Caster& c : s.casters)
    {
        const Entry& t = *c.tile;
        if (outDraws->empty() || t.firstVertex + t.vertexCount - outDraws->back().firstVertex > kDrawVertices)
            outDraws->push_back({t.firstVertex, 0u, baseCursor + total});
        const uint32_t cells = static_cast<uint32_t>(CoarseBlockCells(c.step) / c.step);
        outDraws->back().indices += cells * cells * 6u;
        total += cells * cells * 6u;
    }
    if (total == 0u || baseCursor + total > kIndicesPerFrame || *meshesInOut + outDraws->size() > kMaxBatches)
    {
        if (total > 0u)
            *outDropped += static_cast<uint32_t>(s.casters.size());
        outDraws->clear();
        return;
    }
    uint16_t* out = indices + baseCursor;
    size_t draw = 0u;
    for (const Impl::Caster& c : s.casters)
    {
        while (out == indices + (*outDraws)[draw].cursor + (*outDraws)[draw].indices)
            ++draw;
        const uint16_t* lattice = c.tile->lattice.empty() ? s.fullLattice.data() : c.tile->lattice.data();
        const uint32_t base = c.tile->firstVertex - (*outDraws)[draw].firstVertex;
        out = WriteCoarseBlock(lattice, c.step, c.bx, c.bz, static_cast<uint16_t>(base), out);
    }
    *cursorInOut = baseCursor + total;
    *meshesInOut += static_cast<uint32_t>(outDraws->size());
    *outTris = total / 3u;
}

void RetailGroundRenderer::Impl::CommitShadowDraws(const WorldCullView& view, const std::vector<CasterDraw>& draws,
                                                   uint32_t shadowTris)
{
    if (draws.empty())
        return;
    Impl& s = *this;
    QueueState state(s.renderer, view.eye);
    QueueItem& cur = CurrentQueueItem();
    s.renderer->SetMaterial(reinterpret_cast<const EngineMaterial*>(s.textures.materialStorage.data()));
    cur.setRenderFlags(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff));
    cur.setDepthKey(1.0f);
    for (const Impl::CasterDraw& d : draws)
        s.renderer->EnqueueDrawItem(&s.NextMesh(d.firstVertex, d.cursor, d.indices), 0u);
    s.stats.shadowTriangles += shadowTris;
}

void RetailGroundRenderer::EnqueueShadow(const WorldCullView& view, uint32_t slice)
{
    if (!impl_ || !impl_->placed || slice > 3u)
        return;
    Impl& s = *impl_;
    IndexBuffer* ib = s.indexBuffer[s.store.frame % kIndexBuffers];
    uint16_t* indices = static_cast<uint16_t*>(gxm::LockIndexBuffer(ib, 0u, 0u, gxm::kLockNoOverwrite));
    if (!indices)
        return;
    uint32_t cursor = s.indicesUsed;
    uint32_t meshes = s.meshesUsed;
    uint32_t tris = 0u;
    uint32_t dropped = 0u;
    s.BuildShadowSlice(view, slice, indices, &cursor, &meshes, &s.casterDraws, &tris, &dropped);
    gxm::UnlockIndexBuffer(ib);
    s.indicesUsed = cursor;
    s.stats.dropped += dropped;
    s.stats.cut += dropped;
    s.CommitShadowDraws(view, s.casterDraws, tris);
}

void RetailGroundRenderer::EnqueueMain(const WorldCullView& view)
{
    if (!impl_ || !impl_->placed)
        return;
    impl_->Enqueue(view, nullptr);
}

void RetailGroundRenderer::EnqueueLit(const WorldCullView& mainView, const WorldCullView& lightView, float range)
{
    if (!impl_ || !impl_->placed)
        return;
    impl_->Enqueue(mainView, nullptr, &lightView, range);
}

void RetailGroundRenderer::SetCubeWanted(bool wanted)
{
    if (impl_)
        impl_->cubeWanted = wanted;
}

bool RetailGroundRenderer::CubeFinished() const
{
    return impl_ && impl_->store.cube.complete && impl_->store.cube.missing.empty() && impl_->store.cube.waiting.empty();
}

bool RetailGroundRenderer::EnqueueCubeFace(const WorldCullView& view, const TargetDescriptor* target)
{
    if (!impl_ || !impl_->placed)
        return false;
    if (gCubeDetail.get() <= 0)
        return true; // sky dome only: cube face advances without drawing ground tiles
    if (!impl_->store.cube.complete)
        return false;
    return impl_->Enqueue(view, target);
}

void RetailGroundRenderer::Impl::CommitMainBatches(const WorldCullView& view, const TargetDescriptor* cubeFace)
{
    Impl& s = *this;
    if (!cubeFace)
        s.stats.behind = s.behindWalls;
    if (s.batches.empty())
        return;
    QueueState state(s.renderer, view.eye);
    QueueItem& cur = CurrentQueueItem();
    cur.setKind(1u);
    const uint32_t mainTarget = cur.targetDescriptor();
    if (cubeFace)
        cur.setTargetDescriptor(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(cubeFace)));
    cur.setFeatureMaskOr(1u);
    cur.setFeatureMaskAnd(1u);
    constexpr uint16_t kOpaque = static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff);
    constexpr uint16_t kBlended = static_cast<uint16_t>((kOpaque | flag::kBlend) & ~flag::kDepthWrite);

    for (const Impl::Batch& b : s.batches)
    {
        s.renderer->SetMaterial(reinterpret_cast<const EngineMaterial*>(s.textures.materialStorage.data() +
                                                                        b.material * kMaterialRecordBytes));
        for (int k = 0; k < 3; ++k)
        {
            const uint32_t slot = b.bitmap[k] != kAnyBitmap ? b.bitmap[k] : b.bitmap[0] != kAnyBitmap ? b.bitmap[0] : 0u;
            cur.setSpecialBitmap(7 + k, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(
                                            s.textures.bitmapStorage.data() + slot * bitmap::kRecordBytes)));
        }
        cur.setVariant(cubeFace || b.zone == 1u ? 6u : b.zone == 2u ? kFarSliceVariant : RetailSceneVariant()); // no shadows in the cube, as in retail
        cur.setRenderFlags(b.blended ? kBlended : kOpaque);
        cur.setSort(1u, b.blended ? 1u : 0u, 0u);
        cur.setDepthKey(std::max(b.distance, 0.5f));
        EngineMesh& mesh = s.NextMesh(b.firstVertex, b.cursor - b.indices, b.indices);
        if (b.underCar)
            UseCarOcclusion(s.renderer, true);
        SetShaderTier(b.tier);
        const HeadlightCullScope beam(b.dark, b.distant);
        s.renderer->EnqueueDrawItem(&mesh, 0u);
        SetShaderTier(0u);
        if (b.underCar)
            UseCarOcclusion(s.renderer, false);
        ++s.stats.draws;
        s.stats.triangles += mesh.primCount;
    }
    cur.setTargetDescriptor(mainTarget);
}

bool RetailGroundRenderer::Impl::Enqueue(const WorldCullView& view, const TargetDescriptor* cubeFace,
                                         const WorldCullView* lightView, float lightRange)
{
    Impl& s = *this;
    s.refs.clear();
    s.batches.clear();
    memset(s.batchHead, -1, sizeof(s.batchHead));
    if (lightView)
    {
        s.FindVisible(*lightView, s.nowDrawn, false);
        for (Impl::Visible& v : s.visible)
        {
            const float size = v.tile->key.Size(), block = size / static_cast<float>(kTileBlocks);
            const float x0 = static_cast<float>(v.tile->key.x) * size, z0 = static_cast<float>(v.tile->key.z) * size;
            for (uint32_t n = 0; n < kBlockCount; ++n)
            {
                float nearest = 0.0f, farthest = 0.0f;
                SquareDistance(x0 + size - block * static_cast<float>(n % kTileBlocks + 1u),
                               z0 + size - block * static_cast<float>(n / kTileBlocks + 1u), block, lightView->eye.x,
                               lightView->eye.z, &nearest, &farthest);
                if (nearest > lightRange)
                    v.blocks &= ~(1u << n);
            }
        }
    }
    else
        s.FindVisible(view, cubeFace ? s.cubeDrawn : s.nowDrawn, !cubeFace);
    for (const Impl::Visible& v : s.visible)
        s.Gather(*v.tile, v.blocks, view, cubeFace != nullptr);

    uint32_t total = 0;
    for (Impl::Batch& b : s.batches)
    {
        b.cursor = s.indicesUsed + total;
        total += b.indices;
    }
    if (total == 0u)
        return true;
    if (s.indicesUsed + total > kIndicesPerFrame || s.meshesUsed + s.batches.size() > kMaxBatches)
    {
        if (cubeFace)
            return false; // keeps its old picture; happens after a jump, while finer tiles stand in
        s.stats.dropped += static_cast<uint32_t>(s.refs.size());
        s.stats.cut += static_cast<uint32_t>(s.refs.size());
        return false;
    }
    const uint32_t slot = s.store.frame % kIndexBuffers;
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(s.indexBuffer[slot], 0u, 0u, gxm::kLockNoOverwrite));
    if (!out)
        return false;
    for (const Impl::Ref& ref : s.refs)
    {
        Impl::Batch& b = s.batches[ref.batch];
        RebaseIndices(out + b.cursor, ref.indices, ref.count, ref.firstVertex - b.firstVertex);
        b.cursor += ref.count;
    }
    gxm::UnlockIndexBuffer(s.indexBuffer[slot]);
    s.indicesUsed += total;

    s.CommitMainBatches(view, cubeFace);
    return true;
}

void RetailGroundRenderer::SetLake(const LakeSheet* sheet)
{
    if (impl_)
        impl_->lake = sheet;
}

bool RetailGroundRenderer::BeginPrepareFrame(const WorldCullView& mainView, const WorldCullView* shadowViews4,
                                             uint32_t shadowMask)
{
    if (!impl_ || !impl_->placed)
        return false;
    Impl& s = *impl_;
    const uint32_t slot = s.store.frame % kIndexBuffers;
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(s.indexBuffer[slot], 0u, 0u, gxm::kLockNoOverwrite));
    if (!out)
        return false;
    s.prepMainView = mainView;
    s.prepShadowMask = shadowMask & 0xFu;
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        if (shadowViews4)
            s.prepShadowViews[i] = shadowViews4[i];
        s.prepShadowDraws[i].clear();
        s.prepShadowTriangles[i] = 0u;
    }
    s.prepOut = out;
    s.prepNewIndicesUsed = s.indicesUsed;
    s.prepDropped = 0u;
    s.prepLocked = true;
    s.prepMainReady = false;
    return true;
}

void RetailGroundRenderer::RunPrepareFrame()
{
    if (!impl_ || !impl_->prepLocked || !impl_->prepOut)
        return;
    Impl& s = *impl_;
    uint32_t cursor = s.indicesUsed;
    uint32_t meshes = s.meshesUsed;
    uint32_t dropped = 0u;

    for (uint32_t slice = 0u; slice < 4u; ++slice)
    {
        if (!(s.prepShadowMask & (1u << slice)))
            continue;
        s.BuildShadowSlice(s.prepShadowViews[slice], slice, s.prepOut, &cursor, &meshes, &s.prepShadowDraws[slice],
                           &s.prepShadowTriangles[slice], &dropped);
    }

    s.refs.clear();
    s.batches.clear();
    memset(s.batchHead, -1, sizeof(s.batchHead));
    s.FindVisible(s.prepMainView, s.nowDrawn, true);
    for (const Impl::Visible& v : s.visible)
        s.Gather(*v.tile, v.blocks, s.prepMainView, false);
    uint32_t total = 0u;
    for (Impl::Batch& b : s.batches)
    {
        b.cursor = cursor + total;
        total += b.indices;
    }
    if (total > 0u && cursor + total <= kIndicesPerFrame && meshes + s.batches.size() <= kMaxBatches)
    {
        for (const Impl::Ref& ref : s.refs)
        {
            Impl::Batch& b = s.batches[ref.batch];
            RebaseIndices(s.prepOut + b.cursor, ref.indices, ref.count, ref.firstVertex - b.firstVertex);
            b.cursor += ref.count;
        }
        cursor += total;
        s.prepMainReady = true;
    }
    else
    {
        if (total > 0u)
            dropped += static_cast<uint32_t>(s.refs.size());
        s.batches.clear();
    }
    s.prepNewIndicesUsed = cursor;
    s.prepDropped = dropped;
}

void RetailGroundRenderer::FinishPrepareFrame()
{
    if (!impl_ || !impl_->prepLocked)
        return;
    Impl& s = *impl_;
    gxm::UnlockIndexBuffer(s.indexBuffer[s.store.frame % kIndexBuffers]);
    s.prepLocked = false;
    s.lake = nullptr;
    s.prepOut = nullptr;
    s.indicesUsed = s.prepNewIndicesUsed;
    s.stats.dropped += s.prepDropped;
    s.stats.cut += s.prepDropped;
}

void RetailGroundRenderer::CommitPreparedShadow(uint32_t slice)
{
    if (!impl_ || slice >= 4u)
        return;
    Impl& s = *impl_;
    s.CommitShadowDraws(s.prepShadowViews[slice], s.prepShadowDraws[slice], s.prepShadowTriangles[slice]);
}

void RetailGroundRenderer::CommitPreparedMain()
{
    if (!impl_ || !impl_->prepMainReady)
        return;
    Impl& s = *impl_;
    s.CommitMainBatches(s.prepMainView, nullptr);
    s.prepMainReady = false;
}

} // namespace fuelgx

#endif // __vita__
