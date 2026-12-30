// src/pilot_vehicle_stream.cpp
//
// Stage E8a implementation:
//   1. DATAS/PILOT.DPC Rider/Driver Skinning (IT_Pilot 0x009C4854, IT_DynPilotMove_G 0x009B00CC)
//   2. Multi-Category Retail Vehicle .DPC Streaming (DATAS/{BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC)
//   3. DATAS/SHARED.DPC Environment Cubemap (0xD971E273) Reflections (sGlobalCube & sEnvmap)
//
// Compiles cleanly with -std=c++17 -Wall -Wextra -O2 -fno-exceptions -fno-rtti on both 64-bit host
// and 32-bit PS Vita (__vita__).

#include "fuelgx/pilot_vehicle_stream.h"
#include "fuelgx/coarse_shadow.h"
#include "fuelgx/mesh_order.h"
#include "fuelgx/pilot_fall.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <unordered_set>

#include "bitmap_adapt.h"
#include "fuelgx/fit_to_size.h"
#include "fuelgx/formats.h"
#include "fuelgx/tunable.h"

#ifndef __vita__
#include <thread>
#else
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_buffers.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{
namespace
{


constexpr size_t kDpcRecHdrBytes = 24u;

inline uint32_t ReadLe32(const uint8_t* p)
{
    uint32_t v = 0u;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline int32_t ReadLeI32(const uint8_t* p)
{
    int32_t v = 0;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline float ReadLeF32(const uint8_t* p)
{
    float v = 0.0f;
    std::memcpy(&v, p, sizeof(v));
    return v;
}

inline float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

inline float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline Vec3f Normalize3(const Vec3f& v, const Vec3f& fallback = {0.0f, 1.0f, 0.0f})
{
    const float lsq = LengthSq3(v);
    if (!(lsq > 1.0e-12f) || !std::isfinite(lsq))
        return fallback;
    const float inv = 1.0f / std::sqrt(lsq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

Mat4 IdentityMat4()
{
    Mat4 m = {};
    m.m[0]  = 1.0f;
    m.m[5]  = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

Mat4 MultiplyMat4(const Mat4& a, const Mat4& b)
{
    Mat4 c = {};
    for (int r = 0; r < 4; ++r)
    {
        const float a0 = a.m[r * 4 + 0];
        const float a1 = a.m[r * 4 + 1];
        const float a2 = a.m[r * 4 + 2];
        const float a3 = a.m[r * 4 + 3];
        c.m[r * 4 + 0] = a0 * b.m[0] + a1 * b.m[4] + a2 * b.m[8]  + a3 * b.m[12];
        c.m[r * 4 + 1] = a0 * b.m[1] + a1 * b.m[5] + a2 * b.m[9]  + a3 * b.m[13];
        c.m[r * 4 + 2] = a0 * b.m[2] + a1 * b.m[6] + a2 * b.m[10] + a3 * b.m[14];
        c.m[r * 4 + 3] = a0 * b.m[3] + a1 * b.m[7] + a2 * b.m[11] + a3 * b.m[15];
    }
    return c;
}

Vec3f TransformPoint3x4(const Vec3f& v, const Mat4& m)
{
    return {
        v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8]  + m.m[12],
        v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9]  + m.m[13],
        v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10] + m.m[14],
    };
}

Vec3f TransformDir3x3(const Vec3f& v, const Mat4& m)
{
    return {
        v.x * m.m[0] + v.y * m.m[4] + v.z * m.m[8],
        v.x * m.m[1] + v.y * m.m[5] + v.z * m.m[9],
        v.x * m.m[2] + v.y * m.m[6] + v.z * m.m[10],
    };
}

bool InverseMat4(const Mat4& in, Mat4* out)
{
    const float* m = in.m;
    float inv[16];

    inv[0] =  m[5] * m[10] * m[15] - m[5] * m[11] * m[14] - m[9] * m[6] * m[15]
            + m[9] * m[7]  * m[14] + m[13] * m[6] * m[11] - m[13] * m[7] * m[10];
    inv[4] = -m[4] * m[10] * m[15] + m[4] * m[11] * m[14] + m[8] * m[6] * m[15]
            - m[8] * m[7]  * m[14] - m[12] * m[6] * m[11] + m[12] * m[7] * m[10];
    inv[8] =  m[4] * m[9]  * m[15] - m[4] * m[11] * m[13] - m[8] * m[5] * m[15]
            + m[8] * m[7]  * m[13] + m[12] * m[5] * m[11] - m[12] * m[7] * m[9];
    inv[12] = -m[4] * m[9] * m[14] + m[4] * m[10] * m[13] + m[8] * m[5] * m[14]
            - m[8] * m[6]  * m[13] - m[12] * m[5] * m[10] + m[12] * m[6] * m[9];

    inv[1] = -m[1] * m[10] * m[15] + m[1] * m[11] * m[14] + m[9] * m[2] * m[15]
            - m[9] * m[3]  * m[14] - m[13] * m[2] * m[11] + m[13] * m[3] * m[10];
    inv[5] =  m[0] * m[10] * m[15] - m[0] * m[11] * m[14] - m[8] * m[2] * m[15]
            + m[8] * m[3]  * m[14] + m[12] * m[2] * m[11] - m[12] * m[3] * m[10];
    inv[9] = -m[0] * m[9]  * m[15] + m[0] * m[11] * m[13] + m[8] * m[1] * m[15]
            - m[8] * m[3]  * m[13] - m[12] * m[1] * m[11] + m[12] * m[3] * m[9];
    inv[13] = m[0] * m[9]  * m[14] - m[0] * m[10] * m[13] - m[8] * m[1] * m[14]
            + m[8] * m[2]  * m[13] + m[12] * m[1] * m[10] - m[12] * m[2] * m[9];

    inv[2] =  m[1] * m[6]  * m[15] - m[1] * m[7]  * m[14] - m[5] * m[2] * m[15]
            + m[5] * m[3]  * m[14] + m[13] * m[2] * m[7]  - m[13] * m[3] * m[6];
    inv[6] = -m[0] * m[6]  * m[15] + m[0] * m[7]  * m[14] + m[4] * m[2] * m[15]
            - m[4] * m[3]  * m[14] - m[12] * m[2] * m[7]  + m[12] * m[3] * m[6];
    inv[10] = m[0] * m[5]  * m[15] - m[0] * m[7]  * m[13] - m[4] * m[1] * m[15]
            + m[4] * m[3]  * m[13] + m[12] * m[1] * m[7]  - m[12] * m[3] * m[5];
    inv[14] = -m[0] * m[5] * m[14] + m[0] * m[6]  * m[13] + m[4] * m[1] * m[14]
            - m[4] * m[2]  * m[13] - m[12] * m[1] * m[6]  + m[12] * m[2] * m[5];

    inv[3] = -m[1] * m[6]  * m[11] + m[1] * m[7]  * m[10] + m[5] * m[2] * m[11]
            - m[5] * m[3]  * m[10] - m[9] * m[2]  * m[7]  + m[9] * m[3] * m[6];
    inv[7] =  m[0] * m[6]  * m[11] - m[0] * m[7]  * m[10] - m[4] * m[2] * m[11]
            + m[4] * m[3]  * m[10] + m[8] * m[2]  * m[7]  - m[8] * m[3] * m[6];
    inv[11] = -m[0] * m[5] * m[11] + m[0] * m[7]  * m[9]  + m[4] * m[1] * m[11]
            - m[4] * m[3]  * m[9]  - m[8] * m[1]  * m[7]  + m[8] * m[3] * m[5];
    inv[15] = m[0] * m[5]  * m[10] - m[0] * m[6]  * m[9]  - m[4] * m[1] * m[10]
            + m[4] * m[2]  * m[9]  + m[8] * m[1]  * m[6]  - m[8] * m[2] * m[5];

    const float det = m[0] * inv[0] + m[1] * inv[4] + m[2] * inv[8] + m[3] * inv[12];
    if (!std::isfinite(det) || std::fabs(det) < 1.0e-20f)
    {
        if (out)
            *out = IdentityMat4();
        return false;
    }
    const float invDet = 1.0f / det;
    if (out)
    {
        for (int i = 0; i < 16; ++i)
            out->m[i] = inv[i] * invDet;
    }
    return true;
}

bool IsFiniteAffineMat4(const float m[16])
{
    for (int i = 0; i < 16; ++i)
    {
        if (!std::isfinite(m[i]))
            return false;
    }
    if (std::fabs(m[3]) > 1.0e-3f || std::fabs(m[7]) > 1.0e-3f || std::fabs(m[11]) > 1.0e-3f ||
        std::fabs(m[15] - 1.0f) > 1.0e-2f)
    {
        return false;
    }
    const float det3 = m[0] * (m[5] * m[10] - m[6] * m[9]) -
                       m[1] * (m[4] * m[10] - m[6] * m[8]) +
                       m[2] * (m[4] * m[9]  - m[5] * m[8]);
    return std::isfinite(det3) && std::fabs(det3) > 1.0e-4f;
}

// Row-vector X rotation: [0, +1, 0] * MakeRotX(+rad) = [0, cos, +sin] (+Y pitches forward toward +Z).
// Row-vector Y rotation: [0, 0, +1] * MakeRotY(+rad) = [+sin, 0, cos] (+Z yaws right toward +X).
// Row-vector Z rotation: [+1, 0, 0] * MakeRotZ(+rad) = [cos, +sin, 0], [0, +1, 0] * MakeRotZ(+rad) = [-sin, cos, 0].
// Extracts TRUE parentIndex (+0xE8) and TRUE boneNameCrc (+0xF4) directly from a raw Skel_Z body buffer.
bool ExtractRawSkelBoneMetadata(const uint8_t* body, size_t size,
                                std::vector<int32_t>* outTrueParents,
                                std::vector<uint32_t>* outTrueBoneCrcs)
{
    if (!body || size < 24u || !outTrueParents || !outTrueBoneCrcs)
        return false;
    const uint32_t boneCount = ReadLe32(body + 20u);
    if (boneCount > 1024u || 24u + static_cast<size_t>(boneCount) * 248u > size)
        return false;
    outTrueParents->resize(boneCount, -1);
    outTrueBoneCrcs->resize(boneCount, 0u);
    for (uint32_t b = 0u; b < boneCount; ++b)
    {
        const uint8_t* bp = body + 24u + static_cast<size_t>(b) * 248u;
        (*outTrueParents)[b]  = ReadLeI32(bp + 0xE8u);
        (*outTrueBoneCrcs)[b] = ReadLe32(bp + 0xF4u);
    }
    return true;
}

bool DecodeRecordBodyFromFile(const StreamArchiveFile& file, uint64_t bodyOffset,
                              uint32_t unpackedSize, uint32_t compressedSize,
                              std::vector<uint8_t>* outBody)
{
    if (!outBody)
        return false;
    outBody->clear();
    if (unpackedSize == 0u && compressedSize == 0u)
        return true;
    if (compressedSize != 0u)
    {
        std::vector<uint8_t> packed(compressedSize);
        if (!file.ReadAt(bodyOffset, packed.data(), compressedSize))
            return false;
        outBody->resize(unpackedSize);
        return DpcDecodeRS(packed.data(), compressedSize, outBody->data(), unpackedSize);
    }
    outBody->resize(unpackedSize);
    return file.ReadAt(bodyOffset, outBody->data(), unpackedSize);
}

bool ParseSimpleNameCrc(const uint8_t* hdr, size_t size, bool legacy07, uint32_t* outCrc)
{
    if (!hdr || !outCrc)
        return false;
    if (!legacy07)
    {
        if (size < 4u)
            return false;
        *outCrc = ReadLe32(hdr);
        return true;
    }
    if (size < 8u)
        return false;
    const uint32_t depCount = ReadLe32(hdr);
    const size_t need = 4u + static_cast<size_t>(depCount) * 8u + 4u;
    if (size < need)
        return false;
    *outCrc = ReadLe32(hdr + 4u + static_cast<size_t>(depCount) * 8u);
    return true;
}

void ExpandBounds3(Vec3f* bmin, Vec3f* bmax, bool* hasBounds, const Vec3f& p)
{
    if (!std::isfinite(p.x) || !std::isfinite(p.y) || !std::isfinite(p.z))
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

// Unpacks & rotates a D3DCOLOR normal/tangent vector (bytes [B, G, R, A] -> xyz = (R, G, B)/127.5 - 1) by R3x3.
uint32_t RotatePackedD3dNormal(uint32_t packedD3dColor, const Mat4& rotMat, bool preserveZero)
{
    uint8_t bytes[4];
    std::memcpy(bytes, &packedD3dColor, 4u);
    if (preserveZero && bytes[0] == 0u && bytes[1] == 0u && bytes[2] == 0u)
        return packedD3dColor;

    const Vec3f nLocal = {
        (static_cast<float>(bytes[2]) * (1.0f / 127.5f)) - 1.0f,
        (static_cast<float>(bytes[1]) * (1.0f / 127.5f)) - 1.0f,
        (static_cast<float>(bytes[0]) * (1.0f / 127.5f)) - 1.0f,
    };
    const Vec3f nWorld = Normalize3(TransformDir3x3(nLocal, rotMat), {0.0f, 1.0f, 0.0f});
    auto toByte = [](float c) -> uint8_t {
        const float f = ClampF(c * 0.5f + 0.5f, 0.0f, 1.0f) * 255.0f + 0.5f;
        return static_cast<uint8_t>(f > 255.0f ? 255.0f : f);
    };
    bytes[2] = toByte(nWorld.x);
    bytes[1] = toByte(nWorld.y);
    bytes[0] = toByte(nWorld.z);
    uint32_t out = 0u;
    std::memcpy(&out, bytes, 4u);
    return out;
}

bool ContainsAsciiCaseInsensitive(const std::string& hay, const char* needle)
{
    if (!needle || !needle[0])
        return false;
    const size_t nlen = std::strlen(needle);
    if (hay.size() < nlen)
        return false;
    for (size_t i = 0u; i + nlen <= hay.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0u; j < nlen; ++j)
        {
            char a = hay[i + j];
            char b = needle[j];
            if (a >= 'a' && a <= 'z') a = static_cast<char>(a - 'a' + 'A');
            if (b >= 'a' && b <= 'z') b = static_cast<char>(b - 'a' + 'A');
            if (a != b)
            {
                match = false;
                break;
            }
        }
        if (match)
            return true;
    }
    return false;
}

uint32_t BuildLodVariantNameCrc(const std::string& partName, uint8_t lodNum)
{
    if (partName.empty())
        return 0u;
    if (partName.size() > 5u)
    {
        char tail[6] = {};
        for (size_t k = 0u; k < 5u; ++k)
        {
            char c = partName[partName.size() - 5u + k];
            if (c >= 'a' && c <= 'z')
                c = static_cast<char>(c - 'a' + 'A');
            tail[k] = c;
        }
        if (tail[0] == '_' && tail[1] == 'L' && tail[2] == 'O' && tail[3] == 'D' &&
            tail[4] >= '1' && tail[4] <= '4')
        {
            const std::string stripped = partName.substr(0u, partName.size() - 5u);
            return DpcNameId(stripped.c_str());
        }
    }
    char suffix[8];
    std::snprintf(suffix, sizeof(suffix), "_LOD%u", static_cast<unsigned>(lodNum));
    const std::string extended = partName + suffix;
    return DpcNameId(extended.c_str());
}

VehicleJointRef ParseJointRef(const std::string& text, uint8_t lod)
{
    VehicleJointRef ref;
    const size_t plus = text.find('+');
    const std::string name = text.substr(0u, plus);
    if (name.empty())
        return ref;
    ref.nameCrc = DpcNameId(name.c_str());
    ref.altNameCrc = BuildLodVariantNameCrc(name, lod);
    if (plus != std::string::npos && plus + 1u < text.size())
        ref.pointCrc = DpcNameId(text.c_str() + plus + 1u);
    return ref;
}

// Parses the part commands (VehicleBoneCommand) of a vehicle skeleton bone's UserDefine_Z text.
void ParseVehicleBoneUserDefineRules(uint16_t boneIndex,
                                     const std::string& text,
                                     std::vector<CategoryBonePartRule>* outRules,
                                     std::vector<VehicleLooseRule>* outLoose)
{
    if (!outRules || text.empty())
        return;

    static const struct
    {
        const char* name;
        VehicleBoneCommand command;
    } kCommands[] = {
        {"V:WHEEL", VehicleBoneCommand::Wheel},   {"V:LINK", VehicleBoneCommand::Link},
        {"V:LINKB", VehicleBoneCommand::LinkB},   {"V:LINKR", VehicleBoneCommand::LinkR},
        {"V:LINKM", VehicleBoneCommand::LinkM},   {"V:LINKMM", VehicleBoneCommand::LinkMM},
        {"V:LINKWHEEL", VehicleBoneCommand::LinkWheel},
    };

    size_t i = 0u;
    while (i < text.size())
    {
        size_t eol = i;
        while (eol < text.size() && text[eol] != '\r' && text[eol] != '\n')
            ++eol;
        const std::string line = text.substr(i, eol - i);
        i = eol;
        while (i < text.size() && (text[i] == '\r' || text[i] == '\n'))
            ++i;

        const size_t start = line.find("V:");
        if (start == std::string::npos || line.find("LIGHT:") != std::string::npos)
            continue;
        VehicleLooseRule loose;
        if (ParseVehicleLooseRule(line, &loose))
            outLoose->push_back(loose);
        size_t end = start;
        while (end < line.size() && line[end] != ' ' && line[end] != '\t' && line[end] != '"')
            ++end;
        const std::string word = line.substr(start, end - start);
        bool known = false;
        CategoryBonePartRule rule;
        rule.boneIndex = boneIndex;
        for (const auto& c : kCommands)
        {
            if (word == c.name)
            {
                rule.command = c.command;
                known = true;
            }
        }
        if (!known)
            continue;

        std::vector<std::string> quoted;
        size_t p = 0u;
        while (p < line.size())
        {
            const size_t q1 = line.find('"', p);
            if (q1 == std::string::npos)
                break;
            const size_t q2 = line.find('"', q1 + 1u);
            if (q2 == std::string::npos)
                break;
            quoted.push_back(line.substr(q1 + 1u, q2 - q1 - 1u));
            p = q2 + 1u;
        }

        std::string partName;
        std::string joint;
        std::string joint2;
        if (rule.command == VehicleBoneCommand::Wheel)
        {
            if (!quoted.empty())
                partName = quoted[0];
        }
        else
        {
            if (!quoted.empty())
                joint = quoted[0];
            if (rule.command != VehicleBoneCommand::LinkWheel && quoted.size() >= 2u)
                partName = quoted[1];
            if (quoted.size() >= 3u)
                joint2 = quoted[2];
        }
        if (partName.empty() && rule.command != VehicleBoneCommand::LinkWheel)
            continue;

        rule.aimAboutZ = line.find("AxeZ") != std::string::npos;
        rule.isWheel = rule.command == VehicleBoneCommand::Wheel;
        rule.looseNumber = ParseVehicleLooseNumber(line);
        rule.partNameCrc = partName.empty() ? 0u : DpcNameId(partName.c_str());

        const auto addForLod = [&](uint8_t lod) {
            CategoryBonePartRule r = rule;
            r.lodNumber = lod;
            r.altPartNameCrc = BuildLodVariantNameCrc(partName, lod);
            r.joint = ParseJointRef(joint, lod);
            r.joint2 = ParseJointRef(joint2, lod);
            outRules->push_back(r);
        };
        // The level stands after the quoted names, whose own text also contains "LODn".
        const std::string tail = line.substr(p);
        bool matchedAnyLod = false;
        for (uint8_t lod = 1u; lod <= 4u; ++lod)
        {
            char tok[8];
            std::snprintf(tok, sizeof(tok), "LOD%u", static_cast<unsigned>(lod));
            if (tail.find(tok) != std::string::npos)
            {
                addForLod(lod);
                matchedAnyLod = true;
            }
        }
        if (!matchedAnyLod)
            addForLod(1u);
    }
}

// Name of a driver paint: "LIVERY_<livery>_<slot><variant>", or the placeholder "LIVERY_XX_..." for livery 0.
uint32_t LiveryNameCrc(uint32_t livery, const char* slot, uint32_t variant)
{
    char text[64];
    char number[12] = "";
    if (variant != 0u)
        std::snprintf(number, sizeof(number), "%u", static_cast<unsigned>(variant));
    if (livery != 0u)
        std::snprintf(text, sizeof(text), "LIVERY_%02u_%s%s", static_cast<unsigned>(livery), slot, number);
    else
        std::snprintf(text, sizeof(text), "LIVERY_XX_%s%s", slot, number);
    return DpcNameId(text);
}

// Static handle table for live SharedEnvCubemap instances (works on both host & __vita__).
constexpr size_t kMaxLiveEnvCubemaps = 8u;
SharedEnvCubemap* g_liveEnvCubemaps[kMaxLiveEnvCubemaps] = {};

void RegisterLiveEnvCubemap(SharedEnvCubemap* cube)
{
    if (!cube)
        return;
    for (size_t i = 0u; i < kMaxLiveEnvCubemaps; ++i)
    {
        if (g_liveEnvCubemaps[i] == cube)
            return;
    }
    for (size_t i = 0u; i < kMaxLiveEnvCubemaps; ++i)
    {
        if (!g_liveEnvCubemaps[i])
        {
            g_liveEnvCubemaps[i] = cube;
            return;
        }
    }
}

void UnregisterLiveEnvCubemap(SharedEnvCubemap* cube)
{
    if (!cube)
        return;
    for (size_t i = 0u; i < kMaxLiveEnvCubemaps; ++i)
    {
        if (g_liveEnvCubemaps[i] == cube)
            g_liveEnvCubemaps[i] = nullptr;
    }
}

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. Pilot Posture, Outfit Slot Classification & Rig Builder
// ---------------------------------------------------------------------------------------------------------

DriverClass DriverClassOf(const std::string& animSet)
{
    static const struct { const char* name; DriverClass cls; } kSets[] = {
        {"BUGGY", DriverClass::Buggy},       {"BUGGY_ROAD", DriverClass::BuggyRoad},
        {"MBIKE", DriverClass::Bike},        {"MBIKE_SPORT", DriverClass::BikeSport},
        {"MBIKE_CHOPPER", DriverClass::BikeChopper}, {"MBIKE_TRAIL", DriverClass::BikeTrail},
        {"MUSCLE", DriverClass::Muscle},     {"QUAD", DriverClass::Quad},
        {"QUAD_TRAIL", DriverClass::QuadTrail}, {"SUV", DriverClass::Suv},
        {"TRUCK", DriverClass::Truck},       {"BIKE", DriverClass::Bike}, // archive name of vehicles without a table row
    };
    for (const auto& s : kSets)
        if (animSet == s.name)
            return s.cls;
    return DriverClass::None;
}

void ResolvePilotSectionBonePalette21(const PilotRig& rig,
                                      uint32_t localMeshIndex,
                                      uint32_t groupIndex,
                                      const Mat4* skinMatrices,
                                      uint32_t skinMatrixCount,
                                      Mat4 outPalette21[kMaxVehicleBonePalette])
{
    if (!outPalette21)
        return;
    const Mat4 ident = IdentityMat4();
    if (!skinMatrices || skinMatrixCount == 0u)
    {
        for (uint32_t k = 0u; k < kMaxVehicleBonePalette; ++k)
            outPalette21[k] = ident;
        return;
    }

    const PilotSectionPaletteMap* found = nullptr;
    for (size_t i = 0u; i < rig.sectionPalettes.size(); ++i)
    {
        if (rig.sectionPalettes[i].localMeshIndex == localMeshIndex &&
            rig.sectionPalettes[i].groupIndex == groupIndex)
        {
            found = &rig.sectionPalettes[i];
            break;
        }
    }

    for (uint32_t k = 0u; k < kMaxVehicleBonePalette; ++k)
    {
        int32_t boneIdx = found ? found->slotToBone[k] : static_cast<int32_t>(k);
        if (boneIdx < 0 || static_cast<uint32_t>(boneIdx) >= skinMatrixCount)
            boneIdx = (skinMatrixCount > 1u) ? 1 : 0;
        outPalette21[k] = skinMatrices[static_cast<uint32_t>(boneIdx)];
    }
}

Mat4 BuildPilotWorldMatrix(const VehicleModel& vehModel, const VehicleState& vehState)
{
    Mat4 seat = IdentityMat4();
    const Vec3f& p = vehModel.rig.driver.seat;
    seat.m[12] = p.x;
    seat.m[13] = p.y;
    seat.m[14] = p.z;
    return MultiplyMat4(seat, BuildVehicleChassisWorldMatrix(vehModel, vehState));
}

PilotMotionInput ReadPilotInput(const VehicleState& state, const VehicleSpecEntry* spec, float wetness, PilotRace race,
                                bool player, PilotMotion* motion, float dt)
{
    const RetailVehicleDynamics& d = state.retail;
    PilotMotionInput in;
    in.dt = dt;
    in.race = race;
    in.player = player;
    const Vec3f& v = state.velocity;
    in.speed = std::sqrt(v.x * v.x + v.y * v.y + v.z * v.z);
    in.climbSpeed = v.y;
    in.sideSpeed = v.x * state.left.x + v.y * state.left.y + v.z * state.left.z;
    in.reversing = state.reversing;
    const size_t kTopSpeed = 619u; // VehiclePP
    in.topSpeedKmh = spec && spec->retailParams.size() > kTopSpeed ? spec->retailParams[kTopSpeed] : 0.0f;
    if (!d.ready)
        return in;

    if ((player || d.following) && !d.wrecked && !d.flooded)
    {
        in.steer = state.controls.steer;
        in.lean = state.controls.lean;
    }
    in.pedal = state.controls.throttle > 0.0f || state.controls.brake > 0.0f;
    in.airTime = d.airTime;
    in.wheelContact = false;
    int rear = 0, sliding = 0;
    for (int w = 0; w < d.wheelCount; ++w)
    {
        const RetailWheelState& wheel = d.wheels[w];
        in.wheelContact = in.wheelContact || wheel.compression > 0.0f;
        if (w % 2 != 0)
        {
            ++rear;
            sliding += wheel.compression > 0.0f && wheel.demand > wheel.capacity ? 1 : 0;
        }
        if (IsRiderClass(motion->cls))
            in.roughness += MixRetailSurface(wheel.weights, wetness).bumpAmplitude / static_cast<float>(d.wheelCount);
    }
    in.rearSliding = rear > 0 && sliding == rear;
    if (d.hitSlide != motion->seenHit) // The strongest hit since the sound asked for it
    {
        const Vec3f hit = {d.hitVector[0], d.hitVector[1], d.hitVector[2]};
        const float side = hit.x * state.left.x + hit.y * state.left.y + hit.z * state.left.z;
        const float along = hit.x * state.forward.x + hit.y * state.forward.y + hit.z * state.forward.z;
        in.hitSpeed = std::sqrt(side * side + along * along);
        motion->seenHit = d.hitSlide;
    }
    return in;
}

bool EvalPilotSkin(const PilotRig& rig, const VehicleModel& vehModel, const VehicleState& vehState,
                   PilotMotion* motion, Mat4* outSkin)
{
    if (!rig.clips || !motion || !outSkin || vehModel.rig.driver.driverClass == DriverClass::None)
        return false;
    if (motion->cls != vehModel.rig.driver.driverClass)
        ResetPilotMotion(motion, vehModel.rig.driver.driverClass);
    std::vector<VehiclePartPose> parts(vehModel.rig.parts.size()); // Not static: a worker may compute another driver
    EvalVehicleRig(vehModel.rig, MakeDrawnRigInput(vehModel, vehState), parts.data());
    PilotPoseInput in;
    PilotLayer layers[3];
    in.layers = layers;
    in.layerCount = PilotLayers(*motion, *rig.clips, layers);
    PilotChest chest;
    if (!motion->chestFree)
    {
        chest.upright = motion->levelChest;
        chest.share = IsBikeClass(motion->cls) ? 0.5f : 1.0f;
        // Upright against the body as drawn (0x005D5800)
        chest.up[0] = vehState.drawn.ready ? vehState.drawn.left[1] : vehState.left.y;
        chest.up[1] = vehState.drawn.ready ? vehState.drawn.up[1] : vehState.up.y;
        chest.follow = motion->chestKnown ? 1.0f - std::pow(motion->chestRate, -motion->chestDt * 30.303f) : 1.0f;
        chest.memory = motion->chest;
        in.chest = &chest;
    }
    in.partPoses = parts.data();
    if (!EvalPilotPose(rig.skeleton, vehModel.rig.driver, in, outSkin))
        return false;
    if (in.chest)
        motion->chestKnown = true;
    motion->chestDt = 0.0f;
    for (size_t b = 0u; b < rig.skeleton.bones.size(); ++b)
        outSkin[b] = MultiplyAffine(rig.skeleton.bones[b].inverseRest, outSkin[b]);
    return true;
}

void PilotSkinSet::Add(const PilotRig& rig, const VehicleModel& model, const VehicleState& state, PilotMotion* motion)
{
    if (m_count == m_entries.size())
        m_entries.emplace_back();
    Entry& e = m_entries[m_count++];
    e.rig = &rig;
    e.model = &model;
    e.state = &state;
    e.motion = motion;
    e.skin.resize(rig.boneCount());
    e.posed = false;
    __atomic_store_n(&e.stage, static_cast<uint32_t>(kOpen), __ATOMIC_RELEASE);
}

bool PilotSkinSet::Compute(Entry* e)
{
    uint32_t open = kOpen;
    if (!__atomic_compare_exchange_n(&e->stage, &open, static_cast<uint32_t>(kTaken), false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
        return false;
    e->posed = !e->skin.empty() && EvalPilotSkin(*e->rig, *e->model, *e->state, e->motion, e->skin.data());
    __atomic_store_n(&e->stage, static_cast<uint32_t>(kDone), __ATOMIC_RELEASE);
    return true;
}

void PilotSkinSet::Run()
{
    for (size_t i = 0u; i < m_count; ++i)
        Compute(&m_entries[i]);
}

bool PilotSkinSet::Get(const PilotMotion* motion, const Mat4** outSkin)
{
    for (size_t i = 0u; i < m_count; ++i)
    {
        Entry& e = m_entries[i];
        if (e.motion != motion)
            continue;
        if (!Compute(&e))
            while (__atomic_load_n(&e.stage, __ATOMIC_ACQUIRE) != kDone)
#ifdef __vita__
                sceKernelDelayThread(50);
#else
                std::this_thread::yield();
#endif
        *outSkin = e.posed ? e.skin.data() : nullptr;
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------------------------------------
// 1c. PilotArchiveStreamer (DATAS/PILOT.DPC StreamIndex_Z O(1) Modular Outfit Streamer)
// ---------------------------------------------------------------------------------------------------------

PilotArchiveStreamer::~PilotArchiveStreamer()
{
    Close();
}

void PilotArchiveStreamer::Close()
{
    isOpen_ = false;
    file_.Close();
    streamIndex_ = StreamIndexTable();
    sharedCat_ = nullptr;
    pilotLod_ = DpcLod();
    for (int i = 0; i < 3; ++i)
    {
        lodSkins_[i] = DpcSkin();
        hasLodSkin_[i] = false;
    }
    pilotSkel_ = DpcSkel();
    skelTrueParents_.clear();
    skelTrueBoneCrcs_.clear();
    meshHeaders_.clear();
    materials_.clear();
    materialNameToLink_.clear();
    materialAnims_.clear();
    liveries_.clear();
    clips_.reset();
    bitmapStubs_.clear();
    bindings_.clear();
    legsBindingIndices_.clear();
    torsoBindingIndices_.clear();
    helmetBindingIndices_.clear();
}

bool PilotArchiveStreamer::Open(const char* pilotDpcPath, const SharedArchiveCatalog* sharedCat)
{
    Close();
    if (!pilotDpcPath || !pilotDpcPath[0])
        return false;

    if (!file_.Open(pilotDpcPath))
        return false;
    if (!LoadStreamIndexFromOpenFile(file_, &streamIndex_) || !streamIndex_.valid())
    {
        Close();
        return false;
    }
    sharedCat_ = sharedCat;
    clips_ = std::make_shared<PilotClipSet>();

    const bool leg = streamIndex_.header.isLegacy07;
    std::unordered_map<uint32_t, DpcSkin> residentSkins;
    std::unordered_map<uint32_t, DpcLod> residentLods;
    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> bodyBuf;

    for (size_t bi = 0u; bi < streamIndex_.header.blocks.size(); ++bi)
    {
        const StreamBlockHeaderInfo& blk = streamIndex_.header.blocks[bi];
        if (blk.dataBytes == 0u || blk.objectCount == 0u)
            continue;
        blockBuf.resize(blk.dataBytes);
        if (!file_.ReadAt(blk.fileOffset, blockBuf.data(), blk.dataBytes))
        {
            Close();
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < blk.objectCount; ++oi)
        {
            if (pos + kDpcRecHdrBytes > blockBuf.size())
                break;
            const uint8_t* rec = blockBuf.data() + pos;
            const uint32_t dataSize   = ReadLe32(rec + 0x00u);
            const uint32_t headerSize = ReadLe32(rec + 0x04u);
            const uint32_t unpSize    = ReadLe32(rec + 0x08u);
            const uint32_t cmpSize    = ReadLe32(rec + 0x0Cu);
            const uint32_t classCrc   = ReadLe32(rec + 0x10u);
            const uint32_t linkId     = ReadLe32(rec + 0x14u);
            if (dataSize > blockBuf.size() - pos - kDpcRecHdrBytes || headerSize > dataSize)
                break;
            const uint8_t* hdrPtr = rec + kDpcRecHdrBytes;
            const uint8_t* rawBodyPtr = hdrPtr + headerSize;
            const uint64_t bodyFileOff = blk.fileOffset + pos + kDpcRecHdrBytes + headerSize;
            pos += kDpcRecHdrBytes + static_cast<size_t>(dataSize);

            auto decodeInlineBody = [&]() -> bool {
                bodyBuf.clear();
                if (unpSize == 0u && cmpSize == 0u)
                    return false;
                if (cmpSize != 0u)
                {
                    bodyBuf.resize(unpSize);
                    return DpcDecodeRS(rawBodyPtr, cmpSize, bodyBuf.data(), unpSize);
                }
                bodyBuf.assign(rawBodyPtr, rawBodyPtr + unpSize);
                return true;
            };

            if (classCrc == kClassCrcLodZ)
            {
                DpcLod lod;
                lod.linkId = linkId;
                size_t consumed = 0u;
                if (headerSize > 0u)
                    ParseObjectHeaderPayload(hdrPtr, headerSize, &lod.header, &consumed, leg);
                if (decodeInlineBody() && ParseLodPayload(bodyBuf.data(), bodyBuf.size(), &lod))
                    residentLods[linkId] = lod;
            }
            else if (classCrc == kClassCrcSkinZ)
            {
                DpcSkin skin;
                skin.linkId = linkId;
                size_t consumed = 0u;
                if (headerSize > 0u)
                    ParseObjectHeaderPayload(hdrPtr, headerSize, &skin.header, &consumed, leg);
                if (decodeInlineBody() && ParseSkinPcPayload(bodyBuf.data(), bodyBuf.size(), &skin, leg))
                    residentSkins[linkId] = skin;
            }
            else if (classCrc == kClassCrcSkelZ)
            {
                DpcSkel sk;
                sk.linkId = linkId;
                ParseSimpleNameCrc(hdrPtr, headerSize, leg, &sk.nameCrc);
                if (decodeInlineBody() && ParseSkelPayload(bodyBuf.data(), bodyBuf.size(), &sk))
                {
                    if (sk.bones.size() > pilotSkel_.bones.size() || linkId == kPilotSkelLinkId)
                    {
                        pilotSkel_ = sk;
                        ExtractRawSkelBoneMetadata(bodyBuf.data(), bodyBuf.size(),
                                                   &skelTrueParents_, &skelTrueBoneCrcs_);
                    }
                }
            }
            else if (classCrc == kClassCrcMeshZ)
            {
                DpcMesh mh;
                mh.linkId = linkId;
                if (headerSize > 0u && ParseMeshHeaderPayload(hdrPtr, headerSize, &mh, leg))
                    meshHeaders_[linkId] = mh.header;
            }
            else if (classCrc == kClassCrcMaterialZ)
            {
                DpcMaterial mat;
                mat.linkId = linkId;
                ParseSimpleNameCrc(hdrPtr, headerSize, leg, &mat.nameCrc);
                if (decodeInlineBody() && ParseMaterialPayload(bodyBuf.data(), bodyBuf.size(), &mat, leg))
                {
                    materials_[linkId] = mat;
                    if (mat.nameCrc != 0u)
                        materialNameToLink_[mat.nameCrc] = linkId;
                }
            }
            else if (classCrc == kClassCrcMaterialAnimZ)
            {
                MaterialAnimLink ma;
                ma.animLinkId = linkId;
                if (decodeInlineBody() && ParseMaterialAnimPayload(bodyBuf.data(), bodyBuf.size(), &ma) && ma.matLinkId != 0u)
                {
                    materialAnims_[linkId] = ma.matLinkId;
                    uint32_t name = 0u;
                    if (ParseSimpleNameCrc(hdrPtr, headerSize, leg, &name))
                        liveries_[name] = ma.matLinkId;
                }
            }
            else if (classCrc == kClassCrcAnimationZ)
            {
                uint32_t name = 0u;
                PilotClip* clip = ParseSimpleNameCrc(hdrPtr, headerSize, leg, &name) ? clips_->Add(name) : nullptr;
                if (clip && (!decodeInlineBody() || !ParsePilotClip(bodyBuf.data(), bodyBuf.size(), clip)))
                    *clip = PilotClip();
            }
            else if (classCrc == kClassCrcBitmapZ)
            {
                BitmapStub stub;
                stub.header.linkId = linkId;
                if (headerSize > 0u && ParseBitmapHeaderPayload(hdrPtr, headerSize, &stub.header, leg))
                {
                    if (unpSize > 0u || cmpSize > 0u)
                    {
                        stub.hasInlineBody = true;
                        stub.inlineBodyOff = bodyFileOff;
                        stub.inlineUnpSize = unpSize;
                        stub.inlineCmpSize = cmpSize;
                    }
                    bitmapStubs_[linkId] = stub;
                }
            }
        }
    }

    // Locate IT_PILOT_SKIN Lod_Z (nameCrc == 0x3E43A9C9 / linkId == 0x9A9C3E61).
    bool foundLod = false;
    for (const auto& kv : residentLods)
    {
        if (kv.first == kPilotSkinLodLinkId || kv.second.header.nameCrc == kPilotSkinNameCrc)
        {
            pilotLod_ = kv.second;
            foundLod = true;
            break;
        }
    }
    if (!foundLod)
    {
        for (const auto& kv : residentLods)
        {
            if (!kv.second.partLinkIds.empty())
            {
                pilotLod_ = kv.second;
                foundLod = true;
                break;
            }
        }
    }
    if (!foundLod || pilotSkel_.bones.empty())
    {
        Close();
        return false;
    }

    // Bind LOD0, LOD1, LOD2 Skin_Z parts.
    for (size_t pi = 0u; pi < pilotLod_.partLinkIds.size() && pi < 3u; ++pi)
    {
        const auto sit = residentSkins.find(pilotLod_.partLinkIds[pi]);
        if (sit != residentSkins.end() && !sit->second.bindings.empty())
        {
            lodSkins_[pi] = sit->second;
            hasLodSkin_[pi] = true;
        }
    }
    // Fill any absent LOD tier from the nearest available tier.
    for (int t = 0; t < 3; ++t)
    {
        if (!hasLodSkin_[t])
        {
            for (int alt = 0; alt < 3; ++alt)
            {
                if (hasLodSkin_[alt])
                {
                    lodSkins_[t] = lodSkins_[alt];
                    hasLodSkin_[t] = true;
                    break;
                }
            }
        }
    }
    if (!hasLodSkin_[0])
    {
        Close();
        return false;
    }

    // Sort the outfit meshes into slots by the names of their painted materials: variant n of a slot is "<slot><n + 1>".
    const size_t bindCount = lodSkins_[0].bindings.size();
    bindings_.resize(bindCount);
    for (size_t bi = 0u; bi < bindCount; ++bi)
    {
        bindings_[bi].bindingIndex = static_cast<uint32_t>(bi);
        for (int t = 0; t < 3; ++t)
        {
            if (bi < lodSkins_[t].bindings.size())
                bindings_[bi].meshLinkIdsByLod[t] = lodSkins_[t].bindings[bi].meshLinkId;
        }
    }
    const struct { PilotOutfitPartKind kind; const char* slot; std::vector<uint32_t>* out; } slots[3] = {
        {PilotOutfitPartKind::Legs, "LEGS", &legsBindingIndices_},
        {PilotOutfitPartKind::TorsoArms, "CHEST", &torsoBindingIndices_},
        {PilotOutfitPartKind::Helmet, "HEAD", &helmetBindingIndices_},
    };
    for (const auto& slot : slots)
    {
        for (uint32_t n = 1u; n <= bindCount; ++n)
        {
            const uint32_t name = LiveryNameCrc(0u, slot.slot, n);
            for (PilotOutfitBindingInfo& info : bindings_)
            {
                bool match = false;
                for (const DpcSkinSection& sec : lodSkins_[0].bindings[info.bindingIndex].sections)
                    match = match || sec.skelMaterialIndex == name;
                if (match && info.partKind == PilotOutfitPartKind::Unknown)
                {
                    info.partKind = slot.kind;
                    slot.out->push_back(info.bindingIndex);
                }
            }
        }
    }

    if (legsBindingIndices_.empty() || torsoBindingIndices_.empty() || helmetBindingIndices_.empty())
    {
        Close();
        return false;
    }

    // Propagate exact boneNameCrcs onto pilotSkel_ so DpcScene copies carry them too.
    for (size_t b = 0u; b < pilotSkel_.bones.size() && b < skelTrueBoneCrcs_.size(); ++b)
    {
        if (skelTrueBoneCrcs_[b] != 0u)
            pilotSkel_.bones[b].nameCrc = skelTrueBoneCrcs_[b];
    }

    isOpen_ = true;
    return true;
}

uint32_t PilotArchiveStreamer::variantCount(PilotOutfitPartKind kind) const
{
    switch (kind)
    {
    case PilotOutfitPartKind::Legs:      return static_cast<uint32_t>(legsBindingIndices_.size());
    case PilotOutfitPartKind::TorsoArms: return static_cast<uint32_t>(torsoBindingIndices_.size());
    case PilotOutfitPartKind::Helmet:    return static_cast<uint32_t>(helmetBindingIndices_.size());
    default:                             return 0u;
    }
}

size_t PilotArchiveStreamer::estimatedIndexMemoryBytes() const
{
    size_t bytes = sizeof(*this) + streamIndex_.EstimatedMemoryBytes();
    bytes += pilotSkel_.bones.size() * sizeof(DpcSkelBone);
    bytes += meshHeaders_.size() * (sizeof(uint32_t) + sizeof(DpcObjectHeader) + 16u);
    bytes += materials_.size() * (sizeof(uint32_t) + sizeof(DpcMaterial) + 16u);
    bytes += bitmapStubs_.size() * (sizeof(uint32_t) + sizeof(BitmapStub) + 16u);
    bytes += bindings_.size() * sizeof(PilotOutfitBindingInfo);
    return bytes;
}

bool PilotArchiveStreamer::FetchPilotMesh(uint32_t meshLinkId, DpcMesh* outMesh) const
{
    if (!outMesh || meshLinkId == 0u)
        return false;
    *outMesh = DpcMesh();
    outMesh->linkId = meshLinkId;

    const auto hit = meshHeaders_.find(meshLinkId);
    if (hit != meshHeaders_.end())
        outMesh->header = hit->second;

    uint32_t cls = 0u;
    std::vector<uint8_t> recHdr;
    std::vector<uint8_t> recBody;
    if (!ReadStreamedObjectRecord(file_, streamIndex_, meshLinkId, &cls, &recHdr, &recBody) ||
        cls != kClassCrcMeshZ || recBody.empty())
    {
        return false;
    }
    if (!outMesh->header.valid && !recHdr.empty())
        ParseMeshHeaderPayload(recHdr.data(), recHdr.size(), outMesh, streamIndex_.header.isLegacy07);

    const bool ok = ParseMeshPcPayload(recBody.data(), recBody.size(), outMesh->header.objectFlags,
                              outMesh, streamIndex_.header.isLegacy07);
    outMesh->collisionFaces = {}; // Vehicles collide as boxes
    outMesh->collisionPoints = {};
    return ok;
}

namespace
{

// Brings the measures of `bmp`, which has `size` bytes of pixels, down to `maxDim` and returns how many of them go at the front.
size_t TrimBitmapHeader(DpcBitmap* bmp, size_t size, uint32_t maxDim)
{
    if (maxDim == 0u || size == 0u || bmp->kind != bitmap::kKind2D || bmp->formatCode == bitmap::kFormatDds)
        return 0u;
    if (bmp->width <= 0 || bmp->height <= 0)
        return 0u;

    const TextureFormatRow* fmt = FindTextureFormat(bmp->formatCode);
    if (!fmt || fmt->gxmFormat == kNoGxmFormat)
        return 0u;

    const uint32_t srcBpp = (bmp->formatCode == bitmap::kFormatX8R8G8B8) ? 3u : 0u;
    const size_t whole = size;

    while ((static_cast<uint32_t>(bmp->width) > maxDim || static_cast<uint32_t>(bmp->height) > maxDim) &&
           bmp->mipsMinusOne > 0u && bmp->width >= 8 && bmp->height >= 8)
    {
        const uint32_t w = static_cast<uint32_t>(bmp->width);
        const uint32_t h = static_cast<uint32_t>(bmp->height);
        const uint32_t mip0Bytes = bitmap::LevelBytes(*fmt, w, h, srcBpp);
        if (mip0Bytes == 0u || mip0Bytes >= size)
            break;

        const uint32_t remMips = static_cast<uint32_t>(bmp->mipsMinusOne);
        const uint32_t nw = (w >> 1u) ? (w >> 1u) : 1u;
        const uint32_t nh = (h >> 1u) ? (h >> 1u) : 1u;
        uint32_t expectedRemBytes = 0u;
        for (uint32_t l = 0u; l < remMips; ++l)
        {
            const uint32_t lw = (nw >> l) ? (nw >> l) : 1u;
            const uint32_t lh = (nh >> l) ? (nh >> l) : 1u;
            expectedRemBytes += bitmap::LevelBytes(*fmt, lw, lh, srcBpp);
        }
        if (mip0Bytes + expectedRemBytes > size)
            break;

        size -= mip0Bytes;
        bmp->width = static_cast<int32_t>(nw);
        bmp->height = static_cast<int32_t>(nh);
        --bmp->mipsMinusOne;
        bmp->declaredDataSize = static_cast<int32_t>(size);

        std::memcpy(bmp->rawHeader28 + 0x02u, &bmp->width, 4u);
        std::memcpy(bmp->rawHeader28 + 0x06u, &bmp->height, 4u);
        std::memcpy(bmp->rawHeader28 + 0x0Au, &bmp->declaredDataSize, 4u);
        bmp->rawHeader28[0x17u] = bmp->mipsMinusOne;
    }
    return whole - size;
}

// The texture `bmp` (its header is there) without the mips above `maxDim`, which are not read. False: read it whole.
bool ReadTrimmedBitmap(const StreamArchiveFile& file, const StreamIndexTable& index, uint32_t maxDim, DpcBitmap* bmp)
{
    if (bmp->declaredDataSize <= 0)
        return false;
    DpcBitmap small = *bmp;
    const size_t size = static_cast<size_t>(bmp->declaredDataSize), skip = TrimBitmapHeader(&small, size, maxDim);
    if (skip == 0u || !ReadUnpackedBitmapPart(file, index, bmp->linkId, bmp->declaredDataSize, skip, size - skip, &small.pixels))
        return false;
    small.bodyLoaded = true;
    *bmp = static_cast<DpcBitmap&&>(small);
    return true;
}

} // namespace

bool TrimDpcBitmapToMaxDimension(DpcBitmap* bmp, uint32_t maxDim)
{
    if (!bmp || !bmp->bodyLoaded)
        return false;
    const size_t skip = TrimBitmapHeader(bmp, bmp->pixels.size(), maxDim);
    if (skip == 0u)
        return false;
    std::memmove(bmp->pixels.data(), bmp->pixels.data() + skip, bmp->pixels.size() - skip);
    bmp->pixels.resize(bmp->pixels.size() - skip);
    FitToSize(bmp->pixels); // resize() alone keeps the memory of the full picture
    return true;
}

bool PilotArchiveStreamer::FetchPilotBitmap(uint32_t bmpLinkId, uint32_t maxDim, DpcBitmap* outBmp) const
{
    if (!outBmp || bmpLinkId == 0u)
        return false;
    const auto sit = bitmapStubs_.find(bmpLinkId);
    if (sit == bitmapStubs_.end())
        return false;

    *outBmp = sit->second.header;
    if (!sit->second.hasInlineBody && ReadTrimmedBitmap(file_, streamIndex_, maxDim, outBmp))
        return true;
    std::vector<uint8_t> body;
    if (sit->second.hasInlineBody)
    {
        if (!DecodeRecordBodyFromFile(file_, sit->second.inlineBodyOff,
                                      sit->second.inlineUnpSize, sit->second.inlineCmpSize, &body))
        {
            return false;
        }
    }
    else
    {
        uint32_t cls = 0u;
        std::vector<uint8_t> hdr;
        if (!ReadStreamedObjectRecord(file_, streamIndex_, bmpLinkId, &cls, &hdr, &body) ||
            cls != kClassCrcBitmapZ || body.empty())
        {
            return false;
        }
    }
    if (!ParseBitmapPayload(body.data(), body.size(), outBmp, streamIndex_.header.isLegacy07))
        return false;
    if (maxDim > 0u)
        TrimDpcBitmapToMaxDimension(outBmp, maxDim);
    return true;
}

bool PilotArchiveStreamer::StreamOutfit(const PilotOutfitDescriptor& desc,
                                        PilotOutfitAsset* outAsset,
                                        uint32_t maxTextureDim) const
{
    if (!isOpen_ || !outAsset)
        return false;

    *outAsset = PilotOutfitAsset();
    outAsset->desc = desc;

    const int lodIdx = (desc.lodTier == PilotLodTier::HighLod0)
        ? 0
        : ((desc.lodTier == PilotLodTier::LowLod2) ? 2 : 1);
    const DpcSkin& srcSkin = lodSkins_[lodIdx];

    const uint32_t legsBindIdx   = legsBindingIndices_[desc.legsVariant % legsBindingIndices_.size()];
    const uint32_t torsoBindIdx  = torsoBindingIndices_[desc.torsoVariant % torsoBindingIndices_.size()];
    const uint32_t helmetBindIdx = helmetBindingIndices_[desc.helmetVariant % helmetBindingIndices_.size()];
    outAsset->chosenBindingIndices[0] = legsBindIdx;
    outAsset->chosenBindingIndices[1] = torsoBindIdx;
    outAsset->chosenBindingIndices[2] = helmetBindIdx;

    DpcScene& sc = outAsset->scene;
    std::memcpy(sc.versionString, streamIndex_.header.versionString, sizeof(sc.versionString));
    sc.isLegacy07 = streamIndex_.header.isLegacy07;

    sc.skels.push_back(pilotSkel_);

    DpcSkin outfitSkin;
    outfitSkin.linkId = srcSkin.linkId;
    outfitSkin.header = srcSkin.header;
    outfitSkin.bodyLoaded = true;

    // The paint of a slot replaces the bitmaps it has in the placeholder "LIVERY_XX_<slot><n>".
    std::unordered_map<uint32_t, const DpcMaterial*> paints; // by placeholder name
    const auto addPaint = [&](const char* slot, uint32_t livery, uint32_t variant, uint32_t liveryVariant) {
        const auto it = liveries_.find(LiveryNameCrc(livery, slot, liveryVariant));
        const auto mit = it != liveries_.end() ? materials_.find(it->second) : materials_.end();
        if (mit != materials_.end())
            paints[LiveryNameCrc(0u, slot, variant)] = &mit->second;
    };
    for (uint32_t n = 1u; n <= bindings_.size(); ++n)
    {
        addPaint("LEGS", desc.livery[2], n, n);
        addPaint("CHEST", desc.livery[1], n, n);
        addPaint("HEAD", desc.livery[0], n, n);
    }
    addPaint("BODY", desc.torsoVariant % torsoBindingIndices_.size() == 0u ? desc.livery[1] : 1u, 0u, desc.skin);

    std::unordered_map<uint32_t, DpcMaterial> clonedLiveryMats;
    std::unordered_set<uint32_t> neededMatLinks;

    for (int part = 0; part < 3; ++part)
    {
        const uint32_t bindIdx = outAsset->chosenBindingIndices[part];
        if (bindIdx >= srcSkin.bindings.size())
            return false;
        const DpcSkinMeshBinding& bind = srcSkin.bindings[bindIdx];

        DpcMesh mesh;
        if (!FetchPilotMesh(bind.meshLinkId, &mesh))
            return false;

        // Resolve section materials (skelMaterialIndex is a Material_Z::nameCrc in PILOT.DPC).
        for (size_t gi = 0u; gi < mesh.groups.size(); ++gi)
        {
            uint32_t matLink = mesh.groups[gi].materialLinkId;
            if (gi < bind.sections.size())
            {
                const uint32_t key = bind.sections[gi].skelMaterialIndex;
                if (key < pilotSkel_.materialLinkIds.size() && pilotSkel_.materialLinkIds[key] != 0u)
                {
                    matLink = pilotSkel_.materialLinkIds[key];
                }
                else if (key != 0u)
                {
                    const auto nmit = materialNameToLink_.find(key);
                    if (nmit != materialNameToLink_.end())
                        matLink = nmit->second;
                }
            }
            const auto animIt = materialAnims_.find(matLink);
            if (animIt != materialAnims_.end())
                matLink = animIt->second;

            const auto mit = materials_.find(matLink);
            const auto paint = mit != materials_.end() ? paints.find(mit->second.nameCrc) : paints.end();
            if (paint != paints.end())
            {
                DpcMaterial painted = mit->second;
                painted.linkId = matLink ^ 0x9E3779B9u;
                for (size_t t = 0u; t < std::size(painted.textureLinkIds); ++t)
                    if (paint->second->textureLinkIds[t] != 0u)
                        painted.textureLinkIds[t] = paint->second->textureLinkIds[t];
                matLink = painted.linkId;
                clonedLiveryMats[matLink] = painted;
            }

            mesh.groups[gi].materialLinkId = matLink;
            if (matLink != 0u)
                neededMatLinks.insert(matLink);
        }

        for (size_t vi = 0u; vi < mesh.vbs.size(); ++vi)
            outAsset->totalVertices += mesh.vbs[vi].vertexCount;
        for (size_t gi = 0u; gi < mesh.groups.size(); ++gi)
            outAsset->totalTriangles += mesh.groups[gi].primCount;

        if (mesh.hasBounds)
        {
            ExpandBounds3(&sc.bboxMin, &sc.bboxMax, &sc.hasBounds, mesh.bboxMin);
            ExpandBounds3(&sc.bboxMin, &sc.bboxMax, &sc.hasBounds, mesh.bboxMax);
        }

        outfitSkin.meshLinkIds.push_back(mesh.linkId);
        outfitSkin.bindings.push_back(bind);
        sc.meshes.push_back(static_cast<DpcMesh&&>(mesh));
    }

    DpcLod outfitLod = pilotLod_;
    outfitLod.partLinkIds.clear();
    outfitLod.partLinkIds.push_back(outfitSkin.linkId);
    outfitLod.skelLinkId = pilotSkel_.linkId;
    sc.skins.push_back(static_cast<DpcSkin&&>(outfitSkin));
    sc.lods.push_back(static_cast<DpcLod&&>(outfitLod));

    // Add referenced materials and stream referenced local bitmaps.
    std::unordered_set<uint32_t> addedBmps;
    for (uint32_t mlid : neededMatLinks)
    {
        DpcMaterial mat;
        bool gotMat = false;
        const auto clIt = clonedLiveryMats.find(mlid);
        if (clIt != clonedLiveryMats.end())
        {
            mat = clIt->second;
            gotMat = true;
        }
        else
        {
            const auto mit = materials_.find(mlid);
            if (mit != materials_.end())
            {
                mat = mit->second;
                gotMat = true;
            }
            else if (sharedCat_ && sharedCat_->FindMaterialByLinkId(mlid, &mat))
            {
                gotMat = true;
            }
        }
        if (!gotMat)
            continue;

        for (int s = 0; s < 8; ++s)
        {
            const uint32_t tlid = mat.textureLinkIds[s];
            if (tlid == 0u || !addedBmps.insert(tlid).second)
                continue;
            const uint32_t capDim = (s == 0) ? maxTextureDim : std::min(maxTextureDim, 256u);
            DpcBitmap bmp;
            if (FetchPilotBitmap(tlid, capDim, &bmp))
            {
                sc.bitmaps.push_back(static_cast<DpcBitmap&&>(bmp));
            }
            else if (sharedCat_ && sharedCat_->FetchBitmapByLinkId(tlid, &bmp))
            {
                if (capDim > 0u)
                    TrimDpcBitmapToMaxDimension(&bmp, capDim);
                sc.bitmaps.push_back(static_cast<DpcBitmap&&>(bmp));
                ++outAsset->backfilledBitmaps;
            }
        }
        mat.scatteringOnly = true;
        sc.materials.push_back(static_cast<DpcMaterial&&>(mat));
    }

    if (sharedCat_)
    {
        uint32_t extraResolved = 0u;
        sharedCat_->BackfillMissingSceneBitmaps(&sc, 32u, 2u * 1024u * 1024u, &extraResolved, nullptr);
        outAsset->backfilledBitmaps += extraResolved;
    }

    BuildRig(sc, &outAsset->rig);

    ComputeDpcSceneMemoryFootprint(sc, &outAsset->meshBytes, &outAsset->bitmapBytes, &outAsset->totalBytes);
    return true;
}

void PilotArchiveStreamer::BuildRig(const DpcScene& outfit, PilotRig* out) const
{
    *out = PilotRig();
    out->clips = clips_;
    out->skeleton.bones.resize(pilotSkel_.bones.size());
    for (size_t b = 0u; b < pilotSkel_.bones.size(); ++b)
    {
        PilotSkeletonBone& bone = out->skeleton.bones[b];
        bone.nameCrc = pilotSkel_.bones[b].nameCrc;
        bone.parent = b < skelTrueParents_.size() ? skelTrueParents_[b] : -1;
        if (bone.parent >= static_cast<int32_t>(b))
            bone.parent = -1;
        std::memcpy(bone.rest.m, pilotSkel_.bones[b].inverseBindMatrix, sizeof(bone.rest.m)); // Global rest pose
        if (!IsFiniteAffineMat4(bone.rest.m) || !InverseMat4(bone.rest, &bone.inverseRest))
            bone.rest = bone.inverseRest = IdentityMat4();
    }

    const DpcSkin& skin = outfit.skins[0];
    for (size_t mi = 0u; mi < outfit.meshes.size(); ++mi)
    {
        // Slots a section leaves at -1 keep the bone of the section before.
        int32_t slots[kMaxVehicleBonePalette] = {};
        for (size_t gi = 0u; gi < outfit.meshes[mi].groups.size(); ++gi)
        {
            if (gi < skin.bindings[mi].sections.size())
            {
                const DpcSkinSection& sec = skin.bindings[mi].sections[gi];
                for (uint32_t k = 0u; k < kMaxVehicleBonePalette && sec.bonePalette[k] != -2; ++k)
                {
                    if (sec.bonePalette[k] != -1)
                        slots[k] = std::max(0, out->skeleton.FindBone(static_cast<uint32_t>(sec.bonePalette[k])));
                }
            }
            PilotSectionPaletteMap map;
            map.meshLinkId = outfit.meshes[mi].linkId;
            map.localMeshIndex = static_cast<uint32_t>(mi);
            map.groupIndex = static_cast<uint32_t>(gi);
            std::memcpy(map.slotToBone, slots, sizeof(slots));
            out->sectionPalettes.push_back(map);
        }
    }
}

#ifdef __vita__

namespace
{

const EngineMaterial* GetFallbackPilotMaterial()
{
    alignas(16) static uint8_t s_mat[0xC4] = {};
    static bool s_init = false;
    if (!s_init)
    {
        std::memset(s_mat, 0, sizeof(s_mat));
        const float diff[3] = {0.78f, 0.78f, 0.80f};
        const float one = 1.0f;
        const uint16_t bits = 1u;
        std::memcpy(s_mat + 0x0Cu, diff, sizeof(diff));
        std::memcpy(s_mat + 0x18u, &one, 4u);
        std::memcpy(s_mat + 0x2Cu, &one, 4u);
        std::memcpy(s_mat + 0x40u, &one, 4u);
        std::memcpy(s_mat + 0x44u, &bits, 2u);
        s_init = true;
    }
    return reinterpret_cast<const EngineMaterial*>(s_mat);
}

} // namespace

bool UploadPilotOutfitToGxm(Renderer* r, PilotOutfitAsset* asset, uint32_t handleBase)
{
    if (!r || !asset || asset->scene.meshes.empty())
        return false;
    ReleasePilotOutfitGxm(r, asset);
    OrderSceneTriangles(&asset->scene, false, "driver");
    if (!UploadSceneToGxm(r, asset->scene, &asset->gpuScene, handleBase))
        return false;
    RegisterChaseCameraSceneHandles(&asset->gpuScene);
    asset->gpuUploaded = true;
    if (asset->desc.lodTier != PilotLodTier::LowLod2) // the player's
        AskCoarseShadow(asset->scene, &asset->gpuScene);
    return true;
}

void ReleasePilotOutfitGxm(Renderer* r, PilotOutfitAsset* asset)
{
    if (!asset)
        return;
    if (asset->gpuUploaded)
    {
        UnregisterChaseCameraSceneHandles(&asset->gpuScene);
        ReleaseUploadedScene(r, &asset->gpuScene);
        asset->gpuUploaded = false;
    }
}

namespace
{

bool DrawPilot(Renderer* r, const PilotOutfitAsset& outfit, const Mat4* skin, const Mat4& world, float dirtiness,
               const EngineMaterial* fallbackMat, uint32_t* outSubmeshesDrawn, bool receiveShadows, bool shadowCasterPass)
{
    const uint32_t boneCount = outfit.rig.boneCount();
    r->SetObjectMatrix(world);
    if (uint8_t* block9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u)))
    {
        const float dirt = ClampF(dirtiness, 0.0f, 1.0f);
        const float user0[4] = {dirt, dirt, dirt, dirt};
        std::memcpy(block9 + 0x10u, user0, sizeof(user0));
    }

    QueueItem& q = CurrentQueueItem();
    const uint8_t savedVariant  = q.variant();
    const uint16_t savedMaskOr  = q.featureMaskOr();
    const uint16_t savedMaskAnd = q.featureMaskAnd();
    const uint16_t savedFlags   = q.renderFlags();
    q.setFeatureMaskOr(1u);
    if (shadowCasterPass)
    {
        q.setVariant(7u);
        q.setFeatureMaskAnd(1u);
    }
    else
    {
        q.setVariant((receiveShadows && gameshader::IsShadowMapEnabled()) ? 7u : 6u);
        // The reflection comes from the scene's cube map (0x100), never from the material's sEnvmap (0x002).
        q.setFeatureMaskAnd(q.specialBitmap(5) != 0u ? 0xFFFDu : 0xFEFDu);
    }

    const EngineMaterial* safeFallback = fallbackMat ? fallbackMat : GetFallbackPilotMaterial();
    Mat4 palette21[kMaxVehicleBonePalette];
    uint32_t drawn = 0u;
    for (size_t si = 0u; si < outfit.gpuScene.submeshes.size(); ++si)
    {
        const GxmDrawSubmesh& sub = outfit.gpuScene.submeshes[si];
        if (sub.isSurface)
            continue;
        ResolvePilotSectionBonePalette21(outfit.rig, sub.meshIndex, sub.groupIndex, skin, boneCount, palette21);

        // Release overlapping union slots (Slot 10 Water, Slot 21 VizQuery, Slot 29 Flare at c[125])
        // so higher slot indices never overwrite Bone 0 (`c[125..130]`) or Morph (`c[122]`).
        r->ReleaseOverlappingStateBlocks(19u);
        r->ReleaseOverlappingStateBlocks(28u);
        if (void* block19 = r->AcquireStateBlock(19u))
            PackBonePaletteToSlot19(palette21, block19);
        if (uint8_t* block28 = static_cast<uint8_t*>(r->AcquireStateBlock(28u)))
            std::memset(block28 + 0x10u, 0, 16u);

        const EngineMaterial* mat = sub.material ? sub.material : safeFallback;
        uint32_t matFlags = 0u;
        std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(mat) + 0x48u, 4u);
        r->SetMaterial(mat);
        // Casters come first in the frame, when the queue item has no flags yet; without depth write they are rejected.
        const uint32_t baseFlags = shadowCasterPass ? static_cast<uint32_t>(flag::kDefault | flag::kAlphaTestOff) : savedFlags;
        q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(baseFlags), matFlags));
        if (r->EnqueueDrawItem(shadowCasterPass ? CasterMesh(outfit.gpuScene, si) : &sub.mesh, shadowCasterPass ? 7u : 0u) >= 0)
            ++drawn;
    }

    q.setVariant(savedVariant);
    q.setFeatureMaskOr(savedMaskOr);
    q.setFeatureMaskAnd(savedMaskAnd);
    q.setRenderFlags(savedFlags);
    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = drawn;
    return drawn > 0u;
}

} // namespace

bool EnqueuePilotDraws(Renderer* r,
                       const PilotOutfitAsset& outfit,
                       const VehicleModel& vehModel,
                       const VehicleState& vehState,
                       PilotMotion* motion,
                       const EngineMaterial* fallbackMat,
                       uint32_t* outSubmeshesDrawn,
                       bool receiveShadows,
                       bool shadowCasterPass,
                       PilotSkinSet* skins)
{
    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = 0u;
    const uint32_t boneCount = outfit.rig.boneCount();
    if (!r || !outfit.gpuUploaded || boneCount == 0u || boneCount > kMaxPilotSkelBones)
        return false;
    Mat4 own[kMaxPilotSkelBones];
    if (motion && motion->fall && motion->fall->active && motion->fall->boneCount == boneCount)
    {
        Mat4 world;
        PosePilotFall(*motion->fall, own, &world);
        return DrawPilot(r, outfit, own, world, vehState.dirtiness, fallbackMat, outSubmeshesDrawn, receiveShadows, shadowCasterPass);
    }
    const Mat4* skin = own;
    if (!(skins && motion && skins->Get(motion, &skin)) && !EvalPilotSkin(outfit.rig, vehModel, vehState, motion, own))
        return false;
    if (!skin)
        return false;

    const HazeScope haze(VehicleHazeBox(vehModel, BuildVehicleChassisWorldMatrix(vehModel, vehState)),
                         shadowCasterPass ? 0 : VehicleHazeLimit(), &vehState);
    return DrawPilot(r, outfit, skin, BuildPilotWorldMatrix(vehModel, vehState), vehState.dirtiness, fallbackMat,
                     outSubmeshesDrawn, receiveShadows, shadowCasterPass);
}

bool EnqueueStandingPilotDraws(Renderer* r, const PilotOutfitAsset& outfit, const Mat4& world, float animTimeSec)
{
    const std::vector<PilotSkeletonBone>& bones = outfit.rig.skeleton.bones;
    Mat4 skin[kMaxPilotSkelBones];
    if (!r || !outfit.gpuUploaded || bones.empty() || bones.size() > kMaxPilotSkelBones || !outfit.rig.clips ||
        !EvalClipPose(outfit.rig.skeleton, outfit.rig.clips->standing, animTimeSec, skin))
        return false;
    for (size_t b = 0u; b < bones.size(); ++b)
        skin[b] = MultiplyMat4(bones[b].inverseRest, skin[b]);
    return DrawPilot(r, outfit, skin, world, 0.0f, nullptr, nullptr, false, false);
}

#endif // __vita__

// ---------------------------------------------------------------------------------------------------------
// 2. Multi-Category Retail Vehicle .DPC Streaming (BIKE / QUAD / BUGGY / TRUCK / MUSCLE / SUV)
// ---------------------------------------------------------------------------------------------------------

const char* GetVehicleArchiveCategoryName(VehicleArchiveCategory cat)
{
    switch (cat)
    {
    case VehicleArchiveCategory::Bike:   return "BIKE";
    case VehicleArchiveCategory::Quad:   return "QUAD";
    case VehicleArchiveCategory::Buggy:  return "BUGGY";
    case VehicleArchiveCategory::Truck:  return "TRUCK";
    case VehicleArchiveCategory::Muscle: return "MUSCLE";
    case VehicleArchiveCategory::Suv:    return "SUV";
    default:                             return "UNKNOWN";
    }
}

const char* GetVehicleArchiveCategoryRelPath(VehicleArchiveCategory cat)
{
    switch (cat)
    {
    case VehicleArchiveCategory::Bike:   return "DATAS/BIKE.DPC";
    case VehicleArchiveCategory::Quad:   return "DATAS/QUAD.DPC";
    case VehicleArchiveCategory::Buggy:  return "DATAS/BUGGY.DPC";
    case VehicleArchiveCategory::Truck:  return "DATAS/TRUCK.DPC";
    case VehicleArchiveCategory::Muscle: return "DATAS/MUSCLE.DPC";
    case VehicleArchiveCategory::Suv:    return "DATAS/SUV.DPC";
    default:                             return "";
    }
}

void ComputeDpcSceneMemoryFootprint(const DpcScene& scene,
                                    uint32_t* outMeshBytes,
                                    uint32_t* outBitmapBytes,
                                    uint32_t* outTotalBytes)
{
    uint64_t mBytes = 0u;
    uint64_t bBytes = 0u;
    for (size_t i = 0u; i < scene.meshes.size(); ++i)
    {
        const DpcMesh& m = scene.meshes[i];
        mBytes += m.cpuPoints.size() * sizeof(Vec3f);
        for (size_t v = 0u; v < m.vbs.size(); ++v)
            mBytes += m.vbs[v].bytes.size();
        for (size_t k = 0u; k < m.ibs.size(); ++k)
            mBytes += m.ibs[k].indices.size() * sizeof(uint16_t);
    }
    for (size_t i = 0u; i < scene.bitmaps.size(); ++i)
        bBytes += scene.bitmaps[i].pixels.size();

    const uint32_t mb32 = (mBytes > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(mBytes);
    const uint32_t bb32 = (bBytes > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(bBytes);
    const uint64_t tot  = mBytes + bBytes;
    const uint32_t tb32 = (tot > 0xFFFFFFFFull) ? 0xFFFFFFFFu : static_cast<uint32_t>(tot);

    if (outMeshBytes)   *outMeshBytes   = mb32;
    if (outBitmapBytes) *outBitmapBytes = bb32;
    if (outTotalBytes)  *outTotalBytes  = tb32;
}


namespace
{

constexpr uint32_t kClassCrcMeshVolumes = 0x73DC6A13u; // Lod_Z: collision volumes and sound table of an object
constexpr uint32_t kMaterialHull = 0x852F4786u;        // "DURL"
constexpr uint32_t kMaterialOuterHull = 0x5E7745D3u;   // "DUR"
constexpr size_t kVolumeBoxBytes = 72u;

// Body: u32 count, count * {float centre[3], radius; u32 flags, material}; u32 count, count * {float rows[3][4],
// halfExtents[3], radius; u32 flags, material}; ... A vehicle has one sphere per wheel, told apart by material, a box of
// material "DURL" against the world (0x0052F2C0) and mostly one of material "DUR" against vehicles (0x0052F210).
bool ParseVehicleShape(const uint8_t* body, size_t size, RetailVehicleGeometry* out)
{
    if (size < 4u)
        return false;
    const uint32_t spheres = ReadLe32(body);
    if (spheres != 2u && spheres != 4u && spheres != 6u)
        return false;
    const size_t boxes = 4u + spheres * 24u;
    if (size < boxes + 4u)
        return false;
    const uint32_t boxCount = ReadLe32(body + boxes);
    if (boxCount > (size - boxes - 4u) / kVolumeBoxBytes)
        return false;
    const auto f32 = [&](size_t at) {
        float v;
        std::memcpy(&v, body + at, 4u);
        return v;
    };
    *out = RetailVehicleGeometry();
    out->wheelCount = static_cast<int>(spheres);
    // DYN_FL, DYN_BL, DYN_FR, DYN_BR, DYN_L, DYN_R (0x008E5710)
    static constexpr uint32_t kMaterialWheels[kRetailMaxWheels] = {0xD8B7A397u, 0xFC33776Cu, 0xA828D8EDu,
                                                                  0x8CAC0C16u, 0x63891BC5u, 0x131660BFu};
    for (uint32_t w = 0u; w < spheres; ++w)
    {
        uint32_t i = 0u;
        while (i < spheres && ReadLe32(body + 4u + i * 24u + 20u) != kMaterialWheels[w])
            ++i;
        if (i == spheres)
            return false;
        const size_t at = 4u + i * 24u;
        for (uint32_t k = 0u; k < 3u; ++k)
            out->wheelHub[w][k] = f32(at + k * 4u);
        out->wheelMeshRadius[w] = f32(at + 12u);
    }
    const auto readBox = [&](uint32_t material, float (&centre)[3], float (&half)[3]) {
        for (uint32_t i = 0u; i < boxCount; ++i)
        {
            const size_t at = boxes + 4u + i * kVolumeBoxBytes;
            if (ReadLe32(body + at + 68u) != material)
                continue;
            for (uint32_t k = 0u; k < 3u; ++k)
            {
                centre[k] = f32(at + k * 16u + 12u);
                half[k] = f32(at + 48u + k * 4u);
            }
            return true;
        }
        return false;
    };
    if (!readBox(kMaterialHull, out->hullCentre, out->hullHalfExtents))
        return false;
    if (!readBox(kMaterialOuterHull, out->outerCentre, out->outerHalfExtents))
    {
        std::copy(out->hullCentre, out->hullCentre + 3, out->outerCentre);
        std::copy(out->hullHalfExtents, out->hullHalfExtents + 3, out->outerHalfExtents);
    }
    return out->wheelMeshRadius[0] > 0.0f && out->hullHalfExtents[0] > 0.0f;
}

// Size seen from above of all boxes of the shown object, "<VEHICLE>_SKEL", together (0x005CA7A0).
bool ParseVehicleFootprint(const uint8_t* body, size_t size, float* width, float* length)
{
    if (size < 4u)
        return false;
    const uint32_t spheres = ReadLe32(body);
    if (spheres > (size - 4u) / 24u)
        return false;
    const size_t boxes = 4u + spheres * 24u;
    if (size < boxes + 4u)
        return false;
    const uint32_t boxCount = ReadLe32(body + boxes);
    if (boxCount == 0u || boxCount > (size - boxes - 4u) / kVolumeBoxBytes)
        return false;
    float low[3] = {1.0e9f, 1.0e9f, 1.0e9f}, high[3] = {-1.0e9f, -1.0e9f, -1.0e9f};
    for (uint32_t i = 0u; i < boxCount; ++i)
    {
        float box[15];
        std::memcpy(box, body + boxes + 4u + i * kVolumeBoxBytes, sizeof(box));
        for (uint32_t k = 0u; k < 3u; ++k)
        {
            float reach = 0.0f;
            for (uint32_t axis = 0u; axis < 3u; ++axis)
                reach += std::fabs(box[axis * 4u + k]) * box[12u + axis];
            low[k] = std::min(low[k], box[k * 4u + 3u] - reach);
            high[k] = std::max(high[k], box[k * 4u + 3u] + reach);
        }
    }
    *width = std::min(high[0] - low[0], high[2] - low[2]);
    *length = std::max(high[0] - low[0], high[2] - low[2]);
    return *width > 0.0f;
}

// `u32 count; {u32 key, u32 sound}[count]; u32` at the end of the body, whose length is only known from the count.
bool ParseVehicleSoundTable(const uint8_t* body, size_t size, uint32_t links[kVehicleSoundTableKeys])
{
    constexpr uint32_t kKeyLimit = 2000u;
    for (uint32_t count = 1u; 8u + count * 8u <= size; ++count)
    {
        const uint8_t* at = body + size - 8u - count * 8u;
        if (ReadLe32(at) != count)
            continue;
        bool valid = true;
        for (uint32_t i = 0u; valid && i < count; ++i)
            valid = ReadLe32(at + 4u + i * 8u) < kKeyLimit;
        if (!valid)
            continue;
        for (uint32_t i = 0u; i < count; ++i)
        {
            const uint32_t key = ReadLe32(at + 4u + i * 8u);
            if (key < kVehicleSoundTableKeys)
                links[key] = ReadLe32(at + 8u + i * 8u);
        }
        return true;
    }
    return false;
}

// Runs BuildVehicleCatalog while allowing legitimate oversized monster-trucks / 18-wheeler big-rigs
// (e.g. MESH_ID_TRUCK_OFF_1 width 5.41 m, MESH_ID_TRUCK_ALL_4 height 5.12 m, MESH_ID_FLOTTE_BIGTRUCK_1
// 12.66 m) to pass BuildVehicleCatalog's world-prop bbox filter, restoring exact true bounds afterward.
constexpr uint32_t kLiveryPlaceholderBmp = 0x5531E9F1u; // Diffuse of the painted materials, see FindLiveryBitmap

constexpr uint32_t kBoneCrcLeftLeg  = 0x04AE55DCu; // DpcNameId("LEFTLEG"): third axle
constexpr uint32_t kBoneCrcRightLeg = 0xB4F3AFFFu; // DpcNameId("RIGHTLEG")

bool IsLeftWheelBone(uint32_t crc)
{
    return crc == kBoneCrcLeftHand || crc == kBoneCrcLeftFoot || crc == kBoneCrcLeftLeg;
}

uint32_t RightWheelBoneOf(uint32_t leftCrc)
{
    return leftCrc == kBoneCrcLeftHand ? kBoneCrcRightHand
                                       : (leftCrc == kBoneCrcLeftFoot ? kBoneCrcRightFoot : kBoneCrcRightLeg);
}

int8_t WheelCornerOfBone(uint32_t crc)
{
    switch (crc)
    {
    case kBoneCrcLeftHand:  return static_cast<int8_t>(kWheelFrontLeft);
    case kBoneCrcRightHand: return static_cast<int8_t>(kWheelFrontRight);
    case kBoneCrcLeftFoot:  return static_cast<int8_t>(kWheelRearLeft);
    case kBoneCrcRightFoot: return static_cast<int8_t>(kWheelRearRight);
    case kBoneCrcLeftLeg:   return static_cast<int8_t>(kWheelSecondRearLeft);
    case kBoneCrcRightLeg:  return static_cast<int8_t>(kWheelSecondRearRight);
    default:                return -1;
    }
}

// The new numbers of a mesh's vertices, by vertex stream; -1: not copied yet.
class VertexNumbers
{
public:
    void Clear() { streams_.clear(); }
    std::vector<int32_t>& Of(const DpcMesh& mesh, uint32_t vbIndex)
    {
        if (streams_.empty())
            streams_.resize(mesh.vbs.size());
        if (streams_[vbIndex].empty())
            streams_[vbIndex].assign(mesh.vbs[vbIndex].vertexCount, -1);
        return streams_[vbIndex];
    }

private:
    std::vector<std::vector<int32_t>> streams_;
};

// Vertices of one group as a triangle list (indices into its vertex stream).
void ExpandGroupTriangles(const DpcMesh& mesh, size_t groupIndex, std::vector<uint32_t>* out)
{
    out->clear();
    const DpcDrawGroup& dg = mesh.groups[groupIndex];
    if (dg.primCount == 0u || dg.vbIndex >= mesh.vbs.size() || dg.ibIndex >= mesh.ibs.size())
        return;
    const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
    const std::vector<uint16_t>& ib = mesh.ibs[dg.ibIndex].indices;
    const bool strip = dg.primType == PrimitiveTriangleStrip;
    const uint32_t indexCount = strip ? dg.primCount + 2u : dg.primCount * 3u;
    if (vb.stride < 28u || dg.startIndex + indexCount > ib.size())
        return;
    out->reserve(dg.primCount * 3u);
    for (uint32_t t = 0u; t < dg.primCount; ++t)
    {
        const uint32_t first = dg.startIndex + (strip ? t : t * 3u);
        const uint32_t odd = strip ? (t & 1u) : 0u;
        const int32_t v[3] = {dg.baseVertexIndex + ib[first], dg.baseVertexIndex + ib[first + 1u + odd],
                              dg.baseVertexIndex + ib[first + 2u - odd]};
        bool valid = !strip || (v[0] != v[1] && v[1] != v[2] && v[0] != v[2]);
        for (const int32_t i : v)
            valid = valid && i >= 0 && static_cast<uint32_t>(i) < vb.vertexCount;
        for (int k = 0; k < 3 && valid; ++k)
            out->push_back(static_cast<uint32_t>(v[k]));
    }
}

// Copies the groups of a part mesh into one vertex and index buffer per vertex format, one group per material.
// Format 8 is format 0 plus a second stream with the damage morph; without damage its weight is 0 and the
// first stream alone gives the same picture. Groups marked kGroupNotDrawn are left out.
constexpr uint32_t kGroupNotDrawn = 0xFFFFFFFFu;
constexpr uint32_t kNoTextures = 0xFFFFFFFFu; // as the largest side: a scene for its meshes only

// `dents` gets the points of src.damageMorph with the vertices as they are numbered in `out`.
void PackVehiclePartMesh(const DpcMesh& src, const std::vector<uint32_t>& materials, const Mat4& toChassis, DpcMesh* out,
                         VehicleDentMesh* dents)
{
    struct Bucket
    {
        uint16_t shaderId = 0u;
        uint32_t stride = 0u;
        VertexNumbers numbers;
    };
    std::vector<Bucket> buckets;
    std::vector<uint8_t> done(src.groups.size(), 0u);
    std::vector<uint32_t> tris;
    for (size_t first = 0u; first < src.groups.size(); ++first)
    {
        if (done[first] || materials[first] == kGroupNotDrawn || src.groups[first].vbIndex >= src.vbs.size())
            continue;
        const auto formatOf = [&](size_t g) {
            const uint16_t id = src.groups[g].shaderId;
            return static_cast<uint16_t>(id == 8u ? 0u : id);
        };
        const uint16_t shaderId = formatOf(first);
        const uint32_t stride = src.vbs[src.groups[first].vbIndex].stride;

        size_t b = 0u;
        while (b < buckets.size() && (buckets[b].shaderId != shaderId || buckets[b].stride != stride ||
                                      out->vbs[b].vertexCount > 40000u))
            ++b;
        if (b == buckets.size())
        {
            buckets.push_back(Bucket());
            buckets[b].shaderId = shaderId;
            buckets[b].stride = stride;
            out->vbs.push_back(DpcVertexStream());
            out->vbs[b].stride = stride;
            out->ibs.push_back(DpcIndexStream());
        }
        DpcVertexStream& vb = out->vbs[b];
        std::vector<uint16_t>& ib = out->ibs[b].indices;
        const uint32_t startIndex = static_cast<uint32_t>(ib.size());

        for (size_t g = first; g < src.groups.size(); ++g)
        {
            if (done[g] || materials[g] != materials[first] || formatOf(g) != shaderId ||
                src.groups[g].vbIndex >= src.vbs.size() || src.vbs[src.groups[g].vbIndex].stride != stride)
                continue;
            done[g] = 1u;
            ExpandGroupTriangles(src, g, &tris);
            const DpcVertexStream& svb = src.vbs[src.groups[g].vbIndex];
            std::vector<int32_t>& numbers = buckets[b].numbers.Of(src, src.groups[g].vbIndex);
            for (const uint32_t v : tris)
            {
                if (numbers[v] < 0)
                {
                    const uint8_t* raw = svb.bytes.data() + static_cast<size_t>(v) * stride;
                    vb.bytes.insert(vb.bytes.end(), raw, raw + stride);
                    numbers[v] = static_cast<uint16_t>(vb.vertexCount++);
                }
                ib.push_back(static_cast<uint16_t>(numbers[v]));
            }
        }
        if (ib.size() == startIndex)
            continue;
        DpcDrawGroup dg;
        dg.vbIndex = static_cast<uint32_t>(b);
        dg.ibIndex = static_cast<uint32_t>(b);
        dg.primType = PrimitiveTriangleList;
        dg.shaderId = shaderId;
        dg.numVertices = vb.vertexCount;
        dg.startIndex = startIndex;
        dg.primCount = static_cast<uint32_t>((ib.size() - startIndex) / 3u);
        dg.stride = static_cast<uint16_t>(stride);
        dg.materialLinkId = materials[first];
        out->groups.push_back(dg);
        out->ibs[b].indexCount = static_cast<uint32_t>(ib.size());
    }

    const DpcDamageMorph& morph = src.damageMorph;
    size_t group = 0u;
    while (group < src.groups.size() && src.groups[group].shaderId != 8u)
        ++group;
    if (morph.vertexCount == 0u || group == src.groups.size() || !dents->points.empty())
        return;
    const uint32_t from = src.groups[group].vbIndex;
    size_t bucket = 0u;
    while (bucket < buckets.size() && (buckets[bucket].shaderId != 0u || buckets[bucket].stride != src.vbs[from].stride))
        ++bucket;
    if (bucket == buckets.size())
        return;
    const std::vector<int32_t>& numbers = buckets[bucket].numbers.Of(src, from);
    dents->meshLinkId = src.linkId;
    dents->vertexBuffer = static_cast<uint32_t>(bucket);
    dents->vertexCount = out->vbs[bucket].vertexCount;
    dents->points.reserve(morph.at.size());
    dents->vertices.reserve(morph.vertexCount);
    for (size_t i = 0u; i < morph.at.size(); ++i)
    {
        const size_t link = morph.points[i * 2u + 1u];
        if (link + 2u > morph.links.size() || link + 2u + morph.links[link + 1u] > morph.links.size() ||
            (morph.links[link] + 1u) * 4u > morph.offsets.size())
            continue;
        VehicleDentMesh::Point p;
        const int16_t* offset = &morph.offsets[morph.links[link] * 4u];
        if (offset[0] == 0 && offset[1] == 0 && offset[2] == 0)
            continue;
        const Vec3f& at = morph.at[i];
        for (int k = 0; k < 3; ++k)
        {
            const float v = at.x * toChassis.m[k] + at.y * toChassis.m[4 + k] + at.z * toChassis.m[8 + k] + toChassis.m[12 + k];
            p.at[k] = static_cast<int16_t>(std::max(-32767.0f, std::min(32767.0f, v * 1024.0f)));
            p.offset[k] = offset[k];
        }
        p.first = static_cast<uint16_t>(dents->vertices.size());
        for (uint32_t v = 0u; v < morph.links[link + 1u]; ++v)
        {
            const size_t vertex = morph.links[link + 2u + v];
            if (vertex < numbers.size() && numbers[vertex] >= 0)
                dents->vertices.push_back(static_cast<uint16_t>(numbers[vertex]));
        }
        p.count = static_cast<uint16_t>(dents->vertices.size() - p.first);
        if (p.count != 0u)
            dents->points.push_back(p);
    }
    FitToSize(dents->points);
    FitToSize(dents->vertices);
}

bool BuildCatalogPreservingOversizedVehicleBounds(DpcScene* scene, VehicleCatalog* outCatalog)
{
    if (!scene || !outCatalog)
        return false;

    struct SavedMeshBounds
    {
        Vec3f bmin;
        Vec3f bmax;
        bool hasBounds;
    };
    std::vector<SavedMeshBounds> saved(scene->meshes.size());
    for (size_t i = 0u; i < scene->meshes.size(); ++i)
        saved[i] = {scene->meshes[i].bboxMin, scene->meshes[i].bboxMax, scene->meshes[i].hasBounds};

    struct OversizedLodTruth
    {
        uint32_t lodLinkId = 0u;
        Vec3f trueBMin = {};
        Vec3f trueBMax = {};
        float trueWidth = 0.0f;
        float trueHeight = 0.0f;
        float trueLength = 0.0f;
        bool zIsLong = true;
    };
    std::vector<OversizedLodTruth> truths;

    for (size_t li = 0u; li < scene->lods.size(); ++li)
    {
        const DpcLod& lod = scene->lods[li];
        if (lod.skelLinkId == 0u || lod.partLinkIds.empty())
            continue;
        const DpcSkin* skin = scene->FindSkin(lod.partLinkIds[0]);
        if (!skin || skin->meshLinkIds.empty())
            continue;

        Vec3f bmin = {1.0e9f, 1.0e9f, 1.0e9f};
        Vec3f bmax = {-1.0e9f, -1.0e9f, -1.0e9f};
        bool hasB = false;
        std::vector<size_t> meshIdxs;
        for (size_t mi = 0u; mi < skin->meshLinkIds.size(); ++mi)
        {
            for (size_t smi = 0u; smi < scene->meshes.size(); ++smi)
            {
                if (scene->meshes[smi].linkId == skin->meshLinkIds[mi] && scene->meshes[smi].hasBounds)
                {
                    meshIdxs.push_back(smi);
                    ExpandBounds3(&bmin, &bmax, &hasB, scene->meshes[smi].bboxMin);
                    ExpandBounds3(&bmin, &bmax, &hasB, scene->meshes[smi].bboxMax);
                    break;
                }
            }
        }
        if (!hasB || meshIdxs.empty())
            continue;

        const float spanX = bmax.x - bmin.x;
        const float spanY = bmax.y - bmin.y;
        const float spanZ = bmax.z - bmin.z;
        const bool zLong = (spanZ >= spanX);
        const float w = zLong ? spanX : spanZ;
        const float l = zLong ? spanZ : spanX;
        const float h = spanY;

        if (l > 8.45f || w > 5.15f || h > 4.95f || l < 1.13f * h)
        {
            const float clampedW = std::min(w, 5.05f);
            const float clampedL = std::min(l, 8.35f);
            const float maxAllowedH = std::min(4.85f, clampedL / 1.15f);
            const float clampedH = std::min(h, maxAllowedH);

            const float cx = 0.5f * (bmin.x + bmax.x);
            const float cz = 0.5f * (bmin.z + bmax.z);
            const float halfX = 0.5f * (zLong ? clampedW : clampedL);
            const float halfZ = 0.5f * (zLong ? clampedL : clampedW);
            const Vec3f proxyMin = {cx - halfX, bmin.y, cz - halfZ};
            const Vec3f proxyMax = {cx + halfX, bmin.y + clampedH, cz + halfZ};

            for (size_t k = 0u; k < meshIdxs.size(); ++k)
            {
                DpcMesh& dm = scene->meshes[meshIdxs[k]];
                dm.bboxMin.x = std::max(dm.bboxMin.x, proxyMin.x);
                dm.bboxMax.x = std::min(dm.bboxMax.x, proxyMax.x);
                if (dm.bboxMin.x > dm.bboxMax.x)
                {
                    dm.bboxMin.x = proxyMin.x;
                    dm.bboxMax.x = proxyMax.x;
                }
                dm.bboxMax.y = std::min(dm.bboxMax.y, proxyMax.y);
                if (dm.bboxMax.y < dm.bboxMin.y + 0.1f)
                    dm.bboxMax.y = proxyMax.y;
                dm.bboxMin.z = std::max(dm.bboxMin.z, proxyMin.z);
                dm.bboxMax.z = std::min(dm.bboxMax.z, proxyMax.z);
                if (dm.bboxMin.z > dm.bboxMax.z)
                {
                    dm.bboxMin.z = proxyMin.z;
                    dm.bboxMax.z = proxyMax.z;
                }
            }
            // Ensure combined proxy bounds match [proxyMin, proxyMax].
            scene->meshes[meshIdxs[0]].bboxMin = proxyMin;
            scene->meshes[meshIdxs[0]].bboxMax = proxyMax;

            OversizedLodTruth tr;
            tr.lodLinkId = lod.linkId;
            tr.trueBMin = bmin;
            tr.trueBMax = bmax;
            tr.trueWidth = w;
            tr.trueHeight = h;
            tr.trueLength = l;
            tr.zIsLong = zLong;
            truths.push_back(tr);
        }
    }

    const bool ok = BuildVehicleCatalog(*scene, outCatalog);

    for (size_t i = 0u; i < scene->meshes.size(); ++i)
    {
        scene->meshes[i].bboxMin = saved[i].bmin;
        scene->meshes[i].bboxMax = saved[i].bmax;
        scene->meshes[i].hasBounds = saved[i].hasBounds;
    }

    if (ok)
    {
        for (size_t ti = 0u; ti < truths.size(); ++ti)
        {
            const OversizedLodTruth& tr = truths[ti];
            for (size_t vi = 0u; vi < outCatalog->vehicles.size(); ++vi)
            {
                VehicleModel& vm = outCatalog->vehicles[vi];
                if (vm.lodLinkId != tr.lodLinkId)
                    continue;
                vm.bboxMin = tr.trueBMin;
                vm.bboxMax = tr.trueBMax;
                vm.dimensions = {tr.trueWidth, tr.trueHeight, tr.trueLength};
                vm.groundClearanceOffsetY = -tr.trueBMin.y;
                if (!vm.isTwoWheeler &&
                    vm.wheelSpinBones[0] >= 0 && vm.wheelSpinBones[1] >= 0 &&
                    vm.wheelSpinBones[2] >= 0 && vm.wheelSpinBones[3] >= 0)
                {
                    const float fz = 0.5f * ((tr.zIsLong ? vm.wheelHubRestPos[0].z : vm.wheelHubRestPos[0].x) +
                                             (tr.zIsLong ? vm.wheelHubRestPos[1].z : vm.wheelHubRestPos[1].x));
                    const float rz = 0.5f * ((tr.zIsLong ? vm.wheelHubRestPos[2].z : vm.wheelHubRestPos[2].x) +
                                             (tr.zIsLong ? vm.wheelHubRestPos[3].z : vm.wheelHubRestPos[3].x));
                    const float lx = 0.5f * ((tr.zIsLong ? vm.wheelHubRestPos[0].x : vm.wheelHubRestPos[0].z) +
                                             (tr.zIsLong ? vm.wheelHubRestPos[2].x : vm.wheelHubRestPos[2].z));
                    const float rx = 0.5f * ((tr.zIsLong ? vm.wheelHubRestPos[1].x : vm.wheelHubRestPos[1].z) +
                                             (tr.zIsLong ? vm.wheelHubRestPos[3].x : vm.wheelHubRestPos[3].z));
                    vm.wheelbase = ClampF(std::fabs(fz - rz), 1.30f, tr.trueLength);
                    vm.trackWidth = ClampF(std::fabs(rx - lx), 0.80f, tr.trueWidth);
                }
            }
        }
    }

    return ok;
}

} // namespace

MultiCategoryVehicleBank::~MultiCategoryVehicleBank()
{
    Close();
}

void MultiCategoryVehicleBank::Close()
{
    auto closeSlot = [](CategorySlot* s) {
        s->isOpen = false;
        s->path.clear();
        s->file.Close();
        s->streamIndex = StreamIndexTable();
        s->meshHeaders.clear();
        s->materials.clear();
        s->materialAnims.clear();
        s->bitmapStubs.clear();
        s->vehicles.clear();
        s->vehicleShapes.clear();
        s->vehicleFootprints.clear();
    };
    for (uint32_t i = 0u; i < kVehicleArchiveCategoryCount; ++i)
        closeSlot(&slots_[i]);
    closeSlot(&bonusSlot_);
    trafficDpcPath_.clear();
    specDb_ = nullptr;
    sharedCat_ = nullptr;
}

uint32_t MultiCategoryVehicleBank::AttachVehicleShapes(VehicleSpecDatabase* db) const
{
    if (!db)
        return 0u;
    uint32_t filled = 0u;
    for (VehicleSpecEntry& entry : db->entries)
    {
        if (entry.dynNameCrc == 0u)
            continue;
        const auto attachFrom = [&](const CategorySlot& s) {
            for (const NamedVehicleShape& named : s.vehicleShapes)
            {
                if (named.nameCrc != entry.dynNameCrc)
                    continue;
                entry.retailShape = named.shape;
                for (const VehicleFootprint& print : s.vehicleFootprints)
                {
                    if (print.nameCrc != entry.skelNameCrc)
                        continue;
                    entry.retailShape.width = print.width;
                    entry.retailShape.length = print.length;
                    break;
                }
                ++filled;
                return true;
            }
            return false;
        };
        bool found = false;
        for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount && !found; ++c)
            found = attachFrom(slots_[c]);
        if (!found)
            attachFrom(bonusSlot_);
    }
    return filled;
}

bool MultiCategoryVehicleBank::OpenFromGameRoot(const char* gameRootDir,
                                                const VehicleSpecDatabase* specDb,
                                                const SharedArchiveCatalog* sharedCat)
{
    Close();
    if (!gameRootDir || !gameRootDir[0])
        return false;
    specDb_ = specDb;
    sharedCat_ = sharedCat;

    platform::Vfs vfs(gameRootDir);

    uint32_t opened = 0u;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        const VehicleArchiveCategory cat = static_cast<VehicleArchiveCategory>(c);
        std::string resolved;
        if (!vfs.ResolvePath(GetVehicleArchiveCategoryRelPath(cat), &resolved))
            continue;
        if (OpenCategoryArchive(cat, resolved.c_str(), specDb, sharedCat))
            ++opened;
    }

    // Opportunistically index BONUS1.DPC (~150 KB index RAM, so all 78 playable vehicles enumerate immediately)
    // and record TRAFFIC_TM.DPC path if staged (0 retained RAM until requested).
    std::string bonusResolved;
    if (vfs.ResolvePath("DATAS/BONUS1.DPC", &bonusResolved))
    {
        IndexArchiveIntoSlot(&bonusSlot_, VehicleArchiveCategory::Truck,
                             kVehicleArchiveCategoryCount, bonusResolved.c_str());
    }

    std::string trafficResolved;
    if (vfs.ResolvePath("DATAS/TRAFFIC_TM.DPC", &trafficResolved))
        trafficDpcPath_ = trafficResolved;

    return opened > 0u;
}

bool MultiCategoryVehicleBank::OpenBonusAndTrafficArchives(const char* gameRootDir,
                                                           const VehicleSpecDatabase* specDb,
                                                           const SharedArchiveCatalog* sharedCat)
{
    if (!gameRootDir || !gameRootDir[0])
        return false;
    if (specDb)
        specDb_ = specDb;
    if (sharedCat)
        sharedCat_ = sharedCat;

    platform::Vfs vfs(gameRootDir);
    bool anyOpened = false;

    std::string bonusResolved;
    if (vfs.ResolvePath("DATAS/BONUS1.DPC", &bonusResolved))
    {
        if (bonusSlot_.isOpen && bonusSlot_.path == bonusResolved)
        {
            anyOpened = true;
        }
        else if (IndexArchiveIntoSlot(&bonusSlot_, VehicleArchiveCategory::Truck,
                                      kVehicleArchiveCategoryCount, bonusResolved.c_str()))
        {
            anyOpened = true;
        }
    }

    std::string trafficResolved;
    if (vfs.ResolvePath("DATAS/TRAFFIC_TM.DPC", &trafficResolved))
    {
        trafficDpcPath_ = trafficResolved;
        anyOpened = true;
    }
    return anyOpened;
}

bool MultiCategoryVehicleBank::OpenCategoryArchive(VehicleArchiveCategory cat,
                                                   const char* dpcPath,
                                                   const VehicleSpecDatabase* specDb,
                                                   const SharedArchiveCatalog* sharedCat)
{
    const uint32_t cIdx = static_cast<uint32_t>(cat);
    if (cIdx >= kVehicleArchiveCategoryCount || !dpcPath || !dpcPath[0])
        return false;

    if (specDb)
        specDb_ = specDb;
    if (sharedCat)
        sharedCat_ = sharedCat;

    return IndexArchiveIntoSlot(&slots_[cIdx], cat, cIdx, dpcPath);
}

bool MultiCategoryVehicleBank::IndexArchiveIntoSlot(CategorySlot* outSlot,
                                                    VehicleArchiveCategory cat,
                                                    uint32_t cIdx,
                                                    const char* dpcPath) const
{
    if (!outSlot || !dpcPath || !dpcPath[0])
        return false;

    CategorySlot& slot = *outSlot;
    slot = CategorySlot();
    slot.path = dpcPath;
    if (!slot.file.Open(dpcPath))
        return false;
    if (!LoadStreamIndexFromOpenFile(slot.file, &slot.streamIndex) || !slot.streamIndex.valid())
    {
        slot.file.Close();
        return false;
    }

    // Read ONLY the small resident blocks (264..622 KB) into a temporary buffer, parse GameObj_Z / Node_Z /
    // Lod_Z / Skel_Z / UserDefine_Z / Material_Z / header stubs, then discard the temporary buffer so per-archive
    // retained RAM is ~220..260 KB (< 1.8 MiB across all 6 archives!).
    uint64_t resEnd = 0x800u;
    for (size_t bi = 0u; bi < slot.streamIndex.header.blocks.size(); ++bi)
    {
        const StreamBlockHeaderInfo& b = slot.streamIndex.header.blocks[bi];
        const uint64_t e = b.fileOffset + ((static_cast<uint64_t>(b.paddedBytes) + 0x7FFull) & ~0x7FFull);
        if (e > resEnd)
            resEnd = e;
    }
    if (resEnd > 16ull * 1024ull * 1024ull)
    {
        slot.file.Close();
        return false;
    }

    std::vector<uint8_t> resBuf(static_cast<size_t>(resEnd), 0u);
    if (!slot.file.ReadAt(0u, resBuf.data(), resBuf.size()))
    {
        slot.file.Close();
        return false;
    }
    // Zero out +0x720 in the temporary resident buffer so LoadDpcSceneFromMemory / LoadWorldSceneFromMemory
    // parse only the resident blocks without attempting to read the 200+ MB stream tail.
    std::memset(resBuf.data() + 0x720u, 0, 8u);

    DpcScene tempDpc;
    WorldScene tempWorld;
    if (!LoadDpcSceneFromMemory(resBuf.data(), resBuf.size(), &tempDpc) ||
        !LoadWorldSceneFromMemory(resBuf.data(), resBuf.size(), &tempWorld))
    {
        slot.file.Close();
        return false;
    }

    // Extract raw Skel_Z TRUE boneNameCrc (+0xF4) and TRUE parentIndex (+0xE8), plus inline Bitmap_Z offsets.
    std::unordered_map<uint32_t, std::vector<uint32_t>> rawSkelBoneCrcs;
    const bool leg = slot.streamIndex.header.isLegacy07;
    for (size_t bi = 0u; bi < slot.streamIndex.header.blocks.size(); ++bi)
    {
        const StreamBlockHeaderInfo& blk = slot.streamIndex.header.blocks[bi];
        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < blk.objectCount; ++oi)
        {
            const size_t recOff = static_cast<size_t>(blk.fileOffset) + pos;
            if (recOff + kDpcRecHdrBytes > resBuf.size())
                break;
            const uint8_t* rec = resBuf.data() + recOff;
            const uint32_t dsz = ReadLe32(rec + 0x00u);
            const uint32_t hsz = ReadLe32(rec + 0x04u);
            const uint32_t usz = ReadLe32(rec + 0x08u);
            const uint32_t csz = ReadLe32(rec + 0x0Cu);
            const uint32_t cls = ReadLe32(rec + 0x10u);
            const uint32_t lid = ReadLe32(rec + 0x14u);
            if (dsz > resBuf.size() - recOff - kDpcRecHdrBytes || hsz > dsz)
                break;
            pos += kDpcRecHdrBytes + static_cast<size_t>(dsz);

            if (cls == kClassCrcSkelZ && (usz > 0u || csz > 0u))
            {
                std::vector<uint8_t> body;
                if (csz != 0u)
                {
                    body.resize(usz);
                    if (!DpcDecodeRS(rec + kDpcRecHdrBytes + hsz, csz, body.data(), usz))
                        continue;
                }
                else
                {
                    body.assign(rec + kDpcRecHdrBytes + hsz, rec + kDpcRecHdrBytes + hsz + usz);
                }
                std::vector<int32_t> pars;
                std::vector<uint32_t> bcrcs;
                if (ExtractRawSkelBoneMetadata(body.data(), body.size(), &pars, &bcrcs))
                    rawSkelBoneCrcs[lid] = static_cast<std::vector<uint32_t>&&>(bcrcs);
            }
            else if (cls == kClassCrcMeshVolumes && hsz >= 4u && usz > 0u && usz <= 65536u)
            {
                std::vector<uint8_t> body(usz);
                const uint8_t* packed = rec + kDpcRecHdrBytes + hsz;
                const bool ok = (csz != 0u) ? DpcDecodeRS(packed, csz, body.data(), usz)
                                            : (std::memcpy(body.data(), packed, usz) != nullptr);
                NamedVehicleShape named;
                named.nameCrc = ReadLe32(rec + kDpcRecHdrBytes);
                if (ok && usz <= 4096u && ParseVehicleShape(body.data(), body.size(), &named.shape))
                {
                    DpcObjectHeader object;
                    size_t consumed = 0u;
                    if (ParseObjectHeaderPayload(rec + kDpcRecHdrBytes, hsz, &object, &consumed, leg))
                        named.objectRadius = object.bsphereRadius;
                    const uint32_t spheres = ReadLe32(body.data()); // 24 bytes each: centre, radius, two words
                    for (uint32_t k = 0u; k < spheres && 4u + 24u * (k + 1u) <= body.size(); ++k)
                        named.sphereZ += ReadLeF32(body.data() + 4u + 24u * k + 8u) / static_cast<float>(spheres);
                    slot.vehicleShapes.push_back(named);
                }
                VehicleFootprint print;
                print.nameCrc = named.nameCrc;
                if (ok && ParseVehicleFootprint(body.data(), body.size(), &print.width, &print.length))
                    slot.vehicleFootprints.push_back(print);
                SoundTable table;
                table.lodLinkId = lid;
                if (ok && ParseVehicleSoundTable(body.data(), body.size(), table.links))
                    slot.soundTables.push_back(table);
            }
            else if (cls == kClassCrcSoundZ && hsz >= 14u)
            {
                const uint8_t* head = rec + kDpcRecHdrBytes;
                slot.sounds.push_back({lid, ReadLe32(head + 8u), ReadLe32(head + 4u),
                                       static_cast<uint16_t>(head[12] | (head[13] << 8))});
            }
            else if (cls == kClassCrcBitmapZ && hsz > 0u)
            {
                DpcBitmap parsedHdr;
                parsedHdr.linkId = lid;
                if (ParseBitmapHeaderPayload(rec + kDpcRecHdrBytes, hsz, &parsedHdr, leg))
                {
                    BitmapStub stub;
                    stub.linkId = lid;
                    stub.nameCrc = parsedHdr.nameCrc;
                    std::memcpy(stub.rawHeader28, parsedHdr.rawHeader28, sizeof(stub.rawHeader28));
                    if (usz > 0u || csz > 0u)
                    {
                        stub.hasInlineBody = true;
                        stub.inlineBodyOff = static_cast<uint32_t>(recOff + kDpcRecHdrBytes + hsz);
                        stub.inlineUnpSize = usz;
                        stub.inlineCmpSize = csz;
                    }
                    slot.bitmapStubs.push_back(stub);
                }
            }
        }
    }

    slot.meshHeaders.reserve(tempDpc.meshes.size());
    for (size_t i = 0u; i < tempDpc.meshes.size(); ++i)
    {
        CompactMeshStub ms;
        ms.linkId = tempDpc.meshes[i].linkId;
        ms.nameCrc = tempDpc.meshes[i].header.nameCrc;
        ms.objectFlags = tempDpc.meshes[i].header.objectFlags;
        slot.meshHeaders.push_back(ms);
        for (const DpcNamedPoint& point : tempDpc.meshes[i].namedPoints)
            slot.meshPoints.push_back({ms.linkId, point});
        for (const DpcNamedBox& box : tempDpc.meshes[i].namedBoxes)
            slot.meshBoxes.push_back({ms.linkId, box});
    }
    std::sort(slot.meshHeaders.begin(), slot.meshHeaders.end(),
              [](const CompactMeshStub& a, const CompactMeshStub& b) { return a.linkId < b.linkId; });
    std::stable_sort(slot.meshPoints.begin(), slot.meshPoints.end(),
                     [](const MeshPoint& a, const MeshPoint& b) { return a.meshLinkId < b.meshLinkId; });
    FitToSize(slot.meshPoints);
    FitToSize(slot.meshBoxes);

    slot.materials = tempDpc.materials;
    std::sort(slot.materials.begin(), slot.materials.end(),
              [](const DpcMaterial& a, const DpcMaterial& b) { return a.linkId < b.linkId; });

    slot.materialAnims.reserve(tempWorld.materialAnims.size());
    for (size_t i = 0u; i < tempWorld.materialAnims.size(); ++i)
    {
        if (tempWorld.materialAnims[i].matLinkId != 0u)
        {
            CompactMaterialAnim ma;
            ma.animLinkId = tempWorld.materialAnims[i].animLinkId;
            ma.matLinkId = tempWorld.materialAnims[i].matLinkId;
            slot.materialAnims.push_back(ma);
        }
    }
    std::sort(slot.materialAnims.begin(), slot.materialAnims.end(),
              [](const CompactMaterialAnim& a, const CompactMaterialAnim& b) { return a.animLinkId < b.animLinkId; });

    std::sort(slot.bitmapStubs.begin(), slot.bitmapStubs.end(),
              [](const BitmapStub& a, const BitmapStub& b) { return a.linkId < b.linkId; });

    std::sort(slot.sounds.begin(), slot.sounds.end(),
              [](const SoundStub& a, const SoundStub& b) { return a.linkId < b.linkId; });
    FitToSize(slot.sounds);

    // Index every playable vehicle GameObj_Z in the archive.
    for (size_t gi = 0u; gi < tempWorld.gameObjs.size(); ++gi)
    {
        const WorldGameObj& go = tempWorld.gameObjs[gi];
        const DpcSkel* foundSkel = nullptr;
        uint32_t skelLodLink = 0u;

        for (size_t ei = 0u; ei < go.entries.size() && !foundSkel; ++ei)
        {
            const WorldGameObjEntry& ent = go.entries[ei];
            for (size_t oi = 0u; oi < ent.objectLinkIds.size(); ++oi)
            {
                const WorldNode* n = tempWorld.FindNode(ent.objectLinkIds[oi]);
                if (!n)
                    continue;
                if (const WorldLodData* ld = tempWorld.FindLodData(n->objectDatasLinkId))
                {
                    for (size_t pi = 0u; pi < ld->partDataLinkIds.size(); ++pi)
                    {
                        const DpcSkel* s = tempDpc.FindSkel(ld->partDataLinkIds[pi]);
                        if (s && s->bones.size() >= 4u)
                        {
                            foundSkel = s;
                            skelLodLink = n->objectLinkId;
                            break;
                        }
                    }
                }
                if (foundSkel)
                    break;
            }
        }
        if (!foundSkel)
            continue;

        IndexedCategoryVehicle veh;
        veh.category = cat;
        veh.categoryIndex = cIdx;
        veh.entryIndex = static_cast<uint32_t>(slot.vehicles.size());
        veh.gameObjLinkId = go.linkId;
        veh.gameObjNameCrc = go.nameCrc;
        veh.skelLodLinkId = skelLodLink;
        veh.skelLinkId = foundSkel->linkId;
        veh.skel = *foundSkel;

        // Parse UserDefine_Z bone-to-mesh attachment rules BEFORE replacing bone.nameCrc (which holds userDefineLinkId)
        // with the bone's TRUE Zouna Name_Z CRC, and identify the exact FORK / STEER bone pivot!
        std::string inferredStem;
        for (size_t bi = 0u; bi < foundSkel->bones.size(); ++bi)
        {
            const uint32_t udLink = foundSkel->bones[bi].nameCrc;
            if (const WorldUserDefine* ud = tempWorld.FindUserDefine(udLink))
            {
                if (inferredStem.empty())
                {
                    const char* kMarkers[3] = {"_HULL", "_Wheel", "_WHEEL"};
                    for (int mk = 0; mk < 3 && inferredStem.empty(); ++mk)
                    {
                        const size_t mp = ud->text.find(kMarkers[mk]);
                        if (mp != std::string::npos && mp > 0u)
                        {
                            size_t q = mp;
                            while (q > 0u && ud->text[q - 1u] != '"' && ud->text[q - 1u] != ' ' &&
                                   ud->text[q - 1u] != '\t' && ud->text[q - 1u] != '\r' && ud->text[q - 1u] != '\n')
                            {
                                --q;
                            }
                            if (mp > q)
                                inferredStem = ud->text.substr(q, mp - q);
                        }
                    }
                }
                ParseVehicleBoneUserDefineRules(static_cast<uint16_t>(bi), ud->text, &veh.boneRules, &veh.looseRules);
            }
        }

        const auto crcIt = rawSkelBoneCrcs.find(foundSkel->linkId);
        if (crcIt != rawSkelBoneCrcs.end())
        {
            for (size_t bi = 0u; bi < veh.skel.bones.size() && bi < crcIt->second.size(); ++bi)
                veh.skel.bones[bi].nameCrc = crcIt->second[bi];
        }

        // Collect per-LOD Mesh_Z linkIds AND V:LINKB sub-LOD -> Skin_Z -> Mesh_Z shock/link parts!
        for (int lodNum = 1; lodNum <= 4; ++lodNum)
        {
            char tokA[16];
            char tokB[24];
            std::snprintf(tokA, sizeof(tokA), "LOD%d", lodNum);
            std::snprintf(tokB, sizeof(tokB), "GAMEOBJECTS%d", lodNum);
            for (size_t ei = 0u; ei < go.entries.size(); ++ei)
            {
                const WorldGameObjEntry& ent = go.entries[ei];
                if (ent.name.find(tokA) == std::string::npos && ent.name.find(tokB) == std::string::npos)
                    continue;
                for (size_t oi = 0u; oi < ent.objectLinkIds.size(); ++oi)
                {
                    const WorldNode* n = tempWorld.FindNode(ent.objectLinkIds[oi]);
                    if (!n)
                        continue;
                    if (FindMeshStub(slot, n->objectLinkId) != nullptr)
                    {
                        veh.lodMeshLinkIds[lodNum - 1].push_back(n->objectLinkId);
                        continue;
                    }
                    const DpcLod* subLod = tempDpc.FindLod(n->objectLinkId);
                    if (!subLod || subLod->linkId == skelLodLink)
                        continue;
                    CategorySubSkinPart ssp;
                    ssp.lodNumber = static_cast<uint8_t>(lodNum);
                    ssp.lodNameCrc = subLod->header.nameCrc;

                    const DpcSkel* subSkel = tempDpc.FindSkel(subLod->skelLinkId);
                    if (const WorldLodData* ld = tempWorld.FindLodData(subLod->header.datasLinkId))
                    {
                        for (size_t pi = 0u; pi < ld->partDataLinkIds.size() && !subSkel; ++pi)
                            subSkel = tempDpc.FindSkel(ld->partDataLinkIds[pi]);
                    }
                    if (subSkel)
                        ssp.namedPoints = subSkel->namedPoints;
                    // Skin sections name a material; the skeleton lists which material of that name it uses.
                    const auto sectionMaterial = [&](uint32_t nameCrc) -> uint32_t {
                        if (!subSkel)
                            return 0u;
                        for (const uint32_t link : subSkel->materialLinkIds)
                        {
                            const DpcMaterial* m = FindSlotMaterial(slot, ResolveSlotMaterialAnim(slot, link));
                            if (link == nameCrc || (m && m->nameCrc == nameCrc))
                                return link;
                        }
                        return 0u;
                    };

                    for (size_t pi = 0u; pi < subLod->partLinkIds.size(); ++pi)
                    {
                        const uint32_t pl = subLod->partLinkIds[pi];
                        const DpcSkin* subSkin = tempDpc.FindSkin(pl);
                        if (!subSkin)
                        {
                            if (FindMeshStub(slot, pl) != nullptr)
                                ssp.skinMeshes.push_back({pl, 0u, {}});
                            continue;
                        }
                        if (ssp.skinNameCrc == 0u)
                            ssp.skinNameCrc = subSkin->header.nameCrc;
                        for (size_t smi = 0u; smi < subSkin->meshLinkIds.size(); ++smi)
                        {
                            CategorySubSkinPart::SkinMesh sm;
                            sm.meshLinkId = subSkin->meshLinkIds[smi];
                            if (FindMeshStub(slot, sm.meshLinkId) == nullptr)
                                continue;
                            for (const DpcSkinMeshBinding& binding : subSkin->bindings)
                            {
                                if (binding.meshLinkId != sm.meshLinkId)
                                    continue;
                                for (const DpcSkinSection& section : binding.sections)
                                {
                                    sm.sectionMatLinkIds.push_back(sectionMaterial(section.skelMaterialIndex));
                                    for (uint32_t k = 0u; k < 21u && section.bonePalette[k] != -2; ++k)
                                    {
                                        if (static_cast<uint32_t>(section.bonePalette[k]) == kBoneCrcStretchHead)
                                            sm.stretchSlots |= 1u << k;
                                    }
                                }
                            }
                            ssp.skinMeshes.push_back(sm);
                        }
                    }
                    for (const CategorySubSkinPart::SkinMesh& sm : ssp.skinMeshes)
                        veh.lodMeshLinkIds[lodNum - 1].push_back(sm.meshLinkId);
                    if (!ssp.skinMeshes.empty())
                        veh.subSkinParts.push_back(static_cast<CategorySubSkinPart&&>(ssp));
                }
            }
        }

        // Match against VehicleSpecDatabase if provided.
        const VehicleSpecEntry* matchedSpec = nullptr;
        if (specDb_)
        {
            int32_t sIdx = specDb_->FindEntryByAnyCrc(go.nameCrc);
            if (sIdx < 0 && foundSkel->nameCrc != 0u)
                sIdx = specDb_->FindEntryByAnyCrc(foundSkel->nameCrc);
            if (sIdx < 0 && skelLodLink != 0u)
            {
                if (const DpcLod* sl = tempDpc.FindLod(skelLodLink))
                    sIdx = specDb_->FindEntryByAnyCrc(sl->header.nameCrc);
            }
            if (sIdx >= 0)
            {
                veh.matchedSpecIndex = sIdx;
                matchedSpec = specDb_->GetEntry(sIdx);
                if (matchedSpec)
                    veh.specMeshId = matchedSpec->meshId;
            }
        }
        if (veh.specMeshId.empty() && !inferredStem.empty())
            veh.specMeshId = std::string("MESH_ID_") + inferredStem;
        if (cIdx >= kVehicleArchiveCategoryCount && matchedSpec != nullptr)
        {
            if (matchedSpec->vehClass == "BIKE")        veh.category = VehicleArchiveCategory::Bike;
            else if (matchedSpec->vehClass == "QUAD")   veh.category = VehicleArchiveCategory::Quad;
            else if (matchedSpec->vehClass == "BUGGY")  veh.category = VehicleArchiveCategory::Buggy;
            else if (matchedSpec->vehClass == "MUSCLE") veh.category = VehicleArchiveCategory::Muscle;
            else if (matchedSpec->vehClass == "SUV")    veh.category = VehicleArchiveCategory::Suv;
            else                                        veh.category = VehicleArchiveCategory::Truck;
        }

        for (uint32_t l = 0u; l < kVehicleLiveryCount; ++l)
            veh.liveryDiffuseBmpLinkIds[l] = FindLiveryBitmap(slot, tempDpc, veh, l);

        veh.driverClass = DriverClassOf(matchedSpec && !matchedSpec->category.empty()
                                            ? matchedSpec->category : GetVehicleArchiveCategoryName(cat));

        slot.vehicles.push_back(static_cast<IndexedCategoryVehicle&&>(veh));
    }

    if (slot.vehicles.empty())
    {
        slot.file.Close();
        return false;
    }

    slot.isOpen = true;
    return true;
}

namespace
{

constexpr uint32_t kLiveryLevels = 3u, kMostLiveries = 99u;

struct LiveryNames // CRCs, for FindLiveryBitmap
{
    uint32_t crc[kMostLiveries * kLiveryLevels];
    LiveryNames()
    {
        for (uint32_t i = 0u; i < kMostLiveries * kLiveryLevels; ++i)
        {
            char name[24];
            std::snprintf(name, sizeof(name), "LIVERY_%02u_LOD%u", static_cast<unsigned>(i / kLiveryLevels + 1u),
                          static_cast<unsigned>(i % kLiveryLevels + 1u));
            crc[i] = DpcNameId(name);
        }
    }
};

} // namespace

// The hull's painted material names a placeholder bitmap, plain white; the game replaces it with one of the vehicle's MaterialObj_Z,
// which has the name of its game object (0x0067A7F0). In it the game looks for "LIVERY_<livery + 1>_LOD<level>" by bisection
// (0x006A2A00, 0x007B79B0): the links stand in the order of the CRCs of these names. The names of the picture files say nothing:
// in 16 of the 75 vehicles their numbers do not follow the liveries.
uint32_t MultiCategoryVehicleBank::FindLiveryBitmap(const CategorySlot& slot, const DpcScene& resident,
                                                    const IndexedCategoryVehicle& veh, uint32_t livery)
{
    static const LiveryNames names; // the same for all vehicles
    for (const DpcMaterialObj& mo : resident.materialObjs)
    {
        if (veh.gameObjNameCrc == 0u || mo.nameCrc != veh.gameObjNameCrc || mo.entries.empty())
            continue;
        const std::vector<uint32_t>& links = mo.entries[0].linkIds;
        const uint32_t liveries = static_cast<uint32_t>(links.size()) / kLiveryLevels;
        if (links.size() % kLiveryLevels != 0u || livery >= liveries || liveries > kMostLiveries)
            return 0u;
        for (uint32_t level = 0u; level < 2u; ++level) // the second is half as large
        {
            const uint32_t wanted = names.crc[livery * kLiveryLevels + level];
            uint32_t before = 0u;
            for (uint32_t i = 0u; i < links.size(); ++i)
                before += names.crc[i] < wanted ? 1u : 0u;
            const DpcMaterial* mat = FindSlotMaterial(slot, ResolveSlotMaterialAnim(slot, links[before]));
            if (mat && mat->textureLinkIds[0] != 0u)
                return mat->textureLinkIds[0];
        }
        return 0u;
    }
    return 0u;
}

bool MultiCategoryVehicleBank::IsCategoryOpen(VehicleArchiveCategory cat) const
{
    const uint32_t c = static_cast<uint32_t>(cat);
    return c < kVehicleArchiveCategoryCount && slots_[c].isOpen;
}

uint32_t MultiCategoryVehicleBank::openCategoryCount() const
{
    uint32_t n = 0u;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        if (slots_[c].isOpen)
            ++n;
    }
    return n;
}

uint32_t MultiCategoryVehicleBank::categoryVehicleCount(VehicleArchiveCategory cat) const
{
    const uint32_t c = static_cast<uint32_t>(cat);
    return (c < kVehicleArchiveCategoryCount && slots_[c].isOpen)
        ? static_cast<uint32_t>(slots_[c].vehicles.size())
        : 0u;
}

uint32_t MultiCategoryVehicleBank::totalVehicleCount() const
{
    uint32_t total = 0u;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        if (slots_[c].isOpen)
            total += static_cast<uint32_t>(slots_[c].vehicles.size());
    }
    return total;
}

uint32_t MultiCategoryVehicleBank::matchedSpecVehicleCount() const
{
    uint32_t matched = 0u;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        if (!slots_[c].isOpen)
            continue;
        for (size_t i = 0u; i < slots_[c].vehicles.size(); ++i)
        {
            if (slots_[c].vehicles[i].matchedSpecIndex >= 0)
                ++matched;
        }
    }
    return matched;
}

size_t MultiCategoryVehicleBank::estimatedIndexMemoryBytes() const
{
    size_t total = sizeof(*this);
    auto addSlotBytes = [](const CategorySlot& s) -> size_t {
        if (!s.isOpen)
            return 0u;
        size_t bytes = s.path.size() + s.streamIndex.EstimatedMemoryBytes();
        bytes += s.meshHeaders.size() * sizeof(CompactMeshStub);
        bytes += s.meshPoints.size() * sizeof(MeshPoint);
        bytes += s.meshBoxes.size() * sizeof(MeshBox);
        bytes += s.materials.size() * sizeof(DpcMaterial);
        bytes += s.materialAnims.size() * sizeof(CompactMaterialAnim);
        bytes += s.bitmapStubs.size() * sizeof(BitmapStub);
        bytes += s.sounds.size() * sizeof(SoundStub) + s.soundTables.size() * sizeof(SoundTable);
        for (size_t v = 0u; v < s.vehicles.size(); ++v)
        {
            const IndexedCategoryVehicle& iv = s.vehicles[v];
            bytes += sizeof(IndexedCategoryVehicle) + iv.specMeshId.size();
            bytes += iv.skel.bones.size() * sizeof(DpcSkelBone);
            bytes += iv.boneRules.size() * sizeof(CategoryBonePartRule) + iv.looseRules.size() * sizeof(VehicleLooseRule);
            bytes += iv.subSkinParts.size() * sizeof(CategorySubSkinPart);
            for (size_t si = 0u; si < iv.subSkinParts.size(); ++si)
            {
                bytes += iv.subSkinParts[si].namedPoints.size() * sizeof(DpcNamedPoint);
                for (const CategorySubSkinPart::SkinMesh& sm : iv.subSkinParts[si].skinMeshes)
                    bytes += sizeof(sm) + sm.sectionMatLinkIds.size() * sizeof(uint32_t);
            }
            for (int l = 0; l < 4; ++l)
                bytes += iv.lodMeshLinkIds[l].size() * sizeof(uint32_t);
        }
        return bytes;
    };
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
        total += addSlotBytes(slots_[c]);
    total += addSlotBytes(bonusSlot_) + trafficDpcPath_.size();
    return total;
}

const IndexedCategoryVehicle* MultiCategoryVehicleBank::GetVehicleEntry(VehicleArchiveCategory cat,
                                                                        uint32_t entryIdx) const
{
    const uint32_t c = static_cast<uint32_t>(cat);
    if (c >= kVehicleArchiveCategoryCount || !slots_[c].isOpen || entryIdx >= slots_[c].vehicles.size())
        return nullptr;
    return &slots_[c].vehicles[entryIdx];
}

bool MultiCategoryVehicleBank::GetPlayableVehicleDescriptor(uint32_t globalIdx,
                                                            PlayableVehicleDescriptor* out) const
{
    if (!out)
        return false;
    *out = PlayableVehicleDescriptor();

    const IndexedCategoryVehicle* veh = nullptr;
    bool isBonus = false;
    VehicleArchiveCategory cat = VehicleArchiveCategory::Bike;
    uint32_t localIdx = 0u;

    uint32_t running = 0u;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        if (!slots_[c].isOpen)
            continue;
        const uint32_t cnt = static_cast<uint32_t>(slots_[c].vehicles.size());
        if (globalIdx < running + cnt)
        {
            localIdx = globalIdx - running;
            cat = static_cast<VehicleArchiveCategory>(c);
            veh = &slots_[c].vehicles[localIdx];
            break;
        }
        running += cnt;
    }

    if (!veh)
    {
        const uint32_t bCnt = bonusVehicleCount();
        if (globalIdx < running + bCnt)
        {
            isBonus = true;
            localIdx = globalIdx - running;
            veh = &bonusSlot_.vehicles[localIdx];
            cat = veh->category;
        }
    }

    if (!veh)
        return false;

    uint32_t meshIdCrc = 0u;
    if (specDb_ && veh->matchedSpecIndex >= 0)
    {
        if (const VehicleSpecEntry* se = specDb_->GetEntry(veh->matchedSpecIndex))
            meshIdCrc = se->meshIdCrc;
    }
    if (meshIdCrc == 0u && !veh->specMeshId.empty())
        meshIdCrc = DpcNameId(veh->specMeshId.c_str());
    if (meshIdCrc == 0u)
        meshIdCrc = (veh->gameObjNameCrc != 0u) ? veh->gameObjNameCrc : veh->skel.nameCrc;

    out->globalIdx = globalIdx;
    out->isBonus = isBonus;
    out->category = cat;
    out->localIdx = localIdx;
    out->meshIdNameCrc = meshIdCrc;
    out->specDbIndex = veh->matchedSpecIndex;
    out->specMeshId = veh->specMeshId;
    out->driverClass = veh->driverClass;
    const VehicleSpecEntry* entry = specDb_ ? specDb_->GetEntry(veh->matchedSpecIndex) : nullptr;
    const CategorySlot& owner = isBonus ? bonusSlot_ : slots_[static_cast<uint32_t>(cat)];
    for (const NamedVehicleShape& named : owner.vehicleShapes)
        if (entry && entry->dynNameCrc != 0u && named.nameCrc == entry->dynNameCrc)
        {
            out->objectRadius = named.objectRadius;
            out->collisionCenterZ = named.sphereZ;
        }
    return true;
}

bool MultiCategoryVehicleBank::GetPlayableVehicleSounds(uint32_t globalIdx, VehicleSoundSource* out) const
{
    *out = VehicleSoundSource();
    PlayableVehicleDescriptor desc;
    if (!GetPlayableVehicleDescriptor(globalIdx, &desc))
        return false;
    const CategorySlot& slot = desc.isBonus ? bonusSlot_ : slots_[static_cast<uint32_t>(desc.category)];
    const uint32_t lod = slot.vehicles[desc.localIdx].skelLodLinkId;
    const auto table = std::find_if(slot.soundTables.begin(), slot.soundTables.end(),
                                    [lod](const SoundTable& t) { return t.lodLinkId == lod; });
    if (table == slot.soundTables.end())
        return false;
    out->archivePath = slot.path.c_str();
    out->index = &slot.streamIndex;
    for (uint32_t key = 0u; key < kVehicleSoundTableKeys; ++key)
    {
        const auto sound = std::lower_bound(slot.sounds.begin(), slot.sounds.end(), table->links[key],
                                            [](const SoundStub& s, uint32_t link) { return s.linkId < link; });
        if (table->links[key] != 0u && sound != slot.sounds.end() && sound->linkId == table->links[key])
            out->sounds[key] = {sound->linkId, sound->bytes, sound->sampleRate, sound->flags};
    }
    return true;
}

int32_t MultiCategoryVehicleBank::FindPlayableVehicleBySpecIndex(int32_t specDbIndex) const
{
    if (specDbIndex < 0)
        return -1;
    const uint32_t total = playableVehicleCount();
    PlayableVehicleDescriptor desc;
    for (uint32_t gi = 0u; gi < total; ++gi)
    {
        if (GetPlayableVehicleDescriptor(gi, &desc) && desc.specDbIndex == specDbIndex)
            return static_cast<int32_t>(gi);
    }
    return -1;
}

int32_t MultiCategoryVehicleBank::FindPlayableVehicleByMeshCrc(uint32_t crc) const
{
    if (crc == 0u)
        return -1;
    const uint32_t total = playableVehicleCount();
    PlayableVehicleDescriptor desc;

    // Pass 1: exact MESH_ID_* CRC match.
    for (uint32_t gi = 0u; gi < total; ++gi)
    {
        if (GetPlayableVehicleDescriptor(gi, &desc) && desc.meshIdNameCrc == crc)
            return static_cast<int32_t>(gi);
    }

    // Pass 2: secondary GameObj / Skel / shortName / dynName / linkId CRC match.
    for (uint32_t gi = 0u; gi < total; ++gi)
    {
        if (!GetPlayableVehicleDescriptor(gi, &desc))
            continue;
        const IndexedCategoryVehicle* veh = desc.isBonus
            ? GetBonusVehicleEntry(desc.localIdx)
            : GetVehicleEntry(desc.category, desc.localIdx);
        if (!veh)
            continue;
        if (veh->gameObjNameCrc == crc || veh->skel.nameCrc == crc ||
            veh->gameObjLinkId == crc || veh->skelLodLinkId == crc || veh->skelLinkId == crc)
        {
            return static_cast<int32_t>(gi);
        }
        if (specDb_ && veh->matchedSpecIndex >= 0)
        {
            if (const VehicleSpecEntry* se = specDb_->GetEntry(veh->matchedSpecIndex))
            {
                if (se->shortNameCrc == crc || se->skelNameCrc == crc || se->dynNameCrc == crc)
                    return static_cast<int32_t>(gi);
            }
        }
    }
    return -1;
}

bool MultiCategoryVehicleBank::CastFromLevel(uint32_t globalIdx, CategoryVehicleLod level, DpcScene* scene,
                                             VehicleCatalog* catalog) const
{
    PlayableVehicleDescriptor desc;
    if (!scene || !catalog || catalog->vehicles.size() != 1u || catalog->vehicles[0].rig.parts.empty() ||
        !GetPlayableVehicleDescriptor(globalIdx, &desc))
        return false;
    const uint32_t tag = desc.isBonus ? kVehicleArchiveCategoryCount : static_cast<uint32_t>(desc.category);
    const CategorySlot& slot = desc.isBonus ? bonusSlot_ : slots_[tag];
    if (!slot.isOpen || desc.localIdx >= slot.vehicles.size() ||
        slot.vehicles[desc.localIdx].lodMeshLinkIds[static_cast<size_t>(level) - 1u].empty())
        return false;
    DpcScene low;
    VehicleCatalog lowCatalog;
    if (!AppendSlotVehicleToScene(slot, tag, desc.localIdx, &low, level, kNoTextures, kNoTextures, 0u) ||
        !BuildCatalogPreservingOversizedVehicleBounds(&low, &lowCatalog) || lowCatalog.vehicles.size() != 1u || low.skins.size() != 1u ||
        scene->skins.size() != 1u || scene->skels.empty() || low.skels.empty() ||
        low.skels[0].bones.size() != scene->skels[0].bones.size())
        return false;
    VehicleModel& model = catalog->vehicles[0];
    const VehicleModel& lowModel = lowCatalog.vehicles[0];
    uint32_t material = 0u;
    const auto old = [&](const DpcMesh& m) {
        return std::find(model.meshLinkIds.begin(), model.meshLinkIds.end(), m.linkId) != model.meshLinkIds.end();
    };
    for (const DpcMesh& m : scene->meshes)
        if (material == 0u && old(m) && !m.groups.empty())
            material = m.groups[0].materialLinkId; // one of the scene's
    scene->meshes.erase(std::remove_if(scene->meshes.begin(), scene->meshes.end(), old), scene->meshes.end());

    model.meshLinkIds.clear();
    model.meshIndices.clear();
    for (const uint32_t link : lowModel.meshLinkIds)
    {
        DpcMesh mesh = *low.FindMesh(link);
        for (DpcDrawGroup& g : mesh.groups)
            g.materialLinkId = material;
        while (scene->FindMesh(mesh.linkId))
            ++mesh.linkId;
        model.meshLinkIds.push_back(mesh.linkId);
        model.meshIndices.push_back(static_cast<uint32_t>(scene->meshes.size()));
        scene->meshes.push_back(static_cast<DpcMesh&&>(mesh));
    }
    model.sectionPalettes = lowModel.sectionPalettes;
    DpcSkin& skin = scene->skins[0];
    skin.meshLinkIds = model.meshLinkIds;
    skin.bindings = low.skins[0].bindings;
    for (size_t i = 0u; i < skin.bindings.size() && i < model.meshLinkIds.size(); ++i)
        skin.bindings[i].meshLinkId = model.meshLinkIds[i];
    return true;
}

bool MultiCategoryVehicleBank::StreamSinglePlayableVehicleScene(uint32_t globalIdx,
                                                                DpcScene* outScene,
                                                                VehicleCatalog* outCatalog,
                                                                int32_t* outSpecIndex,
                                                                uint32_t maxSceneBytes,
                                                                CategoryVehicleLod preferredLod,
                                                                uint32_t livery,
                                                                uint32_t maxDiffuseDim,
                                                                uint32_t maxAuxTextureDim) const
{
    if (!outScene)
        return false;
    *outScene = DpcScene();
    if (outCatalog)
        *outCatalog = VehicleCatalog();
    if (outSpecIndex)
        *outSpecIndex = -1;

    PlayableVehicleDescriptor desc;
    if (!GetPlayableVehicleDescriptor(globalIdx, &desc))
        return false;

    const CategorySlot* slot = nullptr;
    uint32_t slotTag = 0u;
    if (desc.isBonus)
    {
        slot = &bonusSlot_;
        slotTag = kVehicleArchiveCategoryCount;
    }
    else
    {
        const uint32_t cIdx = static_cast<uint32_t>(desc.category);
        if (cIdx >= kVehicleArchiveCategoryCount || !slots_[cIdx].isOpen)
            return false;
        slot = &slots_[cIdx];
        slotTag = cIdx;
    }

    if (!slot || !slot->isOpen || desc.localIdx >= slot->vehicles.size())
        return false;

    // Stream full geometry + initial bitmaps (512 diffuse / 256 aux), then backfill & progressively trim
    // bitmaps (512 -> 256 -> 128 -> 64, auxiliary maps before slot-0 diffuse) so 100% of diffuse textures
    // stay present while total scene + GXM metadata footprint stays strictly <= maxSceneBytes!
    if (!AppendSlotVehicleToScene(*slot, slotTag, desc.localIdx, outScene,
                                  preferredLod, maxDiffuseDim, maxAuxTextureDim, 0u, nullptr, livery))
    {
        return false;
    }

    // Backfill any still-missing external shared bitmaps (pre-trimming to 512 diffuse / 256 aux).
    if (sharedCat_)
    {
        for (size_t mi = 0u; mi < outScene->materials.size(); ++mi)
        {
            const DpcMaterial& mat = outScene->materials[mi];
            for (int s = 0; s < 8; ++s)
            {
                const uint32_t tlid = mat.textureLinkIds[s];
                if (tlid == 0u || outScene->FindBitmap(tlid) != nullptr)
                    continue;
                DpcBitmap bmp;
                if (sharedCat_->FetchBitmapByLinkId(tlid, &bmp))
                {
                    TrimDpcBitmapToMaxDimension(&bmp, (s == 0) ? maxDiffuseDim : maxAuxTextureDim);
                    outScene->bitmaps.push_back(static_cast<DpcBitmap&&>(bmp));
                }
            }
        }
    }

    if (maxSceneBytes > 0u)
    {
        std::unordered_set<uint32_t> slot0DiffuseIds;
        for (size_t mi = 0u; mi < outScene->materials.size(); ++mi)
        {
            if (outScene->materials[mi].textureLinkIds[0] != 0u)
                slot0DiffuseIds.insert(outScene->materials[mi].textureLinkIds[0]);
        }

        // Reserve space for EngineBitmap (0x30), EngineMaterial (0xC4), and GxmDrawSubmesh (~0x60) records
        // so BOTH CPU DpcScene and uploaded GxmUploadedScene footprints stay strictly <= maxSceneBytes.
        uint32_t submeshEst = 0u;
        for (size_t mi = 0u; mi < outScene->meshes.size(); ++mi)
            submeshEst += static_cast<uint32_t>(outScene->meshes[mi].groups.size());
        const uint32_t metaOverhead =
            static_cast<uint32_t>(outScene->bitmaps.size() * 0x30u +
                                  outScene->materials.size() * 0xC4u +
                                  submeshEst * 0x60u +
                                  outScene->skels.size() * 0x100u);
        const uint32_t targetPayloadCap = (maxSceneBytes > metaOverhead + 16384u)
            ? (maxSceneBytes - metaOverhead)
            : maxSceneBytes;

        uint32_t meshB = 0u, bmpB = 0u, totB = 0u;
        ComputeDpcSceneMemoryFootprint(*outScene, &meshB, &bmpB, &totB);

        struct TrimStage
        {
            bool diffusePass;
            uint32_t maxDim;
        };
        const TrimStage kStages[6] = {
            {false, 256u}, // Aux -> 256
            {false, 128u}, // Aux -> 128
            {true,  256u}, // Diffuse -> 256
            {false,  64u}, // Aux -> 64
            {true,  128u}, // Diffuse -> 128
            {true,   64u}, // Diffuse -> 64
        };
        for (int st = 0; st < 6 && totB > targetPayloadCap; ++st)
        {
            for (size_t bi = 0u; bi < outScene->bitmaps.size() && totB > targetPayloadCap; ++bi)
            {
                DpcBitmap& bm = outScene->bitmaps[bi];
                const bool isDiff = (slot0DiffuseIds.find(bm.linkId) != slot0DiffuseIds.end());
                if (isDiff != kStages[st].diffusePass)
                    continue;
                const size_t oldSz = bm.pixels.size();
                if (TrimDpcBitmapToMaxDimension(&bm, kStages[st].maxDim))
                    totB -= static_cast<uint32_t>(oldSz - bm.pixels.size());
            }
        }

        // Last-resort safeguard if an unmipmapped optional auxiliary map still pushes totB > maxSceneBytes:
        if (totB > maxSceneBytes)
        {
            for (size_t bi = outScene->bitmaps.size(); bi > 0u && totB > maxSceneBytes; --bi)
            {
                const DpcBitmap& bm = outScene->bitmaps[bi - 1u];
                if (slot0DiffuseIds.find(bm.linkId) != slot0DiffuseIds.end())
                    continue;
                totB -= static_cast<uint32_t>(bm.pixels.size());
                outScene->bitmaps.erase(outScene->bitmaps.begin() + static_cast<ptrdiff_t>(bi - 1u));
            }
        }

        ComputeDpcSceneMemoryFootprint(*outScene, &meshB, &bmpB, &totB);
        if (totB > maxSceneBytes)
            return false;
    }

    VehicleCatalog localCat;
    VehicleCatalog* catDst = outCatalog ? outCatalog : &localCat;
    if (!BuildCatalogPreservingOversizedVehicleBounds(outScene, catDst) || catDst->vehicles.empty())
        return false;

    const IndexedCategoryVehicle& veh = slot->vehicles[desc.localIdx];
    if (outSpecIndex)
        *outSpecIndex = veh.matchedSpecIndex;

    return true;
}

uint32_t MultiCategoryVehicleBank::bonusVehicleCount() const
{
    return bonusSlot_.isOpen ? static_cast<uint32_t>(bonusSlot_.vehicles.size()) : 0u;
}

const IndexedCategoryVehicle* MultiCategoryVehicleBank::GetBonusVehicleEntry(uint32_t entryIdx) const
{
    if (!bonusSlot_.isOpen || entryIdx >= bonusSlot_.vehicles.size())
        return nullptr;
    return &bonusSlot_.vehicles[entryIdx];
}

bool MultiCategoryVehicleBank::StreamBonusVehicle(uint32_t entryIdx,
                                                  DpcScene* outScene,
                                                  VehicleCatalog* outCatalog,
                                                  CategoryVehicleLod preferredLod,
                                                  uint32_t maxDiffuseDim,
                                                  uint32_t maxAuxTextureDim) const
{
    if (!outScene || !bonusSlot_.isOpen || entryIdx >= bonusSlot_.vehicles.size())
        return false;
    *outScene = DpcScene();
    if (!AppendSlotVehicleToScene(bonusSlot_, kVehicleArchiveCategoryCount, entryIdx, outScene,
                                  preferredLod, maxDiffuseDim, maxAuxTextureDim, 0u))
    {
        return false;
    }
    if (outCatalog)
    {
        if (!BuildCatalogPreservingOversizedVehicleBounds(outScene, outCatalog) || outCatalog->vehicles.empty())
            return false;
    }
    return true;
}

bool MultiCategoryVehicleBank::LoadTrafficArchiveCatalog(DpcScene* outScene,
                                                         VehicleCatalog* outCatalog,
                                                         uint32_t maxDiffuseDim) const
{
    if (!outScene || !outCatalog || trafficDpcPath_.empty())
        return false;
    *outScene = DpcScene();
    *outCatalog = VehicleCatalog();
    if (LoadDpcSceneFromFile(trafficDpcPath_.c_str(), outScene))
    {
        if (maxDiffuseDim > 0u)
        {
            for (size_t i = 0u; i < outScene->bitmaps.size(); ++i)
                TrimDpcBitmapToMaxDimension(&outScene->bitmaps[i], maxDiffuseDim);
        }
        if (sharedCat_)
            sharedCat_->BackfillMissingSceneBitmaps(outScene, 32u, 4u * 1024u * 1024u);
        if (BuildVehicleCatalog(*outScene, outCatalog) && !outCatalog->vehicles.empty())
            return true;
    }

    // Retail DATAS/TRAFFIC_TM.DPC is an early v1.325.50.07 legacy archive whose modern v1.381.67.09 traffic/fleet
    // rigs (MESH_ID_TRAFFIC_TRUCK, MESH_ID_FLOTTE_JEEP_1) are streamed from DATAS/BONUS1.DPC.
    if (bonusSlot_.isOpen && !bonusSlot_.vehicles.empty())
    {
        *outScene = DpcScene();
        *outCatalog = VehicleCatalog();
        const uint32_t auxDim = (maxDiffuseDim > 0u) ? std::max(64u, maxDiffuseDim / 2u) : 256u;
        uint32_t appended = 0u;
        for (size_t ei = 0u; ei < bonusSlot_.vehicles.size(); ++ei)
        {
            const IndexedCategoryVehicle& bv = bonusSlot_.vehicles[ei];
            const bool isTrafficOrFleet =
                ContainsAsciiCaseInsensitive(bv.specMeshId, "TRAFFIC") ||
                ContainsAsciiCaseInsensitive(bv.specMeshId, "FLOTTE") ||
                (ei == 0u && appended == 0u);
            if (!isTrafficOrFleet)
                continue;
            if (AppendSlotVehicleToScene(bonusSlot_, 6u, static_cast<uint32_t>(ei), outScene,
                                         CategoryVehicleLod::Lod1,
                                         maxDiffuseDim ? maxDiffuseDim : 512u,
                                         auxDim, 14u * 1024u * 1024u))
            {
                ++appended;
            }
        }
        if (appended > 0u && BuildVehicleCatalog(*outScene, outCatalog) && !outCatalog->vehicles.empty())
            return true;
    }
    return false;
}

const MultiCategoryVehicleBank::CompactMeshStub* MultiCategoryVehicleBank::FindMeshStub(
    const CategorySlot& slot, uint32_t linkId)
{
    auto it = std::lower_bound(slot.meshHeaders.begin(), slot.meshHeaders.end(), linkId,
                               [](const CompactMeshStub& a, uint32_t id) { return a.linkId < id; });
    return (it != slot.meshHeaders.end() && it->linkId == linkId) ? &(*it) : nullptr;
}

const DpcMaterial* MultiCategoryVehicleBank::FindSlotMaterial(const CategorySlot& slot, uint32_t linkId)
{
    auto it = std::lower_bound(slot.materials.begin(), slot.materials.end(), linkId,
                               [](const DpcMaterial& a, uint32_t id) { return a.linkId < id; });
    return (it != slot.materials.end() && it->linkId == linkId) ? &(*it) : nullptr;
}

uint32_t MultiCategoryVehicleBank::ResolveSlotMaterialAnim(const CategorySlot& slot, uint32_t linkOrAnimId)
{
    auto it = std::lower_bound(slot.materialAnims.begin(), slot.materialAnims.end(), linkOrAnimId,
                               [](const CompactMaterialAnim& a, uint32_t id) { return a.animLinkId < id; });
    return (it != slot.materialAnims.end() && it->animLinkId == linkOrAnimId) ? it->matLinkId : linkOrAnimId;
}

const MultiCategoryVehicleBank::BitmapStub* MultiCategoryVehicleBank::FindSlotBitmapStub(
    const CategorySlot& slot, uint32_t linkId)
{
    auto it = std::lower_bound(slot.bitmapStubs.begin(), slot.bitmapStubs.end(), linkId,
                               [](const BitmapStub& a, uint32_t id) { return a.linkId < id; });
    return (it != slot.bitmapStubs.end() && it->linkId == linkId) ? &(*it) : nullptr;
}

bool MultiCategoryVehicleBank::FetchSlotMesh(const CategorySlot& slot, uint32_t meshLinkId, DpcMesh* outMesh) const
{
    if (!outMesh || meshLinkId == 0u)
        return false;
    *outMesh = DpcMesh();
    outMesh->linkId = meshLinkId;
    if (const CompactMeshStub* ms = FindMeshStub(slot, meshLinkId))
    {
        outMesh->header.nameCrc = ms->nameCrc;
        outMesh->header.objectFlags = ms->objectFlags;
        outMesh->header.valid = true;
    }

    uint32_t cls = 0u;
    std::vector<uint8_t> recHdr;
    std::vector<uint8_t> recBody;
    if (!ReadStreamedObjectRecord(slot.file, slot.streamIndex, meshLinkId, &cls, &recHdr, &recBody) ||
        cls != kClassCrcMeshZ || recBody.empty())
    {
        return false;
    }
    if (!recHdr.empty())
        ParseMeshHeaderPayload(recHdr.data(), recHdr.size(), outMesh, slot.streamIndex.header.isLegacy07);
    const bool ok = ParseMeshPcPayload(recBody.data(), recBody.size(), outMesh->header.objectFlags,
                              outMesh, slot.streamIndex.header.isLegacy07);
    outMesh->collisionFaces = {}; // Vehicles collide as boxes
    outMesh->collisionPoints = {};
    return ok;
}

bool MultiCategoryVehicleBank::FetchSlotBitmap(const CategorySlot& slot,
                                               uint32_t bmpLinkId,
                                               uint32_t maxDim,
                                               DpcBitmap* outBmp) const
{
    if (!outBmp || bmpLinkId == 0u)
        return false;
    const BitmapStub* stub = FindSlotBitmapStub(slot, bmpLinkId);
    if (!stub)
        return false;

    *outBmp = DpcBitmap();
    outBmp->linkId = stub->linkId;
    outBmp->nameCrc = stub->nameCrc;
    std::memcpy(outBmp->rawHeader28, stub->rawHeader28, sizeof(outBmp->rawHeader28));
    std::memcpy(&outBmp->kind, outBmp->rawHeader28 + 0x00u, 2u);
    std::memcpy(&outBmp->width, outBmp->rawHeader28 + 0x02u, 4u);
    std::memcpy(&outBmp->height, outBmp->rawHeader28 + 0x06u, 4u);
    std::memcpy(&outBmp->declaredDataSize, outBmp->rawHeader28 + 0x0Au, 4u);
    outBmp->filterFlags = outBmp->rawHeader28[0x0Eu];
    std::memcpy(&outBmp->lodBias, outBmp->rawHeader28 + 0x12u, 4u);
    outBmp->mipsMinusOne = outBmp->rawHeader28[0x17u];
    outBmp->formatCode = outBmp->rawHeader28[0x1Au];
    outBmp->headerLoaded = true;
    if (!stub->hasInlineBody && ReadTrimmedBitmap(slot.file, slot.streamIndex, maxDim, outBmp))
        return true;

    std::vector<uint8_t> body;
    if (stub->hasInlineBody)
    {
        if (!DecodeRecordBodyFromFile(slot.file, stub->inlineBodyOff,
                                      stub->inlineUnpSize, stub->inlineCmpSize, &body))
        {
            return false;
        }
    }
    else
    {
        uint32_t cls = 0u;
        std::vector<uint8_t> hdr;
        if (!ReadStreamedObjectRecord(slot.file, slot.streamIndex, bmpLinkId, &cls, &hdr, &body) ||
            cls != kClassCrcBitmapZ || body.empty())
        {
            return false;
        }
    }
    if (!ParseBitmapPayload(body.data(), body.size(), outBmp, slot.streamIndex.header.isLegacy07))
        return false;
    if (maxDim > 0u)
        TrimDpcBitmapToMaxDimension(outBmp, maxDim);
    return true;
}

std::vector<DpcNamedPoint> MultiCategoryVehicleBank::SlotMeshPoints(const CategorySlot& slot, uint32_t meshLinkId)
{
    std::vector<DpcNamedPoint> points;
    auto it = std::lower_bound(slot.meshPoints.begin(), slot.meshPoints.end(), meshLinkId,
                               [](const MeshPoint& a, uint32_t id) { return a.meshLinkId < id; });
    for (; it != slot.meshPoints.end() && it->meshLinkId == meshLinkId; ++it)
        points.push_back(it->point);
    return points;
}

bool MultiCategoryVehicleBank::AppendCategoryVehicleToScene(VehicleArchiveCategory cat,
                                                            uint32_t entryIdx,
                                                            DpcScene* inOutScene,
                                                            CategoryVehicleLod preferredLod,
                                                            uint32_t maxDiffuseDim,
                                                            uint32_t maxAuxTextureDim,
                                                            uint32_t maxSceneBytes) const
{
    const uint32_t cIdx = static_cast<uint32_t>(cat);
    if (!inOutScene || cIdx >= kVehicleArchiveCategoryCount || !slots_[cIdx].isOpen)
        return false;
    return AppendSlotVehicleToScene(slots_[cIdx], cIdx, entryIdx, inOutScene,
                                    preferredLod, maxDiffuseDim, maxAuxTextureDim, maxSceneBytes);
}

bool MultiCategoryVehicleBank::AppendSlotVehicleToScene(const CategorySlot& slot,
                                                        uint32_t slotTag,
                                                        uint32_t entryIdx,
                                                        DpcScene* inOutScene,
                                                        CategoryVehicleLod preferredLod,
                                                        uint32_t maxDiffuseDim,
                                                        uint32_t maxAuxTextureDim,
                                                        uint32_t maxSceneBytes,
                                                        uint32_t* outLodLinkId,
                                                        uint32_t livery) const
{
    if (!inOutScene || !slot.isOpen || entryIdx >= slot.vehicles.size())
        return false;
    const IndexedCategoryVehicle& veh = slot.vehicles[entryIdx];

    if (inOutScene->versionString[0] == '\0')
    {
        std::memcpy(inOutScene->versionString, slot.streamIndex.header.versionString,
                    sizeof(inOutScene->versionString));
        inOutScene->isLegacy07 = slot.streamIndex.header.isLegacy07;
    }

    // Choose active LOD tier (preferred -> LOD1 -> LOD2 -> LOD3 -> LOD4).
    const int pref = static_cast<int>(preferredLod);
    const int lodTryOrder[4] = {
        (pref >= 1 && pref <= 4) ? pref : 1,
        1,
        2,
        3,
    };
    int chosenLodNum = 0;
    for (int t = 0; t < 4; ++t)
    {
        const int ln = lodTryOrder[t];
        if (!veh.lodMeshLinkIds[ln - 1].empty())
        {
            chosenLodNum = ln;
            break;
        }
    }
    if (chosenLodNum == 0 && !veh.lodMeshLinkIds[3].empty())
        chosenLodNum = 4;
    if (chosenLodNum == 0)
        return false;

    const std::vector<uint32_t>& lodMeshLinks = veh.lodMeshLinkIds[chosenLodNum - 1];
    std::unordered_map<uint32_t, std::vector<uint32_t>> nameCrcToMeshLinks;
    for (size_t i = 0u; i < lodMeshLinks.size(); ++i)
    {
        const CompactMeshStub* ms = FindMeshStub(slot, lodMeshLinks[i]);
        if (ms && ms->nameCrc != 0u)
            nameCrcToMeshLinks[ms->nameCrc].push_back(lodMeshLinks[i]);
    }
    for (size_t si = 0u; si < veh.subSkinParts.size(); ++si)
    {
        const CategorySubSkinPart& ssp = veh.subSkinParts[si];
        if (ssp.lodNumber != static_cast<uint8_t>(chosenLodNum) || ssp.skinMeshes.empty())
            continue;
        std::vector<uint32_t> links;
        for (const CategorySubSkinPart::SkinMesh& sm : ssp.skinMeshes)
            links.push_back(sm.meshLinkId);
        if (ssp.lodNameCrc != 0u)
            nameCrcToMeshLinks[ssp.lodNameCrc] = links;
        if (ssp.skinNameCrc != 0u && nameCrcToMeshLinks.find(ssp.skinNameCrc) == nameCrcToMeshLinks.end())
            nameCrcToMeshLinks[ssp.skinNameCrc] = links;
    }

    struct PartAttachment
    {
        uint16_t boneIndex = 1u;
        uint32_t meshLinkId = 0u;
        bool isWheel = false;
        const CategoryBonePartRule* rule = nullptr;
    };
    std::vector<PartAttachment> attachments;

    for (size_t ri = 0u; ri < veh.boneRules.size(); ++ri)
    {
        const CategoryBonePartRule& rule = veh.boneRules[ri];
        if (rule.lodNumber != static_cast<uint8_t>(chosenLodNum))
            continue;
        if (rule.boneIndex >= veh.skel.bones.size() || rule.partNameCrc == 0u)
            continue;
        auto mit = nameCrcToMeshLinks.find(rule.partNameCrc);
        if (mit == nameCrcToMeshLinks.end() && rule.altPartNameCrc != 0u)
            mit = nameCrcToMeshLinks.find(rule.altPartNameCrc);
        if (mit == nameCrcToMeshLinks.end())
            continue;

        for (size_t mi = 0u; mi < mit->second.size(); ++mi)
        {
            const uint32_t mlid = mit->second[mi];
            bool dup = false;
            for (size_t ai = 0u; ai < attachments.size(); ++ai)
            {
                if (attachments[ai].boneIndex == rule.boneIndex && attachments[ai].meshLinkId == mlid)
                {
                    dup = true;
                    break;
                }
            }
            if (!dup)
            {
                PartAttachment pa;
                pa.boneIndex     = rule.boneIndex;
                pa.meshLinkId    = mlid;
                pa.isWheel       = rule.isWheel;
                pa.rule          = &rule;
                attachments.push_back(pa);
            }
        }
    }

    // Fallback if a LOD4 proxy had no explicit UserDefine_Z line: attach unclaimed hull mesh to HIPS (bone 1).
    if (attachments.empty())
    {
        const uint16_t hipsIdx = (veh.skel.bones.size() > 1u) ? 1u : 0u;
        for (size_t i = 0u; i < lodMeshLinks.size(); ++i)
        {
            PartAttachment pa;
            pa.boneIndex = hipsIdx;
            pa.meshLinkId = lodMeshLinks[i];
            pa.isWheel = false;
            attachments.push_back(pa);
        }
    }

    // Stream each distinct MeshPc_Z once.
    std::unordered_map<uint32_t, DpcMesh> streamedParts;
    for (size_t ai = 0u; ai < attachments.size(); ++ai)
    {
        const uint32_t mlid = attachments[ai].meshLinkId;
        if (streamedParts.find(mlid) != streamedParts.end())
            continue;
        DpcMesh partMesh;
        if (FetchSlotMesh(slot, mlid, &partMesh))
            streamedParts.emplace(mlid, static_cast<DpcMesh&&>(partMesh));
    }
    if (streamedParts.empty())
        return false;

    // Synthesize unique non-colliding linkIds inside `inOutScene` derived deterministically from category + gameObj.
    const uint32_t synthBase = 0xE8000000u ^ ((slotTag & 0xFu) << 20) ^ ((entryIdx & 0xFFu) << 12) ^ (veh.gameObjNameCrc & 0xFFFu);
    uint32_t skelLink = veh.skelLinkId ? veh.skelLinkId : (synthBase + 1u);
    uint32_t lodLink  = veh.skelLodLinkId ? veh.skelLodLinkId : (synthBase + 2u);
    uint32_t skinLink = synthBase + 3u;
    uint32_t meshLink = synthBase + 4u;
    while (inOutScene->FindSkel(skelLink)) ++skelLink;
    while (inOutScene->FindLod(lodLink))   ++lodLink;
    while (inOutScene->FindSkin(skinLink)) ++skinLink;
    while (inOutScene->FindMesh(meshLink)) ++meshLink;

    // Choose canonical identity CRC so MatchVehicleCatalogToSpecs resolves the exact matched VehicleSpecEntry.
    uint32_t canonicalVehCrc = veh.gameObjNameCrc;
    if (specDb_ && veh.matchedSpecIndex >= 0)
    {
        if (const VehicleSpecEntry* se = specDb_->GetEntry(veh.matchedSpecIndex))
        {
            if (se->meshIdCrc != 0u)
                canonicalVehCrc = se->meshIdCrc;
        }
    }
    else if (veh.skel.nameCrc != 0u)
    {
        canonicalVehCrc = veh.skel.nameCrc;
    }

    // Joints of a part mesh: from the mesh itself, or from the small skeleton of a skinned part.
    const auto findSubSkin = [&](uint32_t meshLinkId, const CategorySubSkinPart::SkinMesh** outMesh)
        -> const CategorySubSkinPart* {
        for (const CategorySubSkinPart& ssp : veh.subSkinParts)
        {
            if (ssp.lodNumber != static_cast<uint8_t>(chosenLodNum))
                continue;
            for (const CategorySubSkinPart::SkinMesh& sm : ssp.skinMeshes)
            {
                if (sm.meshLinkId == meshLinkId)
                {
                    *outMesh = &sm;
                    return &ssp;
                }
            }
        }
        return nullptr;
    };
    const auto findPoint = [&](uint32_t meshLinkId, uint32_t pointCrc, DpcNamedPoint* out) {
        const CategorySubSkinPart::SkinMesh* sm = nullptr;
        const CategorySubSkinPart* ssp = findSubSkin(meshLinkId, &sm);
        const std::vector<DpcNamedPoint> points = ssp ? ssp->namedPoints : SlotMeshPoints(slot, meshLinkId);
        for (const DpcNamedPoint& p : points)
        {
            if (p.nameCrc == pointCrc)
            {
                *out = p;
                return true;
            }
        }
        return false;
    };
    const auto findBone = [&](uint32_t nameCrc) -> int32_t {
        for (size_t b = 0u; b < veh.skel.bones.size(); ++b)
        {
            if (nameCrc != 0u && veh.skel.bones[b].nameCrc == nameCrc)
                return static_cast<int32_t>(b);
        }
        return -1;
    };
    const auto boneRest = [&](size_t bone) {
        const float* m = veh.skel.bones[bone].inverseBindMatrix;
        return Vec3f{m[12], m[13], m[14]};
    };

    VehicleRig rig;
    rig.lodLinkId = lodLink;
    rig.occlusionHalf = CarOcclusionHalfSize(veh.skel.namedBoxes);
    if (const VehicleSpecEntry* spec = (specDb_ && veh.matchedSpecIndex >= 0) ? specDb_->GetEntry(veh.matchedSpecIndex) : nullptr)
    {
        for (const VehicleLiveryColor& c : spec->liveries)
            rig.paintColors.push_back({c.r / 255.0f, c.g / 255.0f, c.b / 255.0f});
    }
    const auto resolveJoint = [&](const VehicleJointRef& ref, int16_t* outPart, Vec3f* outPoint) {
        for (size_t i = 0u; i < attachments.size(); ++i)
        {
            const CategoryBonePartRule* r = attachments[i].rule;
            if (!r || ref.nameCrc == 0u ||
                (r->partNameCrc != ref.nameCrc && r->partNameCrc != ref.altNameCrc && r->altPartNameCrc != ref.nameCrc))
                continue;
            *outPart = static_cast<int16_t>(i);
            DpcNamedPoint p;
            if (findPoint(attachments[i].meshLinkId, ref.pointCrc ? ref.pointCrc : kPointLocalLink, &p))
                *outPoint = p.pos;
            return true;
        }
        return false;
    };

    for (const PartAttachment& pa : attachments)
    {
        VehicleRigPart part;
        part.meshLinkId = pa.meshLinkId;
        part.boneIndex = pa.boneIndex;
        part.restRotation = IdentityMat4();
        if (pa.boneIndex < veh.skel.bones.size())
        {
            part.restPos = boneRest(pa.boneIndex);
            std::memcpy(part.restRotation.m, veh.skel.bones[pa.boneIndex].inverseBindMatrix, 11u * sizeof(float));
            part.restRotation.m[3] = part.restRotation.m[7] = 0.0f;
        }
        const CategoryBonePartRule* rule = pa.rule;
        if (!rule)
        {
            rig.parts.push_back(part);
            continue;
        }
        part.nameCrc = rule->partNameCrc;
        part.aimAboutZ = rule->aimAboutZ;

        const uint32_t ownCrc = veh.skel.bones[pa.boneIndex].nameCrc;
        const int32_t targetBone = findBone(rule->joint.nameCrc);
        if (targetBone >= 0)
        {
            part.targetRest = boneRest(static_cast<size_t>(targetBone));
            part.targetCorner = WheelCornerOfBone(rule->joint.nameCrc);
        }
        switch (rule->command)
        {
        case VehicleBoneCommand::Wheel:
            part.kind = VehiclePartKind::Wheel;
            part.corner = WheelCornerOfBone(ownCrc);
            for (const PartAttachment& other : attachments)
            {
                // Same mesh on both sides of an axle: the left wheel is the right one turned around.
                if (other.rule && other.isWheel && other.meshLinkId == pa.meshLinkId &&
                    IsLeftWheelBone(ownCrc) && RightWheelBoneOf(ownCrc) == veh.skel.bones[other.boneIndex].nameCrc)
                    part.flipped = true;
            }
            for (const CategoryBonePartRule& r : veh.boneRules)
            {
                if (r.command == VehicleBoneCommand::LinkWheel && r.boneIndex == pa.boneIndex &&
                    r.lodNumber == rule->lodNumber && r.joint.pointCrc != 0u)
                    resolveJoint(r.joint, &part.anchorPart, &part.anchorPoint);
            }
            break;
        case VehicleBoneCommand::Link:
            part.kind = (targetBone >= 0 && targetBone != static_cast<int32_t>(pa.boneIndex))
                ? VehiclePartKind::AimAtWheel : VehiclePartKind::Fixed;
            break;
        case VehicleBoneCommand::LinkB:
            part.kind = VehiclePartKind::AimAtPart;
            resolveJoint(rule->joint, &part.targetPart, &part.targetPoint);
            break;
        case VehicleBoneCommand::LinkR:
        {
            const int32_t secondBone = findBone(rule->joint2.nameCrc);
            part.kind = secondBone >= 0 ? VehiclePartKind::Axle : VehiclePartKind::Steer;
            if (secondBone >= 0)
            {
                part.targetRest2 = boneRest(static_cast<size_t>(secondBone));
                part.targetCorner2 = WheelCornerOfBone(rule->joint2.nameCrc);
            }
            break;
        }
        case VehicleBoneCommand::LinkM:
        {
            part.kind = VehiclePartKind::Caliper;
            resolveJoint(rule->joint, &part.anchorPart, &part.anchorPoint);
            float best = 1.0e9f;
            for (const PartAttachment& other : attachments)
            {
                if (!other.isWheel)
                    continue;
                const Vec3f d = Sub3(boneRest(other.boneIndex), part.restPos);
                const float dist = Dot3(d, d);
                if (dist < best)
                {
                    best = dist;
                    part.corner = WheelCornerOfBone(veh.skel.bones[other.boneIndex].nameCrc);
                }
            }
            break;
        }
        case VehicleBoneCommand::LinkMM:
            part.kind = VehiclePartKind::TwoPoints;
            resolveJoint(rule->joint, &part.anchorPart, &part.anchorPoint);
            resolveJoint(rule->joint2, &part.targetPart, &part.targetPoint);
            break;
        case VehicleBoneCommand::LinkWheel:
            break;
        }

        DpcNamedPoint point;
        if (findPoint(pa.meshLinkId, kPointLocalLookAt, &point))
        {
            part.hasLookAt = true;
            part.lookAt = point.pos;
        }
        DpcNamedPoint limit;
        if (part.kind == VehiclePartKind::Steer && findPoint(pa.meshLinkId, kPointLocalAttach, &point) &&
            findPoint(pa.meshLinkId, kPointLocalLimit, &limit))
        {
            part.slides = true;
            part.attachLength = std::sqrt(Dot3(point.pos, point.pos));
            part.limitCenter = std::sqrt(Dot3(limit.pos, limit.pos));
            part.limitRadius = limit.radius;
        }
        const CategorySubSkinPart::SkinMesh* sm = nullptr;
        if (part.hasLookAt && findSubSkin(pa.meshLinkId, &sm))
            part.stretchSlots = sm->stretchSlots;
        rig.parts.push_back(part);
    }

    rig.driver.driverClass = veh.driverClass;
    const int32_t seatBone = findBone(kBoneCrcStretchHead);
    if (seatBone >= 0)
        rig.driver.seat = boneRest(static_cast<size_t>(seatBone));
    for (size_t i = 0u; i < rig.parts.size(); ++i)
    {
        for (const MeshBox& box : slot.meshBoxes)
        {
            if (box.meshLinkId != rig.parts[i].meshLinkId || box.box.nameCrc == kBoxBody ||
                box.box.nameCrc == kBoxCarOcclusion || box.box.nameCrc == kBoxFire || box.box.nameCrc == kBoxDamage ||
                IsExhaustBox(box.box.nameCrc))
                continue;
            DriverLimbTarget& limb = box.box.nameCrc == kBoxLeftHand  ? rig.driver.leftHand
                                   : box.box.nameCrc == kBoxRightHand ? rig.driver.rightHand
                                   : box.box.nameCrc == kBoxLeftFoot  ? rig.driver.leftFoot
                                                                      : rig.driver.rightFoot;
            limb.part = static_cast<int16_t>(i);
            limb.inPart = IdentityMat4();
            for (int row = 0; row < 3; ++row)
                for (int col = 0; col < 3; ++col)
                    limb.inPart.m[row * 4 + col] = box.box.axes[row][col];
            limb.inPart.m[12] = box.box.center.x;
            limb.inPart.m[13] = box.box.center.y;
            limb.inPart.m[14] = box.box.center.z;
        }
    }
    // Pipes (0x005CF170, 0x005D00C0): boxes of the nearest meshes, which all hang fixed on their bones; vehicles without
    // such boxes have bones for them instead.
    const auto addExhaust = [&](const float* bone, const Vec3f& at, const float back[3]) {
        float position[3], direction[3];
        for (int k = 0; k < 3; ++k)
        {
            position[k] = at.x * bone[k] + at.y * bone[4 + k] + at.z * bone[8 + k] + bone[12 + k];
            direction[k] = -(back[0] * bone[k] + back[1] * bone[4 + k] + back[2] * bone[8 + k]);
        }
        VehicleExhaust e;
        e.position = {position[0], position[1], position[2]};
        const Vec3f d = {direction[0], direction[1], direction[2]};
        const float length = std::sqrt(Dot3(d, d));
        if (length > 1.0e-6f && rig.exhausts.size() < kMaxExhausts)
        {
            e.direction = {d.x / length, d.y / length, d.z / length};
            rig.exhausts.push_back(e);
        }
    };
    for (const MeshBox& box : slot.meshBoxes)
    {
        const bool fire = box.box.nameCrc == kBoxFire && !rig.hasFire;
        if ((!fire && !IsExhaustBox(box.box.nameCrc)) ||
            std::find(veh.lodMeshLinkIds[0].begin(), veh.lodMeshLinkIds[0].end(), box.meshLinkId) ==
                veh.lodMeshLinkIds[0].end())
            continue;
        const CompactMeshStub* mesh = FindMeshStub(slot, box.meshLinkId);
        for (const CategoryBonePartRule& rule : veh.boneRules)
        {
            if (mesh && mesh->nameCrc != 0u && rule.lodNumber == 1u && rule.boneIndex < veh.skel.bones.size() &&
                (rule.partNameCrc == mesh->nameCrc || rule.altPartNameCrc == mesh->nameCrc))
            {
                const float* bone = veh.skel.bones[rule.boneIndex].inverseBindMatrix;
                const Vec3f& at = box.box.center;
                if (fire)
                    rig.fire = {at.x * bone[0] + at.y * bone[4] + at.z * bone[8] + bone[12],
                                at.x * bone[1] + at.y * bone[5] + at.z * bone[9] + bone[13],
                                at.x * bone[2] + at.y * bone[6] + at.z * bone[10] + bone[14]};
                else
                    addExhaust(bone, at, box.box.axes[2]);
                rig.hasFire = rig.hasFire || fire;
                break;
            }
        }
    }
    if (rig.exhausts.empty())
    {
        static constexpr float kBack[3] = {0.0f, 0.0f, 1.0f};
        for (uint32_t name : kBoneExhaust)
        {
            const int32_t bone = findBone(name);
            if (bone >= 0)
                addExhaust(veh.skel.bones[static_cast<size_t>(bone)].inverseBindMatrix, {0.0f, 0.0f, 0.0f}, kBack);
        }
    }
    // Three traffic hulls (TRUCK_ALL_1, TRAFFIC_TRUCK, FLOTTE_JEEP_1) have no place for hands: nobody sits in them.
    if (rig.driver.leftHand.part < 0 && rig.driver.rightHand.part < 0)
        rig.driver.driverClass = DriverClass::None;

    std::vector<VehiclePartPose> restPoses(rig.parts.size());
    EvalVehicleRig(rig, VehicleRigInput(), restPoses.data());

    uint32_t liveryBitmap = veh.liveryDiffuseBmpLinkIds[livery < kVehicleLiveryCount ? livery : 0u];
    if (liveryBitmap == 0u)
        liveryBitmap = veh.liveryDiffuseBmpLinkIds[0];
    // Resolves the material of one group; the painted material gets this vehicle's livery bitmap.
    std::unordered_set<uint32_t> neededMatLinks;
    const auto resolveGroupMaterial = [&](const DpcMesh& mesh, size_t groupIndex) -> uint32_t {
        const DpcDrawGroup& dg = mesh.groups[groupIndex];
        uint32_t matLink = dg.materialLinkId;
        if (matLink == 0u && dg.materialIndex >= 0 &&
            static_cast<size_t>(dg.materialIndex) < mesh.materialLinkIds.size())
            matLink = mesh.materialLinkIds[static_cast<size_t>(dg.materialIndex)];
        const CategorySubSkinPart::SkinMesh* sm = nullptr;
        if (findSubSkin(mesh.linkId, &sm) && groupIndex < sm->sectionMatLinkIds.size() &&
            sm->sectionMatLinkIds[groupIndex] != 0u)
            matLink = sm->sectionMatLinkIds[groupIndex];
        matLink = ResolveSlotMaterialAnim(slot, matLink);
        if (matLink == 0u)
            return 0u;

        const DpcMaterial* base = FindSlotMaterial(slot, matLink);
        const bool painted = base && base->textureLinkIds[0] == kLiveryPlaceholderBmp &&
                             liveryBitmap != 0u;
        // Lamp glow sheets: blended, opacity 0, with an emissive colour for the lit lamp. They get the material they
        // have while lit, its emissive colour times 5 with red set for two of them (0x0069DA00, 0x006A0138); the draw
        // leaves them out while the lamp is off. Opacity: 0.9 with the headlights on, 1 by day (0x005CC780), so the
        // two lamps that only burn with them have 0.9 and the brake and reversing lamps keep 1.
        if (base && IsLampMaterial(base->nameCrc))
        {
            matLink ^= base->nameCrc ^ (painted ? veh.gameObjNameCrc : 0u);
            if (inOutScene->FindMaterial(matLink) == nullptr)
            {
                DpcMaterial lit = *base;
                lit.linkId = matLink;
                if (painted)
                    lit.textureLinkIds[0] = liveryBitmap;
                const bool withHeadlights =
                    lit.nameCrc == kMaterialLightPosition || lit.nameCrc == kMaterialLightHead;
                lit.opacity = withHeadlights ? 0.9f : 1.0f;
                lit.emissive = {lit.emissive.x * 5.0f, lit.emissive.y * 5.0f, lit.emissive.z * 5.0f};
                if (lit.nameCrc == kMaterialLightStop)
                    lit.emissive.x = 25.0f;
                else if (lit.nameCrc == kMaterialLightPosition)
                    lit.emissive.x = 6.0f;
                // The engine's record takes them from the raw block, which starts at +0x0C.
                std::memcpy(lit.rawParams + (0x18u - 0x0Cu), &lit.opacity, sizeof(float));
                std::memcpy(lit.rawParams + (0x1Cu - 0x0Cu), &lit.emissive, 3u * sizeof(float));
                inOutScene->materials.push_back(lit);
            }
            neededMatLinks.insert(matLink);
            return matLink;
        }
        if (base && (base->flags & kMaterialBlended) != 0u && base->opacity <= 0.0f &&
            base->emissive.x + base->emissive.y + base->emissive.z > 0.0f)
            return kGroupNotDrawn;
        if (painted)
        {
            // One painted material per name and vehicle, so that all parts share it.
            matLink = base->nameCrc ^ (veh.gameObjNameCrc ? veh.gameObjNameCrc : (0xA5A50001u + entryIdx));
            if (inOutScene->FindMaterial(matLink) == nullptr)
            {
                DpcMaterial own = *base;
                own.linkId = matLink;
                own.textureLinkIds[0] = liveryBitmap;
                inOutScene->materials.push_back(own);
            }
        }
        neededMatLinks.insert(matLink);
        return matLink;
    };
    const auto findMaterial = [&](uint32_t link) -> const DpcMaterial* {
        const DpcMaterial* m = inOutScene->FindMaterial(link);
        return m ? m : FindSlotMaterial(slot, link);
    };

    // 1. The part meshes as the game draws them: own space, original vertices, one group per material.
    std::unordered_map<uint32_t, std::vector<uint32_t>> partGroupMaterials;
    // Vertices of the headlamp sheets, by side of the mesh they are on.
    struct LampSum
    {
        float x = 0.0f, y = 0.0f, z = 0.0f;
        uint32_t n = 0u, part = 0u;
    } lampSum[2];
    for (size_t attachment = 0u; attachment < attachments.size(); ++attachment)
    {
        const PartAttachment& pa = attachments[attachment];
        const auto sheet = streamedParts.find(pa.meshLinkId);
        if (sheet == streamedParts.end() || attachment >= rig.parts.size())
            continue;
        const DpcMesh& mesh = sheet->second;
        for (size_t gi = 0u; gi < mesh.groups.size(); ++gi)
        {
            const DpcDrawGroup& dg = mesh.groups[gi];
            const uint32_t matLink = resolveGroupMaterial(mesh, gi);
            const DpcMaterial* lit = matLink == 0u || matLink == kGroupNotDrawn ? nullptr : inOutScene->FindMaterial(matLink);
            if (!lit || lit->nameCrc != kMaterialLightHead || dg.vbIndex >= mesh.vbs.size())
                continue;
            const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
            for (uint32_t v = 0u; v < dg.numVertices; ++v)
            {
                const size_t at = static_cast<size_t>(dg.baseVertexIndex + dg.minVertexIndex + v) * vb.stride;
                if (at + sizeof(float) * 3u > vb.bytes.size())
                    break;
                float q[3];
                std::memcpy(q, vb.bytes.data() + at, sizeof(q));
                LampSum& sum = lampSum[q[0] < 0.0f ? 0 : 1];
                sum.x += q[0];
                sum.y += q[1];
                sum.z += q[2];
                sum.part = static_cast<uint32_t>(attachment);
                ++sum.n;
            }
        }
    }
    if (lampSum[0].n != 0u && lampSum[1].n != 0u)
        for (const LampSum& sum : lampSum)
        {
            const float n = static_cast<float>(sum.n);
            rig.headlamps.push_back({static_cast<uint16_t>(sum.part), {sum.x / n, sum.y / n, sum.z / n}});
        }
    for (const PartAttachment& pa : attachments)
    {
        const auto pit = streamedParts.find(pa.meshLinkId);
        if (pit == streamedParts.end() || partGroupMaterials.count(pa.meshLinkId))
            continue;
        const DpcMesh& src = pit->second;
        std::vector<uint32_t>& mats = partGroupMaterials[pa.meshLinkId];
        for (size_t gi = 0u; gi < src.groups.size(); ++gi)
            mats.push_back(resolveGroupMaterial(src, gi));
        if (inOutScene->FindMesh(pa.meshLinkId) != nullptr)
            continue;

        DpcMesh out;
        out.linkId = src.linkId;
        out.header = src.header;
        out.bodyLoaded = true;
        out.isVehiclePart = true;
        out.bboxMin = src.bboxMin;
        out.bboxMax = src.bboxMax;
        out.hasBounds = src.hasBounds;
        PackVehiclePartMesh(src, mats, restPoses[static_cast<size_t>(&pa - attachments.data())].toChassis, &out, &rig.dents);
        if (!out.groups.empty())
            inOutScene->meshes.push_back(static_cast<DpcMesh&&>(out));
    }
    for (size_t i = 0u; i < attachments.size() && rig.loose.size() < kMaxLooseParts; ++i)
    {
        const auto pit = streamedParts.find(attachments[i].meshLinkId);
        const CategoryBonePartRule* rule = attachments[i].rule;
        if (!rule || rule->looseNumber == 0u || pit == streamedParts.end() || !pit->second.hasBounds)
            continue;
        for (const VehicleLooseRule& loose : veh.looseRules)
        {
            if (loose.number != rule->looseNumber)
                continue;
            VehicleLoosePart part;
            part.part = static_cast<uint16_t>(i);
            part.rule = loose;
            const Mat4& rest = restPoses[i].toChassis;
            part.pivot = {rest.m[12], rest.m[13], rest.m[14]};
            if (loose.motion != LooseMotion::Swing)
            {
                rig.loose.push_back(part);
                break;
            }
            bool hasPoint = false, hasBox = false;
            for (const DpcNamedPoint& p : veh.skel.namedPoints)
                if (p.nameCrc == loose.pointCrc)
                {
                    part.rest = p.pos;
                    hasPoint = true;
                }
            const auto place = [](const DpcNamedBox& box, const Mat4& to, LooseBox* out) {
                Mat4 m = {};
                const Vec3f& c = box.center;
                for (int col = 0; col < 3; ++col)
                {
                    for (int row = 0; row < 3; ++row)
                        m.m[4 * row + col] = box.axes[row][0] * to.m[col] + box.axes[row][1] * to.m[4 + col] +
                                             box.axes[row][2] * to.m[8 + col];
                    m.m[12 + col] = c.x * to.m[col] + c.y * to.m[4 + col] + c.z * to.m[8 + col] + to.m[12 + col];
                }
                for (int row = 0; row < 3; ++row)
                    out->axes[row] = {m.m[4 * row], m.m[4 * row + 1], m.m[4 * row + 2]};
                out->center = {m.m[12], m.m[13], m.m[14]};
                out->half = box.half;
            };
            for (const DpcNamedBox& box : veh.skel.namedBoxes)
                if (box.nameCrc == loose.boxCrc)
                {
                    place(box, IdentityMat4(), &part.limit);
                    hasBox = true;
                }
            const DpcMesh& mesh = pit->second;
            DpcNamedBox bounds;
            bounds.axes[0][0] = bounds.axes[1][1] = bounds.axes[2][2] = 1.0f;
            bounds.center = {0.5f * (mesh.bboxMin.x + mesh.bboxMax.x), 0.5f * (mesh.bboxMin.y + mesh.bboxMax.y),
                             0.5f * (mesh.bboxMin.z + mesh.bboxMax.z)};
            bounds.half = {0.5f * (mesh.bboxMax.x - mesh.bboxMin.x), 0.5f * (mesh.bboxMax.y - mesh.bboxMin.y),
                           0.5f * (mesh.bboxMax.z - mesh.bboxMin.z)};
            LooseBox body;
            place(bounds, rest, &body);
            part.bodyCenter = body.center;
            for (int row = 0; row < 3; ++row) // the box around it along the chassis
            {
                const Vec3f& a = body.axes[row];
                const float h = row == 0 ? body.half.x : row == 1 ? body.half.y : body.half.z;
                part.bodyHalf = {part.bodyHalf.x + std::fabs(a.x) * h, part.bodyHalf.y + std::fabs(a.y) * h,
                                 part.bodyHalf.z + std::fabs(a.z) * h};
            }
            part.dented = rig.dents.meshLinkId == mesh.linkId && !rig.dents.points.empty();
            part.canBeHit = part.dented;
            part.hit = body;
            for (const MeshBox& box : slot.meshBoxes)
                if (box.meshLinkId == mesh.linkId && box.box.nameCrc == kBoxDamage)
                {
                    place(box.box, rest, &part.hit);
                    part.canBeHit = true;
                    part.dented = false;
                }
            // A point that its box lets around the pivot would spin the part (round lamps, whose turn nobody sees)
            const LooseBox& l = part.limit;
            const Vec3f d = {part.pivot.x - l.center.x, part.pivot.y - l.center.y, part.pivot.z - l.center.z};
            const float reach[3] = {
                std::fabs(d.x) - std::fabs(l.axes[0].x) * l.half.x - std::fabs(l.axes[1].x) * l.half.y - std::fabs(l.axes[2].x) * l.half.z,
                std::fabs(d.y) - std::fabs(l.axes[0].y) * l.half.x - std::fabs(l.axes[1].y) * l.half.y - std::fabs(l.axes[2].y) * l.half.z,
                std::fabs(d.z) - std::fabs(l.axes[0].z) * l.half.x - std::fabs(l.axes[1].z) * l.half.y - std::fabs(l.axes[2].z) * l.half.z};
            const float arm[3] = {part.rest.x - part.pivot.x, part.rest.y - part.pivot.y, part.rest.z - part.pivot.z};
            const float arm2 = arm[0] * arm[0] + arm[1] * arm[1] + arm[2] * arm[2];
            for (uint32_t axis = 0u; axis < 3u; ++axis)
                if (reach[(axis + 1u) % 3u] < 0.0f && reach[(axis + 2u) % 3u] < 0.0f &&
                    arm2 - arm[axis] * arm[axis] < 0.25f * arm2)
                    part.rule.axes &= static_cast<uint8_t>(~(1u << axis));
            if (hasPoint && hasBox && part.rule.axes != 0u)
                rig.loose.push_back(part);
            break;
        }
    }

    // 2. One Vertex1Blend_Z mesh (shaderId 2) of all parts in rest pose, one bone per part: the model's bounds and
    // wheel positions, and the shadow caster, which needs a single draw this way. Split only above 60k vertices
    // or 21 bones.
    DpcSkin assembledSkin;
    assembledSkin.linkId = skinLink;
    assembledSkin.header.nameCrc = canonicalVehCrc;
    assembledSkin.header.datasLinkId = skelLink;
    assembledSkin.header.valid = true;
    assembledSkin.bodyLoaded = true;

    constexpr uint32_t kSkinnedStride = 48u; // Vertex1Blend_Z
    DpcMesh curMesh;
    std::vector<uint8_t> curBytes;
    std::vector<uint16_t> curIndices;
    std::vector<int32_t> curPalette;
    uint32_t casterMaterial = 0u;

    const auto flushAssembledMesh = [&]() {
        if (curIndices.empty())
            return;
        while (inOutScene->FindMesh(meshLink))
            ++meshLink;
        curMesh.linkId = meshLink++;
        curMesh.header.nameCrc = canonicalVehCrc;
        curMesh.header.valid = true;
        curMesh.bodyLoaded = true;
        curMesh.vbs.resize(1u);
        curMesh.ibs.resize(1u);
        curMesh.vbs[0].stride = kSkinnedStride;
        curMesh.vbs[0].vertexCount = static_cast<uint32_t>(curBytes.size() / kSkinnedStride);
        curMesh.vbs[0].bytes.swap(curBytes);

        DpcSkinMeshBinding binding;
        binding.meshLinkId = curMesh.linkId;
        DpcSkinSection sec;
        for (uint32_t k = 0u; k < kMaxVehicleBonePalette; ++k)
            sec.bonePalette[k] = k < curPalette.size() ? curPalette[k] : (k == curPalette.size() ? -2 : -1);
        binding.sections.push_back(sec);

        DpcDrawGroup dg;
        dg.primType = PrimitiveTriangleList;
        dg.shaderId = 2u;
        dg.numVertices = curMesh.vbs[0].vertexCount;
        dg.primCount = static_cast<uint32_t>(curIndices.size() / 3u);
        dg.stride = static_cast<uint16_t>(kSkinnedStride);
        dg.materialLinkId = casterMaterial;
        curMesh.groups.push_back(dg);
        curMesh.ibs[0].indices.swap(curIndices);
        curMesh.ibs[0].indexCount = static_cast<uint32_t>(curMesh.ibs[0].indices.size());
        if (curMesh.hasBounds)
        {
            ExpandBounds3(&inOutScene->bboxMin, &inOutScene->bboxMax, &inOutScene->hasBounds, curMesh.bboxMin);
            ExpandBounds3(&inOutScene->bboxMin, &inOutScene->bboxMax, &inOutScene->hasBounds, curMesh.bboxMax);
        }
        assembledSkin.meshLinkIds.push_back(curMesh.linkId);
        assembledSkin.bindings.push_back(binding);
        inOutScene->meshes.push_back(static_cast<DpcMesh&&>(curMesh));
        curMesh = DpcMesh();
        curBytes.clear();
        curIndices.clear();
        curPalette.clear();
    };

    VertexNumbers assembled;
    std::vector<uint32_t> tris;
    for (size_t ai = 0u; ai < attachments.size(); ++ai)
    {
        const PartAttachment& pa = attachments[ai];
        const auto pit = streamedParts.find(pa.meshLinkId);
        if (pit == streamedParts.end())
            continue;
        const DpcMesh& src = pit->second;
        const std::vector<uint32_t>& mats = partGroupMaterials[pa.meshLinkId];
        const Mat4& toChassis = restPoses[ai].toChassis;

        assembled.Clear();
        for (size_t gi = 0u; gi < src.groups.size(); ++gi)
        {
            if (mats[gi] == kGroupNotDrawn)
                continue;
            const DpcMaterial* mat = findMaterial(mats[gi]);
            if (mat && (mat->flags & kMaterialBlended) != 0u)
                continue; // Glass and lamp glow cast no shadow
            ExpandGroupTriangles(src, gi, &tris);
            if (tris.empty())
                continue;

            int32_t palSlot = -1;
            for (size_t k = 0u; k < curPalette.size(); ++k)
            {
                if (curPalette[k] == static_cast<int32_t>(pa.boneIndex))
                    palSlot = static_cast<int32_t>(k);
            }
            if ((palSlot < 0 && curPalette.size() >= kMaxVehicleBonePalette) ||
                curBytes.size() / kSkinnedStride + tris.size() > 60000u)
            {
                flushAssembledMesh();
                assembled.Clear();
                palSlot = -1;
            }
            if (palSlot < 0)
            {
                palSlot = static_cast<int32_t>(curPalette.size());
                curPalette.push_back(static_cast<int32_t>(pa.boneIndex));
            }

            if (casterMaterial == 0u)
                casterMaterial = mats[gi];

            const uint32_t vbIndex = src.groups[gi].vbIndex;
            const DpcVertexStream& svb = src.vbs[vbIndex];
            std::vector<int32_t>& numbers = assembled.Of(src, vbIndex);
            for (const uint32_t srcVertex : tris)
            {
                if (numbers[srcVertex] >= 0)
                {
                    curIndices.push_back(static_cast<uint16_t>(numbers[srcVertex]));
                    continue;
                }
                const uint16_t newVertex = static_cast<uint16_t>(curBytes.size() / kSkinnedStride);
                numbers[srcVertex] = newVertex;
                curIndices.push_back(newVertex);

                const uint8_t* raw = svb.bytes.data() + static_cast<size_t>(srcVertex) * svb.stride;
                Vec3f local = {};
                std::memcpy(&local, raw, 12u);
                const Vec3f pos = TransformPoint3x4(local, toChassis);
                ExpandBounds3(&curMesh.bboxMin, &curMesh.bboxMax, &curMesh.hasBounds, pos);
                uint32_t tangent = 0u, normal = 0u;
                std::memcpy(&tangent, raw + 12u, 4u);
                std::memcpy(&normal, raw + 16u, 4u);
                tangent = RotatePackedD3dNormal(tangent, toChassis, true);
                normal = RotatePackedD3dNormal(normal, toChassis, false);
                const float blendIndices[4] = {static_cast<float>(palSlot) * 6.0f, 0.0f, 0.0f, 0.0f};
                const float blendWeight = 1.0f;

                const size_t at = curBytes.size();
                curBytes.resize(at + kSkinnedStride, 0u);
                uint8_t* dst = curBytes.data() + at;
                std::memcpy(dst + 0u, &pos, 12u);
                std::memcpy(dst + 12u, &tangent, 4u);
                std::memcpy(dst + 16u, &normal, 4u);
                std::memcpy(dst + 20u, raw + 20u, 8u);
                std::memcpy(dst + 28u, blendIndices, 16u);
                std::memcpy(dst + 44u, &blendWeight, 4u);
            }
        }
    }
    flushAssembledMesh();
    if (assembledSkin.meshLinkIds.empty())
        return false;
    inOutScene->vehicleRigs.push_back(static_cast<VehicleRig&&>(rig));

    DpcSkel outSkel = veh.skel;
    outSkel.linkId = skelLink;
    outSkel.nameCrc = canonicalVehCrc;
    outSkel.bodyLoaded = true;

    DpcLod outLod;
    outLod.linkId = lodLink;
    outLod.header.nameCrc = canonicalVehCrc;
    outLod.header.datasLinkId = skelLink;
    outLod.header.valid = true;
    outLod.bodyLoaded = true;
    outLod.partLinkIds.push_back(skinLink);
    outLod.skelLinkId = skelLink;

    inOutScene->skels.push_back(static_cast<DpcSkel&&>(outSkel));
    inOutScene->skins.push_back(static_cast<DpcSkin&&>(assembledSkin));
    inOutScene->lods.push_back(static_cast<DpcLod&&>(outLod));
    if (outLodLinkId)
        *outLodLinkId = lodLink;

    // Append deduplicated DpcMaterials & streamed DpcBitmaps within `maxSceneBytes`.
    uint32_t curMeshBytes = 0u;
    uint32_t curBmpBytes  = 0u;
    uint32_t curTotalBytes = 0u;
    ComputeDpcSceneMemoryFootprint(*inOutScene, &curMeshBytes, &curBmpBytes, &curTotalBytes);

    for (uint32_t mlid : neededMatLinks)
    {
        if (inOutScene->FindMaterial(mlid) == nullptr)
        {
            DpcMaterial mat;
            bool gotMat = false;
            if (const DpcMaterial* sm = FindSlotMaterial(slot, mlid))
            {
                mat = *sm;
                gotMat = true;
            }
            else if (sharedCat_ && sharedCat_->FindMaterialByLinkId(mlid, &mat))
            {
                gotMat = true;
            }
            if (gotMat)
                inOutScene->materials.push_back(mat);
        }
        for (DpcMaterial& m : inOutScene->materials)
        {
            if (m.linkId == mlid)
                m.scatteringOnly = true;
        }

        const DpcMaterial* sceneMat = inOutScene->FindMaterial(mlid);
        if (!sceneMat)
            continue;
        const uint32_t texLinks[8] = {
            sceneMat->textureLinkIds[0], sceneMat->textureLinkIds[1],
            sceneMat->textureLinkIds[2], sceneMat->textureLinkIds[3],
            sceneMat->textureLinkIds[4], sceneMat->textureLinkIds[5],
            sceneMat->textureLinkIds[6], sceneMat->textureLinkIds[7],
        };

        for (int s = 0; s < 8; ++s)
        {
            const uint32_t tlid = texLinks[s];
            if (s == 1 || tlid == 0u || maxDiffuseDim == kNoTextures || inOutScene->FindBitmap(tlid) != nullptr) // 1: the shared reflection cube
                continue;
            const uint32_t capDim = (s == 0) ? maxDiffuseDim : maxAuxTextureDim;
            DpcBitmap bmp;
            bool gotBmp = FetchSlotBitmap(slot, tlid, capDim, &bmp);
            if (!gotBmp && sharedCat_ && sharedCat_->FetchBitmapByLinkId(tlid, &bmp))
            {
                if (capDim > 0u)
                    TrimDpcBitmapToMaxDimension(&bmp, capDim);
                gotBmp = true;
            }
            if (!gotBmp)
                continue;

            // If adding this bitmap would exceed `maxSceneBytes`, aggressively trim mips down to 128/64 first.
            if (maxSceneBytes > 0u && curTotalBytes + bmp.pixels.size() > maxSceneBytes)
            {
                TrimDpcBitmapToMaxDimension(&bmp, (s == 0) ? 256u : 128u);
                if (curTotalBytes + bmp.pixels.size() > maxSceneBytes)
                    TrimDpcBitmapToMaxDimension(&bmp, 64u);
                if (curTotalBytes + bmp.pixels.size() > maxSceneBytes && s != 0)
                    continue; // Skip optional auxiliary map rather than breaching budget
            }

            curTotalBytes += static_cast<uint32_t>(bmp.pixels.size());
            inOutScene->bitmaps.push_back(static_cast<DpcBitmap&&>(bmp));
        }
    }

    return true;
}

bool MultiCategoryVehicleBank::StreamSingleCategoryVehicle(VehicleArchiveCategory cat,
                                                           uint32_t entryIdx,
                                                           DpcScene* outScene,
                                                           VehicleCatalog* outCatalog,
                                                           CategoryVehicleLod preferredLod,
                                                           uint32_t maxDiffuseDim,
                                                           uint32_t maxAuxTextureDim) const
{
    if (!outScene)
        return false;
    *outScene = DpcScene();
    if (!AppendCategoryVehicleToScene(cat, entryIdx, outScene, preferredLod,
                                      maxDiffuseDim, maxAuxTextureDim, 0u))
    {
        return false;
    }
    if (outCatalog)
    {
        if (!BuildCatalogPreservingOversizedVehicleBounds(outScene, outCatalog) || outCatalog->vehicles.empty())
            return false;
    }
    return true;
}

bool MultiCategoryVehicleBank::BuildMultiCategoryShowcaseScene(DpcScene* outScene,
                                                               VehicleCatalog* outCatalog,
                                                               std::vector<int32_t>* outSpecIndices,
                                                               const MultiCategoryShowcaseOptions* options,
                                                               MultiCategoryShowcaseStats* outStats) const
{
    if (!outScene || !outCatalog)
        return false;

    const MultiCategoryShowcaseOptions defaultOpts;
    const MultiCategoryShowcaseOptions& opts = options ? *options : defaultOpts;

    *outScene = DpcScene();
    *outCatalog = VehicleCatalog();
    if (outSpecIndices)
        outSpecIndices->clear();

    MultiCategoryShowcaseStats stats;
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
        stats.categoryCatalogIndices[c] = -1;

    if (opts.optionalBaseVehDpcPath && opts.optionalBaseVehDpcPath[0])
    {
        DpcScene baseScene;
        if (LoadDpcSceneFromFile(opts.optionalBaseVehDpcPath, &baseScene))
        {
            for (size_t i = 0u; i < baseScene.bitmaps.size(); ++i)
                TrimDpcBitmapToMaxDimension(&baseScene.bitmaps[i], opts.maxDiffuseDim);
            *outScene = static_cast<DpcScene&&>(baseScene);
        }
    }

    // Stream 1 curated representative retail vehicle from each open category (BIKE, QUAD, BUGGY, TRUCK, MUSCLE, SUV).
    uint32_t streamedCats = 0u;
    const auto stopped = [&opts] { return opts.stop && opts.stop->load(); };
    for (uint32_t s = 0u; s < opts.raceSpecCount && !stopped(); ++s)
    {
        for (uint32_t c = 0u; c <= kVehicleArchiveCategoryCount; ++c)
        {
            const CategorySlot& slot = c < kVehicleArchiveCategoryCount ? slots_[c] : bonusSlot_;
            const auto found = std::find_if(slot.vehicles.begin(), slot.vehicles.end(), [&](const auto& vehicle)
                                            { return vehicle.matchedSpecIndex == opts.raceSpecs[s]; });
            uint32_t lodLink = 0u;
            if (!slot.isOpen || found == slot.vehicles.end())
                continue;
            if (AppendSlotVehicleToScene(slot, c, static_cast<uint32_t>(found - slot.vehicles.begin()), outScene,
                                         opts.preferredLod, opts.maxDiffuseDim, opts.maxAuxTextureDim,
                                         opts.maxTotalSceneBytes, &lodLink))
                ++streamedCats;
            break;
        }
    }
    for (uint32_t c = 0u; opts.raceSpecCount == 0u && c < kVehicleArchiveCategoryCount && !stopped(); ++c)
    {
        const VehicleArchiveCategory cat = static_cast<VehicleArchiveCategory>(c);
        if (!IsCategoryOpen(cat) || slots_[c].vehicles.empty())
            continue;

        // Prefer an entry whose VehicleSpecEntry::vehClass matches the archive category name (e.g. "SUV" in SUV.DPC),
        // falling back to the first spec-matched entry.
        const char* wantedClass = GetVehicleArchiveCategoryName(cat);
        uint32_t chosenEntry = 0u;
        bool foundExactClass = false;
        if (specDb_)
        {
            for (size_t ei = 0u; ei < slots_[c].vehicles.size(); ++ei)
            {
                const int32_t sIdx = slots_[c].vehicles[ei].matchedSpecIndex;
                const VehicleSpecEntry* se = (sIdx >= 0) ? specDb_->GetEntry(sIdx) : nullptr;
                if (se && se->vehClass == wantedClass)
                {
                    chosenEntry = static_cast<uint32_t>(ei);
                    foundExactClass = true;
                    break;
                }
            }
        }
        if (!foundExactClass)
        {
            for (size_t ei = 0u; ei < slots_[c].vehicles.size(); ++ei)
            {
                if (slots_[c].vehicles[ei].matchedSpecIndex >= 0)
                {
                    chosenEntry = static_cast<uint32_t>(ei);
                    break;
                }
            }
        }

        uint32_t appendedLodLink = 0u;
        if (AppendSlotVehicleToScene(slots_[c], c, chosenEntry, outScene, opts.preferredLod,
                                     opts.maxDiffuseDim, opts.maxAuxTextureDim,
                                     opts.maxTotalSceneBytes, &appendedLodLink))
        {
            ++streamedCats;
            stats.categoryCatalogIndices[c] = static_cast<int32_t>(appendedLodLink);
        }
    }

    std::vector<uint32_t> trafficLodLinks;
    for (uint32_t t = 0u; bonusSlot_.isOpen && t < opts.trafficMeshIdCount && !stopped(); ++t)
    {
        for (size_t ei = 0u; ei < bonusSlot_.vehicles.size(); ++ei)
        {
            uint32_t lodLink = 0u;
            if (bonusSlot_.vehicles[ei].specMeshId != opts.trafficMeshIds[t])
                continue;
            if (AppendSlotVehicleToScene(bonusSlot_, kVehicleArchiveCategoryCount, static_cast<uint32_t>(ei), outScene,
                                         opts.preferredLod, opts.maxDiffuseDim, opts.maxAuxTextureDim,
                                         opts.maxTotalSceneBytes, &lodLink))
                trafficLodLinks.push_back(lodLink);
            break;
        }
    }

    if (stopped() || (streamedCats == 0u && outScene->meshes.empty()))
        return false;

    // Backfill any remaining external bitmaps from SharedArchiveCatalog within remaining byte budget.
    uint32_t meshB = 0u;
    uint32_t bmpB  = 0u;
    uint32_t totB  = 0u;
    ComputeDpcSceneMemoryFootprint(*outScene, &meshB, &bmpB, &totB);
    if (sharedCat_ && opts.maxTotalSceneBytes > totB)
    {
        const uint32_t headroom = opts.maxTotalSceneBytes - totB;
        uint32_t resolved = 0u;
        sharedCat_->BackfillMissingSceneBitmaps(outScene, 64u, headroom, &resolved, nullptr);
        stats.backfilledSharedBitmaps = resolved;
    }

    // Enforce strict <= maxTotalSceneBytes cap if raw base + 6 categories approached the ceiling.
    ComputeDpcSceneMemoryFootprint(*outScene, &meshB, &bmpB, &totB);
    if (opts.maxTotalSceneBytes > 0u && totB > opts.maxTotalSceneBytes)
    {
        const uint32_t fallbackCaps[3] = {256u, 128u, 64u};
        for (int pass = 0; pass < 3 && totB > opts.maxTotalSceneBytes; ++pass)
        {
            for (size_t bi = 0u; bi < outScene->bitmaps.size() && totB > opts.maxTotalSceneBytes; ++bi)
            {
                const size_t oldSz = outScene->bitmaps[bi].pixels.size();
                if (TrimDpcBitmapToMaxDimension(&outScene->bitmaps[bi], fallbackCaps[pass]))
                {
                    const size_t newSz = outScene->bitmaps[bi].pixels.size();
                    totB -= static_cast<uint32_t>(oldSz - newSz);
                }
            }
        }
        ComputeDpcSceneMemoryFootprint(*outScene, &meshB, &bmpB, &totB);
    }

    if (!BuildCatalogPreservingOversizedVehicleBounds(outScene, outCatalog) || outCatalog->vehicles.empty())
        return false;

    // Resolve categoryCatalogIndices from temporary lodLinkId tag into actual `outCatalog->vehicles` indices
    // and apply Bike/Quad FORK steering bone roles.
    for (uint32_t c = 0u; c < kVehicleArchiveCategoryCount; ++c)
    {
        if (stats.categoryCatalogIndices[c] == -1)
            continue;
        const uint32_t wantedLodLink = static_cast<uint32_t>(stats.categoryCatalogIndices[c]);
        int32_t catIdx = -1;
        for (size_t vi = 0u; vi < outCatalog->vehicles.size(); ++vi)
        {
            if (outCatalog->vehicles[vi].lodLinkId == wantedLodLink)
            {
                catIdx = static_cast<int32_t>(vi);
                break;
            }
        }
        stats.categoryCatalogIndices[c] = catIdx;
    }
    for (size_t vi = 0u; vi < outCatalog->vehicles.size() && !trafficLodLinks.empty(); ++vi)
    {
        if (std::find(trafficLodLinks.begin(), trafficLodLinks.end(), outCatalog->vehicles[vi].lodLinkId) != trafficLodLinks.end())
        {
            outCatalog->raceVehicleCount = static_cast<uint32_t>(vi);
            break;
        }
    }

    if (outSpecIndices && specDb_)
        MatchVehicleCatalogToSpecs(*outScene, *outCatalog, *specDb_, outSpecIndices);

    stats.categoriesStreamed = streamedCats;
    stats.totalVehiclesInCatalog = static_cast<uint32_t>(outCatalog->vehicles.size());
    stats.meshBytes = meshB;
    stats.bitmapBytes = bmpB;
    stats.totalBytes = totB;
    if (outStats)
        *outStats = stats;

    return true;
}

// ---------------------------------------------------------------------------------------------------------
// 3. DATAS/SHARED.DPC Environment Cubemap (0xD971E273) Reflections (sGlobalCube & sEnvmap)
// ---------------------------------------------------------------------------------------------------------

bool ValidateAndBuildEnvCubemapRecord(const DpcBitmap& cubemapBmp,
                                      SharedEnvCubemap* out,
                                      uint32_t handle)
{
    if (!out)
        return false;
    *out = SharedEnvCubemap();
    out->handle = handle ? handle : kSharedEnvCubemapHandle;

    if (!cubemapBmp.bodyLoaded || cubemapBmp.pixels.empty() ||
        cubemapBmp.kind != bitmap::kKindCube || cubemapBmp.width <= 0 || cubemapBmp.height <= 0)
    {
        return false;
    }

    out->bitmap = cubemapBmp;
    out->linkId = cubemapBmp.linkId;

    std::memset(out->engineBitmapRec, 0, sizeof(out->engineBitmapRec));
    std::memcpy(out->engineBitmapRec + bitmap::kOffNameHash, &out->bitmap.nameCrc, 4u);
    const uint32_t dataAddr32 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out->bitmap.pixels.data()));
    std::memcpy(out->engineBitmapRec + bitmap::kOffData, &dataAddr32, 4u);
    const int16_t initSlot = -1;
    std::memcpy(out->engineBitmapRec + bitmap::kOffSlot, &initSlot, 2u);
    std::memcpy(out->engineBitmapRec + 0x12u, out->bitmap.rawHeader28, 0x1Cu);

    bitmap::BitmapView view;
    bitmap::ReadBitmapView(out->engineBitmapRec, &view);
    bitmap::TexturePlan plan;
    const char* why = nullptr;
    if (!bitmap::PlanTexture(view, out->bitmap.pixels.data(),
                             static_cast<uint32_t>(out->bitmap.pixels.size()), &plan, &why))
    {
        return false;
    }
    if (!plan.desc.cube || plan.pixelOffset + plan.sourceBytes > out->bitmap.pixels.size())
        return false;

    out->planValid          = true;
    out->planIsCube         = plan.desc.cube;
    out->plannedFaceWidth   = plan.desc.width;
    out->plannedFaceHeight  = plan.desc.height;
    out->plannedMipCount    = plan.desc.mipCount;
    out->plannedSourceBytes = plan.sourceBytes;
    out->loaded             = true;
    return true;
}

bool LoadSharedEnvCubemap(const SharedArchiveCatalog& catalog,
                          SharedEnvCubemap* out,
                          Renderer* r,
                          uint32_t preferredLinkId,
                          uint32_t handle)
{
    if (!out)
        return false;
    ReleaseSharedEnvCubemap(r, out);

    DpcBitmap bmp;
    bool fetched = false;
    if (preferredLinkId != 0u && catalog.FetchBitmapByLinkId(preferredLinkId, &bmp) &&
        bmp.kind == bitmap::kKindCube && !bmp.pixels.empty())
    {
        fetched = true;
    }
    if (!fetched)
    {
        const uint32_t fallbackLink = catalog.FindFirstCubemapLinkId();
        if (fallbackLink != 0u && catalog.FetchBitmapByLinkId(fallbackLink, &bmp) &&
            bmp.kind == bitmap::kKindCube && !bmp.pixels.empty())
        {
            fetched = true;
        }
    }
    if (!fetched)
        return false;

    if (!ValidateAndBuildEnvCubemapRecord(bmp, out, handle))
        return false;

    RegisterLiveEnvCubemap(out);

#ifdef __vita__
    RegisterExtraEngineHandleResolver(&ResolveSharedEnvCubemapHandle);
    if (r != nullptr)
    {
        out->gxmTextureSlot = gxm::SlotForBitmap(
            reinterpret_cast<EngineBitmap*>(out->engineBitmapRec), nullptr);
    }
#else
    (void)r;
#endif
    return true;
}

void* ResolveSharedEnvCubemapHandle(uint32_t handle)
{
    if (handle == 0u)
        return nullptr;
    for (size_t i = 0u; i < kMaxLiveEnvCubemaps; ++i)
    {
        SharedEnvCubemap* cube = g_liveEnvCubemaps[i];
        if (cube && cube->loaded && cube->handle == handle)
            return reinterpret_cast<EngineBitmap*>(cube->engineBitmapRec);
    }
    return nullptr;
}

void ReleaseSharedEnvCubemap(Renderer* r, SharedEnvCubemap* envCube)
{
    if (!envCube)
        return;
    UnregisterLiveEnvCubemap(envCube);
#ifdef __vita__
    if (envCube->loaded)
    {
        int16_t slot = -1;
        std::memcpy(&slot, envCube->engineBitmapRec + bitmap::kOffSlot, 2u);
        if (slot >= 0)
        {
            gxm::BitmapSlotForget(static_cast<uint16_t>(slot));
            if (r)
                r->ReleaseTextureSlot(static_cast<uint32_t>(static_cast<uint16_t>(slot)));
        }
    }
#else
    (void)r;
#endif
    *envCube = SharedEnvCubemap();
    const int16_t initSlot = -1;
    std::memcpy(envCube->engineBitmapRec + bitmap::kOffSlot, &initSlot, 2u);
}

#ifdef __vita__

bool ApplySharedEnvCubemapToQueueItem(SharedEnvCubemap* envCube, QueueItem* item)
{
    if (!envCube || !envCube->loaded)
        return false;
    QueueItem& target = item ? *item : CurrentQueueItem();
    const uint32_t bmpPtr32 = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(envCube->engineBitmapRec));
    target.setSpecialBitmap(5, bmpPtr32); // sGlobalCube (src/gxm_drawgame.cpp)
    return true;
}

uint32_t PatchSceneMaterialsWithEnvCubemap(const DpcScene& scene,
                                           GxmUploadedScene* gpuScene,
                                           const SharedEnvCubemap& envCube,
                                           bool forceAllEligible)
{
    if (!gpuScene || !envCube.loaded || envCube.handle == 0u)
        return 0u;

    constexpr size_t kEngineMaterialStride = 0xC4u;
    const size_t matCount = gpuScene->materialLinkIds.size();
    if (gpuScene->materialStorage.size() < matCount * kEngineMaterialStride)
        return 0u;

    uint32_t patched = 0u;
    for (size_t mi = 0u; mi < matCount; ++mi)
    {
        uint8_t* rec = gpuScene->materialStorage.data() + mi * kEngineMaterialStride;
        const uint32_t matLinkId = gpuScene->materialLinkIds[mi];
        const DpcMaterial* sceneMat = scene.FindMaterial(matLinkId);
        if (sceneMat && sceneMat->scatteringOnly)
            continue; // Vehicles reflect the global cube, chosen by the material's own reflection link

        uint32_t existingEnvHandle = 0u;
        std::memcpy(&existingEnvHandle, rec + bitmap::kMatOffTextureHandle0 + 4u, 4u);
        if (existingEnvHandle != 0u)
            continue;

        const float f8C = ReadLeF32(rec + 0x8Cu);
        const float f90 = ReadLeF32(rec + 0x90u);
        const bool hasReflParams = (std::fabs(f8C) + std::fabs(f90)) > 1.0e-5f;
        if (!hasReflParams && !forceAllEligible)
            continue;

        uint16_t origBits = 0u;
        std::memcpy(&origBits, rec + 0x44u, 2u);
        uint16_t newBits = static_cast<uint16_t>(origBits | 0x02u); // bit 1 = sEnvmap
        if (hasReflParams)
            newBits = static_cast<uint16_t>(newBits | 0x100u);

        const uint32_t matFlags = ReadLe32(rec + bitmap::kMatOffFlags);

        // Verify gameshader::SelectTechnique accepts `newBits` on every mesh shaderId using this material.
        auto canSelect = [&](uint16_t sid) -> bool {
            gameshader::PassKey tk;
            tk.variantSelector = 2u;
            tk.shaderId = sid;
            tk.kind = 0u;
            tk.materialFlags = matFlags;
            tk.materialBits = newBits;
            tk.rendererMaskA = 0u;
            tk.rendererMaskB = 0xFFFFu;
            gameshader::Selection ts;
            return gameshader::SelectTechnique(tk, &ts);
        };

        bool allCompatible = true;
        bool foundRef = false;
        for (size_t sm = 0u; sm < scene.meshes.size(); ++sm)
        {
            const DpcMesh& dm = scene.meshes[sm];
            for (size_t gi = 0u; gi < dm.groups.size(); ++gi)
            {
                const DpcDrawGroup& dg = dm.groups[gi];
                if (dg.materialLinkId == matLinkId && dg.shaderId != 8u && IsValidMeshShaderId(dg.shaderId))
                {
                    foundRef = true;
                    if (!canSelect(dg.shaderId))
                    {
                        allCompatible = false;
                        break;
                    }
                }
            }
            if (!allCompatible)
                break;
        }
        if (!foundRef && !canSelect(2u))
            allCompatible = false;
        if (!allCompatible)
            continue;

        std::memcpy(rec + bitmap::kMatOffTextureHandle0 + 4u, &envCube.handle, 4u);
        std::memcpy(rec + 0x44u, &newBits, 2u);
        ++patched;
    }
    return patched;
}

void ReleasePlayerVehicleSlot(Renderer* r, GxmPlayerVehicleSlot* slot)
{
    if (!slot)
        return;

    const uint32_t preservedHandleBase =
        (slot->handleBase != 0u) ? slot->handleBase : kDefaultPlayerVehicleHandleBase;

    UnregisterChaseCameraSceneHandles(&slot->gpu);
    UnregisterUploadedSceneHandles(&slot->gpu);

    ReleaseUploadedScene(r, &slot->gpu);

    slot->scene = DpcScene();
    slot->catalog = VehicleCatalog();
    slot->loadedGlobalIdx = 0xFFFFFFFFu;
    slot->specIndex = -1;
    slot->handleBase = preservedHandleBase;
    slot->dents = VehicleDents();
    ResetVehicleLoose(&slot->loose);
    slot->dentBuffers[0] = slot->dentBuffers[1] = nullptr;
    slot->dentShown = slot->dentPictures = 0u;
    slot->dentsToWrite = false;
    slot->dentStreams = EngineMeshStreams();
    slot->dentMeshes.clear();
}

// > 0: the player's vehicle casts its shadow with this level of the game's data (2 or 3) in place of the finest. Read when it is loaded.
tune::Tunable gCarCaster("carcaster", 0);

bool ActivatePlayerVehicleOnGxm(Renderer* r,
                                const MultiCategoryVehicleBank& bank,
                                uint32_t globalIdx,
                                GxmPlayerVehicleSlot* slot,
                                const SharedEnvCubemap* envCube,
                                uint32_t livery)
{
    if (!r || !slot)
        return false;

    if (slot->loadedGlobalIdx == globalIdx && slot->loadedLivery == livery &&
        !slot->catalog.vehicles.empty() &&
        !slot->gpu.submeshes.empty())
    {
        return true;
    }

    const uint32_t hBase = (slot->handleBase != 0u) ? slot->handleBase : kDefaultPlayerVehicleHandleBase;
    ReleasePlayerVehicleSlot(r, slot);
    slot->handleBase = hBase;

    if (!bank.StreamSinglePlayableVehicleScene(globalIdx,
                                               &slot->scene,
                                               &slot->catalog,
                                               &slot->specIndex,
                                               kDefaultPlayerVehicleMaxSceneBytes,
                                               CategoryVehicleLod::Lod1, livery))
    {
        ReleasePlayerVehicleSlot(r, slot);
        return false;
    }
    const int caster = std::min(gCarCaster.get(), 3);
    const bool coarse = slot->coarseShadow;
    if (caster > 1 && bank.CastFromLevel(globalIdx, static_cast<CategoryVehicleLod>(caster), &slot->scene, &slot->catalog))
    {
        FUELGX_LOG("[shadow] the vehicle casts with its level %d\n", caster);
        slot->coarseShadow = false; // coarse already
    }
    const bool uploaded = UploadVehicleSlot(r, slot, envCube);
    slot->coarseShadow = coarse;
    if (!uploaded)
    {
        ReleasePlayerVehicleSlot(r, slot);
        return false;
    }
    slot->loadedGlobalIdx = globalIdx;
    slot->loadedLivery = livery;
    return true;
}

bool UploadVehicleSlot(Renderer* r, GxmPlayerVehicleSlot* slot, const SharedEnvCubemap* envCube)
{
    OrderSceneTriangles(&slot->scene, false, "vehicle");
    if (!UploadSceneToGxm(r, slot->scene, &slot->gpu, slot->handleBase, false, &slot->scene))
        return false;

    if (envCube && envCube->loaded)
        PatchSceneMaterialsWithEnvCubemap(slot->scene, &slot->gpu, *envCube, false);

    RegisterChaseCameraSceneHandles(&slot->gpu);
    if (slot->coarseShadow)
        AskCoarseShadow(slot->scene, &slot->gpu);

    if (!slot->catalog.vehicles.empty() && !slot->catalog.vehicles[0].rig.dents.points.empty())
    {
        const VehicleDentMesh& mesh = slot->catalog.vehicles[0].rig.dents;
        const uint32_t bytes = mesh.vertexCount * 3u * static_cast<uint32_t>(sizeof(float));
        bool made = true;
        for (VertexBuffer*& stream : slot->dentBuffers)
        {
            stream = r->CreateVertexBuffer(bytes, BufferPoolManaged | BufferWriteOnly);
            void* zeros = stream ? gxm::LockVertexBuffer(stream, 0, 0, 0) : nullptr;
            if (stream)
                slot->gpu.vertexBuffers.push_back(stream);
            made = made && zeros;
            if (!zeros)
                continue;
            std::memset(zeros, 0, bytes);
            gxm::UnlockVertexBuffer(stream);
        }
        if (made)
        {
            slot->dentStreams.stream[0] = slot->dentBuffers[0];
            slot->dents.moved.assign(mesh.points.size(), uint8_t{0});
            slot->dentMeshes.assign(slot->gpu.submeshes.size(), EngineMesh());
            for (size_t i = 0u; i < slot->gpu.submeshes.size(); ++i)
            {
                const GxmDrawSubmesh& sub = slot->gpu.submeshes[i];
                if (sub.meshLinkId != mesh.meshLinkId || sub.mesh.shaderId != 0u ||
                    slot->scene.meshes[sub.meshIndex].groups[sub.groupIndex].vbIndex != mesh.vertexBuffer)
                    continue;
                slot->dentMeshes[i] = sub.mesh;
                slot->dentMeshes[i].shaderId = 8u; // VertexND_Z with the morph stream
                slot->dentMeshes[i].extraStreams = &slot->dentStreams;
            }
            FUELGX_LOG("[veh] dents: %u points, %u of %u vertices\n", static_cast<unsigned>(mesh.points.size()),
                       static_cast<unsigned>(mesh.vertices.size()), static_cast<unsigned>(mesh.vertexCount));
        }
    }

    // Free duplicate CPU mesh VB/IB/point vectors, bitmaps, and materials while retaining `slot->scene.skels`
    // (plus lightweight Lod_Z / Skin_Z / Mesh_Z headers) for `EnqueueVehicleDraws`.
    for (size_t mi = 0u; mi < slot->scene.meshes.size(); ++mi)
    {
        DpcMesh& m = slot->scene.meshes[mi];
        std::vector<DpcVertexStream>().swap(m.vbs);
        std::vector<DpcIndexStream>().swap(m.ibs);
        std::vector<Vec3f>().swap(m.cpuPoints);
        std::vector<DpcDrawGroup>().swap(m.groups);
        std::vector<uint32_t>().swap(m.materialLinkIds);
        std::vector<uint32_t>().swap(m.materialNameCrcs);
    }
    std::vector<DpcSurface>().swap(slot->scene.surfaces);
    std::vector<DpcBitmap>().swap(slot->scene.bitmaps);
    std::vector<DpcMaterial>().swap(slot->scene.materials);
    std::vector<DpcMaterialObj>().swap(slot->scene.materialObjs);

    return true;
}

void ShowPlayerVehicleDamage(GxmPlayerVehicleSlot* slot, const float (&damage)[kDamageParts], const Vec3f& bodyCenter,
                             const Vec3f& bodyHalf)
{
    if (slot->catalog.vehicles.empty() || !VehicleDentsAreOld(slot->dents, damage))
        return;
    if (UpdateVehicleDents(slot->catalog.vehicles[0].rig.dents, bodyCenter, bodyHalf, damage, &slot->dents))
        slot->dentsToWrite = true;
}

void WritePlayerVehicleDents(GxmPlayerVehicleSlot* slot)
{
    ++slot->dentPictures;
    if (!slot->dentsToWrite || slot->dentMeshes.empty() || slot->dentPictures <= FUELGX_DISPLAY_BUFFERS + 1u)
        return;
    VertexBuffer* next = slot->dentBuffers[1u - slot->dentShown];
    float* stream = static_cast<float*>(gxm::LockVertexBuffer(next, 0, 0, gxm::kLockNoOverwrite));
    if (!stream)
        return;
    WriteVehicleDents(slot->catalog.vehicles[0].rig.dents, slot->dents, stream);
    gxm::UnlockVertexBuffer(next);
    slot->dentShown = 1u - slot->dentShown;
    slot->dentStreams.stream[0] = next;
    slot->dentPictures = 0u;
    slot->dentsToWrite = false;
}

bool EnqueuePlayerVehicleSlotDraws(Renderer* r,
                                   const GxmPlayerVehicleSlot& slot,
                                   const VehicleState& physState,
                                   const EngineMaterial* fallbackMat,
                                   uint32_t* outSubmeshesDrawn,
                                   uint32_t paintIndex,
                                   bool receiveShadows,
                                   bool shadowCasterPass)
{
    if (slot.catalog.vehicles.empty())
        return false;
    VehicleDamageDraw damage;
    damage.loose = &slot.loose;
    damage.meshes = slot.dents.any && slot.dentMeshes.size() == slot.gpu.submeshes.size() ? slot.dentMeshes.data() : nullptr;
    return EnqueueVehicleDraws(r, slot.catalog, 0u, physState, slot.scene, slot.gpu, fallbackMat,
                               outSubmeshesDrawn, paintIndex, receiveShadows, shadowCasterPass, &damage);
}

#endif // __vita__

} // namespace fuelgx
