// Host unit & retail integration test for Stage E4b:
//   - src/dpc_loader.cpp (+0x720 streamed archive support)
//   - include/fuelgx/world_streaming.h + src/world_streaming.cpp
//     * StreamIndex_Z direct-seek loader
//     * SharedArchiveCatalog cross-archive Material/MaterialObj/Bitmap catalog & backfill
//     * World_Z SeadHandle_Z hashed tile grid + WorldRef_Z parser
//     * Usa1SectorStreamer continental DisplaySEAD + WorldRef_Z (retail distance and race rule) + LRU eviction
//
// Zero retail game bytes, strings, or extracted assets are embedded in this file.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include <algorithm>
#include <string>
#include <unordered_set>
#include <utility>
#include <map>
#include <vector>

#include "test_tmp.h"
#include "fuelgx/dpc_loader.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/world_lod.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/tunable.h"
#include "fuelgx/io_meter.h"
#include "fuelgx/world_streaming.h"

using namespace fuelgx;

// Every call of the heap between two reads of this.
static unsigned long g_heapCalls = 0;
void* operator new(size_t bytes)
{
    ++g_heapCalls;
    if (void* p = malloc(bytes ? bytes : 1u))
        return p;
    abort();
}
void operator delete(void* p) noexcept
{
    ++g_heapCalls;
    free(p);
}
void operator delete(void* p, size_t) noexcept
{
    ++g_heapCalls;
    free(p);
}

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

static void PutU16(uint8_t* dst, size_t off, uint16_t v) { memcpy(dst + off, &v, 2); }
static void PutU32(uint8_t* dst, size_t off, uint32_t v) { memcpy(dst + off, &v, 4); }
static void PutI32(uint8_t* dst, size_t off, int32_t v) { memcpy(dst + off, &v, 4); }
static void PutF32(uint8_t* dst, size_t off, float v) { memcpy(dst + off, &v, 4); }

static void AppendU16(std::vector<uint8_t>* buf, uint16_t v)
{
    const size_t o = buf->size();
    buf->resize(o + 2u);
    PutU16(buf->data(), o, v);
}

static void AppendU32(std::vector<uint8_t>* buf, uint32_t v)
{
    const size_t o = buf->size();
    buf->resize(o + 4u);
    PutU32(buf->data(), o, v);
}

static void AppendI32(std::vector<uint8_t>* buf, int32_t v)
{
    const size_t o = buf->size();
    buf->resize(o + 4u);
    PutI32(buf->data(), o, v);
}

static void AppendF32(std::vector<uint8_t>* buf, float v)
{
    const size_t o = buf->size();
    buf->resize(o + 4u);
    PutF32(buf->data(), o, v);
}

static void AppendBytes(std::vector<uint8_t>* buf, const void* src, size_t n)
{
    const size_t o = buf->size();
    buf->resize(o + n);
    if (n > 0u)
        memcpy(buf->data() + o, src, n);
}

static void AppendRecord(std::vector<uint8_t>* dst, uint32_t classCrc, uint32_t linkId,
                         const std::vector<uint8_t>& hdr, const std::vector<uint8_t>& body)
{
    const uint32_t hs = static_cast<uint32_t>(hdr.size());
    const uint32_t us = static_cast<uint32_t>(body.size());
    const uint32_t ds = hs + us;
    AppendU32(dst, ds);
    AppendU32(dst, hs);
    AppendU32(dst, us);
    AppendU32(dst, 0u); // uncompressed
    AppendU32(dst, classCrc);
    AppendU32(dst, linkId);
    if (!hdr.empty())
        AppendBytes(dst, hdr.data(), hdr.size());
    if (!body.empty())
        AppendBytes(dst, body.data(), body.size());
}

static std::vector<uint8_t> MakeBitmapHeader32(uint32_t nameCrc, uint32_t w, uint32_t h, uint32_t dataBytes)
{
    std::vector<uint8_t> bh(32u, 0u);
    PutU32(bh.data(), 0x00u, nameCrc);
    PutU16(bh.data(), 0x04u, 0u);        // 2D
    PutU32(bh.data(), 0x06u, w);         // width
    PutU32(bh.data(), 0x0Au, h);         // height
    PutU32(bh.data(), 0x0Eu, dataBytes); // dataSize
    PutU32(bh.data(), 0x12u, 4u);        // filterFlags
    PutF32(bh.data(), 0x16u, 0.0f);      // lodBias
    bh[0x1Bu] = 0u;                      // mipsMinusOne
    bh[0x1Eu] = 12u;                     // A8R8G8B8
    bh[0x1Fu] = 0u;                      // opaque
    return bh;
}

static std::vector<uint8_t> MakeMaterialBody(uint32_t tex0, uint32_t tex1 = 0u)
{
    std::vector<uint8_t> mb(0xACu, 0u);
    PutF32(mb.data(), 0x00u, 1.0f);
    PutF32(mb.data(), 0x04u, 1.0f);
    PutF32(mb.data(), 0x08u, 1.0f);
    PutF32(mb.data(), 0x0Cu, 1.0f); // opacity
    PutU32(mb.data(), 0x88u, tex0);
    PutU32(mb.data(), 0x8Cu, tex1);
    return mb;
}

static std::vector<uint8_t> MakeMaterialAnimBody(uint32_t matLinkId)
{
    std::vector<uint8_t> b;
    AppendU32(&b, 0u); // texKeyCount = 0
    for (int i = 0; i < 8; ++i)
    {
        AppendU16(&b, 0u); // flag
        AppendU32(&b, 0u); // count
    }
    AppendU32(&b, 0u); // unflagged track 0
    AppendU32(&b, 0u); // unflagged track 1
    AppendU32(&b, matLinkId);
    AppendF32(&b, 1.0f);
    b.push_back(0u);
    return b;
}

static std::vector<uint8_t> MakeMaterialObjBody(uint32_t groupCrc, uint32_t matLinkId)
{
    std::vector<uint8_t> b;
    AppendU32(&b, 1u); // entryCount
    AppendU32(&b, groupCrc);
    AppendU32(&b, 1u); // count
    AppendU32(&b, matLinkId);
    return b;
}

static bool WriteFileBytes(const std::string& path, const std::vector<uint8_t>& data)
{
    FILE* f = fopen(path.c_str(), "wb");
    if (!f)
        return false;
    const bool ok = data.empty() || fwrite(data.data(), 1u, data.size(), f) == data.size();
    fclose(f);
    return ok;
}

static void TestSyntheticStreamIndexAndCatalog()
{
    // Build a synthetic streamed v1.381.67.09 .DPC with:
    //   Sector 0: BigFile header (+0x720 streamIndexSectors = 1, +0x724 streamIndexStartSector = 2)
    //   Sector 1: Block[0] with 5 resident objects:
    //     - Bitmap_Z 0x10010001 (header-only stub; 4x4 A8R8G8B8 pixels in StreamIndex cluster 0 obj 0)
    //     - Bitmap_Z 0x10010002 (header-only stub; 8x8 A8R8G8B8 pixels in StreamIndex cluster 0 obj 1)
    //     - Material_Z 0x20010001 referencing 0x10010001 & 0x10010002
    //     - MaterialAnim_Z 0x30010001 -> Material_Z 0x20010001
    //     - MaterialObj_Z 0x40010001 with group "SyntheticHudGroup" -> [0x30010001]
    //   Sector 2: StreamIndex_Z (1 sector, 1 cluster starting at sector 3 holding 2 streamed bitmaps)
    //   Sector 3: Streamed Bitmap_Z 0x10010001 body (64 bytes, 1 sector)
    //   Sector 4: Streamed Bitmap_Z 0x10010002 body (256 bytes, 1 sector)
    constexpr uint32_t kBm1Link = 0x10010001u;
    constexpr uint32_t kBm2Link = 0x10010002u;
    constexpr uint32_t kMatLink = 0x20010001u;
    constexpr uint32_t kAnimLink = 0x30010001u;
    constexpr uint32_t kMatObjLink = 0x40010001u;
    const uint32_t kGroupCrc = DpcNameId("SyntheticHudGroup");

    std::vector<uint8_t> block0;
    std::vector<uint8_t> emptyBody;
    AppendRecord(&block0, kClassCrcBitmapZ, kBm1Link, MakeBitmapHeader32(0xAA01u, 4u, 4u, 64u), emptyBody);
    AppendRecord(&block0, kClassCrcBitmapZ, kBm2Link, MakeBitmapHeader32(0xAA02u, 8u, 8u, 256u), emptyBody);

    std::vector<uint8_t> nameHdr(4u, 0u);
    PutU32(nameHdr.data(), 0u, 0xBB01u);
    AppendRecord(&block0, kClassCrcMaterialZ, kMatLink, nameHdr, MakeMaterialBody(kBm1Link, kBm2Link));
    PutU32(nameHdr.data(), 0u, 0xCC01u);
    AppendRecord(&block0, kClassCrcMaterialAnimZ, kAnimLink, nameHdr, MakeMaterialAnimBody(kMatLink));
    PutU32(nameHdr.data(), 0u, 0xDD01u);
    AppendRecord(&block0, kClassCrcMaterialObjZ, kMatObjLink, nameHdr, MakeMaterialObjBody(kGroupCrc, kAnimLink));

    const uint32_t block0DataBytes = static_cast<uint32_t>(block0.size());
    CHECK(block0DataBytes <= 2048u);

    std::vector<uint8_t> dpc(5u * 2048u, 0u);
    const char* banner = "v1.381.67.09 - Asobo Studio - Internal Cross Technology";
    memcpy(dpc.data(), banner, strlen(banner));
    PutU32(dpc.data(), 0x100u, 1u); // flags
    PutU32(dpc.data(), 0x104u, 1u); // blockCount = 1
    PutU32(dpc.data(), 0x120u + 0x00u, 5u);
    PutU32(dpc.data(), 0x120u + 0x04u, 2048u);
    PutU32(dpc.data(), 0x120u + 0x08u, block0DataBytes);

    // +0x720 StreamBigFileLoader_Z metadata.
    PutU32(dpc.data(), 0x720u, 1u); // streamIndexSectors
    PutU32(dpc.data(), 0x724u, 2u); // streamIndexStartSector
    PutU32(dpc.data(), 0x728u, 2u); // maxClusterSectors
    PutU32(dpc.data(), 0x72Cu, 2u); // maxReadWindowSectors
    PutU32(dpc.data(), 0x730u, 1u); // maxSingleObjectSectors
    PutU32(dpc.data(), 0x73Cu, static_cast<uint32_t>(dpc.size()));

    memcpy(dpc.data() + 1u * 2048u, block0.data(), block0.size());

    // Build StreamIndex_Z at sector 2.
    std::vector<uint8_t> sidx;
    AppendU32(&sidx, 0x80000u); // streamBlockBytes
    AppendU32(&sidx, 0x800u);   // sectorBytes
    AppendU32(&sidx, 2u);       // streamMetric
    // clusterObjIndices = [0, 1]
    AppendU32(&sidx, 2u);
    AppendU32(&sidx, 0u);
    AppendU32(&sidx, 1u);
    // streamedLinkIds = [kBm1Link, kBm2Link]
    AppendU32(&sidx, 2u);
    AppendU32(&sidx, kBm1Link);
    AppendU32(&sidx, kBm2Link);
    // objClusterRefCounts = [1, 1]
    AppendU32(&sidx, 2u);
    AppendU32(&sidx, 1u);
    AppendU32(&sidx, 1u);
    // objSectorCounts = [1, 1]
    AppendU32(&sidx, 2u);
    AppendU32(&sidx, 1u);
    AppendU32(&sidx, 1u);
    // objPrimaryCluster1Based = [1, 1]
    AppendU32(&sidx, 2u);
    AppendU32(&sidx, 1u);
    AppendU32(&sidx, 1u);
    // clusters[1]: startSector=3, endSector=5, firstIdx=0, objCount=2
    AppendU32(&sidx, 1u);
    AppendU32(&sidx, 3u);
    AppendU32(&sidx, 5u);
    AppendU32(&sidx, 0u);
    sidx.push_back(0u);
    sidx.push_back(0u);
    AppendU16(&sidx, 2u);
    AppendU32(&sidx, 0xFFFFFFFFu);
    AppendU32(&sidx, 0xFFFFFFFFu);
    AppendU32(&sidx, 0xFFFFFFFFu);
    memcpy(dpc.data() + 2u * 2048u, sidx.data(), sidx.size());

    // Sector 3: Streamed Bitmap 1 (64 bytes of 0x5Au).
    std::vector<uint8_t> rec1;
    std::vector<uint8_t> pix1(64u, 0x5Au);
    AppendRecord(&rec1, kClassCrcBitmapZ, kBm1Link, emptyBody, pix1);
    memcpy(dpc.data() + 3u * 2048u, rec1.data(), rec1.size());

    // Sector 4: Streamed Bitmap 2 (256 bytes of 0xA5u).
    std::vector<uint8_t> rec2;
    std::vector<uint8_t> pix2(256u, 0xA5u);
    AppendRecord(&rec2, kClassCrcBitmapZ, kBm2Link, emptyBody, pix2);
    memcpy(dpc.data() + 4u * 2048u, rec2.data(), rec2.size());

    // 1. Verify dpc::ResourceRegistry accepts this +0x720 streamed archive cleanly!
    {
        dpc::ResourceRegistry reg;
        const dpc::Archive* arc = nullptr;
        const char* why = nullptr;
        const bool ok = reg.LoadArchiveFromMemory(dpc.data(), dpc.size(), &arc, &why);
        if (!ok)
            printf("FAIL synthetic ResourceRegistry load: %s\n", why ? why : "?");
        CHECK(ok && arc != nullptr);
        if (arc)
        {
            CHECK(arc->accountedFileBytes == dpc.size());
            CHECK(arc->bitmapCount == 2u);
            CHECK(arc->materialCount == 1u);
            CHECK(arc->materialAnimCount == 1u);
            CHECK(arc->materialObjCount == 1u);
        }
    }

    // Write synthetic streamed archive to a file to test file-based StreamIndex_Z & SharedArchiveCatalog.
    const std::string tmpPath = fuelgx::test::TmpFile("fuelgx_synthetic_streamed.dpc");
    CHECK(WriteFileBytes(tmpPath, dpc));

    // 2. Verify StreamIndexTable direct seek & RS/raw read.
    StreamIndexTable idx;
    CHECK(LoadStreamIndexFromFile(tmpPath.c_str(), &idx));
    CHECK(idx.valid() && idx.objectCount() == 2u);
    uint32_t sec1 = 0u, sec2 = 0u;
    CHECK(idx.FindObjectSector(kBm1Link, &sec1) && sec1 == 3u);
    CHECK(idx.FindObjectSector(kBm2Link, &sec2) && sec2 == 4u);

    uint32_t cls = 0u;
    std::vector<uint8_t> body;
    CHECK(ReadStreamedObjectBody(tmpPath.c_str(), idx, kBm2Link, &cls, &body));
    CHECK(cls == kClassCrcBitmapZ && body.size() == 256u && body[0] == 0xA5u && body[255] == 0xA5u);

    // 3. Verify SharedArchiveCatalog indexing, MaterialAnim_Z resolution, MaterialObj_Z lookup, and backfill.
    SharedArchiveCatalog cat;
    CHECK(cat.AddArchive(tmpPath.c_str()));
    CHECK(cat.providerCount() == 1u);
    CHECK(cat.bitmapCount() == 2u);
    CHECK(cat.materialCount() == 1u);
    CHECK(cat.materialAnimCount() == 1u);
    CHECK(cat.materialObjGroupCount() == 1u);

    DpcBitmap bm;
    CHECK(cat.FetchBitmapByLinkId(kBm1Link, &bm));
    CHECK(bm.headerLoaded && bm.bodyLoaded && bm.width == 4 && bm.height == 4 && bm.pixels.size() == 64u);
    CHECK(bm.pixels[0] == 0x5Au);

    DpcMaterial mat;
    CHECK(cat.FindMaterialByLinkId(kAnimLink, &mat));
    CHECK(mat.linkId == kMatLink && mat.textureLinkIds[0] == kBm1Link && mat.textureLinkIds[1] == kBm2Link);

    std::vector<uint32_t> groupMats;
    CHECK(cat.FindMaterialObjGroupByName("SyntheticHudGroup", &groupMats));
    CHECK(groupMats.size() == 1u && groupMats[0] == kAnimLink);

    // Test BackfillMissingSceneBitmaps with tight byte budget (only 64B bitmap fits in 100B cap, 256B skipped).
    DpcScene target;
    DpcMaterial tm;
    tm.linkId = kMatLink;
    tm.bodyLoaded = true;
    tm.textureLinkIds[0] = kBm1Link;
    tm.textureLinkIds[1] = kBm2Link;
    target.materials.push_back(tm);

    uint32_t resolvedCnt = 0u, fetchedBytes = 0u;
    CHECK(cat.BackfillMissingSceneBitmaps(&target, 16u, 100u, &resolvedCnt, &fetchedBytes) == 1u);
    CHECK(resolvedCnt == 1u && fetchedBytes == 64u);
    CHECK(target.FindBitmap(kBm1Link) != nullptr && target.FindBitmap(kBm2Link) == nullptr);

    // Now backfill remaining with larger budget.
    CHECK(cat.BackfillMissingSceneBitmaps(&target, 16u, 1024u, &resolvedCnt, &fetchedBytes) == 1u);
    CHECK(resolvedCnt == 1u && fetchedBytes == 256u);
    CHECK(target.FindBitmap(kBm2Link) != nullptr && target.FindBitmap(kBm2Link)->pixels[0] == 0xA5u);

    unlink(tmpPath.c_str());
}

static void TestSyntheticSeadAndWorldRef()
{
    // Build a synthetic 4x4 hashed DisplaySEAD (subStep = 512, mask = 3) with 2 active nodes in different tiles,
    // verify hashed cell collision disambiguation (same cellIdx = 0, different wrapped tiles (0,0) vs (4,0)).
    std::vector<uint8_t> buf;
    AppendF32(&buf, 0.0f);     // minX
    AppendF32(&buf, 0.0f);     // minZ
    AppendF32(&buf, 2048.0f);  // firstTileMaxX = 4 * 512
    AppendF32(&buf, 2048.0f);  // firstTileMaxZ
    AppendF32(&buf, 1.0f / 8192.0f); // invSpanX
    AppendF32(&buf, 1.0f / 8192.0f); // invSpanZ
    AppendU32(&buf, 4u);       // gridW
    AppendU32(&buf, 4u);       // gridH
    AppendF32(&buf, 512.0f);   // subStepX
    AppendF32(&buf, 512.0f);   // subStepZ
    AppendF32(&buf, 1.0f / 512.0f); // invSubStepX
    AppendF32(&buf, 1.0f / 512.0f); // invSubStepZ
    AppendU32(&buf, 3u);       // maskX
    AppendU32(&buf, 3u);       // maskZ
    AppendI32(&buf, -1);       // firstFreeEntry
    AppendU32(&buf, 0u);       // freeEntryCount

    // 16 cellHeads: cell 0 -> entry 0 (chain 0 -> 1), rest -1.
    AppendU32(&buf, 16u);
    AppendI32(&buf, 0);
    for (int i = 1; i < 16; ++i)
        AppendI32(&buf, -1);

    // 2 entries in cell 0: entry 0 at tile (0, 0) -> node 0xAAAA0001; entry 1 at wrapped tile (4, 0) -> node 0xBBBB0002.
    AppendU32(&buf, 2u);
    // Entry 0
    AppendI32(&buf, 1);  // nextEntryInCell
    AppendI32(&buf, -1); // prev
    AppendI32(&buf, -1); // nextOfNode
    AppendI32(&buf, 0);  // cellIndex
    AppendU32(&buf, 0x00000000u); // tile (0, 0)
    AppendU32(&buf, 0xAAAA0001u);
    // Entry 1
    AppendI32(&buf, -1); // nextEntryInCell
    AppendI32(&buf, 0);  // prev
    AppendI32(&buf, -1); // nextOfNode
    AppendI32(&buf, 0);  // cellIndex
    AppendU32(&buf, 0x00000004u); // tile (4, 0) -> wraps to cell 0!
    AppendU32(&buf, 0xBBBB0002u);

    size_t pos = 0u;
    SeadGrid grid;
    CHECK(ParseSeadGridBuffer(buf.data(), buf.size(), &pos, &grid));
    CHECK(pos == buf.size());
    CHECK(grid.valid() && grid.usesHashedTiles() && grid.activeEntryCount == 2u);

    std::vector<uint32_t> hits;
    CHECK(grid.QueryNeighborhood(100.0f, 100.0f, 0, &hits) == 1u);
    CHECK(hits.size() == 1u && hits[0] == 0xAAAA0001u);

    CHECK(grid.QueryNeighborhood(2100.0f, 100.0f, 0, &hits) == 1u);
    CHECK(hits.size() == 1u && hits[0] == 0xBBBB0002u);

    // Synthetic WorldRef_Z payload test.
    std::vector<uint8_t> wr;
    for (int i = 0; i < 6; ++i) AppendU32(&wr, 0u);
    AppendU32(&wr, 0u); // resCount
    AppendU32(&wr, 0u); // scriptLen
    AppendU32(&wr, 0u); // obbCount
    AppendF32(&wr, 100.0f); AppendF32(&wr, -200.0f); AppendF32(&wr, 500.0f); AppendF32(&wr, 300.0f);
    AppendF32(&wr, 300.0f); AppendF32(&wr, 50.0f);
    AppendU32(&wr, 0u); // c8
    const char* cmd = "OpenBF WORLD\\USA1_SYNTH_TEST_01;LoadWorldRef X";
    AppendU32(&wr, static_cast<uint32_t>(strlen(cmd) + 1u));
    AppendBytes(&wr, cmd, strlen(cmd) + 1u);
    AppendU32(&wr, 0u); // c4
    AppendU32(&wr, 0x12345678u); // tail

    WorldRefDesc desc;
    CHECK(ParseWorldRefPayload(wr.data(), wr.size(), 0x55550001u, 0x66660002u, &desc));
    CHECK(desc.archiveRelPath == "WORLD/USA1_SYNTH_TEST_01.DPC");
    CHECK(desc.archiveBasename == "USA1_SYNTH_TEST_01.DPC");
    CHECK(desc.overlapsPoint(300.0f, 50.0f, 0.0f));
    CHECK(!desc.overlapsPoint(1000.0f, 50.0f, 100.0f));
    CHECK(desc.overlapsPoint(950.0f, 50.0f, 500.0f));
}

static Mat4 MakeTestWorldMat(float tx, float ty, float tz, float yawRad = 0.0f)
{
    Mat4 m = {};
    const float c = cosf(yawRad);
    const float s = sinf(yawRad);
    m.m[0]  =  c;
    m.m[2]  = -s;
    m.m[5]  = 1.0f;
    m.m[8]  =  s;
    m.m[10] =  c;
    m.m[12] = tx;
    m.m[13] = ty;
    m.m[14] = tz;
    m.m[15] = 1.0f;
    return m;
}

static void TestStageR1bSyntheticHubSpawns()
{
    WorldScene ws;

    WorldUserDefine ud;
    ud.linkId = 0x70010001u;
    ud.nameCrc = DpcNameId("UserDefHub");
    ud.text = "SYNTH CANYON\r\n";
    ws.userDefines.push_back(ud);

    // Hub root Node_Z -> children START1, END1, CAMERA_HUB (-> child TARGET_HUB).
    WorldNode hubRoot;
    hubRoot.linkId = 0x71000001u;
    hubRoot.nameCrc = DpcNameId("HUB_ROOT_NODE");
    hubRoot.userDefineLinkId = ud.linkId;
    hubRoot.headSonLinkId = 0x71000002u;
    hubRoot.worldMatrix = MakeTestWorldMat(1200.0f, 340.0f, -560.0f);
    hubRoot.hasSerializedWorldMatrix = true;
    hubRoot.serializedWorldMatrix = hubRoot.worldMatrix;

    const float expectedYaw = 0.65f;
    WorldNode startNode;
    startNode.linkId = 0x71000002u;
    startNode.nameCrc = DpcNameId("START1");
    startNode.parentLinkId = hubRoot.linkId;
    startNode.nextLinkId = 0x71000003u;
    startNode.worldMatrix = MakeTestWorldMat(1212.5f, 341.25f, -552.0f, expectedYaw);
    startNode.hasSerializedWorldMatrix = true;
    startNode.serializedWorldMatrix = startNode.worldMatrix;

    WorldNode endNode;
    endNode.linkId = 0x71000003u;
    endNode.nameCrc = DpcNameId("END1");
    endNode.parentLinkId = hubRoot.linkId;
    endNode.nextLinkId = 0x71000004u;
    endNode.worldMatrix = MakeTestWorldMat(1218.0f, 341.25f, -545.0f, expectedYaw);
    endNode.hasSerializedWorldMatrix = true;
    endNode.serializedWorldMatrix = endNode.worldMatrix;

    WorldNode camNode;
    camNode.linkId = 0x71000004u;
    camNode.nameCrc = DpcNameId("CAMERA_HUB");
    camNode.parentLinkId = hubRoot.linkId;
    camNode.headSonLinkId = 0x71000005u;
    camNode.worldMatrix = MakeTestWorldMat(1245.0f, 358.0f, -590.0f);
    camNode.hasSerializedWorldMatrix = true;
    camNode.serializedWorldMatrix = camNode.worldMatrix;

    WorldNode targetNode;
    targetNode.linkId = 0x71000005u;
    targetNode.nameCrc = DpcNameId("TARGET_HUB");
    targetNode.parentLinkId = camNode.linkId;
    targetNode.worldMatrix = MakeTestWorldMat(1215.0f, 344.0f, -550.0f);
    targetNode.hasSerializedWorldMatrix = true;
    targetNode.serializedWorldMatrix = targetNode.worldMatrix;

    ws.nodes.push_back(hubRoot);
    ws.nodes.push_back(startNode);
    ws.nodes.push_back(endNode);
    ws.nodes.push_back(camNode);
    ws.nodes.push_back(targetNode);

    std::vector<Usa1HubCampSpawn> spawns;
    CHECK(ExtractUsa1HubCampSpawnsFromWorldScene(ws, &spawns) == 1u);
    CHECK(spawns.size() == 1u);
    if (!spawns.empty())
    {
        const Usa1HubCampSpawn& sp = spawns[0];
        CHECK(sp.hubName == "SYNTH CANYON");
        CHECK(sp.hubNameCrc == DpcNameId("SYNTH CANYON"));
        CHECK(fabsf(sp.startPos.x - 1212.5f) < 1e-3f &&
              fabsf(sp.startPos.y - 341.25f) < 1e-3f &&
              fabsf(sp.startPos.z - (-552.0f)) < 1e-3f);
        const float sinDiff = sinf(sp.startYawRad - expectedYaw);
        CHECK(fabsf(sinDiff) < 1e-2f);
        CHECK(sp.hasCamera);
        CHECK(fabsf(sp.cameraPos.x - 1245.0f) < 1e-3f &&
              fabsf(sp.cameraPos.y - 358.0f) < 1e-3f &&
              fabsf(sp.cameraPos.z - (-590.0f)) < 1e-3f);
        CHECK(fabsf(sp.cameraTarget.x - 1215.0f) < 1e-3f &&
              fabsf(sp.cameraTarget.y - 344.0f) < 1e-3f &&
              fabsf(sp.cameraTarget.z - (-550.0f)) < 1e-3f);
    }
}

static bool IsDir(const char* path)
{
    struct stat st = {};
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool FindRetailGameDir(char* outPath, size_t cap)
{
    const char* envDir = getenv("FUEL_GAME_DIR");
    if (envDir && envDir[0] != '\0')
    {
        if (!IsDir(envDir))
            return false;
        snprintf(outPath, cap, "%s", envDir);
        return true;
    }
    const char* home = getenv("HOME");
    if (!home || home[0] == '\0')
        return false;
    snprintf(outPath, cap, "%s/Projects/fuel-game", home);
    if (IsDir(outPath))
        return true;
    snprintf(outPath, cap, "%s/projects/fuel-game", home);
    return IsDir(outPath);
}

static void TestRetailStreamingAndCrossArchive()
{
    char gameDir[1024] = {};
    if (!FindRetailGameDir(gameDir, sizeof(gameDir)))
    {
        printf("world_streaming_test: retail tests SKIPPED (no retail fuel-game dir)\n");
        return;
    }

    const std::string usa1Path   = std::string(gameDir) + "/WORLD/USA1.DPC";
    const std::string sharedPath = std::string(gameDir) + "/DATAS/SHARED.DPC";
    const std::string globalPath = std::string(gameDir) + "/WORLD/GLOBAL.DPC";
    const std::string vehPath    = std::string(gameDir) + "/DATAS/VEH.DPC";
    const std::string worldDir   = std::string(gameDir) + "/WORLD";

    // 1. Verify dpc::ResourceRegistry::LoadArchiveFromFile accepts retail +0x720 streamed VEH.DPC cleanly!
    {
        dpc::ResourceRegistry reg;
        const dpc::Archive* arc = nullptr;
        const char* why = nullptr;
        const bool ok = reg.LoadArchiveFromFile(vehPath.c_str(), &arc, &why);
        if (!ok)
            printf("FAIL ResourceRegistry::LoadArchiveFromFile(VEH.DPC): %s\n", why ? why : "?");
        CHECK(ok && arc != nullptr);
        if (arc)
        {
            CHECK(arc->streamMeta[0] > 0u);
            CHECK(arc->accountedFileBytes == arc->fileBytes);
            CHECK(arc->materialCount == 94u);
            CHECK(arc->bitmapCount == 80u);
        }
    }

    // 2. Verify USA1.DPC StreamIndex_Z (3,410 objects) & direct-seek record header linkId match on sampled meshes & bitmaps.
    StreamIndexTable usa1Idx;
    CHECK(LoadStreamIndexFromFile(usa1Path.c_str(), &usa1Idx));
    CHECK(usa1Idx.objectCount() == 3410u);
    {
        StreamArchiveFile f;
        CHECK(f.Open(usa1Path.c_str()));
        uint32_t sampledMeshes = 0u;
        uint32_t sampledBitmaps = 0u;
        uint32_t sampledTotal = 0u;
        for (uint32_t i = 0u; i < usa1Idx.objectCount(); i += 100u)
        {
            const uint32_t lid = usa1Idx.streamedLinkIds[i];
            uint32_t cls = 0u;
            std::vector<uint8_t> body;
            CHECK(ReadStreamedObjectBody(f, usa1Idx, lid, &cls, &body));
            CHECK(!body.empty());
            // The whole record comes in one read; its parts are those of the file.
            std::vector<uint8_t> head, headAlone, both;
            const uint32_t before = f.DeviceReads();
            CHECK(ReadStreamedObjectRecord(f, usa1Idx, lid, nullptr, &head, &both) && f.DeviceReads() == before + 1u);
            CHECK(ReadStreamedObjectRecord(f, usa1Idx, lid, nullptr, &headAlone, nullptr));
            CHECK(head == headAlone && both == body);
            uint32_t sector = 0u;
            uint8_t rh[24];
            CHECK(usa1Idx.FindObjectSector(lid, &sector) && f.ReadAt(sector * 2048ull, rh, sizeof(rh)));
            uint32_t words[4]; // data, header, unpacked, compressed
            memcpy(words, rh, sizeof(words));
            if (words[3] == 0u)
            {
                std::vector<uint8_t> raw(words[2]);
                CHECK(f.ReadAt(sector * 2048ull + sizeof(rh) + words[1], raw.data(), raw.size()) && raw == body);
            }
            if (cls == kClassCrcMeshZ)
                ++sampledMeshes;
            else if (cls == kClassCrcBitmapZ)
                ++sampledBitmaps;
            ++sampledTotal;
        }
        CHECK(sampledTotal >= 34u && sampledMeshes > 0u && sampledBitmaps > 0u);
        printf("  USA1.DPC StreamIndex_Z: %u objs, sampled %u direct-seeks (%u meshes, %u bitmaps)\n",
               usa1Idx.objectCount(), sampledTotal, sampledMeshes, sampledBitmaps);
    }

    // 2b. Read-ahead gives the same bytes in few device reads (the walks over the records of an archive use it).
    {
        StreamArchiveFile plain, ahead;
        CHECK(plain.Open(usa1Path.c_str()));
        CHECK(ahead.Open(usa1Path.c_str()));
        ahead.ReadAhead(4096u);
        uint32_t same = 0u, reads = 0u;
        uint64_t pos = 0u;
        for (uint32_t i = 0u; i < 4000u; ++i)
        {
            uint8_t a[3000], b[3000];
            const size_t n = i % 97u == 0u ? sizeof(a) : 24u + i % 200u; // some are larger than half a window
            pos = i % 250u == 0u ? (pos + 1000003u) % (plain.Size() - sizeof(a)) : pos + n + i % 7u;
            const bool ok = plain.ReadAt(pos, a, n) && ahead.ReadAt(pos, b, n) && memcmp(a, b, n) == 0;
            same += ok ? 1u : 0u;
            ++reads;
        }
        CHECK(same == reads);
        CHECK(plain.DeviceReads() == reads && ahead.DeviceReads() < reads / 8u);
        uint8_t last[24];
        CHECK(ahead.ReadAt(ahead.Size() - sizeof(last), last, sizeof(last)));
        CHECK(!ahead.ReadAt(ahead.Size() - 1u, last, sizeof(last)));
        ahead.ReadAhead(0u);
        const uint32_t before = ahead.DeviceReads();
        CHECK(ahead.ReadAt(0u, last, sizeof(last)) && ahead.ReadAt(0u, last, sizeof(last)) && ahead.DeviceReads() == before + 2u);
    }

    // 3. Verify SHARED.DPC StreamIndex_Z (1,702 objects, 1,887 Material_Z, 50 MaterialObj_Z groups, < 1 MiB catalog RAM).
    SharedArchiveCatalog sharedOnlyCat;
    CHECK(sharedOnlyCat.AddArchive(sharedPath.c_str()));
    const StreamIndexTable* sharedIdx = sharedOnlyCat.providerStreamIndex(0u);
    CHECK(sharedIdx != nullptr && sharedIdx->objectCount() == 1702u);
    CHECK(sharedOnlyCat.materialCount() == 1887u);
    CHECK(sharedOnlyCat.materialObjCount() >= 1u);
    CHECK(sharedOnlyCat.materialObjGroupCount() == 50u);
    CHECK(sharedOnlyCat.estimatedMemoryBytes() < 1024u * 1024u);
    // Fetch an on-demand streamed bitmap from SHARED.DPC.
    {
        uint32_t fetchedStreamed = 0u;
        for (uint32_t i = 0u; i < sharedIdx->objectCount() && fetchedStreamed < 5u; i += 200u)
        {
            DpcBitmap bm;
            if (sharedOnlyCat.FetchBitmapByLinkId(sharedIdx->streamedLinkIds[i], &bm))
            {
                CHECK(bm.headerLoaded && bm.bodyLoaded && bm.width > 0 && bm.height > 0 && !bm.pixels.empty());
                ++fetchedStreamed;
            }
        }
        CHECK(fetchedStreamed == 5u);
    }
    printf("  SHARED.DPC catalog: %u bitmaps, %u mats, %u anims, %u MatObj groups, estRAM=%zu KB\n",
           sharedOnlyCat.bitmapCount(), sharedOnlyCat.materialCount(), sharedOnlyCat.materialAnimCount(),
           sharedOnlyCat.materialObjGroupCount(), sharedOnlyCat.estimatedMemoryBytes() / 1024u);

    // 4. Cross-archive texture linking on USA1_CR1_57AD4EF1.DPC and USA1_HUB_SALTLAKE_37923066.DPC
    //    against USA1.DPC + SHARED.DPC + GLOBAL.DPC (100% of external textureLinkIds resolved!).
    SharedArchiveCatalog fullCat;
    CHECK(fullCat.AddArchive(usa1Path.c_str()));
    CHECK(fullCat.AddArchive(sharedPath.c_str()));
    CHECK(fullCat.AddArchive(globalPath.c_str()));

    const char* kCrossTargets[] = {
        "WORLD/USA1_CR1_57AD4EF1.DPC",
        "WORLD/USA1_HUB_SALTLAKE_37923066.DPC",
        "WORLD/USA1_REGION_HUB_SALTLAKE_37923066.DPC",
    };
    for (const char* rel : kCrossTargets)
    {
        const std::string subPath = std::string(gameDir) + "/" + rel;
        DpcScene sc;
        CHECK(LoadDpcSceneFromFile(subPath.c_str(), &sc));

        // Count external texture refs before backfill.
        std::unordered_set<uint32_t> extMissing;
        for (size_t mi = 0u; mi < sc.materials.size(); ++mi)
        {
            for (int s = 0; s < 8; ++s)
            {
                const uint32_t tid = sc.materials[mi].textureLinkIds[s];
                if (tid == 0u)
                    continue;
                const DpcBitmap* existing = sc.FindBitmap(tid);
                if (!existing || !existing->bodyLoaded || existing->pixels.empty())
                    extMissing.insert(tid);
            }
        }

        uint32_t resolved = 0u, fetchedBytes = 0u;
        fullCat.BackfillMissingSceneBitmaps(&sc, 0xFFFFFFFFu, 32u * 1024u * 1024u, &resolved, &fetchedBytes);
        CHECK(resolved == extMissing.size());

        // Verify 100% of material textureLinkIds now exist with valid pixel bodies.
        uint32_t stillMissing = 0u;
        for (size_t mi = 0u; mi < sc.materials.size(); ++mi)
        {
            for (int s = 0; s < 8; ++s)
            {
                const uint32_t tid = sc.materials[mi].textureLinkIds[s];
                if (tid == 0u)
                    continue;
                const DpcBitmap* bm = sc.FindBitmap(tid);
                if (!bm || !bm->bodyLoaded || bm->pixels.empty())
                    ++stillMissing;
            }
        }
        CHECK(stillMissing == 0u);
        printf("  Cross-archive %s: resolved %u/%zu external textures (%u KB)\n",
               rel, resolved, extMissing.size(), fetchedBytes / 1024u);
    }

    // 5. Usa1SectorStreamer simulated drive from Salt Lake Hub -> Boysen Canyon -> CR1!
    Usa1StreamBudget budget;
    budget.maxResidentMeshBytes = 512u * 1024u;      // Tight 512 KiB mesh cap to prove LRU eviction!
    budget.maxResidentBitmapBytes = 1024u * 1024u;   // Tight 1 MiB bitmap cap to prove LRU eviction!
    budget.seadCellRadius = 1;

    Usa1SectorStreamer streamer;
    CHECK(streamer.Open(usa1Path.c_str(), worldDir.c_str(), &sharedOnlyCat, &budget));
    CHECK(streamer.IsOpen());
    CHECK(streamer.streamIndex().objectCount() == 3410u);
    CHECK(streamer.worldRefs().size() == 90u);
    // The sign at a vista point has a second clip, but it is not scenery that falls although clone.tsc gives it that class
    // Of what has a clip only flags stand still from afar.
    for (const char* name : {"DRAPEAU_SKIN", "CHECKPOINT_FLAG_LEFT", "CHECKPOINT_FLAG_RIGHT", "CHECKPOINT_FLAG_LEFT02", "CHECKPOINT_FLAG_RIGHT02"})
    {
        const WorldSkinRig* const flag = streamer.FindSkinRig(streamer.FindLodByName(name));
        CHECK(flag && flag->flag);
    }
    for (const uint32_t lod : {0x7D191EA0u, 0x7E787C5Cu}) // the vultures, the wind wheel at farm houses
        CHECK(streamer.FindSkinRig(lod) && !streamer.FindSkinRig(lod)->flag);
    const WorldSkinRig* const sign = streamer.FindSkinRig(streamer.FindLodByName("IT_DISCOVERY"));
    CHECK(sign && !sign->falls && !sign->second.tracks.empty() && std::fabs(sign->second.duration - 1.33f) < 0.01f);
    const WorldSkinRig* const tower = streamer.FindSkinRig(streamer.FindLodByName("FIRETOWER_FOUDRE"));
    CHECK(tower && tower->falls && !tower->second.tracks.empty());
    CHECK(streamer.displaySead().valid() && streamer.displaySead().activeEntryCount == 1305u);
    CHECK(streamer.collideSead().valid() && streamer.collideSead().activeEntryCount == 3668u);

    // Verify 100% of DisplaySEAD active nodeLinkIds resolve against USA1.DPC's Node_Z table!
    uint32_t seadResolvedNodes = 0u;
    for (size_t i = 0u; i < streamer.displaySead().entries.size(); ++i)
    {
        const SeadEntryDisk& e = streamer.displaySead().entries[i];
        if (e.nodeLinkId != 0u && e.cellIndex >= 0)
        {
            if (streamer.FindNode(e.nodeLinkId) != nullptr)
                ++seadResolvedNodes;
        }
    }
    CHECK(seadResolvedNodes == 1305u);

    struct Waypoint
    {
        const char* name;
        float x;
        float z;
    };
    const Waypoint kDrive[] = {
        {"SaltLakeHub",    50824.1f, -55384.3f},
        {"SaltLakeEast",   51336.1f, -55384.3f},
        {"BoysenCanyon",   46038.2f,  -6096.6f},
        {"CR1_Start",     -52719.6f, -29294.8f},
        {"CR1_Mid",       -52440.4f, -29373.1f},
        {"NorthLandmark",  23764.2f,  61744.0f},
        {"CentralZone",     6356.2f,  33584.0f},
        {"CR31_NorthEast", 53835.2f,  55103.8f},
        {"SaltLakeReturn", 50824.1f, -55384.3f},
    };

    int32_t prevTileX = 0x7FFFFFFF;
    int32_t prevTileZ = 0x7FFFFFFF;
    uint32_t tileTransitions = 0u;
    uint32_t maxSubArchivesSeen = 0u;

    for (const Waypoint& wp : kDrive)
    {
        CHECK(streamer.UpdateAtPosition(wp.x, wp.z));
        const Usa1StreamTelemetry& t = streamer.telemetry();
        if (t.currentTileX != prevTileX || t.currentTileZ != prevTileZ)
        {
            ++tileTransitions;
            prevTileX = t.currentTileX;
            prevTileZ = t.currentTileZ;
        }
        if (t.loadedSubArchives > maxSubArchivesSeen)
            maxSubArchivesSeen = t.loadedSubArchives;

        // Strict memory cap invariants at EVERY step!
        CHECK(t.residentMeshBytes <= budget.maxResidentMeshBytes);
        CHECK(t.residentBitmapBytes <= budget.maxResidentBitmapBytes);
        CHECK(t.loadedSubArchives <= kMaxRegionArchives); // no race runs
        CHECK(t.residentStreamBytes == t.residentMeshBytes + t.residentBitmapBytes);

        printf("  Drive @ %-15s tile=(%d,%d) seadNodes=%u wr=%u subArcs=%u meshes=%u(%uKB) bms=%u(%uKB) evict(m=%u,b=%u,s=%u)\n",
               wp.name, t.currentTileX, t.currentTileZ, t.activeSeadNodes, t.activeWorldRefs,
               t.loadedSubArchives, t.streamedMeshesLoaded, t.residentMeshBytes / 1024u,
               t.streamedBitmapsLoaded, t.residentBitmapBytes / 1024u,
               t.evictedMeshes, t.evictedBitmaps, t.evictedSubArchives);
    }

    const Usa1StreamTelemetry& finalT = streamer.telemetry();
    CHECK(tileTransitions >= 5u);
    CHECK(finalT.totalStreamedMeshLoads > 0u);
    CHECK(finalT.totalStreamedBitmapLoads > 0u);
    CHECK(finalT.totalSubArchiveLoads >= 3u);
    CHECK(maxSubArchivesSeen >= 1u && maxSubArchivesSeen <= kMaxRegionArchives);
    CHECK(finalT.evictedCount > 0u);
    CHECK(finalT.evictedMeshes > 0u);
    CHECK(finalT.evictedBitmaps > 0u);
    CHECK(finalT.evictedSubArchives > 0u);
    CHECK(finalT.backfilledSubArchiveTextures > 0u);

    streamer.Close();
    CHECK(!streamer.IsOpen());

    // 6. Stage R1b: Extract all 19 retail USA1 Hub `START1` Camp Spawns & verify 100% slot-0 diffuse
    //    texture resolution + companion USA1_HUB_* merge on Boysen Canyon & Yellowstone / Offshore Shack!
    {
        std::vector<Usa1HubCampSpawn> hubSpawns;
        const uint32_t hubCount = ExtractUsa1HubCampSpawnsFromFile(usa1Path.c_str(), &hubSpawns);
        CHECK(hubCount == 19u && hubSpawns.size() == 19u);

        const uint32_t kYellowstoneCrc  = DpcNameId("YELLOWSTONE");
        const uint32_t kBoysenCanyonCrc = DpcNameId("BOYSEN CANYON");
        const Usa1HubCampSpawn* yellowstoneSpawn = nullptr;
        const Usa1HubCampSpawn* boysenSpawn      = nullptr;
        std::unordered_set<uint32_t> uniqueHubCrcs;

        for (size_t hi = 0u; hi < hubSpawns.size(); ++hi)
        {
            const Usa1HubCampSpawn& hs = hubSpawns[hi];
            CHECK(!hs.hubName.empty() && hs.hubNameCrc != 0u);
            CHECK(isfinite(hs.startPos.x) && isfinite(hs.startPos.y) && isfinite(hs.startPos.z));
            CHECK(isfinite(hs.startYawRad));
            CHECK(hs.hasCamera);
            uniqueHubCrcs.insert(hs.hubNameCrc);
            if (hs.hubNameCrc == kYellowstoneCrc)
                yellowstoneSpawn = &hs;
            else if (hs.hubNameCrc == kBoysenCanyonCrc)
                boysenSpawn = &hs;
        }
        CHECK(uniqueHubCrcs.size() == 19u);
        CHECK(yellowstoneSpawn != nullptr && boysenSpawn != nullptr);
        if (yellowstoneSpawn)
        {
            // Offshore Shack / YellowStone START1 at ~(-51232, 753, -30272)
            CHECK(fabsf(yellowstoneSpawn->startPos.x - (-51232.0f)) < 5.0f &&
                  fabsf(yellowstoneSpawn->startPos.y - 753.2f) < 5.0f &&
                  fabsf(yellowstoneSpawn->startPos.z - (-30271.9f)) < 5.0f);
            printf("  Hub START1 [YellowStone / Offshore Shack]: pos=(%.1f, %.1f, %.1f) yaw=%.3f cam=(%.1f, %.1f, %.1f)\n",
                   yellowstoneSpawn->startPos.x, yellowstoneSpawn->startPos.y, yellowstoneSpawn->startPos.z,
                   yellowstoneSpawn->startYawRad,
                   yellowstoneSpawn->cameraPos.x, yellowstoneSpawn->cameraPos.y, yellowstoneSpawn->cameraPos.z);
        }
        if (boysenSpawn)
        {
            // Boysen Canyon START1 at ~(45899, 1154, -6271)
            CHECK(fabsf(boysenSpawn->startPos.x - 45898.7f) < 5.0f &&
                  fabsf(boysenSpawn->startPos.y - 1153.6f) < 10.0f &&
                  fabsf(boysenSpawn->startPos.z - (-6271.0f)) < 5.0f);
            printf("  Hub START1 [Boysen Canyon]: pos=(%.1f, %.1f, %.1f) yaw=%.3f cam=(%.1f, %.1f, %.1f)\n",
                   boysenSpawn->startPos.x, boysenSpawn->startPos.y, boysenSpawn->startPos.z,
                   boysenSpawn->startYawRad,
                   boysenSpawn->cameraPos.x, boysenSpawn->cameraPos.y, boysenSpawn->cameraPos.z);
        }

        // Verify default Usa1StreamBudget (maxSubArchiveBitmapBytes = 10 MiB post-trim) + two-pass diffuse
        // priority & immediate mip-trimming resolves 100% of slot-0 diffuse bitmaps (0 dropped!) on both
        // Boysen Canyon and Yellowstone / Offshore Shack, while merging companion USA1_HUB_* props without overlap!
        Usa1StreamBudget defaultHubBudget;
        CHECK(defaultHubBudget.maxSubArchiveBitmapBytes == 10u * 1024u * 1024u);

        Usa1SectorStreamer hubStreamer;
        CHECK(hubStreamer.Open(usa1Path.c_str(), worldDir.c_str(), &fullCat, &defaultHubBudget));

        struct HubAuditTarget
        {
            const char* label;
            const char* substr;
            float x;
            float z;
            uint32_t minDiffuseCount;
        };
        const HubAuditTarget kHubTargets[2] = {
            {"BoysenCanyon", "BOYSENCANYON",
             boysenSpawn ? boysenSpawn->startPos.x : 45898.7f,
             boysenSpawn ? boysenSpawn->startPos.z : -6271.0f,
             69u},
            {"Yellowstone_OffshoreShack", "YELLOWSTONE",
             yellowstoneSpawn ? yellowstoneSpawn->startPos.x : -51232.0f,
             yellowstoneSpawn ? yellowstoneSpawn->startPos.z : -30271.9f,
             118u},
        };

        // Which textures have no holes is known without their pixels (the upload takes them), also after the archive went
        // and came back, and the same in every archive that shares the texture.
        std::map<uint32_t, bool> solidOf;
        uint32_t withHoles = 0u, withoutHoles = 0u, seenAgain = 0u, archivesGone = 0u;
        std::vector<uint32_t> firstArchives;
        for (const int ti : {0, 1, 0})
        {
            CHECK(hubStreamer.UpdateAtPosition(kHubTargets[ti].x, kHubTargets[ti].z));
            for (const uint32_t link : firstArchives)
                archivesGone += ti == 1 && !hubStreamer.FindLoadedSubArchive(link);
            for (const uint32_t wi : hubStreamer.activeWorldRefIndices())
            {
                const uint32_t link = hubStreamer.worldRefs()[wi].linkId;
                const StreamedSubArchive* sa = hubStreamer.FindLoadedSubArchive(link);
                CHECK(sa != nullptr);
                if (solidOf.empty() || firstArchives.empty())
                    firstArchives.push_back(link);
                for (const DpcBitmap& loaded : sa ? sa->geomScene.bitmaps : std::vector<DpcBitmap>())
                {
                    if (loaded.pixels.empty())
                        continue;
                    DpcBitmap taken = loaded;
                    taken.pixels.clear();
                    const bool solid = BitmapIsSolid(loaded);
                    CHECK(BitmapIsSolid(taken) == solid);
                    const auto known = solidOf.emplace(loaded.linkId, solid);
                    seenAgain += !known.second;
                    CHECK(known.first->second == solid);
                    ++(solid ? withoutHoles : withHoles);
                }
            }
        }
        CHECK(withHoles > 0u && withoutHoles > 0u && seenAgain > 0u && archivesGone > 0u);
        printf("  solid notes: %u without holes, %u with holes, %u seen again, %u archives gone in between\n", withoutHoles,
               withHoles, seenAgain, archivesGone);

        for (int ti = 0; ti < 2; ++ti)
        {
            const HubAuditTarget& tgt = kHubTargets[ti];
            CHECK(hubStreamer.UpdateAtPosition(tgt.x, tgt.z));

            const StreamedSubArchive* matchedSub = nullptr;
            for (size_t ai = 0u; ai < hubStreamer.activeWorldRefIndices().size(); ++ai)
            {
                const uint32_t wrIdx = hubStreamer.activeWorldRefIndices()[ai];
                if (wrIdx >= hubStreamer.worldRefs().size())
                    continue;
                const StreamedSubArchive* sa =
                    hubStreamer.FindLoadedSubArchive(hubStreamer.worldRefs()[wrIdx].linkId);
                if (sa && sa->archivePath.find(tgt.substr) != std::string::npos)
                {
                    matchedSub = sa;
                    break;
                }
            }
            CHECK(matchedSub != nullptr);
            if (!matchedSub)
                continue;

            // Verify companion USA1_HUB_* camp props merged cleanly without duplicate Node_Z linkId overlap.
            CHECK(!matchedSub->companionArchivePath.empty() && matchedSub->mergedCompanionNodes > 0u);
            std::unordered_set<uint32_t> seenNodeLinks;
            uint32_t dupNodeLinks = 0u;
            for (size_t ni = 0u; ni < matchedSub->worldScene.nodes.size(); ++ni)
            {
                const uint32_t nlid = matchedSub->worldScene.nodes[ni].linkId;
                if (nlid != 0u && !seenNodeLinks.insert(nlid).second)
                    ++dupNodeLinks;
            }
            CHECK(dupNodeLinks == 0u);

            // Count distinct slot-0 diffuse textureLinkIds across ALL materials referenced in matchedSub->geomScene,
            // and verify 100% of them resolved with loaded pixel bodies trimmed to <= 256x256!
            std::unordered_set<uint32_t> slot0DiffuseIds;
            for (size_t mi = 0u; mi < matchedSub->geomScene.materials.size(); ++mi)
            {
                const uint32_t t0 = matchedSub->geomScene.materials[mi].textureLinkIds[0];
                if (t0 != 0u)
                    slot0DiffuseIds.insert(t0);
            }

            uint32_t resolvedDiffuse = 0u;
            uint32_t oversizedDiffuse = 0u, largeMore = 0u;
            for (uint32_t t0 : slot0DiffuseIds)
            {
                const DpcBitmap* bm = matchedSub->geomScene.FindBitmap(t0);
                if (bm && bm->bodyLoaded && !bm->pixels.empty())
                {
                    ++resolvedDiffuse;
                    // Only the maps of large objects may keep 512 (bigtex).
                    const std::vector<uint32_t>& large = matchedSub->largeTextures;
                    const bool isLarge = std::find(large.begin(), large.end(), t0) != large.end();
                    const int most = isLarge ? kLargeTextureDim : 256;
                    if (bm->kind == 0u && bm->mipsMinusOne > 0u && (bm->width > most || bm->height > most))
                        ++oversizedDiffuse;
                    largeMore += isLarge ? static_cast<uint32_t>(bm->pixels.size() * 3u / 4u) : 0u;
                }
            }

            uint32_t totalSubBmpBytes = 0u;
            for (size_t bi = 0u; bi < matchedSub->geomScene.bitmaps.size(); ++bi)
                totalSubBmpBytes += static_cast<uint32_t>(matchedSub->geomScene.bitmaps[bi].pixels.size());

            printf("  Hub Audit [%s]: nodes=%zu (+%u companion) slot0Diffuse=%u/%zu (oversized=%u) postTrimBmps=%zu (%u KB <= %u KB)\n",
                   tgt.label, matchedSub->worldScene.nodes.size(), matchedSub->mergedCompanionNodes,
                   resolvedDiffuse, slot0DiffuseIds.size(), oversizedDiffuse,
                   matchedSub->geomScene.bitmaps.size(), totalSubBmpBytes / 1024u,
                   defaultHubBudget.maxSubArchiveBitmapBytes / 1024u);

            CHECK(slot0DiffuseIds.size() >= tgt.minDiffuseCount);
            CHECK(resolvedDiffuse == slot0DiffuseIds.size());
            CHECK(oversizedDiffuse == 0u);
            CHECK(largeMore <= kLargeTextureBytes);
            CHECK(totalSubBmpBytes <= defaultHubBudget.maxSubArchiveBitmapBytes);
        }

        hubStreamer.Close();
    }

    // 7. Stage R2b: Stream retail CarcasseLivery_DYN00..08, the nine parts of the wreck, from USA1.DPC
    //    via StreamIndex_Z + SharedArchiveCatalog materials (< 512 KiB total!).
    {
        LiveryWreckMeshBank wreckBank;
        CHECK(LoadLiveryWreckMeshBank(usa1Path.c_str(), &fullCat, &wreckBank, kMaxLiveryWreckBankBytes));
        CHECK(wreckBank.loaded && !wreckBank.usedProceduralFallback);
        CHECK(wreckBank.scene.meshes.size() == kLiveryWreckMeshLinkIdCount);
        CHECK(wreckBank.scene.meshes[0].linkId == kLiveryWreckMeshLinkIds[0]); // the body is drawn at any distance
        // A car of about 6 m by 3 m that stands on the ground
        CHECK(wreckBank.lo.x < -2.4f && wreckBank.hi.x > 2.4f && wreckBank.hi.x - wreckBank.lo.x < 7.0f);
        CHECK(wreckBank.lo.z < -1.0f && wreckBank.hi.z > 1.5f && wreckBank.hi.z - wreckBank.lo.z < 3.5f);
        CHECK(wreckBank.lo.y > -0.3f && wreckBank.hi.y > 1.5f && wreckBank.hi.y < 2.5f);
        CHECK(wreckBank.totalBytes > 0u && wreckBank.totalBytes <= kMaxLiveryWreckBankBytes);
        for (size_t mi = 0u; mi < wreckBank.scene.meshes.size(); ++mi)
        {
            const DpcMesh& m = wreckBank.scene.meshes[mi];
            CHECK(!m.vbs.empty() && !m.groups.empty() && m.bodyLoaded);
        }
        printf("  Stage R2b Retail CarcasseLivery_DYN bank: %.2f %.2f %.2f .. %.2f %.2f %.2f meshes=%zu mats=%zu bmps=%zu total=%u KB (<= 512 KB)\n",
               wreckBank.lo.x, wreckBank.lo.y, wreckBank.lo.z, wreckBank.hi.x, wreckBank.hi.y, wreckBank.hi.z,
               wreckBank.scene.meshes.size(), wreckBank.scene.materials.size(),
               wreckBank.scene.bitmaps.size(), wreckBank.totalBytes / 1024u);
    }
}

static void TestWorldRefSelection()
{
    CHECK(RaceThatStreams("CONDITION_OBJECT\nSTREAM_M_TELEPORT CR11-Foo\nUNSTREAM_M_END CR11-Foo") == 11);
    CHECK(RaceThatStreams("CONDITION_OBJECT\nUNHIDE_M_RUNNING CR11-Foo") == 0);
    CHECK(RaceThatStreams("STREAM_M_TELEPORT CR11-Foo") == 0 && RaceThatStreams("") == 0);

    std::vector<WorldRefDesc> refs(5);
    const float x[5] = {0.0f, 3000.0f, 9000.0f, 50000.0f, 0.0f};
    for (size_t i = 0u; i < refs.size(); ++i)
    {
        refs[i].archiveBasename = "A";
        refs[i].centerX = x[i];
        refs[i].objectFlags = i < 3u ? kWorldRefRegion : 0u;
    }
    refs[3].streamedInRace = 7;
    refs[4].archiveBasename.clear(); // a reference without archive
    typedef std::vector<uint32_t> Ids;
    WorldRefSelection s = SelectWorldRefs(refs, 1000.0f, 0.0f, -1);
    CHECK((s.keep == Ids{0u, 1u}) && (s.load == Ids{0u, 1u}));
    s = SelectWorldRefs(refs, 5500.0f, 0.0f, -1); // the nearest two: 1 (2500 m) and 2 (3500 m)
    CHECK((s.keep == Ids{1u, 2u}) && (s.load == Ids{1u, 2u}));
    s = SelectWorldRefs(refs, 20000.0f, 0.0f, -1); // too far to load, but what is loaded stays
    CHECK((s.keep == Ids{2u, 1u}) && s.load.empty());
    s = SelectWorldRefs(refs, 20000.0f, 0.0f, -1, true); // after a jump it goes
    CHECK(s.keep.empty() && s.load.empty());
    s = SelectWorldRefs(refs, 5500.0f, 0.0f, -1, true); // what is near stays: 3500 m and 2500 m
    CHECK((s.keep == Ids{1u, 2u}) && (s.load == Ids{1u, 2u}));
    for (float at = -9000.0f; at <= 60000.0f; at += 250.0f) // nothing goes at a jump that the next picture there asks for again
        for (const int32_t race : {-1, 7})
        {
            const WorldRefSelection there = SelectWorldRefs(refs, at, 0.0f, race, true), next = SelectWorldRefs(refs, at, 0.0f, race);
            CHECK(there.load == next.load && there.keep == there.load);
        }
    s = SelectWorldRefs(refs, 20000.0f, 0.0f, 7); // a race archive is there wherever the player is
    CHECK((s.keep == Ids{3u, 2u, 1u}) && (s.load == Ids{3u}));
}

// Streams the camps, the race archives and a grid over the land and looks for everything the game data has there.
static void TestMapCoverage()
{
    char gameDir[1024];
    if (!FindRetailGameDir(gameDir, sizeof(gameDir)))
        return;
    const std::string root = gameDir;
    SharedArchiveCatalog cat;
    CHECK(cat.AddArchive((root + "/DATAS/SHARED.DPC").c_str()) && cat.AddArchive((root + "/WORLD/GLOBAL.DPC").c_str()));
    Usa1StreamBudget budget; // that of samples/fuel_ingame
    budget.maxResidentMeshBytes = 8u << 20;
    budget.maxResidentBitmapBytes = 8u << 20;
    Usa1SectorStreamer s;
    CHECK(s.Open((root + "/WORLD/USA1.DPC").c_str(), (root + "/WORLD").c_str(), &cat, &budget));

    struct Place
    {
        float x, z;
        int32_t race;
    };
    std::vector<Place> places;
    std::vector<Usa1HubCampSpawn> hubs;
    CHECK(ExtractUsa1HubCampSpawnsFromFile((root + "/WORLD/USA1.DPC").c_str(), &hubs) == 19u);
    for (const Usa1HubCampSpawn& h : hubs)
        places.push_back({h.startPos.x, h.startPos.z, -1});
    uint32_t regions = 0u, races = 0u;
    for (const WorldRefDesc& w : s.worldRefs())
    {
        if (w.archiveBasename.empty())
            continue;
        const bool region = (w.objectFlags & kWorldRefRegion) != 0u;
        CHECK(region == (w.archiveBasename.find("USA1_REGION_") == 0u));
        regions += region ? 1u : 0u;
        races += w.streamedInRace > 0 ? 1u : 0u;
        // The number in the file name is not always the race.
        if (w.archiveBasename.find("USA1_CR13_F08CE022") == 0u)
            CHECK(w.streamedInRace == 11);
        if (w.archiveBasename.find("USA1_CR16_77D44FEB") == 0u)
            CHECK(w.streamedInRace == 67);
        if (w.archiveBasename.find("USA1_RESETCOURSE") == 0u)
            CHECK(w.streamedInRace == 45);
        places.push_back({w.centerX, w.centerZ, w.streamedInRace > 0 ? w.streamedInRace : -1});
    }
    std::unordered_set<uint32_t> inSead;
    for (const SeadEntryDisk& e : s.displaySead().entries)
        if (e.nodeLinkId != 0u && e.cellIndex >= 0)
            inSead.insert(e.nodeLinkId);
    uint32_t farNodes = 0u;
    std::unordered_set<uint32_t> grid;
    for (const WorldNode& n : s.nodes())
    {
        if ((n.flags & kNodeFarVisible) && (n.flags & kNodeNotInDisplaySead) && n.objectLinkId != 0u)
            ++farNodes;
        const float x = n.worldMatrix.m[12], z = n.worldMatrix.m[14];
        const uint32_t cell = static_cast<uint32_t>((x + 80000.0f) / 10000.0f) * 100u +
                              static_cast<uint32_t>((z + 80000.0f) / 10000.0f);
        if (inSead.count(n.linkId) && grid.insert(cell).second)
            places.push_back({x + 30.0f, z + 30.0f, -1});
    }
    CHECK(farNodes == 113u);

    uint32_t nodesMissing = 0u, meshesMissing = 0u, archivesMissing = 0u, nodesSeen = 0u, archivesSeen = 0u, maxKiB = 0u;
    for (const Place& p : places)
    {
        s.SetActiveCareerRaceNumber(p.race);
        for (int i = 0; i < 4; ++i)
            CHECK(s.UpdateAtPosition(p.x, p.z));
        const std::unordered_set<uint32_t> active(s.activeSeadNodeIds().begin(), s.activeSeadNodeIds().end());
        for (const WorldNode& n : s.nodes())
        {
            if (!inSead.count(n.linkId) || !NodeIsShown(n.shownInRace, p.race) ||
                hypotf(n.worldMatrix.m[12] - p.x, n.worldMatrix.m[14] - p.z) > kObjectViewDistance)
                continue;
            uint32_t index = 0u;
            ++nodesSeen;
            nodesMissing += active.count(n.linkId) ? 0u : 1u;
            if (n.objectLinkId != 0u && s.streamIndex().FindObjectIndex(n.objectLinkId, &index) && !s.FindLoadedMesh(n.objectLinkId))
                ++meshesMissing;
        }
        std::vector<std::pair<float, const WorldRefDesc*>> want;
        for (const WorldRefDesc& w : s.worldRefs())
            if (w.archiveBasename.find("USA1_REGION_") == 0u)
                want.push_back({hypotf(w.centerX - p.x, w.centerZ - p.z), &w});
        std::sort(want.begin(), want.end());
        want.resize(2);
        for (const WorldRefDesc& w : s.worldRefs())
            if (p.race > 0 && w.streamedInRace == p.race)
                want.push_back({0.0f, &w});
        for (const auto& w : want)
        {
            if (w.first > 5000.0f)
                continue;
            ++archivesSeen;
            const StreamedSubArchive* sub = s.FindLoadedSubArchive(w.second->linkId);
            archivesMissing += (sub && !sub->worldScene.nodes.empty()) ? 0u : 1u;
        }
        maxKiB = std::max(maxKiB, s.telemetry().residentSubArchiveBytes / 1024u);
    }
    printf("  Map coverage: %zu places (%u regions, %u race archives), %u nodes, %u archives; missing %u nodes, %u meshes, "
           "%u archives; largest archives %u KiB\n",
           places.size(), regions, races, nodesSeen, archivesSeen, nodesMissing, meshesMissing, archivesMissing, maxKiB);
    CHECK(nodesMissing == 0u && meshesMissing == 0u && archivesMissing == 0u);
}

static void TestStageR2bSyntheticLiveryWrecks()
{
    // Procedural fallback when USA1.DPC is unavailable.
    LiveryWreckMeshBank fallbackBank;
    CHECK(LoadLiveryWreckMeshBank(nullptr, nullptr, &fallbackBank));
    CHECK(fallbackBank.loaded && fallbackBank.usedProceduralFallback);
    CHECK(fallbackBank.scene.meshes.size() == 1u && !fallbackBank.scene.materials.empty());
    CHECK(fallbackBank.totalBytes > 0u && fallbackBank.totalBytes < 64u * 1024u);

    printf("  Stage R2b Synthetic Livery Wreck fallback (%u B) ok\n", fallbackBank.totalBytes);
}

// The next list of the placed parts takes over what the parts of the same id showed: the same with an order as with a map.
static void TestPlacedPartsTakeOver()
{
    printf("[Test] Placed parts: take-over without the heap\n");
    using List = Usa1SectorStreamer::PlacedList;
    uint32_t random = 12345u;
    const auto next = [&random](uint32_t below) {
        random = random * 1664525u + 1013904223u;
        return (random >> 8) % below;
    };
    Usa1SectorStreamer merged, mapped;
    uint32_t carried = 0u, twice = 0u;
    unsigned long mapCalls = 0u;
    for (int round = 0; round < 200; ++round)
    {
        // Few ids, so many are there twice; round 0 and some later ones are empty.
        List a;
        const uint32_t count = round % 17 == 0 ? 0u : next(400u), ids = 1u + next(600u);
        std::unordered_set<uint32_t> seen;
        for (uint32_t i = 0u; i < count; ++i)
        {
            a.draws.emplace_back();
            auto& draw = a.draws.back();
            draw.nodeLinkId = next(ids) * 0x9E3779B1u; // also above 2^31
            twice += seen.insert(draw.nodeLinkId).second ? 0u : 1u;
            draw.node = i;
            // As if it had been drawn already: the next list must get it, and without a predecessor it must stay.
            draw.currentPart = static_cast<int16_t>(next(5u));
            draw.clipClock.clipTime = static_cast<float>(next(1000u));
            draw.clipClock.lastWorldTime = static_cast<float>(round);
        }
        Usa1SectorStreamer::OrderPlacedParts(&a);
        CHECK(a.order.size() == a.draws.size());
        List b = a;
        tune::Set("takemerge", 1, false);
        unsigned long before = g_heapCalls;
        merged.SetPlacedParts(&a);
        CHECK(g_heapCalls == before);
        tune::Set("takemerge", 0, false);
        before = g_heapCalls;
        mapped.SetPlacedParts(&b);
        mapCalls += g_heapCalls - before;
        // What was taken over comes back with the next swap: read it and put it in again.
        List none, noneToo;
        tune::Set("takemerge", 1, false);
        merged.SetPlacedParts(&none);
        mapped.SetPlacedParts(&noneToo);
        CHECK(none.draws.size() == count && noneToo.draws.size() == count);
        bool same = true;
        for (size_t i = 0u; i < none.draws.size() && i < noneToo.draws.size(); ++i)
        {
            const auto &x = none.draws[i], &y = noneToo.draws[i];
            same = same && x.nodeLinkId == y.nodeLinkId && x.node == i && y.node == i && x.currentPart == y.currentPart &&
                   x.clipClock.clipTime == y.clipClock.clipTime && x.clipClock.lastWorldTime == y.clipClock.lastWorldTime;
            carried += x.clipClock.lastWorldTime != static_cast<float>(round) ? 1u : 0u;
        }
        CHECK(same);
        CHECK(none.order.size() == count);
        merged.SetPlacedParts(&none); // the lists before are empty: nothing changes
        mapped.SetPlacedParts(&noneToo);
    }
    CHECK(carried > 1000u);
    CHECK(twice > 1000u);
    CHECK(mapCalls > 1000u); // the counter counts
}

// Driving up to every camp and away again: with a reader of its own an archive is there in the same step (the host runs the job at
// once) and holds the same as when the game thread reads it.
static void TestArchivesReadBeside()
{
    char gameDir[1024];
    if (!FindRetailGameDir(gameDir, sizeof(gameDir)))
        return;
    printf("[Test] Archives read beside the game\n");
    const std::string root = gameDir;
    SharedArchiveCatalog cat;
    CHECK(cat.AddArchive((root + "/DATAS/SHARED.DPC").c_str()) && cat.AddArchive((root + "/WORLD/GLOBAL.DPC").c_str()));
    Usa1StreamBudget budget; // that of samples/fuel_ingame
    budget.maxResidentMeshBytes = 8u << 20;
    budget.maxResidentBitmapBytes = 8u << 20;
    budget.maxArchivesPerUpdate = 1u;
    Usa1SectorStreamer beside, before;
    for (Usa1SectorStreamer* s : {&beside, &before})
        CHECK(s->Open((root + "/WORLD/USA1.DPC").c_str(), (root + "/WORLD").c_str(), &cat, &budget));
    uint32_t steps = 0u, same = 0u, loaded = 0u;
    uint32_t camps = 0u;
    for (const WorldRefDesc& camp : beside.worldRefs())
    {
        if (camp.archiveBasename.empty() || (camp.objectFlags & kWorldRefRegion) == 0u || camps == 6u)
            continue;
        ++camps;
        // The jump to the first place loads as always; from there on in steps that are no jumps.
        for (float x = -6500.0f; x <= 6500.0f; x += 250.0f)
        {
            tune::Set("archahead", 1, false);
            CHECK(beside.UpdateAtPosition(camp.centerX + x, camp.centerZ));
            tune::Set("archahead", 0, false);
            CHECK(before.UpdateAtPosition(camp.centerX + x, camp.centerZ));
            bool equal = beside.activeWorldRefIndices() == before.activeWorldRefIndices();
            for (const uint32_t i : before.activeWorldRefIndices())
            {
                const StreamedSubArchive* const a = beside.FindLoadedSubArchive(beside.worldRefs()[i].linkId);
                const StreamedSubArchive* const b = before.FindLoadedSubArchive(before.worldRefs()[i].linkId);
                equal = equal && a && b && a->archivePath == b->archivePath && a->companionArchivePath == b->companionArchivePath &&
                        a->worldScene.nodes.size() == b->worldScene.nodes.size() && a->geomScene.lods.size() == b->geomScene.lods.size() &&
                        a->geomScene.meshes.size() == b->geomScene.meshes.size() &&
                        a->geomScene.materials.size() == b->geomScene.materials.size() &&
                        a->geomScene.bitmaps.size() == b->geomScene.bitmaps.size() && a->estimatedBytes == b->estimatedBytes &&
                        a->backfilledTextures == b->backfilledTextures && a->particleNodes == b->particleNodes;
                ++loaded;
            }
            same += equal ? 1u : 0u;
            ++steps;
        }
    }
    CHECK(same == steps && steps > 100u && loaded > 0u);
    CHECK(before.telemetry().subArchivesReadBeside == 0u);
    CHECK(beside.telemetry().subArchivesReadBeside >= 3u);
    CHECK(beside.telemetry().totalSubArchiveLoads == before.telemetry().totalSubArchiveLoads);
    printf("  %u camps, %u of %u steps the same, %u archives loaded, %u of them beside\n", camps, same, steps,
           beside.telemetry().totalSubArchiveLoads, beside.telemetry().subArchivesReadBeside);
    tune::Set("archahead", 1, false);
}

static bool SameBitmap(const DpcBitmap& a, const DpcBitmap& b)
{
    return a.linkId == b.linkId && a.kind == b.kind && a.width == b.width && a.height == b.height && a.bodyLoaded == b.bodyLoaded &&
           a.declaredDataSize == b.declaredDataSize && a.mipsMinusOne == b.mipsMinusOne && a.formatCode == b.formatCode &&
           memcmp(a.rawHeader28, b.rawHeader28, sizeof(a.rawHeader28)) == 0 && a.pixels == b.pixels;
}

static bool SameMesh(const DpcMesh& a, const DpcMesh& b)
{
    bool same = a.linkId == b.linkId && a.bodyLoaded == b.bodyLoaded && a.vbs.size() == b.vbs.size() && a.ibs.size() == b.ibs.size() &&
                a.groups.size() == b.groups.size() && a.materialLinkIds == b.materialLinkIds && !a.collision == !b.collision;
    for (size_t i = 0u; same && i < a.vbs.size(); ++i)
        same = a.vbs[i].bytes == b.vbs[i].bytes;
    for (size_t i = 0u; same && i < a.ibs.size(); ++i)
        same = a.ibs[i].indices == b.ibs[i].indices;
    return same && (!a.collision || a.collision->indices == b.collision->indices);
}

// A place is the same whether it is read by one thread and whole, or by three and without the mips that are cut off.
static void TestLoadedTogether()
{
    char gameDir[1024];
    if (!FindRetailGameDir(gameDir, sizeof(gameDir)))
        return;
    printf("[Test] Places read by three threads, textures without their large mips\n");
    const std::string root = gameDir;
    SharedArchiveCatalog cat;
    CHECK(cat.AddArchive((root + "/DATAS/SHARED.DPC").c_str()) && cat.AddArchive((root + "/WORLD/GLOBAL.DPC").c_str()));
    Usa1StreamBudget budget;
    budget.maxResidentMeshBytes = 8u << 20;
    budget.maxResidentBitmapBytes = 8u << 20;
    Usa1SectorStreamer now, before;
    for (Usa1SectorStreamer* s : {&now, &before})
        CHECK(s->Open((root + "/WORLD/USA1.DPC").c_str(), (root + "/WORLD").c_str(), &cat, &budget));
    uint32_t archives = 0u, bitmaps = 0u, meshes = 0u, different = 0u;
    uint32_t kib[2] = {};
    const float places[][2] = {{-51233.1f, -30271.3f}, {40206.0f, -22304.0f}, {-53446.4f, 555.3f}};
    for (const auto& at : places)
    {
        for (const bool fast : {true, false})
        {
            tune::Set("texturetail", fast ? 1 : 0, false);
            tune::Set("loadthreads", fast ? 3 : 1, false);
            const uint32_t since = io_meter::kib.load();
            CHECK((fast ? now : before).UpdateAtPosition(at[0], at[1]));
            kib[fast ? 1 : 0] += io_meter::kib.load() - since;
        }
        CHECK(now.activeWorldRefIndices() == before.activeWorldRefIndices());
        for (const uint32_t i : before.activeWorldRefIndices())
        {
            const StreamedSubArchive* const a = now.FindLoadedSubArchive(now.worldRefs()[i].linkId);
            const StreamedSubArchive* const b = before.FindLoadedSubArchive(before.worldRefs()[i].linkId);
            CHECK(a && b && a->geomScene.bitmaps.size() == b->geomScene.bitmaps.size() && a->geomScene.meshes.size() == b->geomScene.meshes.size());
            if (!a || !b || a->geomScene.bitmaps.size() != b->geomScene.bitmaps.size() || a->geomScene.meshes.size() != b->geomScene.meshes.size())
                continue;
            for (size_t k = 0u; k < b->geomScene.bitmaps.size(); ++k, ++bitmaps)
                different += SameBitmap(a->geomScene.bitmaps[k], b->geomScene.bitmaps[k]) ? 0u : 1u;
            for (size_t k = 0u; k < b->geomScene.meshes.size(); ++k, ++meshes)
                different += SameMesh(a->geomScene.meshes[k], b->geomScene.meshes[k]) ? 0u : 1u;
            ++archives;
        }
        CHECK(now.telemetry().residentMeshBytes == before.telemetry().residentMeshBytes);
        CHECK(now.telemetry().residentBitmapBytes == before.telemetry().residentBitmapBytes);
    }
    CHECK(archives >= 3u && bitmaps > 100u && meshes > 100u && different == 0u);
    CHECK(kib[1] < kib[0] * 4u / 5u);
    printf("  %u archives, %u textures and %u meshes the same but %u; %u KiB read, before %u\n", archives, bitmaps, meshes, different,
           kib[1], kib[0]);
    tune::Set("texturetail", 1, false);
    tune::Set("loadthreads", 3, false);
}

// The maps of the objects from 100 m on, the largest object first, each once; the parts of a Lod_Z count as the object.
static void TestLargeObjectTextures()
{
    WorldScene world;
    DpcScene scene;
    const auto add = [&](uint32_t link, float radius, uint32_t texture) {
        WorldNode node;
        node.objectLinkId = link;
        node.worldBsphereRadius = radius;
        world.nodes.push_back(node);
        DpcMaterial material;
        material.linkId = link + 1000u;
        material.textureLinkIds[0] = texture;
        scene.materials.push_back(material);
        DpcMesh mesh;
        mesh.linkId = link;
        mesh.groups.resize(1u);
        mesh.groups[0].materialLinkId = material.linkId;
        scene.meshes.push_back(mesh);
    };
    add(1u, 99.0f, 11u);
    add(2u, 100.0f, 12u);
    add(3u, 200.0f, 13u);
    add(4u, 150.0f, 13u);
    add(5u, 0.0f, 15u); // only as a part of the Lod_Z below
    DpcLod lod;
    lod.linkId = 6u;
    lod.partLinkIds = {5u};
    scene.lods.push_back(lod);
    WorldNode far;
    far.objectLinkId = 6u;
    far.worldBsphereRadius = 300.0f;
    world.nodes.push_back(far);
    CHECK((LargeObjectTextures(world, scene, 100.0f) == std::vector<uint32_t>{15u, 13u, 12u}));
    CHECK(LargeObjectTextures(world, scene, 400.0f).empty());
}

int main()
{
    printf("=== world_streaming_test ===\n");
    TestLargeObjectTextures();
    TestArchivesReadBeside();
    TestLoadedTogether();
    TestPlacedPartsTakeOver();
    TestSyntheticStreamIndexAndCatalog();
    TestSyntheticSeadAndWorldRef();
    TestStageR1bSyntheticHubSpawns();
    TestStageR2bSyntheticLiveryWrecks();
    TestWorldRefSelection();
    TestMapCoverage();
    TestRetailStreamingAndCrossArchive();
    printf("world_streaming_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails == 0 ? 0 : 1;
}
