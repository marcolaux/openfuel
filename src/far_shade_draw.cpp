#include "fuelgx/far_shade_draw.h"

#ifdef __vita__

#include <math.h>
#include <string.h>

#include <algorithm>
#include <new>
#include <vector>

#include <psp2/kernel/processmgr.h>

#include "fuelgx/background_job.h"
#include "fuelgx/far_shade.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/physic_collision.h"
#include "fuelgx/retail_ground_draw.h"
#include "fuelgx/retail_vegetation_gxm.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{
tune::Tunable gFarShade("farshade", 0); // 1: hills and large buildings beyond the shadow map take the sun away
tune::Tunable gFarTrees("fartrees", 1); // 0: trees throw no far shade

constexpr int32_t kFineRows = 6, kCoarseRows = 2, kTreeTiles = 6; // per picture: 64 pictures for a map
constexpr float kJump = 64.0f;                    // metres from one picture to the next that no vehicle drives
constexpr uint32_t kRest = 60u;                   // pictures between two maps: taking the heights costs 1 ms of each
constexpr uint32_t kTextures = 4u;                // the GPU reads those of the last three pictures
constexpr float kSameLight = 1.0f - 4.0e-6f, kOtherLight = 1.0f - 6.0e-4f; // cosines of 0.16 and 2 degrees
constexpr uint32_t kTextureBytes = static_cast<uint32_t>(kShadeTexWidth * kShadeTexHeight * kShadeTexChannels) * 2u;

float Dot(const Vec3f& a, const Vec3f& b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
} // namespace

struct FarShadeRenderer::Impl
{
    FarShadeMap map; // the job's between Start and TakeResult
    FarShade shade[2];
    uint32_t shown = 0u;
    std::vector<ShadeMesh> objects, sweepObjects;
    std::vector<ShadeTree> trees; // the job's between Start and TakeResult
    const void* objectsFrom = nullptr;
    size_t objectsCount = 0u;
    uint32_t objectsSerial = 0u;
    gxm::GpuBlock texture[kTextures];
    uint32_t textureShown = 0u;
    enum class Step : uint8_t
    {
        Idle,
        Heights,
        Sweep
    } step = Step::Idle;
    int32_t fineRow = 0, coarseRow = 0;
    uint32_t treeTile = 0u;
    uint32_t rest = 0u;
    Vec3f lastEye = {}, lastLight = {}; // of the picture before
    // What a map was made of
    struct Made
    {
        int32_t x = 0, z = 0;
        Vec3f toLight = {0.0f, 1.0f, 0.0f};
        uint32_t tiles = 0u, objects = 0u, trees = 0u;
    } made, making;
    bool any = false, failed = false;
    FarShadeStats stats;
    BackgroundJob job; // last: its end comes before that of the data

    bool Open();
    void CollectObjects(const PhysicWorldIndex& index);
    void Sweep();
    void Start(const Vec3f& eye, const Vec3f& toLight, uint32_t tiles, uint32_t treeTiles);
    void TakeHeights(const RetailGroundRenderer& ground, int32_t fineRows, int32_t coarseRows);
    void Show();
};

bool FarShadeRenderer::Impl::Open()
{
    for (gxm::GpuBlock& t : texture)
        if (!gxm::GpuBlockAlloc(t, FUELGX_MEM_LPDDR, kTextureBytes, 16u, SCE_GXM_MEMORY_ATTRIB_READ))
            return false;
    return job.Open("fuelgx_shade", 7, [this] { Sweep(); });
}

// The solid shapes that are large. Not the placed ones near the car, which come and go with it.
void FarShadeRenderer::Impl::CollectObjects(const PhysicWorldIndex& index)
{
    const size_t count = index.colliders.size() - std::min<size_t>(index.placedColliders, index.colliders.size());
    if (objectsFrom == index.colliders.data() && objectsCount == count)
        return;
    objectsFrom = index.colliders.data();
    objectsCount = count;
    ++objectsSerial;
    objects.clear();
    for (size_t i = 0; i < count; ++i)
    {
        const OrientedBox3D& b = index.colliders[i];
        const bool mesh = b.mesh >= 0 && static_cast<size_t>(b.mesh) < index.meshes.size();
        if (b.isSphere || b.gone || b.prop != PropKind::Fixed || (!mesh && b.isTriggerOrVolume))
            continue;
        ShadeMesh m;
        const float h[3] = {b.halfExtents.x, b.halfExtents.y, b.halfExtents.z};
        Vec3f reach = {0.0f, 0.0f, 0.0f};
        for (int a = 0; a < 3; ++a)
        {
            reach.x += fabsf(b.axes[a].x) * h[a];
            reach.y += fabsf(b.axes[a].y) * h[a];
            reach.z += fabsf(b.axes[a].z) * h[a];
        }
        m.low = {b.center.x - reach.x, b.center.y - reach.y, b.center.z - reach.z};
        m.high = {b.center.x + reach.x, b.center.y + reach.y, b.center.z + reach.z};
        if (!ShadeMeshCounts(m.low, m.high))
            continue;
        if (mesh)
        {
            m.mesh = index.meshes[static_cast<size_t>(b.mesh)].mesh;
            m.world = index.meshes[static_cast<size_t>(b.mesh)].world;
            if (!m.mesh)
                continue;
        }
        else
            for (int a = 0; a < 3; ++a)
            {
                m.world.m[4 * a] = b.axes[a].x * 2.0f * h[a];
                m.world.m[4 * a + 1] = b.axes[a].y * 2.0f * h[a];
                m.world.m[4 * a + 2] = b.axes[a].z * 2.0f * h[a];
            }
        if (!mesh)
        {
            m.world.m[12] = b.center.x;
            m.world.m[13] = b.center.y;
            m.world.m[14] = b.center.z;
            m.world.m[15] = 1.0f;
        }
        objects.push_back(std::move(m));
    }
    stats.objects = static_cast<uint32_t>(objects.size());
}

// In the job's thread
void FarShadeRenderer::Impl::Sweep()
{
    const uint64_t start = sceKernelGetProcessTimeWide();
    map.Sweep(sweepObjects, trees);
    FarShade& s = shade[shown ^ 1u];
    map.Finish(&s);
    memcpy(texture[(textureShown + 1u) % kTextures].base, s.texels.data(), kTextureBytes);
    stats.sweepMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
}

void FarShadeRenderer::Impl::Start(const Vec3f& eye, const Vec3f& toLight, uint32_t tiles, uint32_t treeTiles)
{
    map.Begin(eye, toLight);
    making.x = map.OriginX(0);
    making.z = map.OriginZ(0);
    making.toLight = toLight;
    making.tiles = tiles;
    making.objects = objectsSerial;
    making.trees = treeTiles;
    trees.clear();
    treeTile = 0u;
    sweepObjects = objects;
    fineRow = coarseRow = 0;
    step = Step::Heights;
}

void FarShadeRenderer::Impl::TakeHeights(const RetailGroundRenderer& ground, int32_t fineRows, int32_t coarseRows)
{
    const auto take = [&](int32_t level, int32_t* row, int32_t rows) {
        const int32_t side = FarShadeMap::Side(level), cell = FarShadeMap::Cell(level);
        rows = std::min(rows, side - *row);
        if (rows <= 0)
            return;
        float* out = map.Heights(level) + *row * side;
        std::fill(out, out + rows * side, kNoShadeGround);
        ground.SampleHeights(static_cast<float>(map.OriginX(level)), static_cast<float>(map.OriginZ(level) + *row * cell),
                             static_cast<float>(cell), side, rows, out);
        *row += rows;
    };
    take(0, &fineRow, fineRows);
    take(1, &coarseRow, coarseRows);
}

void FarShadeRenderer::Impl::Show()
{
    shown ^= 1u;
    textureShown = (textureShown + 1u) % kTextures;
    made = making;
    any = true;
    step = Step::Idle;
    stats.raised = map.Raised();
    stats.trees = map.Trees();
    ++stats.maps;
}

FarShadeRenderer::FarShadeRenderer() = default;
FarShadeRenderer::~FarShadeRenderer() { Release(); }

void FarShadeRenderer::Release()
{
    if (!impl_)
        return;
    impl_->job.Stop();
    for (gxm::GpuBlock& t : impl_->texture)
        gxm::GpuBlockFree(t);
    impl_.reset();
}

const FarShadeStats& FarShadeRenderer::Stats() const
{
    static const FarShadeStats none;
    return impl_ ? impl_->stats : none;
}

void FarShadeRenderer::Update(const RetailGroundRenderer& ground, const PhysicWorldIndex& objects,
                              const RetailVegetationRenderer& plants, const Mat4& cameraWorld, const Mat4& projection,
                              const Vec3f& toLight, bool on)
{
    if (!on || gFarShade.get() <= 0 || !ground.Ready())
    {
        if (impl_)
            impl_->any = false; // the next picture that wants one makes it at once
        gxm::SetFarShade(nullptr, nullptr, nullptr);
        return;
    }
    if (!impl_)
    {
        impl_.reset(new (std::nothrow) Impl());
        if (!impl_)
            return;
        impl_->failed = !impl_->Open();
        if (impl_->failed)
            FUELGX_LOG("FAIL far shade: no memory or thread\n");
    }
    Impl& s = *impl_;
    if (s.failed)
        return;
    const uint64_t start = sceKernelGetProcessTimeWide();
    const Vec3f eye = {cameraWorld.m[12], cameraWorld.m[13], cameraWorld.m[14]};
    const uint32_t tiles = ground.HeightsSerial();
    s.CollectObjects(objects);
    const bool withTrees = gFarTrees.get() > 0;
    const uint32_t treeTiles = withTrees ? plants.TreesSerial() : 0u;

    const bool jumped = fabsf(eye.x - s.lastEye.x) > kJump || fabsf(eye.z - s.lastEye.z) > kJump || Dot(s.lastLight, toLight) < kOtherLight;
    s.lastEye = eye;
    s.lastLight = toLight;
    const auto far = [&](const Impl::Made& m) {
        constexpr float kHalf = static_cast<float>(kShadeFineSide / 2 * kShadeFineCell);
        const float way = std::max(fabsf(static_cast<float>(m.x) + kHalf - eye.x), fabsf(static_cast<float>(m.z) + kHalf - eye.z));
        return ShadeMapUseless(way, Dot(m.toLight, toLight), jumped);
    };
    if (s.step == Impl::Step::Sweep && s.job.TakeResult(!s.any || far(s.made)))
    {
        s.Show();
        s.rest = kRest;
    }
    if (!s.any || far(s.made))
    {
        // After a jump, the first picture, a change of the hour: all of it now.
        s.Start(eye, toLight, tiles, treeTiles);
        s.TakeHeights(ground, kShadeFineSide, kShadeCoarseSide);
        if (withTrees)
            plants.CollectTrees(&s.treeTile, UINT32_MAX, &s.trees);
        s.step = Impl::Step::Sweep;
        s.job.Start();
        s.job.TakeResult(true);
        s.Show();
        s.rest = 0u;
        FUELGX_LOG("far shade: at once at (%.0f %.0f %.0f), light climbs %.2f, %u objects fill %u cells, %u trees, sweep %u us, all %u us, light here %.2f\n",
                   static_cast<double>(eye.x), static_cast<double>(eye.y), static_cast<double>(eye.z),
                   static_cast<double>(s.shade[s.shown].rise), static_cast<unsigned>(s.stats.objects),
                   static_cast<unsigned>(s.stats.raised), static_cast<unsigned>(s.stats.trees), static_cast<unsigned>(s.stats.sweepMicros),
                   static_cast<unsigned>(sceKernelGetProcessTimeWide() - start), static_cast<double>(s.shade[s.shown].Lit(eye)));
    }
    else if (s.step == Impl::Step::Idle && s.rest > 0u)
        --s.rest;
    else if (s.step == Impl::Step::Idle)
    {
        constexpr float kGrid = static_cast<float>(kShadeCoarseCell);
        constexpr float kHalf = static_cast<float>(kShadeFineSide / 2 * kShadeFineCell);
        // Three quarters of a cell: no change to and fro at the border between two
        const bool moved = fabsf(static_cast<float>(s.made.x) + kHalf - eye.x) > 0.75f * kGrid ||
                           fabsf(static_cast<float>(s.made.z) + kHalf - eye.z) > 0.75f * kGrid;
        if (moved || tiles != s.made.tiles || s.objectsSerial != s.made.objects || treeTiles != s.made.trees || Dot(s.made.toLight, toLight) < kSameLight)
            s.Start(eye, toLight, tiles, treeTiles);
    }
    else if (s.step == Impl::Step::Heights)
    {
        s.TakeHeights(ground, kFineRows, kCoarseRows);
        const bool allTrees = !withTrees || plants.CollectTrees(&s.treeTile, kTreeTiles, &s.trees);
        if (allTrees && s.fineRow >= kShadeFineSide && s.coarseRow >= kShadeCoarseSide)
        {
            s.step = Impl::Step::Sweep;
            s.job.Start();
        }
    }
    float vertex[kShadeRows][4];
    const FarShade& shade = s.shade[s.shown];
    shade.VertexConstants(cameraWorld, projection, gxm::ClipYFlipped(), vertex);
    gxm::SetFarShade(&shade, s.texture[s.textureShown].base, vertex);
    s.stats.updateMicros = static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start);
}
} // namespace fuelgx

#endif // __vita__
