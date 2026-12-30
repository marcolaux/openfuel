// src/dpc_mesh.cpp
//
// Portable C++17 retail .DPC BigFile 3D geometry + material/bitmap loader and Vita GXM upload helper.
#include "fuelgx/card_priority.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/dpc_mesh.h"
#include "fuelgx/coarse_shadow.h"
#include "fuelgx/fit_to_size.h"

#include <algorithm>
#include <iterator>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __vita__
#include "bitmap_adapt.h"
#include "gxm_internal.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/upload_meter.h"
#include "fuelgx/upload_pieces.h"
#endif

namespace fuelgx
{

namespace
{

constexpr size_t kDpcHeaderBytes = 0x800u;
constexpr size_t kDpcRecordHeaderBytes = 0x18u;
constexpr size_t kMaxSanityCount = 16u * 1024u * 1024u;

struct ByteReader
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
        if (n)
            memcpy(dst, data + pos, n);
        pos += n;
        return true;
    }

    bool u8(uint8_t* out)
    {
        if (!has(1))
            return false;
        *out = data[pos++];
        return true;
    }

    bool u16(uint16_t* out)
    {
        uint8_t b[2];
        if (!bytes(b, 2))
            return false;
        *out = static_cast<uint16_t>(static_cast<uint16_t>(b[0]) | (static_cast<uint16_t>(b[1]) << 8));
        return true;
    }

    bool i16(int16_t* out)
    {
        uint16_t v = 0;
        if (!u16(&v))
            return false;
        *out = static_cast<int16_t>(v);
        return true;
    }

    bool u32(uint32_t* out)
    {
        uint8_t b[4];
        if (!bytes(b, 4))
            return false;
        *out = static_cast<uint32_t>(b[0]) |
               (static_cast<uint32_t>(b[1]) << 8) |
               (static_cast<uint32_t>(b[2]) << 16) |
               (static_cast<uint32_t>(b[3]) << 24);
        return true;
    }

    bool i32(int32_t* out)
    {
        uint32_t v = 0;
        if (!u32(&v))
            return false;
        *out = static_cast<int32_t>(v);
        return true;
    }

    bool f32(float* out)
    {
        uint32_t bits = 0;
        if (!u32(&bits))
            return false;
        memcpy(out, &bits, 4);
        return true;
    }

    bool skipCounted(size_t elemSize, uint32_t* countOut = nullptr)
    {
        uint32_t n = 0;
        if (!u32(&n))
            return false;
        if (countOut)
            *countOut = n;
        if (elemSize > 0 && static_cast<size_t>(n) > (size - pos) / elemSize)
            return false;
        pos += static_cast<size_t>(n) * elemSize;
        return true;
    }
};

uint32_t ReadLe32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

uint16_t ReadLe16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

float ReadLeF32(const uint8_t* p)
{
    const uint32_t u = ReadLe32(p);
    float f = 0.0f;
    memcpy(&f, &u, 4);
    return f;
}

bool IsFiniteFloat(float v)
{
    return isfinite(v) != 0;
}

void ExpandBounds(Vec3f* bmin, Vec3f* bmax, bool* hasBounds, const Vec3f& p)
{
    if (!IsFiniteFloat(p.x) || !IsFiniteFloat(p.y) || !IsFiniteFloat(p.z))
        return;
    if (!*hasBounds)
    {
        *bmin = p;
        *bmax = p;
        *hasBounds = true;
        return;
    }
    if (p.x < bmin->x) bmin->x = p.x;
    if (p.y < bmin->y) bmin->y = p.y;
    if (p.z < bmin->z) bmin->z = p.z;
    if (p.x > bmax->x) bmax->x = p.x;
    if (p.y > bmax->y) bmax->y = p.y;
    if (p.z > bmax->z) bmax->z = p.z;
}

void ComputeMeshBounds(DpcMesh* m)
{
    m->hasBounds = false;
    m->bboxMin = {0.0f, 0.0f, 0.0f};
    m->bboxMax = {0.0f, 0.0f, 0.0f};
    for (size_t s = 0; s < m->vbs.size(); ++s)
    {
        const DpcVertexStream& vb = m->vbs[s];
        if (vb.stride < 12u || vb.bytes.size() < static_cast<size_t>(vb.vertexCount) * vb.stride)
            continue;
        for (uint32_t i = 0; i < vb.vertexCount; ++i)
        {
            const uint8_t* vp = vb.bytes.data() + static_cast<size_t>(i) * vb.stride;
            const Vec3f p = {ReadLeF32(vp + 0), ReadLeF32(vp + 4), ReadLeF32(vp + 8)};
            ExpandBounds(&m->bboxMin, &m->bboxMax, &m->hasBounds, p);
        }
    }
    if (!m->hasBounds)
    {
        for (size_t i = 0; i < m->cpuPoints.size(); ++i)
            ExpandBounds(&m->bboxMin, &m->bboxMax, &m->hasBounds, m->cpuPoints[i]);
    }
}

bool SkipLegacyDepPrefix(ByteReader* r, uint32_t* nameCrcOut)
{
    uint32_t nameCrc = 0;
    uint32_t depCount = 0;
    if (!r->u32(&nameCrc) || !r->u32(&depCount))
        return false;
    if (static_cast<size_t>(depCount) > (r->size - r->pos) / 4u)
        return false;
    r->pos += static_cast<size_t>(depCount) * 4u;
    if (nameCrcOut)
        *nameCrcOut = nameCrc;
    return true;
}

void PackVertexND(uint8_t* dst, const Vec3f& pos, const Vec3f& nrm, float u, float v)
{
    memcpy(dst + 0, &pos.x, 4);
    memcpy(dst + 4, &pos.y, 4);
    memcpy(dst + 8, &pos.z, 4);
    // Tangent (+12) and normal (+16) in D3DCOLOR BGRA (unorm: (v * 0.5 + 0.5) * 255).
    auto packByte = [](float x) -> uint8_t {
        float c = (x * 0.5f + 0.5f) * 255.0f;
        if (c < 0.0f) c = 0.0f;
        if (c > 255.0f) c = 255.0f;
        return static_cast<uint8_t>(c + 0.5f);
    };
    dst[12] = 128; // B (tangent.z = 0)
    dst[13] = 128; // G (tangent.y = 0)
    dst[14] = 255; // R (tangent.x = +1)
    dst[15] = 255; // A
    dst[16] = packByte(nrm.z);
    dst[17] = packByte(nrm.y);
    dst[18] = packByte(nrm.x);
    dst[19] = 255;
    memcpy(dst + 20, &u, 4);
    memcpy(dst + 24, &v, 4);
    memcpy(dst + 28, &u, 4);
    memcpy(dst + 32, &v, 4);
}

void TriangulateSurfacePatches(DpcSurface* s)
{
    s->triVb = DpcVertexStream();
    s->triIb = DpcIndexStream();
    s->triGroups.clear();
    if (s->points.empty() || s->edges.empty() || s->patches.empty())
        return;

    std::vector<uint8_t> verts;
    std::vector<uint16_t> indices;
    uint32_t curMat = 0;
    uint32_t groupStartIdx = 0;
    uint32_t groupPrimCount = 0;

    auto flushGroup = [&]() {
        if (groupPrimCount == 0)
            return;
        DpcDrawGroup g;
        g.vbIndex = 0;
        g.ibIndex = 0;
        g.primType = PrimitiveTriangleList;
        g.shaderId = 0; // VertexND_Z
        g.numVertices = static_cast<uint32_t>(verts.size() / 36u);
        g.startIndex = groupStartIdx;
        g.primCount = groupPrimCount;
        g.stride = 36;
        g.materialIndex = -1;
        g.materialLinkId = curMat;
        s->triGroups.push_back(g);
        groupStartIdx = static_cast<uint32_t>(indices.size());
        groupPrimCount = 0;
    };

    for (size_t pi = 0; pi < s->patches.size(); ++pi)
    {
        const DpcSurfacePatch& pa = s->patches[pi];
        bool ok = true;
        uint16_t cornerIdx[4] = {};
        for (int k = 0; k < 4; ++k)
        {
            if (pa.edgeIndices[k] >= s->edges.size())
            {
                ok = false;
                break;
            }
            const DpcSurfaceEdge& e = s->edges[pa.edgeIndices[k]];
            const bool rev = (pa.flags >> (k + 1) & 1u) != 0; // 0x0080CE20
            cornerIdx[k] = rev ? e.p1 : e.p0;
            if (cornerIdx[k] >= s->points.size())
            {
                ok = false;
                break;
            }
        }
        if (!ok)
            continue;
        if (verts.size() / 36u + 4u > 65535u)
            break;

        if (groupPrimCount > 0 && pa.materialLinkId != curMat)
            flushGroup();
        curMat = pa.materialLinkId;

        const Vec3f p0 = s->points[cornerIdx[0]];
        const Vec3f p1 = s->points[cornerIdx[1]];
        const Vec3f p2 = s->points[cornerIdx[2]];
        const Vec3f p3 = s->points[cornerIdx[3]];
        const Vec3f e1 = {p1.x - p0.x, p1.y - p0.y, p1.z - p0.z};
        const Vec3f e2 = {p3.x - p0.x, p3.y - p0.y, p3.z - p0.z};
        Vec3f n = {
            e1.y * e2.z - e1.z * e2.y,
            e1.z * e2.x - e1.x * e2.z,
            e1.x * e2.y - e1.y * e2.x,
        };
        const float len = sqrtf(n.x * n.x + n.y * n.y + n.z * n.z);
        if (len > 1e-6f)
        {
            n.x /= len;
            n.y /= len;
            n.z /= len;
        }
        else
        {
            n = {0.0f, 1.0f, 0.0f};
        }

        const uint16_t base = static_cast<uint16_t>(verts.size() / 36u);
        verts.resize(verts.size() + 4u * 36u);
        uint8_t* vp = verts.data() + static_cast<size_t>(base) * 36u;
        PackVertexND(vp + 0 * 36u, p0, n, 0.0f, 0.0f);
        PackVertexND(vp + 1 * 36u, p1, n, 1.0f, 0.0f);
        PackVertexND(vp + 2 * 36u, p2, n, 1.0f, 1.0f);
        PackVertexND(vp + 3 * 36u, p3, n, 0.0f, 1.0f);

        indices.push_back(base + 0);
        indices.push_back(base + 1);
        indices.push_back(base + 2);
        indices.push_back(base + 0);
        indices.push_back(base + 2);
        indices.push_back(base + 3);
        groupPrimCount += 2u;
    }
    flushGroup();
    if (!verts.empty() && !indices.empty())
    {
        s->triVb.vertexCount = static_cast<uint32_t>(verts.size() / 36u);
        s->triVb.stride = 36u;
        s->triVb.flags = BufferPoolManaged | BufferWriteOnly;
        s->triVb.bytes = static_cast<std::vector<uint8_t>&&>(verts);
        s->triIb.indexCount = static_cast<uint32_t>(indices.size());
        s->triIb.flags = BufferPoolManaged | BufferWriteOnly;
        s->triIb.indices = static_cast<std::vector<uint16_t>&&>(indices);
        for (size_t i = 0; i < s->triGroups.size(); ++i)
            s->triGroups[i].numVertices = s->triVb.vertexCount;
    }
}

bool VersionHeaderIsLegacy07(const char* ver)
{
    // Scan numeric version token (e.g. "<major>.<minor>.<build>.07") without embedding any retail header text.
    const size_t n = strlen(ver);
    for (size_t i = 0; i + 3 <= n; ++i)
    {
        if (ver[i] == '.' && ver[i + 1] == '0' && ver[i + 2] == '7')
        {
            const char next = ver[i + 3];
            if (next == '\0' || next == ' ' || next == '\t' || next == '\r' || next == '\n')
                return true;
        }
    }
    return false;
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. Zouna Name_Z::GetID & UnPack_Z::DecodeRS
// ---------------------------------------------------------------------------------------------------------

uint32_t DpcNameId(const char* name, uint32_t seed)
{
    if (!name)
        return seed;
    // Build the 256-entry MSB-first 0x04C11DB7 CRC table once, then step right as Name_Z::GetID (0x00669160) does.
    static uint32_t s_tab[256];
    static bool s_init = false;
    if (!s_init)
    {
        for (uint32_t i = 0; i < 256u; ++i)
        {
            uint32_t c = i << 24;
            for (int b = 0; b < 8; ++b)
                c = (c & 0x80000000u) ? ((c << 1) ^ 0x04C11DB7u) : (c << 1);
            s_tab[i] = c;
        }
        s_init = true;
    }
    uint32_t crc = seed;
    for (size_t i = 0; name[i] != '\0'; ++i)
    {
        uint8_t ch = static_cast<uint8_t>(name[i]);
        if (ch >= 0x41u && ch <= 0x5Au)
            ch = static_cast<uint8_t>(ch + 0x20u);
        crc = (crc >> 8) ^ s_tab[(ch ^ crc) & 0xFFu];
    }
    return crc;
}

bool DpcDecodeRS(const uint8_t* src, size_t srcSize, uint8_t* dst, size_t dstSize)
{
    if (dstSize == 0)
        return true;
    if (!src || !dst || srcSize < 8u)
        return false;
    const uint32_t unpackedSize = ReadLe32(src + 0);
    const uint32_t packedSize = ReadLe32(src + 4);
    if (unpackedSize != dstSize || packedSize > srcSize)
        return false;

    size_t inPos = 8u;
    size_t outPos = 0u;
    int bitStep = 30;
    uint32_t flags = 0;
    uint32_t shift = 14;
    uint32_t mask = 0x3FFFu;

    while (outPos < dstSize)
    {
        if (bitStep >= 30)
        {
            if (inPos + 4u > srcSize)
                return false;
            flags = (static_cast<uint32_t>(src[inPos + 0]) << 24) |
                    (static_cast<uint32_t>(src[inPos + 1]) << 16) |
                    (static_cast<uint32_t>(src[inPos + 2]) << 8) |
                    static_cast<uint32_t>(src[inPos + 3]);
            inPos += 4u;
            shift = 14u - (flags & 3u);
            mask = 0x3FFFu >> (flags & 3u);
            bitStep = 0;
        }
        else
        {
            flags <<= 1;
        }
        ++bitStep;

        if ((flags & 0x80000000u) == 0)
        {
            if (inPos >= srcSize)
                return false;
            dst[outPos++] = src[inPos++];
        }
        else
        {
            if (inPos + 2u > srcSize)
                return false;
            const uint32_t temp = (static_cast<uint32_t>(src[inPos]) << 8) | static_cast<uint32_t>(src[inPos + 1]);
            inPos += 2u;
            const size_t dist = static_cast<size_t>(temp & mask) + 1u;
            const size_t len = static_cast<size_t>(temp >> shift) + 3u;
            if (dist > outPos || len > (dstSize - outPos))
                return false;
            size_t copySrc = outPos - dist;
            for (size_t k = 0; k < len; ++k)
                dst[outPos++] = dst[copySrc++];
        }
    }
    return outPos == dstSize;
}

bool IsValidMeshShaderId(uint16_t shaderId)
{
    return shaderId < 0x30u && shaderId != 0x2Eu;
}

uint32_t ExpectedStrideForShaderId(uint16_t shaderId)
{
    switch (shaderId)
    {
    case 0:  // VertexND_Z
    case 8:  // VertexND_Z morph/overlay
        return 36u;
    case 2:  // Vertex1Blend_Z
        return 48u;
    case 4:  // Vertex4Blend_Z
        return 60u;
    case 6:  // VertexGouraud_Z
        return 40u;
    default:
        return 0u;
    }
}

// ---------------------------------------------------------------------------------------------------------
// 2. DpcScene lookups
// ---------------------------------------------------------------------------------------------------------

const DpcMesh* DpcScene::FindMesh(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < meshes.size(); ++i)
        if (meshes[i].linkId == linkId) return &meshes[i];
    return nullptr;
}

const DpcSkin* DpcScene::FindSkin(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < skins.size(); ++i)
        if (skins[i].linkId == linkId) return &skins[i];
    return nullptr;
}

const DpcSkel* DpcScene::FindSkel(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < skels.size(); ++i)
        if (skels[i].linkId == linkId) return &skels[i];
    return nullptr;
}

const DpcLod* DpcScene::FindLod(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < lods.size(); ++i)
        if (lods[i].linkId == linkId) return &lods[i];
    return nullptr;
}

const DpcSurface* DpcScene::FindSurface(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < surfaces.size(); ++i)
        if (surfaces[i].linkId == linkId) return &surfaces[i];
    return nullptr;
}

const DpcBitmap* DpcScene::FindBitmap(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < bitmaps.size(); ++i)
        if (bitmaps[i].linkId == linkId) return &bitmaps[i];
    return nullptr;
}

const DpcMaterial* DpcScene::FindMaterial(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0; i < materials.size(); ++i)
        if (materials[i].linkId == linkId) return &materials[i];
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// 3. Direct raw-slice parsers
// ---------------------------------------------------------------------------------------------------------

bool ParseObjectHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcObjectHeader* out,
                              size_t* consumedOut, bool legacy07)
{
    if (!hdr || !out)
        return false;
    ByteReader r{hdr, hdrSize, 0};
    if (legacy07)
    {
        if (!SkipLegacyDepPrefix(&r, &out->nameCrc))
            return false;
    }
    else
    {
        if (!r.u32(&out->nameCrc))
            return false;
    }
    if (!r.u32(&out->datasLinkId))
        return false;
    uint8_t objBytes[0x5A];
    if (!r.bytes(objBytes, sizeof(objBytes)))
        return false;
    // Object_Z +0x0C..+0x65 (constructor 0x00672440):
    //   +0x0C (off 0x00): bounding sphere Vec3f + radius
    //   +0x1C (off 0x10): bounding box: 3 rows of unit axis + centre component, half extents, diagonal
    //   +0x64 (off 0x58): uint16_t geometryType
    //   +0x60 (off 0x54): uint32_t objectFlags
    out->bsphereCenter.x = ReadLeF32(objBytes + 0x00);
    out->bsphereCenter.y = ReadLeF32(objBytes + 0x04);
    out->bsphereCenter.z = ReadLeF32(objBytes + 0x08);
    out->bsphereRadius   = ReadLeF32(objBytes + 0x0C);
    out->geometryType    = ReadLe16(objBytes + 0x58);
    out->fadeDistance    = ReadLeF32(objBytes + 0x50);
    out->objectFlags     = ReadLe32(objBytes + 0x54);
    out->valid = true;
    if (consumedOut)
        *consumedOut = r.pos;
    return true;
}

namespace
{

// u32 count, then records {float x, y, z, radius; u32 flags; u32 nameCrc; ...}.
bool ReadNamedPoints(ByteReader* r, size_t recordBytes, std::vector<DpcNamedPoint>* out)
{
    out->clear();
    uint32_t count = 0;
    if (!r->u32(&count) || count > (r->size - r->pos) / recordBytes)
        return false;
    out->resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        DpcNamedPoint& p = (*out)[i];
        if (!r->f32(&p.pos.x) || !r->f32(&p.pos.y) || !r->f32(&p.pos.z) || !r->f32(&p.radius) ||
            !r->skip(4u) || !r->u32(&p.nameCrc) || !r->skip(recordBytes - 24u))
            return false;
    }
    return true;
}

// The boxes that a point of a loose part stays in, vehicle_loose.h
bool IsLooseLimitBox(uint32_t nameCrc)
{
    static constexpr const char* kNames[] = {
        "DYN_LIMIT1", "DYN_LIMIT2", "DYN_LIMIT3", "DYN_LIMIT4", "DYN_LIMIT5", "DYN_LIMIT6", "DYN_LIMIT7",
        "DYN_LIMITADD1", "DYN_LIMITADD2", "DYN_LIMITADD5", "DYN_LIMITADD6", "DYN_LIMITBUMPER", "DYN_LIMITSPOILER1"};
    struct Ids
    {
        uint32_t id[sizeof(kNames) / sizeof(kNames[0])];
        Ids()
        {
            for (size_t i = 0u; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
                id[i] = DpcNameId(kNames[i]);
        }
    };
    static const Ids ids;
    return std::find(std::begin(ids.id), std::end(ids.id), nameCrc) != std::end(ids.id);
}

// u32 count, then records {3 x {axis, center component}; f32[4] half sizes; u32 flags; u32 nameCrc; ...}.
// Keeps the kBox* names only: meshes carry many collision boxes nobody asks for.
bool ReadNamedBoxes(ByteReader* r, size_t recordBytes, std::vector<DpcNamedBox>* out)
{
    out->clear();
    uint32_t count = 0;
    if (!r->u32(&count) || count > (r->size - r->pos) / recordBytes)
        return false;
    for (uint32_t i = 0; i < count; ++i)
    {
        DpcNamedBox box;
        float* const center[3] = {&box.center.x, &box.center.y, &box.center.z};
        for (int row = 0; row < 3; ++row)
            for (int col = 0; col < 4; ++col)
                r->f32(col < 3 ? &box.axes[row][col] : center[row]);
        r->f32(&box.half.x);
        r->f32(&box.half.y);
        r->f32(&box.half.z);
        if (!r->skip(8u) || !r->u32(&box.nameCrc) || !r->skip(recordBytes - 0x48u))
            return false;
        if (box.nameCrc == kBoxLeftHand || box.nameCrc == kBoxRightHand || box.nameCrc == kBoxLeftFoot ||
            box.nameCrc == kBoxRightFoot || box.nameCrc == kBoxBody || box.nameCrc == kBoxCarOcclusion ||
            box.nameCrc == kBoxFire || box.nameCrc == kBoxDamage || IsLooseLimitBox(box.nameCrc) ||
            IsExhaustBox(box.nameCrc))
            out->push_back(box);
    }
    return true;
}

// Spheres (0x00809550): centre, radius, flags, name
bool ReadCollisionSpheres(ByteReader* r, std::vector<DpcCollisionSphere>* out)
{
    uint32_t count = 0;
    if (!r->u32(&count) || count > (r->size - r->pos) / 24u)
        return false;
    out->resize(count);
    for (DpcCollisionSphere& s : *out)
        if (!r->f32(&s.center.x) || !r->f32(&s.center.y) || !r->f32(&s.center.z) || !r->f32(&s.radius) ||
            !r->u32(&s.flags) || !r->skip(4u))
            return false;
    return true;
}

// Boxes (0x008095C0): 3 x 4 matrix, half sizes and their length, flags, name
bool ReadCollisionBoxes(ByteReader* r, std::vector<DpcCollisionBox>* out)
{
    uint32_t count = 0;
    if (!r->u32(&count) || count > (r->size - r->pos) / 0x48u)
        return false;
    out->resize(count);
    for (DpcCollisionBox& b : *out)
    {
        for (float(&row)[4] : b.rows)
            for (float& v : row)
                r->f32(&v);
        if (!r->f32(&b.half[0]) || !r->f32(&b.half[1]) || !r->f32(&b.half[2]) || !r->skip(4u) || !r->u32(&b.flags) ||
            !r->skip(4u))
            return false;
    }
    return true;
}

// Points of the collision faces (Mesh_Z +0xD4), in 1/1024 m (0x00817CF0)
bool ReadCollisionPoints(ByteReader* r, std::vector<Vec3f>* out)
{
    uint32_t count = 0;
    if (!r->u32(&count) || !r->has(static_cast<size_t>(count) * 6u))
        return false;
    out->resize(count);
    for (Vec3f& p : *out)
    {
        uint16_t v[3] = {};
        if (!r->u16(&v[0]) || !r->u16(&v[1]) || !r->u16(&v[2]))
            return false;
        p = {static_cast<int16_t>(v[0]) / 1024.0f, static_cast<int16_t>(v[1]) / 1024.0f,
             static_cast<int16_t>(v[2]) / 1024.0f};
    }
    return true;
}

} // namespace

bool ParseMeshHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcMesh* out, bool legacy07)
{
    if (!hdr || !out)
        return false;
    size_t consumed = 0;
    if (!ParseObjectHeaderPayload(hdr, hdrSize, &out->header, &consumed, legacy07))
        return false;
    if (legacy07)
        return true;
    ByteReader r{hdr, hdrSize, consumed};
    if (!r.skipCounted(4u))   // 0x007AB230: u32 count + count * 4
        return false;
    float range[3] = {};      // 3 floats at Mesh +0x11C..+0x124
    if (!r.f32(&range[0]) || !r.f32(&range[1]) || !r.f32(&range[2]))
        return false;
    out->drawRange.nearFade = range[0];
    out->drawRange.farCut = range[2];
    const size_t shapes = r.pos; // Named points and collision shapes are the same records, read for both uses
    if (!ReadNamedPoints(&r, 24u, &out->namedPoints) || !ReadNamedBoxes(&r, 0x48u, &out->namedBoxes))
        return false;
    r.pos = shapes;
    if (!ReadCollisionSpheres(&r, &out->collisionSpheres) || !ReadCollisionBoxes(&r, &out->collisionBoxes))
        return false;
    if (!legacy07 && r.size - r.pos == 16u)
    {
        // v1.381.65.09 (e.g. WORLD/CHALGE1.DPC, CHALGE2.DPC) keeps the 4 morph-target array counts in LoadHeader.
        uint32_t m0 = 0, m1 = 0, m2 = 0, m3 = 0;
        if (r.u32(&m0) && r.u32(&m1) && r.u32(&m2) && r.u32(&m3) &&
            m0 == 0u && m1 == 0u && m2 == 0u && m3 == 0u)
        {
            return true;
        }
        return false;
    }
    if (!legacy07 && r.pos != r.size)
        return false;
    return true;
}

bool MaterialIsSolid(const DpcMaterial& material)
{
    const uint32_t shapeFlags = ReadLe32(material.rawParams + (0x38u - 0x0Cu));
    return (shapeFlags & 2u) != 0u && (shapeFlags & 0x808u) == 0u; // 0x0071DD80
}

// Null without a solid face
static std::shared_ptr<const DpcCollisionMesh> SolidFaces(const std::vector<DpcCollisionFace>& faces, const std::vector<Vec3f>& points,
                                                          const std::vector<uint32_t>& materials,
                                                          bool (*solid)(void* user, uint32_t materialLinkId), void* user)
{
    std::vector<uint8_t> accepted(materials.size());
    for (size_t i = 0u; i < accepted.size(); ++i)
        accepted[i] = solid(user, materials[i]) ? 1u : 0u;
    std::vector<uint16_t> renumbered(points.size(), 0xFFFFu);
    auto out = std::make_shared<DpcCollisionMesh>();
    const auto grow = [](Vec3f* low, Vec3f* high, const Vec3f& p, bool first)
    {
        *low = first ? p : Vec3f{std::min(low->x, p.x), std::min(low->y, p.y), std::min(low->z, p.z)};
        *high = first ? p : Vec3f{std::max(high->x, p.x), std::max(high->y, p.y), std::max(high->z, p.z)};
    };
    for (const DpcCollisionFace& f : faces)
    {
        if (f.material >= accepted.size() || !accepted[f.material] || f.points[0] >= points.size() ||
            f.points[1] >= points.size() || f.points[2] >= points.size())
            continue;
        const size_t corner = out->indices.size() % (DpcCollisionMesh::kChunkFaces * 3u);
        if (corner == 0u)
            out->chunks.emplace_back();
        for (int k = 0; k < 3; ++k)
        {
            uint16_t& index = renumbered[f.points[k]];
            if (index == 0xFFFFu)
            {
                index = static_cast<uint16_t>(out->points.size());
                out->points.push_back(points[f.points[k]]);
                grow(&out->low, &out->high, out->points.back(), out->points.size() == 1u);
            }
            grow(&out->chunks.back().low, &out->chunks.back().high, out->points[index], corner == 0u && k == 0);
            out->indices.push_back(index);
        }
    }
    if (out->indices.empty())
        return nullptr;
    FitToSize(out->points);
    FitToSize(out->indices);
    FitToSize(out->chunks);
    return out;
}

void BuildCollisionMesh(DpcMesh* mesh, bool (*solid)(void* user, uint32_t materialLinkId), void* user)
{
    std::vector<DpcCollisionFace> faces;
    std::vector<Vec3f> points;
    faces.swap(mesh->collisionFaces);
    points.swap(mesh->collisionPoints);
    mesh->damageMorph = {};
    mesh->collision = SolidFaces(faces, points, mesh->materialLinkIds, solid, user);
}

// The control points of a patch, four rows of four (0x0080CE20)
static bool PatchControlPoints(const DpcSurface& s, const DpcSurfacePatch& patch, Vec3f (&p)[16])
{
    // Per edge: where its ends and the two points between them lie
    constexpr int kAt[4][3] = {{0, 1, 2}, {3, 7, 11}, {15, 14, 13}, {12, 8, 4}};
    for (int k = 0; k < 4; ++k)
    {
        if (patch.edgeIndices[k] >= s.edges.size())
            return false;
        const DpcSurfaceEdge& e = s.edges[patch.edgeIndices[k]];
        const bool back = (patch.flags >> (k + 1) & 1u) != 0u;
        const uint16_t from[3] = {back ? e.p1 : e.p0, back ? e.ctrl1 : e.ctrl0, back ? e.ctrl0 : e.ctrl1};
        for (int i = 0; i < 3; ++i)
        {
            if (from[i] >= s.points.size())
                return false;
            p[kAt[k][i]] = s.points[from[i]];
        }
    }
    constexpr int kInner[4][4] = {{5, 1, 4, 0}, {6, 7, 2, 3}, {10, 11, 14, 15}, {9, 13, 8, 12}};
    for (const int (&i)[4] : kInner)
        p[i[0]] = {p[i[1]].x + p[i[2]].x - p[i[3]].x, p[i[1]].y + p[i[2]].y - p[i[3]].y, p[i[1]].z + p[i[2]].z - p[i[3]].z};
    return true;
}

void BuildSurfaceCollision(DpcSurface* surface, bool (*solid)(void* user, uint32_t materialLinkId), void* user) // 0x00811BC0
{
    std::vector<DpcCollisionFace> faces;
    std::vector<Vec3f> points;
    std::vector<uint32_t> materials;
    for (const DpcSurfacePatch& patch : surface->patches)
    {
        Vec3f control[16];
        const int across = (patch.flags >> 7 & 3) + 1, along = (patch.flags >> 9 & 3) + 1;
        if (points.size() + static_cast<size_t>((across + 1) * (along + 1)) > 0xFFFFu)
            break;
        if (!solid(user, patch.materialLinkId) || !PatchControlPoints(*surface, patch, control))
            continue;
        if (materials.empty() || materials.back() != patch.materialLinkId)
            materials.push_back(patch.materialLinkId);
        const size_t first = points.size();
        for (int j = 0; j <= along; ++j) // 0x007CF0A0
            for (int i = 0; i <= across; ++i)
            {
                const float u = static_cast<float>(i) / static_cast<float>(across), v = static_cast<float>(j) / static_cast<float>(along);
                const float a = 1.0f - u, b = 1.0f - v;
                const float s[4] = {a * a * a, 3.0f * a * a * u, 3.0f * a * u * u, u * u * u};
                const float t[4] = {b * b * b, 3.0f * b * b * v, 3.0f * b * v * v, v * v * v};
                Vec3f at = {0.0f, 0.0f, 0.0f};
                for (int k = 0; k < 16; ++k)
                {
                    const float w = s[k % 4] * t[k / 4];
                    at = {at.x + control[k].x * w, at.y + control[k].y * w, at.z + control[k].z * w};
                }
                points.push_back(at);
            }
        const uint16_t material = static_cast<uint16_t>(materials.size() - 1u);
        for (int j = 0; j < along; ++j)
            for (int i = 0; i < across; ++i)
            {
                const uint16_t near = static_cast<uint16_t>(first + static_cast<size_t>(j * (across + 1) + i));
                const uint16_t far = static_cast<uint16_t>(near + across + 1);
                const uint16_t nextNear = static_cast<uint16_t>(near + 1u), nextFar = static_cast<uint16_t>(far + 1u);
                faces.push_back({{far, nextFar, near}, material});
                faces.push_back({{nextFar, nextNear, near}, material});
            }
    }
    surface->collision = SolidFaces(faces, points, materials, solid, user);
}

bool ParseMeshPcPayload(const uint8_t* data, size_t size, uint32_t objectFlags, DpcMesh* out, bool legacy07)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};

    out->cpuPoints.clear();
    out->collisionPoints.clear();
    out->materialLinkIds.clear();
    out->materialNameCrcs.clear();
    out->vbs.clear();
    out->ibs.clear();
    out->groups.clear();
    out->damageMorph = {};

    // 1. CPU points (Points_Z +0x6C: u32 count + count * 12)
    uint32_t pointCount = 0;
    if (!r.u32(&pointCount) || pointCount > kMaxSanityCount || !r.has(static_cast<size_t>(pointCount) * 12u))
        return false;
    out->cpuPoints.resize(pointCount);
    for (uint32_t i = 0; i < pointCount; ++i)
    {
        r.f32(&out->cpuPoints[i].x);
        r.f32(&out->cpuPoints[i].y);
        r.f32(&out->cpuPoints[i].z);
    }

    // 2. Rotations / quats (+0x74: u32 count + count * 16)
    if (!r.skipCounted(16u))
        return false;

    if (legacy07)
    {
        // Legacy .07 Mesh_Z body layout (e.g. P_MOTO.DPC):
        //   u32 matNameCrcCount + u32[matNameCrcCount]
        //   u32 uvCount + uvCount * 8, u32 normCount + normCount * 12, strips, group9C,
        //   u32 matCount + u32[matCount], bvh1, bvh2, col, VBs, IBs, u32 ndg + ndg * 96B.
        uint32_t crcCount = 0;
        if (!r.u32(&crcCount) || crcCount > 4096u || !r.has(static_cast<size_t>(crcCount) * 4u))
            return false;
        out->materialNameCrcs.resize(crcCount);
        for (uint32_t i = 0; i < crcCount; ++i)
            r.u32(&out->materialNameCrcs[i]);
    }

    // 3. UVs (+0x8C: u32 count + count * 8) and normals (+0x84: u32 count + count * 12)
    if (!r.skipCounted(8u) || !r.skipCounted(12u))
        return false;

    // 4. Strips (+0x94)
    uint32_t stripCount = 0;
    if (!r.u32(&stripCount) || stripCount > kMaxSanityCount)
        return false;
    for (uint32_t s = 0; s < stripCount; ++s)
    {
        if (!r.skipCounted(2u) || !r.skip(8u))
            return false;
    }
    if (!legacy07 && (objectFlags & 2u) != 0)
    {
        if (!r.skip(static_cast<size_t>(stripCount) * 4u))
            return false;
    }

    // 5. Group +0x9C
    uint32_t g9Count = 0;
    if (!r.u32(&g9Count) || g9Count > kMaxSanityCount)
        return false;
    for (uint32_t g = 0; g < g9Count; ++g)
    {
        if (!r.skipCounted(8u))
            return false;
    }

    // 6. Material link IDs (+0xA4/+0xA8)
    uint32_t matCount = 0;
    if (!r.u32(&matCount) || matCount > 65536u || !r.has(static_cast<size_t>(matCount) * 4u))
        return false;
    out->materialLinkIds.resize(matCount);
    for (uint32_t i = 0; i < matCount; ++i)
        r.u32(&out->materialLinkIds[i]);

    // 7. Collision faces (+0xC4) and the box trees around them (+0xBC, +0xCC)
    uint32_t faceCount = 0;
    if (!r.skipCounted(32u) || !r.u32(&faceCount) || !r.has(static_cast<size_t>(faceCount) * 8u))
        return false;
    out->collisionFaces.resize(faceCount);
    for (DpcCollisionFace& f : out->collisionFaces)
        if (!r.u16(&f.points[0]) || !r.u16(&f.points[1]) || !r.u16(&f.points[2]) || !r.u16(&f.material))
            return false;
    if (!r.skipCounted(32u))
        return false;

    // 8. PC hardware Vertex Buffers (0x007CC3A0)
    uint32_t vbCount = 0;
    if (!r.u32(&vbCount) || vbCount > 1024u)
        return false;
    out->vbs.resize(vbCount);
    for (uint32_t v = 0; v < vbCount; ++v)
    {
        DpcVertexStream& vb = out->vbs[v];
        if (!r.u32(&vb.vertexCount) || !r.u32(&vb.stride) || !r.u32(&vb.flags))
            return false;
        if (vb.stride > 4096u || static_cast<size_t>(vb.vertexCount) > (r.size - r.pos) / (vb.stride ? vb.stride : 1u))
            return false;
        const size_t byteLen = static_cast<size_t>(vb.vertexCount) * static_cast<size_t>(vb.stride);
        vb.bytes.resize(byteLen);
        if (!r.bytes(vb.bytes.data(), byteLen))
            return false;
    }

    // 9. PC hardware Index Buffers (0x007CC480)
    uint32_t ibCount = 0;
    if (!r.u32(&ibCount) || ibCount > 1024u)
        return false;
    out->ibs.resize(ibCount);
    for (uint32_t i = 0; i < ibCount; ++i)
    {
        DpcIndexStream& ib = out->ibs[i];
        if (!r.u32(&ib.indexCount) || !r.u32(&ib.flags))
            return false;
        if (static_cast<size_t>(ib.indexCount) > (r.size - r.pos) / 2u)
            return false;
        ib.indices.resize(ib.indexCount);
        for (uint32_t k = 0; k < ib.indexCount; ++k)
            r.u16(&ib.indices[k]);
    }

    // 10. Extra stream descriptors + EngineMesh draw groups (0x007CC160)
    if (legacy07)
    {
        uint32_t dgCount = 0;
        if (!r.u32(&dgCount) || dgCount > 4096u)
            return false;
        out->groups.resize(dgCount);
        for (uint32_t d = 0; d < dgCount; ++d)
        {
            // Legacy .07 draw group: 0x2C-byte stream descriptor prefix + 0x30-byte EngineMesh + sub-partitions.
            if (!r.skip(0x2Cu))
                return false;
            uint8_t em[0x30];
            if (!r.bytes(em, sizeof(em)))
                return false;
            if (!r.skipCounted(28u))
                return false;
            DpcDrawGroup& g = out->groups[d];
            g.vbIndex = 0;
            g.ibIndex = 0;
            g.extraStreams = 0;
            g.extraIndex = 0;
            g.primType = ReadLe16(em + 0x10);
            g.shaderId = ReadLe16(em + 0x12);
            g.minVertexIndex = ReadLe16(em + 0x14);
            g.numVertices = ReadLe32(em + 0x18);
            g.startIndex = ReadLe32(em + 0x1C);
            g.primCount = ReadLe32(em + 0x20);
            g.baseVertexIndex = static_cast<int32_t>(ReadLe32(em + 0x24));
            g.startVertex = ReadLe32(em + 0x28);
            g.stride = ReadLe16(em + 0x2C);
            g.materialIndex = static_cast<int16_t>(ReadLe16(em + 0x2E));
            if (g.materialIndex >= 0 && static_cast<size_t>(g.materialIndex) < out->materialLinkIds.size())
                g.materialLinkId = out->materialLinkIds[static_cast<size_t>(g.materialIndex)];
            else if (d < out->materialLinkIds.size())
                g.materialLinkId = out->materialLinkIds[d];
        }
        if (r.pos != r.size)
            return false;
    }
    else
    {
        if (!r.skipCounted(60u))
            return false;
        uint32_t dgCount = 0;
        if (!r.u32(&dgCount) || dgCount > 65536u)
            return false;
        out->groups.resize(dgCount);
        for (uint32_t d = 0; d < dgCount; ++d)
        {
            uint8_t em[0x30];
            if (!r.bytes(em, sizeof(em)))
                return false;
            if (!r.skipCounted(28u)) // Sub-partition list per draw group
                return false;
            DpcDrawGroup& g = out->groups[d];
            g.vbIndex = ReadLe32(em + 0x00);
            g.ibIndex = ReadLe32(em + 0x04);
            g.extraStreams = ReadLe32(em + 0x08);
            g.extraIndex = ReadLe32(em + 0x0C);
            g.primType = ReadLe16(em + 0x10);
            g.shaderId = ReadLe16(em + 0x12);
            g.minVertexIndex = ReadLe16(em + 0x14);
            g.numVertices = ReadLe32(em + 0x18);
            g.startIndex = ReadLe32(em + 0x1C);
            g.primCount = ReadLe32(em + 0x20);
            g.baseVertexIndex = static_cast<int32_t>(ReadLe32(em + 0x24));
            g.startVertex = ReadLe32(em + 0x28);
            g.stride = ReadLe16(em + 0x2C);
            g.materialIndex = static_cast<int16_t>(ReadLe16(em + 0x2E));
            if (g.materialIndex >= 0 && static_cast<size_t>(g.materialIndex) < out->materialLinkIds.size())
                g.materialLinkId = out->materialLinkIds[static_cast<size_t>(g.materialIndex)];
        }

        // 11. Morph targets (0x007CB4E0) + tail (+0xD4)
        // Note: v1.381.65.09 (CHALGE1.DPC, CHALGE2.DPC) serialized the 4 morph counts in LoadHeader and ends Load
        // directly with the +0xD4 collision points.
        const size_t preMorphPos = r.pos;
        bool tailOk = false;
        const auto list = [&r](size_t each, std::vector<uint16_t>* to) {
            uint32_t count = 0;
            if (!r.u32(&count) || static_cast<size_t>(count) > (r.size - r.pos) / each)
                return false;
            to->resize(count * (each / 2u));
            for (uint16_t& v : *to)
                r.u16(&v);
            return true;
        };
        DpcDamageMorph morph;
        std::vector<uint16_t> offsets;
        if (r.skipCounted(32u) && list(4u, &morph.points) && list(2u, &morph.links))
        {
            uint32_t morphCount = 0;
            if (r.u32(&morphCount) && morphCount <= 4096u)
            {
                bool morphsOk = true;
                for (uint32_t m = 0; m < morphCount; ++m)
                {
                    uint32_t vertices = 0;
                    if (!r.skipCounted(1u) || !r.skip(6u) || !r.u32(&vertices) || !r.skip(static_cast<size_t>(vertices) * 2u) ||
                        !list(8u, &offsets))
                    {
                        morphsOk = false;
                        break;
                    }
                    if (m == 0u)
                    {
                        morph.vertexCount = vertices;
                        morph.offsets.assign(offsets.begin(), offsets.end());
                    }
                }
                if (morphsOk && ReadCollisionPoints(&r, &out->collisionPoints) && r.pos == r.size)
                    tailOk = true;
                if (tailOk && morphCount == 1u)
                {
                    morph.at.resize(morph.points.size() / 2u);
                    for (size_t i = 0u; i < morph.at.size(); ++i)
                        if (morph.points[i * 2u] < out->collisionPoints.size())
                            morph.at[i] = out->collisionPoints[morph.points[i * 2u]];
                    out->damageMorph = static_cast<DpcDamageMorph&&>(morph);
                }
            }
        }
        if (!tailOk)
        {
            r.pos = preMorphPos;
            if (!ReadCollisionPoints(&r, &out->collisionPoints) || r.pos != r.size)
                return false;
        }
    }

    ComputeMeshBounds(out);
    out->bodyLoaded = true;
    return true;
}

bool ParseSkinPcPayload(const uint8_t* data, size_t size, DpcSkin* out, bool legacy07)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};
    out->meshLinkIds.clear();
    out->bindings.clear();

    uint32_t meshCount = 0;
    if (!r.u32(&meshCount) || meshCount > 4096u || !r.has(static_cast<size_t>(meshCount) * 4u))
        return false;
    out->meshLinkIds.resize(meshCount);
    for (uint32_t i = 0; i < meshCount; ++i)
        r.u32(&out->meshLinkIds[i]);

    if (legacy07)
    {
        out->bodyLoaded = true;
        return true;
    }

    if (!r.skipCounted(8u))
        return false;
    uint32_t boneEntries = 0;
    if (!r.u32(&boneEntries) || boneEntries > 16384u)
        return false;
    for (uint32_t b = 0; b < boneEntries; ++b)
    {
        uint32_t boneCrc = 0, subCount = 0;
        if (!r.u32(&boneCrc) || !r.u32(&subCount) || subCount > 16384u)
            return false;
        for (uint32_t s = 0; s < subCount; ++s)
        {
            if (!r.skip(2u) || !r.skipCounted(8u) || !r.skipCounted(8u))
                return false;
        }
    }

    uint32_t hasMap1 = 0;
    if (!r.u32(&hasMap1))
        return false;
    if (hasMap1 && !r.skipCounted(8u))
        return false;
    uint32_t hasMap2 = 0;
    if (!r.u32(&hasMap2))
        return false;
    if (hasMap2 && !r.skipCounted(8u))
        return false;

    if (!r.skip(8u)) // float +0x84 + 4-byte PC word
        return false;

    uint32_t listCount = 0;
    if (!r.u32(&listCount) || listCount > 4096u)
        return false;
    out->bindings.resize(listCount);
    for (uint32_t m = 0; m < listCount; ++m)
    {
        DpcSkinMeshBinding& bind = out->bindings[m];
        bind.meshLinkId = (m < out->meshLinkIds.size()) ? out->meshLinkIds[m] : 0u;
        uint32_t secCount = 0;
        if (!r.u32(&secCount) || secCount > 4096u)
            return false;
        bind.sections.resize(secCount);
        for (uint32_t s = 0; s < secCount; ++s)
        {
            uint8_t secHdr[0x60];
            if (!r.bytes(secHdr, sizeof(secHdr)))
                return false;
            DpcSkinSection& sec = bind.sections[s];
            sec.skelMaterialIndex = ReadLe32(secHdr + 0x00);
            for (int k = 0; k < 21; ++k)
                sec.bonePalette[k] = static_cast<int32_t>(ReadLe32(secHdr + 0x04 + k * 4));
            sec.morphCount = ReadLe32(secHdr + 0x58);

            uint32_t palNames = 0;
            if (!r.u32(&palNames) || palNames > 4096u)
                return false;
            for (uint32_t p = 0; p < palNames; ++p)
            {
                if (!r.skip(4u) || !r.skipCounted(1u))
                    return false;
            }
        }
    }
    if (r.pos != r.size)
        return false;
    out->bodyLoaded = true;
    return true;
}

// Boxes with the name of the bone they hang on (0x007B27F0)
static bool ReadBoneBoxes(ByteReader* r, DpcSkel* skel)
{
    uint32_t count = 0;
    if (!r->u32(&count) || count > (r->size - r->pos) / 0x4Cu)
        return false;
    skel->restBoxes.clear();
    skel->restBoxBones.clear();
    for (uint32_t i = 0; i < count; ++i)
    {
        float m[3][4], half[4];
        DpcCollisionBox box;
        uint32_t bone = 0;
        for (float(&row)[4] : m)
            for (float& v : row)
                r->f32(&v);
        for (float& v : half)
            r->f32(&v);
        if (!r->u32(&box.flags) || !r->skip(4u) || !r->u32(&bone))
            return false;
        for (const DpcSkelBone& b : skel->bones)
        {
            if (b.boneNameCrc != bone)
                continue;
            const float* rest = b.inverseBindMatrix; // holds the rest pose in object space
            for (int k = 0; k < 3; ++k)
            {
                for (int axis = 0; axis < 3; ++axis)
                    box.rows[axis][k] = m[axis][0] * rest[k] + m[axis][1] * rest[4 + k] + m[axis][2] * rest[8 + k];
                box.rows[k][3] = m[0][3] * rest[k] + m[1][3] * rest[4 + k] + m[2][3] * rest[8 + k] + rest[12 + k];
                box.half[k] = half[k];
            }
            box.ofBone = true;
            skel->restBoxes.push_back(box);
            skel->restBoxBones.push_back(static_cast<uint8_t>(&b - skel->bones.data()));
            break;
        }
    }
    return true;
}

void AddSkeletonBoxes(const DpcSkel& skel, DpcLod* lod)
{
    const size_t own = lod->collisionBoxes.size();
    for (const DpcCollisionBox& box : skel.restBoxes)
    {
        bool known = false;
        for (size_t i = 0; i < own && !known; ++i)
        {
            const DpcCollisionBox& o = lod->collisionBoxes[i];
            known = o.flags == box.flags;
            for (int k = 0; k < 3; ++k)
            {
                known = known && std::fabs(o.half[k] - box.half[k]) < 0.01f;
                for (int c = 0; c < 4; ++c)
                    known = known && std::fabs(o.rows[k][c] - box.rows[k][c]) < 0.01f;
            }
        }
        if (!known)
            lod->collisionBoxes.push_back(box);
    }
}

bool ParseSkelPayload(const uint8_t* data, size_t size, DpcSkel* out)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};
    out->bones.clear();
    out->materialLinkIds.clear();

    if (!r.skip(20u)) // u32 flags + 16-byte root quat/bounds
        return false;

    uint32_t boneCount = 0;
    if (!r.u32(&boneCount) || boneCount > 4096u)
        return false;
    out->bones.resize(boneCount);
    for (uint32_t b = 0; b < boneCount; ++b)
    {
        DpcSkelBone& bone = out->bones[b];
        if (!r.u32(&bone.nameCrc))
            return false;
        uint8_t nodeData[0xA0];
        uint8_t bindData[0x40];
        if (!r.bytes(nodeData, sizeof(nodeData)) || !r.bytes(bindData, sizeof(bindData)))
            return false;
        memcpy(bone.localMatrix, nodeData + 0x4C, 64);
        memcpy(bone.inverseBindMatrix, bindData, 64);
        int32_t parentIdx = -1;
        if (!r.i32(&parentIdx) || !r.i32(&bone.treeParent) || !r.skip(8u) || !r.u32(&bone.boneNameCrc))
            return false;
        bone.parentIndex = parentIdx;
    }

    uint32_t matCount = 0;
    if (!r.u32(&matCount) || matCount > 65536u || !r.has(static_cast<size_t>(matCount) * 4u))
        return false;
    out->materialLinkIds.resize(matCount);
    for (uint32_t i = 0; i < matCount; ++i)
        r.u32(&out->materialLinkIds[i]);

    if (!r.skipCounted(4u))
        return false;
    uint32_t groupCount = 0;
    if (!r.u32(&groupCount) || groupCount > 16384u)
        return false;
    for (uint32_t g = 0; g < groupCount; ++g)
    {
        if (!r.skipCounted(4u))
            return false;
    }
    if (!r.skipCounted(4u) || !r.skipCounted(28u) || !ReadNamedPoints(&r, 28u, &out->namedPoints))
        return false;
    const size_t boxes = r.pos; // The same records, read for both uses
    if (!ReadNamedBoxes(&r, 0x4Cu, &out->namedBoxes))
        return false;
    r.pos = boxes;
    if (!ReadBoneBoxes(&r, out))
        return false;
    if (r.pos != r.size)
        return false;
    out->bodyLoaded = true;
    return true;
}

bool ParseLodPayload(const uint8_t* data, size_t size, DpcLod* out)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};
    out->partLinkIds.clear();
    out->clipLinkIds.clear();
    out->clipKeys.clear();

    if (!ReadCollisionSpheres(&r, &out->collisionSpheres))
        return false;
    const size_t boxes = r.pos; // The same records, read for both uses
    if (!ReadNamedBoxes(&r, 0x48u, &out->namedBoxes))
        return false;
    r.pos = boxes;
    if (!ReadCollisionBoxes(&r, &out->collisionBoxes) || !r.f32(&out->drawRange.nearFade) ||
        !r.f32(&out->drawRange.farCut) || !r.f32(&out->drawRange.lodDistance))
        return false;
    uint32_t partCount = 0;
    if (!r.u32(&partCount) || partCount > 4096u || !r.has(static_cast<size_t>(partCount) * 4u))
        return false;
    out->partLinkIds.resize(partCount);
    for (uint32_t i = 0; i < partCount; ++i)
        r.u32(&out->partLinkIds[i]);
    if (!r.u32(&out->skelLinkId))
        return false;
    uint32_t hasMap1 = 0;
    if (!r.u32(&hasMap1))
        return false;
    if (hasMap1)
    {
        uint32_t clipCount = 0;
        if (!r.u32(&clipCount) || !r.has(static_cast<size_t>(clipCount) * 8u))
            return false;
        for (uint32_t i = 0; i < clipCount; ++i)
        {
            uint32_t index = 0, link = 0;
            r.u32(&index);
            r.u32(&link);
            out->clipLinkIds.push_back(link);
            out->clipKeys.push_back(index);
        }
    }
    uint32_t hasMap2 = 0;
    if (!r.u32(&hasMap2))
        return false;
    out->soundLinkId = 0u;
    out->hitSoundLinkIds[0] = out->hitSoundLinkIds[1] = 0u;
    if (hasMap2) // key, Sound_Z
    {
        uint32_t soundCount = 0;
        if (!r.u32(&soundCount) || soundCount > 4096u || !r.has(static_cast<size_t>(soundCount) * 8u))
            return false;
        for (uint32_t i = 0; i < soundCount; ++i)
        {
            uint32_t key = 0, link = 0;
            r.u32(&key);
            r.u32(&link);
            if (out->soundLinkId == 0u)
                out->soundLinkId = link;
            if (key == 132u || key == 131u)
                out->hitSoundLinkIds[key == 131u] = link;
        }
    }
    if (!r.u32(&out->worldRefLinkId))
        return false;
    if (r.pos != r.size)
        return false;
    out->bodyLoaded = true;
    return true;
}

bool ParseSurfacePcPayload(const uint8_t* data, size_t size, DpcSurface* out)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};
    out->points.clear();
    out->edges.clear();
    out->patches.clear();
    out->hasBounds = false;
    out->bboxMin = {0.0f, 0.0f, 0.0f};
    out->bboxMax = {0.0f, 0.0f, 0.0f};

    uint32_t ptCount = 0;
    if (!r.u32(&ptCount) || ptCount > kMaxSanityCount || !r.has(static_cast<size_t>(ptCount) * 12u))
        return false;
    out->points.resize(ptCount);
    for (uint32_t i = 0; i < ptCount; ++i)
    {
        r.f32(&out->points[i].x);
        r.f32(&out->points[i].y);
        r.f32(&out->points[i].z);
        ExpandBounds(&out->bboxMin, &out->bboxMax, &out->hasBounds, out->points[i]);
    }

    if (!r.skipCounted(16u) || !r.skipCounted(32u) || !r.skipCounted(32u))
        return false;

    uint32_t patchCount = 0;
    if (!r.u32(&patchCount) || patchCount > kMaxSanityCount || !r.has(static_cast<size_t>(patchCount) * 0xB0u))
        return false;
    out->patches.resize(patchCount);
    for (uint32_t p = 0; p < patchCount; ++p)
    {
        uint8_t pb[0xB0] = {};
        if (!r.bytes(pb, sizeof(pb)))
            return false;
        DpcSurfacePatch& sp = out->patches[p];
        sp.flags = ReadLe16(pb + 0x00);
        sp.edgeIndices[0] = ReadLe16(pb + 0x04);
        sp.edgeIndices[1] = ReadLe16(pb + 0x06);
        sp.edgeIndices[2] = ReadLe16(pb + 0x08);
        sp.edgeIndices[3] = ReadLe16(pb + 0x0A);
        sp.materialLinkId = ReadLe32(pb + 0xAC);
    }

    uint32_t edgeCount = 0;
    if (!r.u32(&edgeCount) || edgeCount > kMaxSanityCount || !r.has(static_cast<size_t>(edgeCount) * 8u))
        return false;
    out->edges.resize(edgeCount);
    for (uint32_t e = 0; e < edgeCount; ++e)
    {
        r.u16(&out->edges[e].p0);
        r.u16(&out->edges[e].p1);
        r.u16(&out->edges[e].ctrl0);
        r.u16(&out->edges[e].ctrl1);
    }

    if (!r.skipCounted(12u) || !r.skipCounted(12u) || !r.skipCounted(8u) ||
        !r.skipCounted(2u) || !r.skipCounted(32u))
        return false;

    uint8_t hasSead = 0;
    if (!r.u8(&hasSead))
        return false;
    if (hasSead)
    {
        if (!r.skipCounted(4u) || !r.skipCounted(2u) || !r.skip(0xD0u) || !r.skip(4u))
            return false;
    }
    if (r.pos != r.size)
        return false;

    TriangulateSurfacePatches(out);
    out->bodyLoaded = true;
    return true;
}

bool ParseBitmapHeaderPayload(const uint8_t* hdr, size_t hdrSize, DpcBitmap* out, bool legacy07)
{
    if (!hdr || !out)
        return false;
    ByteReader r{hdr, hdrSize, 0};
    if (legacy07)
    {
        if (!SkipLegacyDepPrefix(&r, &out->nameCrc))
            return false;
        uint8_t tail[5];
        if (!r.bytes(tail, sizeof(tail)) || r.pos != r.size)
            return false;
        memset(out->rawHeader28, 0, sizeof(out->rawHeader28));
        out->formatCode = tail[1];
        out->rawHeader28[0x2C - 0x12] = out->formatCode;
        out->headerLoaded = true;
        return true;
    }

    if (!r.u32(&out->nameCrc))
        return false;
    if (!r.bytes(out->rawHeader28, sizeof(out->rawHeader28)))
        return false;
    // EngineBitmap +0x12..+0x2D:
    //   +0x12 (0x00): u16 kind
    //   +0x14 (0x02): i32 width
    //   +0x18 (0x06): i32 height
    //   +0x1C (0x0A): i32 dataSize
    //   +0x20 (0x0E): u8 filterFlags
    //   +0x24 (0x12): f32 lodBias
    //   +0x29 (0x17): u8 mipsMinusOne
    //   +0x2C (0x1A): u8 formatCode
    out->kind             = ReadLe16(out->rawHeader28 + 0x00);
    out->width            = static_cast<int32_t>(ReadLe32(out->rawHeader28 + 0x02));
    out->height           = static_cast<int32_t>(ReadLe32(out->rawHeader28 + 0x06));
    out->declaredDataSize = static_cast<int32_t>(ReadLe32(out->rawHeader28 + 0x0A));
    out->filterFlags      = out->rawHeader28[0x0E];
    out->lodBias          = ReadLeF32(out->rawHeader28 + 0x12);
    out->mipsMinusOne     = out->rawHeader28[0x17];
    out->formatCode       = out->rawHeader28[0x1A];

    const size_t palBytes = (out->formatCode == 1u) ? 64u : ((out->formatCode == 2u) ? 1024u : 0u);
    if (!r.skip(palBytes) || r.pos != r.size)
        return false;
    out->headerLoaded = true;
    return true;
}

bool ParseBitmapPayload(const uint8_t* data, size_t size, DpcBitmap* out, bool legacy07)
{
    if (!data || !out)
        return false;
    if (legacy07)
    {
        if (size < 19u)
            return false;
        out->kind             = 0;
        out->width            = static_cast<int32_t>(ReadLe32(data + 0));
        out->height           = static_cast<int32_t>(ReadLe32(data + 4));
        out->declaredDataSize = static_cast<int32_t>(ReadLe32(data + 8));
        out->filterFlags      = data[12];
        out->lodBias          = 0.0f;
        out->formatCode       = data[16];
        out->mipsMinusOne     = data[17];

        memset(out->rawHeader28, 0, sizeof(out->rawHeader28));
        memcpy(out->rawHeader28 + 0x00, &out->kind, 2);
        memcpy(out->rawHeader28 + 0x02, data + 0, 12);
        out->rawHeader28[0x0E] = out->filterFlags;
        out->rawHeader28[0x17] = out->mipsMinusOne;
        out->rawHeader28[0x1A] = out->formatCode;

        const size_t pixBytes = size - 19u;
        out->pixels.assign(data + 19u, data + 19u + pixBytes);
        out->bodyLoaded = true;
        return true;
    }

    out->pixels.assign(data, data + size);
    out->bodyLoaded = true;
    return true;
}

bool ParseMaterialPayload(const uint8_t* data, size_t size, DpcMaterial* out, bool legacy07)
{
    if (!data || !out)
        return false;
    if (legacy07)
    {
        if (size != 177u)
            return false;
        memcpy(out->rawParams, data, 0x88u);
        for (int i = 0; i < 8; ++i)
            out->textureLinkIds[i] = ReadLe32(data + 145u + static_cast<size_t>(i) * 4u);
        out->textureLinkIds[8] = 0u;
    }
    else
    {
        if (size != 0x88u + 9u * 4u)
            return false;
        memcpy(out->rawParams, data, 0x88u);
        for (int i = 0; i < 9; ++i)
            out->textureLinkIds[i] = ReadLe32(data + 0x88u + static_cast<size_t>(i) * 4u);
    }
    // EngineMaterial +0x0C..+0x93 -> rawParams[0..0x87]
    out->diffuse.x = ReadLeF32(out->rawParams + (0x0Cu - 0x0Cu));
    out->diffuse.y = ReadLeF32(out->rawParams + (0x10u - 0x0Cu));
    out->diffuse.z = ReadLeF32(out->rawParams + (0x14u - 0x0Cu));
    out->opacity   = ReadLeF32(out->rawParams + (0x18u - 0x0Cu));
    out->emissive.x = ReadLeF32(out->rawParams + (0x1Cu - 0x0Cu));
    out->emissive.y = ReadLeF32(out->rawParams + (0x20u - 0x0Cu));
    out->emissive.z = ReadLeF32(out->rawParams + (0x24u - 0x0Cu));
    out->flags     = ReadLe32(out->rawParams + (0x48u - 0x0Cu));
    out->bodyLoaded = true;
    return true;
}

bool ParseMaterialObjPayload(const uint8_t* data, size_t size, DpcMaterialObj* out)
{
    if (!data || !out)
        return false;
    ByteReader r{data, size, 0};
    out->entries.clear();
    uint32_t count = 0;
    if (!r.u32(&count) || count > 65536u)
        return false;
    out->entries.resize(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        uint32_t subCount = 0;
        if (!r.u32(&out->entries[i].keyCrc) || !r.u32(&subCount))
            return false;
        if (static_cast<size_t>(subCount) > (r.size - r.pos) / 4u)
            return false;
        out->entries[i].linkIds.resize(subCount);
        for (uint32_t k = 0; k < subCount; ++k)
            r.u32(&out->entries[i].linkIds[k]);
    }
    if (r.pos != r.size)
        return false;
    out->bodyLoaded = true;
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// 4. Full .DPC BigFile + streamed resource bank loader
// ---------------------------------------------------------------------------------------------------------

namespace
{

template <typename T>
T* FindOrInsertByLinkId(std::vector<T>* vec, uint32_t linkId)
{
    for (size_t i = 0; i < vec->size(); ++i)
        if ((*vec)[i].linkId == linkId)
            return &(*vec)[i];
    T item;
    item.linkId = linkId;
    vec->push_back(item);
    return &vec->back();
}

bool ParseSimpleNameHeader(const uint8_t* hdr, size_t hdrSize, uint32_t* nameCrcOut, bool legacy07)
{
    ByteReader r{hdr, hdrSize, 0};
    if (legacy07)
        return SkipLegacyDepPrefix(&r, nameCrcOut) && r.pos == r.size;
    return r.u32(nameCrcOut) && r.pos == r.size;
}

uint32_t FindMaterialLinkByNameCrcInList(const DpcScene& scene, const std::vector<uint32_t>& linkIds, uint32_t nameCrc)
{
    for (size_t i = 0; i < linkIds.size(); ++i)
    {
        const uint32_t linkId = linkIds[i];
        if (linkId == 0u)
            continue;
        if (const DpcMaterial* mat = scene.FindMaterial(linkId))
        {
            if (mat->nameCrc == nameCrc)
                return linkId;
        }
    }
    return 0u;
}

uint32_t ResolveSkinSectionMaterialLinkId(const DpcScene& scene, const DpcMesh& targetMesh, const DpcSkel* skel,
                                          uint32_t skelMaterialKey, size_t groupIndex)
{
    // a) Direct 0..N index into skel->materialLinkIds when in range and non-zero.
    if (skel != nullptr && skelMaterialKey < skel->materialLinkIds.size() && skel->materialLinkIds[skelMaterialKey] != 0u)
        return skel->materialLinkIds[skelMaterialKey];

    // b) Otherwise treat skelMaterialKey as a Material_Z::nameCrc (seen in retail .09 archives).
    if (skelMaterialKey != 0u)
    {
        if (const uint32_t id = FindMaterialLinkByNameCrcInList(scene, targetMesh.materialLinkIds, skelMaterialKey))
            return id;
        if (skel != nullptr)
        {
            if (const uint32_t id = FindMaterialLinkByNameCrcInList(scene, skel->materialLinkIds, skelMaterialKey))
                return id;
        }
        for (size_t i = 0; i < scene.materials.size(); ++i)
        {
            if (scene.materials[i].linkId != 0u && scene.materials[i].nameCrc == skelMaterialKey)
                return scene.materials[i].linkId;
        }
    }

    // d) Final fallback: groupIndex into targetMesh.materialLinkIds (matches legacy07).
    if (groupIndex < targetMesh.materialLinkIds.size())
        return targetMesh.materialLinkIds[groupIndex];
    return 0u;
}

void ResolveSkinAndSceneLinks(DpcScene* scene)
{
    // Resolve SkinPc_Z section material keys (either 0..N skel index or Material_Z::nameCrc)
    // through Lod_Z -> Skel_Z (or mesh/scene materials even when skel is null) onto DpcMesh::groups.
    for (size_t si = 0; si < scene->skins.size(); ++si)
    {
        const DpcSkin& skin = scene->skins[si];
        const DpcSkel* skel = scene->FindSkel(skin.header.datasLinkId);
        for (size_t li = 0; !skel && li < scene->lods.size(); ++li)
        {
            const DpcLod& lod = scene->lods[li];
            for (size_t pi = 0; pi < lod.partLinkIds.size(); ++pi)
            {
                if (lod.partLinkIds[pi] == skin.linkId)
                {
                    skel = scene->FindSkel(lod.skelLinkId);
                    break;
                }
            }
            if (skel)
                break;
        }
        if (!skel && scene->skels.size() == 1u)
            skel = &scene->skels[0];
        if (!skel && si < scene->skels.size())
            skel = &scene->skels[si];
        if (!skel && !scene->skels.empty())
            skel = &scene->skels[0];

        for (size_t bi = 0; bi < skin.bindings.size(); ++bi)
        {
            const DpcSkinMeshBinding& bind = skin.bindings[bi];
            DpcMesh* targetMesh = nullptr;
            for (size_t mi = 0; mi < scene->meshes.size(); ++mi)
            {
                if (scene->meshes[mi].linkId == bind.meshLinkId)
                {
                    targetMesh = &scene->meshes[mi];
                    break;
                }
            }
            if (!targetMesh)
                continue;
            for (size_t gi = 0; gi < targetMesh->groups.size() && gi < bind.sections.size(); ++gi)
            {
                if (targetMesh->groups[gi].materialLinkId == 0u)
                {
                    targetMesh->groups[gi].materialLinkId = ResolveSkinSectionMaterialLinkId(
                        *scene, *targetMesh, skel, bind.sections[gi].skelMaterialIndex, gi);
                }
            }
        }
    }

    // Recompute scene bounding box over all loaded 3D meshes and surfaces.
    scene->hasBounds = false;
    scene->bboxMin = {0.0f, 0.0f, 0.0f};
    scene->bboxMax = {0.0f, 0.0f, 0.0f};
    for (size_t i = 0; i < scene->meshes.size(); ++i)
    {
        if (scene->meshes[i].hasBounds)
        {
            ExpandBounds(&scene->bboxMin, &scene->bboxMax, &scene->hasBounds, scene->meshes[i].bboxMin);
            ExpandBounds(&scene->bboxMin, &scene->bboxMax, &scene->hasBounds, scene->meshes[i].bboxMax);
        }
    }
    for (size_t i = 0; i < scene->surfaces.size(); ++i)
    {
        if (scene->surfaces[i].hasBounds)
        {
            ExpandBounds(&scene->bboxMin, &scene->bboxMax, &scene->hasBounds, scene->surfaces[i].bboxMin);
            ExpandBounds(&scene->bboxMin, &scene->bboxMax, &scene->hasBounds, scene->surfaces[i].bboxMax);
        }
    }
}

bool ProcessDpcRecord(DpcScene* out, const uint8_t* rec, size_t availBytes, size_t* recordStepOut,
                      std::vector<uint8_t>* unpackScratch)
{
    if (availBytes < kDpcRecordHeaderBytes)
    {
        ++out->framingErrors;
        return false;
    }
    const uint32_t dataSize   = ReadLe32(rec + 0x00);
    const uint32_t headerSize = ReadLe32(rec + 0x04);
    const uint32_t unpSize    = ReadLe32(rec + 0x08);
    const uint32_t cmpSize    = ReadLe32(rec + 0x0C);
    const uint32_t classCrc   = ReadLe32(rec + 0x10);
    const uint32_t linkId     = ReadLe32(rec + 0x14);

    if (dataSize > availBytes - kDpcRecordHeaderBytes || headerSize > dataSize)
    {
        ++out->framingErrors;
        return false;
    }
    const size_t rawBodyBytes = static_cast<size_t>(dataSize - headerSize);
    if (cmpSize != 0u)
    {
        if (cmpSize != rawBodyBytes)
        {
            ++out->framingErrors;
            return false;
        }
    }
    else
    {
        if (unpSize != rawBodyBytes)
        {
            ++out->framingErrors;
            return false;
        }
    }
    *recordStepOut = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);

    const bool isTargetClass =
        classCrc == kClassCrcMeshZ || classCrc == kClassCrcSkinZ || classCrc == kClassCrcSkelZ ||
        classCrc == kClassCrcLodZ || classCrc == kClassCrcSurfaceZ || classCrc == kClassCrcBitmapZ ||
        classCrc == kClassCrcMaterialZ || classCrc == kClassCrcMaterialObjZ || classCrc == kClassCrcAnimatedMaterialZ;
    if (!isTargetClass)
        return true;

    const uint8_t* hdrPtr = rec + kDpcRecordHeaderBytes;
    const uint8_t* rawBodyPtr = hdrPtr + headerSize;
    const bool hasBody = (unpSize > 0u || cmpSize > 0u);
    const uint8_t* bodyPtr = nullptr;

    if (hasBody)
    {
        if (cmpSize != 0u)
        {
            unpackScratch->resize(unpSize);
            if (!DpcDecodeRS(rawBodyPtr, cmpSize, unpackScratch->data(), unpSize))
            {
                ++out->decompressionErrors;
                return true;
            }
            bodyPtr = unpackScratch->data();
        }
        else
        {
            bodyPtr = rawBodyPtr;
        }
    }

    const bool leg = out->isLegacy07;
    if (classCrc == kClassCrcAnimatedMaterialZ)
    {
        if (hasBody && unpSize >= 9u) // Its tail: the material, the length, a byte of play flags (0x00800570)
            out->animatedMaterials.push_back({linkId, ReadLe32(bodyPtr + unpSize - 9u)});
    }
    else if (classCrc == kClassCrcMeshZ)
    {
        DpcMesh* m = FindOrInsertByLinkId(&out->meshes, linkId);
        if (headerSize > 0u && !m->header.valid)
        {
            if (!ParseMeshHeaderPayload(hdrPtr, headerSize, m, leg))
                ++out->payloadParseErrors;
        }
        if (hasBody && !m->bodyLoaded)
        {
            if (!ParseMeshPcPayload(bodyPtr, unpSize, m->header.objectFlags, m, leg))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcSkinZ)
    {
        DpcSkin* s = FindOrInsertByLinkId(&out->skins, linkId);
        if (headerSize > 0u && !s->header.valid)
        {
            size_t consumed = 0;
            if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &s->header, &consumed, leg) || consumed != headerSize)
                ++out->payloadParseErrors;
        }
        if (hasBody && !s->bodyLoaded)
        {
            if (!ParseSkinPcPayload(bodyPtr, unpSize, s, leg))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcSkelZ)
    {
        DpcSkel* sk = FindOrInsertByLinkId(&out->skels, linkId);
        if (headerSize > 0u && sk->nameCrc == 0u)
        {
            if (!ParseSimpleNameHeader(hdrPtr, headerSize, &sk->nameCrc, leg))
                ++out->payloadParseErrors;
        }
        if (hasBody && !sk->bodyLoaded && !leg)
        {
            if (!ParseSkelPayload(bodyPtr, unpSize, sk))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcLodZ)
    {
        DpcLod* l = FindOrInsertByLinkId(&out->lods, linkId);
        if (headerSize > 0u && !l->header.valid)
        {
            size_t consumed = 0;
            if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &l->header, &consumed, leg) || consumed != headerSize)
                ++out->payloadParseErrors;
        }
        if (hasBody && !l->bodyLoaded && !leg)
        {
            if (!ParseLodPayload(bodyPtr, unpSize, l))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcSurfaceZ)
    {
        DpcSurface* sf = FindOrInsertByLinkId(&out->surfaces, linkId);
        if (headerSize > 0u && !sf->header.valid)
        {
            size_t consumed = 0;
            if (!ParseObjectHeaderPayload(hdrPtr, headerSize, &sf->header, &consumed, leg) || consumed != headerSize)
                ++out->payloadParseErrors;
        }
        if (hasBody && !sf->bodyLoaded && !leg)
        {
            if (!ParseSurfacePcPayload(bodyPtr, unpSize, sf))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcBitmapZ)
    {
        DpcBitmap* bm = FindOrInsertByLinkId(&out->bitmaps, linkId);
        if (headerSize > 0u && !bm->headerLoaded)
        {
            if (!ParseBitmapHeaderPayload(hdrPtr, headerSize, bm, leg))
                ++out->payloadParseErrors;
        }
        if (hasBody && !bm->bodyLoaded)
        {
            if (!ParseBitmapPayload(bodyPtr, unpSize, bm, leg))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcMaterialZ)
    {
        DpcMaterial* mat = FindOrInsertByLinkId(&out->materials, linkId);
        if (headerSize > 0u && mat->nameCrc == 0u)
        {
            if (!ParseSimpleNameHeader(hdrPtr, headerSize, &mat->nameCrc, leg))
                ++out->payloadParseErrors;
        }
        if (hasBody && !mat->bodyLoaded)
        {
            if (!ParseMaterialPayload(bodyPtr, unpSize, mat, leg))
                ++out->payloadParseErrors;
        }
    }
    else if (classCrc == kClassCrcMaterialObjZ)
    {
        DpcMaterialObj* mo = FindOrInsertByLinkId(&out->materialObjs, linkId);
        if (headerSize > 0u && mo->nameCrc == 0u)
        {
            if (!ParseSimpleNameHeader(hdrPtr, headerSize, &mo->nameCrc, leg))
                ++out->payloadParseErrors;
        }
        if (hasBody && !mo->bodyLoaded && !leg)
        {
            if (!ParseMaterialObjPayload(bodyPtr, unpSize, mo))
                ++out->payloadParseErrors;
        }
    }
    return true;
}

} // namespace

static void BuildSceneCollision(DpcScene* scene)
{
    const auto solid = [](void* user, uint32_t link)
    {
        const DpcScene& s = *static_cast<const DpcScene*>(user);
        for (const DpcAnimatedMaterial& animated : s.animatedMaterials)
            if (animated.linkId == link)
                link = animated.materialLinkId;
        const DpcMaterial* material = s.FindMaterial(link);
        return material && MaterialIsSolid(*material);
    };
    for (DpcMesh& mesh : scene->meshes)
        BuildCollisionMesh(&mesh, solid, scene);
    for (DpcSurface& surface : scene->surfaces)
        BuildSurfaceCollision(&surface, solid, scene);
}

bool LoadDpcSceneFromMemory(const uint8_t* data, size_t size, DpcScene* out)
{
    if (!data || !out || size < kDpcHeaderBytes)
        return false;
    *out = DpcScene();

    memcpy(out->versionString, data, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionHeaderIsLegacy07(out->versionString);

    const uint32_t blockCount = ReadLe32(data + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    std::vector<uint8_t> unpackScratch;
    size_t blockFileOff = kDpcHeaderBytes;
    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(data + descOff + 0x04u);
        if (blockFileOff > size || blockBytes > (size - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessDpcRecord(out, data + blockFileOff + pos, static_cast<size_t>(blockBytes) - pos,
                                  &step, &unpackScratch))
                return false;
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            return false;
        }
        blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    // Check +0x720 streaming bank table (0x007DA7A0 / 0x007D7D10: VEH.DPC, BIKE.DPC, PILOT.DPC, etc.)
    const uint32_t streamIndexSectors = ReadLe32(data + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(data + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff + kDpcRecordHeaderBytes <= size)
        {
            size_t step = 0u;
            if (!ProcessDpcRecord(out, data + streamOff, size - streamOff, &step, &unpackScratch))
                return false;
            const size_t alignedStep = (step + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u)
                break;
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    ResolveSkinAndSceneLinks(out);
    BuildSceneCollision(out);
    return out->framingErrors == 0u && out->decompressionErrors == 0u && out->payloadParseErrors == 0u;
}

// Also called by a thread of low priority (archahead): it must not lose the processor while it has the card.
static size_t ReadCard(void* dst, size_t size, size_t count, FILE* f)
{
    const card_priority::Hold hold;
    return fread(dst, size, count, f);
}

bool LoadDpcSceneFromFile(const char* path, DpcScene* out)
{
    if (!path || !out)
        return false;
    FILE* f = fopen(path, "rb");
    if (!f)
        return false;
    if (fseek(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        return false;
    }
    const long len = ftell(f);
    if (len < static_cast<long>(kDpcHeaderBytes) || fseek(f, 0, SEEK_SET) != 0)
    {
        fclose(f);
        return false;
    }

    // Stream file block-by-block so large archives (e.g. 330 MB BIKE.DPC) work on 32-bit Vita too,
    // or read into a buffer when reasonably sized. Here we stream sector-by-sector directly from FILE*!
    uint8_t hdr[kDpcHeaderBytes];
    if (ReadCard(hdr, 1, kDpcHeaderBytes, f) != kDpcHeaderBytes)
    {
        fclose(f);
        return false;
    }

    *out = DpcScene();
    memcpy(out->versionString, hdr, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionHeaderIsLegacy07(out->versionString);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    const size_t fileSize = static_cast<size_t>(len);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        fclose(f);
        return false;
    }
    out->blockCount = blockCount;

    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    size_t blockFileOff = kDpcHeaderBytes;

    for (uint32_t bi = 0; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockFileOff > fileSize || blockBytes > (fileSize - blockFileOff))
        {
            ++out->framingErrors;
            fclose(f);
            return false;
        }
        blockBuf.resize(blockBytes);
        if (fseek(f, static_cast<long>(blockFileOff), SEEK_SET) != 0 ||
            (blockBytes > 0u && ReadCard(blockBuf.data(), 1, blockBytes, f) != blockBytes))
        {
            ++out->framingErrors;
            fclose(f);
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessDpcRecord(out, blockBuf.data() + pos, static_cast<size_t>(blockBytes) - pos,
                                  &step, &unpackScratch))
            {
                fclose(f);
                return false;
            }
            pos += step;
            ++out->totalObjects;
        }
        if (pos > static_cast<size_t>(blockBytes))
        {
            ++out->framingErrors;
            fclose(f);
            return false;
        }
        blockFileOff += (static_cast<size_t>(blockBytes) + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
    }

    const uint32_t streamIndexSectors = ReadLe32(hdr + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(hdr + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff + kDpcRecordHeaderBytes <= fileSize)
        {
            uint8_t recHdr[kDpcRecordHeaderBytes];
            if (fseek(f, static_cast<long>(streamOff), SEEK_SET) != 0 ||
                ReadCard(recHdr, 1, kDpcRecordHeaderBytes, f) != kDpcRecordHeaderBytes)
            {
                ++out->framingErrors;
                fclose(f);
                return false;
            }
            const uint32_t dataSize = ReadLe32(recHdr + 0x00u);
            const uint32_t classCrc = ReadLe32(recHdr + 0x10u);
            const size_t totalRec = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
            if (totalRec > fileSize - streamOff)
            {
                ++out->framingErrors;
                fclose(f);
                return false;
            }
            const bool wantStreamed =
                classCrc == kClassCrcMeshZ || classCrc == kClassCrcSkinZ || classCrc == kClassCrcSkelZ ||
                classCrc == kClassCrcLodZ || classCrc == kClassCrcSurfaceZ || classCrc == kClassCrcBitmapZ ||
                classCrc == kClassCrcMaterialZ || classCrc == kClassCrcMaterialObjZ;
            if (wantStreamed)
            {
                blockBuf.resize(totalRec);
                memcpy(blockBuf.data(), recHdr, kDpcRecordHeaderBytes);
                if (dataSize > 0u && ReadCard(blockBuf.data() + kDpcRecordHeaderBytes, 1, dataSize, f) != dataSize)
                {
                    ++out->framingErrors;
                    fclose(f);
                    return false;
                }
                size_t step = 0u;
                if (!ProcessDpcRecord(out, blockBuf.data(), totalRec, &step, &unpackScratch))
                {
                    fclose(f);
                    return false;
                }
            }
            const size_t alignedStep = (totalRec + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u)
                break;
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    fclose(f);
    ResolveSkinAndSceneLinks(out);
    BuildSceneCollision(out);
    return out->framingErrors == 0u && out->decompressionErrors == 0u && out->payloadParseErrors == 0u;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Vita GXM GPU upload & handle resolution
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

namespace
{

constexpr uint32_t kEngineBitmapStride = 0x30u;
constexpr uint32_t kEngineMaterialStride = 0xC4u;
constexpr int kMaxRegisteredScenes = 32;
const GxmUploadedScene* g_registeredScenes[kMaxRegisteredScenes] = {};
bool g_preserveCustomHandleResolver = false;

void* StaticUploadedHandleResolver(uint32_t handle)
{
    for (int i = 0; i < kMaxRegisteredScenes; ++i)
    {
        if (!g_registeredScenes[i])
            continue;
        if (void* p = g_registeredScenes[i]->ResolveBitmapHandle(handle))
            return p;
    }
    return nullptr;
}

bool IsSkinnedShaderId(uint16_t shaderId)
{
    return shaderId == 2u || shaderId == 3u || shaderId == 4u || shaderId == 5u;
}

} // namespace

void* GxmUploadedScene::ResolveBitmapHandle(uint32_t handle) const
{
    if (handle < handleBase)
        return nullptr;
    const uint32_t idx = handle - handleBase;
    if (idx >= bitmapLinkIds.size())
        return nullptr;
    return const_cast<uint8_t*>(bitmapStorage.data() + static_cast<size_t>(idx) * kEngineBitmapStride);
}

void* ResolveRegisteredUploadedSceneHandle(uint32_t handle)
{
    return StaticUploadedHandleResolver(handle);
}

void SetPreserveCustomHandleResolver(bool preserve)
{
    g_preserveCustomHandleResolver = preserve;
}

bool IsCustomHandleResolverPreserved()
{
    return g_preserveCustomHandleResolver;
}

void RegisterUploadedSceneHandles(const GxmUploadedScene* u)
{
    if (!u)
        return;
    const load_turn::Hold turn("handles");
    for (int i = 0; i < kMaxRegisteredScenes; ++i)
        if (g_registeredScenes[i] == u)
        {
            if (!g_preserveCustomHandleResolver)
                SetEngineHandleResolver(&StaticUploadedHandleResolver);
            return;
        }
    for (int i = 0; i < kMaxRegisteredScenes; ++i)
        if (!g_registeredScenes[i])
        {
            g_registeredScenes[i] = u;
            break;
        }
    gameshader::DropDrawMemo(); // a handle may mean another picture from now on
    if (!g_preserveCustomHandleResolver)
        SetEngineHandleResolver(&StaticUploadedHandleResolver);
}

void UnregisterUploadedSceneHandles(const GxmUploadedScene* u)
{
    if (!u)
        return;
    const load_turn::Hold turn("handles");
    for (int i = 0; i < kMaxRegisteredScenes; ++i)
        if (g_registeredScenes[i] == u)
            g_registeredScenes[i] = nullptr;
    gameshader::DropDrawMemo(); // a handle may mean another picture from now on
}

bool UploadBitmapRecord(uint8_t* bitmapRecord, std::vector<uint8_t>* pixels)
{
    if (gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(bitmapRecord), nullptr) == kNoTextureSlot)
        return false;
    const uint32_t gone = 0u;
    memcpy(bitmapRecord + bitmap::kOffData, &gone, 4);
    if (!gxm::KeepFillPixels(pixels))
        std::vector<uint8_t>().swap(*pixels);
    return true;
}

namespace
{

// 1. EngineBitmap records for bitmaps that have pixel data and a GXM-supported texture plan.
bool MakeSceneBitmaps(const DpcScene& scene, GxmUploadedScene* out, DpcScene* takePixels, uint32_t maxBytes)
{
    if (out->bitmapUsable.size() != scene.bitmaps.size() || out->bitmapsDone == 0u)
    {
        out->bitmapPixels.resize(scene.bitmaps.size());
        out->bitmapStorage.resize(scene.bitmaps.size() * kEngineBitmapStride, 0u);
        out->bitmapLinkIds.resize(scene.bitmaps.size(), 0u);
        const int16_t noSlot = -1; // also in the records that stay empty: 0 is somebody's texture
        for (size_t i = 0; i < scene.bitmaps.size(); ++i)
            memcpy(out->bitmapStorage.data() + i * kEngineBitmapStride + bitmap::kOffSlot, &noSlot, 2);
        out->bitmapUsable.assign(scene.bitmaps.size(), 0u);
        out->bitmapsDone = 0u;
    }

    const uint32_t before = out->bitmapBytes;
    while (out->bitmapsDone < scene.bitmaps.size() && out->bitmapBytes - before < maxBytes)
    {
        const size_t i = out->bitmapsDone++;
        const DpcBitmap& sb = scene.bitmaps[i];
        out->bitmapLinkIds[i] = sb.linkId;
        if (!sb.bodyLoaded || sb.pixels.empty() || sb.width <= 0 || sb.height <= 0)
            continue;

        if (takePixels == &scene)
            out->bitmapPixels[i].swap(takePixels->bitmaps[i].pixels);
        else
            out->bitmapPixels[i] = sb.pixels;
        uint8_t* rec = out->bitmapStorage.data() + i * kEngineBitmapStride;
        memset(rec, 0, kEngineBitmapStride);
        memcpy(rec + bitmap::kOffNameHash, &sb.nameCrc, 4);
        const uint32_t dataAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out->bitmapPixels[i].data()));
        memcpy(rec + bitmap::kOffData, &dataAddr, 4);
        const int16_t initSlot = -1;
        memcpy(rec + bitmap::kOffSlot, &initSlot, 2);
        memcpy(rec + 0x12u, sb.rawHeader28, 0x1Cu);

        bitmap::BitmapView bv;
        bitmap::ReadBitmapView(rec, &bv);
        bitmap::TexturePlan plan;
        const char* why = nullptr;
        if (bitmap::PlanTexture(bv, out->bitmapPixels[i].data(), static_cast<uint32_t>(out->bitmapPixels[i].size()), &plan, &why) &&
            plan.pixelOffset + plan.sourceBytes <= out->bitmapPixels[i].size())
        {
            out->bitmapUsable[i] = 1u;
            out->bitmapBytes += static_cast<uint32_t>(out->bitmapPixels[i].size());
            UploadBitmapRecord(rec, &out->bitmapPixels[i]);
        }
    }
    return out->bitmapsDone == scene.bitmaps.size();
}

} // namespace

bool UploadSceneBitmaps(DpcScene* scene, GxmUploadedScene* out, uint32_t handleBase, uint32_t maxBytes)
{
    out->handleBase = handleBase;
    return MakeSceneBitmaps(*scene, out, scene, maxBytes);
}

namespace
{

void MakeSceneMaterials(const DpcScene& scene, GxmUploadedScene* out, bool inScene)
{
    std::vector<uint8_t> bitmapUsable;
    bitmapUsable.swap(out->bitmapUsable);

    auto findBitmapHandle = [&](uint32_t linkId) -> uint32_t {
        if (!linkId)
            return 0u;
        for (size_t i = 0; i < scene.bitmaps.size(); ++i)
            if (scene.bitmaps[i].linkId == linkId && bitmapUsable[i])
                return out->handleBase + static_cast<uint32_t>(i);
        return 0u;
    };

    // 2. Build 0xC4-byte EngineMaterial records and compute materialBits (+0x44) via Material_Z::UpdateBits (0x00695F70).
    out->materialStorage.resize(scene.materials.size() * kEngineMaterialStride, 0u);
    out->materialLinkIds.resize(scene.materials.size(), 0u);

    for (size_t i = 0; i < scene.materials.size(); ++i)
    {
        const DpcMaterial& sm = scene.materials[i];
        out->materialLinkIds[i] = sm.linkId;
        uint8_t* rec = out->materialStorage.data() + i * kEngineMaterialStride;
        memset(rec, 0, kEngineMaterialStride);
        memcpy(rec + 0x04u, &sm.nameCrc, 4);
        memcpy(rec + 0x0Cu, sm.rawParams, 0x88u);

        uint16_t bits = 0u;
        for (int slot = 0; slot < 8; ++slot)
        {
            const uint32_t h = findBitmapHandle(sm.textureLinkIds[slot]);
            memcpy(rec + bitmap::kMatOffTextureHandle0 + static_cast<size_t>(slot) * 4u, &h, 4);
            if (h != 0u)
                bits = static_cast<uint16_t>(bits | static_cast<uint16_t>(1u << slot));
        }
        const float f8C = ReadLeF32(rec + 0x8Cu);
        const float f90 = ReadLeF32(rec + 0x90u);
        if ((bits & 0x02u) != 0u && (f8C + f90) != 0.0f)
            bits = static_cast<uint16_t>(bits | 0x100u);
        if (bits == 0u)
            bits = 1u; // Selects bDefault with fallback white 2D diffuse texture

        // Verify technique selection on every mesh shaderId referencing this material (defaulting to shaderId 0);
        // preserve sDiffuse (bit 0) and any compatible slots if an external SHARED.DPC texture (e.g. normal map
        // without diffuse) left an incomplete bit combination for static or skinned (Vertex1Blend_Z / Vertex4Blend_Z) draws.
        uint16_t primaryShaderId = 0u;
        bool hasSkinnedRef = false;
        bool hasSkinned2Ref = false;
        for (size_t mi = 0; mi < scene.meshes.size(); ++mi)
        {
            const DpcMesh& dm = scene.meshes[mi];
            for (size_t gi = 0; gi < dm.groups.size(); ++gi)
            {
                const DpcDrawGroup& dg = dm.groups[gi];
                if (dg.materialLinkId == sm.linkId && dg.shaderId != 8u && IsValidMeshShaderId(dg.shaderId))
                {
                    primaryShaderId = dg.shaderId;
                    if (IsSkinnedShaderId(dg.shaderId))
                    {
                        hasSkinnedRef = true;
                        if (dg.shaderId == 2u)
                            hasSkinned2Ref = true;
                    }
                }
            }
        }
        auto canSelectFor = [&](uint16_t sid, uint32_t mflags, uint16_t mbits) -> bool {
            gameshader::PassKey tk;
            tk.variantSelector = 2;
            tk.shaderId = sid;
            tk.kind = 0;
            tk.materialFlags = mflags;
            tk.materialBits = mbits;
            tk.rendererMaskA = 0;
            tk.rendererMaskB = 0xFFFFu;
            gameshader::Selection ts;
            return gameshader::SelectTechnique(tk, &ts);
        };
        auto canSelectAll = [&](uint32_t mflags, uint16_t mbits) -> bool {
            return canSelectFor(primaryShaderId, mflags, mbits) &&
                   (!hasSkinnedRef || canSelectFor(4u, mflags, mbits)) &&
                   (!hasSkinned2Ref || canSelectFor(2u, mflags, mbits));
        };
        const uint32_t origMatFlags = ReadLe32(rec + bitmap::kMatOffFlags);
        if (sm.scatteringOnly)
        {
            // Vehicle materials have no reflection texture: with a reflection factor they use the scene's cube map.
            if ((f8C + f90) != 0.0f)
                bits = static_cast<uint16_t>(bits | 0x100u);
        }
        else if (inScene)
        {
            const auto keepDrawable = [&](uint32_t flags) {
                uint16_t kept = gameshader::SceneMaterialBits(primaryShaderId, flags, bits);
                if (kept != 0u && hasSkinnedRef)
                    kept = gameshader::SceneMaterialBits(4u, flags, kept);
                if (kept != 0u && hasSkinned2Ref)
                    kept = gameshader::SceneMaterialBits(2u, flags, kept);
                return kept;
            };
            uint16_t kept = keepDrawable(origMatFlags);
            if (kept == 0u)
            {
                const uint32_t cleanFlags = origMatFlags & ~0x1Fu;
                memcpy(rec + bitmap::kMatOffFlags, &cleanFlags, 4);
                kept = keepDrawable(cleanFlags);
            }
            bits = (kept != 0u) ? kept : static_cast<uint16_t>(1u);
        }
        else if (!canSelectAll(origMatFlags, bits))
        {
            uint16_t compatibleBits = 1u; // Keep sDiffuse (bit 0) active
            if (canSelectAll(origMatFlags, compatibleBits))
            {
                // Greedily preserve any additional bound slots compatible with the selected technique(s).
                for (int slot = 1; slot < 9; ++slot)
                {
                    const uint16_t bit = static_cast<uint16_t>(1u << slot);
                    if ((bits & bit) != 0u)
                    {
                        const uint16_t candidate = static_cast<uint16_t>(compatibleBits | bit);
                        if (canSelectAll(origMatFlags, candidate))
                            compatibleBits = candidate;
                    }
                }
                bits = compatibleBits;
            }
            else
            {
                bits = 1u;
                const uint32_t cleanFlags = origMatFlags & ~0x1Fu;
                memcpy(rec + bitmap::kMatOffFlags, &cleanFlags, 4);
            }
        }
        memcpy(rec + 0x44u, &bits, 2);
    }
}

// The buffers of a mesh that found no memory go again; the submeshes come after them.
SceneUpload GiveUpMesh(Renderer* r, GxmUploadedScene* out, size_t vertexBuffers, size_t indexBuffers)
{
    for (; out->vertexBuffers.size() > vertexBuffers; out->vertexBuffers.pop_back())
        r->DestroyVertexBuffer(out->vertexBuffers.back());
    for (; out->indexBuffers.size() > indexBuffers; out->indexBuffers.pop_back())
        r->DestroyIndexBuffer(out->indexBuffers.back());
    return SceneUpload::Failed;
}

SceneUpload UploadSome(Renderer* r, const DpcScene& scene, GxmUploadedScene* out, bool inScene, DpcScene* takePixels, UploadPieces* pieces)
{
    upload_meter::Laps laps;
    const bool whole = pieces->Whole();
    bool filled = gxm::FillTexture(pieces); // the large one of the picture before
    while (filled && out->bitmapsDone < scene.bitmaps.size() && pieces->More())
    {
        if (!whole && gxm::BlockIsComing(static_cast<uint32_t>(scene.bitmaps[out->bitmapsDone].pixels.size())))
            break;
        const uint32_t before = out->bitmapBytes;
        gxm::FillLater(!whole);
        MakeSceneBitmaps(scene, out, takePixels, 1u); // the next one that has pixels
        gxm::FillLater(false);
        pieces->Spent(out->bitmapBytes - before);
        filled = gxm::FillTexture(pieces);
    }
    laps.To(inScene ? &upload_meter::sums.archiveTexturesUs : nullptr);
    if (!filled || out->bitmapsDone < scene.bitmaps.size())
        return SceneUpload::More;
    if (!out->materialsDone)
    {
        if (!pieces->Alone())
            return SceneUpload::More;
        MakeSceneMaterials(scene, out, inScene);
        out->materialsDone = true;
    }

    auto findEngineMaterial = [&](uint32_t linkId) -> const EngineMaterial* {
        if (!linkId)
            return nullptr;
        for (size_t i = 0; i < out->materialLinkIds.size(); ++i)
            if (out->materialLinkIds[i] == linkId)
                return reinterpret_cast<const EngineMaterial*>(out->materialStorage.data() + i * kEngineMaterialStride);
        return nullptr;
    };

    laps.To(inScene ? &upload_meter::sums.archiveMaterialsUs : nullptr);
    // 3. Upload MeshPc_Z vertex/index buffers and create EngineMesh draw submeshes.
    for (; out->meshesDone < scene.meshes.size(); ++out->meshesDone)
    {
        const size_t mi = out->meshesDone;
        const DpcMesh& m = scene.meshes[mi];
        if (!m.bodyLoaded || m.vbs.empty() || m.groups.empty())
            continue;
        if (!pieces->More())
            return SceneUpload::More;
        if (!whole)
        {
            size_t largest = 0u;
            for (const DpcVertexStream& stream : m.vbs)
                largest = std::max(largest, stream.bytes.size());
            if (gxm::BlockIsComing(static_cast<uint32_t>(largest)))
                return SceneUpload::More;
        }
        const size_t hadVertexBuffers = out->vertexBuffers.size(), hadIndexBuffers = out->indexBuffers.size();

        std::vector<VertexBuffer*> meshVbs(m.vbs.size(), nullptr);
        std::vector<IndexBuffer*> meshIbs(m.ibs.size(), nullptr);

        for (size_t vi = 0; vi < m.vbs.size(); ++vi)
        {
            const DpcVertexStream& svb = m.vbs[vi];
            if (svb.bytes.empty())
                continue;
            const uint32_t flags = svb.flags ? svb.flags : (BufferPoolManaged | BufferWriteOnly);
            VertexBuffer* vb = r->CreateVertexBuffer(static_cast<uint32_t>(svb.bytes.size()), flags);
            if (!vb)
                return GiveUpMesh(r, out, hadVertexBuffers, hadIndexBuffers);
            out->vertexBuffers.push_back(vb);
            void* dst = gxm::LockVertexBuffer(vb, 0, 0, 0);
            if (!dst)
                return GiveUpMesh(r, out, hadVertexBuffers, hadIndexBuffers);
            pieces->Spent(static_cast<uint32_t>(svb.bytes.size()));
            memcpy(dst, svb.bytes.data(), svb.bytes.size());
            gxm::UnlockVertexBuffer(vb);
            meshVbs[vi] = vb;
        }

        for (size_t ii = 0; ii < m.ibs.size(); ++ii)
        {
            const DpcIndexStream& sib = m.ibs[ii];
            if (sib.indices.empty())
                continue;
            const uint32_t flags = sib.flags ? sib.flags : (BufferPoolManaged | BufferWriteOnly);
            IndexBuffer* ib = r->CreateIndexBuffer(sib.indexCount, flags);
            if (!ib)
                return GiveUpMesh(r, out, hadVertexBuffers, hadIndexBuffers);
            out->indexBuffers.push_back(ib);
            void* dst = gxm::LockIndexBuffer(ib, 0, 0, 0);
            if (!dst)
                return GiveUpMesh(r, out, hadVertexBuffers, hadIndexBuffers);
            pieces->Spent(static_cast<uint32_t>(sib.indices.size() * sizeof(uint16_t)));
            memcpy(dst, sib.indices.data(), sib.indices.size() * sizeof(uint16_t));
            gxm::UnlockIndexBuffer(ib);
            meshIbs[ii] = ib;
        }

        for (size_t gi = 0; gi < m.groups.size(); ++gi)
        {
            const DpcDrawGroup& dg = m.groups[gi];
            // Skip multi-stream morph overlay pass shaderId == 8 when no morph stream is bound (matches 0x00848880).
            if (dg.shaderId == 8u || !IsValidMeshShaderId(dg.shaderId) || dg.primCount == 0u)
                continue;
            if (dg.vbIndex >= meshVbs.size() || !meshVbs[dg.vbIndex])
                continue;
            if (dg.ibIndex >= meshIbs.size() || !meshIbs[dg.ibIndex])
                continue;

            GxmDrawSubmesh sub;
            sub.mesh = EngineMesh();
            sub.mesh.stream0 = meshVbs[dg.vbIndex];
            sub.mesh.indices = meshIbs[dg.ibIndex];
            sub.mesh.extraStreams = nullptr;
            sub.mesh.reserved0C = 0u; // Must remain 0 so IsLibRecord treats it as an EngineMesh
            sub.mesh.primType = dg.primType;
            sub.mesh.shaderId = dg.shaderId;
            sub.mesh.minVertexIndex = dg.minVertexIndex;
            sub.mesh.numVertices = dg.numVertices;
            sub.mesh.startIndex = dg.startIndex;
            sub.mesh.primCount = dg.primCount;
            sub.mesh.baseVertexIndex = dg.baseVertexIndex;
            sub.mesh.startVertex = dg.startVertex;
            sub.mesh.stride = dg.stride ? dg.stride : static_cast<uint16_t>(m.vbs[dg.vbIndex].stride);
            sub.material = findEngineMaterial(dg.materialLinkId);
            sub.meshLinkId = m.linkId;
            sub.materialLinkId = dg.materialLinkId;
            if (const DpcMaterial* named = scene.FindMaterial(dg.materialLinkId))
                sub.materialNameCrc = named->nameCrc;
            sub.meshIndex = static_cast<uint32_t>(mi);
            sub.groupIndex = static_cast<uint32_t>(gi);
            sub.isSurface = false;
            sub.usesSkinning = IsSkinnedShaderId(dg.shaderId);
            out->submeshes.push_back(sub);
        }

        if (m.hasBounds)
        {
            ExpandBounds(&out->bboxMin, &out->bboxMax, &out->hasBounds, m.bboxMin);
            ExpandBounds(&out->bboxMin, &out->bboxMax, &out->hasBounds, m.bboxMax);
        }
    }

    // 4. Upload triangulated SurfacePc_Z geometry if present.
    for (; out->surfacesDone < scene.surfaces.size(); ++out->surfacesDone)
    {
        const size_t si = out->surfacesDone;
        const DpcSurface& sf = scene.surfaces[si];
        if (sf.triVb.bytes.empty() || sf.triIb.indices.empty() || sf.triGroups.empty())
            continue;
        if (!pieces->More())
            return SceneUpload::More;
        const size_t hadVertexBuffers = out->vertexBuffers.size(), hadIndexBuffers = out->indexBuffers.size();
        VertexBuffer* vb = r->CreateVertexBuffer(static_cast<uint32_t>(sf.triVb.bytes.size()), sf.triVb.flags);
        IndexBuffer* ib = r->CreateIndexBuffer(sf.triIb.indexCount, sf.triIb.flags);
        if (!vb || !ib)
        {
            if (vb) r->DestroyVertexBuffer(vb);
            if (ib) r->DestroyIndexBuffer(ib);
            return SceneUpload::Failed;
        }
        out->vertexBuffers.push_back(vb);
        out->indexBuffers.push_back(ib);
        void* vdst = gxm::LockVertexBuffer(vb, 0, 0, 0);
        void* idst = gxm::LockIndexBuffer(ib, 0, 0, 0);
        if (!vdst || !idst)
            return GiveUpMesh(r, out, hadVertexBuffers, hadIndexBuffers);
        pieces->Spent(static_cast<uint32_t>(sf.triVb.bytes.size() + sf.triIb.indices.size() * sizeof(uint16_t)));
        memcpy(vdst, sf.triVb.bytes.data(), sf.triVb.bytes.size());
        memcpy(idst, sf.triIb.indices.data(), sf.triIb.indices.size() * sizeof(uint16_t));
        gxm::UnlockVertexBuffer(vb);
        gxm::UnlockIndexBuffer(ib);

        for (size_t gi = 0; gi < sf.triGroups.size(); ++gi)
        {
            const DpcDrawGroup& dg = sf.triGroups[gi];
            GxmDrawSubmesh sub;
            sub.mesh = EngineMesh();
            sub.mesh.stream0 = vb;
            sub.mesh.indices = ib;
            sub.mesh.reserved0C = 0u;
            sub.mesh.primType = dg.primType;
            sub.mesh.shaderId = dg.shaderId;
            sub.mesh.numVertices = dg.numVertices;
            sub.mesh.startIndex = dg.startIndex;
            sub.mesh.primCount = dg.primCount;
            sub.mesh.stride = dg.stride;
            sub.material = findEngineMaterial(dg.materialLinkId);
            sub.meshLinkId = sf.linkId;
            sub.materialLinkId = dg.materialLinkId;
            sub.meshIndex = static_cast<uint32_t>(si);
            sub.groupIndex = static_cast<uint32_t>(gi);
            sub.isSurface = true;
            sub.usesSkinning = false;
            out->submeshes.push_back(sub);
        }
        if (sf.hasBounds)
        {
            ExpandBounds(&out->bboxMin, &out->bboxMax, &out->hasBounds, sf.bboxMin);
            ExpandBounds(&out->bboxMin, &out->bboxMax, &out->hasBounds, sf.bboxMax);
        }
    }

    laps.To(inScene ? &upload_meter::sums.archiveMeshesUs : nullptr);
    RegisterUploadedSceneHandles(out);
    out->bitmapsDone = out->meshesDone = out->surfacesDone = 0u;
    out->materialsDone = false;
    return SceneUpload::Done;
}

} // namespace

SceneUpload UploadSceneSome(Renderer* r, DpcScene* scene, GxmUploadedScene* out, uint32_t handleBase, UploadPieces* pieces)
{
    if (!r || !scene || !out)
        return SceneUpload::Failed;
    out->handleBase = handleBase;
    return UploadSome(r, *scene, out, true, scene, pieces);
}

bool UploadSceneToGxm(Renderer* r, const DpcScene& scene, GxmUploadedScene* out, uint32_t handleBase, bool inScene,
                      DpcScene* takePixels)
{
    if (!r || !out)
        return false;
    if (out->bitmapsDone == 0u) // else UploadSceneBitmaps has begun
    {
        ReleaseUploadedScene(r, out);
        *out = GxmUploadedScene();
        out->handleBase = handleBase ? handleBase : 0x10000u;
    }
    UploadPieces whole(UploadPieces::kWhole);
    const bool done = UploadSome(r, scene, out, inScene, takePixels, &whole) == SceneUpload::Done;
    if (!done)
    {
        out->bitmapsDone = out->meshesDone = out->surfacesDone = 0u; // a second try begins anew
        out->materialsDone = false;
        return false;
    }
    const bool materialOnlyScene =
        scene.meshes.empty() && scene.surfaces.empty() &&
        (!out->materialStorage.empty() || !out->bitmapStorage.empty());
    return !out->submeshes.empty() || materialOnlyScene;
}

uint32_t CountMissingDiffuse(const GxmUploadedScene& u)
{
    uint32_t missing = 0u;
    for (size_t i = 0; i < u.materialLinkIds.size(); ++i)
    {
        uint32_t handle = 0u;
        memcpy(&handle, u.materialStorage.data() + i * kEngineMaterialStride + bitmap::kMatOffTextureHandle0, 4);
        const void* own = u.ResolveBitmapHandle(handle);
        if (!own || gxm::ResolveEngineHandle(handle) != own || !gxm::BitmapHasTexture(own))
            ++missing;
    }
    return missing;
}

void ReleaseUploadedScene(Renderer* r, GxmUploadedScene* u)
{
    if (!u)
        return;
    ForgetCoarseShadow(u);
    UnregisterUploadedSceneHandles(u);
    if (r)
    {
        const size_t bmCount = u->bitmapStorage.size() / kEngineBitmapStride;
        for (size_t i = 0; i < bmCount; ++i)
        {
            gxm::ReleaseBitmapTexture(r, u->bitmapStorage.data() + i * kEngineBitmapStride);
        }
        for (size_t i = 0; i < u->vertexBuffers.size(); ++i)
            if (u->vertexBuffers[i])
                r->DestroyVertexBuffer(u->vertexBuffers[i]);
        for (size_t i = 0; i < u->indexBuffers.size(); ++i)
            if (u->indexBuffers[i])
                r->DestroyIndexBuffer(u->indexBuffers[i]);
    }
    *u = GxmUploadedScene();
}

void UploadIdentityBonePalette(Renderer* r)
{
    if (!r)
        return;
    r->ReleaseOverlappingStateBlocks(19u);
    r->ReleaseOverlappingStateBlocks(28u);
    // Slot 19 (BlendMatPacket_Z, c[125..250]): 21 bones x 6 vec4s (3x4 cache_mat0 + 3x4 cache_rot0).
    if (uint8_t* skin = static_cast<uint8_t*>(r->AcquireStateBlock(19)))
    {
        float* regs = reinterpret_cast<float*>(skin + 0x10u);
        memset(regs, 0, 126u * 4u * sizeof(float));
        for (int b = 0; b < 21; ++b)
        {
            float* bm = regs + b * 24;
            // cache_mat0 rows 0..2
            bm[0] = 1.0f; bm[5] = 1.0f; bm[10] = 1.0f;
            // cache_rot0 rows 0..2
            bm[12] = 1.0f; bm[17] = 1.0f; bm[22] = 1.0f;
        }
    }
    // Slot 28 (MorphConstant_Z, c[122]): 1 vec4 = 0.
    if (uint8_t* morph = static_cast<uint8_t*>(r->AcquireStateBlock(28)))
        memset(morph + 0x10u, 0, 16u);
}

#endif // __vita__

} // namespace fuelgx
