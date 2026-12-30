#pragma once
// Draws the retail vegetation (retail_vegetation.h) with ground_rotshape, as FUEL.exe does in 0x0077A3B0.
//
// Plants are generated in square tiles around the camera by a thread of their own. The vertices of all tiles of one kind live
// in one shared vertex buffer; each frame the visible plants are gathered into one index buffer, one draw per texture
// and fade range.
#ifdef __vita__

#include <functional>
#include <memory>
#include <vector>

#include "fuelgx/renderer.h"
#include "fuelgx/retail_vegetation.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_streaming.h"

namespace fuelgx
{
struct ShadeTree;

struct VegetationDrawStats
{
    uint32_t draws = 0;
    uint32_t triangles = 0;
    uint32_t beamTriangles = 0; // with the headlights on them (headplants)
    uint32_t plants = 0;       // generated and in memory
    uint32_t missingTiles = 0; // within range, not generated yet
    uint32_t updateMicros = 0;
    uint32_t dropped = 0; // plants without room in the buffers
};

class RetailVegetationRenderer
{
public:
    RetailVegetationRenderer();
    ~RetailVegetationRenderer();
    RetailVegetationRenderer(const RetailVegetationRenderer&) = delete;
    RetailVegetationRenderer& operator=(const RetailVegetationRenderer&) = delete;

    // Reads the types and uploads their textures. `terrain` must outlive this object. `clearings` stay free of plants.
    bool Init(Renderer* r, const WorldTerrain& terrain, const SharedArchiveCatalog& catalog,
              std::vector<VegetationClearing> clearings);
    void Release();
    bool Ready() const;

    // Once per frame before the Enqueue calls. After a jump of the viewer everything near is generated at once.
    // `between`: called while it waits for its worker, once for every tile that is still made (after FillNow and jumps).
    void Update(const Vec3f& eye, float timeSeconds, const std::function<void()>& between = nullptr);
    // Update may run before FinishSubmit: it waits for nothing and touches nothing the picture before still reads.
    bool CanUpdateAhead(const Vec3f& eye) const;
    void FillNow(); // the next Update waits for all tiles, as after a jump: the picture is black
    uint32_t BuiltTiles() const; // since the start
    // Behind black only: the worker goes before those of the ground until false. False: the priority could not be set.
    bool GoFirst(bool on);
    void EnqueueMain(const WorldCullView& view);
    // Within BeginShadowCascadeCasterPass().
    void EnqueueShadow(const WorldCullView& view, uint32_t slice);

    // Parallel prepare/commit split (worker-safe CPU culling & index generation, main-thread GXM lock/unlock/enqueue).
    bool BeginPrepareFrame(const WorldCullView& mainView, const WorldCullView* shadowViews4, uint32_t shadowMask);
    void RunPrepareFrame();
    void FinishPrepareFrame();
    void CommitPreparedShadow(uint32_t slice);
    void CommitPreparedMain();

    // Solid trunks whose foot is within `reach` of a point close to the viewer; returns how many were written.
    uint32_t CollectTrunks(const Vec3f& point, float reach, VegetationTrunk* out, uint32_t maxTrunks) const;

    // The trees with leaves for the far shade (far_shade.h), `tiles` tiles from `*from` on; true when that was the last one.
    bool CollectTrees(uint32_t* from, uint32_t tiles, std::vector<ShadeTree>* out) const;
    uint32_t TreesSerial() const; // another number when tiles with trees have come or gone

    // Tree density and meadow noise at the viewer, a few times per second. For the sounds of animals.
    void Surroundings(float* trees, float* meadow) const;

    const VegetationDrawStats& Stats() const;

    // What the props are placed by (RetailAutoMesh::SetWorld). Only between Init and the first Update, null when not ready.
    const RetailVegetation* World() const;

    // For the generators of the ground: light under the trees around the last viewer. Null when not ready.
    VegetationCanopy* Canopy();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace fuelgx

#endif // __vita__
