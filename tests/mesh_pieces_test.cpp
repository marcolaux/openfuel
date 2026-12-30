// tests/mesh_pieces_test.cpp: great draws in pieces (mesh_pieces.h), on made up meshes only.
#include "fuelgx/mesh_pieces.h"

#include <stdio.h>
#include <stdlib.h>

#include <array>

using namespace fuelgx;

static int g_checks = 0, g_fails = 0;
#define CHECK(c) (++g_checks, (c) ? (void)0 : (void)(++g_fails, printf("FAIL line %d: %s\n", __LINE__, #c)))

// A flat grid of side x side cells of `size` metres, from vertex `base` on, its triangles thrown about.
static void AddGrid(DpcMesh* m, uint32_t side, float size, uint32_t base, uint32_t material)
{
    DpcVertexStream& vb = m->vbs[0];
    vb.bytes.resize((base + (side + 1u) * (side + 1u)) * vb.stride);
    for (uint32_t y = 0u; y <= side; ++y)
        for (uint32_t x = 0u; x <= side; ++x)
        {
            const Vec3f p = {x * size, static_cast<float>((x * 7u + y * 3u) % 5u), y * size};
            memcpy(vb.bytes.data() + (base + y * (side + 1u) + x) * vb.stride, &p, sizeof(p));
        }
    std::vector<std::array<uint16_t, 3>> t;
    for (uint32_t y = 0u; y < side; ++y)
        for (uint32_t x = 0u; x < side; ++x)
        {
            const uint16_t a = static_cast<uint16_t>(y * (side + 1u) + x), b = static_cast<uint16_t>(a + side + 1u);
            t.push_back({a, static_cast<uint16_t>(a + 1u), b});
            t.push_back({b, static_cast<uint16_t>(a + 1u), static_cast<uint16_t>(b + 1u)});
        }
    for (size_t i = t.size() - 1u; i > 0u; --i)
        std::swap(t[i], t[static_cast<size_t>(rand()) % (i + 1u)]);
    DpcDrawGroup g;
    g.startIndex = static_cast<uint32_t>(m->ibs[0].indices.size());
    g.primCount = static_cast<uint32_t>(t.size());
    g.baseVertexIndex = static_cast<int32_t>(base);
    g.materialLinkId = material;
    m->groups.push_back(g);
    for (const auto& c : t)
        m->ibs[0].indices.insert(m->ibs[0].indices.end(), c.begin(), c.end());
}

static std::vector<std::array<uint16_t, 3>> Triangles(const DpcMesh& m, const DpcDrawGroup& g)
{
    std::vector<std::array<uint16_t, 3>> t(g.primCount);
    for (uint32_t i = 0u; i < g.primCount * 3u; ++i)
        t[i / 3u][i % 3u] = m.ibs[0].indices[g.startIndex + i];
    return t;
}

int main()
{
    DpcMesh mesh;
    mesh.vbs.resize(1u);
    mesh.vbs[0].stride = 36u;
    mesh.ibs.resize(1u);
    AddGrid(&mesh, 40u, 25.0f, 0u, 1u);    // great: 3200 triangles, 1000 m
    AddGrid(&mesh, 40u, 25.0f, 1681u, 2u); // blended
    AddGrid(&mesh, 40u, 0.5f, 3362u, 1u);  // many triangles, but small
    AddGrid(&mesh, 9u, 100.0f, 5043u, 1u); // great, but few
    AddGrid(&mesh, 20u, 10.0f, 5143u, 1u);
    mesh.groups[4].shaderId = 7u; // cards turn to the camera
    const DpcMesh was = mesh;
    MeshCutter cutter;
    cutter.Cut(&mesh, [](uint32_t link) { return link == 2u; }, 1.0f);
    const DpcDrawGroup& g = mesh.groups[0];
    CHECK(cutter.cut == 3200u && cutter.seen == 3200u * 3u + 162u + 800u);
    CHECK(g.pieceCount == cutter.pieces && g.pieceCount >= 3200u / kPieceTriangles && g.pieceCount <= 2u * 3200u / kPieceTriangles + 2u);
    CHECK(mesh.pieces.size() == g.pieceCount);
    for (size_t i = 1u; i < mesh.groups.size(); ++i)
        CHECK(mesh.groups[i].pieceCount == 0u && Triangles(mesh, mesh.groups[i]) == Triangles(was, was.groups[i]));
    CHECK(mesh.vbs[0].bytes == was.vbs[0].bytes);

    // The same triangles, each with its corners in the same turn, and every piece within its box.
    auto a = Triangles(mesh, g), b = Triangles(was, was.groups[0]);
    const auto order = b;
    uint32_t at = 0u;
    for (uint32_t i = 0u; i < g.pieceCount; ++i)
    {
        const DpcMeshPiece& p = mesh.pieces[g.firstPiece + i];
        Vec3f lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
        size_t last = 0u;
        for (uint32_t t = at; t < at + p.triangles; ++t)
        {
            for (const uint16_t v : a[t])
            {
                Vec3f c;
                memcpy(&c, mesh.vbs[0].bytes.data() + v * 36u, sizeof(c));
                lo = {fminf(lo.x, c.x), fminf(lo.y, c.y), fminf(lo.z, c.z)};
                hi = {fmaxf(hi.x, c.x), fmaxf(hi.y, c.y), fmaxf(hi.z, c.z)};
            }
            const size_t number = static_cast<size_t>(std::find(order.begin(), order.end(), a[t]) - order.begin());
            CHECK(t == at || number > last); // the order of before within a piece (triorder)
            last = number;
        }
        CHECK(lo.x == p.lo.x && lo.y == p.lo.y && lo.z == p.lo.z && hi.x == p.hi.x && hi.y == p.hi.y && hi.z == p.hi.z);
        CHECK(p.triangles <= kPieceTriangles || fmaxf(hi.x - lo.x, hi.z - lo.z) <= kPieceSize);
        at += p.triangles;
    }
    CHECK(at == g.primCount);
    std::sort(a.begin(), a.end());
    std::sort(b.begin(), b.end());
    CHECK(a == b);

    // A mesh of 20 m that stands in the world at 110 times its size, as one in CR20; and the great one at a hundredth.
    DpcMesh small = was;
    MeshCutter scaled;
    scaled.Cut(&small, [](uint32_t link) { return link == 2u; }, 110.0f);
    CHECK(small.groups[2].pieceCount == g.pieceCount && small.groups[0].pieceCount == g.pieceCount && scaled.cut == 6400u);
    small = was;
    scaled.Cut(&small, [](uint32_t link) { return link == 2u; }, 0.01f);
    CHECK(small.pieces.empty() && small.ibs[0].indices == was.ibs[0].indices);

    // Runs: all that is kept is drawn, never twice, never more draws than there is room for.
    const DpcMeshPiece* pieces = &mesh.pieces[g.firstPiece];
    PieceRun runs[kMostPieceRuns];
    CHECK(PieceRuns(pieces, g.pieceCount, [](const DpcMeshPiece&) { return false; }, runs) == 0u);
    CHECK(PieceRuns(pieces, g.pieceCount, [](const DpcMeshPiece&) { return true; }, runs) == 1u && runs[0].first == 0u && runs[0].count == g.primCount);
    for (int round = 0; round < 2000; ++round)
    {
        const int share = rand() % 20 + 1;
        std::vector<char> keep(g.pieceCount);
        for (char& k : keep)
            k = rand() % 20 < share;
        const uint32_t n = PieceRuns(pieces, g.pieceCount, [&](const DpcMeshPiece& p) { return keep[static_cast<size_t>(&p - pieces)] != 0; }, runs);
        std::vector<char> drawn(g.primCount, 0);
        bool good = n <= kMostPieceRuns;
        for (uint32_t r = 0u; r < n; ++r)
        {
            good = good && runs[r].count > 0u && (r == 0u || runs[r].first >= runs[r - 1u].first + runs[r - 1u].count + kPieceGap);
            for (uint32_t t = runs[r].first; t < runs[r].first + runs[r].count; ++t)
                good = good && t < g.primCount && !drawn[t]++;
        }
        uint32_t first = 0u;
        for (uint32_t i = 0u; i < g.pieceCount; first += pieces[i++].triangles)
            for (uint32_t t = first; keep[i] && t < first + pieces[i].triangles; ++t)
                good = good && drawn[t];
        CHECK(good);
    }

    // What cannot be cut stays as it is: a shared list, a vertex that is not there, a point that is no number.
    for (int kind = 0; kind < 3; ++kind)
    {
        DpcMesh bad = was;
        if (kind == 0)
            bad.groups[1].startIndex = 9597u;
        else if (kind == 1)
            bad.ibs[0].indices[30] = 65535u;
        else
            memset(bad.vbs[0].bytes.data() + 36u * 5u, 0xFF, 4u);
        const std::vector<uint16_t> list = bad.ibs[0].indices;
        MeshCutter none;
        none.Cut(&bad, [](uint32_t link) { return link == 2u; }, 1.0f);
        CHECK(none.cut == 0u && bad.pieces.empty() && bad.ibs[0].indices == list);
    }
    MeshCutter empty;
    DpcMesh nothing;
    empty.Cut(&nothing, [](uint32_t) { return false; }, 1.0f);
    CHECK(empty.pieces == 0u);

    printf("mesh_pieces_test: %d checks, %d failures\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
