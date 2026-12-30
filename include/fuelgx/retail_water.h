// fuelgx/retail_water.h
//
// Water as the retail game draws it: ground_water.vhl/phl (GroundWaterVertex_Z) with the constants of the traced camp
// frames, foam and normal map from USA1.DPC, the environment cube (retail_sky_cube.h), the scene copy and the depth of
// the opaque scene. Lake and sea are shader id 0x13, rivers 0x14 (no foam, gone at 500 m), puddles in the potholes of
// the roads 0x16 (no foam, gone at 200 m). The original builds one mesh of each kind per tile (0x007FBC10).
//
// The water is drawn on the tiles of the ground's quadtree, as retail draws it: 24 x 24 cells, 1 m near the camera (the
// traced frames), twice as coarse with each level, split by retail_ground::SplitDistance. The fine cells also keep
// triangles with a corner behind the camera short, which Vita3K needs: it gives such a triangle a wrong depth and the
// ground shows through it. A tile holds only the cells with water at one of their corners. Extent, level and vertex colour are those of
// retail_ground::VisibleWater, which driving and sound use too. A worker thread builds the tiles.
#pragma once

#include <stdint.h>

#include <memory>
#include <unordered_map>
#include <vector>

#include "fuelgx/world_lod.h"

namespace fuelgx
{

class Renderer;
struct WorldTerrain;
namespace retail_ground
{
class GroundField;
class GroundWorld;
struct LakeSheet;
}

constexpr uint32_t kRetailWaterFoamBitmap = 0xB6A11CCDu;   // USA1.DPC, 256 x 256 DXT5, foam in alpha
constexpr uint32_t kRetailWaterNormalBitmap = 0xF5322BDFu; // USA1.DPC, 256 x 256 DXT5 normal map
constexpr uint16_t kRetailWaterShaderId = 0x13u;
constexpr uint16_t kRetailRiverShaderId = 0x14u;
constexpr uint16_t kRetailPuddleShaderId = 0x16u;
// Rivers have their own mesh and puddles exist only on tiles smaller than 160 m; farther out river water counts as
// lake water (0x007F9B50).
constexpr float kRetailWaterDetailSize = 160.0f;
constexpr float kRetailPuddleDistance = 200.0f; // ph_water_puddle: opacity - distance * 0.005
constexpr uint32_t kRetailWaterTileCells = 24u;
constexpr uint32_t kRetailWaterLevels = 7u; // cell sizes 1, 2, 4 ... 64 m

struct RetailWaterVertex
{
    float x, y, z;
    uint8_t b, g, r, a; // D3DCOLOR
    float u, v;         // retail: world x, z
};
static_assert(sizeof(RetailWaterVertex) == 24u, "GroundWaterVertex_Z stride");

// What RetailWaterSurfaceFn returns: 0 where there is no water, else kind of the water at the point.
constexpr int kRetailRiver = 2;

// Vertex colour (r, g, b, a) of a wet point, from the water colour of the ground there and the colour of the ground
// near the eye. The alpha is the water's opacity in the shader.
void RetailWaterColour(const float water[3], const float ground[3], uint8_t outColor[4]);

// Water level and vertex colour (r, g, b, a) at (x, z); false where no water stands above the ground.
using RetailWaterSurfaceFn = int (*)(void* context, float x, float z, float* outWaterY, uint8_t outColor[4]);

// The same from the retail ground; `field` keeps the caches of one thread. 0: dry, 1: lake or sea, 2: river (the
// gulch makes more than 99 % of the water).
int RetailWaterSurface(retail_ground::GroundField& field, const retail_ground::GroundWorld& world, float x, float z,
                       bool distant, float* outWaterY, uint8_t outColor[4], bool depthAlpha = false);

// Fills one tile with its west/north corner at (x0, z0). Returns the number of cells; 0 leaves the arrays empty. With
// `riverIndices` the triangles with a river corner go there.
uint32_t BuildRetailWaterTile(RetailWaterSurfaceFn surface, void* context, float x0, float z0, float spacing,
                              std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* indices,
                              uint32_t tileCells = kRetailWaterTileCells,
                              std::vector<uint16_t>* riverIndices = nullptr);

// The depth of a lake for the foam at its shores (tunable lakefoam), in the alpha of its vertices, which opaque water does not use. From
// -kLakeFoamBelow (ground above the water: the shore lies between a dry corner and a wet one) to kLakeFoamDeep; the shader ph_water has no
// foam from 5.5 m along the line of sight on.
constexpr float kLakeFoamBelow = 2.0f, kLakeFoamDeep = 5.6f;
uint8_t RetailLakeDepthByte(float depth);
using RetailGroundHeightFn = float (*)(void* context, float x, float z);
// Writes it into the vertices of the triangles `lake`. A vertex that `river` uses too keeps its alpha for the river; the lake gets a copy at the
// end. True when some of the lake is shallow enough for foam.
bool RetailLakeDepths(RetailGroundHeightFn ground, void* context, std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* lake,
                      const std::vector<uint16_t>& river);

// The normal map's coordinates are the world position times .2 and -.12, thousands of repeats away from zero. The console's
// interpolator keeps uv / w to 1/256 there, which drew the lake as blocks 9 pixels wide (docs/LIGHTING.md, "Patches").
// Both layers repeat after 25 m (5 and 3 times), so a tile may count from the multiple of 25 m nearest to its middle.
constexpr float kRetailWaterUvPeriod = 25.0f;
void RetailWaterLocalUv(float middleX, float middleZ, std::vector<RetailWaterVertex>* vertices);

// The same for the scroll: `perSecond` as a speed that gives the same place in the pattern at `time` with less than four
// repeats (the puddle shader takes a quarter of the time). The shader multiplies it by `time` again.
float RetailWaterLocalScroll(float perSecond, float time);

// A lattice point of the puddle mesh from the ground there (0x007FBC10, kind 0x10): the surface lies holes - 0.05 m
// above the ground, the holes cut to 1/64, and is water from 1 cm on. `ground` is the colour of the ground near the eye.
// True when wet.
bool RetailPuddleVertex(float groundY, float holes, const float ground[3], float* outY, uint8_t outColor[4]);

// 1: water, 0: dry, -1: far from any road, so not looked at (only without `force`).
using RetailPuddleSurfaceFn = int (*)(void* context, float x, float z, bool force, float* outY, uint8_t outColor[4]);

// The puddle mesh of one tile: the triangles with a wet corner. Returns the number of triangles.
uint32_t BuildRetailPuddleTile(RetailPuddleSurfaceFn surface, void* context, float x0, float z0, float spacing,
                               std::vector<RetailWaterVertex>* vertices, std::vector<uint16_t>* indices);

// Quadtree and tessellation settings for `waterlod` (0 = retail, 1 = coarser, 2 = coarsest). 2 is coarse far away only:
// rivers are a few metres wide, and a mesh without fine tiles near the camera puts them under the ground.
struct RetailWaterLodParams
{
    uint32_t minLevel = 0u;
    uint32_t tileCells = kRetailWaterTileCells;
    float coarseSplit = 0.0f; // 0 = retail SplitDistance, > 0 = split only while nearest < coarseSplit * size
    float maxDistance = 4500.0f;
};

constexpr RetailWaterLodParams WaterLodParams(int lod)
{
    if (lod <= 0)
        return {0u, kRetailWaterTileCells, 0.0f, 4500.0f};
    if (lod == 1)
        return {1u, 12u, 0.50f, 4500.0f};
    return {0u, 12u, 0.25f, 3500.0f};
}

// Whether a water tile (middle of its surface, horizontal bounding radius, half its height range) can show a glint of the sun: some normal that tilts at
// most `cone` radians from up mirrors the sun (unit vector towards the sun or moon) into an eye at `eye`.
bool RetailWaterGlintPossible(const Vec3f& eye, const Vec3f& sun, const Vec3f& center, float radius, float halfHeight,
                               float cone);

#ifdef __vita__

class RetailWater
{
public:
    RetailWater();
    ~RetailWater();
    RetailWater(const RetailWater&) = delete;
    RetailWater& operator=(const RetailWater&) = delete;

    // Queues the water around the camera and hands the missing tiles to the worker; a coarser tile stands in until its
    // finer ones are there. `foam` / `normal` are engine bitmap handles; nothing is drawn without them.
    uint32_t Enqueue(Renderer* r, const WorldTerrain& terrain, const WorldCullView& view, float timeSeconds,
                     uint32_t foam, uint32_t normal, uint8_t variant);
    void Release(Renderer* r);
    // The first half of Enqueue, before the ground of the same picture is gathered: takes the finished tiles and chooses those of the picture.
    // Returns their opaque lakes for RetailGroundRenderer::SetLake (tunable lakebed), nullptr where the bed has to be drawn. Holds until the
    // next call.
    const retail_ground::LakeSheet* Choose(Renderer* r, const WorldTerrain& terrain, const WorldCullView& view, uint32_t foam, uint32_t normal);
    // Builds all water around (x, z) and waits for it, so that the first picture there has it. For the start, in a thread
    // of its own: nothing else may use the water meanwhile.
    void Prepare(Renderer* r, const std::shared_ptr<const retail_ground::GroundWorld>& world, float x, float z);

    // While the player's vehicle is sunk, the cheap lake is blended over what lies under it, so the vehicle and the bed
    // stay in the picture as with the original water. The full water shows them anyway.
    void SetSeeThrough(bool on) { seeThrough_ = on; }
    // Towards the light of the water's glint (RetailLight::lightDir), for the choice of the cheap programs with or
    // without it.
    void SetLight(const Vec3f& dir) { light_ = dir; }

    uint32_t tilesDrawn() const { return tilesDrawn_; }
    uint32_t trianglesDrawn() const { return trianglesDrawn_; }

private:
    struct Impl;
    bool Begin(Renderer* r, const std::shared_ptr<const retail_ground::GroundWorld>& world);
    std::unique_ptr<Impl> impl_;
    bool seeThrough_ = false;
    Vec3f light_ = {0.0f, 1.0f, 0.0f};
    uint32_t tilesDrawn_ = 0u;
    uint32_t trianglesDrawn_ = 0u;
};

#endif // __vita__

} // namespace fuelgx
