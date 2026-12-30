// The triangles of loaded meshes in the order of triangle_order.h (`triorder`). After BuildCollisionMesh and after the bones
// of a vehicle are measured: neither may see another order.
#pragma once

#include <math.h>

#include <algorithm>
#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"
#include "fuelgx/triangle_order.h"

namespace fuelgx
{

// Vertices worked on for a list when the last `size` are kept, and how many different ones it has.
struct VertexWork
{
    uint32_t worked = 0u, different = 0u;
};

// Kept from list to list: clearing a place for every number a vertex can have costs more than most lists.
struct VertexWorkScratch
{
    std::vector<uint32_t> last; // when each was worked on last, counted on over all lists
    uint32_t now = 0u;
};

inline VertexWork CountVertexWork(const uint16_t* list, uint32_t count, uint32_t size, VertexWorkScratch* scratch)
{
    uint32_t highest = 0u;
    for (uint32_t i = 0u; i < count; ++i)
        highest = std::max<uint32_t>(highest, list[i]);
    if (scratch->now > 0xFFFFFFFFu - count)
        *scratch = VertexWorkScratch();
    if (scratch->last.size() <= highest)
        scratch->last.resize(highest + 1u, 0u);
    const uint32_t start = scratch->now;
    uint32_t now = start;
    VertexWork w;
    for (uint32_t i = 0u; i < count; ++i)
    {
        uint32_t& last = scratch->last[list[i]];
        w.different += last <= start ? 1u : 0u;
        if (last <= start || now - last >= size)
            last = ++now;
    }
    w.worked = now - start;
    scratch->now = now;
    return w;
}

struct OrderedTriangles
{
    uint32_t seen = 0u, sorted = 0u; // triangles
    uint32_t before = 0u, after = 0u; // vertices worked on, 16 kept
};

constexpr uint32_t kOrderKept = 16u;

// `blended(linkId)`: whether the order is seen. Lists that would gain less than a tenth stay as they are: in the world they
// are three quarters of the triangles and a fifth of the gain, and the sorting is part of the loading time.
template <typename Blended>
void OrderMeshTriangles(DpcMesh* mesh, Blended blended, TriangleOrder* order, VertexWorkScratch* scratch, OrderedTriangles* sum)
{
    for (const DpcDrawGroup& g : mesh->groups)
    {
        if (g.primType != PrimitiveTriangleList || g.ibIndex >= mesh->ibs.size() || blended(g.materialLinkId))
            continue;
        std::vector<uint16_t>& list = mesh->ibs[g.ibIndex].indices;
        const uint32_t count = g.primCount * 3u;
        if (g.primCount > list.size() / 3u || g.startIndex > list.size() - count)
            continue;
        uint16_t* first = list.data() + g.startIndex;
        const VertexWork before = CountVertexWork(first, count, kOrderKept, scratch);
        sum->seen += g.primCount;
        sum->before += before.worked;
        uint32_t after = before.worked;
        if (before.worked * 10u > before.different * 11u)
        {
            order->Sort(first, count);
            after = CountVertexWork(first, count, kOrderKept, scratch).worked;
            sum->sorted += g.primCount;
        }
        sum->after += after;
    }
}

// The vertices in the order in which the lists use them first. False, and nothing done, when a group of the mesh reads its
// vertices in another way than by a list from the first buffer. Not for meshes whose vertices are known by number (dents).
inline bool RenumberMeshVertices(DpcMesh* mesh)
{
    for (const DpcDrawGroup& g : mesh->groups)
    {
        if (g.primType != PrimitiveTriangleList || g.extraStreams != 0u || g.startVertex != 0u || g.vbIndex >= mesh->vbs.size() ||
            g.ibIndex >= mesh->ibs.size() || (g.stride != 0u && g.stride != mesh->vbs[g.vbIndex].stride))
            return false;
        const DpcVertexStream& vb = mesh->vbs[g.vbIndex];
        const std::vector<uint16_t>& list = mesh->ibs[g.ibIndex].indices;
        const uint32_t count = g.primCount * 3u;
        if (vb.vertexCount > 65535u || vb.bytes.size() != static_cast<size_t>(vb.vertexCount) * vb.stride ||
            g.primCount > list.size() / 3u || g.startIndex > list.size() - count)
            return false;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const int64_t v = static_cast<int64_t>(list[g.startIndex + i]) + g.baseVertexIndex;
            if (v < 0 || v >= static_cast<int64_t>(vb.vertexCount))
                return false;
        }
        for (const DpcDrawGroup& o : mesh->groups) // a piece of a list that two groups share would be renumbered twice
            if (&o != &g && o.ibIndex == g.ibIndex && o.startIndex < g.startIndex + count && g.startIndex < o.startIndex + o.primCount * 3u)
                return false;
    }
    constexpr uint32_t kNone = 0xFFFFFFFFu;
    for (size_t b = 0u; b < mesh->vbs.size(); ++b)
    {
        DpcVertexStream& vb = mesh->vbs[b];
        std::vector<uint32_t> number(vb.vertexCount, kNone);
        std::vector<uint8_t> bytes(vb.bytes.size());
        uint32_t used = 0u;
        const auto take = [&](uint32_t v) {
            if (number[v] == kNone)
            {
                memcpy(bytes.data() + static_cast<size_t>(used) * vb.stride, vb.bytes.data() + static_cast<size_t>(v) * vb.stride, vb.stride);
                number[v] = used++;
            }
            return number[v];
        };
        bool any = false;
        for (DpcDrawGroup& g : mesh->groups)
        {
            if (g.vbIndex != b || g.primCount == 0u)
                continue;
            any = true;
            uint16_t* list = mesh->ibs[g.ibIndex].indices.data() + g.startIndex;
            uint32_t lowest = 0xFFFFu, highest = 0u;
            for (uint32_t i = 0u; i < g.primCount * 3u; ++i)
            {
                const uint32_t v = take(static_cast<uint32_t>(static_cast<int32_t>(list[i]) + g.baseVertexIndex));
                list[i] = static_cast<uint16_t>(v);
                lowest = std::min(lowest, v);
                highest = std::max(highest, v);
            }
            g.baseVertexIndex = 0;
            g.minVertexIndex = static_cast<uint16_t>(lowest);
            g.numVertices = highest - lowest + 1u;
        }
        if (!any)
            continue;
        for (uint32_t v = 0u; v < vb.vertexCount; ++v)
            take(v); // what nothing draws comes last
        vb.bytes.swap(bytes);
    }
    return true;
}

// With `triorder` 0 nothing. 1: the triangles; 2: and the vertices of what stands in the world. `world`: no vertex of it is
// known by number. On the thread that reads, where there is one.
void OrderSceneTriangles(DpcScene* scene, bool world, const char* what);
void OrderStreamedMesh(DpcMesh* mesh, bool (*blended)(void* user, uint32_t materialLinkId), void* user);

} // namespace fuelgx
