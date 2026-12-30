#pragma once
// Retail FUEL vegetation: the same trees, bushes and grass as the PC game, generated from GenWorld_Z and the
// Binary_Z world grids by the rules of FUEL.exe (addresses in the comments refer to it).
//
// Trees and bushes stand on a jittered 20 m lattice. Each lattice point yields at most one plant; whether and which
// depends only on its position, so any part of the map can be generated alone and always gives the same plants.
//
// FUEL.exe runs the x87 FPU with 53 bit precision and rounding DOWN (control word 0x067F). Each float to int
// conversion of the original is therefore a floor.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include "fuelgx/world_terrain.h"

namespace fuelgx
{
namespace retail_ground
{
class GroundField;
class GroundWorld;
}

constexpr float kVegetationLatticeMeters = 20.0f;
constexpr uint32_t kVegetationVertexStride = 36u; // RotshapeVertex_Z, shaderId 0x28

// Uniform deterministic thinning of `total` items to `percent` % (0..100). Matches a Bresenham loop starting at acc = 50.
inline uint32_t VegThinCount(uint32_t total, int percent)
{
    if (percent >= 100)
        return total;
    if (percent <= 0)
        return 0u;
    return (total * static_cast<uint32_t>(percent) + 50u) / 100u;
}

// Deterministic hash on the 20 m vegetation lattice so a plant's near mesh, far card and shadow caster agree.
inline bool VegKeepPlantAt(float x, float z, int percent)
{
    if (percent >= 100)
        return true;
    if (percent <= 0)
        return false;
    const uint32_t ix = static_cast<uint32_t>(static_cast<int32_t>(floorf(x / kVegetationLatticeMeters)));
    const uint32_t iz = static_cast<uint32_t>(static_cast<int32_t>(floorf(z / kVegetationLatticeMeters)));
    uint32_t h = ix * 0x9E3779B1u ^ iz * 0x85EBCA77u;
    h ^= h >> 16;
    h *= 0x7FEB352Du;
    h ^= h >> 15;
    return static_cast<int>(h % 100u) < percent;
}

// Percent of the plants of a layer that a view draws. `treeDense` lifts the trees of the main view only, 0 = as `vegDense`; shadows stay as they are.
inline int VegDensity(bool trees, bool shadow, int vegDense, int treeDense)
{
    const auto percent = [](int v) { return v < 0 ? 0 : (v > 100 ? 100 : v); };
    const int all = percent(vegDense), own = percent(treeDense);
    return trees && !shadow && own > all ? own : all;
}

// Scales a vegetation fade range `{start, 1 / length}` by `percent` % (0..100).
inline void VegScaleFade(float baseStart, float baseInvLen, int percent, float* outStart, float* outInvLen)
{
    if (percent >= 100)
    {
        *outStart = baseStart;
        *outInvLen = baseInvLen;
        return;
    }
    const float s = percent <= 0 ? 0.0f : static_cast<float>(percent) * 0.01f;
    *outStart = baseStart * s;
    *outInvLen = s > 0.0f ? baseInvLen / s : 1.0f;
}

// Computes the near-3D -> far-card transition band for midpoint `cardMeters` (0..140; 140 = retail 132.5..147.5 m).
inline void VegCardTransition(int cardMeters, float* outFarBegin, float* outNearEnd, float outFadeNear[2],
                              float outFadeNearToFar[2])
{
    if (cardMeters >= 140)
    {
        *outFarBegin = 132.5f;
        *outNearEnd = 147.5f;
        outFadeNear[0] = 132.5f;
        outFadeNear[1] = 1.0f / 30.0f;
        outFadeNearToFar[0] = 147.5f;
        outFadeNearToFar[1] = -1.0f / 30.0f;
        return;
    }
    if (cardMeters <= 0)
    {
        *outFarBegin = 0.0f;
        *outNearEnd = 0.0f;
        outFadeNear[0] = 0.0f;
        outFadeNear[1] = 1.0f;
        outFadeNearToFar[0] = 0.0f;
        outFadeNearToFar[1] = -1.0f;
        return;
    }
    const float mid = static_cast<float>(cardMeters);
    const float half = mid < 15.0f ? 0.5f * mid : 7.5f;
    *outFarBegin = mid - half;
    *outNearEnd = mid + half;
    const float over = 0.5f / (2.0f * half);
    outFadeNear[0] = *outFarBegin;
    outFadeNear[1] = over;
    outFadeNearToFar[0] = *outNearEnd;
    outFadeNearToFar[1] = -over;
}

// One vertex of a vegetation mesh of the archives. Billboard corners have side/up offsets, solid parts have none.
struct VegetationMeshVertex
{
    Vec3f pos;
    Vec3f normal;
    float u, v;
    float side, up;
};

struct VegetationMeshPart
{
    uint32_t materialLinkId = 0; // after MaterialAnim_Z resolution
    uint32_t atlas = 0;          // index into RetailVegetation::atlasMaterialLinkIds
    std::vector<VegetationMeshVertex> vertices;
    std::vector<uint16_t> indices; // triangle list
};

struct VegetationMesh
{
    std::vector<VegetationMeshPart> parts;
};

// Biome values a type is selected by; the order is that of the ranges in the record.
enum VegetationBiome : uint32_t
{
    kVegBiomeCore = 0,    // grid 2
    kVegBiomeAltitude,    // constant in practice
    kVegBiomeForest,      // tree density
    kVegBiomeStormed,     // grid 14
    kVegBiomeIncinerated, // grid 13
    kVegBiomeFlooded,     // grid 15
    kVegBiomeSanded,      // grid 16
    kVegBiomeSnow,        // from height and slope
    kVegBiomeCount,
};

constexpr uint32_t kGrassVertices = 5u; // a fan of three triangles

constexpr uint32_t kVegetationNoCollision = 2u;

// "GenWorld Arbre" script of one tree or bush (parser 0x007832C0).
struct VegetationType
{
    float scaleLo = 1.0f, scaleHi = 1.0f;
    float lean = 0.0f;       // 0 = grows straight up, 1 = along the ground normal
    float tiltRadians = 0.0f; // largest random tilt
    float weight = 0.0f;
    float trunkRadius = 0.25f; // unscaled
    uint32_t flags = 0;       // kVegetationNoCollision
    float range[kVegBiomeCount][2] = {};
    float canopyRadius = 0.0f; // largest horizontal extent of the unscaled meshes
    VegetationMesh nearMesh;
    VegetationMesh farMesh;
};

struct VegetationPlant
{
    Vec3f pos = {0.0f, 0.0f, 0.0f}; // on the ground
    Vec3f groundNormal = {0.0f, 1.0f, 0.0f};
    uint16_t type = 0; // 1-based as in the original, 0 = nothing grows here
};

enum class VegetationLayer : uint8_t { Trees, Bushes };

// What the hull of a vehicle runs into: the stem
// (0x00785200 trees, 0x00788AB0 bushes). Trunks do not break.
struct VegetationTrunk
{
    VegetationLayer layer = VegetationLayer::Trees;
    Vec3f foot = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f; // 0 = nothing solid
};

// The cone that hides as much as the far card of a tree does; `pixels`: DXT5 of its texture, largest mip. Not `leafy`: a bare trunk.
struct VegetationCrown
{
    float height = 0.0f, radius = 0.0f; // unscaled
    bool leafy = false;
};
VegetationCrown CrownOfCard(const VegetationMeshPart& card, const uint8_t* pixels, size_t bytes, int32_t width, int32_t height);

// Position, rotation and size of one plant (0x00784400 trees, 0x00787D00 bushes).
struct VegetationTransform
{
    Vec3f base;
    float quat[4]; // x y z w
    Vec3f up;
    float scale;
};

// 64 bit x 64 bit uniform cubic B-spline over a compressed world grid (0x0069C500), keeps the last 4x4 texel patch.
struct VegetationGridSampler
{
    const Format6ElevationGrid* grid = nullptr;
    float valueScale = 1.0f;

    float Sample(float x, float z) const;
    float SampleWithGradient(float x, float z, float* dx, float* dz) const;

private:
    void Patch(double u, double v, float* fu, float* fv) const;
    mutable int32_t cellX_ = INT32_MIN;
    mutable int32_t cellZ_ = INT32_MIN;
    mutable float texel_[4][4] = {};
};

// A round place without plants. The original finds it through a grid it was entered in with half size `gridReach`: a plant
// whose own cells miss that entry grows although it stands inside the circle.
struct VegetationClearing
{
    float x = 0.0f, z = 0.0f;
    float radius = 0.0f; // the room of the plant itself comes on top
    float gridReach = 0.0f;
    float gridOrigin = -5000.0f;
    float gridCell = 0.0f;
    // SetClearings() adds half the width of the road at this point, or 20 m where there is none.
    bool addsRoadWidth = false;
    float roadX = 0.0f, roadZ = 0.0f;
};

struct RaceCourse;
struct CareerCatalog;

// Start, finish and gates of races, and the points of interest (retail_vegetation_clearings.cpp).
void AppendCourseClearings(const std::vector<RaceCourse>& courses, const CareerCatalog& catalog,
                           std::vector<VegetationClearing>* out);
void AppendPoiClearings(const CareerCatalog& catalog, std::vector<VegetationClearing>* out);

struct RetailVegetation
{
    bool loaded = false;
    const char* problem = ""; // why Load() failed
    std::vector<VegetationType> trees;
    std::vector<VegetationType> bushes;
    std::vector<uint32_t> atlasMaterialLinkIds;
    uint32_t grassAtlas = 0; // index into atlasMaterialLinkIds

    // Reads the TREES and BUSHES groups of GenWorld_Z through the archive catalog. `terrain` must outlive this object.
    bool Load(const WorldTerrain& terrain, const TerrainCatalogBridge& bridge);

    // After Load() and before the first plant is asked for.
    void SetClearings(std::vector<VegetationClearing> clearings);

    // The plant of one lattice point. Its height is that of the drawn ground.
    VegetationPlant PlantAt(VegetationLayer layer, int32_t cellX, int32_t cellZ) const;

    VegetationTransform TransformOf(VegetationLayer layer, const VegetationPlant& plant) const;

    VegetationTrunk TrunkOf(VegetationLayer layer, uint32_t type, const Vec3f& pos, float scale) const;

    // Appends the tufts of grass of `cells` x `cells` square metres from (x0, z0) on, kGrassVertices records each
    // (0x007DD910). Returns their number.
    uint32_t EmitGrass(int32_t x0, int32_t z0, int32_t cells, std::vector<uint8_t>* vertices) const;

    // Ambient light left under the canopies around a point, 0..1 (0x00772800). Only used within 250 m of the camera.
    float CanopyLight(float x, float z) const;
    // Large scale ambient occlusion of the world grid (0x00772110).
    float AmbientGrid(float x, float z) const;
    // `light` of EmitVegetationPart() at a point.
    float GroundLight(float x, float z, bool canopy) const;

    // Tree density 0..1 (0x006BD200) and the biome values the types are chosen by.
    float Density(float x, float z, const Vec3f& groundNormal) const;
    // Where insects sing, 0..1 (0x004E8A10).
    float MeadowNoise(float x, float z) const;
    void Biome(float x, float z, float height, const Vec3f& groundNormal, float out[kVegBiomeCount]) const;
    float Noise(double x, double z, double offset = 0.0) const;
    uint8_t NoiseByte(double x, double z, double offset = 0.0) const;
    // Smooth terrain without roads and details, the one the rules look at (0x006AC460).
    float SmoothHeight(float x, float z, Vec3f* normal) const;

    bool RoadBlocks(float x, float z, bool* nearRoad) const;
    bool ClearingBlocks(const Vec3f& pos, float radius) const;
    bool CourseBlocks(float x, float z, float radius) const;

    const WorldTerrain* terrain = nullptr;

    // The ground of this copy; for its thread only.
    retail_ground::GroundField* Field() const { return field_.get(); }

    // A copy that shares nothing mutable with this one and can only place plants, not draw them.
    RetailVegetation PlacementCopy() const;

private:
    struct Fractal
    {
        int32_t cellX = INT32_MIN, cellZ = INT32_MIN;
        float corner[4] = {};
    };

    uint32_t SelectType(const std::vector<VegetationType>& types, const float biome[kVegBiomeCount], float random) const;
    struct Site
    {
        Vec3f pos;
        Vec3f normal;
        float smoothHeight = 0.0f;
        float random = 0.0f;
        int32_t typeCellX = 0;
        int32_t typeCellZ = 0;
    };
    // False where nothing may grow at this lattice point.
    bool FindSite(VegetationLayer layer, int32_t cellX, int32_t cellZ, Site* site) const;
    VegetationPlant Generate(VegetationLayer layer, int32_t cellX, int32_t cellZ) const;
    float ForestFractal(float x, float z) const;
    float CanopyNode(int32_t nodeX, int32_t nodeZ) const;
    bool LoadType(const TerrainCatalogBridge& bridge, uint32_t nodeLinkId, VegetationType* out);
    bool LoadMesh(const TerrainCatalogBridge& bridge, uint32_t meshLinkId, VegetationMesh* out);

    std::shared_ptr<const retail_ground::GroundWorld> ground_;
    std::shared_ptr<retail_ground::GroundField> field_;
    struct GrassNodes;
    std::shared_ptr<GrassNodes> grass_;
    VegetationGridSampler height_;
    VegetationGridSampler core_, forest_, incinerated_, stormed_, flooded_, sanded_, ambient_;
    mutable Fractal fractal_;

    static constexpr int32_t kCacheDim = 128; // 2.56 km of lattice
    struct CachedPlant { int32_t x = INT32_MIN, z = INT32_MIN; VegetationPlant plant; };
    mutable std::vector<CachedPlant> cache_[2];
    struct CachedNode { int32_t x = INT32_MIN, z = INT32_MIN; float light = 1.0f; };
    mutable std::vector<CachedNode> nodes_;

    std::vector<uint16_t> boxOrder_;     // clearing boxes sorted by grid cell
    std::vector<uint16_t> boxCellStart_;
    std::vector<VegetationClearing> clearings_; // by x
    float largestClearing_ = 0.0f;
};

// The light left under the trees for other generators, which run on their own threads. Has its own caches.
class VegetationCanopy
{
public:
    explicit VegetationCanopy(const RetailVegetation& vegetation);
    ~VegetationCanopy();
    // The original leaves the canopy out farther than 250 m from the viewer.
    void SetEye(const Vec3f& eye);
    // CanopyLightFn of retail_ground_mesh.h, `self` is a VegetationCanopy.
    static float Light(void* self, float x, float y, float z);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

// Transforms one mesh part into RotshapeVertex_Z records (0x007828D0). `light` is the occlusion at the ground.
void EmitVegetationPart(const VegetationMeshPart& part, const VegetationTransform& transform, float light, uint8_t* out);

} // namespace fuelgx
