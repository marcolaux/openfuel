#ifdef __vita__
#include "fuelgx/far_shade.h"
#include "fuelgx/headlights.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/perf_probe.h"
#endif
#include "fuelgx/retail_vegetation_gxm.h"

#ifdef __vita__

#include <math.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <utility>

#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/retail_light.h"
#include "arena_check.h"
#include "fuelgx/retail_shadow.h"
#include "fuelgx/solid_check.h"
#include "fuelgx/thread_priority.h"
#include "fuelgx/tile_ring.h"
#include "fuelgx/tunable.h"
#include "bitmap_adapt.h"
#include "gxm_internal.h"
#include "rebase_indices.h"

namespace fuelgx
{
namespace
{

constexpr uint32_t kHandleBase = 0x52000000u;
constexpr uint32_t kMaterialRecordBytes = 0xC4u;
constexpr int kRotshapeDecl = 15; // RotshapeVertex_Z::GetDecl()
constexpr uint16_t kShaderPlants = 0x26u;
constexpr uint16_t kShaderGrass = 0x28u;
constexpr uint32_t kShadowPass = 7u;
constexpr uint32_t kIndexBuffers = FUELGX_DISPLAY_BUFFERS + 1u;
constexpr uint32_t kIndicesPerFrame = 128u * 1024u;
constexpr uint32_t kMaxBatches = 96u; // draws of one frame, shadow slices included
constexpr float kJumpMeters = 300.0f;
constexpr float kCanopyMeters = 250.0f; // beyond it the original leaves the canopy light out

// Fade ranges {start, 1 / length} (0x0077AF00). A card is drawn while less than half faded.
enum FadeRange : uint8_t { kFadeNear, kFadeNearToFar, kFadeTrees, kFadeBushes, kFadeGrass, kFadeSolid, kFadeCount };
constexpr float kFade[kFadeCount][2] = {
    {132.5f, 1.0f / 30.0f}, {147.5f, -1.0f / 30.0f}, {1200.0f, 1.0f / 100.0f}, {250.0f, 1.0f / 50.0f},
    {40.0f, 1.0f / 37.0f}, {90.0f, 1.0f / 60.0f}};
// Trees with a solid trunk that `vegdense` leaves out are drawn to here all the same, for the car runs into them: the shader
// drops a card when it is half faded. Bushes to the end of their reach.
constexpr float kSolidTreeEnd = 120.0f;
constexpr float kSolidShadowEnd = 60.0f;
constexpr uint32_t kGrassIndices = 3u * (kGrassVertices - 2u);
constexpr float kGrassTall = 3.0f;
constexpr float kNearEnd = 147.5f;
constexpr float kLensMeters = 4.0f; // WorldCullView::clearLens
constexpr float kFarBegin = 132.5f;

tune::Tunable gGrassReach("grassreach", 100); // percent of grass reach (58.5 m) and fade start (40 m); 0 = grass off
tune::Tunable gGrassDense("grassdense", 100); // percent of grass tufts drawn per tile (0..100)
tune::Tunable gVegReach("vegreach", 100);     // percent of bush (275 m) and tree (1250 m) reach and fade distance
tune::Tunable gCasterOrder("casterorder", 0); // 1: plants cast in the order from the light outwards
tune::Tunable gCasterSkipPlants("casterskip", 0); // 2 = plants cast no shadow (diagnosis, world_streaming.cpp)
// Percent of a plant's own colour that has to come through the haze for it to be drawn in the main view, 0 = all are drawn
tune::Tunable gHazeReach("hazereach", 0);
tune::Tunable gTreeReach("treereach", 0);     // percent of the tree reach (1250 m) in the main view, 0 = as vegreach
tune::Tunable gVegDense("vegdense", 100);     // percent of trees and bushes drawn (0..100); solid ones near the car are always drawn (solidseen)
tune::Tunable gTreeDense("treedense", 0);     // percent of trees drawn in the main view if more than vegdense, 0 = as vegdense
tune::Tunable gTreeCard("treecard", 140);     // metres: midpoint of near-3D -> far-card transition (0..140)

// Grass is spread over two buffers like the fields of a chessboard: one could hold more vertices than an index reaches.
enum TileKind : uint32_t { kNearPlants, kGrassEven, kGrassOdd, kBushCards, kTreeCards, kTileKinds };
constexpr bool IsGrass(uint32_t kind) { return kind == kGrassEven || kind == kGrassOdd; }
struct TileKindRule
{
    int32_t metres;  // per side
    float range;     // metres
    float margin;    // tiles are generated this much before they can be seen
    int32_t window;  // tiles per side kept in memory
    uint32_t vertices;
    bool trees, bushes, farMesh;
};
// Vertices: what a completely overgrown area needs, except near plants, whose size varies (24 to 308 vertices): 110 per
// lattice cell. Tiles kept at the same time: 37 near plants, 46 grass of one colour, 77 bush cards, 251 tree cards.
constexpr uint32_t kGrassTileVertices = 16u * 16u * kGrassVertices;
constexpr float kKeepMargin = 1.25f; // x margin: tiles are dropped beyond this
constexpr TileKindRule kRules[kTileKinds] = {
    {80, kNearEnd, 40.0f, 6, 65536u, true, true, false},
    {16, 58.5f, 12.0f, 11, 51u * kGrassTileVertices, false, false, false},
    {16, 58.5f, 12.0f, 11, 51u * kGrassTileVertices, false, false, false},
    {80, 275.0f, 40.0f, 9, 6144u, false, true, true},
    {160, 1250.0f, 40.0f, 18, 65536u, true, false, true},
};
constexpr int32_t kLatticeMetres = static_cast<int32_t>(kVegetationLatticeMeters);

struct Placed
{
    Vec3f base;
    float radius;
    uint16_t firstVertex;
    uint8_t type; // 0-based
    VegetationLayer layer;
    float scale;
    VegetationTrunk trunk;
};

struct Tile
{
    int32_t x = INT32_MIN, z = INT32_MIN;
    bool canopy = false;
    uint32_t firstVertex = 0, vertexCount = 0;
    float minY = 0.0f, maxY = 0.0f;
    Vec3f middle = {0.0f, 0.0f, 0.0f}; // of a sphere around all plants
    float reach = 0.0f;
    std::vector<Placed> plants;
    std::vector<VegetationTrunk> trunks; // the solid ones of them, in their order
};

// First-fit allocator of a vertex buffer. Ranges are reused once the GPU can no longer read them.
class VertexArena
{
public:
    VertexBuffer* buffer = nullptr;

    bool Create(Renderer* r, uint32_t vertices)
    {
        buffer = r->CreateVertexBuffer(vertices * kVegetationVertexStride,
                                       BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        // From the start, or the first tile of its kind, which may come minutes into a race, takes a lock beside the submit thread.
        gxm::MarkVertexBufferD3dColorSwapped(buffer, kRotshapeDecl);
        free_.assign(1u, {0u, vertices});
        return buffer != nullptr;
    }
    bool Allocate(uint32_t count, uint32_t* first)
    {
        for (size_t i = 0; i < free_.size(); ++i)
            if (free_[i].count >= count)
            {
                *first = free_[i].first;
                free_[i].first += count;
                free_[i].count -= count;
                if (free_[i].count == 0u)
                    free_.erase(free_.begin() + static_cast<ptrdiff_t>(i));
                return true;
            }
        return false;
    }
    void Free(uint32_t first, uint32_t count, uint32_t frame)
    {
        if (count > 0u)
            retired_.push_back({{first, count}, frame});
    }
    void Recycle(uint32_t frame)
    {
        size_t n = 0;
        while (n < retired_.size() && (gArenaCheck.get() == 2 || frame - retired_[n].frame > FUELGX_DISPLAY_BUFFERS))
            Insert(retired_[n++].range);
        retired_.erase(retired_.begin(), retired_.begin() + static_cast<ptrdiff_t>(n));
    }
    // `vertices` already has its D3DCOLOR elements in R, G, B, A order.
    bool Write(uint32_t first, const std::vector<uint8_t>& vertices)
    {
        return gxm::WriteUnusedVertices(buffer, first * kVegetationVertexStride, vertices.data(),
                                        static_cast<uint32_t>(vertices.size()), kRotshapeDecl);
    }

private:
    struct Range { uint32_t first, count; };
    struct Retired { Range range; uint32_t frame; };
    void Insert(Range r)
    {
        size_t i = 0;
        while (i < free_.size() && free_[i].first < r.first)
            ++i;
        free_.insert(free_.begin() + static_cast<ptrdiff_t>(i), r);
        if (i + 1u < free_.size() && free_[i].first + free_[i].count == free_[i + 1u].first)
        {
            free_[i].count += free_[i + 1u].count;
            free_.erase(free_.begin() + static_cast<ptrdiff_t>(i + 1u));
        }
        if (i > 0u && free_[i - 1u].first + free_[i - 1u].count == free_[i].first)
        {
            free_[i - 1u].count += free_[i].count;
            free_.erase(free_.begin() + static_cast<ptrdiff_t>(i));
        }
    }
    std::vector<Range> free_;
    std::vector<Retired> retired_;
};

// The axis cards turn around to (CAM_WSIDE): screen left. The normals of the first two planes are symmetric to it.
Vec3f CardSide(const WorldCullView& view)
{
    const Vec4f &a = view.planes[0], &b = view.planes[1];
    const Vec3f d = {b.x - a.x, b.y - a.y, b.z - a.z};
    const float n = 1.0f / sqrtf(d.x * d.x + d.y * d.y + d.z * d.z);
    return {d.x * n, d.y * n, d.z * n};
}

void SwapRedBlue(std::vector<uint8_t>* vertices)
{
    for (size_t i = 0; i < vertices->size(); i += kVegetationVertexStride)
        for (const size_t color : {20u, 28u, 32u})
            std::swap((*vertices)[i + color], (*vertices)[i + color + 2u]);
}

} // namespace

struct RetailVegetationRenderer::Impl
{
    struct Part { const VegetationMeshPart* mesh; uint8_t texture; };
    struct TypeInfo
    {
        std::vector<Part> parts[2]; // near, far
        uint32_t vertices[2] = {};
        float radius[2] = {}; // of the unscaled mesh around the foot of the plant
        VegetationCrown crown; // trees
    };
    struct Ref { uint16_t baseVertex; uint8_t batch; uint8_t layer; uint8_t type, part; bool far; float towards; }; // metres towards the light (casters)
    // plain: completely beyond the shadow range, drawn with the shader without shadows.
    // dark: outside the headlights' beam (headlights.h).
    struct Batch { uint32_t kind; uint8_t texture, fade; bool plain, dark; uint32_t indices, cursor; };

    Renderer* renderer = nullptr;
    RetailVegetation veg;
    std::unique_ptr<VegetationCanopy> canopy;
    GxmUploadedScene textures; // records only, the pixels are on the GPU
    std::vector<TypeInfo> types[2];
    VertexArena arena[kTileKinds];
    std::vector<Tile> tiles[kTileKinds];
    IndexBuffer* indexBuffer[kIndexBuffers] = {};
    uint32_t indicesUsed = 0;
    EngineMesh meshes[kIndexBuffers][kMaxBatches];
    uint32_t meshesUsed = 0;
    uint32_t frame = 0;
    Vec3f eye = {1e9f, 0.0f, 1e9f};
    float windX[4] = {}, windZ[4] = {};
    float fadeTable[kFadeCount][2] = {};
    float cardsFrom = kNearEnd; // where the near meshes end
    VegetationDrawStats stats;
    float trees = 0.0f, meadow = 0.0f;
    std::vector<VegetationCrown> crowns; // of the types of trees
    uint32_t treesSerial = 0u;
    uint32_t surroundingsDue = 0; // frame

    // The tile being generated. The worker owns it, `vertices` and `veg` from `wake` to `done`: the first point of a
    // new area walks the roads around it, which takes far longer than a frame can spare.
    uint32_t buildKind = kTileKinds;
    Tile build;
    SceUID thread = -1, wake = -1, done = -1;
    WorkerPriority priority;
    bool working = false;
    ArenaWatch<kIndexBuffers> watch;
    uint32_t blockedUntil[kTileKinds] = {}; // frame; the buffer of this kind had no room
    bool settling = false; // after a jump the main thread waits for the tiles
    uint32_t built = 0u;   // tiles since the start
    bool quit = false;
    std::vector<uint8_t> vertices;

    struct GrassRef { uint32_t firstVertex, tufts; uint8_t batch; };
    std::vector<Ref> refs;
    std::vector<GrassRef> grassRefs;
    uint8_t grassTexture = 0;
    std::vector<Batch> batches;
    // Prepared per-frame state for worker-thread culling/index generation.
    WorldCullView prepMainView = {};
    WorldCullView prepShadowViews[4] = {};
    uint32_t prepShadowMask = 0u;
    uint16_t* prepOut = nullptr;
    uint32_t prepNewIndicesUsed = 0u;
    uint32_t prepDropped = 0u;
    bool prepLocked = false;
    bool prepMainReady = false;
    std::vector<Batch> prepShadowBatches[4], prepMainBatches;

    const Tile& Slot(uint32_t kind, int32_t x, int32_t z) const { return const_cast<Impl*>(this)->Slot(kind, x, z); }
    Tile& Slot(uint32_t kind, int32_t x, int32_t z)
    {
        const int32_t n = kRules[kind].window;
        return tiles[kind][static_cast<size_t>(RingSlot(z, n) * n + RingSlot(x, n))];
    }
    static float TileMeters(uint32_t kind) { return static_cast<float>(kRules[kind].metres); }
    // Smallest and largest horizontal distance of a point to a tile.
    static void TileDistance(uint32_t kind, int32_t x, int32_t z, const Vec3f& p, float* lo, float* hi)
    {
        const float size = TileMeters(kind);
        const float x0 = static_cast<float>(x) * size - p.x, z0 = static_cast<float>(z) * size - p.z;
        const float x1 = x0 + size, z1 = z0 + size;
        const float nx = fmaxf(fmaxf(x0, -x1), 0.0f), nz = fmaxf(fmaxf(z0, -z1), 0.0f);
        const float fx = fmaxf(-x0, x1), fz = fmaxf(-z0, z1);
        *lo = sqrtf(nx * nx + nz * nz);
        *hi = sqrtf(fx * fx + fz * fz);
    }

    // Grass tiles take equal blocks, so the free room never falls into pieces.
    static uint32_t ArenaVertices(uint32_t kind, uint32_t vertices)
    {
        return IsGrass(kind) && vertices > 0u ? kGrassTileVertices : vertices;
    }
    void Drop(uint32_t kind, Tile* t)
    {
        arena[kind].Free(t->firstVertex, ArenaVertices(kind, t->vertexCount), frame);
        t->x = t->z = INT32_MIN;
        t->vertexCount = 0u;
        t->plants.clear();
        t->trunks.clear();
    }

    bool LoadTextures(const SharedArchiveCatalog& catalog, std::vector<uint8_t>* textureOfAtlas);
    struct Pick
    {
        uint32_t kind = kTileKinds; // none
        int32_t x = 0, z = 0;
        bool canopy = false;
        bool operator==(const Pick& o) const { return kind == o.kind && x == o.x && z == o.z && canopy == o.canopy; }
    };
    // kStep: `ringstep` 1
    template <bool kStep> Pick FindTile(uint32_t firstKind, uint32_t lastKind) const;
    template <bool kStep> uint32_t Missing() const;
    bool PickTile(uint32_t firstKind, uint32_t lastKind);
    uint32_t CountMissing();
    bool StartWorker();
    void StopWorker();
    static int WorkerMain(SceSize size, void* arg);
    void BuildTile();
    void BuildCell(int32_t cx, int32_t cz);
    void Commit();
    // `solidTo`: how far plants are drawn that only their solid trunk keeps in the picture (trees; bushes go to `to`)
    void Gather(uint32_t kind, const Tile& t, const WorldCullView& view, FadeRange fade, float from, float to,
                float bushCap = 1e9f, float treeCap = 1e9f, float solidTo = kSolidTreeEnd);
    void GatherMainView(const WorldCullView& view);
    void GatherShadowView(const WorldCullView& view);
    void SortByLight();
    bool WriteBatches(uint16_t* out, uint32_t* cursorInOut, uint32_t* meshesInOut, uint32_t* droppedInOut);
    void CommitBatches(const WorldCullView& view, const std::vector<Batch>& list, bool shadow, uint8_t variant);
    void Submit(const WorldCullView& view, bool shadow, uint8_t variant);
    uint8_t BatchOf(uint32_t kind, uint8_t texture, uint8_t fade, bool plain, bool dark);
};

RetailVegetationRenderer::RetailVegetationRenderer() = default;
RetailVegetationRenderer::~RetailVegetationRenderer() { Release(); }

bool RetailVegetationRenderer::Ready() const { return impl_ != nullptr; }

const RetailVegetation* RetailVegetationRenderer::World() const { return impl_ ? &impl_->veg : nullptr; }

VegetationCanopy* RetailVegetationRenderer::Canopy() { return impl_ ? impl_->canopy.get() : nullptr; }

const VegetationDrawStats& RetailVegetationRenderer::Stats() const
{
    static const VegetationDrawStats kNone;
    return impl_ ? impl_->stats : kNone;
}

// ---------------------------------------------------------------------------------------------------------
// Loading
// ---------------------------------------------------------------------------------------------------------

bool RetailVegetationRenderer::Impl::LoadTextures(const SharedArchiveCatalog& catalog,
                                                  std::vector<uint8_t>* textureOfAtlas)
{
    std::vector<uint32_t> bitmaps;
    std::vector<DpcMaterial> materials;
    for (const uint32_t link : veg.atlasMaterialLinkIds)
    {
        DpcMaterial m;
        if (!catalog.FindMaterialByLinkId(link, &m))
        {
            FUELGX_LOG("vegetation: material %08X not found\n", static_cast<unsigned>(link));
            return false;
        }
        size_t i = 0;
        while (i < bitmaps.size() && bitmaps[i] != m.textureLinkIds[0])
            ++i;
        if (i == bitmaps.size())
        {
            bitmaps.push_back(m.textureLinkIds[0]);
            materials.push_back(m);
        }
        textureOfAtlas->push_back(static_cast<uint8_t>(i));
    }

    // One record per bitmap and one material that only differs in it.
    textures.handleBase = kHandleBase;
    textures.bitmapLinkIds = bitmaps;
    textures.bitmapStorage.assign(bitmaps.size() * bitmap::kRecordBytes, 0u);
    textures.materialStorage.assign(bitmaps.size() * kMaterialRecordBytes, 0u);
    const int16_t noSlot = -1;
    for (size_t i = 0; i < bitmaps.size(); ++i)
        memcpy(textures.bitmapStorage.data() + i * bitmap::kRecordBytes + bitmap::kOffSlot, &noSlot, 2u);
    for (size_t i = 0; i < bitmaps.size(); ++i)
    {
        DpcBitmap b;
        if (!catalog.FetchBitmapByLinkId(bitmaps[i], &b) || b.pixels.empty())
        {
            FUELGX_LOG("vegetation: bitmap %08X not found\n", static_cast<unsigned>(bitmaps[i]));
            return false;
        }
        uint8_t* rec = textures.bitmapStorage.data() + i * bitmap::kRecordBytes;
        const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(b.pixels.data()));
        crowns.resize(veg.trees.size());
        for (size_t t = 0; t < veg.trees.size() && b.formatCode == 16u; ++t)
            if (!veg.trees[t].farMesh.parts.empty() && (*textureOfAtlas)[veg.trees[t].farMesh.parts[0].atlas] == i)
                crowns[t] = CrownOfCard(veg.trees[t].farMesh.parts[0], b.pixels.data(), b.pixels.size(), b.width, b.height);
        memcpy(rec + bitmap::kOffNameHash, &b.nameCrc, 4u);
        memcpy(rec + bitmap::kOffData, &data, 4u);
        memcpy(rec + 0x12u, b.rawHeader28, sizeof(b.rawHeader28));
        // Creates the GPU copy now, the pixels go away with `b`.
        if (gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(rec), nullptr) == kNoTextureSlot)
            return false;
        const uint32_t gone = 0u;
        memcpy(rec + bitmap::kOffData, &gone, 4u);

        uint8_t* mat = textures.materialStorage.data() + i * kMaterialRecordBytes;
        const uint32_t handle = kHandleBase + static_cast<uint32_t>(i);
        const uint16_t diffuseOnly = 1u;
        memcpy(mat + 0x04u, &materials[i].nameCrc, 4u);
        memcpy(mat + 0x0Cu, materials[i].rawParams, sizeof(materials[i].rawParams));
        memcpy(mat + bitmap::kMatOffTextureHandle0, &handle, 4u);
        memcpy(mat + 0x44u, &diffuseOnly, 2u);
    }
    RegisterUploadedSceneHandles(&textures);
    return true;
}

bool RetailVegetationRenderer::Init(Renderer* r, const WorldTerrain& terrain, const SharedArchiveCatalog& catalog,
                                    std::vector<VegetationClearing> clearings)
{
    Release();
    impl_.reset(new (std::nothrow) Impl());
    if (!impl_)
        return false;
    Impl& s = *impl_;
    s.renderer = r;
    std::vector<uint8_t> textureOfAtlas;
    bool ok = s.veg.Load(terrain, MakeTerrainCatalogBridge(&catalog));
    if (!ok)
        FUELGX_LOG("vegetation: %s\n", s.veg.problem);
    else
        s.veg.SetClearings(std::move(clearings));
    ok = ok && s.LoadTextures(catalog, &textureOfAtlas);
    if (ok)
        s.grassTexture = textureOfAtlas[s.veg.grassAtlas];
    for (uint32_t kind = 0; kind < kTileKinds; ++kind)
    {
        ok = ok && s.arena[kind].Create(r, kRules[kind].vertices);
        s.tiles[kind].resize(static_cast<size_t>(kRules[kind].window) * static_cast<size_t>(kRules[kind].window));
    }
    for (IndexBuffer*& ib : s.indexBuffer)
    {
        ib = ok ? r->CreateIndexBuffer(kIndicesPerFrame, BufferPoolManaged | BufferDynamic | BufferWriteOnly) : nullptr;
        ok = ok && ib;
    }
    if (!ok)
    {
        Release();
        return false;
    }
    for (int layer = 0; layer < 2; ++layer)
        for (const VegetationType& type : layer ? s.veg.bushes : s.veg.trees)
        {
            Impl::TypeInfo info;
            for (int far = 0; far < 2; ++far)
            {
                // A bush without a near mesh shows its card at every distance.
                const bool card = far != 0 || type.nearMesh.parts.empty();
                for (const VegetationMeshPart& part : (card ? type.farMesh : type.nearMesh).parts)
                {
                    info.parts[far].push_back({&part, textureOfAtlas[part.atlas]});
                    info.vertices[far] += static_cast<uint32_t>(part.vertices.size());
                    for (const VegetationMeshVertex& v : part.vertices)
                        info.radius[far] = fmaxf(info.radius[far],
                                                 sqrtf(v.pos.x * v.pos.x + v.pos.y * v.pos.y + v.pos.z * v.pos.z) +
                                                     sqrtf(v.side * v.side + v.up * v.up));
                }
            }
            if (layer == 0 && s.types[0].size() < s.crowns.size())
                info.crown = s.crowns[s.types[0].size()];
            s.types[layer].push_back(static_cast<Impl::TypeInfo&&>(info));
        }
    s.canopy.reset(new VegetationCanopy(s.veg));
    if (!s.StartWorker())
    {
        FUELGX_LOG("vegetation: cannot start the worker\n");
        Release();
        return false;
    }
    return true;
}

void RetailVegetationRenderer::Release()
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    s.StopWorker();
    for (VertexArena& a : s.arena)
        if (a.buffer)
            s.renderer->DestroyVertexBuffer(a.buffer);
    for (IndexBuffer* ib : s.indexBuffer)
        if (ib)
            s.renderer->DestroyIndexBuffer(ib);
    ReleaseUploadedScene(s.renderer, &s.textures);
    impl_.reset();
}

// ---------------------------------------------------------------------------------------------------------
// Generation
// ---------------------------------------------------------------------------------------------------------

static void RingStepWrong(uint32_t* said, const char* what, int32_t now, int32_t stepped)
{
    if ((*said)++ < 5u)
        FUELGX_LOG("FAIL ringstep: %s %d, not %d\n", what, static_cast<int>(now), static_cast<int>(stepped));
}

// kStep, `ringstep` 1: also passes over a tile that is there and needs nothing before its distance is worked out.
template <bool kStep>
RetailVegetationRenderer::Impl::Pick RetailVegetationRenderer::Impl::FindTile(uint32_t firstKind, uint32_t lastKind) const
{
    for (uint32_t kind = firstKind; kind <= lastKind; ++kind)
    {
        if (frame < blockedUntil[kind])
            continue;
        const TileKindRule& rule = kRules[kind];
        const float size = TileMeters(kind);
        const float half = 0.5f * static_cast<float>(rule.window - 1); // the viewer in the middle, for odd windows too
        const int32_t x0 = static_cast<int32_t>(floorf(eye.x / size - half));
        const int32_t z0 = static_cast<int32_t>(floorf(eye.z / size - half));
        const RingStep firstColumn(x0, rule.window);
        RingStep row(z0, rule.window);
        float best = 1e9f;
        Pick pick;
        for (int32_t z = z0; z < z0 + rule.window; ++z, ++row)
        {
            const Tile* const tilesOfRow = tiles[kind].data() + *row * rule.window;
            RingStep column = firstColumn;
            for (int32_t x = x0; x < x0 + rule.window; ++x, ++column)
            {
                if (IsGrass(kind) && ((x + z) & 1) != static_cast<int32_t>(kind - kGrassEven))
                    continue;
                const Tile& t = kStep ? tilesOfRow[*column] : Slot(kind, x, z);
                const bool there = t.x == x && t.z == z;
                if (kStep && there && t.canopy)
                    continue;
                float lo, hi;
                TileDistance(kind, x, z, eye, &lo, &hi);
                if (lo >= rule.range + rule.margin || lo >= best)
                    continue;
                if (there && (t.canopy || lo > kCanopyMeters - rule.margin))
                    continue;
                best = lo;
                pick.kind = kind;
                pick.x = x;
                pick.z = z;
                pick.canopy = lo < kCanopyMeters;
            }
        }
        if (best < 1e9f)
            return pick;
    }
    return Pick();
}

bool RetailVegetationRenderer::Impl::PickTile(uint32_t firstKind, uint32_t lastKind)
{
    const int step = g_ringStep.get();
    const Pick pick = step == 1 ? FindTile<true>(firstKind, lastKind) : FindTile<false>(firstKind, lastKind);
    if (step > 1)
    {
        Pick other = FindTile<true>(firstKind, lastKind);
        other.x += step == 3 ? 1 : 0;
        static uint32_t said = 0u;
        if (!(other == pick))
            RingStepWrong(&said, "next tile", pick.x, other.x);
    }
    if (pick.kind == kTileKinds)
        return false;
    buildKind = pick.kind;
    build.x = pick.x;
    build.z = pick.z;
    build.canopy = pick.canopy;
    build.plants.clear();
    vertices.clear();
    return true;
}

template <bool kStep> uint32_t RetailVegetationRenderer::Impl::Missing() const
{
    uint32_t missing = 0;
    for (uint32_t kind = 0; kind < kTileKinds; ++kind)
    {
        const TileKindRule& rule = kRules[kind];
        const float size = TileMeters(kind);
        const int32_t x0 = static_cast<int32_t>(floorf((eye.x - rule.range) / size));
        const int32_t x1 = static_cast<int32_t>(floorf((eye.x + rule.range) / size));
        const int32_t z0 = static_cast<int32_t>(floorf((eye.z - rule.range) / size));
        const int32_t z1 = static_cast<int32_t>(floorf((eye.z + rule.range) / size));
        const RingStep firstColumn(x0, rule.window);
        RingStep row(z0, rule.window);
        for (int32_t z = z0; z <= z1; ++z, ++row)
        {
            const Tile* const tilesOfRow = tiles[kind].data() + *row * rule.window;
            RingStep column = firstColumn;
            for (int32_t x = x0; x <= x1; ++x, ++column)
            {
                if (IsGrass(kind) && ((x + z) & 1) != static_cast<int32_t>(kind - kGrassEven))
                    continue;
                const Tile& t = kStep ? tilesOfRow[*column] : Slot(kind, x, z);
                if (kStep && t.x == x && t.z == z)
                    continue;
                float lo, hi;
                TileDistance(kind, x, z, eye, &lo, &hi);
                missing += lo < rule.range && (t.x != x || t.z != z) ? 1u : 0u;
            }
        }
    }
    return missing;
}

uint32_t RetailVegetationRenderer::Impl::CountMissing()
{
    const int step = g_ringStep.get();
    const uint32_t missing = step == 1 ? Missing<true>() : Missing<false>();
    if (step > 1)
    {
        const uint32_t other = Missing<true>() + (step == 3 ? 1u : 0u);
        static uint32_t said = 0u;
        if (other != missing)
            RingStepWrong(&said, "missing tiles", static_cast<int32_t>(missing), static_cast<int32_t>(other));
    }
    return missing;
}

int RetailVegetationRenderer::Impl::WorkerMain(SceSize, void* arg)
{
    Impl& s = **static_cast<Impl**>(arg);
    while (sceKernelWaitSema(s.wake, 1, nullptr) >= 0 && !s.quit)
    {
        s.BuildTile();
        sceKernelSignalSema(s.done, 1);
    }
    return 0;
}

bool RetailVegetationRenderer::Impl::StartWorker()
{
    wake = sceKernelCreateSema("fuelgx_plants_wake", 0, 0, 1, nullptr);
    done = sceKernelCreateSema("fuelgx_plants_done", 0, 0, 1, nullptr);
    // Below the game and the audio, on any core that is free.
    priority = WorkerPriority(fuelgx::load_turn::LoadPriority(sceKernelGetThreadCurrentPriority()) + 8);
    thread = sceKernelCreateThread("fuelgx_plants", WorkerMain, priority.Usual(), 128 * 1024, 0, 0, nullptr);
    fuelgx::perf::PlaceWorker(thread, "plants");
    Impl* self = this;
    return wake >= 0 && done >= 0 && thread >= 0 && sceKernelStartThread(thread, sizeof(self), &self) >= 0;
}

void RetailVegetationRenderer::Impl::StopWorker()
{
    if (thread >= 0)
    {
        quit = true;
        sceKernelSignalSema(wake, 1);
        sceKernelWaitThreadEnd(thread, nullptr, nullptr);
        sceKernelDeleteThread(thread);
    }
    if (wake >= 0)
        sceKernelDeleteSema(wake);
    if (done >= 0)
        sceKernelDeleteSema(done);
}

void RetailVegetationRenderer::Impl::BuildTile()
{
    const int32_t metres = kRules[buildKind].metres, n = metres / kLatticeMetres;
    if (IsGrass(buildKind))
        veg.EmitGrass(build.x * metres, build.z * metres, metres, &vertices);
    else
    for (int32_t z = 0; z < n; ++z)
        for (int32_t x = 0; x < n; ++x)
            BuildCell(build.x * n + x, build.z * n + z);
    SwapRedBlue(&vertices);
}

void RetailVegetationRenderer::Impl::BuildCell(int32_t cx, int32_t cz)
{
    const TileKindRule& rule = kRules[buildKind];
    const int far = rule.farMesh ? 1 : 0;
    for (const VegetationLayer layer : {VegetationLayer::Trees, VegetationLayer::Bushes})
    {
        if (!(layer == VegetationLayer::Trees ? rule.trees : rule.bushes))
            continue;
        const VegetationPlant plant = veg.PlantAt(layer, cx, cz);
        if (plant.type == 0u)
            continue;
        const TypeInfo& info = types[static_cast<size_t>(layer)][plant.type - 1u];
        if (info.vertices[far] == 0u)
            continue;
        const VegetationTransform t = veg.TransformOf(layer, plant);
        const float light = veg.GroundLight(plant.pos.x, plant.pos.z, build.canopy);
        const size_t first = vertices.size() / kVegetationVertexStride;
        size_t at = vertices.size();
        vertices.resize(at + info.vertices[far] * kVegetationVertexStride);
        for (const Part& part : info.parts[far])
        {
            EmitVegetationPart(*part.mesh, t, light, vertices.data() + at);
            at += part.mesh->vertices.size() * kVegetationVertexStride;
        }
        build.plants.push_back({t.base, info.radius[far] * t.scale, static_cast<uint16_t>(first),
                                static_cast<uint8_t>(plant.type - 1u), layer, t.scale,
                                veg.TrunkOf(layer, plant.type, plant.pos, t.scale)});
    }
}

void RetailVegetationRenderer::Impl::Commit()
{
    Tile& t = Slot(buildKind, build.x, build.z);
    Drop(buildKind, &t);
    build.vertexCount = static_cast<uint32_t>(vertices.size() / kVegetationVertexStride);
    build.firstVertex = 0u;
    if (build.vertexCount > 0u)
    {
        if (!arena[buildKind].Allocate(ArenaVertices(buildKind, build.vertexCount), &build.firstVertex))
        {
            // The farthest tile gives way if this one is nearer. Try again when the retired ranges are free.
            float lo, hi, farthest;
            TileDistance(buildKind, build.x, build.z, eye, &farthest, &hi);
            Tile* victim = nullptr;
            for (Tile& other : tiles[buildKind])
                if (other.vertexCount > 0u)
                {
                    TileDistance(buildKind, other.x, other.z, eye, &lo, &hi);
                    if (lo > farthest)
                    {
                        farthest = lo;
                        victim = &other;
                    }
                }
            if (victim)
                Drop(buildKind, victim);
            blockedUntil[buildKind] = frame + FUELGX_DISPLAY_BUFFERS + 2u;
            stats.dropped += 1u;
            buildKind = kTileKinds;
            return;
        }
        CheckArenaWrite(&watch, "plants", frame, arena[buildKind].buffer, build.firstVertex, build.vertexCount);
        arena[buildKind].Write(build.firstVertex, vertices);
    }
    build.minY = 1e9f;
    build.maxY = -1e9f;
    if (IsGrass(buildKind))
        for (size_t at = 0; at < vertices.size(); at += kGrassVertices * kVegetationVertexStride)
        {
            float y;
            memcpy(&y, vertices.data() + at + 4u, 4u);
            build.minY = fminf(build.minY, y);
            build.maxY = fmaxf(build.maxY, y + kGrassTall);
        }
    for (Placed& p : build.plants)
    {
        p.firstVertex = static_cast<uint16_t>(p.firstVertex + build.firstVertex);
        build.minY = fminf(build.minY, p.base.y - p.radius);
        build.maxY = fmaxf(build.maxY, p.base.y + p.radius);
    }
    t.x = build.x;
    t.z = build.z;
    t.canopy = build.canopy;
    t.firstVertex = build.firstVertex;
    t.vertexCount = build.vertexCount;
    t.minY = build.minY;
    t.maxY = build.maxY;
    if (!IsGrass(buildKind))
    {
        const float size = TileMeters(buildKind);
        t.middle = {(static_cast<float>(build.x) + 0.5f) * size, 0.5f * (build.minY + build.maxY), (static_cast<float>(build.z) + 0.5f) * size};
        t.reach = 0.0f;
        for (const Placed& p : build.plants)
        {
            const float dx = p.base.x - t.middle.x, dy = p.base.y - t.middle.y, dz = p.base.z - t.middle.z;
            t.reach = fmaxf(t.reach, sqrtf(dx * dx + dy * dy + dz * dz) + p.radius);
        }
    }
    t.plants.assign(build.plants.begin(), build.plants.end());
    t.trunks.clear();
    for (const Placed& p : t.plants)
        if (p.trunk.radius > 0.0f)
            t.trunks.push_back(p.trunk);
    treesSerial += buildKind == kTreeCards;
    ++built;
    buildKind = kTileKinds;
}

bool RetailVegetationRenderer::GoFirst(bool on) { return !impl_ || impl_->priority.Set(impl_->thread, on ? -2 : 0); }

bool RetailVegetationRenderer::CanUpdateAhead(const Vec3f& eye) const
{
    if (!impl_ || impl_->settling || !isfinite(eye.x) || !isfinite(eye.z))
        return false;
    const float jx = eye.x - impl_->eye.x, jz = eye.z - impl_->eye.z;
    return jx * jx + jz * jz <= kJumpMeters * kJumpMeters;
}

uint32_t RetailVegetationRenderer::BuiltTiles() const { return impl_ ? impl_->built : 0u; }

void RetailVegetationRenderer::FillNow()
{
    if (impl_)
        impl_->settling = true;
}

void RetailVegetationRenderer::Update(const Vec3f& eye, float timeSeconds, const std::function<void()>& between)
{
    if (!impl_ || !isfinite(eye.x) || !isfinite(eye.z))
        return;
    Impl& s = *impl_;
    const uint64_t start = sceKernelGetProcessTimeWide();
    ++s.frame;
    s.indicesUsed = 0u;
    s.meshesUsed = 0u;
    s.stats = VegetationDrawStats();
    const float jx = eye.x - s.eye.x, jz = eye.z - s.eye.z;
    s.settling = s.settling || jx * jx + jz * jz > kJumpMeters * kJumpMeters;
    s.eye = eye;
    s.canopy->SetEye(eye);

    // Tiles behind the viewer make room first.
    for (uint32_t kind = 0; kind < kTileKinds; ++kind)
    {
        s.arena[kind].Recycle(s.frame);
        for (Tile& t : s.tiles[kind])
        {
            if (t.x == INT32_MIN)
                continue;
            float lo, hi;
            Impl::TileDistance(kind, t.x, t.z, eye, &lo, &hi);
            if (lo > kRules[kind].range + kKeepMargin * kRules[kind].margin)
                s.Drop(kind, &t);
            else
                s.stats.plants += static_cast<uint32_t>(t.plants.size());
        }
    }
    for (;;)
    {
        if (s.working)
        {
            if (s.settling)
            {
                if (between)
                    between();
                sceKernelWaitSema(s.done, 1, nullptr);
            }
            else if (sceKernelPollSema(s.done, 1) < 0)
                break;
            s.working = false;
            s.Commit();
        }
        if (s.frame >= s.surroundingsDue) // `veg` belongs to this thread here
        {
            s.surroundingsDue = s.frame + 8u;
            Vec3f normal;
            s.veg.SmoothHeight(eye.x, eye.z, &normal);
            s.trees = s.veg.Density(eye.x, eye.z, normal);
            s.meadow = s.veg.MeadowNoise(eye.x, eye.z);
        }
        if (!s.PickTile(0u, kTileKinds - 1u))
        {
            bool blocked = false; // has room again in a few frames
            for (const uint32_t until : s.blockedUntil)
                blocked = blocked || s.frame < until;
            s.settling = s.settling && blocked;
            break;
        }
        s.working = true;
        sceKernelSignalSema(s.wake, 1);
    }
    s.stats.missingTiles = s.CountMissing();
    s.stats.updateMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);

    // Two gusts that turn slowly (0x0077A3B0).
    const float t = fmodf(timeSeconds, 3600.0f);
    const auto gust = [](float slow, float fast, float middle) {
        return (0.25f * (sinf(slow) + 1.0f) + 0.05f * (sinf(fast) + 1.0f) + 0.2f * (sinf(middle) + 1.0f)) * 0.00625f;
    };
    const float a = gust(t * 0.3f, t * 10.0f, t * 4.0f);
    const float b = gust((t + 0.5f) * 0.5f, (t + 11.0f) * 8.0f, (t + 5.0f) * 6.0f);
    const float angle = cosf(t * 0.5f);
    s.windX[0] = cosf(angle) * a;
    s.windX[2] = sinf(angle) * a;
    s.windZ[0] = cosf(cosf((t + 1.0f) * 0.5f)) * b;
    s.windZ[2] = sinf(angle) * b;
    s.windX[3] = s.windZ[3] = 1.0f;
}

void RetailVegetationRenderer::Surroundings(float* trees, float* meadow) const
{
    *trees = impl_ ? impl_->trees : 0.0f;
    *meadow = impl_ ? impl_->meadow : 0.0f;
}

uint32_t RetailVegetationRenderer::CollectTrunks(const Vec3f& point, float reach, VegetationTrunk* out,
                                                 uint32_t maxTrunks) const
{
    uint32_t count = 0;
    if (!impl_)
        return count;
    const float size = Impl::TileMeters(kNearPlants), far = reach + kVegetationLatticeMeters;
    for (const Tile& t : impl_->tiles[kNearPlants])
    {
        if (t.trunks.empty())
            continue;
        // Plants stand up to a lattice step beside their tile.
        const float x0 = static_cast<float>(t.x) * size - point.x, z0 = static_cast<float>(t.z) * size - point.z;
        if (x0 > far || z0 > far || x0 + size < -far || z0 + size < -far)
            continue;
        for (const VegetationTrunk& trunk : t.trunks)
        {
            const float dx = trunk.foot.x - point.x, dz = trunk.foot.z - point.z;
            if (dx * dx + dz * dz < reach * reach)
            {
                if (count == maxTrunks)
                    return count;
                out[count++] = trunk;
            }
        }
    }
    return count;
}

bool RetailVegetationRenderer::CollectTrees(uint32_t* from, uint32_t count, std::vector<ShadeTree>* out) const
{
    constexpr float kLeastTall = 10.0f, kLeastWide = 2.5f; // metres: smaller ones are lost between the cells of the map
    if (!impl_)
        return true;
    const std::vector<Tile>& tiles = impl_->tiles[kTreeCards];
    for (; *from < tiles.size() && count > 0u; ++*from)
    {
        const Tile& t = tiles[*from];
        if (t.x == INT32_MIN || t.plants.empty())
            continue;
        --count;
        for (const Placed& p : t.plants)
        {
            const VegetationCrown& crown = impl_->types[0][p.type].crown;
            if (crown.leafy && crown.height * p.scale >= kLeastTall && crown.radius * p.scale >= kLeastWide)
                out->push_back({p.base, crown.height * p.scale, crown.radius * p.scale});
        }
    }
    return *from >= tiles.size();
}

uint32_t RetailVegetationRenderer::TreesSerial() const { return impl_ ? impl_->treesSerial : 0u; }

// ---------------------------------------------------------------------------------------------------------
// Drawing
// ---------------------------------------------------------------------------------------------------------

uint8_t RetailVegetationRenderer::Impl::BatchOf(uint32_t kind, uint8_t texture, uint8_t fade, bool plain, bool dark)
{
    for (size_t i = 0; i < batches.size(); ++i)
        if (batches[i].kind == kind && batches[i].texture == texture && batches[i].fade == fade &&
            batches[i].plain == plain && batches[i].dark == dark)
            return static_cast<uint8_t>(i);
    batches.push_back({kind, texture, fade, plain, dark, 0u, 0u});
    return static_cast<uint8_t>(batches.size() - 1u);
}

void RetailVegetationRenderer::Impl::Gather(uint32_t kind, const Tile& t, const WorldCullView& view, FadeRange fade,
                                            float from, float to, float bushCap, float treeCap,
                                            float solidTo)
{
    const int far = kRules[kind].farMesh ? 1 : 0;
    const bool shadow = view.minRadius != 0.0f, solidSeen = solid_check::SolidSeen();
    const int bushPct = VegDensity(false, shadow, gVegDense.get(), gTreeDense.get());
    const int treePct = VegDensity(true, shadow, gVegDense.get(), gTreeDense.get());
    if (std::max(bushPct, treePct) <= 0)
        return;
    const auto note = [&](const Placed& p, solid_check::Fate fate) {
        if (view.minRadius == 0.0f)
            solid_check::NotePlant(p.trunk.foot.x, p.trunk.foot.z, p.layer == VegetationLayer::Bushes, fate);
    };
    for (const Placed& p : t.plants)
    {
        const int dense = p.layer == VegetationLayer::Trees ? treePct : bushPct;
        const bool thinned = dense < 100 && !VegKeepPlantAt(p.base.x, p.base.z, dense);
        if (thinned && !(solidSeen && p.trunk.radius > 0.0f))
        {
            note(p, solid_check::Fate::Thinned);
            continue;
        }
        const bool shortTree = thinned && (p.layer == VegetationLayer::Trees || shadow);
        const float cap = p.layer == VegetationLayer::Bushes ? bushCap : treeCap;
        const float effTo = fminf(fminf(to, cap), shortTree ? solidTo : to);
        if (effTo <= from)
            continue;
        const float dx = p.base.x - eye.x, dz = p.base.z - eye.z;
        const float d2 = dx * dx + dz * dz;
        // The shader fades by the distance of each vertex, so leave room for the extent of the plant.
        const float inner = fmaxf(from - p.radius, 0.0f), outer = effTo + p.radius;
        if (d2 < inner * inner || d2 > outer * outer || p.radius < view.minPlantRadius || !SphereInView(view, p.base, p.radius))
        {
            note(p, d2 > outer * outer ? solid_check::Fate::Faded : solid_check::Fate::OutOfView);
            continue;
        }
        note(p, solid_check::Fate::Drawn);
        const bool plain = view.minRadius == 0.0f && NearestViewDepth(view, p.base, p.radius) > ShadowPlainDepth();
        const bool dark = view.minRadius == 0.0f && HeadlightsOnPlants() && OutsideHeadlightBeam(p.base, p.radius);
        const FadeRange own = shortTree && !shadow && fade != kFadeNear && d2 > cardsFrom * cardsFrom ? kFadeSolid : fade;
        const TypeInfo& info = types[static_cast<size_t>(p.layer)][p.type];
        uint32_t base = p.firstVertex;
        const float towards = -(p.base.x * view.shadowWay.x + p.base.y * view.shadowWay.y + p.base.z * view.shadowWay.z);
        for (size_t k = 0; k < info.parts[far].size(); ++k)
        {
            const Part& part = info.parts[far][k];
            const uint8_t batch = BatchOf(kind, part.texture, own, plain, dark);
            batches[batch].indices += static_cast<uint32_t>(part.mesh->indices.size());
            refs.push_back({static_cast<uint16_t>(base), batch, static_cast<uint8_t>(p.layer), p.type,
                            static_cast<uint8_t>(k), far != 0, towards});
            base += static_cast<uint32_t>(part.mesh->vertices.size());
        }
    }
}

bool RetailVegetationRenderer::Impl::WriteBatches(uint16_t* out, uint32_t* cursorInOut, uint32_t* meshesInOut,
                                                  uint32_t* droppedInOut)
{
    // What does not fit any more is left out by the batch, not the whole view.
    constexpr uint32_t kNoRoom = UINT32_MAX;
    uint32_t total = 0u, kept = 0u;
    const uint32_t baseCursor = *cursorInOut;
    for (Batch& b : batches)
    {
        const bool fits = b.indices > 0u && baseCursor + total + b.indices <= kIndicesPerFrame && *meshesInOut + kept < kMaxBatches;
        b.cursor = fits ? baseCursor + total : kNoRoom;
        total += fits ? b.indices : 0u;
        kept += fits ? 1u : 0u;
        *droppedInOut += !fits && b.indices > 0u ? 1u : 0u;
    }
    if (total == 0u)
    {
        batches.clear();
        return false;
    }
    for (const Ref& ref : refs)
    {
        if (batches[ref.batch].cursor == kNoRoom)
            continue;
        const std::vector<uint16_t>& in = types[ref.layer][ref.type].parts[ref.far ? 1 : 0][ref.part].mesh->indices;
        RebaseIndices(out + batches[ref.batch].cursor, in.data(), static_cast<uint32_t>(in.size()), ref.baseVertex);
        batches[ref.batch].cursor += static_cast<uint32_t>(in.size());
    }
    for (const GrassRef& ref : grassRefs)
    {
        if (batches[ref.batch].cursor == kNoRoom)
            continue;
        uint16_t* dst = out + batches[ref.batch].cursor;
        const int pct = std::min(std::max(gGrassDense.get(), 0), 100);
        uint32_t acc = 50u, emitted = 0u;
        for (uint32_t i = 0, v = ref.firstVertex; i < ref.tufts; ++i, v += kGrassVertices)
        {
            if (pct < 100)
            {
                acc += static_cast<uint32_t>(pct);
                if (acc < 100u)
                    continue;
                acc -= 100u;
            }
            for (uint32_t k = 1; k + 1u < kGrassVertices; ++k)
            {
                *dst++ = static_cast<uint16_t>(v);
                *dst++ = static_cast<uint16_t>(v + k);
                *dst++ = static_cast<uint16_t>(v + k + 1u);
            }
            ++emitted;
        }
        batches[ref.batch].cursor += emitted * kGrassIndices;
    }
    batches.erase(std::remove_if(batches.begin(), batches.end(), [](const Batch& b) { return b.cursor == kNoRoom; }), batches.end());
    *cursorInOut = baseCursor + total;
    *meshesInOut += kept;
    return true;
}

void RetailVegetationRenderer::Impl::CommitBatches(const WorldCullView& view, const std::vector<Batch>& list,
                                                   bool shadow, uint8_t variant)
{
    if (list.empty())
        return;
    const uint32_t slot = frame % kIndexBuffers;
    if (uint8_t* camera = static_cast<uint8_t*>(renderer->AcquireStateBlock(0u)))
    {
        const float eye4[4] = {view.eye.x, view.eye.y, view.eye.z, 1.0f};
        const Vec3f side = CardSide(view);
        const float side4[4] = {side.x, side.y, side.z, 1.0f};
        if (!shadow)
            memcpy(camera + 0x30u, eye4, sizeof(eye4));
        memcpy(camera + 0x50u, side4, sizeof(side4));
    }

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind = cur.kind();
    const uint8_t savedSortA = cur.sortA(), savedSortB = cur.sortB(), savedSortC = cur.sortC();
    const uint8_t savedVariant = cur.variant();
    const uint16_t savedFlags = cur.renderFlags();
    const uint16_t savedMaskOr = cur.featureMaskOr(), savedMaskAnd = cur.featureMaskAnd();
    const float savedDepthKey = cur.depthKey();

    Mat4 identity = {};
    identity.m[0] = identity.m[5] = identity.m[10] = identity.m[15] = 1.0f;
    renderer->SetObjectMatrix(identity);
    cur.setKind(1u);
    cur.setVariant(variant);
    cur.setFeatureMaskOr(1u);
    cur.setFeatureMaskAnd(1u);
    // Alpha test against 128, both sides visible.
    const uint32_t noTestNoCull = flag::kAlphaTestOff | flag::kCullCCW | flag::kCullCW;
    cur.setRenderFlags(static_cast<uint16_t>(((shadow ? savedFlags : flag::kDefault) | flag::kAlphaRef80) & ~noTestNoCull));
    if (!shadow)
        cur.setSort(1u, 0u, 1u);

    const bool ranked = shadow && gCasterOrder.get() > 0 && view.receiverCount > 0u;
    uint8_t rank = 0u;
    for (const Batch& b : list)
    {
        if (ranked)
            RankShadowCasters(++rank);
        if (uint8_t* block = static_cast<uint8_t*>(renderer->AcquireStateBlock(8u)))
        {
            const float fade[4] = {fadeTable[b.fade][0], fadeTable[b.fade][1], 0.0f, 0.0f};
            memcpy(block + 0x10u, fade, sizeof(fade));
            memcpy(block + 0x20u, windX, sizeof(windX));
            memcpy(block + 0x30u, windZ, sizeof(windZ));
        }
        renderer->SetMaterial(reinterpret_cast<const EngineMaterial*>(textures.materialStorage.data() +
                                                                      b.texture * kMaterialRecordBytes));
        EngineMesh& mesh = meshes[slot][meshesUsed++];
        mesh = EngineMesh();
        mesh.stream0 = arena[b.kind].buffer;
        mesh.indices = indexBuffer[slot];
        mesh.primType = PrimitiveTriangleList;
        mesh.shaderId = IsGrass(b.kind) ? kShaderGrass : kShaderPlants;
        mesh.numVertices = kRules[b.kind].vertices;
        mesh.startIndex = b.cursor - b.indices;
        mesh.primCount = b.indices / 3u;
        mesh.stride = static_cast<uint16_t>(kVegetationVertexStride);
        NoteArenaDraw(&watch, frame, mesh);
        cur.setVariant(b.plain ? 6u : variant);
        cur.setDepthKey(fadeTable[b.fade][0]);
        const HeadlightCullScope beam(b.dark);
        renderer->EnqueueDrawItem(&mesh, shadow ? kShadowPass : 0u);
        ++stats.draws;
        stats.triangles += mesh.primCount;
        stats.beamTriangles += shadow || b.dark || !HeadlightsOnPlants() || !HeadlightCullState().lamp ? 0u : mesh.primCount;
    }

    if (ranked)
        RankShadowCasters(0u);
    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVariant);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setDepthKey(savedDepthKey);
}

void RetailVegetationRenderer::Impl::Submit(const WorldCullView& view, bool shadow, uint8_t variant)
{
    const uint32_t slot = frame % kIndexBuffers;
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(indexBuffer[slot], 0u, 0u, gxm::kLockNoOverwrite));
    if (!out)
        return;
    uint32_t cursor = indicesUsed;
    uint32_t meshesCount = meshesUsed;
    uint32_t dropped = 0u;
    const bool ok = WriteBatches(out, &cursor, &meshesCount, &dropped);
    gxm::UnlockIndexBuffer(indexBuffer[slot]);
    indicesUsed = cursor;
    stats.dropped += dropped;
    if (ok)
        CommitBatches(view, batches, shadow, variant);
}

void RetailVegetationRenderer::Impl::GatherMainView(const WorldCullView& view)
{
    refs.clear();
    grassRefs.clear();
    batches.clear();
    memcpy(fadeTable, kFade, sizeof(kFade));
    const int grassReachPct = std::min(std::max(gGrassReach.get(), 0), 100);
    const int grassDensePct = std::min(std::max(gGrassDense.get(), 0), 100);
    int vegReachPct = std::min(std::max(gVegReach.get(), 0), 100);
    int treeReachPct = gTreeReach.get() > 0 ? std::min(gTreeReach.get(), 100) : vegReachPct;
    if (gHazeReach.get() > 0)
    {
        const float trees = kRules[kTreeCards].range, bushes = kRules[kBushCards].range;
        const float seen = RetailHazeReach(CurrentRetailLight(), view.eye, 0.01f * static_cast<float>(gHazeReach.get()), trees);
        treeReachPct = std::min(treeReachPct, static_cast<int>(ceilf(100.0f * seen / trees)));
        vegReachPct = std::min(vegReachPct, static_cast<int>(ceilf(100.0f * fminf(seen, bushes) / bushes)));
    }
    const int treeCardM = std::min(std::max(gTreeCard.get(), 0), 140);
    float farBegin = kFarBegin, nearEnd = kNearEnd;
    VegCardTransition(treeCardM, &farBegin, &nearEnd, fadeTable[kFadeNear], fadeTable[kFadeNearToFar]);
    cardsFrom = nearEnd;
    VegScaleFade(kFade[kFadeGrass][0], kFade[kFadeGrass][1], grassReachPct, &fadeTable[kFadeGrass][0],
                 &fadeTable[kFadeGrass][1]);
    VegScaleFade(kFade[kFadeBushes][0], kFade[kFadeBushes][1], vegReachPct, &fadeTable[kFadeBushes][0],
                 &fadeTable[kFadeBushes][1]);
    VegScaleFade(kFade[kFadeTrees][0], kFade[kFadeTrees][1], treeReachPct, &fadeTable[kFadeTrees][0],
                 &fadeTable[kFadeTrees][1]);
    const float grassRange = kRules[kGrassEven].range * (static_cast<float>(grassReachPct) * 0.01f);
    const float bushEnd = kRules[kBushCards].range * (static_cast<float>(vegReachPct) * 0.01f);
    const float treeEnd = kRules[kTreeCards].range * (static_cast<float>(treeReachPct) * 0.01f);
    for (uint32_t kind = 0; kind < kTileKinds; ++kind)
        for (const Tile& t : tiles[kind])
        {
            if (t.vertexCount == 0u)
                continue;
            const float half = 0.5f * TileMeters(kind), tall = 0.5f * (t.maxY - t.minY);
            const Vec3f centre = {(static_cast<float>(t.x) * 2.0f + 1.0f) * half, 0.5f * (t.minY + t.maxY),
                                  (static_cast<float>(t.z) * 2.0f + 1.0f) * half};
            if (!SphereInView(view, centre, sqrtf(2.0f * half * half + tall * tall)))
                continue;
            float lo, hi;
            TileDistance(kind, t.x, t.z, view.eye, &lo, &hi);
            if (IsGrass(kind))
            {
                if (grassReachPct <= 0 || grassDensePct <= 0 || lo >= grassRange)
                    continue;
                if (view.clearLens && lo < kLensMeters && view.eye.y < t.maxY + kLensMeters)
                    continue;
                const uint32_t tufts = t.vertexCount / kGrassVertices;
                const uint32_t kept = VegThinCount(tufts, grassDensePct);
                if (kept == 0u)
                    continue;
                const float reach = sqrtf(2.0f * half * half + tall * tall);
                const bool plain = NearestViewDepth(view, centre, reach) > ShadowPlainDepth();
                const bool dark = HeadlightsOnPlants() && OutsideHeadlightBeam(centre, reach);
                const uint8_t batch = BatchOf(kind, grassTexture, kFadeGrass, plain, dark);
                batches[batch].indices += kept * kGrassIndices;
                grassRefs.push_back({t.firstVertex, tufts, batch});
            }
            else if (vegReachPct <= 0)
                continue;
            else if (kind == kNearPlants)
            {
                if (nearEnd > 0.0f)
                    Gather(kind, t, view, kFadeNear, 0.0f, nearEnd, bushEnd, treeEnd);
            }
            else if (hi > farBegin)
            {
                const float end = kind == kTreeCards ? treeEnd : bushEnd;
                if (end <= farBegin || lo >= end)
                    continue;
                const FadeRange farFade = kind == kTreeCards ? kFadeTrees : kFadeBushes;
                if (nearEnd <= 0.0f)
                    Gather(kind, t, view, farFade, 0.0f, end);
                else if (lo < nearEnd && (vegReachPct < 100 || treeCardM < 140) && hi > fadeTable[farFade][0])
                {
                    Gather(kind, t, view, kFadeNearToFar, farBegin, fminf(nearEnd, end));
                    if (end > nearEnd)
                        Gather(kind, t, view, farFade, nearEnd, end);
                }
                else
                    Gather(kind, t, view, lo < nearEnd ? kFadeNearToFar : farFade, farBegin, end);
            }
        }
}

void RetailVegetationRenderer::Impl::GatherShadowView(const WorldCullView& view)
{
    refs.clear();
    grassRefs.clear();
    batches.clear();
    memcpy(fadeTable, kFade, sizeof(kFade));
    const int vegReachPct = std::min(std::max(gVegReach.get(), 0), 100);
    if (vegReachPct <= 0)
        return;
    const int treeCardM = std::min(std::max(gTreeCard.get(), 0), 140);
    float farBegin = kFarBegin, nearEnd = kNearEnd;
    VegCardTransition(treeCardM, &farBegin, &nearEnd, fadeTable[kFadeNear], fadeTable[kFadeNearToFar]);
    const float bushEnd = kRules[kBushCards].range * (static_cast<float>(vegReachPct) * 0.01f);
    const float treeEnd = kRules[kTreeCards].range * (static_cast<float>(vegReachPct) * 0.01f);
    const bool whole = ShadowMaskOn(); // tiles without a plant that casts into the slice are left out as a whole
    // Meshes close to the viewer, cards behind them; the shadow shader does not fade.
    const float change = 0.5f * (farBegin + nearEnd);
    for (uint32_t kind = 0; kind < kTileKinds; ++kind)
    {
        if (IsGrass(kind))
            continue;
        const float end = kind == kTreeCards ? treeEnd : bushEnd;
        for (const Tile& t : tiles[kind])
        {
            if (whole && !t.plants.empty() && !SphereInView(view, t.middle, t.reach))
                continue;
            Gather(kind, t, view, kFadeNear, kind == kNearPlants ? 0.0f : change,
                   kind == kNearPlants ? change : end, bushEnd, treeEnd, kSolidShadowEnd);
        }
    }
    if (gCasterOrder.get() > 0 && view.receiverCount > 0u && batches.size() < 255u)
        SortByLight();
}

// The plants of a batch and the batches from the light outwards: what stands behind leaves already drawn fails the depth test, and the
// texture is not read for it. The picture is the same in any order.
void RetailVegetationRenderer::Impl::SortByLight()
{
    std::vector<std::pair<float, uint8_t>> order(batches.size());
    for (size_t i = 0; i < batches.size(); ++i)
        order[i] = {0.0f, static_cast<uint8_t>(i)};
    std::vector<uint32_t> count(batches.size(), 0u);
    for (const Ref& r : refs)
        order[r.batch].first += (r.towards - order[r.batch].first) / static_cast<float>(++count[r.batch]); // the mean
    std::stable_sort(order.begin(), order.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<uint8_t> place(batches.size());
    std::vector<Batch> sorted(batches.size());
    for (size_t i = 0; i < order.size(); ++i)
    {
        place[order[i].second] = static_cast<uint8_t>(i);
        sorted[i] = batches[order[i].second];
    }
    batches.swap(sorted);
    for (Ref& r : refs)
        r.batch = place[r.batch];
    std::stable_sort(refs.begin(), refs.end(), [](const Ref& a, const Ref& b) { return a.towards > b.towards; });
}

void RetailVegetationRenderer::EnqueueMain(const WorldCullView& view)
{
    if (!impl_)
        return;
    Impl& s = *impl_;
    s.GatherMainView(view);
    UploadRetailLight(s.renderer, CurrentRetailLight());
    s.Submit(view, false, RetailSceneVariant());
}

void RetailVegetationRenderer::EnqueueShadow(const WorldCullView& view, uint32_t slice)
{
    if (!impl_ || slice >= 4u)
        return;
    if (static_cast<int>(gCasterSkipPlants.get()) & 2)
        return;
    Impl& s = *impl_;
    s.GatherShadowView(view);
    s.Submit(view, true, 7u);
}

bool RetailVegetationRenderer::BeginPrepareFrame(const WorldCullView& mainView, const WorldCullView* shadowViews4,
                                                 uint32_t shadowMask)
{
    if (!impl_)
        return false;
    Impl& s = *impl_;
    const uint32_t slot = s.frame % kIndexBuffers;
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(s.indexBuffer[slot], 0u, 0u, gxm::kLockNoOverwrite));
    if (!out)
        return false;
    s.prepMainView = mainView;
    s.prepShadowMask = shadowMask & 0xFu;
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        if (shadowViews4)
            s.prepShadowViews[i] = shadowViews4[i];
        s.prepShadowBatches[i].clear();
    }
    s.prepOut = out;
    s.prepNewIndicesUsed = s.indicesUsed;
    s.prepDropped = 0u;
    s.prepLocked = true;
    s.prepMainReady = false;
    return true;
}

void RetailVegetationRenderer::RunPrepareFrame()
{
    if (!impl_ || !impl_->prepLocked || !impl_->prepOut)
        return;
    Impl& s = *impl_;
    uint32_t cursor = s.indicesUsed;
    uint32_t meshesCount = s.meshesUsed;
    uint32_t dropped = 0u;
    // The picture first, then the shadows from near to far: when the indices run out, a far shadow is missing and not every tree.
    s.GatherMainView(s.prepMainView);
    s.prepMainReady = s.WriteBatches(s.prepOut, &cursor, &meshesCount, &dropped);
    s.prepMainBatches.swap(s.batches);
    float mainFade[kFadeCount][2];
    memcpy(mainFade, s.fadeTable, sizeof(mainFade));
    for (uint32_t slice = 0u; slice < 4u; ++slice)
    {
        if (!(s.prepShadowMask & (1u << slice)))
            continue;
        s.GatherShadowView(s.prepShadowViews[slice]);
        if (s.WriteBatches(s.prepOut, &cursor, &meshesCount, &dropped))
            s.prepShadowBatches[slice] = s.batches;
    }
    memcpy(s.fadeTable, mainFade, sizeof(mainFade));
    s.prepNewIndicesUsed = cursor;
    s.prepDropped = dropped;
}

void RetailVegetationRenderer::FinishPrepareFrame()
{
    if (!impl_ || !impl_->prepLocked)
        return;
    Impl& s = *impl_;
    gxm::UnlockIndexBuffer(s.indexBuffer[s.frame % kIndexBuffers]);
    s.prepLocked = false;
    s.prepOut = nullptr;
    s.indicesUsed = s.prepNewIndicesUsed;
    s.stats.dropped += s.prepDropped;
}

void RetailVegetationRenderer::CommitPreparedShadow(uint32_t slice)
{
    if (!impl_ || slice >= 4u || (static_cast<int>(gCasterSkipPlants.get()) & 2))
        return;
    Impl& s = *impl_;
    s.CommitBatches(s.prepShadowViews[slice], s.prepShadowBatches[slice], true, 7u);
}

void RetailVegetationRenderer::CommitPreparedMain()
{
    if (!impl_ || !impl_->prepMainReady)
        return;
    Impl& s = *impl_;
    UploadRetailLight(s.renderer, CurrentRetailLight());
    s.CommitBatches(s.prepMainView, s.prepMainBatches, false, RetailSceneVariant());
    s.prepMainReady = false;
}

} // namespace fuelgx

#endif // __vita__
