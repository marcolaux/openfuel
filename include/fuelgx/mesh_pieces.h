// Great draws in pieces (`cutbig`): the triangles of a large draw group sorted into pieces that lie together, inside the group's own
// index list, with a box for each. A picture draws only the pieces that can be seen. The vertices stay where they are.
#pragma once

#include <math.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include "fuelgx/dpc_mesh.h"

namespace fuelgx
{

struct WorldScene;

constexpr uint32_t kCutLeast = 200u;       // triangles: smaller draws stay whole
constexpr float kCutLeastSize = 40.0f;     // metres in the world, the longest side of a draw's box: shorter ones stay whole
constexpr uint32_t kPieceTriangles = 96u;  // halved until a piece has no more than these
constexpr float kPieceSize = 20.0f;        // or is no longer than this in the world
constexpr uint32_t kPieceGap = 200u;       // fewer hidden triangles than these between two pieces are drawn with them: cheaper than a draw
constexpr uint32_t kMostPieceRuns = 4u;    // draws that one draw may become

struct PieceRun
{
    uint32_t first = 0u, count = 0u; // triangles, from the beginning of the draw
};

// The pieces that `keep(piece)` wants, neighbours joined. Returns how many runs `out` (room for kMostPieceRuns) has.
template <typename Keep>
uint32_t PieceRuns(const DpcMeshPiece* pieces, uint32_t count, Keep keep, PieceRun* out)
{
    uint32_t runs = 0u, at = 0u;
    for (uint32_t i = 0u; i < count; at += pieces[i++].triangles)
    {
        if (!keep(pieces[i]))
            continue;
        if (runs > 0u && (runs == kMostPieceRuns || at - (out[runs - 1u].first + out[runs - 1u].count) < kPieceGap))
            out[runs - 1u].count = at + pieces[i].triangles - out[runs - 1u].first;
        else
            out[runs++] = {at, pieces[i].triangles};
    }
    return runs;
}

class MeshCutter
{
public:
    uint32_t seen = 0u, cut = 0u, pieces = 0u; // triangles, triangles, pieces: all meshes so far

    // `blended(linkId)`: whether the order of the triangles is seen; those groups stay as they are. After OrderSceneTriangles:
    // within a piece the triangles keep their order. `scale`: metres in the world for one of the mesh, a small mesh may stand for a mountain.
    template <typename Blended>
    void Cut(DpcMesh* mesh, Blended blended, float scale)
    {
        m_scale = scale;
        for (size_t i = 0u; i < mesh->groups.size(); ++i)
        {
            DpcDrawGroup& g = mesh->groups[i];
            g.firstPiece = g.pieceCount = 0u;
            seen += g.primCount;
            // Vertex formats whose vertices stand still where the buffer has them: no skins, no cards.
            if (g.primCount < kCutLeast || g.primType != PrimitiveTriangleList || (g.shaderId != 0u && g.shaderId != 2u && g.shaderId != 4u) ||
                g.vbIndex >= mesh->vbs.size() || g.ibIndex >= mesh->ibs.size() || blended(g.materialLinkId) || SharesList(*mesh, i) || !Read(*mesh, g))
                continue;
            Box all = Around(0u, static_cast<uint32_t>(m_triangles.size()));
            if (Longest(all).length * scale < kCutLeastSize)
                continue;
            g.firstPiece = static_cast<uint32_t>(mesh->pieces.size());
            Halve(0u, static_cast<uint32_t>(m_triangles.size()), all, &mesh->pieces);
            g.pieceCount = static_cast<uint32_t>(mesh->pieces.size()) - g.firstPiece;
            uint16_t* list = mesh->ibs[g.ibIndex].indices.data() + g.startIndex;
            m_was.assign(list, list + g.primCount * 3u);
            for (uint32_t t = 0u; t < g.primCount; ++t)
                memcpy(list + t * 3u, m_was.data() + m_triangles[t].number * 3u, 3u * sizeof(uint16_t));
            cut += g.primCount;
            pieces += g.pieceCount;
        }
        mesh->pieces.shrink_to_fit();
    }

private:
    struct Box
    {
        Vec3f lo, hi;
    };
    struct Triangle
    {
        uint32_t number; // in the list as it was
        float middle[3]; // three times
        Box box;
    };
    struct Side
    {
        int axis;
        float length;
    };

    static bool SharesList(const DpcMesh& mesh, size_t group)
    {
        const DpcDrawGroup& g = mesh.groups[group];
        for (size_t i = 0u; i < mesh.groups.size(); ++i)
        {
            const DpcDrawGroup& o = mesh.groups[i];
            const uint32_t used = o.primType == PrimitiveTriangleList ? o.primCount * 3u : o.primCount + 2u;
            if (i != group && o.primCount > 0u && o.ibIndex == g.ibIndex && o.startIndex < g.startIndex + g.primCount * 3u &&
                g.startIndex < o.startIndex + used)
                return true;
        }
        return false;
    }

    bool Read(const DpcMesh& mesh, const DpcDrawGroup& g)
    {
        const DpcVertexStream& vb = mesh.vbs[g.vbIndex];
        const std::vector<uint16_t>& list = mesh.ibs[g.ibIndex].indices;
        if (vb.stride < 12u || g.primCount > list.size() / 3u || g.startIndex > list.size() - g.primCount * 3u)
            return false;
        m_triangles.resize(g.primCount);
        for (uint32_t t = 0u; t < g.primCount; ++t)
        {
            Triangle& tri = m_triangles[t];
            tri.number = t;
            Vec3f p[3];
            for (uint32_t c = 0u; c < 3u; ++c)
            {
                const int64_t v = static_cast<int64_t>(list[g.startIndex + t * 3u + c]) + g.baseVertexIndex;
                if (v < 0 || (static_cast<size_t>(v) + 1u) * vb.stride > vb.bytes.size())
                    return false;
                memcpy(&p[c], vb.bytes.data() + static_cast<size_t>(v) * vb.stride, sizeof(Vec3f));
                if (!isfinite(p[c].x) || !isfinite(p[c].y) || !isfinite(p[c].z))
                    return false;
            }
            tri.middle[0] = p[0].x + p[1].x + p[2].x;
            tri.middle[1] = p[0].y + p[1].y + p[2].y;
            tri.middle[2] = p[0].z + p[1].z + p[2].z;
            tri.box = {{std::min({p[0].x, p[1].x, p[2].x}), std::min({p[0].y, p[1].y, p[2].y}), std::min({p[0].z, p[1].z, p[2].z})},
                       {std::max({p[0].x, p[1].x, p[2].x}), std::max({p[0].y, p[1].y, p[2].y}), std::max({p[0].z, p[1].z, p[2].z})}};
        }
        return true;
    }

    Box Around(uint32_t from, uint32_t to) const
    {
        Box b = m_triangles[from].box;
        for (uint32_t t = from + 1u; t < to; ++t)
        {
            const Box& o = m_triangles[t].box;
            b.lo = {std::min(b.lo.x, o.lo.x), std::min(b.lo.y, o.lo.y), std::min(b.lo.z, o.lo.z)};
            b.hi = {std::max(b.hi.x, o.hi.x), std::max(b.hi.y, o.hi.y), std::max(b.hi.z, o.hi.z)};
        }
        return b;
    }

    static Side Longest(const Box& b)
    {
        const float x = b.hi.x - b.lo.x, y = b.hi.y - b.lo.y, z = b.hi.z - b.lo.z;
        return x >= y && x >= z ? Side{0, x} : z >= y ? Side{2, z} : Side{1, y};
    }

    // Not deeper than the number of halvings of primCount.
    void Halve(uint32_t from, uint32_t to, const Box& box, std::vector<DpcMeshPiece>* out)
    {
        const Side side = Longest(box);
        if (to - from <= kPieceTriangles || side.length * m_scale <= kPieceSize)
        {
            std::sort(m_triangles.begin() + from, m_triangles.begin() + to, [](const Triangle& a, const Triangle& b) { return a.number < b.number; });
            out->push_back({to - from, box.lo, box.hi});
            return;
        }
        const uint32_t middle = from + (to - from) / 2u;
        std::nth_element(m_triangles.begin() + from, m_triangles.begin() + middle, m_triangles.begin() + to,
                         [axis = side.axis](const Triangle& a, const Triangle& b) {
                             return a.middle[axis] != b.middle[axis] ? a.middle[axis] < b.middle[axis] : a.number < b.number;
                         });
        Halve(from, middle, Around(from, middle), out);
        Halve(middle, to, Around(middle, to), out);
    }

    std::vector<Triangle> m_triangles;
    std::vector<uint16_t> m_was;
    float m_scale = 1.0f;
};

// The meshes of an archive, before they are uploaded. With `cutbig` 0 nothing.
void CutSceneTriangles(DpcScene* scene, const WorldScene& placed, const char* what);

} // namespace fuelgx
