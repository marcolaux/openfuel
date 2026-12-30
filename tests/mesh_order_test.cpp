// tests/mesh_order_test.cpp: triangles in another order (triangle_order.h, mesh_order.h), on made up meshes only.
#include "fuelgx/mesh_order.h"

#include <stdio.h>
#include <string.h>

#include <array>

using namespace fuelgx;

static int g_checks = 0, g_fails = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_fails, printf("FAIL line %d: %s\n", __LINE__, #c)))

static uint32_t g_seed = 7u;
static uint32_t Random(uint32_t below)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return (g_seed >> 8) % below;
}

// A grid of `side` x `side` cells with its triangles thrown about.
static std::vector<uint16_t> Grid(uint32_t side)
{
    std::vector<uint16_t> l;
    for (uint32_t y = 0u; y < side; ++y)
        for (uint32_t x = 0u; x < side; ++x)
        {
            const uint16_t a = static_cast<uint16_t>(y * (side + 1u) + x), b = static_cast<uint16_t>(a + side + 1u);
            for (const uint16_t v : {a, static_cast<uint16_t>(a + 1u), b, b, static_cast<uint16_t>(a + 1u), static_cast<uint16_t>(b + 1u)})
                l.push_back(v);
        }
    for (uint32_t i = static_cast<uint32_t>(l.size() / 3u) - 1u; i > 0u; --i)
        std::swap_ranges(l.begin() + i * 3u, l.begin() + i * 3u + 3, l.begin() + Random(i + 1u) * 3u);
    return l;
}

static std::vector<std::array<uint16_t, 3>> Triangles(const std::vector<uint16_t>& l)
{
    std::vector<std::array<uint16_t, 3>> t(l.size() / 3u);
    for (size_t i = 0u; i < t.size() * 3u; ++i)
        t[i / 3u][i % 3u] = l[i];
    std::sort(t.begin(), t.end());
    return t;
}

int main()
{
    VertexWorkScratch scratch;
    const std::vector<uint16_t> grid = Grid(40u);
    for (const uint32_t kept : {12u, 16u, 32u})
    {
        std::vector<uint16_t> l = grid;
        TriangleOrder order(kept);
        order.Sort(l.data(), static_cast<uint32_t>(l.size()));
        CHECK(Triangles(l) == Triangles(grid)); // each with its corners in the same turn
        for (const uint32_t size : {8u, 12u, 16u, 24u, 32u})
        {
            const VertexWork was = CountVertexWork(grid.data(), static_cast<uint32_t>(grid.size()), size, &scratch);
            const VertexWork is = CountVertexWork(l.data(), static_cast<uint32_t>(l.size()), size, &scratch);
            CHECK(is.different == 41u * 41u && was.different == is.different);
            CHECK(is.worked * 2u < was.worked);
            CHECK(is.worked < is.different * (size == 8u ? 17u : 15u) / 10u); // good for a chip of any size
        }
    }
    {
        std::vector<uint16_t> l = {5, 5, 5, 1, 2, 2, 5, 1, 2, 65535, 0, 5}; // no areas, the ends of the numbers
        const auto was = Triangles(l);
        TriangleOrder order(16u);
        order.Sort(l.data(), static_cast<uint32_t>(l.size()));
        CHECK(Triangles(l) == was);
        order.Sort(l.data(), 0u);
    }

    // Two groups of a buffer, the second blended, from a base vertex.
    DpcMesh mesh;
    mesh.vbs.resize(1u);
    mesh.vbs[0].stride = 12u;
    mesh.vbs[0].vertexCount = 2000u;
    mesh.vbs[0].bytes.resize(2000u * 12u);
    for (uint32_t i = 0u; i < 2000u; ++i)
        memcpy(mesh.vbs[0].bytes.data() + i * 12u, &i, 4u);
    mesh.ibs.resize(1u);
    mesh.ibs[0].indices = grid;
    mesh.ibs[0].indices.insert(mesh.ibs[0].indices.end(), {30, 10, 20, 0, 10, 30});
    mesh.groups.resize(2u);
    mesh.groups[0].primCount = 3200u;
    mesh.groups[0].materialLinkId = 1u;
    mesh.groups[0].numVertices = 1681u;
    mesh.groups[1].primCount = 2u;
    mesh.groups[1].startIndex = 9600u;
    mesh.groups[1].baseVertexIndex = 1700;
    mesh.groups[1].materialLinkId = 2u;
    const DpcMesh was = mesh;
    const auto drawn = [](const DpcMesh& m, size_t group) { // what the corners of the triangles are
        const DpcDrawGroup& g = m.groups[group];
        std::vector<uint16_t> out;
        for (uint32_t i = 0u; i < g.primCount * 3u; ++i)
        {
            const uint32_t local = m.ibs[0].indices[g.startIndex + i];
            CHECK(local >= g.minVertexIndex && local < g.minVertexIndex + g.numVertices);
            uint32_t name;
            memcpy(&name, m.vbs[0].bytes.data() + (local + static_cast<uint32_t>(g.baseVertexIndex)) * 12u, 4u);
            out.push_back(static_cast<uint16_t>(name));
        }
        return out;
    };
    mesh.groups[1].numVertices = 31u;
    TriangleOrder order(kOrderKept);
    OrderedTriangles sum;
    OrderMeshTriangles(&mesh, [](uint32_t link) { return link == 2u; }, &order, &scratch, &sum);
    CHECK(sum.seen == 3200u && sum.sorted == 3200u && sum.after < sum.before);
    CHECK(std::equal(mesh.ibs[0].indices.begin() + 9600, mesh.ibs[0].indices.end(), was.ibs[0].indices.begin() + 9600));
    OrderedTriangles again;
    const std::vector<uint16_t> once = mesh.ibs[0].indices;
    OrderMeshTriangles(&mesh, [](uint32_t) { return true; }, &order, &scratch, &again);
    CHECK(again.seen == 0u && mesh.ibs[0].indices == once);

    CHECK(RenumberMeshVertices(&mesh));
    CHECK(Triangles(drawn(mesh, 0u)) == Triangles(grid));
    CHECK((drawn(mesh, 1u) == std::vector<uint16_t>{1730, 1710, 1720, 1700, 1710, 1730})); // the same order too
    uint32_t next = 0u;
    bool inTurn = true;
    for (const uint16_t v : mesh.ibs[0].indices)
    {
        inTurn = inTurn && v <= next;
        next += v == next ? 1u : 0u;
    }
    CHECK(inTurn && next == 1681u + 4u);
    std::vector<uint8_t> kept(2000u, 0u);
    for (uint32_t i = 0u; i < 2000u; ++i)
    {
        uint32_t name;
        memcpy(&name, mesh.vbs[0].bytes.data() + i * 12u, 4u);
        kept[name] = 1u;
    }
    CHECK(std::count(kept.begin(), kept.end(), 1) == 2000);
    DpcMesh second = was;
    second.groups[1].extraStreams = 1u;
    CHECK(!RenumberMeshVertices(&second) && second.ibs[0].indices == was.ibs[0].indices);
    second = was;
    second.groups[1].startIndex = 9597u; // shares a triangle with the first group
    CHECK(!RenumberMeshVertices(&second) && second.vbs[0].bytes == was.vbs[0].bytes);

    printf("mesh_order_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
