#pragma once
// The shade of hills and large buildings, beyond what the shadow map holds (docs/LIGHTING.md, "Shade of hills and large buildings").
//
// A map of heights around the camera: over each point the height above which the sun is seen. It is swept on the processor from the
// heights of the drawn ground and the solid shapes of large objects, a new one every few pictures. The vertex halves of the fast shaders
// read it (src/fast_shaders/shade_vp.inc), and Lit() gives the same answer to the processor.
//
// Two squares with the same middle: the map, 8 m cells and 3072 m wide, and a coarse one of 32 m cells (4096 m), from which it takes
// what comes from outside of it.
#include <stdint.h>

#include <memory>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{
constexpr int32_t kShadeFineSide = 384, kShadeCoarseSide = 128;
constexpr int32_t kShadeFineCell = 8, kShadeCoarseCell = 32;
constexpr int32_t kShadeTexWidth = kShadeFineSide, kShadeTexHeight = kShadeFineSide;
constexpr uint32_t kShadeRows = 4; // vectors that the shaders take
constexpr int32_t kShadeTexChannels = 2; // past hills and buildings, past trees
constexpr float kNoShadeGround = -1.0e4f; // height of a place whose ground is not known: it throws no shadow

struct ShadeMesh
{
    std::shared_ptr<const DpcCollisionMesh> mesh; // null: the unit cube [-0.5, 0.5]
    Mat4 world = {};
    Vec3f low = {}, high = {}; // bounds in the world
};

// A cone: what a tree with leaves is from afar
struct ShadeTree
{
    Vec3f foot = {};
    float height = 0.0f, radius = 0.0f; // radius of the cone at its foot
};

// Is it large enough to throw a shadow that counts from afar?
bool ShadeMeshCounts(const Vec3f& low, const Vec3f& high);

// A finished map: what the shaders and Lit() read. Never changed while a picture that uses it is on its way.
struct FarShade
{
    // The part of the sun's light that hills and large objects let through to `p`, 0 .. 1. `viewDepth`: its distance along the view.
    float Lit(const Vec3f& p, float viewDepth = 0.0f) const;
    // fuelShade[kShadeRows] of shade_vp.inc for a camera (rows right, up, forward, eye) and its projection.
    void VertexConstants(const Mat4& cameraWorld, const Mat4& projection, bool flipY, float out[kShadeRows][4]) const;
    // Everything lit
    static void NoShade(float out[kShadeRows][4]);

    bool ready = false;
    int32_t x = 0, z = 0; // the middle
    float base = 0.0f;    // height that the texture counts from
    float dirX = 1.0f, dirZ = 0.0f, rise = 1.0f; // horizontal direction to the light, metres it climbs per metre
    float soft = 1.0f;    // light per metre above the shade
    std::vector<uint16_t> texels; // half floats, kShadeTexChannels for each texel: (height - base) * soft
};

class FarShadeMap
{
public:
    FarShadeMap();

    // A new map around `eye`. `toLight`: as RetailLight::lightDir.
    void Begin(const Vec3f& eye, const Vec3f& toLight);
    // The heights to fill in before Sweep: node (i, j) lies at (OriginX + i * cell, OriginZ + j * cell).
    static constexpr int32_t kLevels = 2; // 0 fine, 1 coarse
    static constexpr int32_t Side(int32_t level) { return level ? kShadeCoarseSide : kShadeFineSide; }
    static constexpr int32_t Cell(int32_t level) { return level ? kShadeCoarseCell : kShadeFineCell; }
    int32_t OriginX(int32_t level) const { return m_x - Side(level) / 2 * Cell(level); }
    int32_t OriginZ(int32_t level) const { return m_z - Side(level) / 2 * Cell(level); }
    float* Heights(int32_t level) { return level ? m_ground[1].data() : m_ground[0].data(); }

    // Everything else: the objects, then the sweep away from the sun. The objects are written into the heights: fill them again.
    void Sweep(const std::vector<ShadeMesh>& meshes, const std::vector<ShadeTree>& trees = {});

    void Finish(FarShade* out) const;

    uint32_t Trees() const { return m_trees; }   // that reach into the last map
    uint32_t Raised() const { return m_raised; } // cells that large objects fill

private:
    struct Span
    {
        float low, high;
    };
    // Cells of the world that a mesh fills, from (x, z) on, in cells of the level
    struct Patch
    {
        int32_t x = 0, z = 0, width = 0, height = 0;
        std::vector<Span> cells;
    };
    // The objects stand still and most are made of thousands of small triangles: what they fill is kept from map to map.
    struct Known
    {
        ShadeMesh mesh;
        Patch patch[2];
        bool ready[2] = {false, false};
        bool used = false;
    };
    Known& Find(const ShadeMesh& mesh, size_t hint);
    void AddMesh(Known* known, int32_t level);
    void Fill(const ShadeMesh& mesh, int32_t level, Patch* patch);
    static void AddTriangle(const Vec3f& a, const Vec3f& b, const Vec3f& c, Patch* patch);
    void RaiseGround(int32_t level);
    void SweepLevel(int32_t level);
    void AddTree(const ShadeTree& tree);
    float CoarseAt(float x, float z) const;

    std::vector<float> m_ground[2], m_ceiling[2], m_woods; // m_woods: the ceiling of the trees, fine square
    std::vector<Span> m_span;
    std::vector<Vec3f> m_points;
    std::vector<Known> m_known;
    int32_t m_x = 0, m_z = 0;
    float m_base = 0.0f;
    float m_dirX = 1.0f, m_dirZ = 0.0f, m_rise = 1.0f; // as in FarShade
    uint32_t m_raised = 0u, m_trees = 0u;
};

// Must a picture wait for a new map? `way`: metres from the middle of the shown one, `lightCos`: cosine between its light and the light
// now. `jumped`: the place or the light changed at once with this picture. While driving the shown map may be far behind: it is
// 3 km wide, and in a full race the job that makes the next one gets time only now and then.
bool ShadeMapUseless(float way, float lightCos, bool jumped);

uint16_t ToHalf(float v);
float FromHalf(uint16_t h);
} // namespace fuelgx
