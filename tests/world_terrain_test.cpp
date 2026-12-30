// tests/world_terrain_test.cpp
//
// Host unit tests for fuelgx/world_terrain.h:
//   1. Synthetic format & runtime query tests (Class CRCs, Format-6 Binary_Z 4x4 dictionary-delta decoder,
//      GwRoad_Z 5-byte signed 20-bit vertex decoder, MaterialAnim_Z / Spline_Z / GenWorld_Z / synthetic .DPC
//      container load, BuildProceduralTerrain, SampleTerrainHeight, GetRoadSpawnPose, SampleRoadCenterline,
//      driving surfaces and fuel barrels).
//   2. Live read-only retail tests against $FUEL_GAME_DIR or $HOME/Projects/fuel-game (WORLD/CHALGE1.DPC and
//      starter fallback archives), skipping cleanly if retail game assets are absent.
//
// Strictly zero retail bytes, strings, or asset literals are embedded in this file.

#include "fuelgx/race_weather.h"
#include "fuelgx/world_terrain.h"
#include "retail_ground.h"
#include "retail_ground_mesh.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <chrono>
#include <string>
#include <vector>

namespace
{

using namespace fuelgx;

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond, ...)                                                               \
    do                                                                                 \
    {                                                                                  \
        ++g_checks;                                                                    \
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
    memcpy(&u, &f, sizeof(u));
    AppendLe32(buf, u);
}

void PackGwRoadVertex5(int32_t ix, int32_t iz, uint8_t out5[5])
{
    const uint32_t ux = static_cast<uint32_t>(ix) & 0xFFFFFu;
    const uint32_t uz = static_cast<uint32_t>(iz) & 0xFFFFFu;
    out5[0] = static_cast<uint8_t>((ux >> 12) & 0xFFu);
    out5[1] = static_cast<uint8_t>((ux >> 4) & 0xFFu);
    out5[2] = static_cast<uint8_t>(((ux & 0x0Fu) << 4) | ((uz >> 16) & 0x0Fu));
    out5[3] = static_cast<uint8_t>((uz >> 8) & 0xFFu);
    out5[4] = static_cast<uint8_t>(uz & 0xFFu);
}

void TestSyntheticFormats()
{
    // 1. Engine class-name CRCs.
    CHECK(DpcNameId("GenWorld_Z") == kClassCrcGenWorldZ, "GenWorld_Z CRC mismatch");
    CHECK(DpcNameId("Binary_Z") == kClassCrcBinaryZ, "Binary_Z CRC mismatch");
    CHECK(DpcNameId("GwRoad_Z") == kClassCrcGwRoadZ, "GwRoad_Z CRC mismatch");
    CHECK(DpcNameId("Spline_Z") == kClassCrcSplineZ, "Spline_Z CRC mismatch");
    CHECK(DpcNameId("SplineGraph_Z") == kClassCrcSplineGraphZ, "SplineGraph_Z CRC mismatch");
    CHECK(DpcNameId("Node_Z") == kClassCrcNodeZ, "Node_Z CRC mismatch");
    CHECK(DpcNameId("MaterialAnim_Z") == kClassCrcMaterialAnimZ, "MaterialAnim_Z CRC mismatch");

    // 2. GwRoad_Z 5-byte big-endian signed 20-bit vertex round-trip.
    const int32_t kTestCoords[][2] = {
        {0, 0},
        {4096, -8192},
        {-11391, -8835},
        {524287, -524288},
        {-1, 1},
    };
    for (size_t i = 0; i < sizeof(kTestCoords) / sizeof(kTestCoords[0]); ++i)
    {
        uint8_t packed[5] = {};
        PackGwRoadVertex5(kTestCoords[i][0], kTestCoords[i][1], packed);
        int32_t ix = 0, iz = 0;
        float wx = 0.0f, wz = 0.0f;
        DecodeGwRoadPackedVertex(packed, &ix, &iz, &wx, &wz);
        CHECK(ix == kTestCoords[i][0] && iz == kTestCoords[i][1],
              "GwRoad 20-bit decode mismatch: got (%d,%d) expected (%d,%d)",
              ix, iz, kTestCoords[i][0], kTestCoords[i][1]);
        CHECK(fabsf(wx - static_cast<float>(kTestCoords[i][0]) * 0.25f) < 1e-4f &&
                  fabsf(wz - static_cast<float>(kTestCoords[i][1]) * 0.25f) < 1e-4f,
              "GwRoad world meter scale mismatch");
    }

    // 3. Synthetic Binary_Z Format-6 8x8 grid (2x2 blocks: 1 4-bit block + 1 8-bit block).
    std::vector<uint8_t> binPayload;
    // stream = u32 count4(1) + u32 dictWords(1 + 2 + 4 = 7) + 8B dict4 + 16B dict8 + 4 * u32 blockTable (16B) = 48B
    // payloadBytes = 20B header + 48B stream = 68B
    AppendLe32(&binPayload, 68u);         // Binary_Z::Load u32 payloadBytes
    AppendLe32(&binPayload, 8u);          // width = 8
    AppendLe32(&binPayload, 8u);          // height = 8
    AppendLeF32(&binPayload, 2.0f);       // hint
    AppendLe32(&binPayload, 0xFFFFFFFFu); // formatTag
    AppendLeF32(&binPayload, 4095.0f);    // maxQuantValue
    AppendLe32(&binPayload, 1u);          // count4BitBlocks = 1
    AppendLe32(&binPayload, 7u);          // dictWords = 1 (count4 word? Wait: 4 + 7*4 = 32 = 8 + 8 + 16!)
    // dict4[0] (8 bytes = 16 nibbles 0..15):
    for (uint32_t pair = 0; pair < 8u; ++pair)
    {
        const uint8_t hi = static_cast<uint8_t>(pair * 2u);
        const uint8_t lo = static_cast<uint8_t>(pair * 2u + 1u);
        binPayload.push_back(static_cast<uint8_t>((hi << 4) | lo));
    }
    // dict8[0] (16 bytes = 10 + k):
    for (uint32_t k = 0; k < 16u; ++k)
        binPayload.push_back(static_cast<uint8_t>(20u + k));
    // 2x2 blockTable entries: (dictIdx << 12) | baseVal
    AppendLe32(&binPayload, (0u << 12) | 100u); // block (0,0): dict4[0], base 100
    AppendLe32(&binPayload, (1u << 12) | 200u); // block (1,0): dict8[0], base 200
    AppendLe32(&binPayload, (1u << 12) | 300u); // block (0,1): dict8[0], base 300
    AppendLe32(&binPayload, (0u << 12) | 400u); // block (1,1): dict4[0], base 400

    TerrainBinaryGridInfo binfo;
    Format6ElevationGrid f6;
    CHECK(ParseBinaryGridPayload(binPayload.data(), binPayload.size(), &binfo, &f6),
          "synthetic ParseBinaryGridPayload failed");
    CHECK(f6.IsValid() && binfo.width == 8u && binfo.height == 8u, "synthetic Format6 metadata invalid");
    CHECK(f6.SampleRawTexel(0u, 0u) == 100u, "Format6 (0,0) expected 100, got %u", f6.SampleRawTexel(0u, 0u));
    CHECK(f6.SampleRawTexel(3u, 3u) == 115u, "Format6 (3,3) expected 115, got %u", f6.SampleRawTexel(3u, 3u));
    CHECK(f6.SampleRawTexel(4u, 0u) == 220u, "Format6 (4,0) expected 220, got %u", f6.SampleRawTexel(4u, 0u));
    CHECK(f6.SampleRawTexel(5u, 2u) == 229u, "Format6 (5,2) expected 229, got %u", f6.SampleRawTexel(5u, 2u));
    CHECK(f6.SampleRawTexel(2u, 6u) == 330u, "Format6 (2,6) expected 330, got %u", f6.SampleRawTexel(2u, 6u));

    // 4. Synthetic MaterialAnim_Z & Spline_Z parsers.
    std::vector<uint8_t> matAnim;
    AppendLe32(&matAnim, 0u); // texKeyCount = 0
    for (int t = 0; t < 8; ++t)
    {
        AppendLe16(&matAnim, 0u); // track flag
        AppendLe32(&matAnim, 0u); // track key count
    }
    AppendLe32(&matAnim, 0u);         // unflagged track A
    AppendLe32(&matAnim, 0u);         // unflagged track B
    AppendLe32(&matAnim, 0xCAFEBABEu); // target Material_Z linkId
    AppendLeF32(&matAnim, 2.5f);      // maxTime
    matAnim.push_back(1u);            // playFlags

    uint32_t targetMatLink = 0u;
    CHECK(ParseMaterialAnimPayload(matAnim.data(), matAnim.size(), &targetMatLink) &&
              targetMatLink == 0xCAFEBABEu,
          "synthetic ParseMaterialAnimPayload failed");

    std::vector<uint8_t> splineBuf;
    AppendLe32(&splineBuf, 2u);
    AppendLeF32(&splineBuf, -100.0f); AppendLeF32(&splineBuf, 50.0f); AppendLeF32(&splineBuf, 0.0f);
    AppendLeF32(&splineBuf, +100.0f); AppendLeF32(&splineBuf, 55.0f); AppendLeF32(&splineBuf, 0.0f);
    AppendLe32(&splineBuf, 1u);
    const size_t segBase = splineBuf.size();
    splineBuf.resize(segBase + 0xF0u, 0u);
    splineBuf[segBase + 2u] = 1u; // p1 = 1
    splineBuf[segBase + 4u] = 0xFFu;
    splineBuf[segBase + 6u] = 0xFFu;
    for (int k = 0; k < 4; ++k)
        AppendLe32(&splineBuf, 0u);
    AppendLeF32(&splineBuf, 200.0f);

    WorldSpline sp;
    CHECK(ParseSplinePayload(splineBuf.data(), splineBuf.size(), &sp, false) &&
              sp.points.size() == 2u && sp.segments.size() == 1u &&
              fabsf(sp.declaredTotalLength - 200.0f) < 1e-3f,
          "synthetic ParseSplinePayload failed");

    // 5. Synthetic in-memory BigFile .DPC container test (GenWorld_Z + 512x512 Format-6 Binary_Z + GwRoad_Z + MaterialAnim_Z).
    std::vector<uint8_t> dpc(0x800u, 0u);
    auto writeLe32At = [&](size_t off, uint32_t v) {
        dpc[off + 0u] = static_cast<uint8_t>(v & 0xFFu);
        dpc[off + 1u] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        dpc[off + 2u] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        dpc[off + 3u] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto appendRecord = [&](uint32_t classCrc, uint32_t linkId,
                            const std::vector<uint8_t>& hdr, const std::vector<uint8_t>& body) {
        const uint32_t hsz = static_cast<uint32_t>(hdr.size());
        const uint32_t bsz = static_cast<uint32_t>(body.size());
        AppendLe32(&dpc, hsz + bsz);
        AppendLe32(&dpc, hsz);
        AppendLe32(&dpc, bsz);
        AppendLe32(&dpc, 0u); // uncompressed
        AppendLe32(&dpc, classCrc);
        AppendLe32(&dpc, linkId);
        dpc.insert(dpc.end(), hdr.begin(), hdr.end());
        dpc.insert(dpc.end(), body.begin(), body.end());
    };

    std::vector<uint8_t> simpleHdr4;
    AppendLe32(&simpleHdr4, 0x11111111u);
    std::vector<uint8_t> objHdr98(98u, 0u);

    // 512x512 Format-6 elevation grid (128x128 = 16384 blocks, 1 zero-delta 4-bit block, baseVal = 410 -> ~100.1 m).
    std::vector<uint8_t> bigBin;
    const uint32_t kGridBlocks = 128u * 128u;
    const uint32_t kStreamBytes = 4u + 3u * 4u + kGridBlocks * 4u;
    AppendLe32(&bigBin, 20u + kStreamBytes);
    AppendLe32(&bigBin, 512u);
    AppendLe32(&bigBin, 512u);
    AppendLeF32(&bigBin, 2.0f);
    AppendLe32(&bigBin, 0xFFFFFFFFu);
    AppendLeF32(&bigBin, 4095.0f);
    AppendLe32(&bigBin, 1u); // count4 = 1
    AppendLe32(&bigBin, 3u); // dictWords = 3 -> blockTableOffset = 4 + 12 = 16 = 8 + 8B dict4
    for (int b = 0; b < 8; ++b)
        bigBin.push_back(0u);
    for (uint32_t b = 0; b < kGridBlocks; ++b)
        AppendLe32(&bigBin, 410u);

    // GwRoad_Z with 1 straight 600 m road across origin (-300..+300 m -> ix = -1200..+1200).
    std::vector<uint8_t> gwRoad;
    AppendLe32(&gwRoad, 1u);
    AppendLeF32(&gwRoad, -1000.0f); AppendLeF32(&gwRoad, -1000.0f);
    AppendLeF32(&gwRoad, +1000.0f); AppendLeF32(&gwRoad, +1000.0f);
    gwRoad.push_back(4u); // roadType 4
    AppendLe16(&gwRoad, 3u);
    uint8_t p5[5] = {};
    PackGwRoadVertex5(-1200, 0, p5); gwRoad.insert(gwRoad.end(), p5, p5 + 5);
    PackGwRoadVertex5(0, 0, p5);     gwRoad.insert(gwRoad.end(), p5, p5 + 5);
    PackGwRoadVertex5(+1200, 0, p5); gwRoad.insert(gwRoad.end(), p5, p5 + 5);
    AppendLe32(&gwRoad, 0u); // subGridCount = 0
    for (int i = 0; i < 4; ++i)
        AppendLeF32(&gwRoad, 0.0f);
    AppendLe32(&gwRoad, 0xA0000001u);

    // GenWorld_Z linking Binary_Z (0xA0000002), GwRoad_Z (0xA0000003), and MaterialAnim_Z (0xA0000004 -> 0xCAFEBABEu).
    std::vector<uint8_t> gwBody;
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 0xA0000003u);
    AppendLe32(&gwBody, 1u); AppendLe32(&gwBody, 0xA0000002u);
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 1u); AppendLe32(&gwBody, 0xA0000004u);
    AppendLe32(&gwBody, 7u); // noiseSeed
    for (int zeros = 0; zeros < 7; ++zeros)
        AppendLe32(&gwBody, 0u);

    appendRecord(kClassCrcBinaryZ, 0xA0000002u, simpleHdr4, bigBin);
    appendRecord(kClassCrcGwRoadZ, 0xA0000003u, simpleHdr4, gwRoad);
    appendRecord(kClassCrcMaterialAnimZ, 0xA0000004u, simpleHdr4, matAnim);
    appendRecord(kClassCrcGenWorldZ, 0xA0000001u, objHdr98, gwBody);

    const uint32_t blockBytes = static_cast<uint32_t>(dpc.size() - 0x800u);
    writeLe32At(0x104u, 1u);         // blockCount = 1
    writeLe32At(0x120u, 4u);         // objCount = 4
    writeLe32At(0x124u, blockBytes); // blockBytes

    WorldTerrain memWorld;
    CHECK(LoadWorldTerrainFromMemory(dpc.data(), dpc.size(), &memWorld),
          "synthetic LoadWorldTerrainFromMemory failed");
    CHECK(memWorld.hasTerrain && memWorld.hasGenWorld && memWorld.roads.size() == 1u &&
              memWorld.ResolveMaterialLinkId(0xA0000004u) == 0xCAFEBABEu,
          "synthetic LoadWorldTerrainFromMemory state mismatch");
}

void TestProceduralTerrainAndQueries()
{
    WorldTerrain proc;
    const Vec3f center = {250.0f, 20.0f, -180.0f};
    CHECK(BuildProceduralTerrain(center, 1024.0f, 0x13572468u, &proc),
          "BuildProceduralTerrain failed");
    CHECK(proc.hasTerrain && proc.isProcedural && !proc.hasGenWorld,
          "unexpected procedural terrain flags");
    CHECK(proc.roads.size() == 1u && proc.roads[0].closedLoop && proc.roads[0].totalLengthMeters > 2000.0f,
          "procedural closed road loop missing or too short (len=%.1f)",
          proc.roads.empty() ? 0.0f : proc.roads[0].totalLengthMeters);

    // Continuity & unit normal verification across a 400 m walk.
    float prevY = 0.0f;
    CHECK(SampleTerrainHeight(proc, center.x - 200.0f, center.z - 150.0f, &prevY, nullptr, nullptr),
          "initial SampleTerrainHeight failed");
    for (int i = 1; i <= 200; ++i)
    {
        const float qx = center.x - 200.0f + static_cast<float>(i) * 2.0f;
        const float qz = center.z - 150.0f + static_cast<float>(i) * 1.5f;
        float y = 0.0f;
        Vec3f nrm = {0.0f, 0.0f, 0.0f};
        bool onRoad = false;
        CHECK(SampleTerrainHeight(proc, qx, qz, &y, &nrm, &onRoad),
              "SampleTerrainHeight failed at step %d", i);
        const float nLen = sqrtf(nrm.x * nrm.x + nrm.y * nrm.y + nrm.z * nrm.z);
        CHECK(isfinite(y) && fabsf(y - prevY) < 6.0f,
              "height discontinuity at step %d: %.2f -> %.2f", i, prevY, y);
        CHECK(fabsf(nLen - 1.0f) < 1e-3f && nrm.y > 0.2f,
              "invalid normal (%.3f, %.3f, %.3f) len=%.4f", nrm.x, nrm.y, nrm.z, nLen);
        prevY = y;
    }

    // Center point of the closed basin is inside the loop, far from the perimeter road.
    {
        float cy = 0.0f;
        bool centerOnRoad = true;
        CHECK(SampleTerrainHeight(proc, center.x, center.z, &cy, nullptr, &centerOnRoad) && !centerOnRoad,
              "expected basin center to be off-road");
    }

    // Spawn pose, centerline arc-length continuity, loop wrap, and road-to-terrain ~0.08 m alignment.
    Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
    Vec3f spawnFwd = {0.0f, 0.0f, 0.0f};
    float spawnYaw = 0.0f;
    CHECK(GetRoadSpawnPose(proc, 0u, 0.0f, &spawnPos, &spawnYaw, &spawnFwd),
          "GetRoadSpawnPose failed on procedural terrain");
    CHECK(isfinite(spawnYaw) && fabsf( atan2f(spawnFwd.x, spawnFwd.z) - spawnYaw ) < 1e-3f,
          "spawn yaw does not match forward vector");

    Vec3f wrapStart = {0.0f, 0.0f, 0.0f};
    Vec3f wrapEnd = {0.0f, 0.0f, 0.0f};
    CHECK(SampleRoadCenterline(proc, 0u, 0.0f, &wrapStart, nullptr) &&
              SampleRoadCenterline(proc, 0u, proc.roads[0].totalLengthMeters, &wrapEnd, nullptr),
          "closed loop wrap SampleRoadCenterline failed");
    const float wrapErr = sqrtf((wrapEnd.x - wrapStart.x) * (wrapEnd.x - wrapStart.x) +
                                (wrapEnd.y - wrapStart.y) * (wrapEnd.y - wrapStart.y) +
                                (wrapEnd.z - wrapStart.z) * (wrapEnd.z - wrapStart.z));
    CHECK(wrapErr < 0.05f, "closed loop wrap mismatch: err=%.4f m", wrapErr);

    Vec3f prevRoadPos = wrapStart;
    for (int step = 0; step <= 50; ++step)
    {
        const float dist = static_cast<float>(step) * 10.0f;
        Vec3f rpos = {0.0f, 0.0f, 0.0f};
        Vec3f rtan = {0.0f, 0.0f, 0.0f};
        CHECK(SampleRoadCenterline(proc, 0u, dist, &rpos, &rtan),
              "SampleRoadCenterline failed at %.1f m", dist);
        const float tLen = sqrtf(rtan.x * rtan.x + rtan.y * rtan.y + rtan.z * rtan.z);
        CHECK(fabsf(tLen - 1.0f) < 1e-3f, "non-unit road tangent len=%.4f", tLen);

        if (step > 0)
        {
            const float chord = sqrtf((rpos.x - prevRoadPos.x) * (rpos.x - prevRoadPos.x) +
                                      (rpos.y - prevRoadPos.y) * (rpos.y - prevRoadPos.y) +
                                      (rpos.z - prevRoadPos.z) * (rpos.z - prevRoadPos.z));
            CHECK(chord > 8.5f && chord < 10.5f,
                  "arc-length step mismatch at %.1f m: chord=%.3f m", dist, chord);
        }
        prevRoadPos = rpos;

        float groundY = 0.0f;
        bool onRoad = false;
        CHECK(SampleTerrainHeight(proc, rpos.x, rpos.z, &groundY, nullptr, &onRoad),
              "SampleTerrainHeight under road failed at %.1f m", dist);
        CHECK(onRoad, "SampleTerrainHeight outOnRoad=false on road centerline at %.1f m", dist);
        CHECK(fabsf(rpos.y - groundY) < 1e-3f, "procedural road off the ground at %.1f m (%.4f / %.4f)", dist, rpos.y,
              groundY);
    }

}

std::string FindRetailGameDir()
{
    if (const char* env = getenv("FUEL_GAME_DIR"))
    {
        if (env[0] != '\0' && DirExists(env))
            return std::string(env);
    }
    if (const char* home = getenv("HOME"))
    {
        const std::string p1 = std::string(home) + "/Projects/fuel-game";
        if (DirExists(p1))
            return p1;
        const std::string p2 = std::string(home) + "/projects/fuel-game";
        if (DirExists(p2))
            return p2;
    }
    return std::string();
}

void TestRetailChalge1World(const std::string& gameDir)
{
    const std::string chalge1Path = gameDir + "/WORLD/CHALGE1.DPC";
    if (!FileExists(chalge1Path))
    {
        printf("SKIPPED retail WORLD/CHALGE1.DPC test (file absent at %s)\n", chalge1Path.c_str());
        return;
    }

    WorldTerrain world;
    CHECK(LoadWorldTerrainFromFile(chalge1Path.c_str(), &world),
          "LoadWorldTerrainFromFile failed on WORLD/CHALGE1.DPC");

    // 1. Container & reverse-engineered object counts in WORLD/CHALGE1.DPC.
    CHECK(world.hasTerrain && world.hasGenWorld && !world.isProcedural,
          "CHALGE1: expected hasTerrain && hasGenWorld");
    CHECK(world.blockCount == 5u, "CHALGE1: expected 5 BigFile blocks, got %u", world.blockCount);
    CHECK(world.framingErrors == 0u && world.decompressionErrors == 0u && world.payloadParseErrors == 0u,
          "CHALGE1: unexpected errors frame=%u decomp=%u parse=%u",
          world.framingErrors, world.decompressionErrors, world.payloadParseErrors);
    CHECK(world.binaryGridCount == 30u, "CHALGE1: expected 30 Binary_Z grids, got %u", world.binaryGridCount);
    CHECK(world.continentalGrid.IsValid() &&
              world.continentalGrid.info.width == 4668u &&
              world.continentalGrid.info.height == 4668u,
          "CHALGE1: expected 4668x4668 Format-6 continental grid, got %ux%u",
          world.continentalGrid.info.width, world.continentalGrid.info.height);
    CHECK(world.rawRoadSegmentCount == 335835u,
          "CHALGE1: expected 335835 GwRoad_Z segments, got %u", world.rawRoadSegmentCount);
    CHECK(world.materialCount == 270u && world.materialAnimCount == 40u && world.bitmapCount == 71u,
          "CHALGE1: unexpected material/anim/bitmap counts (%u / %u / %u)",
          world.materialCount, world.materialAnimCount, world.bitmapCount);
    CHECK(world.genWorld.loaded && world.genWorld.materialLinkIds.size() == 119u,
          "CHALGE1: expected 119 GenWorld_Z material links, got %zu", world.genWorld.materialLinkIds.size());

    // Verify MaterialAnim_Z -> Material_Z link map resolves valid Material_Z records.
    uint32_t resolvedAnimCount = 0u;
    for (size_t i = 0; i < world.materialAnimLinks.size(); ++i)
    {
        const uint32_t target = world.ResolveMaterialLinkId(world.materialAnimLinks[i].animLinkId);
        if (target != 0u && target != world.materialAnimLinks[i].animLinkId)
            ++resolvedAnimCount;
    }
    CHECK(resolvedAnimCount == 40u, "CHALGE1: expected 40 resolved MaterialAnim_Z links, got %u", resolvedAnimCount);

    // 2. Finite world bounds & coordinate/elevation cross-check against retail Node_Z & GenWorld_Z anchors!
    CHECK(isfinite(world.worldMin.y) && isfinite(world.worldMax.y) &&
              world.worldMin.y >= -50.0f && world.worldMax.y > 2000.0f && world.worldMax.y < 10000.0f,
          "CHALGE1: implausible elevation bounds [%.1f, %.1f] m", world.worldMin.y, world.worldMax.y);

    CHECK(!world.nodeAnchors.empty(), "CHALGE1: expected non-zero Node_Z world anchors");
    for (size_t i = 0; i < world.nodeAnchors.size(); ++i)
    {
        const Vec3f& np = world.nodeAnchors[i].worldPos;
        float terrainY = 0.0f;
        Vec3f nrm = {0.0f, 0.0f, 0.0f};
        CHECK(SampleTerrainHeight(world, np.x, np.z, &terrainY, &nrm, nullptr),
              "CHALGE1: SampleTerrainHeight failed at Node_Z[%zu]", i);
        const float elevDiff = fabsf(terrainY - np.y);
        CHECK(elevDiff < 12.0f,
              "CHALGE1: Node_Z[%zu] at (%.1f, %.1f, %.1f) differs from terrain height %.1f by %.2f m",
              i, np.x, np.y, np.z, terrainY, elevDiff);
    }

    // 3. Active drivable road network, spawn pose, SampleRoadCenterline over 0..500 m, and ~0.08 m road agreement!
    CHECK(!world.roads.empty() && world.roads[0].totalLengthMeters >= 800.0f,
          "CHALGE1: expected primary chained road >= 800 m, got %.1f m (roads=%zu)",
          world.roads.empty() ? 0.0f : world.roads[0].totalLengthMeters, world.roads.size());

    Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
    Vec3f spawnFwd = {0.0f, 0.0f, 0.0f};
    float spawnYaw = 0.0f;
    CHECK(GetRoadSpawnPose(world, 0u, 0.0f, &spawnPos, &spawnYaw, &spawnFwd),
          "CHALGE1: GetRoadSpawnPose failed");
    CHECK(isfinite(spawnPos.x) && isfinite(spawnPos.y) && isfinite(spawnPos.z) && isfinite(spawnYaw),
          "CHALGE1: non-finite spawn pose");

    Vec3f prevPos = spawnPos;
    float maxClearanceErr = 0.0f;
    for (int step = 0; step <= 50; ++step)
    {
        const float dist = static_cast<float>(step) * 10.0f; // 0 .. 500 m
        Vec3f rpos = {0.0f, 0.0f, 0.0f};
        Vec3f rtan = {0.0f, 0.0f, 0.0f};
        CHECK(SampleRoadCenterline(world, 0u, dist, &rpos, &rtan),
              "CHALGE1: SampleRoadCenterline failed at %.1f m", dist);
        const float tLen = sqrtf(rtan.x * rtan.x + rtan.y * rtan.y + rtan.z * rtan.z);
        CHECK(fabsf(tLen - 1.0f) < 1e-3f, "CHALGE1: non-unit road tangent at %.1f m", dist);

        if (step > 0)
        {
            const float chord = sqrtf((rpos.x - prevPos.x) * (rpos.x - prevPos.x) +
                                      (rpos.y - prevPos.y) * (rpos.y - prevPos.y) +
                                      (rpos.z - prevPos.z) * (rpos.z - prevPos.z));
            CHECK(chord > 8.0f && chord < 10.5f,
                  "CHALGE1: road centerline step discontinuity at %.1f m (chord=%.2f m)", dist, chord);
        }
        prevPos = rpos;

        float groundY = 0.0f;
        Vec3f nrm = {0.0f, 0.0f, 0.0f};
        bool onRoad = false;
        CHECK(SampleTerrainHeight(world, rpos.x, rpos.z, &groundY, &nrm, &onRoad),
              "CHALGE1: SampleTerrainHeight failed along road at %.1f m", dist);
        CHECK(onRoad, "CHALGE1: outOnRoad=false on primary road centerline at %.1f m", dist);
        CHECK(nrm.y > 0.5f, "CHALGE1: steep/non-drivable road normal.y=%.3f at %.1f m", nrm.y, dist);

        // The road pose has the marker height: exact now that the ground here is loaded.
        SampleRoadCenterline(world, 0u, dist, &rpos, nullptr);
        const float err = fabsf(rpos.y - groundY);
        if (err > maxClearanceErr)
            maxClearanceErr = err;
        CHECK(err < 1e-3f, "CHALGE1: road pose off the ground at %.1f m (road=%.3f ground=%.3f)", dist, rpos.y, groundY);
    }

    // 4. The control grids of the ground generator.
    CHECK(world.ground != nullptr, "CHALGE1: no ground");
    CHECK(world.GetBiomeGridBySlot(2u) != nullptr && world.GetBiomeGridBySlot(2u)->info.width == 512u &&
              world.GetBiomeGridBySlot(18u) != nullptr && world.GetBiomeGridBySlot(18u)->info.width == 256u &&
              world.GetBiomeGridBySlot(25u) != nullptr && world.GetBiomeGridBySlot(25u)->info.width == 256u,
          "CHALGE1: unexpected secondary Format-6 grid dimensions");

    printf("PASS retail WORLD/CHALGE1.DPC: blocks=%u objs=%u binGrids=%u rawRoads=%u activeRoads=%zu primaryLen=%.1fm\n",
           world.blockCount, world.totalObjects, world.binaryGridCount, world.rawRoadSegmentCount, world.roads.size(),
           world.roads[0].totalLengthMeters);

    // 5. Verify starter archive without GenWorld_Z (e.g. WORLD/MENU.DPC) triggers clean procedural fallback.
    const std::string menuPath = gameDir + "/WORLD/MENU.DPC";
    if (FileExists(menuPath))
    {
        WorldTerrain menuProbe;
        const bool directLoaded = LoadWorldTerrainFromFile(menuPath.c_str(), &menuProbe);
        CHECK(!directLoaded && !menuProbe.hasGenWorld && !menuProbe.hasTerrain && menuProbe.framingErrors == 0u,
              "MENU.DPC: expected clean non-GenWorld detection");

        WorldTerrainBuildOptions fallbackOpts;
        fallbackOpts.fallbackToProcedural = true;
        fallbackOpts.playZoneHalfExtentMeters = 768.0f;
        CHECK(LoadWorldTerrainFromFile(menuPath.c_str(), &menuProbe, &fallbackOpts) &&
                  menuProbe.hasTerrain && menuProbe.isProcedural,
              "MENU.DPC: fallbackToProcedural option failed");
    }

    // 6. Optional full-continent WORLD/USA1.DPC streaming & Spline_Z / SplineGraph_Z check (if present).
    const std::string usa1Path = gameDir + "/WORLD/USA1.DPC";
    if (FileExists(usa1Path))
    {
        WorldTerrain usa1;
        CHECK(LoadWorldTerrainFromFile(usa1Path.c_str(), &usa1),
              "LoadWorldTerrainFromFile failed on WORLD/USA1.DPC");
        CHECK(usa1.hasTerrain && usa1.hasGenWorld &&
                  usa1.framingErrors == 0u && usa1.decompressionErrors == 0u && usa1.payloadParseErrors == 0u,
              "USA1.DPC: unexpected parse errors (%u/%u/%u)",
              usa1.framingErrors, usa1.decompressionErrors, usa1.payloadParseErrors);
        CHECK(usa1.continentalGrid.IsValid() &&
                  usa1.continentalGrid.info.width == 4668u &&
                  usa1.continentalGrid.info.height == 4668u &&
                  usa1.rawRoadSegmentCount > 300000u &&
                  usa1.splineCount > 0u,
              "USA1.DPC: unexpected world grid/road/spline counts");
        printf("PASS retail WORLD/USA1.DPC: blocks=%u streamed=%u binGrids=%u rawRoads=%u splines=%u activeRoads=%zu\n",
               usa1.blockCount, usa1.streamedObjects, usa1.binaryGridCount,
               usa1.rawRoadSegmentCount, usa1.splineCount, usa1.roads.size());
    }
}

void TestSyntheticContinentalRecenterAndPoseQueries()
{
    // 1. Procedural terrain: FindNearestDrivableRoadPose, SnapPoseToTerrainOrRoad, and non-continental recenter guard.
    WorldTerrain proc;
    const Vec3f procCenter = {-400.0f, 15.0f, 320.0f};
    CHECK(BuildProceduralTerrain(procCenter, 1024.0f, 0xCAFE1234u, &proc),
          "Stage E5a procedural terrain build failed");
    CHECK(!HasRetainedRoadNetwork(proc), "procedural terrain has no road network");
    CHECK(!RecenterWorldTerrain(&proc, {1000.0f, 0.0f, 1000.0f}),
          "RecenterWorldTerrain must fail cleanly when continentalGrid is absent");

    Vec3f sampleRoadPos = {0.0f, 0.0f, 0.0f};
    Vec3f sampleRoadTan = {0.0f, 0.0f, 1.0f};
    CHECK(SampleRoadCenterline(proc, 0u, 250.0f, &sampleRoadPos, &sampleRoadTan),
          "SampleRoadCenterline failed on procedural loop");

    const Vec3f rightXZ = {sampleRoadTan.z, 0.0f, -sampleRoadTan.x};
    const Vec3f queryNearRoad = {
        sampleRoadPos.x + rightXZ.x * 24.0f,
        0.0f,
        sampleRoadPos.z + rightXZ.z * 24.0f,
    };

    Vec3f nearPos = {0.0f, 0.0f, 0.0f};
    float nearYaw = 0.0f;
    uint32_t nearRoadIdx = 999u;
    float nearArcDist = -1.0f;
    CHECK(FindNearestDrivableRoadPose(proc, queryNearRoad, 60.0f, &nearPos, &nearYaw, &nearRoadIdx, &nearArcDist),
          "FindNearestDrivableRoadPose failed within 60 m of procedural loop");
    CHECK(nearRoadIdx == 0u && nearArcDist >= 0.0f && nearArcDist <= proc.roads[0].totalLengthMeters,
          "FindNearestDrivableRoadPose returned unexpected roadIndex=%u dist=%.1f", nearRoadIdx, nearArcDist);

    float nearGroundY = 0.0f;
    bool nearOnRoad = false;
    CHECK(SampleTerrainHeight(proc, nearPos.x, nearPos.z, &nearGroundY, nullptr, &nearOnRoad) && nearOnRoad,
          "FindNearestDrivableRoadPose result not on drivable road");
    CHECK(fabsf((nearPos.y - nearGroundY)) < 1e-3f,
          "FindNearestDrivableRoadPose height mismatch: pos.y=%.4f ground=%.4f", nearPos.y, nearGroundY);

    // Basin center is far from the perimeter loop (~550 m radius) -> tight 20 m search must return false cleanly.
    Vec3f dummyPos = {1.0f, 2.0f, 3.0f};
    float dummyYaw = 0.5f;
    CHECK(!FindNearestDrivableRoadPose(proc, procCenter, 20.0f, &dummyPos, &dummyYaw),
          "FindNearestDrivableRoadPose expected false when no road is within 20 m");
    CHECK(dummyPos.x == 1.0f && dummyYaw == 0.5f,
          "FindNearestDrivableRoadPose modified outputs on false return");

    Vec3f fallbackPos = {0.0f, 0.0f, 0.0f};
    float fallbackYaw = 1.0f;
    bool snappedToRoad = true;
    CHECK(SnapPoseToTerrainOrRoad(proc, procCenter, 20.0f, &fallbackPos, &fallbackYaw, &snappedToRoad) &&
              !snappedToRoad && isfinite(fallbackPos.y) && fallbackYaw == 0.0f,
          "SnapPoseToTerrainOrRoad terrain fallback failed");

    // 2. Synthetic Format-6 continental DPC: non-drivable contour filtering and recentring.
    std::vector<uint8_t> dpc(0x800u, 0u);
    auto writeLe32At = [&](size_t off, uint32_t v) {
        dpc[off + 0u] = static_cast<uint8_t>(v & 0xFFu);
        dpc[off + 1u] = static_cast<uint8_t>((v >> 8) & 0xFFu);
        dpc[off + 2u] = static_cast<uint8_t>((v >> 16) & 0xFFu);
        dpc[off + 3u] = static_cast<uint8_t>((v >> 24) & 0xFFu);
    };
    auto appendRecord = [&](uint32_t classCrc, uint32_t linkId,
                            const std::vector<uint8_t>& hdr, const std::vector<uint8_t>& body) {
        const uint32_t hsz = static_cast<uint32_t>(hdr.size());
        const uint32_t bsz = static_cast<uint32_t>(body.size());
        AppendLe32(&dpc, hsz + bsz);
        AppendLe32(&dpc, hsz);
        AppendLe32(&dpc, bsz);
        AppendLe32(&dpc, 0u);
        AppendLe32(&dpc, classCrc);
        AppendLe32(&dpc, linkId);
        dpc.insert(dpc.end(), hdr.begin(), hdr.end());
        dpc.insert(dpc.end(), body.begin(), body.end());
    };

    std::vector<uint8_t> simpleHdr4;
    AppendLe32(&simpleHdr4, 0x22222222u);
    std::vector<uint8_t> objHdr98(98u, 0u);

    // 512x512 Format-6 continental elevation grid with gently varying elevation hills across 128x128 blocks.
    std::vector<uint8_t> contBin;
    const uint32_t kBlockCols = 128u;
    const uint32_t kBlockRows = 128u;
    const uint32_t kGridBlocks = kBlockCols * kBlockRows;
    const uint32_t kStreamBytes = 4u + 3u * 4u + kGridBlocks * 4u;
    AppendLe32(&contBin, 20u + kStreamBytes);
    AppendLe32(&contBin, 512u);
    AppendLe32(&contBin, 512u);
    AppendLeF32(&contBin, 2.0f);
    AppendLe32(&contBin, 0xFFFFFFFFu);
    AppendLeF32(&contBin, 4095.0f);
    AppendLe32(&contBin, 1u);
    AppendLe32(&contBin, 3u);
    for (int b = 0; b < 8; ++b)
        contBin.push_back(0u);
    for (uint32_t bz = 0; bz < kBlockRows; ++bz)
    {
        for (uint32_t bx = 0; bx < kBlockCols; ++bx)
        {
            const uint32_t baseVal = 300u + ((bx * 5u + bz * 3u) % 240u);
            AppendLe32(&contBin, baseVal & 0xFFFu);
        }
    }

    // GwRoad_Z with 10 records:
    //   [0] & [1]: two connected drivable segments near origin (-1000..0 m and 0..+1000 m along X)
    //   [2..8]: a 7 km highway through (12000, -9000) that leaves the 4096 m box around it on both sides
    //   [9]: non-drivable type-16 ridge contour near (12000, -9000) that must not become a drivable road
    std::vector<uint8_t> gwRoad;
    AppendLe32(&gwRoad, 10u);
    AppendLeF32(&gwRoad, -70000.0f); AppendLeF32(&gwRoad, -70000.0f);
    AppendLeF32(&gwRoad, +70000.0f); AppendLeF32(&gwRoad, +70000.0f);

    auto appendRoadRec = [&](uint8_t tf, const int32_t (*pts)[2], uint16_t count) {
        gwRoad.push_back(tf);
        AppendLe16(&gwRoad, count);
        uint8_t p5[5] = {};
        for (uint16_t k = 0; k < count; ++k)
        {
            PackGwRoadVertex5(pts[k][0], pts[k][1], p5);
            gwRoad.insert(gwRoad.end(), p5, p5 + 5);
        }
    };

    const int32_t segOriginA[][2] = {{-4000, 0}, {-2000, 0}, {0, 0}};
    const int32_t segOriginB[][2] = {{0, 0}, {+2000, 0}, {+4000, 0}};
    const int32_t segNonDrivableContour[][2] = {{47000, -35800}, {49000, -35800}};

    appendRoadRec(2u, segOriginA, 3u);
    appendRoadRec(2u, segOriginB, 3u);
    // 7 km highway at z = -9000 m from x = 8500 m to 15500 m, in lines of 1 km (retail lines span at most 1023 m).
    for (int32_t k = 0; k < 7; ++k)
    {
        const int32_t line[][2] = {{34000 + 4000 * k, -36000}, {36000 + 4000 * k, -36000}, {38000 + 4000 * k, -36000}};
        appendRoadRec(static_cast<uint8_t>(3u | 0x80u), line, 3u);
    }
    appendRoadRec(16u, segNonDrivableContour, 2u); // Non-drivable type 16

    AppendLe32(&gwRoad, 0u); // subGridCount = 0
    for (int i = 0; i < 4; ++i)
        AppendLeF32(&gwRoad, 0.0f);
    AppendLe32(&gwRoad, 0xB0000001u);

    std::vector<uint8_t> gwBody;
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 0xB0000003u);
    AppendLe32(&gwBody, 1u); AppendLe32(&gwBody, 0xB0000002u);
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 0u);
    AppendLe32(&gwBody, 11u);
    for (int zeros = 0; zeros < 7; ++zeros)
        AppendLe32(&gwBody, 0u);

    appendRecord(kClassCrcBinaryZ, 0xB0000002u, simpleHdr4, contBin);
    appendRecord(kClassCrcGwRoadZ, 0xB0000003u, simpleHdr4, gwRoad);
    appendRecord(kClassCrcGenWorldZ, 0xB0000001u, objHdr98, gwBody);

    writeLe32At(0x104u, 1u);
    writeLe32At(0x120u, 3u);
    writeLe32At(0x124u, static_cast<uint32_t>(dpc.size() - 0x800u));

    WorldTerrain synWorld;
    CHECK(LoadWorldTerrainFromMemory(dpc.data(), dpc.size(), &synWorld),
          "LoadWorldTerrainFromMemory failed");
    CHECK(HasRetainedRoadNetwork(synWorld), "HasRetainedRoadNetwork expected true");
    CHECK(synWorld.rawRoadSegmentCount == 10u, "expected 10 raw road segments, got %u", synWorld.rawRoadSegmentCount);
    CHECK(synWorld.roads.size() == 1u && fabsf(synWorld.roads[0].totalLengthMeters - 2000.0f) < 15.0f,
          "origin chained road expected ~2000 m, got %zu roads len=%.1f",
          synWorld.roads.size(), synWorld.roads.empty() ? 0.0f : synWorld.roads[0].totalLengthMeters);

    // Recenter onto (12015, 0, -8990) where the 7 km highway crosses both left & right borders of the 4096 m play zone!
    CHECK(RecenterWorldTerrain(&synWorld, {12015.0f, 0.0f, -8990.0f}),
          "RecenterWorldTerrain to (12015, -8990) failed");
    CHECK(synWorld.focusCenter.x == 12015.0f && synWorld.focusCenter.z == -8990.0f && isfinite(synWorld.focusCenter.y),
          "RecenterWorldTerrain focus mismatch: got (%.1f, %.1f, %.1f)",
          synWorld.focusCenter.x, synWorld.focusCenter.y, synWorld.focusCenter.z);
    CHECK(synWorld.roads.size() == 1u && fabsf(synWorld.roads[0].totalLengthMeters - 5000.0f) < 10.0f,
          "expected the five highway lines that touch the box in one road, got roads=%zu len=%.1f",
          synWorld.roads.size(), synWorld.roads.empty() ? 0.0f : synWorld.roads[0].totalLengthMeters);

    Vec3f hwyPose = {0.0f, 0.0f, 0.0f};
    float hwyYaw = 0.0f;
    uint32_t hwyIdx = 99u;
    float hwyDist = -1.0f;
    CHECK(FindNearestDrivableRoadPose(synWorld, {12015.0f, 0.0f, -8990.0f}, 200.0f,
                                      &hwyPose, &hwyYaw, &hwyIdx, &hwyDist),
          "FindNearestDrivableRoadPose failed after synthetic recenter");
    CHECK(hwyIdx == 0u && hwyDist > 500.0f && isfinite(hwyYaw),
          "unexpected synthetic highway pose idx=%u dist=%.1f yaw=%.3f", hwyIdx, hwyDist, hwyYaw);

    // In two steps: the same layout.
    {
        const std::shared_ptr<WorldTerrain> copy = CopyForRecenter(synWorld);
        CHECK(copy && RecenterWorldTerrain(copy.get(), {0.0f, 0.0f, 0.0f}), "recentring a copy failed");
        const std::vector<RoadPolyline> before = synWorld.roads;
        AdoptRecentered(&synWorld, copy.get());
        CHECK(synWorld.roads.size() == 1u && fabsf(synWorld.roads[0].totalLengthMeters - 2000.0f) < 15.0f &&
                  synWorld.focusCenter.x == 0.0f,
              "adopted layout differs");
        CHECK(RecenterWorldTerrain(&synWorld, {12015.0f, 0.0f, -8990.0f}) && synWorld.roads.size() == before.size() &&
                  synWorld.roads[0].points.size() == before[0].points.size(),
              "recentring after adopting differs");
    }

    // And back.
    CHECK(RecenterWorldTerrain(&synWorld, {0.0f, 0.0f, 0.0f}) && synWorld.roads.size() == 1u,
          "RecenterWorldTerrain back to origin failed");
}

void TestRetailUsa1ContinentalStreamer(const std::string& gameDir)
{
    const std::string usa1Path = gameDir + "/WORLD/USA1.DPC";
    if (!FileExists(usa1Path))
    {
        printf("SKIPPED Stage E5a WORLD/USA1.DPC continental streamer test (file absent at %s)\n", usa1Path.c_str());
        return;
    }

    WorldTerrainBuildOptions opts;

    WorldTerrain usa1;
    const auto tLoad0 = std::chrono::steady_clock::now();
    CHECK(LoadWorldTerrainFromFile(usa1Path.c_str(), &usa1, &opts),
          "LoadWorldTerrainFromFile(USA1.DPC) failed");
    const auto tLoad1 = std::chrono::steady_clock::now();
    const double loadMs = std::chrono::duration<double, std::milli>(tLoad1 - tLoad0).count();

    CHECK(HasRetainedRoadNetwork(usa1), "USA1.DPC: expected HasRetainedRoadNetwork(usa1) == true");

    struct HubProbeSite
    {
        const char* name;
        Vec3f pos;
        bool inhabitedHub;
    };
    const HubProbeSite kSites[4] = {
        {"SaltLakeHub",      { 50824.1f, 0.0f, -55384.3f}, true},
        {"BoysenCanyonHub",  { 46038.2f, 0.0f,  -6096.6f}, true},
        {"YellowstoneCR1",   {-52719.6f, 0.0f, -29294.8f}, true},
        {"CentralContinent", {     0.0f, 0.0f,      0.0f}, false},
    };

    double totalRecenterMs = 0.0;
    for (size_t si = 0; si < 4u; ++si)
    {
        const HubProbeSite& site = kSites[si];
        const auto t0 = std::chrono::steady_clock::now();
        const bool recentered = RecenterWorldTerrain(&usa1, site.pos, &opts);
        const auto t1 = std::chrono::steady_clock::now();
        const double elapsedMs = std::chrono::duration<double, std::milli>(t1 - t0).count();
        totalRecenterMs += elapsedMs;

        CHECK(recentered, "USA1.DPC [%s]: RecenterWorldTerrain failed", site.name);
        CHECK(elapsedMs < 1000.0, "USA1.DPC [%s]: RecenterWorldTerrain too slow (%.2f ms)", site.name, elapsedMs);
        CHECK(fabsf(usa1.focusCenter.x - site.pos.x) <= 32.1f &&
                  fabsf(usa1.focusCenter.z - site.pos.z) <= 32.1f &&
                  isfinite(usa1.focusCenter.y),
              "USA1.DPC [%s]: focusCenter (%.1f, %.1f, %.1f) did not snap near (%.1f, %.1f)",
              site.name, usa1.focusCenter.x, usa1.focusCenter.y, usa1.focusCenter.z, site.pos.x, site.pos.z);

        // Sample 5x5 grid across the play zone and verify finite heights, unit normals, and continentalGrid agreement.
        for (int gz = -2; gz <= 2; ++gz)
        {
            for (int gx = -2; gx <= 2; ++gx)
            {
                const float qx = usa1.focusCenter.x + static_cast<float>(gx) * 800.0f;
                const float qz = usa1.focusCenter.z + static_cast<float>(gz) * 800.0f;
                float qy = 0.0f;
                Vec3f qn = {0.0f, 0.0f, 0.0f};
                bool onRoad = false;
                CHECK(SampleTerrainHeight(usa1, qx, qz, &qy, &qn, &onRoad),
                      "USA1.DPC [%s]: interior SampleTerrainHeight failed at (%d,%d)", site.name, gx, gz);
                const float nLen = sqrtf(qn.x * qn.x + qn.y * qn.y + qn.z * qn.z);
                const float contY = usa1.continentalGrid.SampleWorldMeters(qx, qz);
                CHECK(isfinite(qy) && qy > -100.0f && qy < 10000.0f,
                      "USA1.DPC [%s]: implausible height %.2f at (%.1f, %.1f)", site.name, qy, qx, qz);
                CHECK(fabsf(nLen - 1.0f) < 1e-3f && qn.y > 0.05f,
                      "USA1.DPC [%s]: invalid normal (%.3f, %.3f, %.3f)", site.name, qn.x, qn.y, qn.z);
                // Even on deeply carved canyon roadbeds/shoulders, height stays within reasonable vertical offset of raw grid.
                CHECK(fabsf(qy - contY) < 60.0f,
                      "USA1.DPC [%s]: local height %.2f diverges excessively from continentalGrid %.2f (onRoad=%d)",
                      site.name, qy, contY, static_cast<int>(onRoad));
            }
        }

        Vec3f spawnPos = {0.0f, 0.0f, 0.0f};
        float spawnYaw = 0.0f;
        uint32_t roadIdx = 0u;
        float distAlong = 0.0f;
        const bool foundRoad = FindNearestDrivableRoadPose(usa1, site.pos, 1800.0f,
                                                           &spawnPos, &spawnYaw, &roadIdx, &distAlong);
        if (site.inhabitedHub)
        {
            CHECK(!usa1.roads.empty() && foundRoad,
                  "USA1.DPC [%s]: expected drivable roads within 1800 m of inhabited hub (activeRoads=%zu)",
                  site.name, usa1.roads.size());
        }
        if (foundRoad)
        {
            float roadGroundY = 0.0f;
            bool roadHit = false;
            CHECK(SampleTerrainHeight(usa1, spawnPos.x, spawnPos.z, &roadGroundY, nullptr, &roadHit) &&
                      (roadHit || !site.inhabitedHub), // away from the hubs the nearest line is a narrow track
                  "USA1.DPC [%s]: nearest road pose (%.1f, %.1f) not flagged outOnRoad",
                  site.name, spawnPos.x, spawnPos.z);
            CHECK(isfinite(spawnYaw) &&
                      fabsf((spawnPos.y - roadGroundY)) < 1e-3f,
                  "USA1.DPC [%s]: nearest road pose elevation/yaw mismatch", site.name);
        }

        Vec3f snappedPos = {0.0f, 0.0f, 0.0f};
        float snappedYaw = 0.0f;
        bool usedRoad = false;
        CHECK(SnapPoseToTerrainOrRoad(usa1, site.pos, 1800.0f, &snappedPos, &snappedYaw, &usedRoad) &&
                  isfinite(snappedPos.x) && isfinite(snappedPos.y) && isfinite(snappedPos.z) && isfinite(snappedYaw),
              "USA1.DPC [%s]: SnapPoseToTerrainOrRoad failed", site.name);

        printf("  [Stage E5a %s] center=(%.1f, %.1f, %.1f) activeRoads=%zu "
               "nearRoad=%s recenter=%.2f ms\n",
               site.name, usa1.focusCenter.x, usa1.focusCenter.y, usa1.focusCenter.z,
               usa1.roads.size(),
               foundRoad ? "yes" : "no", elapsedMs);
    }

    printf("PASS Stage E5a USA1.DPC streamer: rawSegs=%u load=%.1f ms avgRecenter=%.2f ms\n",
           usa1.rawRoadSegmentCount, loadMs, totalRecenterMs * 0.25);
}

void TestDrivingSurfaces()
{
    // 1. Verify 18 SP_* surface enum names & SampleTerrainSurfaceBlend17 normalization across road, off-road,
    //    alpine high-altitude snow, and coastal/basin water.
    CHECK(kTerrainSurfaceSpCount == 18u, "kTerrainSurfaceSpCount must be 18");
    CHECK(strcmp(GetTerrainSurfaceSpName(kTerrainSpTarmac), "SP_TARMAC") == 0 &&
              strcmp(GetTerrainSurfaceSpName(kTerrainSpFlatDirtRoad), "SP_FLATDIRTROAD") == 0 &&
              strcmp(GetTerrainSurfaceSpName(kTerrainSpSoftSnow), "SP_SOFTSNOW") == 0,
          "GetTerrainSurfaceSpName table mismatch");

    WorldTerrain prairie;
    CHECK(BuildProceduralTerrain({0.0f, 18.0f, 0.0f}, 1024.0f, 0x517B0001u, &prairie),
          "Stage R1b procedural prairie terrain build failed");

    auto verifyWeightsNormalized = [](const float w[kTerrainSurfaceSpCount], const char* label) {
        float sum = 0.0f;
        bool inRange = true;
        for (uint32_t i = 0u; i < kTerrainSurfaceSpCount; ++i)
        {
            if (!isfinite(w[i]) || w[i] < -1e-6f || w[i] > 1.0001f)
                inRange = false;
            sum += w[i];
        }
        CHECK(inRange && fabsf(sum - 1.0f) < 1e-3f,
              "%s: SP_* weights not normalized (inRange=%d sum=%.5f)", label, static_cast<int>(inRange), sum);
    };

    // Road centerline sample -> SP_TARMAC (or SP_FLATDIRTROAD/SP_ROUGHDIRTROAD) dominates, onRoad == true.
    Vec3f roadPt = {0.0f, 0.0f, 0.0f};
    CHECK(SampleRoadCenterline(prairie, 0u, 40.0f, &roadPt, nullptr), "SampleRoadCenterline failed on prairie");
    {
        float w[kTerrainSurfaceSpCount] = {};
        float waterDepth = -1.0f;
        float terrainY = 0.0f;
        bool onRoad = false;
        SampleTerrainSurfaceBlend17(prairie, roadPt.x, roadPt.z, w, &waterDepth, &terrainY, &onRoad);
        verifyWeightsNormalized(w, "PrairieRoadCenter");
        const float roadSum = w[0] + w[1] + w[2];
        CHECK(onRoad && roadSum > 0.70f && waterDepth == 0.0f && isfinite(terrainY),
              "expected road SP_0..2 dominance on road centerline (onRoad=%d roadSum=%.3f water=%.3f)",
              static_cast<int>(onRoad), roadSum, waterDepth);
    }

    // Off-road prairie sample -> zero road weight, earth/grass/rock/stones sum to 1.0f.
    {
        float w[kTerrainSurfaceSpCount] = {};
        float waterDepth = -1.0f;
        float terrainY = 0.0f;
        bool onRoad = true;
        SampleTerrainSurfaceBlend17(prairie, 0.0f, 0.0f, w, &waterDepth, &terrainY, &onRoad);
        verifyWeightsNormalized(w, "PrairieOffRoadCenter");
        const float offRoadSum = w[3] + w[4] + w[5] + w[6] + w[7] + w[8] + w[9] + w[10] + w[11] + w[12];
        CHECK(!onRoad && (w[0] + w[1] + w[2]) < 0.05f && offRoadSum > 0.90f && waterDepth == 0.0f,
              "expected off-road SP_3..12 dominance at prairie center (onRoad=%d offRoadSum=%.3f)",
              static_cast<int>(onRoad), offRoadSum);
    }

    printf("PASS SP_* surface sampler\n");
}

// The file loader takes only what it needs from the archive; the loader from memory walks every record. Both give the
// same world.
void TestFileAgainstMemory(const std::string& path)
{
    std::vector<uint8_t> whole;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        fseek(f, 0, SEEK_END);
        whole.resize(static_cast<size_t>(ftell(f)));
        fseek(f, 0, SEEK_SET);
        if (fread(whole.data(), 1u, whole.size(), f) != whole.size())
            whole.clear();
        fclose(f);
    }
    WorldTerrain a, b;
    WorldTerrainBuildOptions opts;
    CHECK(LoadWorldTerrainFromFile(path.c_str(), &a, &opts) &&
              LoadWorldTerrainFromMemory(whole.data(), whole.size(), &b, &opts),
          "both loaders");
    CHECK(a.totalObjects == b.totalObjects && a.binaryGridCount == b.binaryGridCount && a.nodeCount == b.nodeCount &&
              a.materialCount == b.materialCount && a.materialAnimCount == b.materialAnimCount &&
              a.bitmapCount >= 1u && a.splineCount == b.splineCount && a.rawRoadSegmentCount == b.rawRoadSegmentCount &&
              a.gwRoadLinkId == b.gwRoadLinkId && a.gwRoadGenWorldLinkId == b.gwRoadGenWorldLinkId &&
              memcmp(&a.gwRoadBoundsMin, &b.gwRoadBoundsMin, sizeof(Vec2f)) == 0 &&
              memcmp(&a.gwRoadBoundsMax, &b.gwRoadBoundsMax, sizeof(Vec2f)) == 0 &&
              a.payloadParseErrors == b.payloadParseErrors,
          "counts");
    const auto sameGrid = [](const Format6ElevationGrid& x, const Format6ElevationGrid& y)
    {
        return x.info.linkId == y.info.linkId && x.info.width == y.info.width && !x.stream == !y.stream &&
               (!x.stream || *x.stream == *y.stream);
    };
    CHECK(sameGrid(a.continentalGrid, b.continentalGrid), "height grid");
    for (uint32_t i = 0u; i < kGroundGridSlotCount; ++i)
        CHECK(sameGrid(a.groundGrids[i], b.groundGrids[i]), "ground grid %u", i);
    bool anchors = a.nodeAnchors.size() == b.nodeAnchors.size();
    for (size_t i = 0u; anchors && i < a.nodeAnchors.size(); ++i)
        anchors = memcmp(&a.nodeAnchors[i], &b.nodeAnchors[i], sizeof(a.nodeAnchors[i])) == 0;
    CHECK(anchors, "node anchors");
    bool splines = a.splines.size() == b.splines.size();
    for (size_t i = 0u; splines && i < a.splines.size(); ++i)
        splines = a.splines[i].linkId == b.splines[i].linkId && a.splines[i].points.size() == b.splines[i].points.size();
    CHECK(splines, "splines");
    bool roads = a.roads.size() == b.roads.size() && a.roadHashCellOffsets == b.roadHashCellOffsets;
    for (size_t i = 0u; roads && i < a.roads.size(); ++i)
        roads = a.roads[i].points.size() == b.roads[i].points.size() &&
                memcmp(a.roads[i].points.data(), b.roads[i].points.data(), a.roads[i].points.size() * sizeof(Vec3f)) == 0;
    CHECK(roads, "roads");
}

// The surface queries and the ground and the water of the first camp.
void TestRetailCamp(const std::string& gameDir)
{
    WorldTerrain usa1;
    WorldTerrainBuildOptions opts;
    CHECK(LoadWorldTerrainFromFile((gameDir + "/WORLD/USA1.DPC").c_str(), &usa1, &opts), "USA1.DPC");

    // The weather maps, and a tenth and less of a map as nothing (0x005BA459)
    WeatherMapSample valley2, valley2Raw, cr13, cr13Raw;
    CHECK(SampleWeatherMaps(usa1, -35592.0f, -2074.0f, &valley2) && SampleWeatherMaps(usa1, -35592.0f, -2074.0f, &valley2Raw, true) &&
              SampleWeatherMaps(usa1, -3899.8f, -4259.9f, &cr13) && SampleWeatherMaps(usa1, -3899.8f, -4259.9f, &cr13Raw, true),
          "weather maps");
    CHECK(std::fabs(valley2Raw.fog - .172f) < .001f && std::fabs(valley2.fog - .090f) < .001f && std::fabs(valley2.cloud - .780f) < .001f,
          "lay-by of Valley 2");
    CHECK(cr13Raw.fog > .03f && cr13.fog == 0.0f && cr13.falling == 0.0f && cr13.wind == cr13Raw.wind, "no fog at the start of CR13");
    {
        float spWeights[kTerrainSurfaceSpCount] = {};
        float waterDepth = 0.0f;
        float terrainY = 0.0f;
        bool onRoad = false;
        SampleTerrainSurfaceBlend17(usa1, usa1.focusCenter.x, usa1.focusCenter.z,
                                    spWeights, &waterDepth, &terrainY, &onRoad);
        float wSum = 0.0f;
        for (uint32_t i = 0u; i < kTerrainSurfaceSpCount; ++i)
            wSum += spWeights[i];
        CHECK(fabsf(wSum - 1.0f) < 1e-3f && isfinite(terrainY),
              "USA1 SampleTerrainSurfaceBlend17 sum=%.5f y=%.2f", wSum, terrainY);

        // The helipad lake of the first camp: ground 755 m lake, shore 2 m, visible water 753.0 m.
        const Vec3f offshoreShack = {-51232.0f, 753.2f, -30271.9f};
        CHECK(RecenterWorldTerrain(&usa1, offshoreShack, &opts),
              "RecenterWorldTerrain failed at Offshore Shack");
        float lakeY = 0.0f;
        bool lakeFound = false;
        for (int step = 0; step < 64 && !lakeFound; ++step)
            lakeFound = SampleTerrainWater(usa1, offshoreShack.x + 25.0f * static_cast<float>(step % 8 - 4),
                                           offshoreShack.z + 25.0f * static_cast<float>(step / 8 - 4), &lakeY);
        CHECK(lakeFound && fabsf(lakeY - 753.0f) < 0.1f, "camp lake expected at 753.0 m (found=%d y=%.2f)",
              static_cast<int>(lakeFound), lakeY);

        float padDepth = -1.0f;
        float padTerrainY = 0.0f;
        SampleTerrainSurfaceBlend17(usa1, offshoreShack.x, offshoreShack.z, nullptr, &padDepth, &padTerrainY, nullptr);
        CHECK(padDepth >= 0.0f && isfinite(padTerrainY), "camp pad: y=%.2f depth=%.3f", padTerrainY, padDepth);

        // Layers and weights (of 255) of four points near the ISLANDS camp, read from the memory of the PC game on 2026-12-28.
        {
            constexpr struct { float x, z; uint8_t layer[4], weight[4]; } kRead[] = {
                {-53120.0f, -57588.0f, {0, 30, 22, 13}, {90, 78, 44, 43}},
                {-53132.0f, -57587.0f, {1, 31, 13, 23}, {66, 53, 43, 30}},
                {-53107.0f, -57586.0f, {0, 30, 13, 255}, {108, 95, 51, 0}},
                {-53093.0f, -57581.0f, {1, 31, 23, 13}, {91, 78, 43, 43}}};
            for (const auto& r : kRead)
            {
                retail_ground::GroundPoint p;
                retail_ground::GroundSurface s;
                usa1.ground->Surface(r.x, r.z, 1.0f, &p, &s);
                for (int k = 0; k < 4; ++k)
                {
                    float w = 0.0f;
                    for (int n = 0; n < 4; ++n)
                        w = s.layerId[n] == r.layer[k] ? s.layerWeight[n] : w;
                    CHECK(fabsf(w - r.weight[k] / 255.0f) < 0.02f, "ground %.0f %.0f: layer %u is %.3f, on the PC %.3f", r.x, r.z,
                          r.layer[k], w, r.weight[k] / 255.0f);
                }
            }
        }

        // Colour of the burnt soil (0x006B9F40) near the VALLEY 2 camp, read the same way.
        {
            constexpr struct { float x, z; uint8_t r, g, b; } kBurnt[] = {
                {-35520.0f, -2178.0f, 0x3f, 0x3f, 0x40}, {-35470.0f, -2116.0f, 0x51, 0x51, 0x55}, {-35666.0f, -2200.0f, 0x3c, 0x3c, 0x3e}};
            for (const auto& r : kBurnt)
            {
                retail_ground::GroundPoint p;
                retail_ground::GroundSurface s;
                usa1.ground->Surface(r.x, r.z, 1.0f, &p, &s);
                CHECK(fabsf(s.soil.r - r.r / 255.0f) < 0.015f && fabsf(s.soil.g - r.g / 255.0f) < 0.015f &&
                          fabsf(s.soil.b - r.b / 255.0f) < 0.015f,
                      "burnt soil %.0f %.0f: %.3f %.3f %.3f, on the PC %.3f %.3f %.3f", r.x, r.z, s.soil.r, s.soil.g, s.soil.b,
                      r.r / 255.0f, r.g / 255.0f, r.b / 255.0f);
            }
        }

        // A lay-by the game makes itself is trodden earth with some patches of grass (0x0074CB50), read the same way.
        {
            constexpr struct { float x, z, turf; uint8_t r, g, b; } kLayBy[] = {{-35568.0f, -2040.0f, 0.0f, 0x60, 0x55, 0x54},
                                                                                {-35544.0f, -2040.0f, 0.0f, 0x61, 0x55, 0x54},
                                                                                {-35576.0f, -2064.0f, 0.984f, 0x40, 0x40, 0x42}};
            for (const auto& r : kLayBy)
            {
                retail_ground::GroundPoint p;
                retail_ground::GroundSurface s;
                usa1.ground->Surface(r.x, r.z, 1.0f, &p, &s);
                CHECK(fabsf(s.turfEdge - r.turf) < 0.03f && fabsf(s.near.r - r.r / 255.0f) < 0.015f &&
                          fabsf(s.near.g - r.g / 255.0f) < 0.015f && fabsf(s.near.b - r.b / 255.0f) < 0.015f,
                      "lay-by %.0f %.0f: grass %.3f colour %.3f %.3f %.3f, on the PC %.3f and %.3f %.3f %.3f", r.x, r.z, s.turfEdge,
                      s.near.r, s.near.g, s.near.b, r.turf, r.r / 255.0f, r.g / 255.0f, r.b / 255.0f);
            }
        }

        // The flat place below the painted marking of the pad (at 753.563 m): the PC game draws its ground at 753.535 m,
        // measured in five frames. The drawn tiles of 1 m and 2 m cells and the driving surface must agree with it.
        {
            constexpr float kPadY = 753.535f, kPadX = -51232.3f, kPadZ = -30272.6f;
            float worst = 0.0f;
            uint32_t points = 0u;
            for (int32_t level = 0; level <= 1; ++level)
            {
                retail_ground::GroundTileBuilder builder(usa1.ground->World().get());
                retail_ground::GroundTile tile;
                retail_ground::TileKey key;
                key.level = static_cast<uint32_t>(level);
                const float size = key.Size();
                key.x = static_cast<int32_t>(floorf(kPadX / size));
                key.z = static_cast<int32_t>(floorf(kPadZ / size));
                builder.Build(key, &tile);
                for (const retail_ground::GroundVertex& v : tile.vertices)
                {
                    if (fabsf(v.pos0[0] - kPadX) > 6.0f || fabsf(v.pos0[2] - kPadZ) > 6.0f)
                        continue;
                    float y = 0.0f;
                    SampleTerrainHeight(usa1, v.pos0[0], v.pos0[2], &y);
                    worst = fmaxf(worst, fmaxf(fabsf(v.pos0[1] - kPadY), fabsf(y - kPadY)));
                    ++points;
                }
            }
            CHECK(points > 100u && worst < 0.002f, "helipad ground: %u points, %.4f m off", points, worst);
        }

    }
}

} // namespace

int main()
{
    TestSyntheticFormats();
    TestProceduralTerrainAndQueries();
    TestSyntheticContinentalRecenterAndPoseQueries();
    TestDrivingSurfaces();

    const std::string gameDir = FindRetailGameDir();
    if (gameDir.empty())
    {
        printf("SKIPPED retail world DPC tests (retail game directory not found)\n");
    }
    else
    {
        TestRetailChalge1World(gameDir);
        TestRetailUsa1ContinentalStreamer(gameDir);
        if (FileExists(gameDir + "/WORLD/USA1.DPC"))
            TestFileAgainstMemory(gameDir + "/WORLD/USA1.DPC");
        TestRetailCamp(gameDir);
    }

    if (g_failures != 0)
    {
        fprintf(stderr, "world_terrain_test FAILED (%d failures out of %d checks)\n", g_failures, g_checks);
        return 1;
    }
    printf("world_terrain_test PASSED (%d checks, 0 failures)\n", g_checks);
    return 0;
}
