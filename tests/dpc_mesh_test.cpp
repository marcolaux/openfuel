// tests/dpc_mesh_test.cpp
//
// Host unit test for fuelgx/dpc_mesh.h:
//   1. Synthetic portable tests for DpcNameId, DpcDecodeRS, and ParseMeshPcPayload (always executed).
//   2. Real retail .DPC 3D asset tests opening archives directly from $FUEL_GAME_DIR or $HOME/Projects/fuel-game
//      at runtime (exits 0 with "SKIPPED" when retail assets are absent).
//
// Strictly zero retail bytes, strings, or asset literals are embedded in this file.

#include "fuelgx/dpc_mesh.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <string>
#include <vector>

namespace
{

using namespace fuelgx;

int g_failures = 0;

#define CHECK(cond, ...)                                                               \
    do                                                                                 \
    {                                                                                  \
        if (!(cond))                                                                   \
        {                                                                              \
            fprintf(stderr, "FAIL [%s:%d]: ", __FILE__, __LINE__);                     \
            fprintf(stderr, __VA_ARGS__);                                              \
            fprintf(stderr, "\n");                                                     \
            ++g_failures;                                                              \
        }                                                                              \
    } while (0)

bool FileExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
}

bool DirExists(const std::string& path)
{
    struct stat st;
    return stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

void AppendLe16(std::vector<uint8_t>* buf, uint16_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
}

void AppendLe32(std::vector<uint8_t>* buf, uint32_t v)
{
    buf->push_back(static_cast<uint8_t>(v & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 8) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 16) & 0xFFu));
    buf->push_back(static_cast<uint8_t>((v >> 24) & 0xFFu));
}

void AppendLeF32(std::vector<uint8_t>* buf, float f)
{
    uint32_t u = 0;
    memcpy(&u, &f, 4);
    AppendLe32(buf, u);
}

void TestSyntheticPrimitives()
{
    // 1. Case-insensitive Name_Z::GetID CRCs match the engine's class registrations.
    CHECK(DpcNameId("Mesh_Z") == kClassCrcMeshZ, "Mesh_Z CRC mismatch");
    CHECK(DpcNameId("mesh_z") == kClassCrcMeshZ, "case-insensitive mesh_z CRC mismatch");
    CHECK(DpcNameId("Skin_Z") == kClassCrcSkinZ, "Skin_Z CRC mismatch");
    CHECK(DpcNameId("Skel_Z") == kClassCrcSkelZ, "Skel_Z CRC mismatch");
    CHECK(DpcNameId("Lod_Z") == kClassCrcLodZ, "Lod_Z CRC mismatch");
    CHECK(DpcNameId("Surface_Z") == kClassCrcSurfaceZ, "Surface_Z CRC mismatch");
    CHECK(DpcNameId("Bitmap_Z") == kClassCrcBitmapZ, "Bitmap_Z CRC mismatch");
    CHECK(DpcNameId("Material_Z") == kClassCrcMaterialZ, "Material_Z CRC mismatch");
    CHECK(DpcNameId("MaterialObj_Z") == kClassCrcMaterialObjZ, "MaterialObj_Z CRC mismatch");

    // 2. Synthetic UnPack_Z::DecodeRS stream: 4 literal bytes ('A','B','C','D') + 1 LZ back-ref (dist=4, len=4 -> "ABCD").
    //    flags = 0x08000000 (4 literals = 0, 5th bit = 1, low 2 bits = 0 -> shift=14, mask=0x3FFF).
    //    backref temp = ((len - 3) << 14) | (dist - 1) = (1 << 14) | 3 = 0x4003 (big-endian: 0x40, 0x03).
    std::vector<uint8_t> rsStream;
    AppendLe32(&rsStream, 8u);  // unpackedSize = 8
    AppendLe32(&rsStream, 18u); // packedSize = 18
    rsStream.push_back(0x08u);
    rsStream.push_back(0x00u);
    rsStream.push_back(0x00u);
    rsStream.push_back(0x00u);
    rsStream.push_back('A');
    rsStream.push_back('B');
    rsStream.push_back('C');
    rsStream.push_back('D');
    rsStream.push_back(0x40u);
    rsStream.push_back(0x03u);

    uint8_t decoded[8] = {};
    CHECK(DpcDecodeRS(rsStream.data(), rsStream.size(), decoded, sizeof(decoded)), "synthetic DecodeRS failed");
    CHECK(memcmp(decoded, "ABCDABCD", 8) == 0, "synthetic DecodeRS output mismatch");

    // 3. Direct raw slice test of ParseMeshPcPayload on a synthetic 3-vertex, 1-triangle VertexND_Z mesh.
    std::vector<uint8_t> payload;
    AppendLe32(&payload, 0u); // pointCount
    AppendLe32(&payload, 0u); // rotCount
    AppendLe32(&payload, 0u); // uvCount
    AppendLe32(&payload, 0u); // normCount
    AppendLe32(&payload, 0u); // stripCount
    AppendLe32(&payload, 0u); // group9CCount
    AppendLe32(&payload, 1u); // materialCount
    AppendLe32(&payload, 0x12345678u);
    AppendLe32(&payload, 0u); // bvh1
    AppendLe32(&payload, 0u); // bvh2
    AppendLe32(&payload, 0u); // col
    // 1 VB: 3 vertices x 36 bytes
    AppendLe32(&payload, 1u);
    AppendLe32(&payload, 3u);
    AppendLe32(&payload, 36u);
    AppendLe32(&payload, 0x22u);
    const float triPos[3][3] = {{-1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 2.0f, 0.5f}};
    for (int v = 0; v < 3; ++v)
    {
        AppendLeF32(&payload, triPos[v][0]);
        AppendLeF32(&payload, triPos[v][1]);
        AppendLeF32(&payload, triPos[v][2]);
        for (int pad = 0; pad < 6; ++pad)
            AppendLe32(&payload, 0u);
    }
    // 1 IB: 3 indices
    AppendLe32(&payload, 1u);
    AppendLe32(&payload, 3u);
    AppendLe32(&payload, 0x22u);
    AppendLe16(&payload, 0u);
    AppendLe16(&payload, 1u);
    AppendLe16(&payload, 2u);
    // extraStreams = 0, drawGroupCount = 1
    AppendLe32(&payload, 0u);
    AppendLe32(&payload, 1u);
    AppendLe32(&payload, 0u); // vbIndex
    AppendLe32(&payload, 0u); // ibIndex
    AppendLe32(&payload, 0u); // extraStreams
    AppendLe32(&payload, 0u); // extraIndex
    AppendLe16(&payload, static_cast<uint16_t>(PrimitiveTriangleList));
    AppendLe16(&payload, 0u); // shaderId = 0
    AppendLe16(&payload, 0u); // minVertexIndex
    AppendLe16(&payload, 0u); // pad16
    AppendLe32(&payload, 3u); // numVertices
    AppendLe32(&payload, 0u); // startIndex
    AppendLe32(&payload, 1u); // primCount
    AppendLe32(&payload, 0u); // baseVertexIndex
    AppendLe32(&payload, 0u); // startVertex
    AppendLe16(&payload, 36u); // stride
    AppendLe16(&payload, 0u);  // materialIndex = 0
    AppendLe32(&payload, 0u);  // subPartitionCount = 0
    // Morph targets + tail
    AppendLe32(&payload, 0u);
    AppendLe32(&payload, 0u);
    AppendLe32(&payload, 0u);
    AppendLe32(&payload, 0u);
    AppendLe32(&payload, 0u);

    DpcMesh synMesh;
    CHECK(ParseMeshPcPayload(payload.data(), payload.size(), 0u, &synMesh, false), "synthetic ParseMeshPcPayload failed");
    CHECK(synMesh.vbs.size() == 1u && synMesh.vbs[0].vertexCount == 3u, "synthetic VB count");
    CHECK(synMesh.ibs.size() == 1u && synMesh.ibs[0].indexCount == 3u, "synthetic IB count");
    CHECK(synMesh.groups.size() == 1u && synMesh.groups[0].materialLinkId == 0x12345678u, "synthetic material link");
    CHECK(synMesh.hasBounds && synMesh.bboxMin.x == -1.0f && synMesh.bboxMax.y == 2.0f, "synthetic bounds");
}

struct ArchiveStats
{
    uint32_t loadedMeshes = 0;
    uint32_t totalVerts = 0;
    uint32_t totalIndices = 0;
    uint32_t totalDrawGroups = 0;
    uint32_t resolvedMaterials = 0;
    uint32_t resolvedBitmaps = 0;
};

void ValidateSceneGeometry(const char* label, const DpcScene& scene, ArchiveStats* statsOut)
{
    ArchiveStats st;
    CHECK(scene.framingErrors == 0u, "%s: framingErrors=%u", label, scene.framingErrors);
    CHECK(scene.decompressionErrors == 0u, "%s: decompressionErrors=%u", label, scene.decompressionErrors);
    CHECK(scene.payloadParseErrors == 0u, "%s: payloadParseErrors=%u", label, scene.payloadParseErrors);

    for (size_t mi = 0; mi < scene.meshes.size(); ++mi)
    {
        const DpcMesh& m = scene.meshes[mi];
        if (!m.bodyLoaded)
            continue;
        ++st.loadedMeshes;
        CHECK(!m.vbs.empty(), "%s mesh[%zu]: empty VBs", label, mi);
        CHECK(!m.ibs.empty(), "%s mesh[%zu]: empty IBs", label, mi);
        CHECK(!m.groups.empty(), "%s mesh[%zu]: empty draw groups", label, mi);
        CHECK(m.hasBounds, "%s mesh[%zu]: missing bounds", label, mi);
        CHECK(isfinite(m.bboxMin.x) && isfinite(m.bboxMin.y) && isfinite(m.bboxMin.z) &&
                  isfinite(m.bboxMax.x) && isfinite(m.bboxMax.y) && isfinite(m.bboxMax.z),
              "%s mesh[%zu]: non-finite bbox", label, mi);
        const float extent = (m.bboxMax.x - m.bboxMin.x) + (m.bboxMax.y - m.bboxMin.y) + (m.bboxMax.z - m.bboxMin.z);
        CHECK(extent > 1e-5f, "%s mesh[%zu]: degenerate bbox extent=%f", label, mi, static_cast<double>(extent));
        if (m.header.valid && !scene.isLegacy07)
        {
            // The header sphere encloses the vertices: its centre lies in the box and its radius reaches the far side.
            const Vec3f& c = m.header.bsphereCenter;
            const float reachX = fmaxf(m.bboxMax.x - c.x, c.x - m.bboxMin.x);
            const float reachY = fmaxf(m.bboxMax.y - c.y, c.y - m.bboxMin.y);
            const float reachZ = fmaxf(m.bboxMax.z - c.z, c.z - m.bboxMin.z);
            const float reach = fmaxf(reachX, fmaxf(reachY, reachZ));
            CHECK(m.header.bsphereRadius >= reach * 0.99f - 0.02f, "%s mesh[%zu]: header sphere r=%f does not reach %f",
                  label, mi, static_cast<double>(m.header.bsphereRadius), static_cast<double>(reach));
        }

        for (size_t vi = 0; vi < m.vbs.size(); ++vi)
        {
            const DpcVertexStream& vb = m.vbs[vi];
            CHECK(vb.vertexCount > 0u && vb.stride >= 12u, "%s mesh[%zu] vb[%zu]: bad count/stride", label, mi, vi);
            CHECK(vb.bytes.size() == static_cast<size_t>(vb.vertexCount) * vb.stride,
                  "%s mesh[%zu] vb[%zu]: byte length mismatch", label, mi, vi);
            st.totalVerts += vb.vertexCount;
            for (uint32_t k = 0; k < vb.vertexCount; ++k)
            {
                float xyz[3] = {};
                memcpy(xyz, vb.bytes.data() + static_cast<size_t>(k) * vb.stride, 12);
                if (!isfinite(xyz[0]) || !isfinite(xyz[1]) || !isfinite(xyz[2]))
                {
                    CHECK(false, "%s mesh[%zu] vb[%zu] v[%u]: NaN/Inf position", label, mi, vi, k);
                    break;
                }
            }
        }

        for (size_t ii = 0; ii < m.ibs.size(); ++ii)
        {
            const DpcIndexStream& ib = m.ibs[ii];
            CHECK(ib.indexCount > 0u && ib.indices.size() == ib.indexCount,
                  "%s mesh[%zu] ib[%zu]: bad index buffer", label, mi, ii);
            st.totalIndices += ib.indexCount;
        }

        for (size_t gi = 0; gi < m.groups.size(); ++gi)
        {
            const DpcDrawGroup& g = m.groups[gi];
            ++st.totalDrawGroups;
            CHECK(IsValidMeshShaderId(g.shaderId), "%s mesh[%zu] dg[%zu]: invalid shaderId=%u",
                  label, mi, gi, static_cast<unsigned>(g.shaderId));
            CHECK(g.vbIndex < m.vbs.size() && g.ibIndex < m.ibs.size(),
                  "%s mesh[%zu] dg[%zu]: vb/ib index out of range", label, mi, gi);
            if (g.vbIndex >= m.vbs.size() || g.ibIndex >= m.ibs.size())
                continue;

            const DpcVertexStream& vb = m.vbs[g.vbIndex];
            const DpcIndexStream& ib = m.ibs[g.ibIndex];
            const uint32_t expStride = ExpectedStrideForShaderId(g.shaderId);
            if (expStride != 0u)
            {
                CHECK(vb.stride == expStride, "%s mesh[%zu] dg[%zu]: shaderId %u stride %u != expected %u",
                      label, mi, gi, static_cast<unsigned>(g.shaderId), vb.stride, expStride);
            }

            uint32_t drawIndexCount = 0;
            if (g.primType == PrimitiveTriangleList)
                drawIndexCount = g.primCount * 3u;
            else if (g.primType == PrimitiveTriangleStrip)
                drawIndexCount = g.primCount + 2u;
            else if (g.primType == PrimitiveQuadsPrivate)
                drawIndexCount = g.primCount * 6u;
            else
                CHECK(false, "%s mesh[%zu] dg[%zu]: unsupported primType=%u", label, mi, gi, static_cast<unsigned>(g.primType));

            CHECK(g.primCount > 0u && g.startIndex + drawIndexCount <= ib.indices.size(),
                  "%s mesh[%zu] dg[%zu]: index slice [%u + %u] > %zu",
                  label, mi, gi, g.startIndex, drawIndexCount, ib.indices.size());

            if (g.startIndex + drawIndexCount <= ib.indices.size())
            {
                for (uint32_t k = 0; k < drawIndexCount; ++k)
                {
                    const int64_t effVert = static_cast<int64_t>(g.baseVertexIndex) +
                                            static_cast<int64_t>(ib.indices[g.startIndex + k]);
                    if (effVert < 0 || effVert >= static_cast<int64_t>(vb.vertexCount))
                    {
                        CHECK(false, "%s mesh[%zu] dg[%zu]: index[%u]=%lld out of [0, %u)",
                              label, mi, gi, k, static_cast<long long>(effVert), vb.vertexCount);
                        break;
                    }
                }
            }

            if (g.materialLinkId != 0u)
            {
                if (const DpcMaterial* mat = scene.FindMaterial(g.materialLinkId))
                {
                    ++st.resolvedMaterials;
                    for (int t = 0; t < 8; ++t)
                    {
                        if (mat->textureLinkIds[t] != 0u)
                        {
                            if (const DpcBitmap* bm = scene.FindBitmap(mat->textureLinkIds[t]))
                            {
                                if (bm->bodyLoaded && !bm->pixels.empty())
                                    ++st.resolvedBitmaps;
                            }
                        }
                    }
                }
            }
        }
    }

    for (size_t si = 0; si < scene.surfaces.size(); ++si)
    {
        const DpcSurface& sf = scene.surfaces[si];
        if (!sf.bodyLoaded)
            continue;
        CHECK(!sf.points.empty() && !sf.patches.empty(), "%s surface[%zu]: empty points/patches", label, si);
        CHECK(sf.hasBounds, "%s surface[%zu]: missing bounds", label, si);
        CHECK(sf.triVb.vertexCount > 0u && sf.triIb.indexCount > 0u && !sf.triGroups.empty(),
              "%s surface[%zu]: patch triangulation produced 0 triangles", label, si);
        // Its edges start at four corners only if each runs the right way round
        for (size_t v = 0; v + 4u <= sf.triVb.bytes.size() / 36u; v += 4u)
        {
            Vec3f c[4];
            for (size_t k = 0; k < 4u; ++k)
                memcpy(&c[k], sf.triVb.bytes.data() + (v + k) * 36u, sizeof(Vec3f));
            bool apart = true;
            for (size_t k = 0; k < 4u; ++k)
                apart = apart && memcmp(&c[k], &c[(k + 1u) % 4u], sizeof(Vec3f)) != 0;
            CHECK(apart, "%s surface[%zu]: patch %zu has two corners in one place", label, si, v / 4u);
        }
    }

    if (statsOut)
        *statsOut = st;
}

} // namespace

int main()
{
    TestSyntheticPrimitives();
    if (g_failures != 0)
        return 1;

    std::string gameDir;
    if (const char* envDir = getenv("FUEL_GAME_DIR"))
    {
        if (envDir[0] != '\0')
            gameDir = envDir;
    }
    if (gameDir.empty())
    {
        if (const char* home = getenv("HOME"))
            gameDir = std::string(home) + "/Projects/fuel-game";
    }

    const std::string datasDir = gameDir + "/DATAS";
    if (gameDir.empty() || !DirExists(datasDir))
    {
        printf("dpc_mesh_test: synthetic checks ok; retail tests SKIPPED (no %s)\n", datasDir.c_str());
        return 0;
    }

    // 1. DATAS/FONTES.DPC (.09, starter set: 5 3D meshes + 4 Lod_Z + 14 Material_Z + 11 Bitmap_Z)
    const std::string fontesPath = datasDir + "/FONTES.DPC";
    if (FileExists(fontesPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(fontesPath.c_str(), &s), "LoadDpcSceneFromFile(FONTES.DPC) failed");
        ArchiveStats st;
        ValidateSceneGeometry("FONTES.DPC", s, &st);
        CHECK(st.loadedMeshes == 5u, "FONTES.DPC expected 5 meshes, got %u", st.loadedMeshes);
        CHECK(s.lods.size() == 4u, "FONTES.DPC expected 4 Lod_Z, got %zu", s.lods.size());
        CHECK(st.resolvedMaterials == 5u && st.resolvedBitmaps >= 5u,
              "FONTES.DPC material/bitmap resolution (%u, %u)", st.resolvedMaterials, st.resolvedBitmaps);

        // Cross-check LoadDpcSceneFromMemory against LoadDpcSceneFromFile.
        FILE* f = fopen(fontesPath.c_str(), "rb");
        CHECK(f != nullptr, "fopen FONTES.DPC");
        if (f)
        {
            fseek(f, 0, SEEK_END);
            const size_t len = static_cast<size_t>(ftell(f));
            fseek(f, 0, SEEK_SET);
            std::vector<uint8_t> mem(len);
            CHECK(fread(mem.data(), 1, len, f) == len, "fread FONTES.DPC");
            fclose(f);
            DpcScene sm;
            CHECK(LoadDpcSceneFromMemory(mem.data(), mem.size(), &sm), "LoadDpcSceneFromMemory(FONTES.DPC) failed");
            CHECK(sm.meshes.size() == s.meshes.size() && sm.bitmaps.size() == s.bitmaps.size(),
                  "FONTES.DPC memory vs file mismatch");
        }
        printf("dpc_mesh_test: FONTES.DPC ok (meshes=%u verts=%u indices=%u mats=%zu bitmaps=%zu)\n",
               st.loadedMeshes, st.totalVerts, st.totalIndices, s.materials.size(), s.bitmaps.size());
    }

    // 2. DATAS/P_MOTO.DPC (.07, starter set: 1 3D motorcycle mesh 2,015 verts / 4,992 indices + Skin_Z + 9 Material_Z + 3 Bitmap_Z)
    const std::string pmotoPath = datasDir + "/P_MOTO.DPC";
    if (FileExists(pmotoPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(pmotoPath.c_str(), &s), "LoadDpcSceneFromFile(P_MOTO.DPC) failed");
        ArchiveStats st;
        ValidateSceneGeometry("P_MOTO.DPC", s, &st);
        CHECK(st.loadedMeshes == 1u && st.totalVerts == 2015u && st.totalIndices == 4992u,
              "P_MOTO.DPC expected 1 mesh (2015v/4992i), got %u (%uv/%ui)",
              st.loadedMeshes, st.totalVerts, st.totalIndices);
        CHECK(st.resolvedMaterials == 3u && st.resolvedBitmaps >= 3u,
              "P_MOTO.DPC material/bitmap resolution (%u, %u)", st.resolvedMaterials, st.resolvedBitmaps);
        printf("dpc_mesh_test: P_MOTO.DPC ok (meshes=%u verts=%u indices=%u dgs=%u mats=%zu bitmaps=%zu)\n",
               st.loadedMeshes, st.totalVerts, st.totalIndices, st.totalDrawGroups, s.materials.size(), s.bitmaps.size());
    }

    // 3. DATAS/P_BUGGY.DPC (.09, starter set: SkinPc_Z + Skel_Z + Lod_Z) & DATAS/LWYOMING.DPC (MaterialObj_Z + Material_Z + Bitmap_Z)
    const std::string pbuggyPath = datasDir + "/P_BUGGY.DPC";
    if (FileExists(pbuggyPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(pbuggyPath.c_str(), &s), "LoadDpcSceneFromFile(P_BUGGY.DPC) failed");
        ValidateSceneGeometry("P_BUGGY.DPC", s, nullptr);
        CHECK(s.skins.size() == 1u && s.skels.size() == 1u && s.lods.size() == 1u,
              "P_BUGGY.DPC Skin/Skel/Lod counts (%zu/%zu/%zu)", s.skins.size(), s.skels.size(), s.lods.size());
        printf("dpc_mesh_test: P_BUGGY.DPC ok (skins=%zu skels=%zu bones=%zu lods=%zu)\n",
               s.skins.size(), s.skels.size(), s.skels.empty() ? 0u : s.skels[0].bones.size(), s.lods.size());
    }

    const std::string lwyomingPath = datasDir + "/LWYOMING.DPC";
    if (FileExists(lwyomingPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(lwyomingPath.c_str(), &s), "LoadDpcSceneFromFile(LWYOMING.DPC) failed");
        ValidateSceneGeometry("LWYOMING.DPC", s, nullptr);
        CHECK(s.materialObjs.size() == 1u && s.materials.size() == 2u && s.bitmaps.size() == 2u,
              "LWYOMING.DPC counts (%zu/%zu/%zu)", s.materialObjs.size(), s.materials.size(), s.bitmaps.size());
        printf("dpc_mesh_test: LWYOMING.DPC ok (materialObjs=%zu mats=%zu bitmaps=%zu)\n",
               s.materialObjs.size(), s.materials.size(), s.bitmaps.size());
    }

    // 4. DATAS/VEH.DPC (.09 + streamed resource bank: 44 vehicle MeshPc_Z + 19 SkinPc_Z + 16 Skel_Z + 18 Lod_Z + 94 Material_Z)
    const std::string vehPath = datasDir + "/VEH.DPC";
    if (FileExists(vehPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(vehPath.c_str(), &s), "LoadDpcSceneFromFile(VEH.DPC) failed");
        ArchiveStats st;
        ValidateSceneGeometry("VEH.DPC", s, &st);
        CHECK(st.loadedMeshes == 44u, "VEH.DPC expected 44 streamed meshes, got %u", st.loadedMeshes);
        CHECK(s.skins.size() == 19u && s.skels.size() == 16u && s.lods.size() == 18u,
              "VEH.DPC Skin/Skel/Lod counts (%zu/%zu/%zu)", s.skins.size(), s.skels.size(), s.lods.size());
        CHECK(st.resolvedMaterials > 30u && st.resolvedBitmaps > 20u,
              "VEH.DPC material/bitmap resolution (%u, %u)", st.resolvedMaterials, st.resolvedBitmaps);
        uint32_t skinnedTotal = 0u;
        uint32_t skinnedUnlinked = 0u;
        uint32_t skinnedMissingMat = 0u;
        uint32_t skinnedMissingDiffuse = 0u;
        for (size_t mi = 0; mi < s.meshes.size(); ++mi)
        {
            const DpcMesh& m = s.meshes[mi];
            if (!m.bodyLoaded)
                continue;
            for (size_t gi = 0; gi < m.groups.size(); ++gi)
            {
                const DpcDrawGroup& g = m.groups[gi];
                if (g.shaderId < 2u || g.shaderId > 5u)
                    continue;
                ++skinnedTotal;
                if (g.materialLinkId == 0u)
                {
                    ++skinnedUnlinked;
                    continue;
                }
                const DpcMaterial* mat = s.FindMaterial(g.materialLinkId);
                if (!mat)
                {
                    ++skinnedMissingMat;
                    continue;
                }
                const DpcBitmap* bm = (mat->textureLinkIds[0] != 0u) ? s.FindBitmap(mat->textureLinkIds[0]) : nullptr;
                if (!bm || !bm->bodyLoaded || bm->pixels.empty())
                    ++skinnedMissingDiffuse;
            }
        }
        CHECK(skinnedTotal > 0u, "VEH.DPC expected skinned draw groups (shaderId 2..5)");
        CHECK(skinnedUnlinked == 0u, "VEH.DPC unlinked skinned draw groups=%u/%u", skinnedUnlinked, skinnedTotal);
        CHECK(skinnedMissingMat == 0u, "VEH.DPC skinned draw groups missing DpcMaterial=%u/%u",
              skinnedMissingMat, skinnedTotal);
        CHECK(skinnedMissingDiffuse == 0u, "VEH.DPC skinned draw groups missing diffuse DpcBitmap=%u/%u",
              skinnedMissingDiffuse, skinnedTotal);
        printf("dpc_mesh_test: VEH.DPC ok (meshes=%u verts=%u indices=%u dgs=%u skinned=%u skins=%zu skels=%zu lods=%zu mats=%zu bitmaps=%zu)\n",
               st.loadedMeshes, st.totalVerts, st.totalIndices, st.totalDrawGroups, skinnedTotal,
               s.skins.size(), s.skels.size(), s.lods.size(), s.materials.size(), s.bitmaps.size());
    }

    // 5. WORLD/MENU.DPC (.09: SurfacePc_Z Bezier patch surface + 39 Material_Z + 38 Bitmap_Z)
    const std::string menuWorldPath = gameDir + "/WORLD/MENU.DPC";
    if (FileExists(menuWorldPath))
    {
        DpcScene s;
        CHECK(LoadDpcSceneFromFile(menuWorldPath.c_str(), &s), "LoadDpcSceneFromFile(WORLD/MENU.DPC) failed");
        ValidateSceneGeometry("WORLD/MENU.DPC", s, nullptr);
        CHECK(s.surfaces.size() == 1u && s.surfaces[0].triVb.vertexCount > 0u,
              "WORLD/MENU.DPC expected 1 triangulated Surface_Z");
        printf("dpc_mesh_test: WORLD/MENU.DPC ok (surfaces=%zu triVerts=%u triIndices=%u mats=%zu bitmaps=%zu)\n",
               s.surfaces.size(), s.surfaces[0].triVb.vertexCount, s.surfaces[0].triIb.indexCount,
               s.materials.size(), s.bitmaps.size());
    }

    if (g_failures != 0)
    {
        fprintf(stderr, "dpc_mesh_test: %d failure(s)\n", g_failures);
        return 1;
    }
    printf("dpc_mesh_test: PASS\n");
    return 0;
}
