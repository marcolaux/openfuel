#pragma once
// Draws the retail ground (src/retail_ground_mesh.h) with ground.vhl / ground.phl.
//
// Threads of their own generate the tiles. The vertices of all tiles stay in one large vertex buffer. Each frame the
// visible 6 x 6 cell blocks are gathered into one index buffer, one draw per set of textures and
// 65535 vertices.
#ifdef __vita__

#include <memory>

#include "fuelgx/renderer.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{

struct WorldTerrain;
struct TargetDescriptor;
namespace retail_ground
{
struct LakeSheet;
}

struct GroundDrawStats
{
    uint32_t draws = 0;
    uint32_t triangles = 0;
    uint32_t behind = 0;       // blocks left out behind great walls (great_walls.h)
    uint32_t lakeBed = 0;      // blocks left out below a lake (retail_ground_lake.h)
    int lakeMode = 0;           // tunable lakebed where it is at work
    uint32_t lakeChecked = 0, lakeWrong = 0; // lines of sight to such blocks that lakebed 2 and 3 have looked at, all together, and those that came through
    uint32_t tiles = 0;        // drawn around the viewer, culled ones included
    uint32_t residentTiles = 0;
    uint32_t residentVertices = 0;
    uint32_t missingTiles = 0; // not generated yet, a coarser or finer one stands in
    uint32_t builtTiles = 0;   // since the last jump
    uint32_t buildMicros = 0;  // slowest tile since the last jump
    uint32_t shadowTriangles = 0;
    uint32_t updateMicros = 0;
    uint32_t dropped = 0; // tiles or parts without room in the buffers
    uint32_t cut = 0;     // of these: parts that are not drawn because the index buffer or the draw list of the frame is full
    uint32_t waiting = 0; // finished tiles that wait until the GPU no longer reads those that gave way to them
    bool complete = false; // no holes in the view distance
};

class RetailGroundRenderer
{
public:
    RetailGroundRenderer();
    ~RetailGroundRenderer();
    RetailGroundRenderer(const RetailGroundRenderer&) = delete;
    RetailGroundRenderer& operator=(const RetailGroundRenderer&) = delete;

    // Uploads the material textures and starts the threads. `terrain.ground` must exist.
    // `canopyLight` is called from the threads that build tiles.
    bool Init(Renderer* r, const WorldTerrain& terrain, const SharedArchiveCatalog& catalog,
              float (*canopyLight)(void*, float, float, float) = nullptr, void* canopyUser = nullptr);
    void Release();
    bool Ready() const;

    // Once per frame before the Enqueue call. After a jump of the viewer it returns when the near tiles exist and
    // coarser ones stand in for the others.
    // `wait` false: a place that has to be filled is only begun or carried on; the next call goes on with it.
    // `finest`: with it the slow 768 m tiles are asked for at once, not the coarser ones that stand in for them.
    void Update(const Vec3f& eye, bool wait = true, bool finest = false);
    // Update may run before FinishSubmit: it does not wait for the GPU and touches nothing the picture before still reads.
    bool CanUpdateAhead(const Vec3f& eye) const;
    // Behind black only: the workers go behind that of the plants until false. False: a priority could not be set.
    bool GoLast(bool on);
    void FillNow(); // the next Update works as after a jump, however short the way: the picture is black
    // Opaque and blended ground of the main view. Needs UploadRetailLight before it.
    void EnqueueMain(const WorldCullView& view);
    // The ground of the main view again, as far as `lightView` sees it and at most `range` metres from its eye: the
    // same tiles and levels, so that it covers the same pixels (headlights.h). After the draws of the main view.
    void EnqueueLit(const WorldCullView& mainView, const WorldCullView& lightView, float range);
    // The same into a face of the reflection cube, without shadows and from fewer, coarser tiles. `target` must stay valid
    // until the frame is drawn. False while tiles are missing or the frame has no room left for it: try again later.
    bool EnqueueCubeFace(const WorldCullView& view, const TargetDescriptor* target);
    // Whether the ground of the cube is made of the tiles that belong there, no others standing in for them.
    bool CubeFinished() const;
    // False: no tiles are kept or built for the cube until it is wanted again (cubeevery=0 between two rounds).
    void SetCubeWanted(bool wanted);
    // Ground as shadow caster, between BeginRetailShadowSlice and EndRetailShadows.
    void EnqueueShadow(const WorldCullView& view, uint32_t slice);

    // Parallel prepare/commit split (worker-safe CPU culling & index generation, main-thread GXM lock/unlock/enqueue).
    // BeginPrepareFrame, FinishPrepareFrame, CommitPreparedShadow, and CommitPreparedMain run on the main thread;
    // RunPrepareFrame runs pure CPU work and may execute on a worker thread.
    // The opaque lakes the picture will have (RetailWater::Choose) or nullptr: for the main view of the next prepared frame.
    void SetLake(const retail_ground::LakeSheet* sheet);
    bool BeginPrepareFrame(const WorldCullView& mainView, const WorldCullView* shadowViews4, uint32_t shadowMask);
    void RunPrepareFrame();
    void FinishPrepareFrame();
    void CommitPreparedShadow(uint32_t slice);
    void CommitPreparedMain();

    // Heights of the ground as it is drawn at `side` x `rows` points `cell` metres apart from (x, z) on, rows along x. Points without a
    // tile are left as they are. HeightsSerial: another number when tiles have been built since.
    void SampleHeights(float x, float z, float cell, int32_t side, int32_t rows, float* out) const;
    uint32_t HeightsSerial() const;

    const GroundDrawStats& Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Active far horizon draw distance in metres (`farview` tunable; 50200 m by default).
float RetailFarViewDistance();

} // namespace fuelgx

#endif // __vita__
