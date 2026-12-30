// src/world_streaming.cpp
//
// Portable C++17 Stage E4b streaming subsystem:
//   - +0x720 StreamBigFileLoader_Z / StreamIndex_Z (0x007DA7A0 / 0x006DCBF0 / 0x007D8CA0) O(1) direct-seek loader
//   - Cross-archive SharedArchiveCatalog (DATAS/SHARED.DPC, WORLD/GLOBAL.DPC, WORLD/USA1.DPC, DATAS/VEH.DPC)
//   - World_Z SeadHandle_Z (0x00643740 / 0x006431D0) hashed tile grid + WorldRef_Z (0xAD3B9375, 0x00740910)
//   - Usa1SectorStreamer: continental DisplaySEAD + WorldRef_Z streaming with strict LRU budgets
//   - Under __vita__: GXM external texture patching and zero-leak streamed sector upload / draw / eviction
#include "fuelgx/headlights.h"
#include "fuelgx/world_streaming.h"
#include "fuelgx/solid_check.h"

#include "fuelgx/heap_room.h"
#include "fuelgx/mesh_order.h"
#include "fuelgx/mesh_pieces.h"
#include "fuelgx/io_meter.h"
#include "fuelgx/background_job.h"
#include "fuelgx/car_occlusion.h"
#include "fuelgx/great_walls.h"
#include "fuelgx/card_priority.h"
#include "fuelgx/fit_to_size.h"
#include "fuelgx/side_thread.h"
#include "fuelgx/retail_water.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vista_signs.h"
#include "fuelgx/vita_platform.h"
#include "fuelgx/world_axes.h"
#include "fuelgx/world_terrain.h"

#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <memory>
#include <unordered_set>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>

#include "bitmap_adapt.h"
#include "fuelgx/gxm_textures.h"
#include "gxm_internal.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/upload_meter.h"
#include "fuelgx/upload_pieces.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/retail_light.h"
#else
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace fuelgx
{

namespace
{

constexpr uint32_t kSectorBytes = 2048u;
constexpr uint32_t kFlybyNodeName = 0x410D5E27u; // "F14"
constexpr size_t kHeaderBytes = 0x800u;
constexpr size_t kRecordHeaderBytes = 0x18u;
constexpr size_t kIndexReadAheadBytes = 128u * 1024u;
constexpr uint32_t kMaxBlocks = 64u;
constexpr size_t kMaxSanityArray = 8u * 1024u * 1024u;

inline uint16_t Rd16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t Rd32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline int32_t RdI32(const uint8_t* p)
{
    const uint32_t u = Rd32(p);
    int32_t v = 0;
    memcpy(&v, &u, sizeof(v));
    return v;
}

inline float RdF32(const uint8_t* p)
{
    const uint32_t u = Rd32(p);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(f));
    return f;
}

struct BufReader
{
    const uint8_t* data = nullptr;
    size_t size = 0;
    size_t pos = 0;

    bool has(size_t n) const { return pos <= size && n <= (size - pos); }

    bool skip(size_t n)
    {
        if (!has(n))
            return false;
        pos += n;
        return true;
    }

    bool bytes(void* dst, size_t n)
    {
        if (!has(n))
            return false;
        if (n > 0u)
            memcpy(dst, data + pos, n);
        pos += n;
        return true;
    }

    bool u8(uint8_t* out)
    {
        if (!has(1u))
            return false;
        *out = data[pos++];
        return true;
    }

    bool u16(uint16_t* out)
    {
        if (!has(2u))
            return false;
        *out = Rd16(data + pos);
        pos += 2u;
        return true;
    }

    bool u32(uint32_t* out)
    {
        if (!has(4u))
            return false;
        *out = Rd32(data + pos);
        pos += 4u;
        return true;
    }

    bool i32(int32_t* out)
    {
        if (!has(4u))
            return false;
        *out = RdI32(data + pos);
        pos += 4u;
        return true;
    }

    bool f32(float* out)
    {
        if (!has(4u))
            return false;
        *out = RdF32(data + pos);
        pos += 4u;
        return true;
    }

    bool u32Vec(std::vector<uint32_t>* out)
    {
        uint32_t count = 0u;
        if (!u32(&count) || count > kMaxSanityArray || !has(static_cast<size_t>(count) * 4u))
            return false;
        out->resize(count);
        for (uint32_t i = 0u; i < count; ++i)
            (*out)[i] = Rd32(data + pos + static_cast<size_t>(i) * 4u);
        pos += static_cast<size_t>(count) * 4u;
        return true;
    }
};

bool VersionIsLegacy07(const char* ver)
{
    if (!ver)
        return false;
    const size_t n = strlen(ver);
    for (size_t i = 0u; i + 3u <= n; ++i)
    {
        if (ver[i] == '.' && ver[i + 1u] == '0' && ver[i + 2u] == '7')
        {
            const char next = ver[i + 3u];
            if (next == '\0' || next == ' ' || next == '\t' || next == '\r' || next == '\n')
                return true;
        }
    }
    return false;
}

bool ParseNameHeader(const uint8_t* hdr, size_t hdrSize, bool legacy07, uint32_t* outNameCrc)
{
    if (!hdr || !outNameCrc || hdrSize < 4u)
        return false;
    BufReader r{hdr, hdrSize, 0u};
    if (!r.u32(outNameCrc))
        return false;
    if (legacy07 && r.pos < r.size)
    {
        uint32_t cnt = 0u;
        if (!r.u32(&cnt) || !r.skip(static_cast<size_t>(cnt) * 4u))
            return false;
    }
    return true;
}

bool FileExistsOnDisk(const std::string& path)
{
    if (path.empty())
        return false;
#ifdef __vita__
    SceIoStat st = {};
    return sceIoGetstat(path.c_str(), &st) >= 0;
#else
    struct stat st = {};
    return stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode);
#endif
}

bool DecodeRawOrCompressed(const uint8_t* raw, size_t rawSize, uint32_t unpackedSize, uint32_t compressedSize,
                           std::vector<uint8_t>* outBody)
{
    if (!outBody)
        return false;
    outBody->clear();
    if (unpackedSize == 0u && compressedSize == 0u)
        return true;
    if (compressedSize != 0u)
    {
        if (rawSize < compressedSize)
            return false;
        outBody->resize(unpackedSize);
        if (!DpcDecodeRS(raw, compressedSize, outBody->data(), unpackedSize))
        {
            outBody->clear();
            return false;
        }
        return true;
    }
    if (rawSize < unpackedSize)
        return false;
    outBody->assign(raw, raw + unpackedSize);
    return true;
}

bool ReadBodyFromFileLoc(const StreamArchiveFile& file, uint64_t offset, uint32_t unpackedSize,
                         uint32_t compressedSize, std::vector<uint8_t>* outBody)
{
    if (!outBody)
        return false;
    outBody->clear();
    if (unpackedSize == 0u && compressedSize == 0u)
        return true;
    if (compressedSize != 0u)
    {
        std::vector<uint8_t> raw(compressedSize);
        if (!file.ReadAt(offset, raw.data(), compressedSize))
            return false;
        return DecodeRawOrCompressed(raw.data(), raw.size(), unpackedSize, compressedSize, outBody);
    }
    outBody->resize(unpackedSize);
    return file.ReadAt(offset, outBody->data(), unpackedSize);
}

uint32_t EstimateMeshBytes(const DpcMesh& m)
{
    uint64_t total = sizeof(DpcMesh);
    total += static_cast<uint64_t>(m.cpuPoints.size()) * sizeof(Vec3f);
    total += static_cast<uint64_t>(m.materialLinkIds.size()) * sizeof(uint32_t);
    total += static_cast<uint64_t>(m.groups.size()) * sizeof(DpcDrawGroup);
    if (m.collision)
        total += m.collision->points.size() * sizeof(Vec3f) + m.collision->indices.size() * sizeof(uint16_t);
    for (size_t i = 0u; i < m.vbs.size(); ++i)
        total += static_cast<uint64_t>(m.vbs[i].bytes.size());
    for (size_t i = 0u; i < m.ibs.size(); ++i)
        total += static_cast<uint64_t>(m.ibs[i].indices.size()) * sizeof(uint16_t);
    return (total > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(total);
}

uint32_t EstimateDpcSceneBytes(const DpcScene& s)
{
    uint64_t total = 0u;
    for (size_t i = 0u; i < s.meshes.size(); ++i)
        total += EstimateMeshBytes(s.meshes[i]);
    for (size_t i = 0u; i < s.bitmaps.size(); ++i)
        total += static_cast<uint64_t>(s.bitmaps[i].pixels.size()) + sizeof(DpcBitmap);
    for (size_t i = 0u; i < s.surfaces.size(); ++i)
    {
        total += static_cast<uint64_t>(s.surfaces[i].triVb.bytes.size());
        total += static_cast<uint64_t>(s.surfaces[i].triIb.indices.size()) * sizeof(uint16_t);
    }
    total += static_cast<uint64_t>(s.materials.size()) * sizeof(DpcMaterial);
    return (total > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(total);
}

// Extracts the archive path after "OpenBF " in a WorldRef_Z command string (case-insensitive).
void ExtractOpenBfPath(const std::string& cmd, std::string* outRelPath, std::string* outBasename)
{
    outRelPath->clear();
    outBasename->clear();
    const size_t n = cmd.size();
    for (size_t i = 0u; i + 7u <= n; ++i)
    {
        if (tolower(static_cast<unsigned char>(cmd[i + 0u])) == 'o' &&
            tolower(static_cast<unsigned char>(cmd[i + 1u])) == 'p' &&
            tolower(static_cast<unsigned char>(cmd[i + 2u])) == 'e' &&
            tolower(static_cast<unsigned char>(cmd[i + 3u])) == 'n' &&
            tolower(static_cast<unsigned char>(cmd[i + 4u])) == 'b' &&
            tolower(static_cast<unsigned char>(cmd[i + 5u])) == 'f' &&
            isspace(static_cast<unsigned char>(cmd[i + 6u])))
        {
            size_t p = i + 6u;
            while (p < n && isspace(static_cast<unsigned char>(cmd[p])))
                ++p;
            size_t start = p;
            while (p < n && cmd[p] != ';' && cmd[p] != '\r' && cmd[p] != '\n' &&
                   cmd[p] != '\0' && !isspace(static_cast<unsigned char>(cmd[p])))
            {
                ++p;
            }
            if (p > start)
            {
                std::string rel = cmd.substr(start, p - start);
                for (size_t k = 0u; k < rel.size(); ++k)
                {
                    if (rel[k] == '\\')
                        rel[k] = '/';
                }
                bool hasExt = false;
                if (rel.size() >= 4u)
                {
                    const size_t e = rel.size() - 4u;
                    if (rel[e] == '.' &&
                        tolower(static_cast<unsigned char>(rel[e + 1u])) == 'd' &&
                        tolower(static_cast<unsigned char>(rel[e + 2u])) == 'p' &&
                        tolower(static_cast<unsigned char>(rel[e + 3u])) == 'c')
                    {
                        hasExt = true;
                    }
                }
                if (!hasExt)
                    rel += ".DPC";
                *outRelPath = rel;
                const size_t slash = rel.find_last_of('/');
                *outBasename = (slash == std::string::npos) ? rel : rel.substr(slash + 1u);
                return;
            }
        }
    }
}

// Largest side of a streamed texture
constexpr int32_t kStreamedBitmapDim = 256;
constexpr size_t kLoadedTogether = 48u; // so many trimmed ones are held at once

// What is left of a texture when its mips above a size go: `bytes` from `skip` on.
struct TrimPlan
{
    size_t skip = 0u, bytes = 0u;
    int32_t width = 0, height = 0;
    uint32_t mips = 0u;
};

// `size`: of all its pixels. False: it stays as it is.
bool PlanTrim(const DpcBitmap& bm, size_t size, int32_t maxDim, TrimPlan* plan)
{
    if (size == 0u || bm.kind != 0u || maxDim < 64)
        return false;
    const uint8_t fmt = bm.formatCode;
    const bool isDxt = (fmt == 14u || fmt == 15u || fmt == 16u || fmt == 17u);
    size_t bpp = 0u;
    if (!isDxt)
    {
        if (fmt == 12u) bpp = 4u;
        else if (fmt == 13u) bpp = 3u;
        else if (fmt >= 8u && fmt <= 11u) bpp = 2u;
        else if (fmt == 26u) bpp = 1u;
        else return false;
    }
    const size_t blockBytes = (fmt == 14u) ? 8u : 16u;

    int32_t w = bm.width;
    int32_t h = bm.height;
    uint32_t mips = static_cast<uint32_t>(bm.mipsMinusOne) + 1u;
    if ((w <= maxDim && h <= maxDim) || mips <= 1u)
        return false;

    auto mipBytesFor = [&](int32_t mw, int32_t mh) -> size_t {
        if (isDxt)
        {
            const size_t bx = static_cast<size_t>((mw > 1 ? mw + 3 : 4) / 4);
            const size_t by = static_cast<size_t>((mh > 1 ? mh + 3 : 4) / 4);
            return (bx > 0u ? bx : 1u) * (by > 0u ? by : 1u) * blockBytes;
        }
        const size_t pw = static_cast<size_t>(mw > 0 ? mw : 1);
        const size_t ph = static_cast<size_t>(mh > 0 ? mh : 1);
        return pw * ph * bpp;
    };

    size_t skipBytes = 0u;
    while ((w > maxDim || h > maxDim) && mips > 1u)
    {
        const size_t curBytes = mipBytesFor(w, h);
        const int32_t nextW = (w > 1) ? (w >> 1) : 1;
        const int32_t nextH = (h > 1) ? (h >> 1) : 1;
        const size_t nextBytes = mipBytesFor(nextW, nextH);
        if (skipBytes + curBytes + nextBytes > size)
            break;
        skipBytes += curBytes;
        w = nextW;
        h = nextH;
        --mips;
    }
    if (skipBytes == 0u)
        return false;

    size_t chainBytes = 0u;
    uint32_t validMips = 0u;
    for (uint32_t l = 0u; l < mips; ++l)
    {
        const int32_t lw = (w >> l) > 0 ? (w >> l) : 1;
        const int32_t lh = (h >> l) > 0 ? (h >> l) : 1;
        const size_t lb = mipBytesFor(lw, lh);
        if (skipBytes + chainBytes + lb > size)
            break;
        chainBytes += lb;
        ++validMips;
    }
    if (validMips == 0u || chainBytes == 0u)
        return false;
    *plan = {skipBytes, chainBytes, w, h, validMips};
    return true;
}

// The measures of `bm`, whose pixels are already only those of the plan
void ApplyTrim(DpcBitmap* bm, const TrimPlan& plan)
{
    bm->width = plan.width;
    bm->height = plan.height;
    bm->mipsMinusOne = static_cast<uint8_t>(plan.mips - 1u);
    bm->declaredDataSize = static_cast<int32_t>(bm->pixels.size());

    const uint16_t kind2D = 0u;
    memcpy(bm->rawHeader28 + 0x00u, &kind2D, 2u);
    memcpy(bm->rawHeader28 + 0x02u, &bm->width, 4u);
    memcpy(bm->rawHeader28 + 0x06u, &bm->height, 4u);
    memcpy(bm->rawHeader28 + 0x0Au, &bm->declaredDataSize, 4u);
    bm->rawHeader28[0x0Eu] = bm->filterFlags ? bm->filterFlags : 4u;
    bm->rawHeader28[0x17u] = bm->mipsMinusOne;
    bm->rawHeader28[0x1Au] = bm->formatCode;
}

void TrimStreamedBitmapToMaxDim(DpcBitmap* bm, int32_t maxDim)
{
    TrimPlan plan;
    if (!bm || !bm->bodyLoaded || !PlanTrim(*bm, bm->pixels.size(), maxDim, &plan))
        return;
    std::vector<uint8_t> trimmed(bm->pixels.begin() + static_cast<ptrdiff_t>(plan.skip),
                                 bm->pixels.begin() + static_cast<ptrdiff_t>(plan.skip + plan.bytes));
    bm->pixels.swap(trimmed);
    ApplyTrim(bm, plan);
}

// 1: of a texture that is not packed only the mips that are kept are read. 0: all of it.
tune::Tunable gTextureTail("texturetail", 1);

// Reads the mips of `bm` (its header is there) up to `maxDim` from the stream bank, already trimmed. False: read it whole.
bool ReadBitmapTail(const StreamArchiveFile& file, const StreamIndexTable& index, int32_t maxDim, DpcBitmap* bm)
{
    TrimPlan plan;
    if (bm->declaredDataSize <= 0 || !PlanTrim(*bm, static_cast<size_t>(bm->declaredDataSize), maxDim, &plan) ||
        !ReadUnpackedBitmapPart(file, index, bm->linkId, bm->declaredDataSize, plan.skip, plan.bytes, &bm->pixels))
        return false;
    bm->bodyLoaded = true;
    ApplyTrim(bm, plan);
    return true;
}

// Threads that read and unpack while a place loads behind its picture: the card serves one, the others unpack meanwhile.
tune::Tunable gLoadThreads("loadthreads", 3);

// work(i) for every i below `count`, each once and in this order, on the calling thread and on those beside it.
template <class Work> void LoadTogether(size_t count, bool beside, const Work& work)
{
    std::atomic<size_t> next{0u};
    const auto run = [&] {
        for (size_t i = next.fetch_add(1u); i < count; i = next.fetch_add(1u))
            work(i);
    };
    constexpr size_t kMost = 3u, kLeastEach = 4u; // a thread for a few pieces takes longer to start than it saves
    const size_t threads = !beside ? 1u : std::min({static_cast<size_t>(std::max(gLoadThreads.get(), 1)), kMost, 1u + count / kLeastEach});
    std::unique_ptr<SideThread> side[kMost - 1u];
    for (size_t i = 0u; i + 1u < threads; ++i)
        side[i].reset(new SideThread("fuelgx_load_side", run));
    run();
}

// What a texture of kLargeTextureDim takes more than with kStreamedBitmapDim: three quarters of it, the rest are the smaller mips
uint32_t MoreThanStreamed(const DpcBitmap& bitmap)
{
    return std::max(bitmap.width, bitmap.height) > kStreamedBitmapDim ? static_cast<uint32_t>(bitmap.pixels.size() * 3u / 4u) : 0u;
}

// Metres: placed objects of at least this radius keep textures of 512 (LargeObjectTextures). 0 = off. Read when an archive is loaded.
tune::Tunable gBigTextures("bigtex", 100);

bool StartsWithIgnoreCaseAscii(const std::string& s, const char* prefix)
{
    if (!prefix)
        return false;
    const size_t plen = strlen(prefix);
    if (s.size() < plen)
        return false;
    for (size_t i = 0u; i < plen; ++i)
    {
        if (tolower(static_cast<unsigned char>(s[i])) != tolower(static_cast<unsigned char>(prefix[i])))
            return false;
    }
    return true;
}

bool ResolveCompanionHubArchivePath(const std::string& worldDirPath, const std::string& archiveBasename,
                                    std::string* outCompanionPath)
{
    if (!outCompanionPath)
        return false;
    outCompanionPath->clear();

    std::string compBase;
    if (StartsWithIgnoreCaseAscii(archiveBasename, "USA1_REGION_HUB_"))
        compBase = std::string("USA1_HUB_") + archiveBasename.substr(16u);
    else if (StartsWithIgnoreCaseAscii(archiveBasename, "USA1_HUB_"))
        compBase = std::string("USA1_REGION_HUB_") + archiveBasename.substr(9u);
    else
        return false;

    std::string dirPrefix = worldDirPath;
    if (!dirPrefix.empty() && dirPrefix.back() != '/' && dirPrefix.back() != '\\')
        dirPrefix.push_back('/');

    const std::string exact = dirPrefix + compBase;
    if (FileExistsOnDisk(exact))
    {
        *outCompanionPath = exact;
        return true;
    }

    std::string upper = compBase;
    std::string lower = compBase;
    for (size_t i = 0u; i < compBase.size(); ++i)
    {
        upper[i] = static_cast<char>(toupper(static_cast<unsigned char>(compBase[i])));
        lower[i] = static_cast<char>(tolower(static_cast<unsigned char>(compBase[i])));
    }
    if (FileExistsOnDisk(dirPrefix + upper))
    {
        *outCompanionPath = dirPrefix + upper;
        return true;
    }
    if (FileExistsOnDisk(dirPrefix + lower))
    {
        *outCompanionPath = dirPrefix + lower;
        return true;
    }
    return false;
}

uint32_t MergeCompanionHubSubArchive(WorldScene* dstWorld, DpcScene* dstGeom,
                                     const WorldScene& compWorld, DpcScene* compGeom)
{
    if (!dstWorld || !dstGeom)
        return 0u;

    // 1. Merge deduplicated WorldScene auxiliary records by linkId.
    {
        std::unordered_set<uint32_t> seenUd;
        for (size_t i = 0u; i < dstWorld->userDefines.size(); ++i)
            seenUd.insert(dstWorld->userDefines[i].linkId);
        for (size_t i = 0u; i < compWorld.userDefines.size(); ++i)
            if (seenUd.insert(compWorld.userDefines[i].linkId).second)
                dstWorld->userDefines.push_back(compWorld.userDefines[i]);

        std::unordered_set<uint32_t> seenLodLinks;
        for (size_t i = 0u; i < dstWorld->lodLinks.size(); ++i)
            seenLodLinks.insert(dstWorld->lodLinks[i].linkId);
        for (size_t i = 0u; i < compWorld.lodLinks.size(); ++i)
            if (seenLodLinks.insert(compWorld.lodLinks[i].linkId).second)
                dstWorld->lodLinks.push_back(compWorld.lodLinks[i]);

        std::unordered_set<uint32_t> seenLodDatas;
        for (size_t i = 0u; i < dstWorld->lodDatas.size(); ++i)
            seenLodDatas.insert(dstWorld->lodDatas[i].linkId);
        for (size_t i = 0u; i < compWorld.lodDatas.size(); ++i)
            if (seenLodDatas.insert(compWorld.lodDatas[i].linkId).second)
                dstWorld->lodDatas.push_back(compWorld.lodDatas[i]);

        std::unordered_set<uint32_t> seenAnims;
        for (size_t i = 0u; i < dstWorld->materialAnims.size(); ++i)
            seenAnims.insert(dstWorld->materialAnims[i].animLinkId);
        for (size_t i = 0u; i < compWorld.materialAnims.size(); ++i)
            if (seenAnims.insert(compWorld.materialAnims[i].animLinkId).second)
                dstWorld->materialAnims.push_back(compWorld.materialAnims[i]);

        std::unordered_set<uint32_t> seenRot;
        for (size_t i = 0u; i < dstWorld->rotShapes.size(); ++i)
            seenRot.insert(dstWorld->rotShapes[i].linkId);
        for (size_t i = 0u; i < compWorld.rotShapes.size(); ++i)
            if (seenRot.insert(compWorld.rotShapes[i].linkId).second)
                dstWorld->rotShapes.push_back(compWorld.rotShapes[i]);

        dstWorld->particles.insert(dstWorld->particles.end(), compWorld.particles.begin(), compWorld.particles.end());

        std::unordered_set<uint32_t> seenOmnis;
        for (size_t i = 0u; i < dstWorld->omnis.size(); ++i)
            seenOmnis.insert(dstWorld->omnis[i].linkId);
        for (size_t i = 0u; i < compWorld.omnis.size(); ++i)
            if (seenOmnis.insert(compWorld.omnis[i].linkId).second)
                dstWorld->omnis.push_back(compWorld.omnis[i]);
    }

    // 2. Merge non-overlapping Node_Z instances from compWorld (preserving their evaluated worldMatrix).
    std::unordered_set<uint32_t> seenNodes;
    seenNodes.reserve(dstWorld->nodes.size() * 2u + 1u);
    const size_t baseNodeCount = dstWorld->nodes.size();
    for (size_t i = 0u; i < baseNodeCount; ++i)
        seenNodes.insert(dstWorld->nodes[i].linkId);

    uint32_t addedNodes = 0u;
    for (size_t i = 0u; i < compWorld.nodes.size(); ++i)
    {
        const WorldNode& cn = compWorld.nodes[i];
        if (cn.linkId != 0u && !seenNodes.insert(cn.linkId).second)
            continue;

        bool duplicateSameObjAndPos = false;
        if (cn.objectLinkId != 0u)
        {
            const float cx = cn.worldMatrix.m[12];
            const float cy = cn.worldMatrix.m[13];
            const float cz = cn.worldMatrix.m[14];
            for (size_t k = 0u; k < baseNodeCount; ++k)
            {
                const WorldNode& en = dstWorld->nodes[k];
                if (en.objectLinkId != cn.objectLinkId)
                    continue;
                const float dx = en.worldMatrix.m[12] - cx;
                const float dy = en.worldMatrix.m[13] - cy;
                const float dz = en.worldMatrix.m[14] - cz;
                if (dx * dx + dy * dy + dz * dz < 0.01f)
                {
                    duplicateSameObjAndPos = true;
                    break;
                }
            }
        }
        if (duplicateSameObjAndPos)
            continue;

        WorldNode merged = cn;
        merged.parentIndex = -1;
        merged.childIndices.clear();
        merged.serializedWorldMatrix = cn.worldMatrix;
        merged.hasSerializedWorldMatrix = true;
        const Vec3f wp = {merged.worldMatrix.m[12], merged.worldMatrix.m[13], merged.worldMatrix.m[14]};
        if (!dstWorld->hasBounds)
        {
            dstWorld->bboxMin = wp;
            dstWorld->bboxMax = wp;
            dstWorld->hasBounds = true;
        }
        else
        {
            if (wp.x < dstWorld->bboxMin.x) dstWorld->bboxMin.x = wp.x;
            if (wp.y < dstWorld->bboxMin.y) dstWorld->bboxMin.y = wp.y;
            if (wp.z < dstWorld->bboxMin.z) dstWorld->bboxMin.z = wp.z;
            if (wp.x > dstWorld->bboxMax.x) dstWorld->bboxMax.x = wp.x;
            if (wp.y > dstWorld->bboxMax.y) dstWorld->bboxMax.y = wp.y;
            if (wp.z > dstWorld->bboxMax.z) dstWorld->bboxMax.z = wp.z;
        }
        dstWorld->nodes.push_back(static_cast<WorldNode&&>(merged));
        ++addedNodes;
    }

    // 3. Merge deduplicated DpcScene geometry, materials, and bitmaps from compGeom.
    if (compGeom)
    {
        for (size_t i = 0u; i < compGeom->lods.size(); ++i)
            if (!dstGeom->FindLod(compGeom->lods[i].linkId))
                dstGeom->lods.push_back(static_cast<DpcLod&&>(compGeom->lods[i]));
        for (size_t i = 0u; i < compGeom->skins.size(); ++i)
            if (!dstGeom->FindSkin(compGeom->skins[i].linkId))
                dstGeom->skins.push_back(static_cast<DpcSkin&&>(compGeom->skins[i]));
        for (size_t i = 0u; i < compGeom->skels.size(); ++i)
            if (!dstGeom->FindSkel(compGeom->skels[i].linkId))
                dstGeom->skels.push_back(static_cast<DpcSkel&&>(compGeom->skels[i]));
        for (size_t i = 0u; i < compGeom->meshes.size(); ++i)
            if (!dstGeom->FindMesh(compGeom->meshes[i].linkId))
                dstGeom->meshes.push_back(static_cast<DpcMesh&&>(compGeom->meshes[i]));
        for (size_t i = 0u; i < compGeom->surfaces.size(); ++i)
            if (!dstGeom->FindSurface(compGeom->surfaces[i].linkId))
                dstGeom->surfaces.push_back(static_cast<DpcSurface&&>(compGeom->surfaces[i]));
        for (size_t i = 0u; i < compGeom->materials.size(); ++i)
            if (!dstGeom->FindMaterial(compGeom->materials[i].linkId))
                dstGeom->materials.push_back(compGeom->materials[i]);
        for (size_t i = 0u; i < compGeom->bitmaps.size(); ++i)
            if (!dstGeom->FindBitmap(compGeom->bitmaps[i].linkId))
                dstGeom->bitmaps.push_back(static_cast<DpcBitmap&&>(compGeom->bitmaps[i]));
    }

    return addedNodes;
}

#ifdef __vita__

bool IsFiniteFloat(float v)
{
    return isfinite(v) != 0;
}

constexpr uint32_t kEngineBitmapStride = 0x30u;
constexpr uint32_t kEngineMaterialStride = 0xC4u;

const Usa1SectorStreamer* g_activeStreamers[4] = {};

void* StaticStreamedHandleResolver(uint32_t handle)
{
    for (int i = 0; i < 4; ++i)
    {
        if (!g_activeStreamers[i])
            continue;
        if (void* p = g_activeStreamers[i]->ResolveStreamedBitmapHandle(handle))
            return p;
    }
    return nullptr;
}

void RegisterStreamerHandleTable(const Usa1SectorStreamer* s)
{
    if (!s)
        return;
    for (int i = 0; i < 4; ++i)
    {
        if (g_activeStreamers[i] == s)
        {
            if (!IsCustomHandleResolverPreserved())
                SetEngineHandleResolver(&StaticStreamedHandleResolver);
            return;
        }
    }
    for (int i = 0; i < 4; ++i)
    {
        if (!g_activeStreamers[i])
        {
            g_activeStreamers[i] = s;
            break;
        }
    }
    if (!IsCustomHandleResolverPreserved())
        SetEngineHandleResolver(&StaticStreamedHandleResolver);
}

void UnregisterStreamerHandleTable(const Usa1SectorStreamer* s)
{
    if (!s)
        return;
    for (int i = 0; i < 4; ++i)
    {
        if (g_activeStreamers[i] == s)
            g_activeStreamers[i] = nullptr;
    }
}

bool IsSkinnedMeshShader(uint16_t shaderId)
{
    return shaderId == 2u || shaderId == 3u || shaderId == 4u || shaderId == 5u;
}

void TrimVitaStreamedBitmapToMaxDim(DpcBitmap* bm, int32_t maxDim)
{
    TrimStreamedBitmapToMaxDim(bm, maxDim);
}

// Moves the pixels to `ownedPixels`.
bool PopulateEngineBitmapRecord(DpcBitmap sb, std::vector<uint8_t>* ownedPixels, uint8_t outRec[0x30u])
{
    TrimVitaStreamedBitmapToMaxDim(&sb, 256);
    if (!ownedPixels || !sb.bodyLoaded || sb.pixels.empty() || sb.width <= 0 || sb.height <= 0)
        return false;
    ownedPixels->swap(sb.pixels);
    memset(outRec, 0, kEngineBitmapStride);
    memcpy(outRec + bitmap::kOffNameHash, &sb.nameCrc, 4u);
    const uint32_t dataAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(ownedPixels->data()));
    memcpy(outRec + bitmap::kOffData, &dataAddr, 4u);
    const int16_t initSlot = -1;
    memcpy(outRec + bitmap::kOffSlot, &initSlot, 2u);
    memcpy(outRec + 0x12u, sb.rawHeader28, 0x1Cu);

    bitmap::BitmapView bv;
    bitmap::ReadBitmapView(outRec, &bv);
    bitmap::TexturePlan plan;
    const char* why = nullptr;
    if (!bitmap::PlanTexture(bv, ownedPixels->data(), static_cast<uint32_t>(ownedPixels->size()), &plan, &why) ||
        plan.pixelOffset + plan.sourceBytes > ownedPixels->size())
    {
        ownedPixels->clear();
        memset(outRec, 0, kEngineBitmapStride);
        return false;
    }
    return true;
}

#endif // __vita__

float MaxAxisScaleRowMajorLocal(const Mat4& m)
{
    const float s0 = m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2];
    const float s1 = m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6];
    const float s2 = m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10];
    const float maxSq = (s0 > s1) ? ((s0 > s2) ? s0 : s2) : ((s1 > s2) ? s1 : s2);
    const float sm = sqrtf(maxSq);
    return isfinite(sm) ? sm : 1.0f;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. StreamArchiveFile
// ---------------------------------------------------------------------------------------------------------

StreamArchiveFile::~StreamArchiveFile()
{
    Close();
}

StreamArchiveFile::StreamArchiveFile(StreamArchiveFile&& other) noexcept
{
#ifdef __vita__
    fd_ = other.fd_;
    other.fd_ = -1;
#else
    fp_ = other.fp_;
    other.fp_ = nullptr;
#endif
    size_ = other.size_;
    other.size_ = 0u;
    path_ = static_cast<std::string&&>(other.path_);
    other.ReadAhead(0u);
    other.KeepBlocks(0u);
}

StreamArchiveFile& StreamArchiveFile::operator=(StreamArchiveFile&& other) noexcept
{
    if (this != &other)
    {
        Close();
#ifdef __vita__
        fd_ = other.fd_;
        other.fd_ = -1;
#else
        fp_ = other.fp_;
        other.fp_ = nullptr;
#endif
        size_ = other.size_;
        other.size_ = 0u;
        path_ = static_cast<std::string&&>(other.path_);
        other.ReadAhead(0u);
        other.KeepBlocks(0u);
    }
    return *this;
}

bool StreamArchiveFile::Open(const char* path)
{
    Close();
    if (!path || path[0] == '\0')
        return false;

#ifdef __vita__
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff end = sceIoLseek(fd, 0, SCE_SEEK_END);
    if (end < 0 || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0)
    {
        sceIoClose(fd);
        return false;
    }
    fd_ = static_cast<int>(fd);
    size_ = static_cast<uint64_t>(end);
    path_ = path;
    return true;
#else
    FILE* f = fopen(path, "rb");
    if (!f)
        return false;
    if (fseeko(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        return false;
    }
    const off_t end = ftello(f);
    if (end < 0 || fseeko(f, 0, SEEK_SET) != 0)
    {
        fclose(f);
        return false;
    }
    fp_ = f;
    size_ = static_cast<uint64_t>(end);
    path_ = path;
    return true;
#endif
}

void StreamArchiveFile::Close()
{
#ifdef __vita__
    if (fd_ >= 0)
    {
        sceIoClose(static_cast<SceUID>(fd_));
        fd_ = -1;
    }
#else
    if (fp_)
    {
        fclose(static_cast<FILE*>(fp_));
        fp_ = nullptr;
    }
#endif
    size_ = 0u;
    path_.clear();
    ReadAhead(0u);
    KeepBlocks(0u);
    deviceReads_ = 0u;
}

void StreamArchiveFile::ReadAhead(size_t bytes)
{
    window_.Reset(bytes);
}

bool StreamArchiveFile::IsOpen() const
{
#ifdef __vita__
    return fd_ >= 0;
#else
    return fp_ != nullptr;
#endif
}

bool StreamArchiveFile::ReadAt(uint64_t offset, void* dst, size_t bytes) const
{
    if (!IsOpen())
        return false;
    if (offset > size_ || static_cast<uint64_t>(bytes) > (size_ - offset))
        return false;
    if (bytes == 0u)
        return true;
    if (!dst)
        return false;

    const auto device = [this](uint64_t at, void* to, size_t n) { return ReadDevice(at, to, n); };
    return blocks_.On() ? blocks_.Read(offset, dst, bytes, size_, device) : window_.Read(offset, dst, bytes, size_, device);
}

bool StreamArchiveFile::ReadDevice(uint64_t offset, void* dst, size_t bytes) const
{
    ++deviceReads_; // not exact where two threads read
    const uint32_t began = io_meter::Now();
#ifdef __vita__
    const SceUID fd = static_cast<SceUID>(fd_);
    uint8_t* p = static_cast<uint8_t*>(dst);
    size_t got = 0u;
    while (got < bytes)
    {
        // With its own position: a worker thread reads the same file.
        const card_priority::Hold hold;
        const int r = sceIoPread(fd, p + got, static_cast<unsigned>(card_first::Piece(bytes - got)), static_cast<SceOff>(offset + got));
        if (r <= 0)
            return false;
        got += static_cast<size_t>(r);
    }
    io_meter::Add(bytes, began);
    return true;
#else
    io_meter::Add(bytes, began);
    // With its own position here too
    return pread(fileno(static_cast<FILE*>(fp_)), dst, bytes, static_cast<off_t>(offset)) == static_cast<ssize_t>(bytes);
#endif
}

// ---------------------------------------------------------------------------------------------------------
// 2. +0x720 StreamIndex_Z Direct-Seek Table
// ---------------------------------------------------------------------------------------------------------

bool ReadStreamArchiveHeader(const StreamArchiveFile& file, StreamArchiveHeaderInfo* out)
{
    if (!file.IsOpen() || !out || file.Size() < kHeaderBytes)
        return false;

    uint8_t hdr[kHeaderBytes];
    if (!file.ReadAt(0u, hdr, sizeof(hdr)))
        return false;

    *out = StreamArchiveHeaderInfo();
    memcpy(out->versionString, hdr, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionIsLegacy07(out->versionString);
    out->headerFlags = Rd32(hdr + 0x100u);
    out->blockCount = Rd32(hdr + 0x104u);
    out->actualFileBytes = file.Size();

    if (out->blockCount == 0u || out->blockCount > kMaxBlocks)
        return false;

    out->blocks.resize(out->blockCount);
    uint64_t curSector = 1u;
    for (uint32_t b = 0u; b < out->blockCount; ++b)
    {
        const uint8_t* bp = hdr + 0x120u + static_cast<size_t>(b) * 0x18u;
        StreamBlockHeaderInfo& bi = out->blocks[b];
        bi.objectCount = Rd32(bp + 0x00u);
        bi.paddedBytes = Rd32(bp + 0x04u);
        bi.dataBytes = Rd32(bp + 0x08u);
        bi.fileOffset = curSector * kSectorBytes;
        if (bi.paddedBytes == 0u || (bi.paddedBytes & (kSectorBytes - 1u)) != 0u || bi.dataBytes > bi.paddedBytes)
            return false;
        if (bi.fileOffset > file.Size() || static_cast<uint64_t>(bi.paddedBytes) > (file.Size() - bi.fileOffset))
            return false;
        curSector += bi.paddedBytes / kSectorBytes;
    }

    out->streamIndexSectors = Rd32(hdr + 0x720u);
    out->streamIndexStartSector = Rd32(hdr + 0x724u);
    out->maxClusterSectors = Rd32(hdr + 0x728u);
    out->maxReadWindowSectors = Rd32(hdr + 0x72Cu);
    out->maxSingleObjectSectors = Rd32(hdr + 0x730u);
    out->declaredTotalFileBytes = Rd32(hdr + 0x73Cu);

    if (out->streamIndexSectors > 0u)
    {
        if (out->streamIndexStartSector != curSector)
            return false;
        const uint64_t idxEnd =
            (static_cast<uint64_t>(out->streamIndexStartSector) + static_cast<uint64_t>(out->streamIndexSectors)) *
            kSectorBytes;
        if (idxEnd > file.Size())
            return false;
    }
    return true;
}

bool StreamIndexTable::FindObjectIndex(uint32_t linkId, uint32_t* outIndex) const
{
    if (linkId == 0u || !outIndex)
        return false;
    const auto it = linkToIndex.find(linkId);
    if (it == linkToIndex.end())
        return false;
    *outIndex = it->second;
    return true;
}

bool StreamIndexTable::ComputeObjectSectorByIndex(uint32_t objIndex, uint32_t* outSector) const
{
    if (!outSector || objIndex >= streamedLinkIds.size() ||
        objIndex >= objPrimaryCluster1Based.size() || objIndex >= objSectorCounts.size())
    {
        return false;
    }
    const uint32_t c1 = objPrimaryCluster1Based[objIndex];
    if (c1 == 0u || c1 > clusters.size())
        return false;
    const StreamClusterDesc& cl = clusters[c1 - 1u];
    if (static_cast<uint64_t>(cl.firstClusterObjListIdx) + cl.objCountInCluster > clusterObjIndices.size())
        return false;

    uint32_t sec = cl.startSector;
    for (uint16_t k = 0u; k < cl.objCountInCluster; ++k)
    {
        const uint32_t oid = clusterObjIndices[cl.firstClusterObjListIdx + k];
        if (oid == objIndex)
        {
            *outSector = sec;
            return true;
        }
        if (oid >= objSectorCounts.size())
            return false;
        sec += objSectorCounts[oid];
    }
    return false;
}

bool StreamIndexTable::FindObjectSector(uint32_t linkId, uint32_t* outSector, uint32_t* outSectorCount) const
{
    uint32_t idx = 0u;
    if (!FindObjectIndex(linkId, &idx))
        return false;
    if (idx >= resolvedObjectSectors.size() || resolvedObjectSectors[idx] == 0u)
    {
        if (!ComputeObjectSectorByIndex(idx, outSector))
            return false;
    }
    else if (outSector)
    {
        *outSector = resolvedObjectSectors[idx];
    }
    if (outSectorCount)
        *outSectorCount = (idx < objSectorCounts.size()) ? objSectorCounts[idx] : 0u;
    return true;
}

size_t StreamIndexTable::EstimatedMemoryBytes() const
{
    return clusterObjIndices.size() * sizeof(uint32_t) +
           streamedLinkIds.size() * sizeof(uint32_t) +
           objClusterRefCounts.size() * sizeof(uint32_t) +
           objSectorCounts.size() * sizeof(uint32_t) +
           objPrimaryCluster1Based.size() * sizeof(uint32_t) +
           clusters.size() * sizeof(StreamClusterDesc) +
           resolvedObjectSectors.size() * sizeof(uint32_t) +
           linkToIndex.size() * (sizeof(uint32_t) * 2u + sizeof(void*));
}

bool ParseStreamIndexBuffer(const uint8_t* data, size_t size, StreamIndexTable* out)
{
    if (!data || !out || size < 36u)
        return false;

    StreamArchiveHeaderInfo savedHdr = out->header;
    *out = StreamIndexTable();
    out->header = static_cast<StreamArchiveHeaderInfo&&>(savedHdr);

    BufReader r{data, size, 0u};
    if (!r.u32(&out->streamBlockBytes) ||
        !r.u32(&out->sectorBytes) ||
        !r.u32(&out->streamMetric))
    {
        return false;
    }
    if (out->sectorBytes == 0u)
        out->sectorBytes = kSectorBytes;

    if (!r.u32Vec(&out->clusterObjIndices) ||
        !r.u32Vec(&out->streamedLinkIds) ||
        !r.u32Vec(&out->objClusterRefCounts) ||
        !r.u32Vec(&out->objSectorCounts) ||
        !r.u32Vec(&out->objPrimaryCluster1Based))
    {
        return false;
    }

    const size_t objCount = out->streamedLinkIds.size();
    if (out->objClusterRefCounts.size() != objCount ||
        out->objSectorCounts.size() != objCount ||
        out->objPrimaryCluster1Based.size() != objCount)
    {
        return false;
    }

    uint32_t clusterCount = 0u;
    if (!r.u32(&clusterCount) || clusterCount > kMaxSanityArray || !r.has(static_cast<size_t>(clusterCount) * 28u))
        return false;

    out->clusters.resize(clusterCount);
    for (uint32_t c = 0u; c < clusterCount; ++c)
    {
        StreamClusterDesc& cd = out->clusters[c];
        if (!r.u32(&cd.startSector) ||
            !r.u32(&cd.endSector) ||
            !r.u32(&cd.firstClusterObjListIdx) ||
            !r.u8(&cd.runtimeState) ||
            !r.u8(&cd.archiveStreamId) ||
            !r.u16(&cd.objCountInCluster) ||
            !r.u32(&cd.padFF[0]) ||
            !r.u32(&cd.padFF[1]) ||
            !r.u32(&cd.padFF[2]))
        {
            return false;
        }
    }

    out->linkToIndex.reserve(objCount);
    out->resolvedObjectSectors.assign(objCount, 0u);
    for (uint32_t i = 0u; i < static_cast<uint32_t>(objCount); ++i)
    {
        out->linkToIndex.emplace(out->streamedLinkIds[i], i);
        uint32_t sec = 0u;
        if (!out->ComputeObjectSectorByIndex(i, &sec))
            return false;
        out->resolvedObjectSectors[i] = sec;
    }
    return true;
}

bool LoadStreamIndexFromOpenFile(const StreamArchiveFile& file, StreamIndexTable* out)
{
    if (!file.IsOpen() || !out)
        return false;

    StreamArchiveHeaderInfo hdr;
    if (!ReadStreamArchiveHeader(file, &hdr))
        return false;
    if (hdr.streamIndexSectors == 0u)
        return false;

    const uint64_t idxOff = static_cast<uint64_t>(hdr.streamIndexStartSector) * kSectorBytes;
    const size_t idxBytes = static_cast<size_t>(hdr.streamIndexSectors) * kSectorBytes;
    std::vector<uint8_t> buf(idxBytes);
    if (!file.ReadAt(idxOff, buf.data(), idxBytes))
        return false;

    out->header = hdr;
    return ParseStreamIndexBuffer(buf.data(), buf.size(), out);
}

bool LoadStreamIndexFromFile(const char* path, StreamIndexTable* out)
{
    StreamArchiveFile file;
    if (!file.Open(path))
        return false;
    return LoadStreamIndexFromOpenFile(file, out);
}

bool ReadStreamedObjectRecord(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId,
                              uint32_t* outClassCrc, std::vector<uint8_t>* outHeader,
                              std::vector<uint8_t>* outBody)
{
    if (!file.IsOpen() || !index.valid())
        return false;

    uint32_t sec = 0u;
    uint32_t secCount = 0u;
    if (!index.FindObjectSector(linkId, &sec, &secCount))
        return false;

    const uint64_t secBytes = index.sectorBytes ? static_cast<uint64_t>(index.sectorBytes) : static_cast<uint64_t>(kSectorBytes);
    const uint64_t recOff = static_cast<uint64_t>(sec) * secBytes;
    // A record lies in whole sectors: where its body is wanted, one read takes all of it (up to a size no record
    // should pass, so that a bad index cannot ask for the whole file).
    constexpr uint64_t kWholeRecordLimit = 8u * 1024u * 1024u;
    const uint64_t fileSize = file.Size();
    std::vector<uint8_t> whole;
    uint8_t recHdr[kRecordHeaderBytes];
    const uint64_t recSectors = static_cast<uint64_t>(secCount) * secBytes;
    if (outBody && recSectors >= kRecordHeaderBytes && recSectors <= kWholeRecordLimit && recOff < fileSize &&
        fileSize - recOff >= kRecordHeaderBytes)
    {
        whole.resize(static_cast<size_t>(recSectors < fileSize - recOff ? recSectors : fileSize - recOff));
        if (!file.ReadAt(recOff, whole.data(), whole.size()))
            return false;
        memcpy(recHdr, whole.data(), sizeof(recHdr));
    }
    else if (!file.ReadAt(recOff, recHdr, sizeof(recHdr)))
    {
        return false;
    }

    const uint32_t dataSize       = Rd32(recHdr + 0x00u);
    const uint32_t headerSize     = Rd32(recHdr + 0x04u);
    const uint32_t unpackedSize   = Rd32(recHdr + 0x08u);
    const uint32_t compressedSize = Rd32(recHdr + 0x0Cu);
    const uint32_t classCrc       = Rd32(recHdr + 0x10u);
    const uint32_t recLinkId      = Rd32(recHdr + 0x14u);

    if (recLinkId != linkId || headerSize > dataSize)
        return false;
    const uint32_t rawBodyBytes = dataSize - headerSize;
    if (compressedSize != 0u)
    {
        if (compressedSize != rawBodyBytes)
            return false;
    }
    else if (unpackedSize != rawBodyBytes)
    {
        return false;
    }
    if (secCount > 0u)
    {
        const uint64_t maxRecBytes = static_cast<uint64_t>(secCount) * secBytes;
        if (kRecordHeaderBytes + static_cast<uint64_t>(dataSize) > maxRecBytes)
            return false;
    }

    if (!whole.empty() && kRecordHeaderBytes + static_cast<uint64_t>(dataSize) > whole.size())
        return false;

    if (outClassCrc)
        *outClassCrc = classCrc;

    if (outHeader)
    {
        outHeader->resize(headerSize);
        if (headerSize > 0u && !whole.empty())
            memcpy(outHeader->data(), whole.data() + kRecordHeaderBytes, headerSize);
        else if (headerSize > 0u && !file.ReadAt(recOff + kRecordHeaderBytes, outHeader->data(), headerSize))
            return false;
    }

    if (outBody && !whole.empty())
    {
        const size_t bodyAt = kRecordHeaderBytes + static_cast<size_t>(headerSize);
        outBody->clear();
        if (compressedSize != 0u)
            return DecodeRawOrCompressed(whole.data() + bodyAt, compressedSize, unpackedSize, compressedSize,
                                         outBody);
        // In place: no second buffer of the body's size.
        memmove(whole.data(), whole.data() + bodyAt, unpackedSize);
        whole.resize(unpackedSize);
        outBody->swap(whole);
    }
    else if (outBody)
    {
        if (!ReadBodyFromFileLoc(file, recOff + kRecordHeaderBytes + headerSize,
                                 unpackedSize, compressedSize, outBody))
        {
            return false;
        }
    }
    return true;
}

bool ReadStreamedObjectBody(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId,
                            uint32_t* outClassCrc, std::vector<uint8_t>* outBody)
{
    return ReadStreamedObjectRecord(file, index, linkId, outClassCrc, nullptr, outBody);
}

bool ReadStreamedObjectBody(const char* path, const StreamIndexTable& index, uint32_t linkId,
                            uint32_t* outClassCrc, std::vector<uint8_t>* outBody)
{
    StreamArchiveFile file;
    if (!file.Open(path))
        return false;
    return ReadStreamedObjectRecord(file, index, linkId, outClassCrc, nullptr, outBody);
}

// The bank keeps a body packed only if that saves space, and a record of a texture has no header. So one that takes the
// sectors of its full size is not packed. Below one or two sectors that does not tell: such a small one is read whole.
bool ReadUnpackedBitmapPart(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t linkId, int32_t pixelBytes,
                            size_t skip, size_t bytes, std::vector<uint8_t>* out)
{
    constexpr int32_t kLeastBytes = 32 * 1024;
    uint32_t sector = 0u, sectors = 0u;
    if (gTextureTail.get() <= 0 || index.header.isLegacy07 || pixelBytes < kLeastBytes ||
        skip + bytes > static_cast<size_t>(pixelBytes) || !index.FindObjectSector(linkId, &sector, &sectors))
        return false;
    const uint64_t sectorBytes = index.sectorBytes ? index.sectorBytes : kSectorBytes;
    const uint64_t recordBytes = kRecordHeaderBytes + static_cast<uint64_t>(pixelBytes);
    if (sectors != (recordBytes + sectorBytes - 1u) / sectorBytes)
        return false;
    out->resize(bytes);
    if (file.ReadAt(sector * sectorBytes + kRecordHeaderBytes + skip, out->data(), bytes))
        return true;
    std::vector<uint8_t>().swap(*out);
    return false;
}

// ---------------------------------------------------------------------------------------------------------
// 3. Cross-Archive SharedArchiveCatalog
// ---------------------------------------------------------------------------------------------------------

void SharedArchiveCatalog::Clear()
{
    for (size_t i = 0u; i < providers_.size(); ++i)
        delete providers_[i];
    providers_.clear();
    bitmaps_.clear();
    bitmapIndex_.clear();
    materials_.clear();
    materialIndex_.clear();
    materialAnimIndex_.clear();
    materialNameIndex_.clear();
    materialObjs_.clear();
    materialObjGroupIndex_.clear();
}

bool SharedArchiveCatalog::AddArchive(const char* dpcPath, uint32_t* outProviderIndex)
{
    if (!dpcPath || dpcPath[0] == '\0')
        return false;

    ProviderArchive* prov = new (std::nothrow) ProviderArchive();
    if (!prov)
        return false;
    prov->path = dpcPath;
    if (!prov->file.Open(dpcPath) || !ReadStreamArchiveHeader(prov->file, &prov->header))
    {
        delete prov;
        return false;
    }

    if (prov->header.streamIndexSectors > 0u)
    {
        if (!LoadStreamIndexFromOpenFile(prov->file, &prov->streamIndex))
        {
            delete prov;
            return false;
        }
        prov->hasStreamIndex = true;
    }

    const uint32_t provIdx = static_cast<uint32_t>(providers_.size());
    const bool leg = prov->header.isLegacy07;

    // Stream through resident blocks reading ONLY 24-byte object headers + target metadata (never loading pixel bodies
    // or huge unrelated blocks like 17 MB GwRoad_Z into RAM!).
    std::vector<uint8_t> hdrBuf;
    std::vector<uint8_t> bodyBuf;
    prov->file.ReadAhead(kIndexReadAheadBytes); // else one read of the device per record

    for (uint32_t b = 0u; b < prov->header.blockCount; ++b)
    {
        const StreamBlockHeaderInfo& blk = prov->header.blocks[b];
        uint64_t pos = blk.fileOffset;
        const uint64_t blockEnd = blk.fileOffset + blk.dataBytes;

        for (uint32_t o = 0u; o < blk.objectCount; ++o)
        {
            if (pos + kRecordHeaderBytes > blockEnd)
            {
                delete prov;
                return false;
            }
            uint8_t recHdr[kRecordHeaderBytes];
            if (!prov->file.ReadAt(pos, recHdr, sizeof(recHdr)))
            {
                delete prov;
                return false;
            }
            const uint32_t dataSize       = Rd32(recHdr + 0x00u);
            const uint32_t headerSize     = Rd32(recHdr + 0x04u);
            const uint32_t unpackedSize   = Rd32(recHdr + 0x08u);
            const uint32_t compressedSize = Rd32(recHdr + 0x0Cu);
            const uint32_t classCrc       = Rd32(recHdr + 0x10u);
            const uint32_t linkId         = Rd32(recHdr + 0x14u);

            if (headerSize > dataSize || pos + kRecordHeaderBytes + dataSize > blockEnd)
            {
                delete prov;
                return false;
            }
            const uint64_t hdrOff = pos + kRecordHeaderBytes;
            const uint64_t bodyOff = hdrOff + headerSize;
            pos += kRecordHeaderBytes + dataSize;

            if (classCrc == kClassCrcBitmapZ)
            {
                if (headerSize == 0u)
                    continue;
                hdrBuf.resize(headerSize);
                if (!prov->file.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                    continue;
                DpcBitmap tmp;
                tmp.linkId = linkId;
                if (!ParseBitmapHeaderPayload(hdrBuf.data(), hdrBuf.size(), &tmp, leg))
                    continue;

                IndexedBitmap ibm;
                ibm.providerIdx = provIdx;
                ibm.linkId = linkId;
                ibm.nameCrc = tmp.nameCrc;
                ibm.kind = tmp.kind;
                ibm.width = tmp.width;
                ibm.height = tmp.height;
                ibm.declaredDataSize = tmp.declaredDataSize;
                ibm.filterFlags = tmp.filterFlags;
                ibm.lodBias = tmp.lodBias;
                ibm.mipsMinusOne = tmp.mipsMinusOne;
                ibm.formatCode = tmp.formatCode;
                memcpy(ibm.rawHeader28, tmp.rawHeader28, sizeof(ibm.rawHeader28));
                ibm.isLegacy07 = leg;
                ibm.hasInlineBody = (unpackedSize > 0u || compressedSize > 0u);
                ibm.inlineBodyOffset = bodyOff;
                ibm.inlineUnpackedSize = unpackedSize;
                ibm.inlineCompressedSize = compressedSize;

                auto it = bitmapIndex_.find(linkId);
                if (it == bitmapIndex_.end())
                {
                    bitmapIndex_.emplace(linkId, static_cast<uint32_t>(bitmaps_.size()));
                    bitmaps_.push_back(ibm);
                }
                else
                {
                    // Prefer an entry that actually has a body (inline or streamed) over a header-only stub.
                    IndexedBitmap& existing = bitmaps_[it->second];
                    const bool existingHasStream =
                        providers_[existing.providerIdx]->hasStreamIndex &&
                        providers_[existing.providerIdx]->streamIndex.FindObjectSector(linkId, nullptr);
                    const bool newHasBody = ibm.hasInlineBody ||
                        (prov->hasStreamIndex && prov->streamIndex.FindObjectSector(linkId, nullptr));
                    if (!existing.hasInlineBody && !existingHasStream && newHasBody)
                        existing = ibm;
                }
            }
            else if (classCrc == kClassCrcMaterialZ)
            {
                if (headerSize < 4u || (unpackedSize == 0u && compressedSize == 0u))
                    continue;
                hdrBuf.resize(headerSize);
                if (!prov->file.ReadAt(hdrOff, hdrBuf.data(), headerSize) ||
                    !ReadBodyFromFileLoc(prov->file, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                {
                    continue;
                }
                DpcMaterial dm;
                dm.linkId = linkId;
                if (!ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &dm.nameCrc) ||
                    !ParseMaterialPayload(bodyBuf.data(), bodyBuf.size(), &dm, leg))
                {
                    continue;
                }
                if (materialIndex_.find(linkId) == materialIndex_.end())
                {
                    IndexedMaterial im;
                    im.linkId = dm.linkId;
                    im.nameCrc = dm.nameCrc;
                    memcpy(im.rawParams, dm.rawParams, sizeof(im.rawParams));
                    im.diffuse = dm.diffuse;
                    im.opacity = dm.opacity;
                    im.emissive = dm.emissive;
                    im.flags = dm.flags;
                    memcpy(im.textureLinkIds, dm.textureLinkIds, sizeof(im.textureLinkIds));
                    materialIndex_.emplace(linkId, static_cast<uint32_t>(materials_.size()));
                    materials_.push_back(im);
                }
            }
            else if (classCrc == kClassCrcMaterialAnimZ)
            {
                if (unpackedSize == 0u && compressedSize == 0u)
                    continue;
                if (!ReadBodyFromFileLoc(prov->file, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                    continue;
                MaterialAnimLink ma;
                ma.animLinkId = linkId;
                if (ParseMaterialAnimPayload(bodyBuf.data(), bodyBuf.size(), &ma) && ma.matLinkId != 0u)
                {
                    materialAnimIndex_.emplace(linkId, ma.matLinkId);
                    // The header holds the name scripts use for the material (0x0067A6C0 looks it up).
                    uint8_t name[4];
                    if (headerSize >= 4u && prov->file.ReadAt(hdrOff, name, sizeof(name)))
                        materialNameIndex_.emplace(Rd32(name), ma.matLinkId);
                }
            }
            else if ((classCrc == kClassCrcNodeZ || classCrc == kClassCrcLodZ || classCrc == kClassCrcMeshZ ||
                      classCrc == kClassCrcUserDefineZ) && (unpackedSize > 0u || compressedSize > 0u))
            {
                prov->residentObjects.push_back({linkId, classCrc, bodyOff, unpackedSize, compressedSize});
            }
            else if (classCrc == kClassCrcMaterialObjZ && !leg)
            {
                if (headerSize < 4u || (unpackedSize == 0u && compressedSize == 0u))
                    continue;
                hdrBuf.resize(headerSize);
                if (!prov->file.ReadAt(hdrOff, hdrBuf.data(), headerSize) ||
                    !ReadBodyFromFileLoc(prov->file, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                {
                    continue;
                }
                DpcMaterialObj mo;
                mo.linkId = linkId;
                if (ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &mo.nameCrc) &&
                    ParseMaterialObjPayload(bodyBuf.data(), bodyBuf.size(), &mo))
                {
                    const uint32_t moIdx = static_cast<uint32_t>(materialObjs_.size());
                    for (uint32_t ei = 0u; ei < static_cast<uint32_t>(mo.entries.size()); ++ei)
                    {
                        const uint32_t keyCrc = mo.entries[ei].keyCrc;
                        if (keyCrc != 0u && materialObjGroupIndex_.find(keyCrc) == materialObjGroupIndex_.end())
                            materialObjGroupIndex_.emplace(keyCrc, IndexedMaterialObjGroup{moIdx, ei});
                    }
                    materialObjs_.push_back(static_cast<DpcMaterialObj&&>(mo));
                }
            }
        }
    }

    std::stable_sort(prov->residentObjects.begin(), prov->residentObjects.end(),
                     [](const ResidentObject& a, const ResidentObject& b) { return a.linkId < b.linkId; });
    FitToSize(prov->residentObjects);
    prov->file.ReadAhead(0u);

    providers_.push_back(prov);
    if (outProviderIndex)
        *outProviderIndex = provIdx;
    return true;
}

void SharedArchiveCatalog::KeepBlocks(size_t blocks)
{
    for (const auto& provider : providers_)
        provider->file.KeepBlocks(blocks);
}

size_t SharedArchiveCatalog::estimatedMemoryBytes() const
{
    size_t total = 0u;
    for (size_t i = 0u; i < providers_.size(); ++i)
    {
        total += sizeof(ProviderArchive) + providers_[i]->path.size() +
                 providers_[i]->residentObjects.size() * sizeof(ResidentObject);
        if (providers_[i]->hasStreamIndex)
            total += providers_[i]->streamIndex.EstimatedMemoryBytes();
    }
    total += bitmaps_.size() * sizeof(IndexedBitmap);
    total += bitmapIndex_.size() * (sizeof(uint32_t) * 2u + sizeof(void*));
    total += materials_.size() * sizeof(IndexedMaterial);
    total += materialIndex_.size() * (sizeof(uint32_t) * 2u + sizeof(void*));
    total += (materialAnimIndex_.size() + materialNameIndex_.size()) * (sizeof(uint32_t) * 2u + sizeof(void*));
    for (size_t i = 0u; i < materialObjs_.size(); ++i)
    {
        total += sizeof(DpcMaterialObj);
        for (size_t e = 0u; e < materialObjs_[i].entries.size(); ++e)
            total += sizeof(DpcMaterialObjEntry) + materialObjs_[i].entries[e].linkIds.size() * sizeof(uint32_t);
    }
    total += materialObjGroupIndex_.size() * (sizeof(uint32_t) + sizeof(IndexedMaterialObjGroup) + sizeof(void*));
    return total;
}

const StreamIndexTable* SharedArchiveCatalog::providerStreamIndex(uint32_t providerIdx) const
{
    if (providerIdx >= providers_.size() || !providers_[providerIdx]->hasStreamIndex)
        return nullptr;
    return &providers_[providerIdx]->streamIndex;
}

bool SharedArchiveCatalog::HasBitmap(uint32_t linkId) const
{
    return linkId != 0u && bitmapIndex_.find(linkId) != bitmapIndex_.end();
}

uint32_t SharedArchiveCatalog::FindFirstCubemapLinkId() const
{
    for (size_t i = 0u; i < bitmaps_.size(); ++i)
    {
        if (bitmaps_[i].kind == 2u && bitmaps_[i].linkId != 0u)
            return bitmaps_[i].linkId;
    }
    return 0u;
}

bool SharedArchiveCatalog::FetchBitmapByLinkId(uint32_t linkId, DpcBitmap* out, int32_t maxDim) const
{
    if (linkId == 0u || !out)
        return false;

    const auto it = bitmapIndex_.find(linkId);
    if (it == bitmapIndex_.end())
        return false;

    const IndexedBitmap& ibm = bitmaps_[it->second];
    if (ibm.providerIdx >= providers_.size())
        return false;
    const ProviderArchive& prov = *providers_[ibm.providerIdx];

    *out = DpcBitmap();
    out->linkId = ibm.linkId;
    out->nameCrc = ibm.nameCrc;
    out->kind = ibm.kind;
    out->width = ibm.width;
    out->height = ibm.height;
    out->declaredDataSize = ibm.declaredDataSize;
    out->filterFlags = ibm.filterFlags;
    out->lodBias = ibm.lodBias;
    out->mipsMinusOne = ibm.mipsMinusOne;
    out->formatCode = ibm.formatCode;
    memcpy(out->rawHeader28, ibm.rawHeader28, sizeof(out->rawHeader28));
    out->headerLoaded = true;
    if (maxDim > 0 && !ibm.hasInlineBody && prov.hasStreamIndex && ReadBitmapTail(prov.file, prov.streamIndex, maxDim, out))
        return true;

    std::vector<uint8_t> body;
    bool gotBody = false;
    if (ibm.hasInlineBody)
    {
        gotBody = ReadBodyFromFileLoc(prov.file, ibm.inlineBodyOffset,
                                      ibm.inlineUnpackedSize, ibm.inlineCompressedSize, &body);
    }
    else if (prov.hasStreamIndex)
    {
        uint32_t cls = 0u;
        if (ReadStreamedObjectBody(prov.file, prov.streamIndex, linkId, &cls, &body) &&
            cls == kClassCrcBitmapZ)
        {
            gotBody = true;
        }
    }

    // Fallback: search other providers' +0x720 stream indices if the header came from one archive and body from another.
    if (!gotBody)
    {
        for (size_t pi = 0u; pi < providers_.size(); ++pi)
        {
            if (pi == ibm.providerIdx || !providers_[pi]->hasStreamIndex)
                continue;
            uint32_t cls = 0u;
            if (ReadStreamedObjectBody(providers_[pi]->file, providers_[pi]->streamIndex, linkId, &cls, &body) &&
                cls == kClassCrcBitmapZ)
            {
                gotBody = true;
                break;
            }
        }
    }

    if (!gotBody)
        return false;
    return ParseBitmapPayload(body.data(), body.size(), out, ibm.isLegacy07);
}

uint32_t SharedArchiveCatalog::FindMaterialLinkByName(uint32_t nameCrc) const
{
    const auto it = materialNameIndex_.find(nameCrc);
    return it != materialNameIndex_.end() ? it->second : 0u;
}

uint32_t SharedArchiveCatalog::ResolveMaterialAnimLinkId(uint32_t linkIdOrAnimId) const
{
    if (linkIdOrAnimId == 0u)
        return 0u;
    const auto it = materialAnimIndex_.find(linkIdOrAnimId);
    return (it != materialAnimIndex_.end()) ? it->second : linkIdOrAnimId;
}

bool SharedArchiveCatalog::FindMaterialByLinkId(uint32_t linkIdOrAnimId, DpcMaterial* out) const
{
    if (linkIdOrAnimId == 0u || !out)
        return false;
    uint32_t matLink = linkIdOrAnimId;
    auto it = materialIndex_.find(matLink);
    if (it == materialIndex_.end())
    {
        matLink = ResolveMaterialAnimLinkId(linkIdOrAnimId);
        it = materialIndex_.find(matLink);
        if (it == materialIndex_.end())
            return false;
    }

    const IndexedMaterial& im = materials_[it->second];
    *out = DpcMaterial();
    out->linkId = im.linkId;
    out->nameCrc = im.nameCrc;
    out->bodyLoaded = true;
    memcpy(out->rawParams, im.rawParams, sizeof(out->rawParams));
    out->diffuse = im.diffuse;
    out->opacity = im.opacity;
    out->emissive = im.emissive;
    out->flags = im.flags;
    memcpy(out->textureLinkIds, im.textureLinkIds, sizeof(out->textureLinkIds));
    return true;
}

bool SharedArchiveCatalog::FindMaterialObjGroup(uint32_t groupNameCrc,
                                                std::vector<uint32_t>* outMaterialLinkIds) const
{
    if (groupNameCrc == 0u || !outMaterialLinkIds)
        return false;
    const auto it = materialObjGroupIndex_.find(groupNameCrc);
    if (it == materialObjGroupIndex_.end())
        return false;
    const IndexedMaterialObjGroup& g = it->second;
    if (g.materialObjIdx >= materialObjs_.size() || g.entryIdx >= materialObjs_[g.materialObjIdx].entries.size())
        return false;
    *outMaterialLinkIds = materialObjs_[g.materialObjIdx].entries[g.entryIdx].linkIds;
    return true;
}

bool SharedArchiveCatalog::FindMaterialObjGroupByName(const char* groupName,
                                                      std::vector<uint32_t>* outMaterialLinkIds) const
{
    if (!groupName || groupName[0] == '\0')
        return false;
    return FindMaterialObjGroup(DpcNameId(groupName), outMaterialLinkIds);
}

bool SharedArchiveCatalog::FetchStreamedObjectByLinkId(uint32_t linkId, uint32_t* outClassCrc,
                                                       std::vector<uint8_t>* outBody) const
{
    if (linkId == 0u || !outBody)
        return false;
    for (size_t i = 0u; i < providers_.size(); ++i)
    {
        if (providers_[i]->hasStreamIndex &&
            ReadStreamedObjectBody(providers_[i]->file, providers_[i]->streamIndex, linkId, outClassCrc, outBody))
            return true;
    }
    for (size_t i = 0u; i < providers_.size(); ++i)
    {
        const std::vector<ResidentObject>& objects = providers_[i]->residentObjects;
        const auto it = std::lower_bound(objects.begin(), objects.end(), linkId,
                                         [](const ResidentObject& o, uint32_t id) { return o.linkId < id; });
        if (it == objects.end() || it->linkId != linkId ||
            !ReadBodyFromFileLoc(providers_[i]->file, it->bodyOffset, it->unpackedSize, it->compressedSize, outBody))
            continue;
        if (outClassCrc)
            *outClassCrc = it->classCrc;
        return true;
    }
    return false;
}

uint32_t SharedArchiveCatalog::BackfillMissingSceneBitmaps(DpcScene* targetScene,
                                                           uint32_t maxBitmapsToFetch,
                                                           uint32_t maxFetchBytes,
                                                           uint32_t* outResolvedCount,
                                                           uint32_t* outBytesFetched) const
{
    if (outResolvedCount)
        *outResolvedCount = 0u;
    if (outBytesFetched)
        *outBytesFetched = 0u;
    if (!targetScene || maxBitmapsToFetch == 0u || maxFetchBytes == 0u)
        return 0u;

    // Build fast map of existing bitmaps in targetScene.
    std::unordered_map<uint32_t, size_t> existingIdx;
    existingIdx.reserve(targetScene->bitmaps.size());
    for (size_t i = 0u; i < targetScene->bitmaps.size(); ++i)
        existingIdx[targetScene->bitmaps[i].linkId] = i;

    std::vector<uint32_t> missingIds;
    std::unordered_set<uint32_t> seenMissing;
    for (size_t mi = 0u; mi < targetScene->materials.size(); ++mi)
    {
        const DpcMaterial& mat = targetScene->materials[mi];
        for (int s = 0; s < 8; ++s)
        {
            const uint32_t tid = mat.textureLinkIds[s];
            if (tid == 0u || seenMissing.count(tid) != 0u)
                continue;
            const auto it = existingIdx.find(tid);
            if (it != existingIdx.end() && targetScene->bitmaps[it->second].bodyLoaded &&
                !targetScene->bitmaps[it->second].pixels.empty())
            {
                continue;
            }
            seenMissing.insert(tid);
            missingIds.push_back(tid);
        }
    }

    uint32_t resolved = 0u;
    uint32_t bytesFetched = 0u;
    for (size_t i = 0u; i < missingIds.size() && resolved < maxBitmapsToFetch; ++i)
    {
        const uint32_t tid = missingIds[i];
        DpcBitmap fetched;
        if (!FetchBitmapByLinkId(tid, &fetched) || !fetched.bodyLoaded || fetched.pixels.empty())
            continue;
        const uint64_t sz = fetched.pixels.size();
        if (sz > static_cast<uint64_t>(maxFetchBytes - bytesFetched))
            continue; // Respect memory cap while still allowing smaller textures

        const auto it = existingIdx.find(tid);
        if (it != existingIdx.end())
        {
            targetScene->bitmaps[it->second] = static_cast<DpcBitmap&&>(fetched);
        }
        else
        {
            existingIdx[tid] = targetScene->bitmaps.size();
            targetScene->bitmaps.push_back(static_cast<DpcBitmap&&>(fetched));
        }
        bytesFetched += static_cast<uint32_t>(sz);
        ++resolved;
    }

    if (outResolvedCount)
        *outResolvedCount = resolved;
    if (outBytesFetched)
        *outBytesFetched = bytesFetched;
    return resolved;
}

// ---------------------------------------------------------------------------------------------------------
// 4. SeadHandle_Z & WorldRef_Z Parsers
// ---------------------------------------------------------------------------------------------------------

bool ParseSeadGridBuffer(const uint8_t* data, size_t size, size_t* inOutPos, SeadGrid* out)
{
    if (!data || !inOutPos || !out || *inOutPos > size)
        return false;

    BufReader r{data, size, *inOutPos};
    SeadGrid g;
    if (!r.f32(&g.header.minX) ||
        !r.f32(&g.header.minZ) ||
        !r.f32(&g.header.firstTileMaxX) ||
        !r.f32(&g.header.firstTileMaxZ) ||
        !r.f32(&g.header.invSpanX) ||
        !r.f32(&g.header.invSpanZ) ||
        !r.u32(&g.header.gridW) ||
        !r.u32(&g.header.gridH) ||
        !r.f32(&g.header.subStepX) ||
        !r.f32(&g.header.subStepZ) ||
        !r.f32(&g.header.invSubStepX) ||
        !r.f32(&g.header.invSubStepZ) ||
        !r.u32(&g.header.maskX) ||
        !r.u32(&g.header.maskZ) ||
        !r.i32(&g.header.firstFreeEntry) ||
        !r.u32(&g.header.freeEntryCount))
    {
        return false;
    }

    uint32_t gridCellCount = 0u;
    if (!r.u32(&gridCellCount) || gridCellCount > kMaxSanityArray ||
        !r.has(static_cast<size_t>(gridCellCount) * 4u))
    {
        return false;
    }
    g.cellHeads.resize(gridCellCount);
    for (uint32_t i = 0u; i < gridCellCount; ++i)
        g.cellHeads[i] = RdI32(data + r.pos + static_cast<size_t>(i) * 4u);
    r.pos += static_cast<size_t>(gridCellCount) * 4u;

    uint32_t entryCount = 0u;
    if (!r.u32(&entryCount) || entryCount > kMaxSanityArray ||
        !r.has(static_cast<size_t>(entryCount) * 24u))
    {
        return false;
    }
    g.entries.resize(entryCount);
    g.activeEntryCount = 0u;
    for (uint32_t i = 0u; i < entryCount; ++i)
    {
        const uint8_t* ep = data + r.pos + static_cast<size_t>(i) * 24u;
        SeadEntryDisk& e = g.entries[i];
        e.nextEntryInCell = RdI32(ep + 0x00u);
        e.prevEntryInCell = RdI32(ep + 0x04u);
        e.nextEntryOfNode = RdI32(ep + 0x08u);
        e.cellIndex = RdI32(ep + 0x0Cu);
        e.packedTileCoords = Rd32(ep + 0x10u);
        e.nodeLinkId = Rd32(ep + 0x14u);
        if (e.nodeLinkId != 0u && e.cellIndex >= 0)
            ++g.activeEntryCount;
    }
    r.pos += static_cast<size_t>(entryCount) * 24u;

    *inOutPos = r.pos;
    *out = static_cast<SeadGrid&&>(g);
    return true;
}

bool ParseWorldSeadGrids(const uint8_t* worldBody, size_t size,
                         SeadGrid* outDisplaySead, SeadGrid* outCollideSead)
{
    if (!worldBody || size < 32u)
        return false;

    BufReader r{worldBody, size, 0u};
    // WorldResources_Z header: 6*u32 + u32 resCount + u32[resCount] + u32 scriptLen + char[scriptLen].
    if (!r.skip(24u))
        return false;
    uint32_t resCount = 0u;
    if (!r.u32(&resCount) || resCount > kMaxSanityArray || !r.skip(static_cast<size_t>(resCount) * 4u))
        return false;
    uint32_t scriptLen = 0u;
    if (!r.u32(&scriptLen) || !r.skip(scriptLen))
        return false;

    size_t pos = r.pos;
    SeadGrid disp;
    SeadGrid coll;
    if (!ParseSeadGridBuffer(worldBody, size, &pos, &disp))
        return false;
    if (!ParseSeadGridBuffer(worldBody, size, &pos, &coll))
        return false;

    if (outDisplaySead)
        *outDisplaySead = static_cast<SeadGrid&&>(disp);
    if (outCollideSead)
        *outCollideSead = static_cast<SeadGrid&&>(coll);
    return true;
}

void SeadGrid::WorldToCell(float x, float z, int32_t* outTileX, int32_t* outTileZ,
                           uint32_t* outCellX, uint32_t* outCellZ) const
{
    if (!valid())
    {
        if (outTileX) *outTileX = 0;
        if (outTileZ) *outTileZ = 0;
        if (outCellX) *outCellX = 0u;
        if (outCellZ) *outCellZ = 0u;
        return;
    }

    if (usesHashedTiles())
    {
        const int32_t tx = static_cast<int32_t>(floorf((x - header.minX) * header.invSubStepX));
        const int32_t tz = static_cast<int32_t>(floorf((z - header.minZ) * header.invSubStepZ));
        const uint32_t cx = static_cast<uint32_t>(tx) & header.maskX;
        const uint32_t cz = static_cast<uint32_t>(tz) & header.maskZ;
        if (outTileX) *outTileX = tx;
        if (outTileZ) *outTileZ = tz;
        if (outCellX) *outCellX = cx;
        if (outCellZ) *outCellZ = cz;
    }
    else
    {
        int32_t cx = static_cast<int32_t>(floorf((x - header.minX) * header.invSpanX * static_cast<float>(header.gridW)));
        int32_t cz = static_cast<int32_t>(floorf((z - header.minZ) * header.invSpanZ * static_cast<float>(header.gridH)));
        if (cx < 0) cx = 0;
        if (cz < 0) cz = 0;
        if (cx >= static_cast<int32_t>(header.gridW)) cx = static_cast<int32_t>(header.gridW) - 1;
        if (cz >= static_cast<int32_t>(header.gridH)) cz = static_cast<int32_t>(header.gridH) - 1;
        if (outTileX) *outTileX = cx;
        if (outTileZ) *outTileZ = cz;
        if (outCellX) *outCellX = static_cast<uint32_t>(cx);
        if (outCellZ) *outCellZ = static_cast<uint32_t>(cz);
    }
}

uint32_t SeadGrid::QueryNeighborhood(float x, float z, int32_t radiusCells,
                                     std::vector<uint32_t>* outNodeLinkIds,
                                     std::vector<uint32_t>* outActiveCellIndices) const
{
    if (outNodeLinkIds)
        outNodeLinkIds->clear();
    if (outActiveCellIndices)
        outActiveCellIndices->clear();
    if (!valid())
        return 0u;
    if (radiusCells < 0)
        radiusCells = 0;

    int32_t baseTileX = 0;
    int32_t baseTileZ = 0;
    uint32_t baseCellX = 0u;
    uint32_t baseCellZ = 0u;
    WorldToCell(x, z, &baseTileX, &baseTileZ, &baseCellX, &baseCellZ);

    const bool hashed = usesHashedTiles();
    std::unordered_set<uint32_t> seenNodes;
    std::unordered_set<uint32_t> seenCells;

    for (int32_t dz = -radiusCells; dz <= radiusCells; ++dz)
    {
        for (int32_t dx = -radiusCells; dx <= radiusCells; ++dx)
        {
            const int32_t qtx = baseTileX + dx;
            const int32_t qtz = baseTileZ + dz;
            uint32_t qcx = 0u;
            uint32_t qcz = 0u;
            if (hashed)
            {
                if (qtx < 0 || qtz < 0 || qtx > 0xFFFF || qtz > 0xFFFF)
                    continue;
                qcx = static_cast<uint32_t>(qtx) & header.maskX;
                qcz = static_cast<uint32_t>(qtz) & header.maskZ;
            }
            else
            {
                if (qtx < 0 || qtz < 0 ||
                    qtx >= static_cast<int32_t>(header.gridW) ||
                    qtz >= static_cast<int32_t>(header.gridH))
                {
                    continue;
                }
                qcx = static_cast<uint32_t>(qtx);
                qcz = static_cast<uint32_t>(qtz);
            }

            const uint32_t cellIdx = qcz * header.gridW + qcx;
            if (cellIdx >= cellHeads.size())
                continue;
            if (outActiveCellIndices && seenCells.insert(cellIdx).second)
                outActiveCellIndices->push_back(cellIdx);

            const uint32_t wantedPacked =
                (static_cast<uint32_t>(qtz & 0xFFFF) << 16) | static_cast<uint32_t>(qtx & 0xFFFF);

            int32_t cur = cellHeads[cellIdx];
            size_t guard = 0u;
            while (cur >= 0 && static_cast<size_t>(cur) < entries.size() && guard < entries.size())
            {
                const SeadEntryDisk& e = entries[static_cast<size_t>(cur)];
                if (e.nodeLinkId != 0u)
                {
                    const bool match = !hashed || (e.packedTileCoords == wantedPacked);
                    if (match && seenNodes.insert(e.nodeLinkId).second)
                    {
                        if (outNodeLinkIds)
                            outNodeLinkIds->push_back(e.nodeLinkId);
                    }
                }
                cur = e.nextEntryInCell;
                ++guard;
            }
        }
    }
    return static_cast<uint32_t>(seenNodes.size());
}

bool ParseWorldRefPayload(const uint8_t* data, size_t size, uint32_t linkId, uint32_t nameCrc, WorldRefDesc* out)
{
    if (!data || !out || size < 32u)
        return false;

    BufReader r{data, size, 0u};
    // WorldResources_Z: 6*u32 + u32 resCount + u32[resCount] + u32 scriptLen + char[scriptLen].
    if (!r.skip(24u))
        return false;
    uint32_t resCount = 0u;
    if (!r.u32(&resCount) || resCount > kMaxSanityArray || !r.skip(static_cast<size_t>(resCount) * 4u))
        return false;
    uint32_t scriptLen = 0u;
    if (!r.u32(&scriptLen) || !r.skip(scriptLen))
        return false;

    WorldRefDesc desc;
    desc.linkId = linkId;
    desc.nameCrc = nameCrc;

    if (!r.u32(&desc.obbCount) || desc.obbCount > kMaxSanityArray ||
        !r.skip(static_cast<size_t>(desc.obbCount) * 64u))
    {
        return false;
    }

    if (!r.f32(&desc.aabbMinX) ||
        !r.f32(&desc.aabbMinZ) ||
        !r.f32(&desc.aabbMaxX) ||
        !r.f32(&desc.aabbMaxZ) ||
        !r.f32(&desc.centerX) ||
        !r.f32(&desc.centerZ))
    {
        return false;
    }

    uint32_t c8 = 0u;
    if (!r.u32(&c8) || c8 > kMaxSanityArray || !r.skip(static_cast<size_t>(c8) * 8u))
        return false;

    uint32_t cmdLen = 0u;
    if (!r.u32(&cmdLen) || !r.has(cmdLen))
        return false;
    if (cmdLen > 0u)
    {
        size_t cleanLen = cmdLen;
        while (cleanLen > 0u && data[r.pos + cleanLen - 1u] == '\0')
            --cleanLen;
        desc.commandText.assign(reinterpret_cast<const char*>(data + r.pos), cleanLen);
        r.pos += cmdLen;
        ExtractOpenBfPath(desc.commandText, &desc.archiveRelPath, &desc.archiveBasename);
    }

    uint32_t c4 = 0u;
    if (!r.u32(&c4) || c4 > kMaxSanityArray || !r.skip(static_cast<size_t>(c4) * 4u))
        return false;

    if (!r.u32(&desc.tailWord))
        return false;

    *out = static_cast<WorldRefDesc&&>(desc);
    return r.pos == r.size;
}

WorldRefSelection SelectWorldRefs(const std::vector<WorldRefDesc>& refs, float x, float z, int32_t activeRace, bool jumped)
{
    WorldRefSelection s;
    std::vector<std::pair<float, uint32_t>> regions;
    for (uint32_t i = 0u; i < static_cast<uint32_t>(refs.size()); ++i)
    {
        if (refs[i].archiveBasename.empty())
            continue;
        if ((refs[i].objectFlags & kWorldRefRegion) != 0u)
            regions.push_back({hypotf(refs[i].centerX - x, refs[i].centerZ - z), i});
        else if (refs[i].streamedInRace > 0 && refs[i].streamedInRace == activeRace)
        {
            s.keep.push_back(i);
            s.load.push_back(i);
        }
    }
    std::sort(regions.begin(), regions.end());
    for (size_t i = 0u; i < regions.size() && i < kMaxRegionArchives; ++i)
    {
        const bool near = regions[i].first <= kRegionLoadDistance;
        if (near || !jumped)
            s.keep.push_back(regions[i].second);
        if (near)
            s.load.push_back(regions[i].second);
    }
    return s;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Usa1SectorStreamer
// ---------------------------------------------------------------------------------------------------------

// Reads and unpacks meshes and textures of placed objects beside the game thread. It only uses the tables of Open().
// Reads meshes and textures beside the frame loop, a few at a time.
constexpr uint32_t kMeshRoomBytes = 1024u * 1024u; // reading and unpacking one

// 1: the shadow casters of an archive know which of its textures have no holes and do without the alpha test there.
// 0: all are tested (as from d6fd741 to 0a6dff0). Read when an archive is loaded.
tune::Tunable gCasterSolid("castersolid", 1);
// Diagnosis, live: 1 = the tested casters of streamed archives are not drawn into the shadow map (2 and 4 elsewhere).
tune::Tunable gCasterSkip("casterskip", 0);
// 1: an archive read on the way is given to the GPU in pieces, like the map; 0: in one picture, as up to 2054eee2 (70 ms on the console).
tune::Tunable gCampSlices("campslices", 1);
// At a jump the memory of all that goes is free before the new place is read, and with less than so many MiB free after that (main and
// video memory) the camps left behind go, too. 0: these stay; -1: as up to c050a5ad. 48: the largest place takes 26, each of the two
// memories needs 8 that stay free (gxm_memory.cpp), 6 are a reserve.
tune::Tunable gLeaveCamps("leavecamps", 48);
tune::Tunable gPropCards("propcards", 1); // 0: no RotShape_Z of the props (tall grass, dust and smoke far away)
// Percent, 0 = off: casters whose texture has at least this much holes cast no shadow. Read when an archive is loaded.
// The holes are counted when a texture is loaded, and only with the switch on: set it from the start (perf.cfg or a preset). Switched on
// later, a texture that is already there counts as one without holes until it is loaded again.
tune::Tunable gCasterHoles("casterholes", 0);
struct Usa1SectorStreamer::Reader
{
    struct Item
    {
        ReadRequest what;
        bool ok = false, solid = false;
        bool noRoom = false; // left out for now
        DpcMesh mesh;
        DpcBitmap bitmap;
    };
    std::vector<Item> items; // the links may be read while the job runs
    BackgroundJob job;       // last: its end comes before that of the items

    void Read(const Usa1SectorStreamer& from)
    {
        for (Item& item : items)
        {
            item.noRoom = !HeapHasRoom(item.what.isMesh ? kMeshRoomBytes : 2u * item.what.bytes, item.what.isMesh ? "mesh" : "texture");
            if (item.noRoom)
                continue;
            item.ok = item.what.isMesh ? from.LoadMeshOnDemand(item.what.link, &item.mesh) && item.mesh.bodyLoaded
                                       : from.FetchUsa1BitmapByLinkId(item.what.link, &item.bitmap, kStreamedBitmapDim) && item.bitmap.bodyLoaded &&
                                             !item.bitmap.pixels.empty();
            if (item.ok && !item.what.isMesh)
            {
                TrimStreamedBitmapToMaxDim(&item.bitmap, kStreamedBitmapDim);
                NoteSolidBitmap(&item.bitmap);
                item.solid = item.bitmap.solid;
            }
        }
    }
};

// 1: on the way an archive is read by a thread of its own, and the game thread takes it over when it is finished. 0: the game thread
// reads it, as it does after a jump.
tune::Tunable gArchAhead("archahead", 1);
struct Usa1SectorStreamer::ArchiveReader
{
    uint32_t worldRef = 0;
    std::vector<std::string> loaded;
    StreamedSubArchive* sub = nullptr; // of the job while it is busy
    uint32_t micros = 0;
    BackgroundJob job;                 // last: its end comes before that of the data
    ~ArchiveReader()
    {
        job.Stop();
        delete sub;
    }
};

Usa1SectorStreamer::Usa1SectorStreamer() = default;

Usa1SectorStreamer::~Usa1SectorStreamer()
{
    Close();
}

void Usa1SectorStreamer::Close()
{
    reader_.reset(); // reads the tables below
    archiveReader_.reset();
    archivesSettled_ = false;
    readQueue_.clear();
    usedMeshes_.clear();
    loadAll_ = true;
    collisionChanged_ = false;
#ifdef __vita__
    ReleaseAllGxmResources(boundRenderer_);
    UnregisterStreamerHandleTable(this);
    boundRenderer_ = nullptr;
#endif
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
        delete loadedSubArchives_[i];
    loadedSubArchives_.clear();
    ++residencySerial_;
    ++meshTableSerial_;
    loadedMeshes_.clear();
    loadedBitmaps_.clear();
    activeNodeIds_.clear();
    activeNodeDraws_.clear();
    placedDraws_.clear();
    searchStale_ = true;
    placedCards_.clear();
    placedOrder_.clear();
    placedEffects_.clear();
    placedFires_.clear();
    placedColliders_.clear();
    ++placedCollidersSerial_;
    namedObjects_.clear();
    namedObjectIndex_.clear();
    objectNodes_.clear();
    objectDraws_.clear();
    unavailable_.clear();
    farNodeIds_.clear();
    flybyNode_ = -1;
    activeWorldRefIndices_.clear();

    displaySead_ = SeadGrid();
    collideSead_ = SeadGrid();
    worldRefs_.clear();
    nodes_.clear();
    nodeLinkToIndex_.clear();
    lodMap_.clear();
    skinMap_.clear();
    skelMap_.clear();
    skinRigs_.clear();
    materialMap_.clear();
    rotShapeMap_.clear();
    residentBitmapIds_.clear();
    materialAnimMap_.clear();
    meshHeaderMap_.clear();
    bitmapHeaderMap_.clear();
    particleInstances_.clear();
    particleDefs_.clear();
    expectedEffects_.clear();
    propKinds_.clear();
    lodNameToLink_.clear();
    pieceDraws_.clear();

    streamIndex_ = StreamIndexTable();
    archiveHeader_ = StreamArchiveHeaderInfo();
    usa1File_.Close();
    usa1Path_.clear();
    worldDirPath_.clear();
    sharedCatalog_ = nullptr;
    telemetry_ = Usa1StreamTelemetry();
    lruTick_ = 0u;
    near_ = NearLists();
    isOpen_ = false;
}

bool Usa1SectorStreamer::Open(const char* usa1DpcPath, const char* worldDirPath,
                              const SharedArchiveCatalog* sharedCat,
                              const Usa1StreamBudget* budget)
{
    Close();
    if (!usa1DpcPath || usa1DpcPath[0] == '\0')
        return false;

    if (budget)
        budget_ = *budget;
    else
        budget_ = Usa1StreamBudget();

    sharedCatalog_ = sharedCat;
    usa1Path_ = usa1DpcPath;
    if (worldDirPath && worldDirPath[0] != '\0')
    {
        worldDirPath_ = worldDirPath;
    }
    else
    {
        const size_t slash = usa1Path_.find_last_of("/\\");
        worldDirPath_ = (slash == std::string::npos) ? "." : usa1Path_.substr(0u, slash);
    }

    if (!usa1File_.Open(usa1DpcPath) || !ReadStreamArchiveHeader(usa1File_, &archiveHeader_))
    {
        Close();
        return false;
    }

    if (archiveHeader_.streamIndexSectors > 0u)
    {
        if (!LoadStreamIndexFromOpenFile(usa1File_, &streamIndex_))
        {
            Close();
            return false;
        }
    }

    // Stream resident blocks record-by-record using 24-byte headers (never buffering 18 MB blocks or 660 MB clusters).
    const bool leg = archiveHeader_.isLegacy07;
    std::vector<uint8_t> hdrBuf;
    std::vector<uint8_t> bodyBuf;
    std::vector<WorldUserDefine> userDefines;
    StreamArchiveFile cloneFile; // Beside the WORLD directory
    const size_t parent = worldDirPath_.find_last_of("/\\");
    if (cloneFile.Open(((parent == std::string::npos ? "" : worldDirPath_.substr(0u, parent + 1u)) + "clone.tsc").c_str()))
    {
        std::vector<uint8_t> text(static_cast<size_t>(cloneFile.Size()));
        if (!text.empty() && cloneFile.ReadAt(0u, text.data(), text.size()))
            ParseCloneClasses(reinterpret_cast<const char*>(text.data()), text.size(), &propKinds_);
    }
    std::unordered_map<uint32_t, InlineBodyLoc> clips;
    usa1File_.ReadAhead(kIndexReadAheadBytes);

    for (uint32_t b = 0u; b < archiveHeader_.blockCount; ++b)
    {
        const StreamBlockHeaderInfo& blk = archiveHeader_.blocks[b];
        uint64_t pos = blk.fileOffset;
        const uint64_t blockEnd = blk.fileOffset + blk.dataBytes;

        for (uint32_t o = 0u; o < blk.objectCount; ++o)
        {
            if (pos + kRecordHeaderBytes > blockEnd)
            {
                Close();
                return false;
            }
            uint8_t recHdr[kRecordHeaderBytes];
            if (!usa1File_.ReadAt(pos, recHdr, sizeof(recHdr)))
            {
                Close();
                return false;
            }
            const uint32_t dataSize       = Rd32(recHdr + 0x00u);
            const uint32_t headerSize     = Rd32(recHdr + 0x04u);
            const uint32_t unpackedSize   = Rd32(recHdr + 0x08u);
            const uint32_t compressedSize = Rd32(recHdr + 0x0Cu);
            const uint32_t classCrc       = Rd32(recHdr + 0x10u);
            const uint32_t linkId         = Rd32(recHdr + 0x14u);

            if (headerSize > dataSize || pos + kRecordHeaderBytes + dataSize > blockEnd)
            {
                Close();
                return false;
            }
            const uint64_t hdrOff = pos + kRecordHeaderBytes;
            const uint64_t bodyOff = hdrOff + headerSize;
            pos += kRecordHeaderBytes + dataSize;

            if (classCrc == kClassCrcWorldZ)
            {
                if (ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                    ParseWorldSeadGrids(bodyBuf.data(), bodyBuf.size(), &displaySead_, &collideSead_);
            }
            else if (classCrc == kClassCrcWorldRefZ)
            {
                uint32_t nameCrc = 0u, objectFlags = 0u;
                if (headerSize >= 4u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                    {
                        ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &nameCrc);
                        if (headerSize >= 10u) // the header ends with u32 flags, u16 class id
                            objectFlags = Rd32(hdrBuf.data() + headerSize - 6u);
                    }
                }
                if (ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                {
                    WorldRefDesc wr;
                    const bool ok = ParseWorldRefPayload(bodyBuf.data(), bodyBuf.size(), linkId, nameCrc, &wr);
                    wr.objectFlags = objectFlags;
                    if (ok)
                        worldRefs_.push_back(static_cast<WorldRefDesc&&>(wr));
                }
            }
            else if (classCrc == kClassCrcNodeZ)
            {
                WorldNode wn;
                wn.linkId = linkId;
                if (headerSize >= 4u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                        ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &wn.nameCrc);
                }
                if (ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseNodePayload(bodyBuf.data(), bodyBuf.size(), &wn))
                {
                    nodeLinkToIndex_[linkId] = static_cast<uint32_t>(nodes_.size());
                    nodes_.push_back(static_cast<WorldNode&&>(wn));
                }
            }
            else if (classCrc == kClassCrcParticlesZ && !leg)
            {
                ParticlesDef pd;
                pd.linkId = linkId;
                hdrBuf.resize(headerSize);
                if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize) &&
                    ParseObjectHeaderPayload(hdrBuf.data(), hdrBuf.size(), &pd.header, nullptr, leg) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseParticlesPayload(bodyBuf.data(), bodyBuf.size(), &pd))
                {
                    particleDefs_[linkId] = static_cast<ParticlesDef&&>(pd);
                }
            }
            else if (classCrc == kClassCrcUserDefineZ)
            {
                WorldUserDefine ud;
                ud.linkId = linkId;
                if (ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseUserDefinePayload(bodyBuf.data(), bodyBuf.size(), &ud))
                {
                    userDefines.push_back(static_cast<WorldUserDefine&&>(ud));
                }
            }
            else if (classCrc == kClassCrcLodZ && !leg)
            {
                DpcLod lod;
                lod.linkId = linkId;
                if (headerSize > 0u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                        ParseObjectHeaderPayload(hdrBuf.data(), hdrBuf.size(), &lod.header, nullptr, leg);
                }
                if ((unpackedSize > 0u || compressedSize > 0u) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseLodPayload(bodyBuf.data(), bodyBuf.size(), &lod))
                {
                    lodMap_[linkId] = static_cast<DpcLod&&>(lod);
                }
            }
            else if (classCrc == kClassCrcSkinZ)
            {
                DpcSkin sk;
                sk.linkId = linkId;
                if (headerSize > 0u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                        ParseObjectHeaderPayload(hdrBuf.data(), hdrBuf.size(), &sk.header, nullptr, leg);
                }
                if ((unpackedSize > 0u || compressedSize > 0u) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseSkinPcPayload(bodyBuf.data(), bodyBuf.size(), &sk, leg))
                {
                    skinMap_[linkId] = static_cast<DpcSkin&&>(sk);
                }
            }
            else if (classCrc == kClassCrcSkelZ && !leg)
            {
                DpcSkel skel;
                skel.linkId = linkId;
                if (headerSize >= 4u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                        ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &skel.nameCrc);
                }
                if ((unpackedSize > 0u || compressedSize > 0u) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseSkelPayload(bodyBuf.data(), bodyBuf.size(), &skel))
                {
                    skelMap_[linkId] = static_cast<DpcSkel&&>(skel);
                }
            }
            else if (classCrc == kClassCrcAnimationZ && !leg)
            {
                clips[linkId] = {bodyOff, unpackedSize, compressedSize};
            }
            else if (classCrc == kClassCrcRotShapeZ && !leg)
            {
                WorldRotShape rs;
                rs.linkId = linkId;
                hdrBuf.resize(headerSize);
                if (headerSize > 0u && usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize) &&
                    ParseObjectHeaderPayload(hdrBuf.data(), hdrBuf.size(), &rs.header, nullptr, leg) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseRotShapePayload(bodyBuf.data(), bodyBuf.size(), rs.header.objectFlags, &rs))
                {
                    rotShapeMap_[linkId] = static_cast<WorldRotShape&&>(rs);
                }
            }
            else if (classCrc == kClassCrcMaterialZ)
            {
                DpcMaterial mat;
                mat.linkId = linkId;
                if (headerSize >= 4u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                        ParseNameHeader(hdrBuf.data(), hdrBuf.size(), leg, &mat.nameCrc);
                }
                if ((unpackedSize > 0u || compressedSize > 0u) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf) &&
                    ParseMaterialPayload(bodyBuf.data(), bodyBuf.size(), &mat, leg))
                {
                    materialMap_[linkId] = mat;
                }
            }
            else if (classCrc == kClassCrcMaterialAnimZ)
            {
                if ((unpackedSize > 0u || compressedSize > 0u) &&
                    ReadBodyFromFileLoc(usa1File_, bodyOff, unpackedSize, compressedSize, &bodyBuf))
                {
                    MaterialAnimLink ma;
                    ma.animLinkId = linkId;
                    if (ParseMaterialAnimPayload(bodyBuf.data(), bodyBuf.size(), &ma) && ma.matLinkId != 0u)
                        materialAnimMap_[linkId] = ma.matLinkId;
                }
            }
            else if (classCrc == kClassCrcMeshZ)
            {
                MeshHeaderStub stub;
                stub.linkId = linkId;
                if (headerSize > 0u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                    {
                        DpcMesh tmp;
                        tmp.linkId = linkId;
                        if (ParseMeshHeaderPayload(hdrBuf.data(), hdrBuf.size(), &tmp, leg))
                        {
                            stub.header = tmp.header;
                            stub.collisionBoxes = static_cast<std::vector<DpcCollisionBox>&&>(tmp.collisionBoxes);
                            stub.collisionSpheres = static_cast<std::vector<DpcCollisionSphere>&&>(tmp.collisionSpheres);
                        }
                    }
                }
                if (unpackedSize > 0u || compressedSize > 0u)
                {
                    stub.hasInlineBody = true;
                    stub.inlineLoc = {bodyOff, unpackedSize, compressedSize};
                }
                meshHeaderMap_[linkId] = stub;
            }
            else if (classCrc == kClassCrcBitmapZ)
            {
                if (headerSize > 0u)
                {
                    hdrBuf.resize(headerSize);
                    if (usa1File_.ReadAt(hdrOff, hdrBuf.data(), headerSize))
                    {
                        DpcBitmap tmp;
                        tmp.linkId = linkId;
                        if (ParseBitmapHeaderPayload(hdrBuf.data(), hdrBuf.size(), &tmp, leg))
                        {
                            BitmapHeaderStub stub;
                            stub.linkId = linkId;
                            stub.nameCrc = tmp.nameCrc;
                            stub.kind = tmp.kind;
                            stub.width = tmp.width;
                            stub.height = tmp.height;
                            stub.declaredDataSize = tmp.declaredDataSize;
                            stub.filterFlags = tmp.filterFlags;
                            stub.lodBias = tmp.lodBias;
                            stub.mipsMinusOne = tmp.mipsMinusOne;
                            stub.formatCode = tmp.formatCode;
                            memcpy(stub.rawHeader28, tmp.rawHeader28, sizeof(stub.rawHeader28));
                            if (unpackedSize > 0u || compressedSize > 0u)
                            {
                                stub.hasInlineBody = true;
                                stub.inlineLoc = {bodyOff, unpackedSize, compressedSize};
                            }
                            bitmapHeaderMap_[linkId] = stub;
                        }
                    }
                }
            }
        }
    }

    usa1File_.ReadAhead(0u);
    ResolveNodeConditions(&nodes_, userDefines);
    for (size_t i = 0u; i < nodes_.size() && flybyNode_ < 0; ++i)
        if (nodes_[i].nameCrc == kFlybyNodeName && nodes_[i].objectLinkId != 0u)
        {
            flybyNode_ = static_cast<int32_t>(i);
            nodes_[i].shownInRace = kNodeNeverShown;
        }
    for (WorldRefDesc& wr : worldRefs_)
        for (const WorldNode& n : nodes_)
            if (n.objectLinkId == wr.linkId && n.userDefineLinkId != 0u)
                for (const WorldUserDefine& ud : userDefines)
                    if (ud.linkId == n.userDefineLinkId)
                        wr.streamedInRace = RaceThatStreams(ud.text);
    for (const WorldNode& n : nodes_) // without the second flag it belongs to the objects that no world holds
        if (n.objectLinkId != 0u && (n.flags & kNodeFarVisible) != 0u && (n.flags & kNodeNotInDisplaySead) != 0u)
            farNodeIds_.push_back(n.linkId);
    for (const auto& kv : lodMap_)
        if (const auto kind = propKinds_.find(kv.second.header.nameCrc);
            kind != propKinds_.end() && kind->second != PropKind::Animated)
            lodNameToLink_[kv.second.header.nameCrc] = kv.first;
    std::unordered_map<uint32_t, const std::string*> commands;
    for (const WorldUserDefine& ud : userDefines)
        commands[ud.linkId] = &ud.text;
    for (auto& kv : lodMap_)
    {
        const auto it = commands.find(kv.second.worldRefLinkId);
        ClassifyProp(it != commands.end() ? *it->second : std::string(), &kv.second);
    }
    BuildSkinRigs(clips);
    for (auto& kv : lodMap_)
    {
        AddSkinBoxes(nullptr, &kv.second);
        for (const uint32_t part : kv.second.partLinkIds)
            if (const auto it = meshHeaderMap_.find(part); it != meshHeaderMap_.end())
            {
                std::vector<DpcCollisionBox>().swap(it->second.collisionBoxes); // only those of the Lod_Z count
                std::vector<DpcCollisionSphere>().swap(it->second.collisionSpheres);
            }
    }
    std::unordered_set<uint32_t> residentBitmaps;
    for (const auto& kv : rotShapeMap_)
    {
        for (const uint32_t link : kv.second.materialLinkIds)
        {
            const DpcMaterial* mat = FindMaterial(link);
            for (int slot = 0; mat && slot < 8; ++slot)
                if (mat->textureLinkIds[slot] != 0u && residentBitmaps.insert(mat->textureLinkIds[slot]).second)
                    residentBitmapIds_.push_back(mat->textureLinkIds[slot]);
        }
    }

    // The smokes of damaged vehicles are there from the start: nothing is read or allocated when one begins.
    // So is the dust under the transport helicopter, the last of them.
    for (uint32_t i = 0u; i < kMaxVehicleSmokes * 2u + 1u; ++i)
    {
        const auto def = particleDefs_.find(kVehicleSmokeNode + i == kFlightDustNode ? kFlightDustLinkId : kDamageSmokeLinkIds[i % 2u]);
        if (def == particleDefs_.end())
            continue;
        WorldParticleInstance smoke;
        smoke.nodeLinkId = kVehicleSmokeNode + i;
        smoke.def = &def->second;
        smoke.world.m[0] = smoke.world.m[5] = smoke.world.m[10] = smoke.world.m[15] = 1.0f;
        smoke.shownInRace = kNodeAlwaysShown;
        smoke.random = smoke.nodeLinkId;
        smoke.emitters.resize(def->second.emitters.size());
        for (size_t e = 0u; e < smoke.emitters.size(); ++e)
        {
            const ParticleEmitterDef& emitter = def->second.emitters[e];
            smoke.emitters[e].finished = true;
            smoke.emitters[e].particles.reserve(static_cast<size_t>(emitter.maxCount));
            const DpcMaterial* mat = FindMaterial(emitter.materialLinkId);
            if (mat && mat->textureLinkIds[0] != 0u && residentBitmaps.insert(mat->textureLinkIds[0]).second)
                residentBitmapIds_.push_back(mat->textureLinkIds[0]);
        }
        particleInstances_.push_back(static_cast<WorldParticleInstance&&>(smoke));
    }

    for (const uint32_t link : {kRetailWaterFoamBitmap, kRetailWaterNormalBitmap, kCarOcclusionBitmap})
        if (bitmapHeaderMap_.count(link) != 0u && residentBitmaps.insert(link).second)
            residentBitmapIds_.push_back(link);

    // Build parent/child links for Node_Z so SEAD queries can walk node subtrees cleanly.
    for (size_t i = 0u; i < nodes_.size(); ++i)
    {
        if (nodes_[i].parentLinkId != 0u)
        {
            const auto pit = nodeLinkToIndex_.find(nodes_[i].parentLinkId);
            if (pit != nodeLinkToIndex_.end())
                nodes_[i].parentIndex = static_cast<int32_t>(pit->second);
        }
        if (nodes_[i].headSonLinkId != 0u)
        {
            uint32_t childId = nodes_[i].headSonLinkId;
            size_t guard = 0u;
            while (childId != 0u && guard < 1024u)
            {
                const auto cit = nodeLinkToIndex_.find(childId);
                if (cit == nodeLinkToIndex_.end())
                    break;
                nodes_[i].childIndices.push_back(static_cast<int32_t>(cit->second));
                childId = nodes_[cit->second].nextLinkId;
                ++guard;
            }
        }
    }

#ifdef __vita__
    memset(fallbackMaterial_, 0, sizeof(fallbackMaterial_));
    const float white[4] = {0.82f, 0.80f, 0.76f, 1.0f};
    memcpy(fallbackMaterial_ + 0x0Cu, white, sizeof(white));
    const uint16_t bits1 = 1u;
    memcpy(fallbackMaterial_ + 0x44u, &bits1, 2u);
#endif

    isOpen_ = true;
    return true;
}

const WorldNode* Usa1SectorStreamer::FindNode(uint32_t linkId) const
{
    const auto it = nodeLinkToIndex_.find(linkId);
    return (it != nodeLinkToIndex_.end()) ? &nodes_[it->second] : nullptr;
}

const DpcMesh* Usa1SectorStreamer::FindLoadedMesh(uint32_t linkId) const
{
    const auto it = loadedMeshes_.find(linkId);
    return (it != loadedMeshes_.end()) ? &it->second.mesh : nullptr;
}

const DpcLod* Usa1SectorStreamer::FindLod(uint32_t linkId) const
{
    const auto it = lodMap_.find(linkId);
    return (it != lodMap_.end()) ? &it->second : nullptr;
}

uint32_t Usa1SectorStreamer::FindLodByName(const char* name) const
{
    const uint32_t id = DpcNameId(name);
    for (const auto& kv : lodMap_)
        if (kv.second.header.nameCrc == id)
            return kv.first;
    return 0u;
}

bool Usa1SectorStreamer::FindObject(uint32_t nodeLinkId, const WorldNode** node, const DpcLod** lod) const
{
    *node = FindNode(nodeLinkId);
    for (size_t i = 0u; i < placedColliders_.size() && !*node; ++i)
        if (placedColliders_[i].linkId == nodeLinkId)
            *node = &placedColliders_[i];
    *lod = *node ? FindLod((*node)->objectLinkId) : nullptr;
    for (size_t i = 0u; i < loadedSubArchives_.size() && !*node; ++i)
    {
        *node = loadedSubArchives_[i]->worldScene.FindNode(nodeLinkId);
        *lod = *node ? loadedSubArchives_[i]->geomScene.FindLod((*node)->objectLinkId) : nullptr;
    }
    return *node && *lod;
}

const DpcBitmap* Usa1SectorStreamer::FindLoadedBitmap(uint32_t linkId) const
{
    const auto it = loadedBitmaps_.find(linkId);
    return (it != loadedBitmaps_.end()) ? &it->second.bitmap : nullptr;
}

const DpcMaterial* Usa1SectorStreamer::FindMaterial(uint32_t linkIdOrAnimId) const
{
    if (linkIdOrAnimId == 0u)
        return nullptr;
    auto it = materialMap_.find(linkIdOrAnimId);
    if (it != materialMap_.end())
        return &it->second;
    const auto ait = materialAnimMap_.find(linkIdOrAnimId);
    if (ait != materialAnimMap_.end())
    {
        it = materialMap_.find(ait->second);
        if (it != materialMap_.end())
            return &it->second;
    }
    return nullptr;
}

const StreamedSubArchive* Usa1SectorStreamer::FindLoadedSubArchive(uint32_t worldRefLinkId) const
{
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
    {
        if (loadedSubArchives_[i]->worldRefLinkId == worldRefLinkId)
            return loadedSubArchives_[i];
    }
    return nullptr;
}

bool Usa1SectorStreamer::FetchUsa1BitmapByLinkId(uint32_t linkId, DpcBitmap* out, int32_t maxDim) const
{
    if (!isOpen_ || linkId == 0u || !out)
        return false;
    const auto it = bitmapHeaderMap_.find(linkId);
    if (it == bitmapHeaderMap_.end())
        return false;

    const BitmapHeaderStub& stub = it->second;
    *out = DpcBitmap();
    out->linkId = stub.linkId;
    out->nameCrc = stub.nameCrc;
    out->kind = stub.kind;
    out->width = stub.width;
    out->height = stub.height;
    out->declaredDataSize = stub.declaredDataSize;
    out->filterFlags = stub.filterFlags;
    out->lodBias = stub.lodBias;
    out->mipsMinusOne = stub.mipsMinusOne;
    out->formatCode = stub.formatCode;
    memcpy(out->rawHeader28, stub.rawHeader28, sizeof(out->rawHeader28));
    out->headerLoaded = true;
    if (maxDim > 0 && !stub.hasInlineBody && streamIndex_.valid() && ReadBitmapTail(usa1File_, streamIndex_, maxDim, out))
        return true;

    std::vector<uint8_t> body;
    bool got = false;
    if (stub.hasInlineBody)
    {
        got = ReadBodyFromFileLoc(usa1File_, stub.inlineLoc.fileOffset,
                                  stub.inlineLoc.unpackedSize, stub.inlineLoc.compressedSize, &body);
    }
    else if (streamIndex_.valid())
    {
        uint32_t cls = 0u;
        if (ReadStreamedObjectBody(usa1File_, streamIndex_, linkId, &cls, &body) && cls == kClassCrcBitmapZ)
            got = true;
    }
    if (!got)
        return false;
    return ParseBitmapPayload(body.data(), body.size(), out, archiveHeader_.isLegacy07);
}

const Usa1SectorStreamer::ObjectDraw* Usa1SectorStreamer::FindObjectDraw(uint32_t objectLinkId)
{
    if (objectLinkId == 0u)
        return nullptr;
    const auto known = objectDraws_.find(objectLinkId);
    if (known != objectDraws_.end())
        return known->second.partMeshes.empty() ? nullptr : &known->second;
    ObjectDraw& out = objectDraws_[objectLinkId];

    std::vector<uint32_t> partIds(1u, objectLinkId);
    const auto lit = lodMap_.find(objectLinkId);
    if (lit != lodMap_.end())
    {
        partIds = lit->second.partLinkIds;
        out.fadeDistance = lit->second.header.fadeDistance;
        out.range = lit->second.drawRange;
        const auto rig = skinRigs_.find(objectLinkId);
        out.skinRig = (rig != skinRigs_.end()) ? &rig->second : nullptr;
    }
    bool any = false;
    for (size_t pi = 0u; pi < partIds.size(); ++pi)
    {
        std::vector<uint32_t> meshes;
        const auto sit = skinMap_.find(partIds[pi]);
        if (sit != skinMap_.end())
        {
            for (size_t mi = 0u; mi < sit->second.meshLinkIds.size(); ++mi)
                if (sit->second.meshLinkIds[mi] != 0u)
                    meshes.push_back(sit->second.meshLinkIds[mi]);
        }
        else if (partIds[pi] != 0u && (meshHeaderMap_.find(partIds[pi]) != meshHeaderMap_.end() ||
                                       streamIndex_.FindObjectSector(partIds[pi], nullptr)))
        {
            meshes.push_back(partIds[pi]);
        }
        any = any || !meshes.empty();
        out.partMeshes.push_back(static_cast<std::vector<uint32_t>&&>(meshes));
    }
    if (!any)
        out.partMeshes.clear();
    return any ? &out : nullptr;
}

void ParseCloneClasses(const char* text, size_t size, PropKinds* out)
{
    const auto isSpace = [](char c) { return c == ' ' || c == '\t' || c == '\r'; };
    for (size_t at = 0u; at < size;)
    {
        std::string words[3];
        for (size_t w = 0u; at < size && text[at] != '\n'; ++w)
        {
            while (at < size && isSpace(text[at]))
                ++at;
            const size_t start = at;
            while (at < size && text[at] != '\n' && !isSpace(text[at]))
                ++at;
            if (w < 3u)
                words[w].assign(text + start, at - start);
        }
        ++at;
        if (words[0] != "cloneclass")
            continue;
        if (words[2] == "IT_DECORDYNMESH_G")
            (*out)[DpcNameId(words[1].c_str())] = PropKind::Breaks;
        else if (words[2] == "IT_DYNOBJ_G")
            (*out)[DpcNameId(words[1].c_str())] = PropKind::Loose;
        else if (words[2] == "IT_ANIMATED")
            (*out)[DpcNameId(words[1].c_str())] = PropKind::Animated;
    }
}

// Sets DpcLod::prop, density and pieceLinkIds. The commands of a breakable object name its pieces, one per line.
void Usa1SectorStreamer::ClassifyProp(const std::string& userDefineText, DpcLod* lod) const
{
    const auto kind = propKinds_.find(lod->header.nameCrc);
    if (kind == propKinds_.end())
        return;
    if (kind->second == PropKind::Animated)
    {
        lod->falls = true;
        return;
    }
    lod->prop = kind->second;
    lod->pieceLinkIds.clear();
    for (size_t at = 0u; at < userDefineText.size();)
    {
        const size_t end = std::min(userDefineText.find_first_of("\r\n;", at), userDefineText.size());
        char word[96] = {};
        float value = 0.0f;
        const int count = sscanf(userDefineText.substr(at, end - at).c_str(), "%95s %f", word, &value);
        at = end + 1u;
        if (count < 1)
            continue;
        if (count == 2 && strcmp(word, "MASSEVOLUMIQUE") == 0)
            lod->density = std::max(value, 10.0f);
        const auto piece = lodNameToLink_.find(DpcNameId(word));
        if (lod->prop == PropKind::Breaks && piece != lodNameToLink_.end())
            lod->pieceLinkIds.push_back(piece->second);
    }
}

// The pieces that lie about, and the ones that breakable objects near the player would leave
void Usa1SectorStreamer::CollectPieceMeshes(float vehX, float vehZ, std::vector<uint32_t>* lods) const
{
    constexpr float kReachMeters = 120.0f;
    std::unordered_set<uint32_t> seen;
    const auto add = [&](uint32_t link)
    {
        if (seen.insert(link).second)
            lods->push_back(link);
    };
    const auto addNear = [&](const WorldNode& node, const DpcLod* lod)
    {
        const float dx = node.worldMatrix.m[12] - vehX, dz = node.worldMatrix.m[14] - vehZ;
        if (lod && !lod->pieceLinkIds.empty() && dx * dx + dz * dz < kReachMeters * kReachMeters &&
            NodeIsShown(node.shownInRace, budget_.activeCareerRaceNumber))
            for (const uint32_t link : lod->pieceLinkIds)
                add(link);
    };
    if (moved_)
        for (const MovedObjects::Piece& piece : moved_->pieces)
            add(piece.lodLinkId);
    if (added_)
        for (const MovedObjects::Piece& piece : *added_)
            add(piece.lodLinkId);
    for (const uint32_t link : activeNodeIds_)
        if (const WorldNode* node = FindNode(link))
            addNear(*node, FindLod(node->objectLinkId));
    for (const WorldNode& node : placedColliders_)
        addNear(node, FindLod(node.objectLinkId));
    for (const StreamedSubArchive* sub : loadedSubArchives_)
    {
        std::unordered_map<uint32_t, const DpcLod*> breakable;
        for (const DpcLod& lod : sub->geomScene.lods)
            if (!lod.pieceLinkIds.empty())
                breakable[lod.linkId] = &lod;
        for (size_t i = 0u; i < sub->worldScene.nodes.size() && !breakable.empty(); ++i)
        {
            const auto it = breakable.find(sub->worldScene.nodes[i].objectLinkId);
            if (it != breakable.end())
                addNear(sub->worldScene.nodes[i], it->second);
        }
    }
}

const DpcSkel* Usa1SectorStreamer::FindSkeletonOfSkin(const DpcSkin& skin) const
{
    const auto own = skelMap_.find(skin.header.datasLinkId);
    if (own != skelMap_.end())
        return &own->second;
    for (const auto& kv : lodMap_)
    {
        const std::vector<uint32_t>& parts = kv.second.partLinkIds;
        if (kv.second.skelLinkId == 0u || std::find(parts.begin(), parts.end(), skin.linkId) == parts.end())
            continue;
        const auto it = skelMap_.find(kv.second.skelLinkId);
        if (it != skelMap_.end())
            return &it->second;
    }
    return nullptr;
}

// Clip 0 of an object plays all the time. Those of class IT_ANIMATED wait in its first moment until they fall by their second
// clip; the sign at a vista point has a second one for when it is found (0x004ED2D0); that of all others is never started
// (0x007301D0).
void Usa1SectorStreamer::BuildSkinRigs(const std::unordered_map<uint32_t, InlineBodyLoc>& clips)
{
    std::vector<uint8_t> body;
    for (const auto& kv : lodMap_)
    {
        const DpcLod& lod = kv.second;
        const auto parse = [&](uint32_t key, WorldClip* clip)
        {
            const auto at = std::find(lod.clipKeys.begin(), lod.clipKeys.end(), key);
            const auto loc = at != lod.clipKeys.end() ? clips.find(lod.clipLinkIds[static_cast<size_t>(at - lod.clipKeys.begin())])
                                                      : clips.end();
            return loc != clips.end() &&
                   ReadBodyFromFileLoc(usa1File_, loc->second.fileOffset, loc->second.unpackedSize, loc->second.compressedSize, &body) &&
                   ParseWorldClip(body.data(), body.size(), clip);
        };
        if (lod.clipLinkIds.empty())
            continue;
        std::vector<const DpcSkin*> skins;
        const DpcSkel* skel = nullptr;
        for (const uint32_t part : lod.partLinkIds)
        {
            const auto it = skinMap_.find(part);
            if (it == skinMap_.end())
                continue;
            const DpcSkel* const partSkel = FindSkeletonOfSkin(it->second);
            if (!partSkel || (skel && skel != partSkel))
                continue;
            skel = partSkel;
            skins.push_back(&it->second);
        }
        WorldClip clip, second;
        WorldSkinRig rig;
        if (!skel || !parse(kClipStanding, &clip))
            continue;
        // The sign at a vista point is of class IT_ANIMATED as well, but nothing drives into it: the game changes its clip.
        const bool sign = lod.header.nameCrc == DpcNameId(kVistaSignName);
        const bool falls = lod.falls && !sign;
        const uint32_t secondKey = sign ? kClipFound : falls ? kClipFalling : kClipStanding;
        const bool hasSecond = secondKey != kClipStanding && parse(secondKey, &second);
        if (BuildWorldSkinRig(skins, *skel, clip, hasSecond ? &second : nullptr, falls, &rig))
        {
            // The clip hides meshes by their name
            std::vector<WorldClip::VisibilityTrack> hidden;
            for (const WorldClip::VisibilityTrack& track : rig.second.visibility)
                for (const auto& mesh : rig.palettes)
                    if (const auto stub = meshHeaderMap_.find(mesh.first);
                        stub != meshHeaderMap_.end() && stub->second.header.nameCrc == track.mesh)
                    {
                        hidden.push_back(track);
                        hidden.back().mesh = mesh.first;
                    }
            rig.second.visibility.swap(hidden);
            rig.clip.visibility.clear(); // hides nothing in any clip 0
            rig.flag = IsFlagName(lod.header.nameCrc);
            skinRigs_[lod.linkId] = static_cast<WorldSkinRig&&>(rig);
        }
    }
}

void Usa1SectorStreamer::ResolveMeshSkinMaterials(DpcMesh* mesh) const
{
    if (!mesh)
        return;
    auto resolveAnim = [&](uint32_t ml) -> uint32_t {
        if (ml == 0u)
            return 0u;
        const auto ait = materialAnimMap_.find(ml);
        return (ait != materialAnimMap_.end()) ? ait->second : ml;
    };
    auto findByNameCrcInList = [&](const std::vector<uint32_t>& ids, uint32_t nameCrc) -> uint32_t {
        for (size_t i = 0u; i < ids.size(); ++i)
        {
            const uint32_t ml = resolveAnim(ids[i]);
            if (ml == 0u)
                continue;
            const auto mit = materialMap_.find(ml);
            if (mit != materialMap_.end() && mit->second.nameCrc == nameCrc)
                return ml;
        }
        return 0u;
    };

    // Resolve MaterialAnim_Z links directly on mesh draw groups.
    for (size_t gi = 0u; gi < mesh->groups.size(); ++gi)
    {
        const uint32_t ml = mesh->groups[gi].materialLinkId;
        if (ml != 0u)
            mesh->groups[gi].materialLinkId = resolveAnim(ml);
    }
    // Check if any Skin_Z binds this mesh to a Skel_Z material table or Material_Z::nameCrc.
    for (auto it = skinMap_.begin(); it != skinMap_.end(); ++it)
    {
        const DpcSkin& sk = it->second;
        for (size_t bi = 0u; bi < sk.bindings.size(); ++bi)
        {
            if (sk.bindings[bi].meshLinkId != mesh->linkId)
                continue;
            const DpcSkel* const skel = FindSkeletonOfSkin(sk); // null: search the materials by name
            for (size_t gi = 0u; gi < mesh->groups.size() && gi < sk.bindings[bi].sections.size(); ++gi)
            {
                if (mesh->groups[gi].materialLinkId == 0u)
                {
                    const uint32_t mKey = sk.bindings[bi].sections[gi].skelMaterialIndex;
                    uint32_t resolved = 0u;
                    if (skel != nullptr && mKey < skel->materialLinkIds.size() && skel->materialLinkIds[mKey] != 0u)
                    {
                        resolved = resolveAnim(skel->materialLinkIds[mKey]);
                    }
                    else if (mKey != 0u)
                    {
                        resolved = findByNameCrcInList(mesh->materialLinkIds, mKey);
                        if (resolved == 0u && skel != nullptr)
                            resolved = findByNameCrcInList(skel->materialLinkIds, mKey);
                        if (resolved == 0u)
                        {
                            for (auto mit = materialMap_.begin(); mit != materialMap_.end(); ++mit)
                            {
                                if (mit->first != 0u && mit->second.nameCrc == mKey)
                                {
                                    resolved = mit->first;
                                    break;
                                }
                            }
                        }
                    }
                    if (resolved == 0u && gi < mesh->materialLinkIds.size())
                        resolved = resolveAnim(mesh->materialLinkIds[gi]);
                    if (resolved != 0u)
                        mesh->groups[gi].materialLinkId = resolved;
                }
            }
            if (skel != nullptr)
                return;
        }
    }
}

bool Usa1SectorStreamer::LoadMeshOnDemand(uint32_t meshLinkId, DpcMesh* outMesh) const
{
    if (!isOpen_ || meshLinkId == 0u || !outMesh)
        return false;

    *outMesh = DpcMesh();
    outMesh->linkId = meshLinkId;

    const auto hit = meshHeaderMap_.find(meshLinkId);
    uint32_t objFlags = 0u;
    bool hasInline = false;
    InlineBodyLoc inlineLoc = {};
    if (hit != meshHeaderMap_.end())
    {
        outMesh->header = hit->second.header;
        outMesh->collisionBoxes = hit->second.collisionBoxes;
        outMesh->collisionSpheres = hit->second.collisionSpheres;
        objFlags = hit->second.header.objectFlags;
        hasInline = hit->second.hasInlineBody;
        inlineLoc = hit->second.inlineLoc;
    }

    std::vector<uint8_t> body;
    bool got = false;
    if (hasInline)
    {
        got = ReadBodyFromFileLoc(usa1File_, inlineLoc.fileOffset,
                                  inlineLoc.unpackedSize, inlineLoc.compressedSize, &body);
    }
    else if (streamIndex_.valid())
    {
        uint32_t cls = 0u;
        if (ReadStreamedObjectBody(usa1File_, streamIndex_, meshLinkId, &cls, &body) && cls == kClassCrcMeshZ)
            got = true;
    }
    if (!got)
        return false;

    if (!ParseMeshPcPayload(body.data(), body.size(), objFlags, outMesh, archiveHeader_.isLegacy07))
        return false;
    const auto solid = [](void* user, uint32_t link)
    {
        const auto& materials = *static_cast<const std::unordered_map<uint32_t, DpcMaterial>*>(user);
        const auto it = materials.find(link);
        return it != materials.end() && MaterialIsSolid(it->second);
    };
    BuildCollisionMesh(outMesh, solid, const_cast<std::unordered_map<uint32_t, DpcMaterial>*>(&materialMap_));
    ResolveMeshSkinMaterials(outMesh);
#ifdef __vita__
    const auto blended = [](void* user, uint32_t link)
    {
        const auto& materials = *static_cast<const std::unordered_map<uint32_t, DpcMaterial>*>(user);
        const auto it = materials.find(link);
        return it == materials.end() || (it->second.flags & kMaterialBlended) != 0u;
    };
    OrderStreamedMesh(outMesh, blended, const_cast<std::unordered_map<uint32_t, DpcMaterial>*>(&materialMap_));
#endif
    return true;
}

bool Usa1SectorStreamer::EvictOneMeshLru(bool allowActive)
{
    uint32_t victimId = 0u;
    uint64_t oldestTick = UINT64_MAX;
    for (auto it = loadedMeshes_.begin(); it != loadedMeshes_.end(); ++it)
    {
        if (!allowActive && it->second.lastUsedTick == lruTick_)
            continue;
        if (it->second.lastUsedTick < oldestTick)
        {
            oldestTick = it->second.lastUsedTick;
            victimId = it->first;
        }
    }
    if (victimId == 0u)
        return false;

    auto it = loadedMeshes_.find(victimId);
    if (it == loadedMeshes_.end())
        return false;
#ifdef __vita__
    ReleaseStreamedMeshGpu(boundRenderer_, &it->second);
#endif
    if (telemetry_.residentMeshBytes >= it->second.residentBytes)
        telemetry_.residentMeshBytes -= it->second.residentBytes;
    else
        telemetry_.residentMeshBytes = 0u;
    ++(it->second.placedOnly ? placedCollidersSerial_ : residencySerial_);
    ++meshTableSerial_;
    loadedMeshes_.erase(it);
    ++telemetry_.evictedMeshes;
    ++telemetry_.evictedCount;
    return true;
}

bool Usa1SectorStreamer::EvictOneBitmapLru(bool allowActive)
{
    uint32_t victimId = 0u;
    uint64_t oldestTick = UINT64_MAX;
    for (auto it = loadedBitmaps_.begin(); it != loadedBitmaps_.end(); ++it)
    {
        if (!allowActive && it->second.lastUsedTick == lruTick_)
            continue;
        if (it->second.lastUsedTick < oldestTick)
        {
            oldestTick = it->second.lastUsedTick;
            victimId = it->first;
        }
    }
    if (victimId == 0u)
        return false;

    auto it = loadedBitmaps_.find(victimId);
    if (it == loadedBitmaps_.end())
        return false;
#ifdef __vita__
    ReleaseStreamedBitmapGpu(boundRenderer_, &it->second);
#endif
    if (telemetry_.residentBitmapBytes >= it->second.residentBytes)
        telemetry_.residentBitmapBytes -= it->second.residentBytes;
    else
        telemetry_.residentBitmapBytes = 0u;
    loadedBitmaps_.erase(it);
    uploadsPending_ = true; // the materials must forget it
    ++telemetry_.evictedBitmaps;
    ++telemetry_.evictedCount;
    return true;
}

void Usa1SectorStreamer::EvictSubArchiveByIndex(size_t idx)
{
    if (idx >= loadedSubArchives_.size())
        return;
    StreamedSubArchive* sub = loadedSubArchives_[idx];
#ifdef __vita__
    if (sub->upload != StreamedSubArchive::Upload::Waits)
    {
        ReleaseGxmWorldRenderPack(boundRenderer_, &sub->renderPack);
        ReleaseUploadedScene(boundRenderer_, &sub->gpuScene);
        sub->gpuUploaded = false;
    }
#endif
    if (telemetry_.residentSubArchiveBytes >= sub->estimatedBytes)
        telemetry_.residentSubArchiveBytes -= sub->estimatedBytes;
    else
        telemetry_.residentSubArchiveBytes = 0u;
    delete sub;
    loadedSubArchives_.erase(loadedSubArchives_.begin() + static_cast<ptrdiff_t>(idx));
    ++residencySerial_;
    ++telemetry_.evictedSubArchives;
    ++telemetry_.evictedCount;
}

// `scene`: where the skin and its skeleton may be as well.
void Usa1SectorStreamer::AddSkinBoxes(const DpcScene* scene, DpcLod* lod) const
{
    if ((lod->header.objectFlags & kObjectSkinCollides) == 0u || lod->partLinkIds.empty())
        return;
    const DpcSkin* skin = scene ? scene->FindSkin(lod->partLinkIds[0]) : nullptr;
    if (const auto it = skinMap_.find(lod->partLinkIds[0]); !skin && it != skinMap_.end())
        skin = &it->second;
    if (!skin)
        return;
    const DpcSkel* skel = scene ? scene->FindSkel(skin->header.datasLinkId) : nullptr;
    if (!skel)
        skel = FindSkeletonOfSkin(*skin);
    if (skel)
        AddSkeletonBoxes(*skel, lod);
}

std::vector<uint32_t> LargeObjectTextures(const WorldScene& worldScene, const DpcScene& scene, float metres)
{
    std::vector<std::pair<float, uint32_t>> objects; // radius, link
    for (const WorldNode& node : worldScene.nodes)
        if (node.objectLinkId != 0u && node.worldBsphereRadius >= metres)
            objects.emplace_back(node.worldBsphereRadius, node.objectLinkId);
    std::stable_sort(objects.begin(), objects.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    std::vector<uint32_t> textures;
    const auto addMesh = [&](uint32_t link) {
        if (const DpcMesh* mesh = scene.FindMesh(link))
            for (const auto& group : mesh->groups)
                if (const DpcMaterial* material = scene.FindMaterial(group.materialLinkId))
                    if (const uint32_t map = material->textureLinkIds[0])
                        if (std::find(textures.begin(), textures.end(), map) == textures.end())
                            textures.push_back(map);
    };
    for (const auto& object : objects)
    {
        const DpcLod* const lod = scene.FindLod(object.second);
        for (const uint32_t part : lod ? lod->partLinkIds : std::vector<uint32_t>{object.second})
        {
            if (const DpcSkin* skin = scene.FindSkin(part))
                for (const uint32_t mesh : skin->meshLinkIds)
                    addMesh(mesh);
            else
                addMesh(part);
        }
    }
    return textures;
}

uint32_t Usa1SectorStreamer::BackfillSubArchiveScene(const WorldScene& worldScene, DpcScene* scene, bool here,
                                                     std::vector<uint32_t>* large) const
{
    if (!scene)
        return 0u;
    for (DpcLod& lod : scene->lods)
        AddSkinBoxes(scene, &lod);

    // 0. Backfill external Lod_Z, Skin_Z, Skel_Z, MeshPc_Z, and Material_Z referenced by worldScene.nodes
    //    from USA1.DPC's resident header tables / +0x720 stream bank and SharedArchiveCatalog (SHARED.DPC).
    std::unordered_set<uint32_t> haveLod;
    std::unordered_set<uint32_t> haveSkin;
    std::unordered_set<uint32_t> haveSkel;
    std::unordered_set<uint32_t> haveMesh;
    std::unordered_set<uint32_t> haveMat;
    for (size_t i = 0u; i < scene->lods.size(); ++i)
        haveLod.insert(scene->lods[i].linkId);
    for (size_t i = 0u; i < scene->skins.size(); ++i)
        haveSkin.insert(scene->skins[i].linkId);
    for (size_t i = 0u; i < scene->skels.size(); ++i)
        haveSkel.insert(scene->skels[i].linkId);
    for (size_t i = 0u; i < scene->meshes.size(); ++i)
        haveMesh.insert(scene->meshes[i].linkId);
    for (size_t i = 0u; i < scene->materials.size(); ++i)
        haveMat.insert(scene->materials[i].linkId);

    std::vector<uint32_t> wantMeshes;
    std::unordered_set<uint32_t> wantMeshSet;
    auto queueMeshId = [&](uint32_t mid) {
        if (mid != 0u && haveMesh.find(mid) == haveMesh.end() && wantMeshSet.insert(mid).second)
            wantMeshes.push_back(mid);
    };
    auto ensurePart = [&](uint32_t partId) {
        if (partId == 0u)
            return;
        const DpcSkin* sk = scene->FindSkin(partId);
        if (!sk)
        {
            const auto sit = skinMap_.find(partId);
            if (sit != skinMap_.end())
            {
                if (haveSkin.insert(partId).second)
                    scene->skins.push_back(sit->second);
                sk = &sit->second;
            }
        }
        if (sk)
        {
            for (size_t mi = 0u; mi < sk->meshLinkIds.size(); ++mi)
                queueMeshId(sk->meshLinkIds[mi]);
        }
        else
        {
            queueMeshId(partId);
        }
    };

    // Every Lod_Z part is loaded, because the draw picks one by distance (world_lod.h). The most detailed parts are
    // queued last: when the byte cap is reached, an object loses its closest part and keeps the coarser ones.
    std::vector<uint32_t> detailParts;
    auto queueLodParts = [&](const std::vector<uint32_t>& partIds) {
        if (partIds.size() == 1u)
            ensurePart(partIds[0]);
        else if (!partIds.empty())
            detailParts.push_back(partIds[0]);
        for (size_t pi = 1u; pi < partIds.size(); ++pi)
            ensurePart(partIds[pi]);
    };

    for (size_t ni = 0u; ni < worldScene.nodes.size(); ++ni)
    {
        const uint32_t objId = worldScene.nodes[ni].objectLinkId;
        if (objId == 0u)
            continue;
        if (const DpcLod* existingLod = scene->FindLod(objId))
        {
            queueLodParts(existingLod->partLinkIds);
            continue;
        }
        const auto lit = lodMap_.find(objId);
        if (lit != lodMap_.end())
        {
            const DpcLod& lodCopy = lit->second;
            if (haveLod.insert(lodCopy.linkId).second)
                scene->lods.push_back(lodCopy);
            if (lodCopy.skelLinkId != 0u && haveSkel.insert(lodCopy.skelLinkId).second)
            {
                const auto skit = skelMap_.find(lodCopy.skelLinkId);
                if (skit != skelMap_.end())
                    scene->skels.push_back(skit->second);
            }
            queueLodParts(lodCopy.partLinkIds);
            continue;
        }
        bool matchedWorldLod = false;
        for (size_t li = 0u; li < worldScene.lodLinks.size(); ++li)
        {
            if (worldScene.lodLinks[li].linkId == objId)
            {
                queueLodParts(worldScene.lodLinks[li].partLinkIds);
                matchedWorldLod = true;
                break;
            }
        }
        if (!matchedWorldLod)
            ensurePart(objId);
    }
    for (size_t i = 0u; i < detailParts.size(); ++i)
        ensurePart(detailParts[i]);

    // For the log only: whether the map or another archive has this mesh or texture. The upload keeps the textures' links.
    const auto elsewhere = [&](uint32_t link, bool mesh) {
        if (mesh ? loadedMeshes_.count(link) != 0u : loadedBitmaps_.count(link) != 0u)
            return true;
        const auto isIt = [link](const auto& thing) { return thing.linkId == link; };
        for (const StreamedSubArchive* sub : loadedSubArchives_)
        {
            if (mesh ? std::any_of(sub->geomScene.meshes.begin(), sub->geomScene.meshes.end(), isIt)
                     : std::any_of(sub->geomScene.bitmaps.begin(), sub->geomScene.bitmaps.end(), isIt))
                return true;
#ifdef __vita__
            const std::vector<uint32_t>& uploaded = sub->gpuScene.bitmapLinkIds;
            if (!mesh && std::find(uploaded.begin(), uploaded.end(), link) != uploaded.end())
                return true;
#endif
        }
        return false;
    };

    uint32_t backfilledMeshBytes = 0u;
    const uint32_t meshCapBytes = budget_.maxResidentMeshBytes ? budget_.maxResidentMeshBytes : (6u * 1024u * 1024u);
    std::vector<DpcMesh> together(kLoadedTogether);
    std::vector<uint8_t> togetherOk(kLoadedTogether);
    for (size_t i = 0u; i < wantMeshes.size(); ++i) // every one once, none that the scene has (queueMeshId)
    {
        const uint32_t mid = wantMeshes[i];
        if (i % kLoadedTogether == 0u)
            LoadTogether(std::min(kLoadedTogether, wantMeshes.size() - i), here, [&](size_t k) {
                const uint32_t link = wantMeshes[i + k];
                const DpcMesh* const cached = here ? FindLoadedMesh(link) : nullptr;
                if (cached && cached->bodyLoaded && !cached->vbs.empty() && !cached->vbs[0].bytes.empty()) // not uploaded yet
                {
                    together[k] = *cached;
                    togetherOk[k] = 1u;
                    return;
                }
                const uint32_t since = io_meter::Now();
                togetherOk[k] = LoadMeshOnDemand(link, &together[k]) && together[k].bodyLoaded ? 1u : 0u;
                if (here) // beside the game the lists above are not to be touched
                    io_meter::archiveMeshes.Add(elsewhere(link, true), since);
            });
        DpcMesh mesh = static_cast<DpcMesh&&>(together[i % kLoadedTogether]);
        if (togetherOk[i % kLoadedTogether] == 0u || !haveMesh.insert(mid).second)
            continue;
        const uint32_t mBytes = EstimateMeshBytes(mesh);
        if (backfilledMeshBytes + mBytes > meshCapBytes)
            continue;
        backfilledMeshBytes += mBytes;
        scene->meshes.push_back(static_cast<DpcMesh&&>(mesh));
    }

    auto resolveMatLink = [&](uint32_t rawId) -> uint32_t {
        if (rawId == 0u)
            return 0u;
        uint32_t mid = worldScene.ResolveMaterialLinkId(rawId);
        const auto ait = materialAnimMap_.find(mid);
        if (ait != materialAnimMap_.end())
            mid = ait->second;
        if (sharedCatalog_)
            mid = sharedCatalog_->ResolveMaterialAnimLinkId(mid);
        return mid;
    };
    auto ensureMaterialRecord = [&](uint32_t matId) {
        if (matId == 0u || !haveMat.insert(matId).second)
            return;
        if (const DpcMaterial* m = FindMaterial(matId))
        {
            scene->materials.push_back(*m);
            return;
        }
        DpcMaterial sharedMat;
        if (sharedCatalog_ && sharedCatalog_->FindMaterialByLinkId(matId, &sharedMat))
            scene->materials.push_back(sharedMat);
    };

    for (size_t mi = 0u; mi < scene->meshes.size(); ++mi)
    {
        DpcMesh& m = scene->meshes[mi];
        ResolveMeshSkinMaterials(&m);
        for (size_t gi = 0u; gi < m.groups.size(); ++gi)
        {
            const uint32_t resolvedMat = resolveMatLink(m.groups[gi].materialLinkId);
            if (resolvedMat != 0u)
            {
                m.groups[gi].materialLinkId = resolvedMat;
                ensureMaterialRecord(resolvedMat);
            }
        }
        for (size_t k = 0u; k < m.materialLinkIds.size(); ++k)
            ensureMaterialRecord(resolveMatLink(m.materialLinkIds[k]));
    }

    // Partition missing bitmaps into Pass 1: slot-0 diffuse bitmaps (s == 0, <= 256x256) and
    // Pass 2: auxiliary bitmaps (s = 1..7, <= 128x128) so diffuse textures ALWAYS get priority!
    std::unordered_set<uint32_t> slot0DiffuseSet;
    for (size_t mi = 0u; mi < scene->materials.size(); ++mi)
    {
        const uint32_t t0 = scene->materials[mi].textureLinkIds[0];
        if (t0 != 0u)
            slot0DiffuseSet.insert(t0);
    }

    // The large objects' textures come first in both passes below, so they get the room in the order of the objects' size.
    const std::vector<uint32_t> wantLarge =
        gBigTextures.get() > 0 ? LargeObjectTextures(worldScene, *scene, static_cast<float>(gBigTextures.get())) : std::vector<uint32_t>();
    uint32_t largeBytes = 0u;
    const auto trimLarge = [&](DpcBitmap* bm) {
        TrimStreamedBitmapToMaxDim(bm, kLargeTextureDim);
        const uint32_t more = MoreThanStreamed(*bm);
        if (more != 0u && largeBytes + more <= kLargeTextureBytes)
        {
            largeBytes += more;
            large->push_back(bm->linkId);
        }
        else
            TrimStreamedBitmapToMaxDim(bm, kStreamedBitmapDim);
    };
    for (const uint32_t link : wantLarge)
        for (DpcBitmap& ebm : scene->bitmaps)
            if (ebm.linkId == link && ebm.bodyLoaded && !ebm.pixels.empty())
                trimLarge(&ebm);

    std::unordered_map<uint32_t, size_t> existingIdx;
    for (size_t i = 0u; i < scene->bitmaps.size(); ++i)
    {
        DpcBitmap& ebm = scene->bitmaps[i];
        if (std::find(large->begin(), large->end(), ebm.linkId) == large->end())
        if (ebm.bodyLoaded && !ebm.pixels.empty())
            TrimStreamedBitmapToMaxDim(&ebm, slot0DiffuseSet.count(ebm.linkId) ? 256 : 128);
        existingIdx[ebm.linkId] = i;
    }

    std::vector<uint32_t> missingDiffuseIds;
    std::vector<uint32_t> missingAuxIds;
    std::unordered_set<uint32_t> seen;

    // Pass 1 collection: slot-0 diffuse bitmaps (s == 0).
    for (size_t mi = 0u; mi < scene->materials.size(); ++mi)
    {
        const uint32_t tid = scene->materials[mi].textureLinkIds[0];
        if (tid == 0u || !seen.insert(tid).second)
            continue;
        const auto it = existingIdx.find(tid);
        if (it != existingIdx.end() && scene->bitmaps[it->second].bodyLoaded &&
            !scene->bitmaps[it->second].pixels.empty())
        {
            continue;
        }
        missingDiffuseIds.push_back(tid);
    }

    const auto rank = [&](uint32_t link) { return std::find(wantLarge.begin(), wantLarge.end(), link) - wantLarge.begin(); };
    std::stable_sort(missingDiffuseIds.begin(), missingDiffuseIds.end(), [&](uint32_t a, uint32_t b) { return rank(a) < rank(b); });

    // Pass 2 collection: auxiliary bitmaps (s = 1..7) not already referenced as slot-0 diffuse.
    for (size_t mi = 0u; mi < scene->materials.size(); ++mi)
    {
        const DpcMaterial& mat = scene->materials[mi];
        for (int s = 1; s < 8; ++s)
        {
            const uint32_t tid = mat.textureLinkIds[s];
            if (tid == 0u || !seen.insert(tid).second)
                continue;
            const auto it = existingIdx.find(tid);
            if (it != existingIdx.end() && scene->bitmaps[it->second].bodyLoaded &&
                !scene->bitmaps[it->second].pixels.empty())
            {
                continue;
            }
            missingAuxIds.push_back(tid);
        }
    }

    uint32_t resolved = 0u;
    uint32_t fetchedBytes = 0u;
    const uint32_t capBytes =
        budget_.maxSubArchiveBitmapBytes ? budget_.maxSubArchiveBitmapBytes : (10u * 1024u * 1024u);

    auto fetchAndStagePass = [&](const std::vector<uint32_t>& ids, int32_t maxDim) {
        std::vector<DpcBitmap> bitmaps(kLoadedTogether);
        std::vector<uint8_t> got(kLoadedTogether);
        const auto large512 = [&](uint32_t tid) { return std::find(wantLarge.begin(), wantLarge.end(), tid) != wantLarge.end(); };
        const auto fetch = [&](uint32_t tid, DpcBitmap* bm, bool* read) {
            // 1. Check already-resident USA1 streamed bitmap cache first.
            const bool isLarge = large512(tid);
            const int32_t dim = isLarge ? kLargeTextureDim : maxDim;
            if (const DpcBitmap* cached = here && !isLarge ? FindLoadedBitmap(tid) : nullptr) // that one has 256
            {
                *bm = *cached;
                if (bm->bodyLoaded && !bm->pixels.empty())
                    return true;
            }
            *read = true;
            // 2. Fetch directly from USA1.DPC (+0x720 stream bank or inline).
            if (FetchUsa1BitmapByLinkId(tid, bm, dim) && bm->bodyLoaded && !bm->pixels.empty())
                return true;
            // 3. Fallback to registered SharedArchiveCatalog (SHARED.DPC, GLOBAL.DPC, ...).
            return sharedCatalog_ && sharedCatalog_->FetchBitmapByLinkId(tid, bm, dim) && bm->bodyLoaded && !bm->pixels.empty();
        };
        for (size_t i = 0u; i < ids.size() && fetchedBytes < capBytes; ++i)
        {
            const uint32_t tid = ids[i];
            if (i % kLoadedTogether == 0u)
                LoadTogether(std::min(kLoadedTogether, ids.size() - i), here, [&](size_t k) {
                    const uint32_t since = io_meter::Now();
                    bool read = false;
                    got[k] = fetch(ids[i + k], &bitmaps[k], &read) ? 1u : 0u;
                    if (here && read)
                        io_meter::archiveTextures.Add(elsewhere(ids[i + k], false), since);
                    if (got[k] != 0u && !large512(ids[i + k])) // trimLarge below decides about those
                        TrimStreamedBitmapToMaxDim(&bitmaps[k], maxDim);
                });
            DpcBitmap bm = static_cast<DpcBitmap&&>(bitmaps[i % kLoadedTogether]);
            if (got[i % kLoadedTogether] == 0u)
                continue;

            // Trimmed before checking and charging against the post-trim sub-archive bitmap budget!
            if (large512(tid))
                trimLarge(&bm);
            if (fetchedBytes >= capBytes || bm.pixels.size() > static_cast<size_t>(capBytes - fetchedBytes))
                continue;
            fetchedBytes += static_cast<uint32_t>(bm.pixels.size());

            const auto it = existingIdx.find(tid);
            if (it != existingIdx.end())
                scene->bitmaps[it->second] = static_cast<DpcBitmap&&>(bm);
            else
            {
                existingIdx[tid] = scene->bitmaps.size();
                scene->bitmaps.push_back(static_cast<DpcBitmap&&>(bm));
            }
            ++resolved;
        }
    };

    fetchAndStagePass(missingDiffuseIds, 256);
    fetchAndStagePass(missingAuxIds, 128);
    return resolved;
}

// ---- Placed objects ------------------------------------------------------------------------------------

namespace
{

// The node trees the search of 0x0067A060 walks: the library of the archive, then the world itself.
constexpr uint32_t kLibraryRootNode = 0x6E863158u, kWorldRootNode = 0xAD136F97u;
constexpr float kPlacedColliderMeters = 60.0f; // around the car, which moves less than half of it between two updates
constexpr float kPlacedFadeMargin = 40.0f;     // loaded this far before it shows
constexpr size_t kMeshesPerJob = 2u;
constexpr uint32_t kTextureBytesPerJob = 128u * 1024u; // or one that is larger
constexpr float kJumpMeters = 300.0f;                  // then everything is read at once

struct Sphere
{
    Vec3f center;
    float radius;
};

Sphere MergeSpheres(const Sphere& a, const Sphere& b)
{
    const float d = Distance(a.center, b.center);
    if (d < 1.0e-3f)
        return {a.center, std::max(a.radius, b.radius)};
    if (d + b.radius < a.radius)
        return a;
    if (d + a.radius < b.radius)
        return b;
    const float r = 0.5f * (a.radius + b.radius + d), k = (r - a.radius) / d;
    return {{a.center.x + (b.center.x - a.center.x) * k, a.center.y + (b.center.y - a.center.y) * k,
             a.center.z + (b.center.z - a.center.z) * k},
            r};
}

// Of a rotation with one scale and a translation.
Mat4 InverseUniform(const Mat4& m)
{
    const float s = m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2];
    const float inv = s > 0.0f ? 1.0f / s : 0.0f;
    Mat4 r = {};
    for (int i = 0; i < 3; ++i)
        for (int j = 0; j < 3; ++j)
            r.m[i * 4 + j] = m.m[j * 4 + i] * inv;
    for (int j = 0; j < 3; ++j)
        r.m[12 + j] = -(m.m[12] * r.m[j] + m.m[13] * r.m[4 + j] + m.m[14] * r.m[8 + j]);
    r.m[15] = 1.0f;
    return r;
}

} // namespace

const DpcObjectHeader* Usa1SectorStreamer::ObjectHeaderOf(uint32_t objectLink) const
{
    if (const auto lod = lodMap_.find(objectLink); lod != lodMap_.end())
        return &lod->second.header;
    if (const auto mesh = meshHeaderMap_.find(objectLink); mesh != meshHeaderMap_.end())
        return &mesh->second.header;
    if (const auto particles = particleDefs_.find(objectLink); particles != particleDefs_.end())
        return &particles->second.header;
    const auto shape = rotShapeMap_.find(objectLink);
    return shape != rotShapeMap_.end() ? &shape->second.header : nullptr;
}

void Usa1SectorStreamer::IndexObjectNames()
{
    const auto add = [&](uint32_t index) {
        if (const DpcObjectHeader* header = ObjectHeaderOf(nodes_[index].objectLinkId))
            objectNodes_.emplace(header->nameCrc, index); // the first one stays
    };
    // A node with an object hides the ones below it.
    for (const uint32_t root : {kLibraryRootNode, kWorldRootNode})
    {
        std::vector<uint32_t> open;
        const auto push = [&](uint32_t link) {
            const auto it = nodeLinkToIndex_.find(link);
            if (it != nodeLinkToIndex_.end())
                open.push_back(it->second);
        };
        push(root);
        for (size_t visited = 0u; !open.empty() && visited < nodes_.size(); ++visited)
        {
            const uint32_t index = open.back();
            open.pop_back();
            const WorldNode& node = nodes_[index];
            if (node.linkId != root)
                push(node.nextLinkId);
            if (node.objectLinkId != 0u)
                add(index);
            else
                push(node.headSonLinkId);
        }
    }
    // Then the loose nodes that a WorldRef_Z lists.
    for (uint32_t i = 0u; i < nodes_.size(); ++i)
        if (nodes_[i].parentIndex < 0 && nodes_[i].linkId != kWorldRootNode && nodes_[i].objectLinkId != 0u)
            add(i);
}

Usa1SectorStreamer::NamedObject Usa1SectorStreamer::FindNamedObject(const std::string& name)
{
    if (!isOpen_)
        return NamedObject();
    const auto known = namedObjectIndex_.find(name);
    if (known != namedObjectIndex_.end())
        return known->second == kNoObject ? NamedObject() : namedObjects_[known->second].info;
    if (objectNodes_.empty())
        IndexObjectNames();
    const auto found = objectNodes_.find(DpcNameId(name.c_str()));
    if (found == objectNodes_.end() || namedObjects_.size() >= kNoObject)
    {
        namedObjectIndex_[name] = kNoObject;
        return NamedObject();
    }

    NamedObjectEntry entry;
    const WorldNode& first = nodes_[found->second];
    Mat4 place = first.worldMatrix;
    const float scale = MaxAxisScaleRowMajorLocal(place);
    for (int i = 0; i < 11 && scale > 0.0f; ++i)
        place.m[i] /= (i & 3) == 3 ? 1.0f : scale;
    const Mat4 inverse = InverseUniform(place);
    Sphere sphere = {first.bsphereCenter, first.bsphereRadius};
    float fade = 0.0f;
    std::vector<uint32_t> open(1u, found->second);
    while (!open.empty() && entry.parts.size() < 4096u)
    {
        const uint32_t index = open.back();
        open.pop_back();
        const WorldNode& node = nodes_[index];
        sphere = MergeSpheres(sphere, {node.bsphereCenter, node.bsphereRadius});
        const DpcObjectHeader* header = ObjectHeaderOf(node.objectLinkId);
        if (header)
        {
            fade = std::max(fade, header->fadeDistance * node.worldScale);
            NamedObjectPart part;
            part.node = index;
            part.local = MulMat4RowMajor(node.worldMatrix, inverse);
            const auto particles = particleDefs_.find(node.objectLinkId);
            part.particles = particles != particleDefs_.end();
            part.draw = part.particles ? nullptr : FindObjectDraw(node.objectLinkId);
            const auto shape = rotShapeMap_.find(node.objectLinkId);
            part.cards = shape != rotShapeMap_.end() ? &shape->second : nullptr;
            const auto lod = lodMap_.find(node.objectLinkId);
            part.burns = lod != lodMap_.end() && lod->second.soundLinkId == kFireSoundLinkId;
            entry.parts.push_back(part);
        }
        for (size_t c = node.childIndices.size(); c > 0u; --c)
            open.push_back(static_cast<uint32_t>(node.childIndices[c - 1u]));
    }
    entry.info.index = static_cast<uint16_t>(namedObjects_.size());
    entry.info.radius = sphere.radius;
    entry.info.viewRange = fade > 0.0f ? fade * kLodUnitMeters + kFadeBandMeters : -1.0f;
    namedObjectIndex_[name] = entry.info.index;
    namedObjects_.push_back(static_cast<NamedObjectEntry&&>(entry));
    return namedObjects_.back().info;
}

void Usa1SectorStreamer::SetPlacedObjects(const std::vector<PlacedObject>& objects)
{
    PlacedList list;
    ListPlacedParts(objects, budget_.activeCareerRaceNumber, &list);
    SetPlacedParts(&list);
}

namespace
{

// Any number that stays the same while the object does; the first of its parts has the next one, and so on.
uint32_t KeyOfPlaced(const Usa1SectorStreamer::PlacedObject& object)
{
    return (static_cast<uint32_t>(static_cast<int32_t>(object.position.x * 8.0f)) * 0x9E3779B1u) ^
           (static_cast<uint32_t>(static_cast<int32_t>(object.position.z * 8.0f)) * 0x85EBCA77u) ^ (object.object * 0xC2B2AE3Du);
}
uint32_t NextPlacedKey(uint32_t key) { return key * 0x01000193u + 1u; }

template <class Draws, class Order> const typename Draws::value_type* FindPlaced(const Draws& draws, const Order& order, uint32_t id)
{
    const auto it = std::lower_bound(order.begin(), order.end(), id, [](const auto& key, uint32_t to) { return key.nodeLinkId < to; });
    return it != order.end() && it->nodeLinkId == id ? &draws[it->index] : nullptr;
}

} // namespace

void Usa1SectorStreamer::ListPlacedParts(const std::vector<PlacedObject>& objects, int32_t race, PlacedList* out, bool order) const
{
    out->objects = static_cast<uint32_t>(objects.size());
    out->draws.clear();
    out->effects.clear();
    out->fires.clear();
    out->cards.clear();
    for (const PlacedObject& object : objects)
    {
        if (object.object >= namedObjects_.size())
            continue;
        Mat4 place = {};
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                place.m[r * 4 + c] = object.axes[r][c];
        place.m[12] = object.position.x;
        place.m[13] = object.position.y;
        place.m[14] = object.position.z;
        place.m[15] = 1.0f;
        uint32_t key = KeyOfPlaced(object);
        for (const NamedObjectPart& part : namedObjects_[object.object].parts)
        {
            key = NextPlacedKey(key);
            const WorldNode& node = nodes_[part.node];
            if ((!part.draw && !part.particles && !part.cards) || !NodeIsShown(node.shownInRace, race))
                continue;
            const Mat4 world = MulMat4RowMajor(part.local, place);
            if (part.burns)
                out->fires.push_back({world.m[12], world.m[13], world.m[14]});
            if (part.particles)
            {
                WorldNode effect = node;
                effect.linkId = key;
                effect.worldMatrix = world;
                out->effects.push_back(static_cast<WorldNode&&>(effect));
                continue;
            }
            if (part.cards)
            {
                out->cards.push_back({key, part.cards, world, node.worldScale, node.color.w, object.colour});
                continue;
            }
            ActiveNodeDraw draw;
            draw.object = part.draw;
            draw.nodeLinkId = key;
            draw.node = part.node;
            draw.world = world;
            draw.scale = node.worldScale;
            draw.matrixScale = MaxAxisScaleRowMajorLocal(world);
            draw.alpha = node.color.w;
            draw.colour = object.colour;
            draw.solid = (node.flags & kNodeCollides) != 0u;
            out->draws.push_back(draw);
        }
    }
    if (order)
        OrderPlacedParts(out);
}

void Usa1SectorStreamer::OrderPlacedParts(PlacedList* list)
{
    list->order.resize(list->draws.size());
    for (uint32_t i = 0u; i < list->draws.size(); ++i)
        list->order[i] = {list->draws[i].nodeLinkId, i};
    std::sort(list->order.begin(), list->order.end(), [](const PlacedKey& a, const PlacedKey& b) {
        return a.nodeLinkId != b.nodeLinkId ? a.nodeLinkId < b.nodeLinkId : a.index < b.index;
    });
}

void Usa1SectorStreamer::SetPlacedParts(PlacedList* list)
{
    // What a draw shows at the moment goes over to the draw of the same id in the new list. Both are in the order of their ids,
    // so this needs no map: a memory call here can wait long for a worker that holds the heap's lock and has no core.
    static tune::Tunable takeMerge("takemerge", 1); // 0: with a map
    const uint64_t start = platform::GetProcessTimeMicros();
    const auto carry = [](const ActiveNodeDraw& from, ActiveNodeDraw& to) {
        to.currentPart = from.currentPart;
        to.keptLook = from.keptLook;
        to.clipClock = from.clipClock;
    };
    if (takeMerge.get() > 0)
    {
        size_t old = 0u;
        for (const PlacedKey& key : list->order)
        {
            while (old < placedOrder_.size() && placedOrder_[old].nodeLinkId < key.nodeLinkId)
                ++old;
            if (old == placedOrder_.size())
                break;
            if (placedOrder_[old].nodeLinkId == key.nodeLinkId) // stays there: several new ones may have this id
                carry(placedDraws_[placedOrder_[old].index], list->draws[key.index]);
        }
    }
    else
    {
        std::unordered_map<uint32_t, const ActiveNodeDraw*> before;
        before.reserve(placedDraws_.size());
        for (const ActiveNodeDraw& draw : placedDraws_)
            before.emplace(draw.nodeLinkId, &draw);
        for (ActiveNodeDraw& draw : list->draws)
        {
            const auto old = before.find(draw.nodeLinkId);
            if (old != before.end())
                carry(*old->second, draw);
        }
    }
    placedDraws_.swap(list->draws);
    searchStale_ = true;
    placedOrder_.swap(list->order);
    placedEffects_.swap(list->effects);
    placedFires_.swap(list->fires);
    placedCards_.swap(list->cards);
    placedStats_.objects = list->objects;
    placedStats_.parts = static_cast<uint32_t>(placedDraws_.size());
#ifdef __vita__
    const uint32_t micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
    if (micros > 5000u && perf::Enabled())
    {
        char note[96];
        snprintf(note, sizeof(note), "props taken over in %u us: %u objects, %u parts, %u before", static_cast<unsigned>(micros),
                 static_cast<unsigned>(placedStats_.objects), static_cast<unsigned>(placedStats_.parts),
                 static_cast<unsigned>(list->draws.size()));
        perf::Note(note);
    }
#else
    (void)start;
#endif
}

const Usa1SectorStreamer::ActiveNodeDraw* Usa1SectorStreamer::PlacedPart(uint32_t nodeLinkId) const
{
    return FindPlaced(placedDraws_, placedOrder_, nodeLinkId);
}

const Usa1SectorStreamer::ActiveNodeDraw* Usa1SectorStreamer::FindPlacedPart(const PlacedList& list, uint32_t nodeLinkId)
{
    return FindPlaced(list.draws, list.order, nodeLinkId);
}

bool Usa1SectorStreamer::PlacedObjectStands(const PlacedList& list, const PlacedObject& object) const
{
    if (object.object >= namedObjects_.size())
        return false;
    uint32_t key = KeyOfPlaced(object);
    for (size_t part = 0u; part < namedObjects_[object.object].parts.size(); ++part)
        if (FindPlacedPart(list, key = NextPlacedKey(key)))
            return true;
    return false;
}

void Usa1SectorStreamer::AddPlacedPart(PlacedList* list, const ActiveNodeDraw& draw)
{
    const PlacedKey key = {draw.nodeLinkId, static_cast<uint32_t>(list->draws.size())};
    list->draws.push_back(draw);
    list->order.insert(std::upper_bound(list->order.begin(), list->order.end(), key,
                                        [](const PlacedKey& a, const PlacedKey& b) { return a.nodeLinkId < b.nodeLinkId; }),
                       key);
}

void Usa1SectorStreamer::SetPlacedView(const Vec3f& eye, bool loadAll)
{
    placedEye_ = eye;
    placedLoadAll_ = loadAll;
}

void Usa1SectorStreamer::CollectPlacedMeshes(std::vector<uint32_t>* meshes)
{
    std::vector<std::pair<float, uint32_t>> wanted;
    for (const ActiveNodeDraw& draw : placedDraws_)
    {
        const ObjectDraw& object = *draw.object;
        const float dist = Distance({draw.world.m[12], draw.world.m[13], draw.world.m[14]}, placedEye_);
        // Not more is loaded for a finer picture than without the setting.
        const float shorter = std::min(placedFadeScale_, 1.0f);
        const float fadeScale = draw.solid && solid_check::SolidSeen()
                                    ? SolidFadeScale(object.fadeDistance, draw.scale, shorter)
                                    : shorter;
        if (ObjectFade(object.fadeDistance, object.range, draw.scale * fadeScale,
                       dist - kPlacedFadeMargin) < kMinVisibleFade)
            continue;
        // The part of this distance and the ones a little nearer and farther.
        uint32_t last = UINT32_MAX;
        float radius = 0.0f, reach = 0.0f; // its size counts from the first loaded part on
#ifdef __vita__
        if (object.reach > 0.0f)
        {
            radius = object.radius;
            reach = object.reach * draw.matrixScale;
        }
#endif
        for (const float k : {1.0f, 0.9f, 1.1f})
        {
            const uint32_t part = SelectPart(placedLodScale_, placedLargeLodScale_, dist * k, dist * k - reach, radius, object.range.lodDistance,
                                             draw.scale, static_cast<uint32_t>(object.partMeshes.size()), -1);
            if (part == last)
                continue;
            last = part;
            for (const uint32_t mesh : object.partMeshes[part])
                wanted.emplace_back(dist, mesh);
#ifdef __vita__
            if (object.looks.empty())
                continue;
            // The one KeepLook may take in its place. Both: whether there is room for it changes with the view.
            const uint32_t finer = SelectLodIndex(dist * k, object.range.lodDistance, draw.scale * placedLargeLodScale_,
                                                  static_cast<uint32_t>(object.partMeshes.size()));
            for (uint32_t p = finer; p < part; ++p)
                if (LosesLook(object.looks[finer], object.looks[part]))
                    for (const uint32_t mesh : object.partMeshes[p])
                        wanted.emplace_back(dist, mesh);
#endif
        }
    }
    std::sort(wanted.begin(), wanted.end());
    std::unordered_set<uint32_t> seen;
    for (const auto& w : wanted)
        if (seen.insert(w.second).second)
            meshes->push_back(w.second);
}

// Any number that stays the same while the sign does.
static uint32_t AddedKey(const MovedObjects::Piece& piece)
{
    return (static_cast<uint32_t>(static_cast<int32_t>(piece.world.m[12] * 8.0f)) * 0x9E3779B1u) ^
           (static_cast<uint32_t>(static_cast<int32_t>(piece.world.m[14] * 8.0f)) * 0x85EBCA77u) ^ piece.lodLinkId;
}

// Whether some part of it is there with its textures. Without any mesh, or with a mesh whose materials the game never
// draws, it is a solid thing that nobody is meant to see.
bool Usa1SectorStreamer::CanBeDrawn(const ObjectDraw& object) const
{
    bool any = false;
    for (const std::vector<uint32_t>& part : object.partMeshes)
        for (const uint32_t mesh : part)
        {
            const auto it = loadedMeshes_.find(mesh);
            any = true;
            if (it == loadedMeshes_.end() || it->second.waitsForTextures)
                continue;
#ifdef __vita__
            if (!it->second.gpuUploaded)
                continue;
#endif
            return true;
        }
    return !any;
}

void Usa1SectorStreamer::DescribeMissing(uint32_t objectLinkId, char* text, size_t size) const
{
    uint32_t meshes = 0u, loaded = 0u, unreadable = 0u, waiting = 0u, textures = 0u, noTextures = 0u, uploaded = 0u, unseen = 0u;
    const DpcLod* lod = FindLod(objectLinkId);
    const std::vector<uint32_t> single(1u, objectLinkId);
    for (const uint32_t mesh : lod ? lod->partLinkIds : single)
    {
        ++meshes;
        unreadable += unavailable_.count(mesh) != 0u ? 1u : 0u;
        const auto it = loadedMeshes_.find(mesh);
        if (it == loadedMeshes_.end())
            continue;
        ++loaded;
        waiting += it->second.waitsForTextures ? 1u : 0u;
#ifdef __vita__
        uploaded += it->second.gpuUploaded ? 1u : 0u;
#endif
        for (const DpcDrawGroup& group : it->second.mesh.groups)
            if (const DpcMaterial* mat = FindMaterial(group.materialLinkId))
            {
                unseen += MaterialIsDrawn(mat->flags) && group.shaderId != 8u ? 0u : 1u;
                for (const uint32_t tid : mat->textureLinkIds)
                {
                    textures += tid != 0u ? 1u : 0u;
                    noTextures += tid != 0u && loadedBitmaps_.count(tid) == 0u ? 1u : 0u;
                }
            }
    }
    snprintf(text, size, "parts %u, loaded %u, uploaded %u, groups never drawn %u, unreadable %u, waiting for textures %u; textures missing %u of %u, resident %u of %u KiB, %u in the queue",
             static_cast<unsigned>(meshes), static_cast<unsigned>(loaded), static_cast<unsigned>(uploaded), static_cast<unsigned>(unseen),
             static_cast<unsigned>(unreadable),
             static_cast<unsigned>(waiting), static_cast<unsigned>(noTextures), static_cast<unsigned>(textures),
             static_cast<unsigned>(telemetry_.residentBitmapBytes / 1024u), static_cast<unsigned>(BitmapBudget() / 1024u),
             static_cast<unsigned>(readQueue_.size()));
}

void Usa1SectorStreamer::RefreshPlacedColliders(float x, float z)
{
    std::vector<WorldNode> near;
    for (const ActiveNodeDraw& draw : placedDraws_)
    {
        const WorldNode& node = nodes_[draw.node];
        const float dx = draw.world.m[12] - x, dz = draw.world.m[14] - z;
        const float reach = kPlacedColliderMeters + 2.0f * node.bsphereRadius;
        if ((node.flags & kNodeCollides) == 0u || dx * dx + dz * dz > reach * reach ||
            (draw.shownAtGate >= 0 && draw.shownAtGate != budget_.raceGate) ||
            (solid_check::SolidSeen() && !CanBeDrawn(*draw.object)))
            continue;
        WorldNode solid = node;
        solid.linkId = draw.nodeLinkId;
        solid.worldMatrix = draw.world;
        near.push_back(static_cast<WorldNode&&>(solid));
    }
    // The signs of a race (race_signs.h) are solid where their models have collision shapes.
    for (size_t i = 0u; added_ && i < added_->size(); ++i)
    {
        const MovedObjects::Piece& piece = (*added_)[i];
        if (piece.flies || piece.hollow)
            continue;
        const float px = piece.world.m[12], pz = piece.world.m[14];
        const float dx = px - x, dz = pz - z;
        if (dx * dx + dz * dz > kPlacedColliderMeters * kPlacedColliderMeters)
            continue;
        WorldNode solid = {};
        solid.linkId = AddedKey(piece);
        solid.objectLinkId = piece.lodLinkId;
        solid.worldMatrix = piece.world;
        solid.flags = kNodeCollides;
        near.push_back(static_cast<WorldNode&&>(solid));
    }
    bool same = near.size() == placedColliders_.size();
    for (size_t i = 0u; same && i < near.size(); ++i)
        same = near[i].linkId == placedColliders_[i].linkId;
    if (!same)
        ++placedCollidersSerial_;
    placedColliders_.swap(near);
}

void Usa1SectorStreamer::RefreshParticleInstances(float x, float z)
{
    std::vector<WorldParticleInstance> wanted;
    for (WorldParticleInstance& instance : particleInstances_) // Those of the vehicles stay
        if (instance.nodeLinkId >= kVehicleSmokeNode)
        {
            wanted.push_back(static_cast<WorldParticleInstance&&>(instance));
            instance.nodeLinkId = 0u;
        }
    const float sight = WorldParticleSight();
    auto place = [&](const WorldNode& node, const ParticlesDef& def) {
        for (size_t i = 0u; i < particleInstances_.size(); ++i)
            if (particleInstances_[i].nodeLinkId == node.linkId)
            {
                wanted.push_back(static_cast<WorldParticleInstance&&>(particleInstances_[i]));
                particleInstances_[i].nodeLinkId = 0u;
                return;
            }
        WorldParticleInstance instance;
        instance.nodeLinkId = node.linkId;
        instance.def = &def;
        instance.world = node.worldMatrix;
        instance.nodeScale = node.worldScale;
        instance.alpha = node.color.w;
        instance.shownInRace = node.shownInRace;
        instance.random = node.linkId | 1u;
        // Retail loads the place from farther away, so its effects have been running for a while when they come into view.
        instance.behind = kParticleMostBehind;
        int all = 0;
        if (sight <= 0.0f) // else StepEffects makes up for it, before it can be seen
            StepWorldParticlesInSight(&instance, 0.001f, {x, 0.0f, z}, 0.0f, &all);
        wanted.push_back(static_cast<WorldParticleInstance&&>(instance));
    };
    for (size_t i = 0u; i < activeNodeIds_.size(); ++i)
    {
        const WorldNode* node = FindNode(activeNodeIds_[i]);
        const auto def = node ? particleDefs_.find(node->objectLinkId) : particleDefs_.end();
        if (def != particleDefs_.end())
            place(*node, def->second);
    }
    for (const WorldNode& node : placedEffects_)
    {
        const ParticlesDef& def = particleDefs_.find(node.objectLinkId)->second;
        const float dx = node.worldMatrix.m[12] - x, dz = node.worldMatrix.m[14] - z;
        const float reach = def.header.fadeDistance * kLodUnitMeters * node.worldScale + 100.0f;
        if (def.header.fadeDistance == 0.0f || dx * dx + dz * dz < reach * reach)
            place(node, def);
    }
    for (size_t s = 0u; s < loadedSubArchives_.size(); ++s)
    {
        const StreamedSubArchive& sub = *loadedSubArchives_[s];
        for (size_t i = 0u; i < sub.particleNodes.size(); ++i)
        {
            const WorldNode& node = sub.worldScene.nodes[sub.particleNodes[i]];
            place(node, particleDefs_.find(node.objectLinkId)->second);
        }
    }
    for (WorldParticleInstance& instance : particleInstances_) // Those of falling scenery stay until StepEffects ends them
        if (instance.nodeLinkId >= kSceneryEffectNode && instance.nodeLinkId < kSceneryEffectEnd)
            wanted.push_back(static_cast<WorldParticleInstance&&>(instance));
    particleInstances_.swap(wanted);
}

static void SwitchEffect(WorldParticleInstance* instance, bool on)
{
    for (WorldEmitterState& state : instance->emitters)
    {
        if (on && state.finished)
            state.time = state.owed = 0.0f;
        state.finished = !on;
    }
}

void Usa1SectorStreamer::SetVehicleSmoke(uint32_t index, uint32_t stage, const Vec3f& at)
{
    for (WorldParticleInstance& instance : particleInstances_)
    {
        const uint32_t number = instance.nodeLinkId - kVehicleSmokeNode;
        if (instance.nodeLinkId < kVehicleSmokeNode || number / 2u != index)
            continue;
        const bool on = stage == number % 2u + 1u;
        instance.world.m[12] = at.x;
        instance.world.m[13] = at.y;
        instance.world.m[14] = at.z;
        SwitchEffect(&instance, on);
    }
}

void Usa1SectorStreamer::SetFlightDust(bool on, const Mat4& world)
{
    for (WorldParticleInstance& instance : particleInstances_)
    {
        if (instance.nodeLinkId != kFlightDustNode)
            continue;
        if (on)
        {
            instance.world = world;
            instance.nodeScale = std::sqrt(world.m[0] * world.m[0] + world.m[1] * world.m[1] + world.m[2] * world.m[2]);
        }
        SwitchEffect(&instance, on);
        return;
    }
}

const ParticlesDef* Usa1SectorStreamer::FindEffect(uint32_t nameCrc) const
{
    for (const auto& kv : particleDefs_)
        if (kv.second.header.nameCrc == nameCrc)
            return &kv.second;
    return nullptr;
}

void Usa1SectorStreamer::StepSceneryEffects()
{
    const size_t count = sceneryEffects_ ? sceneryEffects_->size() : 0u;
    for (size_t i = 0u; i < particleInstances_.size();)
    {
        const uint32_t id = particleInstances_[i].nodeLinkId;
        const bool own = id >= kSceneryEffectNode && id < kSceneryEffectEnd;
        size_t e = 0u;
        while (own && e < count && (*sceneryEffects_)[e].id != id)
            ++e;
        if (own && e == count)
        {
            particleInstances_.erase(particleInstances_.begin() + static_cast<ptrdiff_t>(i));
            continue;
        }
        if (own)
            particleInstances_[i].world = (*sceneryEffects_)[e].world;
        ++i;
    }
    for (size_t e = 0u; e < count; ++e)
    {
        const SceneryEffect& effect = (*sceneryEffects_)[e];
        const bool known = std::any_of(particleInstances_.begin(), particleInstances_.end(),
                                       [&](const WorldParticleInstance& p) { return p.nodeLinkId == effect.id; });
        if (known || !effect.def)
            continue;
        WorldParticleInstance instance;
        instance.nodeLinkId = effect.id;
        instance.def = effect.def;
        instance.world = effect.world;
        instance.shownInRace = kNodeAlwaysShown;
        instance.random = effect.id * 2654435761u | 1u;
        particleInstances_.push_back(static_cast<WorldParticleInstance&&>(instance));
    }
}

void Usa1SectorStreamer::StepEffects(float dt, const Vec3f& eye, const WorldCullView* view)
{
    worldTimeSec_ += dt;
    StepSceneryEffects();
    const float sight = WorldParticleSight();
    const bool viewSteps = view && WorldParticleViewSteps();
    int catchUps = kParticleCatchUps;
    uint32_t steps = 0u, moved = 0u;
    for (size_t i = 0u; i < particleInstances_.size(); ++i)
    {
        WorldParticleInstance& instance = particleInstances_[i];
        if (instance.live == 0u && instance.nodeLinkId >= kVehicleSmokeNode && instance.emitters[0].finished)
            continue;
        const Vec3f pivot = {instance.world.m[12], instance.world.m[13], instance.world.m[14]};
        if (NodeIsShown(instance.shownInRace, budget_.activeCareerRaceNumber) &&
            ObjectFade(instance.def->header.fadeDistance, DpcDrawRange(), instance.nodeScale, Distance(pivot, eye)) >
                kMinVisibleFade)
        {
            const uint32_t made = StepWorldParticlesInSight(
                &instance, dt, eye, sight, &catchUps, !viewSteps || WorldParticlesNearView(instance, *view));
            steps += made;
            moved += made * instance.live;
        }
    }
#ifdef __vita__
    perf::Count(perf::kCntSmokes, static_cast<uint32_t>(particleInstances_.size()));
    perf::Count(perf::kCntSmokeSteps, steps);
    perf::Count(perf::kCntSmokeParticles, moved);
#else
    (void)steps;
    (void)moved;
#endif
}

void Usa1SectorStreamer::CollectRoadBlocks(std::vector<Vec2f>* out) const
{
    out->clear();
    const int32_t race = budget_.activeCareerRaceNumber;
    const auto collect = [&](const std::vector<WorldNode>& nodes)
    {
        for (const WorldNode& node : nodes)
            if (node.blocksRoad && node.shownInRace > 0 && node.shownInRace == race)
                out->push_back({node.worldMatrix.m[12], node.worldMatrix.m[14]});
    };
    collect(nodes_);
    for (const auto& sub : loadedSubArchives_)
        if (sub && sub->active)
            collect(sub->worldScene.nodes);
}

void Usa1SectorStreamer::SetFlyby(const Mat4* world)
{
    if (flybyNode_ < 0)
        return;
    WorldNode& node = nodes_[static_cast<size_t>(flybyNode_)];
    if (!world && node.shownInRace == kNodeNeverShown)
        return;
    const int16_t shown = world ? kNodeAlwaysShown : kNodeNeverShown;
    if (node.shownInRace != shown)
        near_.ready = false; // it comes into the lists or leaves them
    node.shownInRace = shown;
    if (world)
        node.worldMatrix = *world;
    for (ActiveNodeDraw& draw : activeNodeDraws_) // the list is made anew every few frames only
        if (draw.nodeLinkId == node.linkId)
        {
            draw.world = node.worldMatrix;
            searchStale_ = true;
            draw.shownInRace = node.shownInRace;
        }
}

// Size of a texture after TrimStreamedBitmapToMaxDim
uint32_t Usa1SectorStreamer::TrimmedBytes(const BitmapHeaderStub& stub)
{
    uint32_t bytes = static_cast<uint32_t>(stub.declaredDataSize), mips = stub.mipsMinusOne + 1u;
    for (int32_t side = std::max(stub.width, stub.height); side > kStreamedBitmapDim && mips > 1u; side >>= 1, --mips)
        bytes = (bytes + 3u) / 4u;
    return bytes;
}

bool Usa1SectorStreamer::IsJump(float x, float z) const
{
    return (x - lastX_) * (x - lastX_) + (z - lastZ_) * (z - lastZ_) > kJumpMeters * kJumpMeters;
}

bool Usa1SectorStreamer::AdoptMesh(uint32_t link, DpcMesh&& mesh, bool placed)
{
    const uint32_t bytes = EstimateMeshBytes(mesh);
    if (budget_.maxResidentMeshBytes > 0u && bytes > budget_.maxResidentMeshBytes)
        return false;
    while (budget_.maxResidentMeshBytes > 0u && telemetry_.residentMeshBytes + bytes > budget_.maxResidentMeshBytes)
        if (!EvictOneMeshLru(false))
            return false;
    StreamedMeshEntry entry;
    entry.mesh = static_cast<DpcMesh&&>(mesh);
    entry.residentBytes = bytes;
    entry.lastUsedTick = lruTick_;
    entry.placedOnly = placed;
    entry.waitsForTextures = true; // until RefreshWaiting
    loadedMeshes_.emplace(link, static_cast<StreamedMeshEntry&&>(entry));
    if (placed)
        ++placedCollidersSerial_;
    else
        collisionChanged_ = true;
    ++meshTableSerial_;
    telemetry_.residentMeshBytes += bytes;
    ++telemetry_.totalStreamedMeshLoads;
    uploadsPending_ = true;
    return true;
}

bool Usa1SectorStreamer::AdoptBitmap(uint32_t link, DpcBitmap&& bitmap, bool solid)
{
    const uint32_t bytes = static_cast<uint32_t>(bitmap.pixels.size());
    if (BitmapBudget() > 0u && bytes > BitmapBudget())
        return false;
    while (BitmapBudget() > 0u && telemetry_.residentBitmapBytes + bytes > BitmapBudget())
        if (!EvictOneBitmapLru(false))
            return false;
    StreamedBitmapEntry entry;
    entry.solid = solid;
    entry.bitmap = static_cast<DpcBitmap&&>(bitmap);
    entry.residentBytes = bytes;
    entry.lastUsedTick = lruTick_;
    loadedBitmaps_.emplace(link, static_cast<StreamedBitmapEntry&&>(entry));
#ifdef __vita__
    // Behind the loading picture the heap never holds more than one of them; on the way they follow in small portions.
    if (boundRenderer_ && (loadAll_ || placedLoadAll_))
        EnsureBitmapGpuHandle(&loadedBitmaps_.at(link));
#endif
    telemetry_.residentBitmapBytes += bytes;
    ++telemetry_.totalStreamedBitmapLoads;
    uploadsPending_ = true;
    return true;
}

// A mesh is not drawn before its textures are there. One of the map does not wait for those that have no room.
void Usa1SectorStreamer::RefreshWaiting()
{
    std::unordered_set<uint32_t> coming;
    for (const ReadRequest& request : readQueue_)
        coming.insert(request.link);
    if (reader_ && reader_->job.Busy())
        for (const Reader::Item& item : reader_->items)
            coming.insert(item.what.link);
    for (const uint32_t mid : usedMeshes_)
    {
        const auto it = loadedMeshes_.find(mid);
        if (it == loadedMeshes_.end())
            continue;
        bool waits = false;
        for (const DpcDrawGroup& group : it->second.mesh.groups)
            if (const DpcMaterial* mat = FindMaterial(group.materialLinkId))
                for (const uint32_t tid : mat->textureLinkIds)
                    waits = waits || (tid != 0u && loadedBitmaps_.count(tid) == 0u &&
                                      (it->second.placedOnly ? unavailable_.count(tid) == 0u : coming.count(tid) != 0u));
        if (it->second.waitsForTextures != waits)
            ++meshTableSerial_;
        it->second.waitsForTextures = waits;
    }
}

bool Usa1SectorStreamer::FinishRead(bool wait)
{
    if (!reader_ || !reader_->job.TakeResult(wait))
        return false;
    for (Reader::Item& item : reader_->items)
    {
        const uint32_t link = item.what.link;
        if (item.noRoom)
            continue; // asked for again by the next update
        if (!item.ok)
            unavailable_.insert(link);
        else if (item.what.isMesh && loadedMeshes_.count(link) == 0u)
            AdoptMesh(link, static_cast<DpcMesh&&>(item.mesh), !item.what.ofMap);
        else if (!item.what.isMesh && loadedBitmaps_.count(link) == 0u)
            AdoptBitmap(link, static_cast<DpcBitmap&&>(item.bitmap), item.solid);
    }
    reader_->items.clear();
    return true;
}

void Usa1SectorStreamer::PumpReader()
{
    if (!isOpen_)
        return;
    const bool took = FinishRead(false);
    // Starting a thread takes up to 50 ms: with the first jump, not at the first read on the way.
    if (!reader_ && (placedLoadAll_ || !readQueue_.empty()))
    {
        reader_.reset(new Reader());
        Reader* const reader = reader_.get();
        if (!reader->job.Open("fuelgx_props_read", 10, [this, reader] { reader->Read(*this); }))
            reader_.reset();
    }
    if (reader_ && !reader_->job.Busy() && !readQueue_.empty())
    {
        size_t meshes = 0u;
        uint32_t bytes = 0u;
        while (!readQueue_.empty())
        {
            const ReadRequest& next = readQueue_.back();
            meshes += next.isMesh ? 1u : 0u;
            bytes += next.bytes;
            if (!reader_->items.empty() && (meshes > kMeshesPerJob || bytes > kTextureBytesPerJob))
                break;
            reader_->items.emplace_back();
            reader_->items.back().what = next;
            readQueue_.pop_back();
        }
        reader_->job.Start();
    }
    if (took)
        RefreshWaiting();
    // The collision world is made again once, when the last mesh of the map is there.
    bool more = false;
    for (const ReadRequest& request : readQueue_)
        more = more || request.ofMap;
    if (reader_ && reader_->job.Busy())
        for (const Reader::Item& item : reader_->items)
            more = more || item.what.ofMap;
    if (collisionChanged_ && !more)
    {
        collisionChanged_ = false;
        ++residencySerial_;
    }
}

// Time of this thread where the system tells it, so that a busy machine does not count.
static uint64_t StepClock()
{
#ifdef __vita__
    if (perf::Enabled()) // the console counts a thread's time only when it changes threads: too coarse for a part of a step
        return platform::GetProcessTimeMicros();
#endif
    const uint64_t own = platform::GetThreadTimeMicros();
    return own != 0u ? own : platform::GetProcessTimeMicros();
}

bool Usa1SectorStreamer::PrepareUpdate(float vehX, float vehZ)
{
    if (!isOpen_ || loadAll_ || placedLoadAll_ || IsJump(vehX, vehZ) || budget_.activeCareerRaceNumber != jumpRace_)
        return false;
    const WorldRefSelection selection = SelectWorldRefs(worldRefs_, vehX, vehZ, budget_.activeCareerRaceNumber);
    for (const StreamedSubArchive* sub : loadedSubArchives_) // one that goes takes its textures with it
        if (std::find(selection.keep.begin(), selection.keep.end(), sub->worldRefIndex) == selection.keep.end())
            return false;
    ListNear(vehX, vehZ);
    near_.ready = true;
    return true;
}

// The first half of UpdateAtPosition: what is near and what of it is missing. Only here, and only after a jump, it loads.
void Usa1SectorStreamer::ListNear(float vehX, float vehZ)
{
    near_ = NearLists();
    near_.x = vehX;
    near_.z = vehZ;
    ++lruTick_;
    telemetry_.updateSerial = lruTick_;
    stepTimes_ = Usa1StepTimes();
    uint64_t lapStart = StepClock();
    const auto lap = [&lapStart](uint32_t* part) {
        const uint64_t now = StepClock();
        *part += static_cast<uint32_t>(now - lapStart);
        lapStart = now;
    };

    const int32_t race = budget_.activeCareerRaceNumber;
    const bool jumps = IsJump(vehX, vehZ);
    // A race begun again goes back on its own course: nothing is left behind. One that begins where the player stands is no jump.
    const bool arrives = race != jumpRace_ || (jumps && race <= 0);
    jumpRace_ = race;
    loadAll_ = loadAll_ || placedLoadAll_ || jumps;
    lastX_ = vehX;
    lastZ_ = vehZ;

    // The archives of a place left behind go before anything of the new one is read: both do not fit side by side.
    near_.selection = SelectWorldRefs(worldRefs_, vehX, vehZ, race);
    const WorldRefSelection& selection = near_.selection;
    near_.jumped = loadAll_;
    if (loadAll_)
    {
        archivesSettled_ = false;
        FinishArchive(selection.keep, true); // its memory is needed, or its archive
    }
    const auto evictOthers = [this](const std::vector<uint32_t>& keep) {
        const size_t held = loadedSubArchives_.size();
        for (size_t i = 0u; i < loadedSubArchives_.size();)
        {
            StreamedSubArchive* sub = loadedSubArchives_[i];
            if (std::find(keep.begin(), keep.end(), sub->worldRefIndex) == keep.end())
            {
                EvictSubArchiveByIndex(i);
                continue;
            }
            sub->active = true;
            sub->lastUsedTick = lruTick_;
            ++i;
        }
        return loadedSubArchives_.size() < held;
    };
    const bool gone = evictOthers(selection.keep);
#ifdef __vita__
    if ((loadAll_ || arrives) && gLeaveCamps.get() >= 0 && gone)
        GiveBackReleased();
    if (arrives && gLeaveCamps.get() > 0)
    {
        const int freeMiB = FreeGraphicsMemoryMiB();
        const WorldRefSelection fresh = SelectWorldRefs(worldRefs_, vehX, vehZ, race, true);
        const bool shortOfIt = freeMiB < gLeaveCamps.get();
        const size_t before = loadedSubArchives_.size();
        if (shortOfIt && evictOthers(fresh.keep))
            GiveBackReleased();
        FUELGX_LOG("LEFT BEHIND: %d MiB free, race %d, archives %u, now %u\n", freeMiB, (int)race, (unsigned)before,
                   (unsigned)loadedSubArchives_.size());
    }
#else
    (void)gone;
    (void)arrives;
#endif

    // 1. DisplaySEAD cells around (vehX, vehZ), then the far-visible nodes that are not faded out yet.
    std::vector<uint32_t> activeCells;
    activeNodeIds_.clear();
    if (displaySead_.valid())
    {
        uint32_t cx = 0u;
        uint32_t cz = 0u;
        displaySead_.WorldToCell(vehX, vehZ, &telemetry_.currentTileX, &telemetry_.currentTileZ, &cx, &cz);
        displaySead_.QueryNeighborhood(vehX, vehZ, budget_.seadCellRadius, &activeNodeIds_, &activeCells);
    }
    telemetry_.activeSeadCells = static_cast<uint32_t>(activeCells.size());
    telemetry_.activeSeadNodes = static_cast<uint32_t>(activeNodeIds_.size());
    for (size_t i = 0u; i < farNodeIds_.size(); ++i)
    {
        constexpr float kLoadAhead = 200.0f; // metres driven until the next updates have loaded it
        const WorldNode* node = FindNode(farNodeIds_[i]);
        const ObjectDraw* object = node ? FindObjectDraw(node->objectLinkId) : nullptr;
        if (!object)
            continue;
        const float dist = hypotf(node->worldMatrix.m[12] - vehX, node->worldMatrix.m[14] - vehZ);
        if (ObjectFade(object->fadeDistance, object->range, node->worldScale, fmaxf(dist - kLoadAhead, 0.0f)) > 0.0f)
            activeNodeIds_.push_back(farNodeIds_[i]);
    }
    const uint32_t flyby = flybyNodeLinkId();
    if (flyby != 0u && FindNode(flyby)->shownInRace == kNodeAlwaysShown &&
        std::find(activeNodeIds_.begin(), activeNodeIds_.end(), flyby) == activeNodeIds_.end())
        activeNodeIds_.push_back(flyby);

    // 2. Gather required Mesh_Z linkIds from active DisplaySEAD nodes.
    std::vector<uint32_t>& requiredMeshes = near_.requiredMeshes;
    std::unordered_set<uint32_t> requiredMeshSet;
    // Child nodes are DisplaySEAD entries of their own, so a node only contributes its own object.
    std::vector<ActiveNodeDraw> nodeDraws;
    nodeDraws.reserve(activeNodeIds_.size());
    std::unordered_map<uint32_t, uint32_t> drawnBefore;
    drawnBefore.reserve(activeNodeDraws_.size());
    for (uint32_t i = 0u; i < activeNodeDraws_.size(); ++i)
        drawnBefore.emplace(activeNodeDraws_[i].nodeLinkId, i);
    for (size_t i = 0u; i < activeNodeIds_.size(); ++i)
    {
        ActiveNodeDraw draw;
        const WorldNode* node = FindNode(activeNodeIds_[i]);
        if (!node || !NodeIsShown(node->shownInRace, budget_.activeCareerRaceNumber))
            continue;
        draw.object = FindObjectDraw(node->objectLinkId);
        if (!draw.object)
            continue;
        draw.nodeLinkId = node->linkId;
        draw.world = node->worldMatrix;
        draw.scale = node->worldScale;
        draw.matrixScale = MaxAxisScaleRowMajorLocal(node->worldMatrix);
        draw.alpha = node->color.w;
        draw.farVisible = (node->flags & kNodeFarVisible) != 0u;
        draw.solid = (node->flags & kNodeCollides) != 0u;
        draw.shownInRace = node->shownInRace;
        draw.shownAtGate = node->shownAtGate;
        const auto before = drawnBefore.find(draw.nodeLinkId);
        if (before != drawnBefore.end())
        {
            draw.currentPart = activeNodeDraws_[before->second].currentPart;
            draw.keptLook = activeNodeDraws_[before->second].keptLook;
            draw.clipClock = activeNodeDraws_[before->second].clipClock;
        }
        for (const std::vector<uint32_t>& part : draw.object->partMeshes)
            for (const uint32_t mesh : part)
                if (requiredMeshSet.insert(mesh).second)
                    requiredMeshes.push_back(mesh);
        nodeDraws.push_back(draw);
    }
    activeNodeDraws_.swap(nodeDraws);
    searchStale_ = true;
    // The F14 comes into view within a frame: its mesh and textures are loaded before it flies.
    if (flyby != 0u)
        if (const ObjectDraw* object = FindObjectDraw(FindNode(flyby)->objectLinkId))
            for (const std::vector<uint32_t>& part : object->partMeshes)
                for (const uint32_t mesh : part)
                    if (requiredMeshSet.insert(mesh).second)
                        requiredMeshes.push_back(mesh);
    // What breakable objects near the car break into: only drawn, so not for the collision world.
    std::vector<uint32_t> pieceLods, pieceMeshes;
    CollectPieceMeshes(vehX, vehZ, &pieceLods);
    for (const uint32_t link : pieceLods)
        if (const ObjectDraw* object = FindObjectDraw(link))
            for (const std::vector<uint32_t>& part : object->partMeshes)
                pieceMeshes.insert(pieceMeshes.end(), part.begin(), part.end());

    // Touch already-loaded active meshes first so LRU eviction preserves them.
    const auto touchMesh = [&](uint32_t mid, bool placed) {
        const auto it = loadedMeshes_.find(mid);
        if (it == loadedMeshes_.end())
            return false;
        it->second.lastUsedTick = lruTick_;
        if (it->second.placedOnly && !placed)
        {
            it->second.placedOnly = false; // from now on part of the static collision world
            collisionChanged_ = true;
        }
        return true;
    };
    for (const uint32_t mid : requiredMeshes)
        touchMesh(mid, false);

    // After a jump: the missing ones among the next of `links` together, loadMesh and loadBitmap take them from here.
    std::unordered_map<uint32_t, DpcMesh> aheadMeshes;
    std::unordered_map<uint32_t, DpcBitmap> aheadBitmaps;
    const auto readAhead = [&](const std::vector<uint32_t>& links, size_t from, bool meshes, size_t most) {
        if (from % kLoadedTogether != 0u || gLoadThreads.get() <= 1)
            return;
        std::vector<uint32_t> missing;
        for (size_t i = from; i < links.size() && i < from + kLoadedTogether && missing.size() < most; ++i)
            if (links[i] != 0u && unavailable_.count(links[i]) == 0u &&
                (meshes ? loadedMeshes_.count(links[i]) : loadedBitmaps_.count(links[i])) == 0u)
                missing.push_back(links[i]);
        std::vector<DpcMesh> readMeshes(meshes ? missing.size() : 0u);
        std::vector<DpcBitmap> readBitmaps(meshes ? 0u : missing.size());
        std::vector<uint8_t> ok(missing.size());
        LoadTogether(missing.size(), true, [&](size_t i) {
            ok[i] = (meshes ? HeapHasRoom(kMeshRoomBytes, "mesh") && LoadMeshOnDemand(missing[i], &readMeshes[i]) && readMeshes[i].bodyLoaded
                            : HasRoomForBitmap(missing[i]) && FetchTrimmedBitmap(missing[i], &readBitmaps[i])) ? 1u : 0u;
        });
        for (size_t i = 0u; i < missing.size(); ++i)
            if (ok[i] != 0u && meshes)
                aheadMeshes.emplace(missing[i], static_cast<DpcMesh&&>(readMeshes[i]));
            else if (ok[i] != 0u)
                aheadBitmaps.emplace(missing[i], static_cast<DpcBitmap&&>(readBitmaps[i]));
    };
    const auto loadMesh = [&](uint32_t mid, bool placed) {
        if (const auto ahead = aheadMeshes.find(mid); ahead != aheadMeshes.end())
        {
            DpcMesh there = static_cast<DpcMesh&&>(ahead->second);
            aheadMeshes.erase(ahead);
            return AdoptMesh(mid, static_cast<DpcMesh&&>(there), placed);
        }
        DpcMesh mesh;
        return HeapHasRoom(kMeshRoomBytes, "mesh") && LoadMeshOnDemand(mid, &mesh) && mesh.bodyLoaded &&
               AdoptMesh(mid, static_cast<DpcMesh&&>(mesh), placed);
    };
    lap(&stepTimes_.nodes);
    uint32_t meshesLoadedThisStep = 0u;
    for (size_t i = 0u; loadAll_ && i < requiredMeshes.size() && meshesLoadedThisStep < budget_.maxMeshesPerUpdate; ++i)
        if (readAhead(requiredMeshes, i, true, budget_.maxMeshesPerUpdate - meshesLoadedThisStep); loadedMeshes_.find(requiredMeshes[i]) == loadedMeshes_.end() && loadMesh(requiredMeshes[i], false))
            ++meshesLoadedThisStep;

    lap(&stepTimes_.meshes);

    // 3. Gather required Bitmap_Z linkIds referenced by active loaded meshes' materials (and the billboard textures,
    // which sub-archive nodes reference at any time).
    std::vector<uint32_t>& requiredBitmaps = near_.requiredBitmaps;
    std::unordered_set<uint32_t> requiredBitmapSet;
    const auto addMeshBitmaps = [&](uint32_t mid, std::vector<uint32_t>* out) {
        const auto mit = loadedMeshes_.find(mid);
        if (mit == loadedMeshes_.end())
            return;
        const DpcMesh& m = mit->second.mesh;
        for (size_t gi = 0u; gi < m.groups.size(); ++gi)
        {
            const uint32_t matId = m.groups[gi].materialLinkId;
            if (matId == 0u)
                continue;
            const DpcMaterial* mat = FindMaterial(matId);
            DpcMaterial sharedMat;
            if (!mat && sharedCatalog_ && sharedCatalog_->FindMaterialByLinkId(matId, &sharedMat))
                mat = &sharedMat;
            if (!mat)
                continue;
            for (int s = 0; s < 8; ++s)
            {
                const uint32_t tid = mat->textureLinkIds[s];
                if (tid != 0u && requiredBitmapSet.insert(tid).second)
                    out->push_back(tid);
            }
        }
    };
    // The race signs stand in front of the car, and the map alone can fill the budget: their textures come first and on
    // top of it.
    for (size_t i = 0u; added_ && i < added_->size(); ++i)
        if (const ObjectDraw* object = FindObjectDraw((*added_)[i].lodLinkId))
            for (const std::vector<uint32_t>& part : object->partMeshes)
                for (const uint32_t mid : part)
                {
                    if (placedLoadAll_ && loadedMeshes_.count(mid) == 0u && unavailable_.count(mid) == 0u)
                        loadMesh(mid, true);
                    addMeshBitmaps(mid, &requiredBitmaps);
                }
    signBitmapBytes_ = 0u;
    for (const uint32_t tid : requiredBitmaps)
        if (const auto stub = bitmapHeaderMap_.find(tid); stub != bitmapHeaderMap_.end())
            signBitmapBytes_ += TrimmedBytes(stub->second);
    for (const uint32_t tid : residentBitmapIds_)
        if (requiredBitmapSet.insert(tid).second)
            requiredBitmaps.push_back(tid);
    for (const uint32_t mid : requiredMeshes)
        addMeshBitmaps(mid, &requiredBitmaps);
    RefreshParticleInstances(vehX, vehZ);
    for (size_t i = 0u; i < particleInstances_.size() + expectedEffects_.size(); ++i)
    {
        const std::vector<ParticleEmitterDef>& emitters =
            (i < particleInstances_.size() ? particleInstances_[i].def : expectedEffects_[i - particleInstances_.size()])->emitters;
        for (size_t e = 0u; e < emitters.size(); ++e)
        {
            const DpcMaterial* mat = FindMaterial(emitters[e].materialLinkId);
            const uint32_t tid = mat ? mat->textureLinkIds[0] : 0u;
            if (tid != 0u && requiredBitmapSet.insert(tid).second)
                requiredBitmaps.push_back(tid);
        }
    }

    // Touch already-loaded active bitmaps.
    const auto touchBitmap = [&](uint32_t tid) {
        const auto it = loadedBitmaps_.find(tid);
        if (it == loadedBitmaps_.end())
            return false;
        it->second.lastUsedTick = lruTick_;
        return true;
    };
    for (const uint32_t tid : requiredBitmaps)
        touchBitmap(tid);

    // Stream missing active bitmaps on demand within maxResidentBitmapBytes cap.
    const auto loadBitmap = [&](uint32_t tid) {
        DpcBitmap bm;
        if (const auto ahead = aheadBitmaps.find(tid); ahead != aheadBitmaps.end())
        {
            bm = static_cast<DpcBitmap&&>(ahead->second);
            aheadBitmaps.erase(ahead);
        }
        else if (!HasRoomForBitmap(tid) || !FetchTrimmedBitmap(tid, &bm))
            return false;
        NoteSolidBitmap(&bm);
        const bool solid = bm.solid;
        return AdoptBitmap(tid, static_cast<DpcBitmap&&>(bm), solid);
    };
    uint32_t bitmapsLoadedThisStep = 0u;
    for (size_t i = 0u; loadAll_ && i < requiredBitmaps.size() && bitmapsLoadedThisStep < budget_.maxBitmapsPerUpdate; ++i)
        if (readAhead(requiredBitmaps, i, false, budget_.maxBitmapsPerUpdate - bitmapsLoadedThisStep); loadedBitmaps_.find(requiredBitmaps[i]) == loadedBitmaps_.end() && loadBitmap(requiredBitmaps[i]))
            ++bitmapsLoadedThisStep;
    loadAll_ = loadAll_ && (meshesLoadedThisStep == budget_.maxMeshesPerUpdate || bitmapsLoadedThisStep == budget_.maxBitmapsPerUpdate);

    lap(&stepTimes_.textures);

    // 3b. The placed objects, after everything else. After a jump everything is loaded here, else the reader gets what is
    // missing: first that of the map, then the nearest.
    if (reader_ && placedLoadAll_ && reader_->job.Busy())
        FinishRead(true);
    readQueue_.clear();
    near_.meshRoom = budget_.maxResidentMeshBytes == 0u || telemetry_.residentMeshBytes + 512u * 1024u < budget_.maxResidentMeshBytes;
    for (const uint32_t mid : requiredMeshes)
        if (loadedMeshes_.count(mid) == 0u && unavailable_.count(mid) == 0u)
            RequestRead(mid, 0u, true, true);

    std::vector<uint32_t>&placedMeshes = near_.placedMeshes, &placedBitmaps = near_.placedBitmaps, &missingMeshes = near_.missingMeshes;
    placedMeshes = pieceMeshes;
    const size_t pieces = placedMeshes.size();
    CollectPlacedMeshes(&placedMeshes);
    placedStats_.meshes = static_cast<uint32_t>(placedMeshes.size() - pieces);
    placedStats_.meshBytes = 0u;
    placedStats_.missingMeshes = 0u;
    for (size_t i = 0u; i < placedMeshes.size(); ++i)
    {
        const uint32_t mid = placedMeshes[i];
        if (placedLoadAll_)
            readAhead(placedMeshes, i, true, kLoadedTogether);
        if (touchMesh(mid, requiredMeshSet.count(mid) == 0u) ||
            (placedLoadAll_ && unavailable_.count(mid) == 0u && loadMesh(mid, true)))
        {
            addMeshBitmaps(mid, &placedBitmaps);
            placedStats_.meshBytes += i >= pieces ? loadedMeshes_.at(mid).residentBytes : 0u;
        }
        else if (unavailable_.count(mid) == 0u)
        {
            missingMeshes.push_back(mid);
            placedStats_.missingMeshes += i >= pieces ? 1u : 0u;
        }
    }
    // What this step does not use can make way. Without room nothing is read: it would be thrown away in every step.
    for (const uint32_t tid : placedBitmaps)
        touchBitmap(tid);
    for (const auto& kv : loadedBitmaps_)
        near_.bitmapBytesInUse += kv.second.lastUsedTick == lruTick_ ? kv.second.residentBytes : 0u;
    lap(&stepTimes_.placed);
}

// Room in the heap for reading and unpacking it
bool Usa1SectorStreamer::HasRoomForBitmap(uint32_t link) const
{
    const auto stub = bitmapHeaderMap_.find(link);
    const int32_t size = stub != bitmapHeaderMap_.end() ? stub->second.declaredDataSize : 0;
    return HeapHasRoom(size > 0 ? 2u * static_cast<uint32_t>(size) : 256u * 1024u, "texture");
}

bool Usa1SectorStreamer::FetchTrimmedBitmap(uint32_t link, DpcBitmap* out) const
{
    if (!(FetchUsa1BitmapByLinkId(link, out, kStreamedBitmapDim) && out->bodyLoaded && !out->pixels.empty()) &&
        !(sharedCatalog_ && sharedCatalog_->FetchBitmapByLinkId(link, out, kStreamedBitmapDim) && out->bodyLoaded && !out->pixels.empty()))
        return false;
    TrimStreamedBitmapToMaxDim(out, kStreamedBitmapDim);
    return true;
}

// Queues it unless the reader has it in hand.
void Usa1SectorStreamer::RequestRead(uint32_t link, uint32_t bytes, bool isMesh, bool ofMap)
{
    if (reader_ && reader_->job.Busy())
        for (const Reader::Item& item : reader_->items)
            if (item.what.link == link)
                return;
    readQueue_.push_back({link, bytes, isMesh, ofMap});
}

std::vector<std::string> Usa1SectorStreamer::LoadedArchivePaths() const
{
    std::vector<std::string> paths;
    for (const StreamedSubArchive* sub : loadedSubArchives_)
        for (const std::string* path : {&sub->archivePath, &sub->companionArchivePath})
            if (!path->empty())
                paths.push_back(*path);
    return paths;
}

StreamedSubArchive* Usa1SectorStreamer::ReadSubArchive(uint32_t worldRef, const std::vector<std::string>& loaded, bool here) const
{
    const WorldRefDesc& wr = worldRefs_[worldRef];
    std::string fullPath = worldDirPath_;
    if (!fullPath.empty() && fullPath.back() != '/' && fullPath.back() != '\\')
        fullPath.push_back('/');
    fullPath += wr.archiveBasename;
    // Read block by block, the parsed scene grows beside the block.
    StreamArchiveFile onDisk;
    if (!onDisk.Open(fullPath.c_str()) || !HeapHasRoom(static_cast<uint32_t>(onDisk.Size()), wr.archiveBasename.c_str()))
        return nullptr;
    onDisk.Close();

    std::unique_ptr<StreamedSubArchive> sub(new (std::nothrow) StreamedSubArchive());
    if (!sub)
        return nullptr;
    sub->worldRefLinkId = wr.linkId;
    sub->worldRefIndex = worldRef;
    sub->archivePath = fullPath;
    const bool okGeom = LoadDpcSceneFromFile(fullPath.c_str(), &sub->geomScene);
    const bool okWorld = LoadWorldSceneFromFile(fullPath.c_str(), &sub->worldScene);
    if (!okGeom && !okWorld)
        return nullptr;

    // Check for companion USA1_HUB_<NAME>_<HASH>.DPC alongside USA1_REGION_HUB_<NAME>_<HASH>.DPC (or vice versa)
    // and merge all non-overlapping camp props/banners/trucks cleanly before backfilling meshes/textures.
    std::string compPath;
    if (ResolveCompanionHubArchivePath(worldDirPath_, wr.archiveBasename, &compPath) &&
        std::find(loaded.begin(), loaded.end(), compPath) == loaded.end())
    {
        DpcScene compGeom;
        WorldScene compWorld;
        const bool okCompGeom = LoadDpcSceneFromFile(compPath.c_str(), &compGeom);
        const bool okCompWorld = LoadWorldSceneFromFile(compPath.c_str(), &compWorld);
        if (okCompGeom || okCompWorld)
        {
            sub->companionArchivePath = compPath;
            sub->mergedCompanionNodes = MergeCompanionHubSubArchive(&sub->worldScene, &sub->geomScene, compWorld, &compGeom);
        }
    }

    for (DpcLod& lod : sub->geomScene.lods)
    {
        const WorldUserDefine* commands = sub->worldScene.FindUserDefine(lod.worldRefLinkId);
        ClassifyProp(commands ? commands->text : std::string(), &lod);
    }
#ifdef __vita__
    // Before the meshes of the main archive come in: those are ordered where they are read.
    OrderSceneTriangles(&sub->geomScene, true, wr.archiveBasename.c_str());
#endif
    sub->backfilledTextures = BackfillSubArchiveScene(sub->worldScene, &sub->geomScene, here, &sub->largeTextures);
#ifdef __vita__
    CutSceneTriangles(&sub->geomScene, sub->worldScene, wr.archiveBasename.c_str()); // the scene has copies of its own of the main archive's meshes
    MeasureDrawGroups(sub->geomScene, &sub->measures);
#endif
    if (gCasterSolid.get() > 0 || gCasterHoles.get() > 0) // the shadow casters ask after the upload took the pixels
        for (DpcBitmap& bitmap : sub->geomScene.bitmaps)
            NoteSolidBitmap(&bitmap);
    sub->estimatedBytes = EstimateDpcSceneBytes(sub->geomScene);
    return sub.release();
}

void Usa1SectorStreamer::TakeSubArchive(StreamedSubArchive* sub)
{
    sub->lastUsedTick = lruTick_;
    sub->active = true;
    for (size_t i = 0u; i < sub->worldScene.particles.size(); ++i)
        particleDefs_.emplace(sub->worldScene.particles[i].linkId, sub->worldScene.particles[i]);
    for (size_t i = 0u; i < sub->worldScene.nodes.size(); ++i)
        if (particleDefs_.find(sub->worldScene.nodes[i].objectLinkId) != particleDefs_.end())
            sub->particleNodes.push_back(static_cast<uint32_t>(i));
    loadedSubArchives_.push_back(sub);
    ++residencySerial_;
    telemetry_.residentSubArchiveBytes += sub->estimatedBytes;
    telemetry_.backfilledSubArchiveTextures += sub->backfilledTextures;
    ++telemetry_.totalSubArchiveLoads;
}

bool Usa1SectorStreamer::FinishArchive(const std::vector<uint32_t>& keep, bool wait)
{
    if (!archiveReader_ || !archiveReader_->job.Busy())
        return true;
    if (!archiveReader_->job.TakeResult(wait))
        return false;
    std::unique_ptr<StreamedSubArchive> sub(archiveReader_->sub);
    archiveReader_->sub = nullptr;
    if (sub && std::find(keep.begin(), keep.end(), sub->worldRefIndex) != keep.end() &&
        FindLoadedSubArchive(sub->worldRefLinkId) == nullptr)
    {
#ifdef __vita__
        if (perf::Enabled())
        {
            char note[96];
            snprintf(note, sizeof(note), "%s taken over, read beside in %u ms",
                     sub->archivePath.substr(sub->archivePath.find_last_of('/') + 1u).c_str(),
                     static_cast<unsigned>(archiveReader_->micros / 1000u));
            perf::Note(note);
        }
#endif
        TakeSubArchive(sub.release());
        ++telemetry_.subArchivesReadBeside;
    }
    return true;
}

bool Usa1SectorStreamer::UpdateAtPosition(float vehX, float vehZ)
{
    if (!isOpen_)
        return false;
    if (!near_.ready || near_.x != vehX || near_.z != vehZ)
        ListNear(vehX, vehZ);
    near_.ready = false;
    uint64_t lapStart = StepClock();
    const auto lap = [&lapStart](uint32_t* part) {
        const uint64_t now = StepClock();
        *part += static_cast<uint32_t>(now - lapStart);
        lapStart = now;
    };
    const WorldRefSelection& selection = near_.selection;
    std::vector<uint32_t>& requiredMeshes = near_.requiredMeshes;
    const std::vector<uint32_t>& placedMeshes = near_.placedMeshes;
    uint64_t bitmapBytesInUse = near_.bitmapBytesInUse;
    placedStats_.missingBitmaps = 0u;
    const auto wantBitmap = [&](uint32_t tid, bool placed) {
        if (loadedBitmaps_.count(tid) != 0u || unavailable_.count(tid) != 0u)
            return;
        const auto stub = bitmapHeaderMap_.find(tid);
        const uint32_t bytes = stub != bitmapHeaderMap_.end() ? TrimmedBytes(stub->second) : 0u;
        const bool fits = BitmapBudget() == 0u || bitmapBytesInUse + bytes <= BitmapBudget();
        if (fits && (stub == bitmapHeaderMap_.end() || (placed && placedLoadAll_))) // the shared archives only here: not in our tables
        {
            DpcBitmap bm;
            if (!HasRoomForBitmap(tid)) // tried again in the next step
                return;
            if (!FetchTrimmedBitmap(tid, &bm))
            {
                unavailable_.insert(tid);
                return;
            }
            NoteSolidBitmap(&bm);
            const bool solid = bm.solid;
            if (AdoptBitmap(tid, static_cast<DpcBitmap&&>(bm), solid))
            {
                bitmapBytesInUse += loadedBitmaps_.at(tid).residentBytes;
                return;
            }
        }
        else if (fits)
        {
            RequestRead(tid, bytes, false, false);
            bitmapBytesInUse += bytes;
        }
        placedStats_.missingBitmaps += placed ? 1u : 0u;
    };
    for (const uint32_t tid : near_.requiredBitmaps)
        wantBitmap(tid, false);
    for (const uint32_t tid : near_.placedBitmaps)
        wantBitmap(tid, true);
    for (const uint32_t mid : near_.missingMeshes)
        if (near_.meshRoom)
            RequestRead(mid, 0u, true, false);
    std::reverse(readQueue_.begin(), readQueue_.end());
    usedMeshes_.swap(requiredMeshes);
    usedMeshes_.insert(usedMeshes_.end(), placedMeshes.begin(), placedMeshes.end());
    PumpReader();
    RefreshWaiting();
    RefreshPlacedColliders(vehX, vehZ);
    lap(&stepTimes_.placed);

    // 4. WorldRef_Z archives. The ones that go went first (above).
    uint32_t archivesRead = 0u, missing = 0u;
    // Starting a thread takes up to 50 ms: with the first jump, not on the way.
    if (!archiveReader_ && near_.jumped && !worldRefs_.empty())
    {
        archiveReader_.reset(new ArchiveReader());
        ArchiveReader* const ahead = archiveReader_.get();
        const auto read = [this, ahead] {
            const uint64_t start = platform::GetProcessTimeMicros();
            ahead->sub = ReadSubArchive(ahead->worldRef, ahead->loaded, false);
            ahead->micros = static_cast<uint32_t>(platform::GetProcessTimeMicros() - start);
        };
        if (!ahead->job.Open("fuelgx_archive", 10, read, 256))
            archiveReader_.reset();
    }
    FinishArchive(selection.keep, false);
    for (size_t ci = 0u; ci < selection.load.size() && archivesRead < budget_.maxArchivesPerUpdate; ++ci)
    {
        const uint32_t wi = selection.load[ci];
        const WorldRefDesc& wr = worldRefs_[wi];
        if (FindLoadedSubArchive(wr.linkId) != nullptr)
            continue;

        ++missing;
        const bool region = (worldRefs_[wi].objectFlags & kWorldRefRegion) != 0u; // seen from far, the others belong to a race
        if (gArchAhead.get() > 0 && region && archivesSettled_ && archiveReader_)
        {
            if (archiveReader_->job.Busy())
                continue;
            archiveReader_->worldRef = wi;
            archiveReader_->loaded = LoadedArchivePaths();
            archiveReader_->job.Start();
            FinishArchive(selection.keep, false); // on the host it is there at once
            continue;
        }
        if (StreamedSubArchive* const sub = ReadSubArchive(wi, LoadedArchivePaths(), true))
        {
            TakeSubArchive(sub);
            ++archivesRead;
        }
    }
    archivesSettled_ = archivesSettled_ || missing == 0u;

    // 5. Final strict memory-cap enforcement for resident meshes & bitmaps.
    while (budget_.maxResidentMeshBytes > 0u && telemetry_.residentMeshBytes > budget_.maxResidentMeshBytes)
    {
        if (!EvictOneMeshLru(false) && !EvictOneMeshLru(true))
            break;
    }
    while (BitmapBudget() > 0u && telemetry_.residentBitmapBytes > BitmapBudget())
    {
        if (!EvictOneBitmapLru(false) && !EvictOneBitmapLru(true))
            break;
    }

    activeWorldRefIndices_.clear();
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
        activeWorldRefIndices_.push_back(loadedSubArchives_[i]->worldRefIndex);
    telemetry_.activeWorldRefs = static_cast<uint32_t>(activeWorldRefIndices_.size());
    telemetry_.loadedSubArchives = static_cast<uint32_t>(loadedSubArchives_.size());
    telemetry_.streamedMeshesLoaded = static_cast<uint32_t>(loadedMeshes_.size());
    telemetry_.streamedBitmapsLoaded = static_cast<uint32_t>(loadedBitmaps_.size());
    telemetry_.residentStreamBytes = telemetry_.residentMeshBytes + telemetry_.residentBitmapBytes;
    lap(&stepTimes_.archives);
    return true;
}

#ifdef __vita__

void Usa1SectorStreamer::BindRenderer(Renderer* r)
{
    boundRenderer_ = r;
    RegisterStreamerHandleTable(this);
}

void Usa1SectorStreamer::SetLightingState(const WorldLightingState& lighting)
{
    defaultLighting_ = lighting;
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
    {
        if (loadedSubArchives_[i])
            loadedSubArchives_[i]->renderPack.lighting = lighting;
    }
}

void Usa1SectorStreamer::ReleaseStreamedMeshGpu(Renderer* r, StreamedMeshEntry* entry)
{
    if (!entry || !entry->gpuUploaded)
        return;
    if (r)
    {
        for (size_t i = 0u; i < entry->vbs.size(); ++i)
            if (entry->vbs[i])
                r->DestroyVertexBuffer(entry->vbs[i]);
        for (size_t i = 0u; i < entry->ibs.size(); ++i)
            if (entry->ibs[i])
                r->DestroyIndexBuffer(entry->ibs[i]);
    }
    entry->vbs.clear();
    entry->ibs.clear();
    entry->submeshes.clear();
    entry->casterRuns.clear();
    entry->inCasterRuns.clear();
    entry->gpuUploaded = false;
    ++meshTableSerial_;
}

void Usa1SectorStreamer::ResolveCasterRuns(StreamedMeshEntry* entry) const
{
    std::vector<uint8_t> inRuns(entry->submeshes.size(), 0u);
    std::vector<GxmWorldCasterMesh> runs;
    for (size_t i = 0u; i < entry->submeshes.size(); ++i)
    {
        const GxmDrawSubmesh& sub = entry->submeshes[i];
        const DpcMaterial* mat = FindMaterial(sub.materialLinkId);
        if (!mat || !sub.material || sub.usesSkinning || sub.mesh.shaderId != 0u || sub.mesh.extraStreams ||
            sub.mesh.primType != PrimitiveTriangleList || mat->textureLinkIds[0] == 0u)
            continue;
        uint32_t flags = 0u;
        memcpy(&flags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
        if ((flags & 0x1000u) != 0u) // additive: casts nothing
            continue;
        const auto map = loadedBitmaps_.find(mat->textureLinkIds[0]);
        if (map == loadedBitmaps_.end())
            return; // asked again in the next slice
        if (!map->second.solid)
            continue;
        GxmWorldCasterMesh cm;
        cm.mesh = sub.mesh;
        cm.twoSided = (WithMaterialCull(flag::kDefault, flags) & (flag::kCullCCW | flag::kCullCW)) == 0u;
        runs.push_back(cm);
        inRuns[i] = 1u;
    }
    MergeCasterRuns(&runs);
    entry->casterRuns.swap(runs);
    entry->inCasterRuns.swap(inRuns);
}

// Of the large triangles stay those that are drawn without holes and without blending.
void Usa1SectorStreamer::ResolveWalls(StreamedMeshEntry* entry) const
{
    std::vector<OccluderTriangle> kept;
    for (OccluderTriangle t : entry->walls)
        for (const GxmDrawSubmesh& sub : entry->submeshes)
        {
            if (sub.groupIndex != t.group)
                continue;
            const DpcMaterial* mat = FindMaterial(sub.materialLinkId);
            if (!mat || !sub.material || mat->textureLinkIds[0] == 0u)
                break;
            uint32_t flags = 0u;
            memcpy(&flags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
            if ((flags & 0x3020u) != 0u)
                break;
            const auto map = loadedBitmaps_.find(mat->textureLinkIds[0]);
            if (map == loadedBitmaps_.end())
                return; // asked again in the next picture
            if (!map->second.solid)
                break;
            t.twoSided = (WithMaterialCull(flag::kDefault, flags) & (flag::kCullCCW | flag::kCullCW)) == 0u;
            kept.push_back(t);
            break;
        }
    entry->walls.swap(kept);
    entry->walls.shrink_to_fit();
    entry->wallsResolved = true;
}

// The part of `object` to draw at `dist` metres from its pivot. `visible`: as for KeepLook.
struct NeverAsked
{
    bool operator()() const { return false; }
};
template <class Object, class Draw, class Visible>
static uint32_t DrawPart(const Object& object, const Draw& draw, const WorldCullView& view, float dist, float scale, const Visible* visible)
{
    const uint32_t count = static_cast<uint32_t>(object.partMeshes.size());
    const int previous = (view.lodHistory && !view.resetLodHistory) ? draw.currentPart : -1;
    const uint32_t part = SelectPart(view, dist, dist - object.reach * draw.matrixScale, object.radius, object.range.lodDistance, scale, count, previous);
    if (object.looks.empty())
        return part;
    const auto look = [&object](uint32_t k) -> const PartLook& { return object.looks[k]; };
    return KeepLook(view, dist, object.range.lodDistance, scale, count, previous, part, look, &draw.keptLook, visible);
}

// The walls of the picture: objects that stand where the map has them, in full colour, with the part that will be drawn.
void Usa1SectorStreamer::EnterWalls(const WorldCullView& view, float maxDrawDistSq, GreatWalls* great) const
{
    const bool hasMovedNodes = moved_ && !moved_->nodes.empty();
    const float leastRadius = GreatWallRadius();
    for (const std::vector<ActiveNodeDraw>* draws : {&activeNodeDraws_, &placedDraws_})
        for (const ActiveNodeDraw& draw : *draws)
        {
            if (!draw.object || !draw.object->walls || draw.object->resolvedSerial != meshTableSerial_)
                continue;
            const ObjectDraw& object = *draw.object;
            if (!NodeIsShown(draw.shownInRace, budget_.activeCareerRaceNumber) ||
                (draw.shownAtGate >= 0 && draw.shownAtGate != budget_.raceGate) ||
                (hasMovedNodes && moved_->Find(draw.nodeLinkId)))
                continue;
            const Vec3f pivot = {draw.world.m[12], draw.world.m[13], draw.world.m[14]};
            const float dx = pivot.x - view.eye.x, dy = pivot.y - view.eye.y, dz = pivot.z - view.eye.z;
            const float distSq = dx * dx + dy * dy + dz * dz;
            if (distSq > maxDrawDistSq)
                continue;
            const float dist = sqrtf(distSq);
            if (ObjectFade(object.fadeDistance, object.range, draw.scale * view.fadeScale, dist, draw.alpha) *
                    (draw.farVisible ? 1.0f : ViewDistanceFade(view, dist)) < 0.999f)
                continue;
            const size_t part = DrawPart(object, draw, view, dist, draw.scale, static_cast<const NeverAsked*>(nullptr));
            if (part >= object.partReadyMeshes.size())
                continue;
            for (StreamedMeshEntry* entry : object.partReadyMeshes[part])
            {
                if (entry->walls.empty())
                    continue;
                const float radius = entry->localRadius * draw.matrixScale;
                if (great && radius < leastRadius)
                    continue;
                const Vec3f& lc = entry->localCenter;
                const float* m = draw.world.m;
                const Vec3f center = {lc.x * m[0] + lc.y * m[4] + lc.z * m[8] + m[12],
                                      lc.x * m[1] + lc.y * m[5] + lc.z * m[9] + m[13],
                                      lc.x * m[2] + lc.y * m[6] + lc.z * m[10] + m[14]};
                const float cx = center.x - view.eye.x, cy = center.y - view.eye.y, cz = center.z - view.eye.z;
                // From 25 times its radius away it covers a few cells only.
                if (cx * cx + cy * cy + cz * cz > 625.0f * radius * radius || !SphereInView(view, center, radius) ||
                    (!draw.farVisible && SphereBeyondViewDistance(view, center, radius)))
                    continue;
                if (!entry->wallsResolved)
                    ResolveWalls(entry);
                if (!entry->wallsResolved)
                    continue;
                if (great)
                {
                    if (!entry->walls.empty())
                        great->Add(entry->walls.data(), static_cast<uint32_t>(entry->walls.size()), draw.world,
                                   std::sqrt(cx * cx + cy * cy + cz * cz) - radius);
                    continue;
                }
                for (const OccluderTriangle& t : entry->walls)
                    view.walls->AddTriangle(t, draw.world, t.twoSided ? OcclusionPicture::Cull::None
                                                                      : OcclusionPicture::Cull::CounterClockwise);
            }
        }
}

void Usa1SectorStreamer::CollectGreatWalls(const WorldCullView& view, float maxDrawDist, GreatWalls* out)
{
    if (!isOpen_)
        return;
    const float reach = (IsFiniteFloat(maxDrawDist) && maxDrawDist > 0.0f) ? maxDrawDist : 5000.0f;
    EnterWalls(view, reach * reach, out);
    for (StreamedSubArchive* sub : loadedSubArchives_)
        if (sub->gpuUploaded)
        {
            sub->renderPack.activeCareerRace = budget_.activeCareerRaceNumber;
            sub->renderPack.moved = moved_;
            fuelgx::CollectGreatWalls(sub->renderPack, view, reach, out);
        }
}

size_t Usa1SectorStreamer::WallBytes() const
{
    size_t n = 0u;
    for (const auto& mesh : loadedMeshes_)
        n += mesh.second.walls.capacity();
    for (const StreamedSubArchive* sub : loadedSubArchives_)
        n += sub->renderPack.walls.capacity();
    return n * sizeof(OccluderTriangle);
}

void Usa1SectorStreamer::ReleaseStreamedBitmapGpu(Renderer* r, StreamedBitmapEntry* entry)
{
    if (!entry || entry->gxmSlotPoolIndex < 0)
        return;
    const size_t idx = static_cast<size_t>(entry->gxmSlotPoolIndex);
    if (idx < bitmapGpuPool_.size() && bitmapGpuPool_[idx])
    {
        GxmBitmapPoolSlot* slot = bitmapGpuPool_[idx];
        if (r && slot->occupied)
            gxm::ReleaseBitmapTexture(r, slot->record);
        std::vector<uint8_t>().swap(slot->pixels);
        memset(slot->record, 0, sizeof(slot->record));
        slot->linkId = 0u;
        slot->occupied = false;
        slot->usable = false;
    }
    entry->gxmSlotPoolIndex = -1;
}

uint32_t Usa1SectorStreamer::ResidentBitmapHandle(uint32_t linkId)
{
    const auto it = loadedBitmaps_.find(linkId);
    return it != loadedBitmaps_.end() ? EnsureBitmapGpuHandle(&it->second) : 0u;
}

uint32_t Usa1SectorStreamer::EnsureBitmapGpuHandle(StreamedBitmapEntry* entry)
{
    if (!entry)
        return 0u;
    if (entry->gxmSlotPoolIndex >= 0)
    {
        const size_t idx = static_cast<size_t>(entry->gxmSlotPoolIndex);
        if (idx < bitmapGpuPool_.size() && bitmapGpuPool_[idx] && bitmapGpuPool_[idx]->usable)
            return bitmapHandleBase_ + static_cast<uint32_t>(idx);
        return 0u;
    }

    size_t freeIdx = bitmapGpuPool_.size();
    for (size_t i = 0u; i < bitmapGpuPool_.size(); ++i)
    {
        if (bitmapGpuPool_[i] && !bitmapGpuPool_[i]->occupied)
        {
            freeIdx = i;
            break;
        }
    }
    if (freeIdx == bitmapGpuPool_.size())
    {
        GxmBitmapPoolSlot* slot = new (std::nothrow) GxmBitmapPoolSlot();
        if (!slot)
            return 0u;
        bitmapGpuPool_.push_back(slot);
    }

    GxmBitmapPoolSlot* slot = bitmapGpuPool_[freeIdx];
    slot->occupied = true;
    slot->linkId = entry->bitmap.linkId;
    slot->usable = PopulateEngineBitmapRecord(static_cast<DpcBitmap&&>(entry->bitmap), &slot->pixels, slot->record);
    if (slot->usable)
        UploadBitmapRecord(slot->record, &slot->pixels);
    entry->gxmSlotPoolIndex = static_cast<int32_t>(freeIdx);
    return slot->usable ? (bitmapHandleBase_ + static_cast<uint32_t>(freeIdx)) : 0u;
}

const EngineMaterial* Usa1SectorStreamer::EnsureMaterialGpu(uint32_t matLinkId, uint16_t shaderHint)
{
    if (matLinkId == 0u)
        return reinterpret_cast<const EngineMaterial*>(fallbackMaterial_);

    const auto existing = materialGpuCache_.find(matLinkId);
    GxmMaterialCacheEntry* mce = nullptr;
    if (existing != materialGpuCache_.end())
    {
        mce = existing->second;
    }
    else
    {
        const DpcMaterial* mat = FindMaterial(matLinkId);
        DpcMaterial sharedMat;
        if (!mat && sharedCatalog_ && sharedCatalog_->FindMaterialByLinkId(matLinkId, &sharedMat))
            mat = &sharedMat;
        if (!mat)
            return reinterpret_cast<const EngineMaterial*>(fallbackMaterial_);

        mce = new (std::nothrow) GxmMaterialCacheEntry();
        if (!mce)
            return reinterpret_cast<const EngineMaterial*>(fallbackMaterial_);
        mce->linkId = mat->linkId;
        memset(mce->record, 0, sizeof(mce->record));
        memcpy(mce->record + 0x04u, &mat->nameCrc, 4u);
        memcpy(mce->record + 0x0Cu, mat->rawParams, 0x88u);
        mce->materialFlags = mat->flags;
        mce->opacity = mat->opacity;
        materialGpuCache_.emplace(matLinkId, mce);
    }

    const DpcMaterial* mat = FindMaterial(matLinkId);
    DpcMaterial sharedMat;
    if (!mat && sharedCatalog_ && sharedCatalog_->FindMaterialByLinkId(matLinkId, &sharedMat))
        mat = &sharedMat;

    uint16_t bits = 0u;
    if (mat)
    {
        for (int s = 0; s < 8; ++s)
        {
            uint32_t h = 0u;
            const uint32_t tid = mat->textureLinkIds[s];
            if (tid != 0u)
            {
                auto bit = loadedBitmaps_.find(tid);
                if (bit != loadedBitmaps_.end())
                    h = EnsureBitmapGpuHandle(&bit->second);
            }
            memcpy(mce->record + bitmap::kMatOffTextureHandle0 + static_cast<size_t>(s) * 4u, &h, 4u);
            if (h != 0u)
                bits = static_cast<uint16_t>(bits | static_cast<uint16_t>(1u << s));
        }
    }
    const float f8C = RdF32(mce->record + 0x8Cu);
    const float f90 = RdF32(mce->record + 0x90u);
    if ((bits & 0x02u) != 0u && (f8C + f90) != 0.0f)
        bits = static_cast<uint16_t>(bits | 0x100u);
    if (bits == 0u)
        bits = 1u;

    const uint32_t origFlags = Rd32(mce->record + bitmap::kMatOffFlags);
    if (shaderHint < 32u)
        mce->shaderIds |= 1u << shaderHint;
    const auto keepDrawable = [&](uint32_t flags) { // by every vertex format that uses the material
        uint16_t kept = bits;
        for (uint32_t id = 0u; id < 32u && kept != 0u; ++id)
            if ((mce->shaderIds >> id) & 1u)
                kept = gameshader::SceneMaterialBits(id, flags, kept);
        return kept;
    };
    uint16_t kept = keepDrawable(origFlags);
    if (kept == 0u)
    {
        const uint32_t cleanFlags = origFlags & ~0x1Fu;
        memcpy(mce->record + bitmap::kMatOffFlags, &cleanFlags, 4u);
        kept = keepDrawable(cleanFlags);
    }
    bits = (kept != 0u) ? kept : static_cast<uint16_t>(1u);
    memcpy(mce->record + 0x44u, &bits, 2u);
    return reinterpret_cast<const EngineMaterial*>(mce->record);
}

void Usa1SectorStreamer::RefreshMaterialGpuTextures()
{
    for (auto it = materialGpuCache_.begin(); it != materialGpuCache_.end(); ++it)
        EnsureMaterialGpu(it->first, kKeepShaderIds);
}

void* Usa1SectorStreamer::ResolveStreamedBitmapHandle(uint32_t handle) const
{
    if (handle >= bitmapHandleBase_)
    {
        const uint32_t idx = handle - bitmapHandleBase_;
        if (idx < bitmapGpuPool_.size() && bitmapGpuPool_[idx] && bitmapGpuPool_[idx]->occupied)
            return bitmapGpuPool_[idx]->record;
    }
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
    {
        if (loadedSubArchives_[i]->gpuUploaded)
        {
            if (void* p = loadedSubArchives_[i]->gpuScene.ResolveBitmapHandle(handle))
                return p;
        }
    }
    return nullptr;
}

static void NoteUpload(StreamedSubArchive* sub, uint32_t step, uint32_t micros)
{
    ++sub->uploadPictures;
    sub->uploadMicros[step] = std::max(sub->uploadMicros[step], micros);
    if (sub->upload != StreamedSubArchive::Upload::Done || !perf::Enabled())
        return;
    char note[96];
    snprintf(note, sizeof(note), "archive given in %u pictures, longest: trim %u, scene %u, lists %u, copies %u us",
             static_cast<unsigned>(sub->uploadPictures), static_cast<unsigned>(sub->uploadMicros[0]), static_cast<unsigned>(sub->uploadMicros[1]),
             static_cast<unsigned>(sub->uploadMicros[2]), static_cast<unsigned>(sub->uploadMicros[3]));
    perf::Note(note);
}

// Gives an archive to the GPU, as much of it as `pieces` allows. True when it is there: from the next draw on it is seen, as a whole.
// It is read 5 km before its centre (kRegionLoadDistance), so the pictures this takes are not missed.
bool Usa1SectorStreamer::UploadSubArchive(Renderer* r, StreamedSubArchive* sub, UploadPieces* pieces)
{
    using Upload = StreamedSubArchive::Upload;
    upload_meter::Laps laps;
    const uint64_t start = StepClock();
    const Upload first = sub->upload;
    bool there = false;
    if (sub->upload == Upload::Waits)
    {
        if (!pieces->Alone())
            return false;
        // Trim streamed sub-archive prop/building DXT top mips (<= 256x256 diffuse, <= 128x128 auxiliary) on PS Vita
        // so multi-sector streaming across all WORLD/USA1_*.DPC sub-archives stays strictly inside the 64 MiB GXM window.
        std::unordered_set<uint32_t> slot0DiffuseIds;
        for (size_t mi = 0u; mi < sub->geomScene.materials.size(); ++mi)
        {
            const uint32_t t0 = sub->geomScene.materials[mi].textureLinkIds[0];
            if (t0 != 0u)
                slot0DiffuseIds.insert(t0);
        }
        // An archive may have been read while others were loaded: the limit for large objects counts all of them.
        uint32_t largeBytes = 0u;
        for (const StreamedSubArchive* other : loadedSubArchives_)
            largeBytes += other != sub ? other->largeTextureBytes : 0u;
        sub->largeTextureBytes = 0u;
        std::unordered_set<uint32_t> large;
        for (const uint32_t link : sub->largeTextures)
            for (const DpcBitmap& bitmap : sub->geomScene.bitmaps)
                if (const uint32_t more = bitmap.linkId == link ? MoreThanStreamed(bitmap) : 0u;
                    more != 0u && largeBytes + sub->largeTextureBytes + more <= kLargeTextureBytes)
                {
                    sub->largeTextureBytes += more;
                    large.insert(link);
                }
        if (sub->largeTextureBytes != 0u)
            FUELGX_LOG("large textures: %u of %u at 512, %u KiB more, %u KiB of other archives\n", static_cast<unsigned>(large.size()),
                       static_cast<unsigned>(sub->largeTextures.size()), static_cast<unsigned>(sub->largeTextureBytes >> 10),
                       static_cast<unsigned>(largeBytes >> 10));
        for (size_t bi = 0u; bi < sub->geomScene.bitmaps.size(); ++bi)
        {
            if (large.count(sub->geomScene.bitmaps[bi].linkId))
                continue;
            const int32_t capDim = slot0DiffuseIds.count(sub->geomScene.bitmaps[bi].linkId) ? 256 : 128;
            TrimVitaStreamedBitmapToMaxDim(&sub->geomScene.bitmaps[bi], capDim);
        }
        laps.To(&upload_meter::sums.archiveTexturesUs); // made smaller
        sub->handleBase = nextSubArchiveHandleBase_;
        nextSubArchiveHandleBase_ += kSubArchiveHandleStep;
        // Round and round, long after the last use: the plants' handles begin at the end (retail_vegetation_gxm.cpp).
        if (nextSubArchiveHandleBase_ >= kSubArchiveHandleEnd)
            nextSubArchiveHandleBase_ = kSubArchiveHandleBase;
        ReleaseUploadedScene(r, &sub->gpuScene);
        sub->gpuScene = GxmUploadedScene();
        sub->upload = Upload::Scene;
    }
    if (sub->upload == Upload::Scene)
    {
        if (UploadSceneSome(r, &sub->geomScene, &sub->gpuScene, sub->handleBase, pieces) == SceneUpload::Done)
        {
            const DpcScene& g = sub->geomScene;
            const bool materialsOnly = g.meshes.empty() && g.surfaces.empty() && (!g.materials.empty() || !g.bitmaps.empty());
            sub->upload = sub->gpuScene.submeshes.empty() && !materialsOnly ? Upload::Done : Upload::Lists; // Done: nothing to draw
        }
        laps.Skip(); // counts itself
    }
    if (sub->upload == Upload::Lists && pieces->More())
    {
        if (!sub->packWork)
        {
            FixupUploadedSceneMaterialAnims(sub->worldScene, &sub->gpuScene);
            sub->packWork.reset(new WorldPackWork());
        }
        RotShapeSource rotShapes;
        rotShapes.shapes = &rotShapeMap_;
        rotShapes.material = [](void* context, uint32_t link) {
            return static_cast<Usa1SectorStreamer*>(context)->EnsureMaterialGpu(link, kShaderRotShapeNormal);
        };
        rotShapes.context = this;
        rotShapes.skinRigs = &skinRigs_;
        if (sub->packWork->Go(r, sub->worldScene, sub->geomScene, sub->gpuScene, &sub->renderPack, &rotShapes, pieces, &sub->measures))
        {
            sub->packWork.reset();
            sub->measures = DrawGroupMeasures();
            sub->renderPack.hasSkybox = false; // Keep atmospheric GxmSkyDomePack unobstructed by sub-archive Warp_Z
            sub->renderPack.lighting = defaultLighting_;
            sub->gpuUploaded = there = true;
            // Re-install streamer handle resolver (which delegates to both streamed bitmaps and sub-archive gpuScenes).
            RegisterStreamerHandleTable(this);
            sub->upload = Upload::Copies;
        }
    }
    if (sub->upload == Upload::Copies && pieces->Alone())
    {
        // Free duplicate CPU mesh VB/IB & bitmap pixel vectors now that GXM buffers & gpuScene are staged,
        // retaining mesh/lod/surface headers & bounds for PhysicWorldIndex queries.
        for (size_t mi = 0u; mi < sub->geomScene.meshes.size(); ++mi)
        {
            for (size_t vi = 0u; vi < sub->geomScene.meshes[mi].vbs.size(); ++vi)
                std::vector<uint8_t>().swap(sub->geomScene.meshes[mi].vbs[vi].bytes);
            for (size_t ii = 0u; ii < sub->geomScene.meshes[mi].ibs.size(); ++ii)
                std::vector<uint16_t>().swap(sub->geomScene.meshes[mi].ibs[ii].indices);
            std::vector<Vec3f>().swap(sub->geomScene.meshes[mi].cpuPoints);
        }
        std::vector<DpcBitmap>().swap(sub->geomScene.bitmaps);
        sub->upload = Upload::Done;
        laps.To(&upload_meter::sums.archiveListsUs);
    }
    NoteUpload(sub, static_cast<uint32_t>(first), static_cast<uint32_t>(StepClock() - start));
    return there;
}

uint32_t Usa1SectorStreamer::UploadActiveSectorsToGxm(Renderer* r, uint32_t maxBytes)
{
    if (!r || !isOpen_)
        return 0u;
    boundRenderer_ = r;
    RegisterStreamerHandleTable(this);

    uint32_t uploadedCount = 0u;
    const uint64_t start = StepClock();

    // 1. Ensure all resident bitmaps have GPU records ready.
    upload_meter::Laps laps;
    uint32_t bytes = 0u;
    if (uploadsPending_)
    {
        for (auto it = loadedBitmaps_.begin(); it != loadedBitmaps_.end() && bytes < maxBytes; ++it)
            if (it->second.gxmSlotPoolIndex < 0)
            {
                EnsureBitmapGpuHandle(&it->second);
                bytes += it->second.residentBytes;
            }
        laps.To(&upload_meter::sums.mapTexturesUs);
        if (bytes == 0u)
            RefreshMaterialGpuTextures();
        laps.To(&upload_meter::sums.mapMaterialsUs);
    }
    const bool textures = bytes != 0u; // the materials and meshes follow in the next call

    // 2. Upload any resident USA1.DPC meshes not yet uploaded to GXM.
    const bool meshes = uploadsPending_ && (!textures || maxBytes == UINT32_MAX);
    for (auto it = loadedMeshes_.begin(); meshes && it != loadedMeshes_.end() && bytes < maxBytes; ++it)
    {
        StreamedMeshEntry& entry = it->second;
        if (entry.gpuUploaded || !entry.mesh.bodyLoaded || entry.mesh.vbs.empty() || entry.mesh.groups.empty())
            continue;

        bytes += entry.residentBytes;
        const DpcMesh& m = entry.mesh;
        std::vector<VertexBuffer*> meshVbs(m.vbs.size(), nullptr);
        std::vector<IndexBuffer*> meshIbs(m.ibs.size(), nullptr);
        bool ok = true;

        for (size_t vi = 0u; vi < m.vbs.size() && ok; ++vi)
        {
            const DpcVertexStream& svb = m.vbs[vi];
            if (svb.bytes.empty())
                continue;
            const uint32_t flags = svb.flags ? svb.flags : (BufferPoolManaged | BufferWriteOnly);
            VertexBuffer* vb = r->CreateVertexBuffer(static_cast<uint32_t>(svb.bytes.size()), flags);
            if (!vb)
            {
                ok = false;
                break;
            }
            entry.vbs.push_back(vb);
            void* dst = gxm::LockVertexBuffer(vb, 0, 0, 0);
            if (!dst)
            {
                ok = false;
                break;
            }
            memcpy(dst, svb.bytes.data(), svb.bytes.size());
            gxm::UnlockVertexBuffer(vb);
            meshVbs[vi] = vb;
        }

        for (size_t ii = 0u; ii < m.ibs.size() && ok; ++ii)
        {
            const DpcIndexStream& sib = m.ibs[ii];
            if (sib.indices.empty())
                continue;
            const uint32_t flags = sib.flags ? sib.flags : (BufferPoolManaged | BufferWriteOnly);
            IndexBuffer* ib = r->CreateIndexBuffer(sib.indexCount, flags);
            if (!ib)
            {
                ok = false;
                break;
            }
            entry.ibs.push_back(ib);
            void* dst = gxm::LockIndexBuffer(ib, 0, 0, 0);
            if (!dst)
            {
                ok = false;
                break;
            }
            memcpy(dst, sib.indices.data(), sib.indices.size() * sizeof(uint16_t));
            gxm::UnlockIndexBuffer(ib);
            meshIbs[ii] = ib;
        }

        if (!ok)
        {
            if (m.hasBounds)
        {
            entry.localCenter = {0.5f * (m.bboxMin.x + m.bboxMax.x), 0.5f * (m.bboxMin.y + m.bboxMax.y),
                                 0.5f * (m.bboxMin.z + m.bboxMax.z)};
            entry.localRadius = 0.5f * Distance(m.bboxMin, m.bboxMax);
        }
        entry.gpuUploaded = true;
            ReleaseStreamedMeshGpu(r, &entry);
            continue;
        }

        for (size_t gi = 0u; gi < m.groups.size(); ++gi)
        {
            const DpcDrawGroup& dg = m.groups[gi];
            if (dg.shaderId == 8u || !IsValidMeshShaderId(dg.shaderId) || dg.primCount == 0u)
                continue;
            if (dg.vbIndex >= meshVbs.size() || !meshVbs[dg.vbIndex])
                continue;
            if (dg.ibIndex >= meshIbs.size() || !meshIbs[dg.ibIndex])
                continue;
            const DpcMaterial* material = FindMaterial(dg.materialLinkId);
            if (material && !MaterialIsDrawn(material->flags))
                continue;

            GxmDrawSubmesh sub;
            sub.mesh = EngineMesh();
            sub.mesh.stream0 = meshVbs[dg.vbIndex];
            sub.mesh.indices = meshIbs[dg.ibIndex];
            sub.mesh.extraStreams = nullptr;
            sub.mesh.reserved0C = 0u;
            sub.mesh.primType = dg.primType;
            sub.mesh.shaderId = dg.shaderId;
            sub.mesh.minVertexIndex = dg.minVertexIndex;
            sub.mesh.numVertices = dg.numVertices;
            sub.mesh.startIndex = dg.startIndex;
            sub.mesh.primCount = dg.primCount;
            sub.mesh.baseVertexIndex = dg.baseVertexIndex;
            sub.mesh.startVertex = dg.startVertex;
            sub.mesh.stride = dg.stride ? dg.stride : static_cast<uint16_t>(m.vbs[dg.vbIndex].stride);
            sub.material = EnsureMaterialGpu(dg.materialLinkId, dg.shaderId);
            sub.meshLinkId = m.linkId;
            sub.materialLinkId = dg.materialLinkId;
            sub.groupIndex = static_cast<uint32_t>(gi);
            sub.usesSkinning = IsSkinnedMeshShader(dg.shaderId);
            entry.submeshes.push_back(sub);
        }
        if (m.hasBounds)
        {
            entry.localCenter = {0.5f * (m.bboxMin.x + m.bboxMax.x), 0.5f * (m.bboxMin.y + m.bboxMax.y),
                                 0.5f * (m.bboxMin.z + m.bboxMax.z)};
            entry.localRadius = 0.5f * Distance(m.bboxMin, m.bboxMax);
        }
        const bool great = LandHideOn() && entry.localRadius >= GreatWallKeptRadius();
        if (m.hasBounds && (great || (WallCullOn() && entry.localRadius >= kLeastWallRadius)))
        {
            OccluderPicker picker(2.0f, great ? kMostGreatTriangles : 64u);
            for (const GxmDrawSubmesh& sub : entry.submeshes)
                if (!sub.usesSkinning)
                    PickWalls(m, sub.groupIndex, &picker);
            entry.walls = picker.Take();
            entry.wallsResolved = false;
        }
        entry.gpuUploaded = true;
        ++meshTableSerial_;
        ++uploadedCount;
        // From now on only bounds, groups and collision shapes are needed.
        for (DpcVertexStream& stream : entry.mesh.vbs)
            std::vector<uint8_t>().swap(stream.bytes);
        for (DpcIndexStream& stream : entry.mesh.ibs)
            std::vector<uint16_t>().swap(stream.indices);
        std::vector<Vec3f>().swap(entry.mesh.cpuPoints);
    }

    laps.To(&upload_meter::sums.mapMeshesUs);
    if (bytes == 0u || maxBytes == UINT32_MAX)
    {
        if (textures)
            RefreshMaterialGpuTextures();
        uploadsPending_ = false;
    }
    laps.To(&upload_meter::sums.mapMaterialsUs);

    // A handful of quads each, their textures are always there.
    for (const PlacedCards& cards : placedCards_)
    {
        if (cardSets_.count(cards.shape) != 0u)
            continue;
        std::vector<const EngineMaterial*> materials;
        for (const uint32_t link : cards.shape->materialLinkIds)
            materials.push_back(EnsureMaterialGpu(link, kShaderRotShapeNormal));
        BuildRetailRotShapeSet(r, *cards.shape, materials, &cardSets_[cards.shape]);
    }

    // 3. The WorldRef_Z archives that are read but not drawn yet, one after the other. The map goes first.
    UploadPieces pieces(gCampSlices.get() > 0 ? maxBytes : UploadPieces::kWhole);
    pieces.Before(maxBytes == UploadPieces::kWhole ? 0u : bytes);
    gxm::ArchiveInPieces(!pieces.Whole());
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
        if (loadedSubArchives_[i]->upload != StreamedSubArchive::Upload::Done)
        {
            uploadedCount += UploadSubArchive(r, loadedSubArchives_[i], &pieces) ? 1u : 0u;
            if (loadedSubArchives_[i]->upload != StreamedSubArchive::Upload::Done)
                break; // goes on in the next picture
        }
    gxm::ArchiveInPieces(false);
    gxm::KeepSpareBlock(maxBytes == UploadPieces::kWhole);
    stepTimes_.upload = static_cast<uint32_t>(StepClock() - start);
    return uploadedCount;
}

uint32_t Usa1SectorStreamer::EnqueueParticleDraws(Renderer* r, const WorldCullView& view)
{
    if (!r || !isOpen_)
        return 0u;
    RegisterStreamerHandleTable(this);
    UploadRetailLight(r, CurrentRetailLight());
    const ParticleMaterialFn material = [](void* self, uint32_t linkId, const uint8_t** mean) -> const EngineMaterial* {
        Usa1SectorStreamer* s = static_cast<Usa1SectorStreamer*>(self);
        const DpcMaterial* found = s->FindMaterial(linkId);
        const DpcBitmap* map = found ? s->FindLoadedBitmap(found->textureLinkIds[0]) : nullptr;
        *mean = map && map->mean[3] != 0u ? map->mean : nullptr;
        return found ? s->EnsureMaterialGpu(linkId, 13u) : nullptr;
    };
    return EnqueueWorldParticleDraws(r, &particlePack_, particleInstances_, view, budget_.activeCareerRaceNumber,
                                     material, this);
}

static void SetGouraudDefault(Renderer* r, const Vec3f& c)
{
    const float rgba[4] = {c.x, c.y, c.z, 1.0f};
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(14u)))
        memcpy(block + 0x10u, rgba, sizeof(rgba));
}

uint32_t Usa1SectorStreamer::EnqueueStreamedWorldDraws(Renderer* r, const WorldCullView& view,
                                                       float maxDrawDist, WorldDrawStats* statsOut)
{
    WorldDrawStats totalStats;
    if (!r || !isOpen_)
    {
        if (statsOut)
            *statsOut = totalStats;
        return 0u;
    }

    RegisterStreamerHandleTable(this);
    uint32_t totalQueued = 0u;
    if (view.walls)
    {
        const float reach = (IsFiniteFloat(maxDrawDist) && maxDrawDist > 0.0f) ? maxDrawDist : 5000.0f;
        EnterWalls(view, reach * reach, nullptr);
        for (StreamedSubArchive* sub : loadedSubArchives_)
            if (sub->gpuUploaded)
            {
                sub->renderPack.activeCareerRace = budget_.activeCareerRaceNumber;
                sub->renderPack.moved = moved_;
                EnterWorldWalls(sub->renderPack, view, reach);
            }
        totalStats.wallTriangles = view.walls->Triangles();
    }

    // 1. Draw active WorldRef_Z sub-archive render packs via EnqueueWorldDraws.
    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
    {
        StreamedSubArchive* sub = loadedSubArchives_[i];
        if (!sub->gpuUploaded)
            continue;
        sub->renderPack.activeCareerRace = budget_.activeCareerRaceNumber;
        sub->renderPack.worldTimeSec = worldTimeSec_;
        sub->renderPack.moved = moved_;
        sub->renderPack.fallen = fallen_;
        sub->renderPack.skipTestedCasters = (static_cast<int>(gCasterSkip.get()) & 1) != 0;
        WorldDrawStats subStats;
        totalQueued += EnqueueWorldDraws(r, sub->renderPack, view, maxDrawDist, &subStats);
        totalStats.skyboxFacesQueued += subStats.skyboxFacesQueued;
        totalStats.totalInstances += subStats.totalInstances;
        totalStats.visibleInstances += subStats.visibleInstances;
        totalStats.culledByDistance += subStats.culledByDistance;
        totalStats.culledByFrustum += subStats.culledByFrustum;
        totalStats.culledBySize += subStats.culledBySize;
        totalStats.culledByWalls += subStats.culledByWalls;
        totalStats.batchedSubmeshes += subStats.batchedSubmeshes;
        totalStats.reducedLodInstances += subStats.reducedLodInstances;
        totalStats.submeshesQueued += subStats.submeshesQueued;
        totalStats.skinnedSubmeshesQueued += subStats.skinnedSubmeshesQueued;
        totalStats.billboardInstancesQueued += subStats.billboardInstancesQueued;
        totalStats.trianglesQueued += subStats.trianglesQueued;
    }

    // 2. Draw active DisplaySEAD USA1.DPC streamed mesh instances (upload light lazily on first visible draw).
    bool section2LightUploaded = false;

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind     = cur.kind();
    const uint8_t savedSortA    = cur.sortA();
    const uint8_t savedSortB    = cur.sortB();
    const uint8_t savedSortC    = cur.sortC();
    const uint8_t savedVariant  = cur.variant();
    const uint16_t savedFlags   = cur.renderFlags();
    const uint16_t savedMaskOr  = cur.featureMaskOr();
    const uint16_t savedMaskAnd = cur.featureMaskAnd();
    const float savedDepthKey   = cur.depthKey();

    const Vec3f& camPos = view.eye;
    const float effMaxDist = (IsFiniteFloat(maxDrawDist) && maxDrawDist > 0.0f) ? maxDrawDist : 5000.0f;
    const float effMaxDistSq = effMaxDist * effMaxDist;
    WorldSkinUploader skinUploader;
    const EngineMaterial* fallbackMat = reinterpret_cast<const EngineMaterial*>(fallbackMaterial_);
    const bool casters = view.minRadius > 0.0f; // a shadow slice
    const bool boxes = BoxCullOn(casters);
    const bool hasMovedNodes = moved_ && !moved_->nodes.empty();
    WorldCullView flyingView = view; // as far as in the original, also where the ordinary objects end sooner
    flyingView.viewDistance = fmaxf(view.viewDistance, kObjectViewDistance);

    const bool mainView = view.minRadius == 0.0f;
    const auto note = [mainView](uint32_t node, solid_check::Fate fate) {
        if (mainView)
            solid_check::Note(node, fate);
    };
    if (mainView)
        placedStats_.drawnParts = placedStats_.draws = placedStats_.triangles = placedStats_.vertices = placedStats_.flyingDraws = 0u;
    const size_t nodeCount = activeNodeDraws_.size(), standing = nodeCount + placedDraws_.size();
    const size_t pieces = standing + (moved_ ? moved_->pieces.size() : 0u);
    static std::vector<uint32_t> chosen; // game thread; of the standing ones, the others are always looked at
    const int search = solid_check::g_notes ? 0 : static_cast<int>(g_worldSearch.get());
    if (search > 0)
    {
        const bool renewed = searchStale_;
        if (searchStale_)
        {
            searchPoints_.clear();
            for (const std::vector<ActiveNodeDraw>* draws : {&activeNodeDraws_, &placedDraws_})
                for (const ActiveNodeDraw& draw : *draws) // without an object: chosen or not, it is not drawn
                    searchPoints_.push_back(MakeSearchPoint({draw.world.m[12], draw.world.m[13], draw.world.m[14]},
                                                            draw.object ? draw.object->fadeDistance : 0.0f,
                                                            draw.object ? draw.object->range : DpcDrawRange(), draw.scale, draw.solid, draw.nodeLinkId));
            searchStale_ = false;
        }
        SearchLeftOut left;
        const float margin = SearchMargin(search, -10.0f);
        if (renewed || searchFadeScale_ != view.fadeScale || searchSolidSeen_ != solid_check::SolidSeen() || searchMargin_ != margin)
        {
            searchFadeScale_ = view.fadeScale;
            searchSolidSeen_ = solid_check::SolidSeen();
            searchMargin_ = margin;
            SetSearchEnds(&searchPoints_, searchFadeScale_, searchSolidSeen_, margin);
        }
        SearchPoints(searchPoints_, view.eye, hasMovedNodes ? moved_->filter : nullptr, &chosen, &left);
        if (search == 1)
        {
            totalStats.totalInstances += left.faded;
            totalStats.culledByDistance += left.faded;
        }
    }
    SearchCheck check(chosen);
    const size_t standingLooks = search == 1 ? chosen.size() : standing;
    const size_t looks = standingLooks + (pieces - standing) + (added_ ? added_->size() : 0u);
    for (size_t look = 0u; look < looks; ++look)
    {
        const size_t ni = look >= standingLooks ? standing + (look - standingLooks) : search == 1 ? chosen[look] : look;
        const bool placed = ni >= nodeCount && ni < standing;
        const MovedObjects::Piece* piece = ni >= pieces     ? &(*added_)[ni - pieces]
                                             : ni >= standing ? &moved_->pieces[ni - standing]
                                                              : nullptr;
        if (piece && pieceDraws_.count(piece->lodLinkId) == 0u)
            pieceDraws_[piece->lodLinkId].object = FindObjectDraw(piece->lodLinkId);
        const ActiveNodeDraw& draw = piece ? pieceDraws_[piece->lodLinkId] : placed ? placedDraws_[ni - nodeCount] : activeNodeDraws_[ni];
        const MovedObjects::Pose* moved = hasMovedNodes && !piece ? moved_->Find(draw.nodeLinkId) : nullptr;
        const uint32_t noted = solid_check::g_notes && piece ? AddedKey(*piece) : draw.nodeLinkId;
        if (!draw.object || (moved && moved->gone) || !NodeIsShown(draw.shownInRace, budget_.activeCareerRaceNumber) ||
            (draw.shownAtGate >= 0 && draw.shownAtGate != budget_.raceGate))
        {
            note(noted, solid_check::Fate::Hidden);
            continue;
        }
        const ObjectDraw& object = *draw.object;
        const Mat4 world = piece ? piece->world : moved ? MovedMatrix(*moved, draw.world) : draw.world;
        const float worldScale = piece ? piece->scale : draw.scale;

        ++totalStats.totalInstances;
        const Vec3f pivot = {world.m[12], world.m[13], world.m[14]};
        const float pdx = pivot.x - camPos.x, pdy = pivot.y - camPos.y, pdz = pivot.z - camPos.z;
        const float pivotDistSq = pdx * pdx + pdy * pdy + pdz * pdz;
        if (pivotDistSq > effMaxDistSq)
        {
            ++totalStats.culledByDistance;
            continue;
        }
        const float pivotDist = sqrtf(pivotDistSq);
        const WorldCullView& reach = piece && piece->flies ? flyingView : view;
        const float fadeScale = draw.solid && solid_check::SolidSeen()
                                    ? SolidFadeScale(object.fadeDistance, worldScale, view.fadeScale)
                                    : view.fadeScale;
        const float ownFade = ObjectFade(object.fadeDistance, object.range, worldScale * fadeScale, pivotDist,
                                         piece ? piece->alpha : draw.alpha);
        const auto fadeNow = [&] {
            return ownFade * (draw.farVisible ? 1.0f : ViewDistanceFade(reach, pivotDist, object.radius * draw.matrixScale));
        };
        float fade = fadeNow();
        if (fade < kMinVisibleFade)
        {
            note(noted, solid_check::Fate::Faded);
            ++totalStats.culledByDistance;
            continue;
        }
        note(noted, solid_check::Fate::NotLoaded); // until a part is found
        if (search > 1 && ni < standing && !check.Chosen(ni))
            FUELGX_LOG("FAIL worldsearch: object %08x of the map was not chosen (%s)\n", static_cast<unsigned>(draw.nodeLinkId), casters ? "shadow" : "view");

        // Resolve this object's loaded mesh pointers once per mesh-table change instead of per node per pass.
        const int partCount = static_cast<int>(object.partMeshes.size());
        if (object.resolvedSerial != meshTableSerial_)
        {
            object.resolvedSerial = meshTableSerial_;
            object.readyPartMask = 0u;
            static std::vector<PartLook> looks; // game thread; most objects need none of their own
            looks.assign(static_cast<size_t>(partCount), PartLook());
            object.partReadyMeshes.resize(static_cast<size_t>(partCount));
            float largest = 0.0f, reach = 0.0f;
            for (int pi = 0; pi < partCount; ++pi)
            {
                auto& dst = object.partReadyMeshes[static_cast<size_t>(pi)];
                dst.clear();
                const std::vector<uint32_t>& ids = object.partMeshes[static_cast<size_t>(pi)];
                bool anySub = false;
                PartLookSum look;
                if (pi == 0)
                    object.walls = false;
                for (size_t k = 0u; k < ids.size(); ++k)
                {
                    const auto it = loadedMeshes_.find(ids[k]);
                    if (it != loadedMeshes_.end() && it->second.gpuUploaded && !it->second.waitsForTextures)
                    {
                        dst.push_back(&it->second);
                        const float r = object.skinRig ? object.skinRig->boundsRadius : it->second.localRadius;
                        largest = fmaxf(largest, r);
                        reach = fmaxf(reach, r + Distance(object.skinRig ? object.skinRig->boundsCenter : it->second.localCenter, Vec3f{0.0f, 0.0f, 0.0f}));
                        object.walls = object.walls || (!object.skinRig && !it->second.walls.empty());
                        if (!it->second.submeshes.empty())
                            anySub = true;
                        for (const GxmDrawSubmesh& sub : it->second.submeshes)
                        {
                            const DpcMaterial* own = FindMaterial(sub.materialLinkId);
                            const DpcBitmap* map = own ? FindLoadedBitmap(own->textureLinkIds[0]) : nullptr;
                            look.Add(sub.mesh.primCount, HasGloss(sub.material), map && map->mean[3] != 0u ? map->mean : nullptr,
                                     own ? own->diffuse : Vec3f{1.0f, 1.0f, 1.0f});
                        }
                    }
                }
                looks[static_cast<size_t>(pi)] = look.Look();
                if (anySub && pi < 32)
                    object.readyPartMask |= 1u << static_cast<uint32_t>(pi);
            }
            object.radius = largest > 0.0f ? largest : 1.0e9f;
            object.reach = reach;
            bool loses = false;
            for (size_t a = 0u; a < looks.size(); ++a)
                for (size_t b = a + 1u; b < looks.size(); ++b)
                    loses = loses || LosesLook(looks[a], looks[b]);
            if (loses)
                object.looks = looks;
            else
                object.looks.clear();
            fade = fadeNow();
            if (fade < kMinVisibleFade)
            {
                note(noted, solid_check::Fate::Faded);
                ++totalStats.culledByDistance;
                continue;
            }
        }
        // One part by the retail distance rule; a part that is not loaded yet is replaced by a loaded one.
        const auto inView = [&] {
            for (const std::vector<StreamedMeshEntry*>& ready : object.partReadyMeshes)
                for (const StreamedMeshEntry* e : ready)
                {
                    const Vec3f lc = object.skinRig ? object.skinRig->boundsCenter : e->localCenter;
                    const float* m = world.m;
                    const Vec3f center = {lc.x * m[0] + lc.y * m[4] + lc.z * m[8] + m[12], lc.x * m[1] + lc.y * m[5] + lc.z * m[9] + m[13],
                                          lc.x * m[2] + lc.y * m[6] + lc.z * m[10] + m[14]};
                    if (SphereInView(view, center, (object.skinRig ? object.skinRig->boundsRadius : e->localRadius) * draw.matrixScale) &&
                        (object.skinRig || !e->mesh.hasBounds || BoxInView(view, PlacedBox(e->mesh.bboxMin, e->mesh.bboxMax, world))))
                        return true;
                }
            return false;
        };
        // The pieces of a kind share one `draw`, so none of them asks for room.
        const int wanted = static_cast<int>(DrawPart(object, draw, view, pivotDist, worldScale, piece ? nullptr : &inView));
        if (view.lodHistory)
            draw.currentPart = static_cast<int16_t>(wanted);
        if (object.readyPartMask == 0u && partCount <= 32)
            continue;
        auto isPartReady = [&](int pi) -> bool {
            if (pi < 32)
                return (object.readyPartMask & (1u << static_cast<uint32_t>(pi))) != 0u;
            for (const StreamedMeshEntry* e : object.partReadyMeshes[static_cast<size_t>(pi)])
                if (!e->submeshes.empty())
                    return true;
            return false;
        };
        int partIndex = -1;
        for (int pi = wanted; pi < partCount && partIndex < 0; ++pi)
            if (isPartReady(pi))
                partIndex = pi;
        for (int pi = wanted - 1; pi >= 0 && partIndex < 0; --pi)
            if (isPartReady(pi))
                partIndex = pi;
        if (partIndex < 0)
            continue;
        const std::vector<StreamedMeshEntry*>& readyList = object.partReadyMeshes[static_cast<size_t>(partIndex)];
        const float matrixScale = (piece || moved) ? MaxAxisScaleRowMajorLocal(world) : draw.matrixScale;
        if (view.minHeavyPixels > 0.0f && !casters)
        {
            uint32_t triangles = 0u;
            Vec3f lo = {1.0e9f, 1.0e9f, 1.0e9f}, hi = {-1.0e9f, -1.0e9f, -1.0e9f};
            for (const StreamedMeshEntry* e : readyList)
            {
                for (const GxmDrawSubmesh& sub : e->submeshes)
                    triangles += sub.mesh.primCount;
                if (e->mesh.hasBounds)
                {
                    lo = {fminf(lo.x, e->mesh.bboxMin.x), fminf(lo.y, e->mesh.bboxMin.y), fminf(lo.z, e->mesh.bboxMin.z)};
                    hi = {fmaxf(hi.x, e->mesh.bboxMax.x), fmaxf(hi.y, e->mesh.bboxMax.y), fmaxf(hi.z, e->mesh.bboxMax.z)};
                }
            }
            fade *= HeavyFade(view, hi.y >= lo.y && IsHeavy(triangles, lo, hi), object.radius * matrixScale, pivotDist);
            if (fade < kMinVisibleFade)
            {
                note(noted, solid_check::Fate::Small);
                ++totalStats.culledBySize;
                continue;
            }
        }

        // gGouraudDefault, white from UploadRetailLight on.
        const auto setColour = [r](const Vec3f& c) { SetGouraudDefault(r, c); };
        const bool coloured = placed && (draw.colour.x != 1.0f || draw.colour.y != 1.0f || draw.colour.z != 1.0f);

        bool anyVisible = false;
        for (size_t mi = 0u; mi < readyList.size(); ++mi)
        {
            StreamedMeshEntry& sme = *readyList[mi];
            const DpcMesh& dm = sme.mesh;
            float centerDist = pivotDist;
            float nearestDepth = 0.0f;
            bool underCar = false;
            bool dark = false; // headcull: outside the headlight beam
            if (dm.hasBounds)
            {
                const float radius = (object.skinRig ? object.skinRig->boundsRadius : sme.localRadius) * matrixScale;
                if (casters && radius < view.minRadius)
                {
                    ++totalStats.culledBySize;
                    continue;
                }
                const Vec3f lc = object.skinRig ? object.skinRig->boundsCenter : sme.localCenter;
                const float* m = world.m;
                const Vec3f center = {lc.x * m[0] + lc.y * m[4] + lc.z * m[8] + m[12],
                                      lc.x * m[1] + lc.y * m[5] + lc.z * m[9] + m[13],
                                      lc.x * m[2] + lc.y * m[6] + lc.z * m[10] + m[14]};
                if (!SphereInView(view, center, radius))
                {
                    note(noted, solid_check::Fate::OutOfView);
                    ++totalStats.culledByFrustum;
                    continue;
                }
                if (boxes && !object.skinRig && !BoxInView(view, PlacedBox(dm.bboxMin, dm.bboxMax, world)))
                {
                    note(noted, solid_check::Fate::OutOfView);
                    ++totalStats.culledByFrustum;
                    continue;
                }
                if (!draw.farVisible && SphereBeyondViewDistance(reach, center, radius, object.radius * draw.matrixScale))
                {
                    ++totalStats.culledByDistance;
                    continue;
                }
                const float cdx = center.x - camPos.x, cdy = center.y - camPos.y, cdz = center.z - camPos.z;
                const float centerDistSq = cdx * cdx + cdy * cdy + cdz * cdz;
                if (!casters && view.pixelsPerUnit > 0.0f)
                {
                    const float proj = radius * view.pixelsPerUnit;
                    if (proj * proj < view.minProjectedPixels * view.minProjectedPixels * centerDistSq)
                    {
                        note(noted, solid_check::Fate::Small);
                        ++totalStats.culledBySize;
                        continue;
                    }
                }
                centerDist = sqrtf(centerDistSq);
                if (!casters && view.pixelsPerUnit <= 0.0f && SphereTooSmall(view, radius, centerDist))
                {
                    ++totalStats.culledBySize;
                    continue;
                }
                if (view.Walls() && !casters &&
                    (object.skinRig ? view.Walls()->SphereHidden(center, radius) : view.Walls()->BoxHidden(dm.bboxMin, dm.bboxMax, world)))
                {
                    note(noted, solid_check::Fate::Drawn); // it is there, behind a wall
                    ++totalStats.culledByWalls;
                    continue;
                }
                nearestDepth = NearestViewDepth(view, center, radius);
                dark = !casters && OutsideHeadlightBeam(center, radius);
                if (!casters)
                    underCar = CarOcclusionTouches({center.x - radius, center.y - radius, center.z - radius},
                                                   {center.x + radius, center.y + radius, center.z + radius});
            }
            if (!anyVisible)
            {
                anyVisible = true;
                if (!section2LightUploaded)
                {
                    UploadRetailLight(r, CurrentRetailLight());
                    section2LightUploaded = true;
                }
                if (coloured)
                    setColour(draw.colour);
                r->SetObjectMatrix(world);
                skinUploader.BeginObject(object.skinRig, &draw.clipClock, pivot,
                                         piece && (piece->flies || piece->hollow) ? 0.0f : pivotDist, worldTimeSec_, fallen_,
                                         draw.nodeLinkId, piece && piece->clip != 0u);
            }
            if (casters && sme.inCasterRuns.empty())
                ResolveCasterRuns(&sme);
            for (size_t c = 0u; casters && c < sme.casterRuns.size(); ++c)
                if (EnqueueStaticCaster(r, fallbackMat, &sme.casterRuns[c].mesh, sme.casterRuns[c].twoSided, true))
                {
                    ++totalStats.submeshesQueued;
                    totalStats.trianglesQueued += sme.casterRuns[c].mesh.primCount;
                    ++totalQueued;
                }
            const bool skipTested = casters && (static_cast<int>(gCasterSkip.get()) & 1) != 0;
            for (size_t si = 0u; !skipTested && si < sme.submeshes.size(); ++si)
            {
                const GxmDrawSubmesh& sub = sme.submeshes[si];
                if (!sub.mesh.stream0 || sub.mesh.primCount == 0u ||
                    (casters && si < sme.inCasterRuns.size() && sme.inCasterRuns[si]))
                    continue;
                if (casters && gCasterHoles.get() > 0 && !sub.usesSkinning)
                {
                    const DpcMaterial* cut = FindMaterial(sub.materialLinkId);
                    const auto map = cut ? loadedBitmaps_.find(cut->textureLinkIds[0]) : loadedBitmaps_.end();
                    if (map != loadedBitmaps_.end() && map->second.bitmap.emptyPercent >= gCasterHoles.get())
                        continue;
                }
                if (sub.usesSkinning && !skinUploader.MeshVisible(sub.meshLinkId))
                    continue;
                if (sub.usesSkinning)
                    skinUploader.Upload(r, object.skinRig ? object.skinRig->FindPalette(sub.meshLinkId, sub.groupIndex)
                                                        : nullptr);
                const EngineMaterial* mat = sub.material ? sub.material : fallbackMat;
                uint32_t matFlags = 0u;
                memcpy(&matFlags, reinterpret_cast<const uint8_t*>(mat) + bitmap::kMatOffFlags, 4u);
                const bool matTranslucent = (matFlags & 0x3020u) != 0u;
                if (matTranslucent && !casters && !(piece && piece->flies) && BlendedBeyondDistance(view, centerDist))
                    continue;
                r->SetMaterial(mat);
                cur.setKind(1u);
                cur.setVariant(RetailSceneVariant(nearestDepth));
                const bool translucent = matTranslucent || fade < 0.999f; // as in EnqueueWorldDraws
                cur.setSort(translucent ? 2u : 1u, 0u, 0u);
                cur.setDepthKey(centerDist);
                cur.setFeatureMaskOr(0u);
                cur.setFeatureMaskAnd(0xFFFFu);
                const uint16_t drawFlags = translucent ? static_cast<uint16_t>((flag::kDefault | flag::kBlend | flag::kAlphaTestOff) &
                                                                               ~static_cast<uint32_t>(flag::kDepthWrite))
                                                       : flag::kDefault;
                cur.setRenderFlags(WithMaterialCull(drawFlags, matFlags));

                // The fade scales the material opacity (slot 13 +0x4C) of this draw only.
                uint8_t* fadedMat = (fade < 0.999f) ? static_cast<uint8_t*>(r->AcquireStateBlock(13u)) : nullptr;
                float opacity = 1.0f;
                if (fadedMat)
                {
                    memcpy(&opacity, fadedMat + 0x4Cu, 4u);
                    const float fadedOpacity = opacity * fade;
                    memcpy(fadedMat + 0x4Cu, &fadedOpacity, 4u);
                }
                // Shader ids 0, 2 and 4 (opaque, as placed on the ground) have a technique with the box for every material.
                const bool boxed = underCar && !translucent && (sub.mesh.shaderId == 0u || sub.mesh.shaderId == 2u ||
                                                                sub.mesh.shaderId == 4u);
                if (boxed)
                    UseCarOcclusion(r, true);
                const HeadlightCullScope beam(dark);
                const bool queued = r->EnqueueDrawItem(&sub.mesh, 0u) >= 0;
                if (boxed)
                {
                    UseCarOcclusion(r, false);
                    skinUploader.Invalidate(); // shares registers with the light
                }
                if (fadedMat)
                {
                    fadedMat = static_cast<uint8_t*>(r->AcquireStateBlock(13u));
                    if (fadedMat)
                        memcpy(fadedMat + 0x4Cu, &opacity, 4u);
                }
                if (queued)
                {
                    ++totalStats.submeshesQueued;
                    if (sub.usesSkinning)
                        ++totalStats.skinnedSubmeshesQueued;
                    totalStats.trianglesQueued += sub.mesh.primCount;
                    ++totalQueued;
                    if (piece && piece->flies && mainView)
                        ++placedStats_.flyingDraws;
                    if (placed && mainView)
                    {
                        ++placedStats_.draws;
                        placedStats_.triangles += sub.mesh.primCount;
                        placedStats_.vertices += sub.mesh.numVertices;
                    }
                }
            }
        }
        if (coloured && anyVisible)
            setColour({1.0f, 1.0f, 1.0f});
        if (anyVisible)
        {
            note(noted, solid_check::Fate::Drawn);
            ++totalStats.visibleInstances;
            placedStats_.drawnParts += placed && mainView ? 1u : 0u;
            if (partIndex > 0)
                ++totalStats.reducedLodInstances;
        }
    }

    if (mainView)
    {
        const uint32_t cards = EnqueuePlacedCards(r, view, effMaxDist);
        totalStats.submeshesQueued += cards;
        totalStats.trianglesQueued += cards * 2u;
        totalQueued += cards;
    }

    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVariant);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setDepthKey(savedDepthKey);

    if (statsOut)
        *statsOut = totalStats;
    return totalQueued;
}

// As the RotShape_Z of a scene (EnqueueWorldDraws).
uint32_t Usa1SectorStreamer::EnqueuePlacedCards(Renderer* r, const WorldCullView& view, float maxDrawDist)
{
    placedStats_.cards = static_cast<uint32_t>(placedCards_.size());
    placedStats_.cardDraws = 0u;
    if (gPropCards.get() <= 0)
        return 0u;
    bool light = false;
    for (const PlacedCards& cards : placedCards_)
    {
        const auto known = cardSets_.find(cards.shape);
        if (known == cardSets_.end() || known->second.quads.empty())
            continue;
        const RetailRotShapeSet& set = known->second;
        const Vec3f pivot = {cards.world.m[12], cards.world.m[13], cards.world.m[14]};
        const Vec3f& local = set.localCenter;
        const float* const m = cards.world.m;
        const Vec3f centre = {local.x * m[0] + local.y * m[4] + local.z * m[8] + m[12], local.x * m[1] + local.y * m[5] + local.z * m[9] + m[13],
                              local.x * m[2] + local.y * m[6] + local.z * m[10] + m[14]};
        const float radius = set.localRadius * cards.scale, metres = Distance(centre, view.eye), at = Distance(pivot, view.eye);
        if (metres > maxDrawDist + radius || SphereBeyondViewDistance(view, centre, radius, radius) || !SphereInView(view, centre, radius) ||
            SphereTooSmall(view, radius, metres))
            continue;
        const float fade = ObjectFade(set.fadeDistance, DpcDrawRange{set.nearFade}, cards.scale * view.fadeScale, at, cards.alpha) *
                           ViewDistanceFade(view, at, radius);
        if (fade < kMinVisibleFade)
            continue;
        if (!light)
            UploadRetailLight(r, CurrentRetailLight());
        light = true;
        SetGouraudDefault(r, cards.colour);
        placedStats_.cardDraws += EnqueueRetailRotShape(r, set, cards.world, cards.scale, fade, metres,
                                                        NearestViewDepth(view, centre, radius));
    }
    if (light)
        SetGouraudDefault(r, {1.0f, 1.0f, 1.0f});
    return placedStats_.cardDraws;
}

void Usa1SectorStreamer::ReleaseAllGxmResources(Renderer* r)
{
    ReleaseParticlePack(r, &particlePack_);
    for (auto& set : cardSets_)
        DestroyRetailRotShapeSet(r, &set.second);
    cardSets_.clear();
    for (auto it = loadedMeshes_.begin(); it != loadedMeshes_.end(); ++it)
        ReleaseStreamedMeshGpu(r, &it->second);
    for (auto it = loadedBitmaps_.begin(); it != loadedBitmaps_.end(); ++it)
        ReleaseStreamedBitmapGpu(r, &it->second);
    for (size_t i = 0u; i < bitmapGpuPool_.size(); ++i)
    {
        if (bitmapGpuPool_[i])
        {
            if (r && bitmapGpuPool_[i]->occupied)
                gxm::ReleaseBitmapTexture(r, bitmapGpuPool_[i]->record);
            delete bitmapGpuPool_[i];
        }
    }
    bitmapGpuPool_.clear();

    for (auto it = materialGpuCache_.begin(); it != materialGpuCache_.end(); ++it)
        delete it->second;
    materialGpuCache_.clear();

    for (size_t i = 0u; i < loadedSubArchives_.size(); ++i)
    {
        StreamedSubArchive* sub = loadedSubArchives_[i];
        if (sub->upload != StreamedSubArchive::Upload::Waits)
        {
            ReleaseGxmWorldRenderPack(r, &sub->renderPack);
            ReleaseUploadedScene(r, &sub->gpuScene);
            sub->packWork.reset(); // it points into what was released
            sub->gpuUploaded = false;
            sub->upload = StreamedSubArchive::Upload::Waits;
        }
    }
}

#endif // __vita__

namespace
{

std::string TrimHubNameText(const std::string& raw)
{
    size_t b = 0u;
    const size_t n = raw.size();
    while (b < n && (raw[b] == ' ' || raw[b] == '\t' || raw[b] == '\r' || raw[b] == '\n' || raw[b] == '\0'))
        ++b;
    size_t e = b;
    while (e < n && raw[e] != '\r' && raw[e] != '\n' && raw[e] != ';' && raw[e] != '\0')
        ++e;
    while (e > b && (raw[e - 1u] == ' ' || raw[e - 1u] == '\t'))
        --e;
    if (e >= b + 2u && ((raw[b] == '"' && raw[e - 1u] == '"') || (raw[b] == '\'' && raw[e - 1u] == '\'')))
    {
        ++b;
        --e;
    }
    return raw.substr(b, e - b);
}

bool StrEqIgnoreCaseHub(const std::string& a, const char* b)
{
    if (!b)
        return false;
    const size_t blen = strlen(b);
    if (a.size() != blen)
        return false;
    for (size_t i = 0u; i < blen; ++i)
    {
        if (tolower(static_cast<unsigned char>(a[i])) != tolower(static_cast<unsigned char>(b[i])))
            return false;
    }
    return true;
}

Vec3f HubNodeWorldPos(const WorldNode& n)
{
    const Vec3f p = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
    if (isfinite(p.x) && isfinite(p.y) && isfinite(p.z) &&
        (fabsf(p.x) + fabsf(p.y) + fabsf(p.z) > 1e-6f || n.hasSerializedWorldMatrix || n.parentIndex >= 0))
    {
        return p;
    }
    return n.localTranslation;
}

float HubNodeHeadingYawRad(const WorldNode& n)
{
    const float fx = n.worldMatrix.m[8];
    const float fz = n.worldMatrix.m[10];
    if (isfinite(fx) && isfinite(fz) && (fx * fx + fz * fz > 1e-8f))
        return atan2f(fx, fz);

    const Vec4f& q = n.localRotation;
    const float lsq = q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w;
    if (isfinite(lsq) && lsq > 1e-12f)
    {
        const float inv = 1.0f / sqrtf(lsq);
        const float qx = q.x * inv, qy = q.y * inv, qz = q.z * inv, qw = q.w * inv;
        const float rfx = 2.0f * (qx * qz + qw * qy);
        const float rfz = 1.0f - 2.0f * (qx * qx + qy * qy);
        if (rfx * rfx + rfz * rfz > 1e-8f)
            return atan2f(rfx, rfz);
    }
    return 0.0f;
}

void CollectHubChildren(const WorldScene& ws, const WorldNode& parent, std::vector<const WorldNode*>* outKids)
{
    outKids->clear();
    if (!parent.childIndices.empty())
    {
        outKids->reserve(parent.childIndices.size());
        for (size_t i = 0u; i < parent.childIndices.size(); ++i)
        {
            const int32_t ci = parent.childIndices[i];
            if (ci >= 0 && static_cast<size_t>(ci) < ws.nodes.size())
                outKids->push_back(&ws.nodes[static_cast<size_t>(ci)]);
        }
        return;
    }
    uint32_t sonLink = parent.headSonLinkId;
    size_t guard = 0u;
    while (sonLink != 0u && guard < ws.nodes.size())
    {
        ++guard;
        const WorldNode* son = ws.FindNode(sonLink);
        if (!son)
            break;
        outKids->push_back(son);
        sonLink = son->nextLinkId;
    }
}

bool HubNodeMatchesTag(const WorldScene& ws, const WorldNode& node, uint32_t tagCrc, const char* tagName)
{
    if (node.nameCrc == tagCrc)
        return true;
    if (node.userDefineLinkId != 0u)
    {
        if (const WorldUserDefine* ud = ws.FindUserDefine(node.userDefineLinkId))
        {
            const std::string t = TrimHubNameText(ud->text);
            if (StrEqIgnoreCaseHub(t, tagName))
                return true;
        }
    }
    return false;
}

} // namespace

uint32_t ExtractUsa1HubCampSpawnsFromWorldScene(const WorldScene& ws,
                                                std::vector<Usa1HubCampSpawn>* outSpawns,
                                                const std::vector<WorldSpline>* splines)
{
    if (!outSpawns)
        return 0u;
    outSpawns->clear();

    constexpr uint32_t kCrcStart1    = ConstZounaNameId("START1");
    constexpr uint32_t kCrcEnd1      = ConstZounaNameId("END1");
    constexpr uint32_t kCrcCameraHub = ConstZounaNameId("CAMERA_HUB");
    constexpr uint32_t kCrcTargetHub = ConstZounaNameId("TARGET_HUB");

    std::unordered_map<uint32_t, size_t> crcToSpawnIdx;
    std::vector<const WorldNode*> kids;
    std::vector<const WorldNode*> camKids;

    for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
    {
        const WorldNode& rootNode = ws.nodes[ni];
        CollectHubChildren(ws, rootNode, &kids);
        if (kids.empty())
            continue;

        const WorldNode* startNode  = nullptr;
        const WorldNode* endNode    = nullptr;
        const WorldNode* camNode    = nullptr;
        const WorldNode* targetNode = nullptr;

        for (size_t ci = 0u; ci < kids.size(); ++ci)
        {
            const WorldNode* c = kids[ci];
            if (!startNode && HubNodeMatchesTag(ws, *c, kCrcStart1, "START1"))
                startNode = c;
            else if (!endNode && HubNodeMatchesTag(ws, *c, kCrcEnd1, "END1"))
                endNode = c;
            else if (!camNode && HubNodeMatchesTag(ws, *c, kCrcCameraHub, "CAMERA_HUB"))
                camNode = c;
            else if (!targetNode && HubNodeMatchesTag(ws, *c, kCrcTargetHub, "TARGET_HUB"))
                targetNode = c;
        }

        if (!startNode && !camNode)
            continue;

        if (camNode && !targetNode)
        {
            CollectHubChildren(ws, *camNode, &camKids);
            for (size_t gi = 0u; gi < camKids.size(); ++gi)
            {
                if (HubNodeMatchesTag(ws, *camKids[gi], kCrcTargetHub, "TARGET_HUB"))
                {
                    targetNode = camKids[gi];
                    break;
                }
            }
        }

        std::string hubName;
        if (rootNode.userDefineLinkId != 0u)
        {
            if (const WorldUserDefine* ud = ws.FindUserDefine(rootNode.userDefineLinkId))
                hubName = TrimHubNameText(ud->text);
        }
        if (StartsWithIgnoreCaseAscii(hubName, "MISSION_COURSE"))
            continue;

        const uint32_t hubCrc = !hubName.empty() ? DpcNameId(hubName.c_str()) : rootNode.nameCrc;
        if (hubCrc == 0u)
            continue;

        size_t spawnIdx = 0u;
        const auto eit = crcToSpawnIdx.find(hubCrc);
        if (eit != crcToSpawnIdx.end())
        {
            spawnIdx = eit->second;
        }
        else
        {
            if (!startNode && !endNode)
                continue;
            Usa1HubCampSpawn fresh;
            fresh.hubName = hubName;
            fresh.hubNameCrc = hubCrc;
            spawnIdx = outSpawns->size();
            crcToSpawnIdx[hubCrc] = spawnIdx;
            outSpawns->push_back(static_cast<Usa1HubCampSpawn&&>(fresh));
        }

        Usa1HubCampSpawn& dst = (*outSpawns)[spawnIdx];
        if (dst.hubName.empty() && !hubName.empty())
            dst.hubName = hubName;
        // The ring as 0x00577630 makes it: the eight ends of the pieces of every segment, placed by the node.
        for (const WorldNode* c : kids)
        {
            if (!splines || !dst.ring.empty() || !HubNodeMatchesTag(ws, *c, ConstZounaNameId("HUB_BOUNDARIES"), "HUB_BOUNDARIES"))
                continue;
            for (const WorldSpline& spline : *splines)
                if (spline.linkId == c->objectLinkId)
                    for (const SplineSegmentRecord& segment : spline.segments)
                        for (uint32_t k = 1u; k <= 8u; ++k)
                        {
                            const Vec3f at = segment.samples[k];
                            const float* m = c->worldMatrix.m;
                            dst.ring.push_back({at.x * m[0] + at.y * m[4] + at.z * m[8] + m[12],
                                                at.x * m[1] + at.y * m[5] + at.z * m[9] + m[13],
                                                at.x * m[2] + at.y * m[6] + at.z * m[10] + m[14]});
                        }
        }
        if (const WorldNode* sNode = startNode ? startNode : endNode)
        {
            dst.startPos = HubNodeWorldPos(*sNode);
            dst.startYawRad = HubNodeHeadingYawRad(*sNode);
            // In retail USA1.DPC, START1 (entering camp) and END1 (leaving camp) share the exact camp helipad
            // coordinates (~2 cm apart) with opposite headings; use END1's outward heading when co-located so
            // "Leave the camp" spawns facing outward across the camp vista rather than 180 deg backward.
            if (startNode && endNode)
            {
                const Vec3f ePos = HubNodeWorldPos(*endNode);
                const float dx = ePos.x - dst.startPos.x;
                const float dz = ePos.z - dst.startPos.z;
                if (dx * dx + dz * dz <= 4.0f)
                {
                    dst.startPos = ePos;
                    dst.startYawRad = HubNodeHeadingYawRad(*endNode);
                }
            }
        }
        if (camNode)
        {
            dst.cameraPos = HubNodeWorldPos(*camNode);
            if (targetNode)
            {
                dst.cameraTarget = HubNodeWorldPos(*targetNode);
            }
            else
            {
                const float yaw = HubNodeHeadingYawRad(*camNode);
                dst.cameraTarget = {
                    dst.cameraPos.x + sinf(yaw) * 25.0f,
                    dst.cameraPos.y,
                    dst.cameraPos.z + cosf(yaw) * 25.0f,
                };
            }
            dst.hasCamera = true;
        }
    }

    return static_cast<uint32_t>(outSpawns->size());
}

uint32_t ExtractUsa1HubCampSpawnsFromFile(const char* usa1DpcPath,
                                          std::vector<Usa1HubCampSpawn>* outSpawns)
{
    if (!outSpawns)
        return 0u;
    outSpawns->clear();
    if (!usa1DpcPath || usa1DpcPath[0] == '\0')
        return 0u;

    StreamArchiveFile file;
    StreamArchiveHeaderInfo hdr;
    if (!file.Open(usa1DpcPath) || !ReadStreamArchiveHeader(file, &hdr))
        return 0u;

    WorldScene ws;
    memcpy(ws.versionString, hdr.versionString, sizeof(ws.versionString));
    ws.isLegacy07 = hdr.isLegacy07;

    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> recBuf;
    std::vector<uint8_t> bodyBuf;

    auto ingestRecord = [&](uint32_t classCrc, uint32_t linkId,
                            const uint8_t* hdrPtr, uint32_t headerSize,
                            const uint8_t* rawBodyPtr, uint32_t unpackedSize, uint32_t compressedSize) {
        if (classCrc != kClassCrcNodeZ && classCrc != kClassCrcUserDefineZ && classCrc != kClassCrcLodZ)
            return;
        if (!DecodeRawOrCompressed(rawBodyPtr, compressedSize ? compressedSize : unpackedSize,
                                   unpackedSize, compressedSize, &bodyBuf))
        {
            return;
        }
        if (classCrc == kClassCrcNodeZ)
        {
            WorldNode n;
            n.linkId = linkId;
            if (headerSize >= 4u)
                ParseNameHeader(hdrPtr, headerSize, ws.isLegacy07, &n.nameCrc);
            if (ParseNodePayload(bodyBuf.data(), bodyBuf.size(), &n))
                ws.nodes.push_back(static_cast<WorldNode&&>(n));
        }
        else if (classCrc == kClassCrcUserDefineZ)
        {
            WorldUserDefine ud;
            ud.linkId = linkId;
            if (headerSize >= 4u)
                ParseNameHeader(hdrPtr, headerSize, ws.isLegacy07, &ud.nameCrc);
            if (ParseUserDefinePayload(bodyBuf.data(), bodyBuf.size(), &ud))
                ws.userDefines.push_back(static_cast<WorldUserDefine&&>(ud));
        }
        else if (classCrc == kClassCrcLodZ && !ws.isLegacy07)
        {
            DpcLod dl;
            dl.linkId = linkId;
            if (headerSize > 0u)
                ParseObjectHeaderPayload(hdrPtr, headerSize, &dl.header, nullptr, ws.isLegacy07);
            if (ParseLodPayload(bodyBuf.data(), bodyBuf.size(), &dl))
            {
                WorldLodLink wl;
                wl.linkId = linkId;
                wl.header = dl.header;
                wl.drawRange = dl.drawRange;
                wl.partLinkIds = static_cast<std::vector<uint32_t>&&>(dl.partLinkIds);
                wl.skelLinkId = dl.skelLinkId;
                wl.userDefineLinkId = dl.worldRefLinkId;
                ws.lodLinks.push_back(static_cast<WorldLodLink&&>(wl));
            }
        }
    };

    for (uint32_t bi = 0u; bi < hdr.blockCount; ++bi)
    {
        const StreamBlockHeaderInfo& blk = hdr.blocks[bi];
        if (blk.dataBytes > (2u * 1024u * 1024u) && blk.objectCount <= 128u)
        {
            uint64_t pos = blk.fileOffset;
            const uint64_t blockEnd = blk.fileOffset + blk.dataBytes;
            for (uint32_t oi = 0u; oi < blk.objectCount; ++oi)
            {
                if (pos + kRecordHeaderBytes > blockEnd)
                    return 0u;
                uint8_t rh[kRecordHeaderBytes];
                if (!file.ReadAt(pos, rh, sizeof(rh)))
                    return 0u;
                const uint32_t dsz = Rd32(rh + 0x00u);
                const uint32_t hsz = Rd32(rh + 0x04u);
                const uint32_t usz = Rd32(rh + 0x08u);
                const uint32_t csz = Rd32(rh + 0x0Cu);
                const uint32_t crc = Rd32(rh + 0x10u);
                const uint32_t lid = Rd32(rh + 0x14u);
                if (hsz > dsz || pos + kRecordHeaderBytes + dsz > blockEnd)
                    return 0u;
                if (crc == kClassCrcNodeZ || crc == kClassCrcUserDefineZ || crc == kClassCrcLodZ)
                {
                    recBuf.resize(dsz);
                    if (dsz > 0u && !file.ReadAt(pos + kRecordHeaderBytes, recBuf.data(), dsz))
                        return 0u;
                    ingestRecord(crc, lid, recBuf.data(), hsz, recBuf.data() + hsz, usz, csz);
                }
                pos += kRecordHeaderBytes + dsz;
            }
        }
        else if (blk.dataBytes > 0u)
        {
            blockBuf.resize(blk.dataBytes);
            if (!file.ReadAt(blk.fileOffset, blockBuf.data(), blk.dataBytes))
                return 0u;
            size_t pos = 0u;
            for (uint32_t oi = 0u; oi < blk.objectCount; ++oi)
            {
                if (pos + kRecordHeaderBytes > blk.dataBytes)
                    return 0u;
                const uint8_t* rec = blockBuf.data() + pos;
                const uint32_t dsz = Rd32(rec + 0x00u);
                const uint32_t hsz = Rd32(rec + 0x04u);
                const uint32_t usz = Rd32(rec + 0x08u);
                const uint32_t csz = Rd32(rec + 0x0Cu);
                const uint32_t crc = Rd32(rec + 0x10u);
                const uint32_t lid = Rd32(rec + 0x14u);
                if (hsz > dsz || pos + kRecordHeaderBytes + dsz > blk.dataBytes)
                    return 0u;
                ingestRecord(crc, lid, rec + kRecordHeaderBytes, hsz, rec + kRecordHeaderBytes + hsz, usz, csz);
                pos += kRecordHeaderBytes + dsz;
            }
        }
    }

    std::vector<uint8_t>().swap(blockBuf);
    std::vector<uint8_t>().swap(recBuf);
    std::vector<uint8_t>().swap(bodyBuf);
    file.Close();

    EvaluateWorldHierarchy(&ws);
    return ExtractUsa1HubCampSpawnsFromWorldScene(ws, outSpawns);
}

// ---------------------------------------------------------------------------------------------------------
// 6. Stage R2b IT_LIVERY 3D Field Wrecks (CarcasseLivery_DYN00..08)
// ---------------------------------------------------------------------------------------------------------

namespace
{

uint8_t PackSmokeUnitByte(float v)
{
    float s = v * 0.5f + 0.5f;
    if (s < 0.0f) s = 0.0f;
    if (s > 1.0f) s = 1.0f;
    return static_cast<uint8_t>(s * 255.0f + 0.5f);
}

void PackWreckGouraudVertex40(uint8_t* dst, const Vec3f& pos, const Vec3f& tan, const Vec3f& nrm,
                              float u, float v, uint8_t r8, uint8_t g8, uint8_t b8, uint8_t a8)
{
    memcpy(dst + 0u, &pos.x, 4u);
    memcpy(dst + 4u, &pos.y, 4u);
    memcpy(dst + 8u, &pos.z, 4u);
    dst[12] = PackSmokeUnitByte(tan.z);
    dst[13] = PackSmokeUnitByte(tan.y);
    dst[14] = PackSmokeUnitByte(tan.x);
    dst[15] = 255u;
    dst[16] = PackSmokeUnitByte(nrm.z);
    dst[17] = PackSmokeUnitByte(nrm.y);
    dst[18] = PackSmokeUnitByte(nrm.x);
    dst[19] = 255u;
    memcpy(dst + 20u, &u, 4u);
    memcpy(dst + 24u, &v, 4u);
    memcpy(dst + 28u, &u, 4u);
    memcpy(dst + 32u, &v, 4u);
    dst[36] = b8;
    dst[37] = g8;
    dst[38] = r8;
    dst[39] = a8;
}

uint32_t EstimateDpcMeshBytes(const DpcMesh& m)
{
    uint32_t total = 0u;
    for (size_t i = 0u; i < m.vbs.size(); ++i)
        total += static_cast<uint32_t>(m.vbs[i].bytes.size());
    for (size_t i = 0u; i < m.ibs.size(); ++i)
        total += static_cast<uint32_t>(m.ibs[i].indices.size() * sizeof(uint16_t));
    return total;
}

void BuildProceduralRustedChassisWreck(DpcScene* outScene, uint32_t* outMeshBytes)
{
    DpcMaterial mat;
    mat.linkId = 0x57524B4Du; // 'WRKM'
    mat.diffuse = {0.58f, 0.34f, 0.20f};
    mat.opacity = 1.0f;
    mat.emissive = {0.06f, 0.03f, 0.01f};
    mat.flags = 0u;
    outScene->materials.push_back(mat);

    DpcMesh mesh;
    mesh.linkId = kLiveryWreckMeshLinkIds[0];
    mesh.bodyLoaded = true;
    mesh.materialLinkIds.push_back(mat.linkId);

    DpcVertexStream vb;
    vb.stride = 40u;
    vb.flags = BufferPoolManaged | BufferWriteOnly;
    DpcIndexStream ib;
    ib.flags = BufferPoolManaged | BufferWriteOnly;

    auto appendBox = [&](float x0, float y0, float z0, float x1, float y1, float z1,
                         uint8_t r8, uint8_t g8, uint8_t b8) {
        struct FaceDef
        {
            Vec3f nrm;
            Vec3f tan;
            Vec3f c[4];
        };
        const FaceDef faces[6] = {
            {{0, 1, 0},  {1, 0, 0},  {{x0, y1, z1}, {x1, y1, z1}, {x1, y1, z0}, {x0, y1, z0}}}, // Top
            {{0, -1, 0}, {1, 0, 0},  {{x0, y0, z0}, {x1, y0, z0}, {x1, y0, z1}, {x0, y0, z1}}}, // Bottom
            {{0, 0, 1},  {1, 0, 0},  {{x0, y0, z1}, {x1, y0, z1}, {x1, y1, z1}, {x0, y1, z1}}}, // Front
            {{0, 0, -1}, {-1, 0, 0}, {{x1, y0, z0}, {x0, y0, z0}, {x0, y1, z0}, {x1, y1, z0}}}, // Back
            {{1, 0, 0},  {0, 0, -1}, {{x1, y0, z1}, {x1, y0, z0}, {x1, y1, z0}, {x1, y1, z1}}}, // +X
            {{-1, 0, 0}, {0, 0, 1},  {{x0, y0, z0}, {x0, y0, z1}, {x0, y1, z1}, {x0, y1, z0}}}, // -X
        };
        static constexpr float kU[4] = {0.0f, 1.0f, 1.0f, 0.0f};
        static constexpr float kV[4] = {1.0f, 1.0f, 0.0f, 0.0f};
        for (int f = 0; f < 6; ++f)
        {
            const uint16_t base = static_cast<uint16_t>(vb.vertexCount);
            const size_t oldSz = vb.bytes.size();
            vb.bytes.resize(oldSz + 4u * 40u);
            for (int k = 0; k < 4; ++k)
            {
                PackWreckGouraudVertex40(vb.bytes.data() + oldSz + static_cast<size_t>(k) * 40u,
                                         faces[f].c[k], faces[f].tan, faces[f].nrm,
                                         kU[k], kV[k], r8, g8, b8, 255u);
            }
            vb.vertexCount += 4u;
            ib.indices.push_back(base + 0u);
            ib.indices.push_back(base + 2u);
            ib.indices.push_back(base + 1u);
            ib.indices.push_back(base + 0u);
            ib.indices.push_back(base + 3u);
            ib.indices.push_back(base + 2u);
        }
    };

    // Low-poly rusted vehicle wreck chassis: lower body + cabin cage + battered hood.
    appendBox(-0.95f, 0.08f, -2.15f, +0.95f, 0.82f, +2.15f, 168u, 96u, 58u);
    appendBox(-0.82f, 0.80f, -1.05f, +0.82f, 1.48f, +0.65f, 146u, 82u, 48u);
    appendBox(-0.88f, 0.72f, +0.65f, +0.88f, 0.96f, +1.98f, 182u, 108u, 64u);
    ib.indexCount = static_cast<uint32_t>(ib.indices.size());

    DpcDrawGroup dg;
    dg.vbIndex = 0u;
    dg.ibIndex = 0u;
    dg.shaderId = 9u; // VertexGouraud_Z
    dg.primType = PrimitiveTriangleList;
    dg.numVertices = vb.vertexCount;
    dg.startIndex = 0u;
    dg.primCount = ib.indexCount / 3u;
    dg.stride = static_cast<uint16_t>(vb.stride);
    dg.materialIndex = 0;
    dg.materialLinkId = mat.linkId;

    mesh.vbs.push_back(static_cast<DpcVertexStream&&>(vb));
    mesh.ibs.push_back(static_cast<DpcIndexStream&&>(ib));
    mesh.groups.push_back(dg);
    mesh.bboxMin = {-0.95f, 0.08f, -2.15f};
    mesh.bboxMax = {+0.95f, 1.48f, +2.15f};
    mesh.hasBounds = true;

    const uint32_t bytes = EstimateDpcMeshBytes(mesh);
    outScene->meshes.push_back(static_cast<DpcMesh&&>(mesh));
    if (outMeshBytes)
        *outMeshBytes = bytes;
}

} // namespace

bool LoadLiveryWreckMeshBank(const char* usa1DpcPath, const SharedArchiveCatalog* sharedCatalog,
                             LiveryWreckMeshBank* outBank, uint32_t maxBytes)
{
    if (!outBank)
        return false;
    *outBank = LiveryWreckMeshBank();
    const uint32_t budgetBytes = (maxBytes > 0u && maxBytes <= kMaxLiveryWreckBankBytes)
                                     ? maxBytes
                                     : kMaxLiveryWreckBankBytes;

    StreamArchiveFile directFile;
    StreamIndexTable directIndex;
    bool hasDirectIndex = false;
    auto ensureDirectOpen = [&]() -> bool {
        if (hasDirectIndex)
            return true;
        if (!usa1DpcPath || usa1DpcPath[0] == '\0')
            return false;
        if (!directFile.Open(usa1DpcPath))
            return false;
        hasDirectIndex = LoadStreamIndexFromOpenFile(directFile, &directIndex);
        return hasDirectIndex;
    };

    uint32_t accumMeshBytes = 0u;
    uint32_t accumBitmapBytes = 0u;
    std::vector<uint8_t> bodyBuf;

    for (uint32_t i = 0u; i < kLiveryWreckMeshLinkIdCount; ++i)
    {
        const uint32_t linkId = kLiveryWreckMeshLinkIds[i];
        uint32_t classCrc = 0u;
        bodyBuf.clear();

        bool gotBody = false;
        if (sharedCatalog)
            gotBody = sharedCatalog->FetchStreamedObjectByLinkId(linkId, &classCrc, &bodyBuf);
        if (!gotBody && ensureDirectOpen())
            gotBody = ReadStreamedObjectBody(directFile, directIndex, linkId, &classCrc, &bodyBuf);
        if (!gotBody || classCrc != kClassCrcMeshZ || bodyBuf.empty())
            continue;

        DpcMesh mesh;
        mesh.linkId = linkId;
        if (!ParseMeshPcPayload(bodyBuf.data(), bodyBuf.size(), 0u, &mesh, false) ||
            mesh.vbs.empty() || mesh.groups.empty())
        {
            continue;
        }
        const uint32_t mBytes = EstimateDpcMeshBytes(mesh);
        if (mBytes == 0u || accumMeshBytes + mBytes > budgetBytes)
            continue;

        // Resolve referenced materials & trimmed <= 128x128 diffuse bitmaps from sharedCatalog within budget.
        if (sharedCatalog)
        {
            for (size_t mi = 0u; mi < mesh.materialLinkIds.size(); ++mi)
            {
                const uint32_t rawMatId = mesh.materialLinkIds[mi];
                if (rawMatId == 0u)
                    continue;
                const uint32_t resolvedMatId = sharedCatalog->ResolveMaterialAnimLinkId(rawMatId);
                mesh.materialLinkIds[mi] = resolvedMatId;
                if (outBank->scene.FindMaterial(resolvedMatId))
                    continue;
                DpcMaterial mat;
                if (!sharedCatalog->FindMaterialByLinkId(resolvedMatId, &mat))
                    continue;
                const uint32_t diffBmpId = mat.textureLinkIds[0];
                if (diffBmpId != 0u && !outBank->scene.FindBitmap(diffBmpId))
                {
                    DpcBitmap bm;
                    if (sharedCatalog->FetchBitmapByLinkId(diffBmpId, &bm) && bm.bodyLoaded && !bm.pixels.empty())
                    {
                        TrimStreamedBitmapToMaxDim(&bm, 128);
                        if (accumMeshBytes + accumBitmapBytes + bm.pixels.size() <= budgetBytes)
                        {
                            accumBitmapBytes += static_cast<uint32_t>(bm.pixels.size());
                            outBank->scene.bitmaps.push_back(static_cast<DpcBitmap&&>(bm));
                        }
                    }
                }
                outBank->scene.materials.push_back(mat);
            }
            for (size_t gi = 0u; gi < mesh.groups.size(); ++gi)
            {
                if (mesh.groups[gi].materialLinkId != 0u)
                    mesh.groups[gi].materialLinkId = sharedCatalog->ResolveMaterialAnimLinkId(mesh.groups[gi].materialLinkId);
                else if (mesh.groups[gi].materialIndex >= 0 &&
                         static_cast<size_t>(mesh.groups[gi].materialIndex) < mesh.materialLinkIds.size())
                    mesh.groups[gi].materialLinkId = mesh.materialLinkIds[static_cast<size_t>(mesh.groups[gi].materialIndex)];
            }
        }

        accumMeshBytes += mBytes;
        outBank->scene.meshes.push_back(static_cast<DpcMesh&&>(mesh));
    }

    directFile.Close();

    if (outBank->scene.meshes.empty())
    {
        BuildProceduralRustedChassisWreck(&outBank->scene, &accumMeshBytes);
        outBank->usedProceduralFallback = true;
    }

    outBank->meshBytes = accumMeshBytes;
    outBank->bitmapBytes = accumBitmapBytes;
    outBank->totalBytes = accumMeshBytes + accumBitmapBytes;
    outBank->loaded = !outBank->scene.meshes.empty() && outBank->totalBytes <= budgetBytes;
    outBank->lo = outBank->scene.meshes[0].bboxMin;
    outBank->hi = outBank->scene.meshes[0].bboxMax;
    for (const DpcMesh& m : outBank->scene.meshes)
    {
        outBank->lo = {std::min(outBank->lo.x, m.bboxMin.x), std::min(outBank->lo.y, m.bboxMin.y), std::min(outBank->lo.z, m.bboxMin.z)};
        outBank->hi = {std::max(outBank->hi.x, m.bboxMax.x), std::max(outBank->hi.y, m.bboxMax.y), std::max(outBank->hi.z, m.bboxMax.z)};
    }
    return outBank->loaded;
}

#ifdef __vita__

bool UploadLiveryWreckPackToGxm(Renderer* r, const LiveryWreckMeshBank& bank,
                                GxmLiveryWreckRenderPack* out, uint32_t handleBase)
{
    if (!r || !out || !bank.loaded || bank.scene.meshes.empty())
        return false;
    ReleaseGxmLiveryWreckRenderPack(r, out);

    if (!UploadSceneToGxm(r, bank.scene, &out->gpuScene, handleBase))
    {
        ReleaseGxmLiveryWreckRenderPack(r, out);
        return false;
    }
    RegisterUploadedSceneHandles(&out->gpuScene);

    out->bodyLinkId = bank.scene.meshes[0].linkId;

    // Persistent rusted-metal fallback EngineMaterial.
    memset(out->fallbackWreckMaterial, 0, sizeof(out->fallbackWreckMaterial));
    const float rustRgb[3] = {0.58f, 0.34f, 0.20f};
    const float one = 1.0f;
    const uint16_t bits1 = 1u;
    memcpy(out->fallbackWreckMaterial + 0x0Cu, rustRgb, sizeof(rustRgb));
    memcpy(out->fallbackWreckMaterial + 0x18u, &one, 4u);
    memcpy(out->fallbackWreckMaterial + 0x2Cu, &one, 4u);
    memcpy(out->fallbackWreckMaterial + 0x40u, &one, 4u);
    memcpy(out->fallbackWreckMaterial + 0x44u, &bits1, 2u);

    out->uploaded = true;
    return true;
}

uint32_t EnqueueLiveryWreckDraws(Renderer* r, GxmLiveryWreckRenderPack* pack,
                                 const LiveryWreckPoiTarget* targets, uint32_t targetCount,
                                 const Vec3f& camPos, const Vec3f& camForward,
                                 float maxDrawDist, uint32_t* outWrecksDrawn)
{
    if (outWrecksDrawn)
        *outWrecksDrawn = 0u;
    if (!r || !pack || !pack->uploaded || !targets || targetCount == 0u)
        return 0u;

    pack->lastWrecksDrawn = 0u;

    const float effMaxDist = (maxDrawDist > 1.0f) ? maxDrawDist : kLiveryWreckMaxDrawDistMeters;
    const float fwdLenSq = camForward.x * camForward.x + camForward.y * camForward.y + camForward.z * camForward.z;
    const Vec3f fwd = (fwdLenSq > 1e-6f)
                          ? Vec3f{camForward.x / sqrtf(fwdLenSq), camForward.y / sqrtf(fwdLenSq), camForward.z / sqrtf(fwdLenSq)}
                          : Vec3f{0.0f, 0.0f, 1.0f};

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind     = cur.kind();
    const uint8_t savedSortA    = cur.sortA();
    const uint8_t savedSortB    = cur.sortB();
    const uint8_t savedSortC    = cur.sortC();
    const uint8_t savedVariant  = cur.variant();
    const uint16_t savedFlags   = cur.renderFlags();
    const uint16_t savedMaskOr  = cur.featureMaskOr();
    const uint16_t savedMaskAnd = cur.featureMaskAnd();
    const float savedDepthKey   = cur.depthKey();

    const EngineMaterial* fallbackMat = reinterpret_cast<const EngineMaterial*>(pack->fallbackWreckMaterial);

    // 1. Enqueue 3D CarcasseLivery_DYN wreck meshes for nearby uncollected POIs (<= 400 m).
    uint32_t visibleCount = 0u;

    for (uint32_t i = 0u; i < targetCount && visibleCount < kMaxLiveryWrecksPerFrame; ++i)
    {
        const LiveryWreckPoiTarget& t = targets[i];
        if (t.collected || !isfinite(t.worldPos.x) || !isfinite(t.worldPos.z))
            continue;
        const float dx = t.worldPos.x - camPos.x;
        const float dy = t.worldPos.y - camPos.y;
        const float dz = t.worldPos.z - camPos.z;
        const float dist = sqrtf(dx * dx + dy * dy + dz * dz);
        if (dist > effMaxDist)
            continue;
        if (dist > 8.0f && (dx * fwd.x + dy * fwd.y + dz * fwd.z) < -12.0f)
            continue;

        float axis[3][3];
        AxesOnGround(t.up, axis);
        Mat4 wm = {};
        for (int k = 0; k < 3; ++k)
            memcpy(wm.m + 4 * k, axis[k], sizeof(axis[k]));
        wm.m[12] = t.worldPos.x;
        wm.m[13] = t.worldPos.y;
        wm.m[14] = t.worldPos.z;
        wm.m[15] = 1.0f;
        r->SetObjectMatrix(wm);

        for (const GxmDrawSubmesh& sub : pack->gpuScene.submeshes)
        {
            if (!sub.mesh.stream0 || sub.mesh.primCount == 0u ||
                (dist > kLiveryWreckPartsMeters && sub.meshLinkId != pack->bodyLinkId))
                continue;
            const EngineMaterial* mat = sub.material ? sub.material : fallbackMat;
            uint32_t matFlags = 0u;
            memcpy(&matFlags, reinterpret_cast<const uint8_t*>(mat) + bitmap::kMatOffFlags, 4u);
            r->SetMaterial(mat);
            cur.setKind(1u);
            cur.setSort(1u, 0u, 0u);
            cur.setVariant(RetailSceneVariant());
            cur.setFeatureMaskOr(1u);
            cur.setFeatureMaskAnd(1u);
            cur.setRenderFlags(
                WithMaterialCull(static_cast<uint16_t>(flag::kDefault | flag::kAlphaTestOff), matFlags));
            cur.setDepthKey(fmaxf(dist, 0.5f));
            cur.setTargetDescriptor(0u);
            r->EnqueueDrawItem(&sub.mesh, 0u);
        }

        ++visibleCount;
    }

    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVariant);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setDepthKey(savedDepthKey);

    pack->lastWrecksDrawn = visibleCount;
    if (outWrecksDrawn)
        *outWrecksDrawn = visibleCount;
    return visibleCount;
}

void ReleaseGxmLiveryWreckRenderPack(Renderer* r, GxmLiveryWreckRenderPack* pack)
{
    if (!pack)
        return;
    UnregisterUploadedSceneHandles(&pack->gpuScene);
    ReleaseUploadedScene(r, &pack->gpuScene);
    pack->lastWrecksDrawn = 0u;
    pack->uploaded = false;
}

#endif // __vita__

} // namespace fuelgx
