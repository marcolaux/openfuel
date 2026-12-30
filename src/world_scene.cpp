// src/world_scene.cpp
//
// Portable C++17 Zouna ClassManager_Z registry, low-memory block-streamed .DPC world scene-graph loader,
// and PS Vita GXM 3D world + skybox draw submitter.
#include "fuelgx/batch_choice.h"
#include "fuelgx/card_priority.h"
#include "fuelgx/car_occlusion.h"
#include "fuelgx/great_walls.h"
#include "fuelgx/mesh_pieces.h"
#include "fuelgx/occlusion.h"
#include "fuelgx/headlights.h"
#include "fuelgx/tunable.h"
#include "fuelgx/world_scene.h"
#include "fuelgx/upload_pieces.h"
#include "fuelgx/solid_check.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include <algorithm>
#include <unordered_map>
#include <utility>

#ifdef __vita__
#include <psp2/io/fcntl.h>

#include "bitmap_adapt.h"
#include "gxm_internal.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/retail_light.h"
#endif

namespace fuelgx
{

namespace
{

constexpr size_t kDpcHeaderBytes = 0x800u;
constexpr size_t kDpcRecordHeaderBytes = 0x18u;
constexpr size_t kMaxWorldArrayCount = 4u * 1024u * 1024u;

inline uint16_t ReadLe16(const uint8_t* p)
{
    return static_cast<uint16_t>(static_cast<uint16_t>(p[0]) | (static_cast<uint16_t>(p[1]) << 8));
}

inline uint32_t ReadLe32(const uint8_t* p)
{
    return static_cast<uint32_t>(p[0]) |
           (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) |
           (static_cast<uint32_t>(p[3]) << 24);
}

inline float ReadLeF32(const uint8_t* p)
{
    const uint32_t u = ReadLe32(p);
    float f = 0.0f;
    memcpy(&f, &u, sizeof(float));
    return f;
}

struct SliceReader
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
        uint8_t b[2];
        if (!bytes(b, 2u))
            return false;
        *out = ReadLe16(b);
        return true;
    }

    bool u32(uint32_t* out)
    {
        uint8_t b[4];
        if (!bytes(b, 4u))
            return false;
        *out = ReadLe32(b);
        return true;
    }

    bool f32(float* out)
    {
        uint32_t bits = 0u;
        if (!u32(&bits))
            return false;
        memcpy(out, &bits, sizeof(float));
        return true;
    }

    bool vec2(Vec2f* out)
    {
        return f32(&out->x) && f32(&out->y);
    }

    bool vec3(Vec3f* out)
    {
        return f32(&out->x) && f32(&out->y) && f32(&out->z);
    }

    bool vec4(Vec4f* out)
    {
        return f32(&out->x) && f32(&out->y) && f32(&out->z) && f32(&out->w);
    }

    bool mat4(Mat4* out)
    {
        for (int i = 0; i < 16; ++i)
        {
            if (!f32(&out->m[i]))
                return false;
        }
        return true;
    }

    bool u32Array(std::vector<uint32_t>* out, size_t maxCount = kMaxWorldArrayCount)
    {
        uint32_t count = 0u;
        if (!u32(&count) || static_cast<size_t>(count) > maxCount)
            return false;
        if (static_cast<size_t>(count) > (size - pos) / 4u)
            return false;
        out->resize(count);
        for (uint32_t i = 0u; i < count; ++i)
            (*out)[i] = ReadLe32(data + pos + static_cast<size_t>(i) * 4u);
        pos += static_cast<size_t>(count) * 4u;
        return true;
    }

    bool skipCounted(size_t elemBytes, uint32_t* countOut = nullptr)
    {
        uint32_t count = 0u;
        if (!u32(&count))
            return false;
        if (countOut)
            *countOut = count;
        if (elemBytes == 0u || count == 0u)
            return true;
        if (static_cast<size_t>(count) > (size - pos) / elemBytes)
            return false;
        pos += static_cast<size_t>(count) * elemBytes;
        return true;
    }
};

inline bool IsFiniteFloat(float v)
{
    return isfinite(v) != 0;
}

inline bool IsFiniteVec3(const Vec3f& v)
{
    return IsFiniteFloat(v.x) && IsFiniteFloat(v.y) && IsFiniteFloat(v.z);
}

inline bool IsFiniteMat4(const Mat4& m)
{
    for (int i = 0; i < 16; ++i)
    {
        if (!IsFiniteFloat(m.m[i]))
            return false;
    }
    return true;
}

inline bool IsFiniteAffineMat4(const Mat4& m)
{
    if (!IsFiniteMat4(m))
        return false;
    // Check non-degenerate upper 3x3 basis and affine bottom-right w ~ 1.0f.
    const float r0Sq = m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2];
    const float r1Sq = m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6];
    const float r2Sq = m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10];
    if (r0Sq < 1e-10f || r1Sq < 1e-10f || r2Sq < 1e-10f)
        return false;
    return fabsf(m.m[15] - 1.0f) < 1e-2f;
}

inline Mat4 IdentityMat4()
{
    Mat4 m = {};
    m.m[0] = 1.0f;
    m.m[5] = 1.0f;
    m.m[10] = 1.0f;
    m.m[15] = 1.0f;
    return m;
}

inline Vec3f TransformPointRowMajor(const Vec3f& p, const Mat4& m)
{
    return {
        p.x * m.m[0] + p.y * m.m[4] + p.z * m.m[8] + m.m[12],
        p.x * m.m[1] + p.y * m.m[5] + p.z * m.m[9] + m.m[13],
        p.x * m.m[2] + p.y * m.m[6] + p.z * m.m[10] + m.m[14],
    };
}

inline float MaxAxisScaleRowMajor(const Mat4& m)
{
    const float s0 = m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2];
    const float s1 = m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6];
    const float s2 = m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10];
    const float maxSq = (s0 > s1) ? ((s0 > s2) ? s0 : s2) : ((s1 > s2) ? s1 : s2);
    const float sm = sqrtf(maxSq);
    return IsFiniteFloat(sm) ? sm : 1.0f;
}

inline Vec3f NormalizeVec3Or(const Vec3f& v, const Vec3f& fallback)
{
    const float lenSq = v.x * v.x + v.y * v.y + v.z * v.z;
    if (!IsFiniteFloat(lenSq) || lenSq < 1e-10f)
        return fallback;
    const float inv = 1.0f / sqrtf(lenSq);
    return {v.x * inv, v.y * inv, v.z * inv};
}

inline void ExpandAabb(Vec3f* bmin, Vec3f* bmax, bool* hasBounds, const Vec3f& p)
{
    if (!IsFiniteVec3(p))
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

// UserDefineCmd_Z::MakeCommandList (0x00686250): strips '[' and ']' and converts ';' into '\n'.
std::string SanitizeZounaScriptText(const uint8_t* raw, size_t len)
{
    std::string out;
    out.reserve(len);
    for (size_t i = 0u; i < len; ++i)
    {
        const char ch = static_cast<char>(raw[i]);
        if (ch == '\0')
            break;
        if (ch == '[' || ch == ']')
            continue;
        out.push_back(ch == ';' ? '\n' : ch);
    }
    return out;
}

bool VersionHeaderIsLegacy07(const char* ver)
{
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

bool ParseResourceHeaderNameCrc(const uint8_t* hdr, size_t hdrSize, bool legacy07, uint32_t* outNameCrc)
{
    if (!hdr || !outNameCrc)
        return false;
    SliceReader r{hdr, hdrSize, 0u};
    if (!r.u32(outNameCrc))
        return false;
    if (legacy07 && r.pos < r.size)
    {
        if (!r.skipCounted(4u))
            return false;
    }
    return true;
}

// SeadHandle_Z::Load (0x00643740): 0x40-byte header + u32 gridCount*4 + u32 entryCount*0x18.
bool ParseSeadHandle(SliceReader* r, uint32_t* outGridCount, uint32_t* outEntryCount,
                     Vec3f* outMin, Vec3f* outMax, bool* outHasBounds)
{
    uint8_t hdr[0x40];
    if (!r->bytes(hdr, sizeof(hdr)))
        return false;
    if (!r->skipCounted(4u, outGridCount))
        return false;
    if (!r->skipCounted(0x18u, outEntryCount))
        return false;

    // Extract 2D/3D SEAD min/max bounds from header (+0x04..+0x1B) when non-empty.
    const Vec3f pMin = {ReadLeF32(hdr + 0x04u), ReadLeF32(hdr + 0x08u), ReadLeF32(hdr + 0x0Cu)};
    const Vec3f pMax = {ReadLeF32(hdr + 0x10u), ReadLeF32(hdr + 0x14u), ReadLeF32(hdr + 0x18u)};
    if (*outEntryCount > 0u && IsFiniteVec3(pMin) && IsFiniteVec3(pMax) &&
        pMin.x <= pMax.x && pMin.y <= pMax.y && pMin.z <= pMax.z &&
        (pMax.x - pMin.x > 1e-3f || pMax.z - pMin.z > 1e-3f))
    {
        ExpandAabb(outMin, outMax, outHasBounds, pMin);
        ExpandAabb(outMin, outMax, outHasBounds, pMax);
    }
    return true;
}

void PopulateWarpFaces(WorldWarp* w)
{
    // Exact 6-face corner indices and strip UVs from WarpPc_Z::EndLoad (0x00849AD0).
    static constexpr uint8_t kFaceCorners[6][4] = {
        {3, 0, 2, 1},
        {6, 5, 7, 4},
        {5, 6, 1, 2},
        {4, 5, 0, 1},
        {6, 7, 2, 3},
        {7, 4, 3, 0},
    };
    static constexpr Vec2f kFaceUvs[4] = {
        {0.0f, 0.0f},
        {1.0f, 0.0f},
        {0.0f, 1.0f},
        {1.0f, 1.0f},
    };

    const bool allDisabled = (w->flags & 0x80u) != 0u;
    for (int f = 0; f < 6; ++f)
    {
        WorldWarpFace& face = w->faces[f];
        for (int c = 0; c < 4; ++c)
        {
            face.positions[c] = w->corners[kFaceCorners[f][c]];
            face.uvs[c] = kFaceUvs[c];
        }
        face.rawMaterialLinkId = w->faceMaterialLinkIds[f];
        face.materialLinkId = w->resolvedFaceMaterialLinkIds[f] ? w->resolvedFaceMaterialLinkIds[f]
                                                                 : w->faceMaterialLinkIds[f];
        face.enabled = !allDisabled && ((w->flags & (1u << f)) == 0u);
    }
}

void ExtractFogRangeFromMatrix(const Mat4& m, const Vec3f& scaleHint,
                               float* outStart, float* outEnd, float* outDensity)
{
    const float sx = sqrtf(m.m[0] * m.m[0] + m.m[1] * m.m[1] + m.m[2] * m.m[2]);
    const float sy = sqrtf(m.m[4] * m.m[4] + m.m[5] * m.m[5] + m.m[6] * m.m[6]);
    const float sz = sqrtf(m.m[8] * m.m[8] + m.m[9] * m.m[9] + m.m[10] * m.m[10]);
    float extent = (sx > sz) ? sx : sz;
    if (!IsFiniteFloat(extent) || extent < 1.0f)
    {
        const float hs = (fabsf(scaleHint.x) > fabsf(scaleHint.z)) ? fabsf(scaleHint.x) : fabsf(scaleHint.z);
        extent = (IsFiniteFloat(hs) && hs >= 1.0f) ? hs : 1500.0f;
    }
    if (extent > 25000.0f)
        extent = 25000.0f;
    *outStart = extent * 0.1f;
    *outEnd = (extent > *outStart + 10.0f) ? extent : (*outStart + 500.0f);
    const float dens = (IsFiniteFloat(sy) && sy > 1e-4f) ? (1.0f / sy) : (1.0f / (*outEnd - *outStart));
    *outDensity = IsFiniteFloat(dens) ? dens : 0.001f;
}

bool CaseInsensitiveContains(const std::string& haystack, const char* needle)
{
    if (!needle || needle[0] == '\0')
        return false;
    const size_t nlen = strlen(needle);
    if (haystack.size() < nlen)
        return false;
    for (size_t i = 0u; i + nlen <= haystack.size(); ++i)
    {
        bool match = true;
        for (size_t j = 0u; j < nlen; ++j)
        {
            uint8_t a = static_cast<uint8_t>(haystack[i + j]);
            uint8_t b = static_cast<uint8_t>(needle[j]);
            if (a >= 'A' && a <= 'Z') a = static_cast<uint8_t>(a + 0x20u);
            if (b >= 'A' && b <= 'Z') b = static_cast<uint8_t>(b + 0x20u);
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

// ---------------------------------------------------------------------------------------------------------
// Complete ClassManager_Z table registered across 0x0068A2C0, 0x0081CF40, 0x00691B50, and 0x004D8380
// ---------------------------------------------------------------------------------------------------------

#define FUELGX_CLASS_ROW(name, parent) {ConstZounaNameId(name), name, parent}

constexpr ZounaClassInfo kZounaClassTable[] = {
    // Base & core engine resource/object classes (0x0068A2C0)
    FUELGX_CLASS_ROW("BaseObject_Z", ""),
    FUELGX_CLASS_ROW("ResourceObject_Z", "BaseObject_Z"),
    FUELGX_CLASS_ROW("World_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("GenWorld_Z", "Object_Z"),
    FUELGX_CLASS_ROW("SubWorld_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Object_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("ObjectData_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("ObjectDatas_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Points_Z", "Object_Z"),
    FUELGX_CLASS_ROW("PointsData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("Node_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Bitmap_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Spline_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Road_Z", "Spline_Z"),
    FUELGX_CLASS_ROW("SplineZone_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Occluder_Z", "SplineZone_Z"),
    FUELGX_CLASS_ROW("CameraZone_Z", "SplineZone_Z"),
    FUELGX_CLASS_ROW("Light_Z", "Object_Z"),
    FUELGX_CLASS_ROW("LightData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("HFog_Z", "Object_Z"),
    FUELGX_CLASS_ROW("HFogData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("Omni_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Emiter_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Tree_Z", "Object_Z"),
    FUELGX_CLASS_ROW("CollisionVol_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Camera_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Game_Z", "Object_Z"),
    FUELGX_CLASS_ROW("GameObj_Z", "Object_Z"),
    FUELGX_CLASS_ROW("MaterialAnim_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("MaterialObj_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Fonts_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("AnimFrame_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Rtc_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Graph_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("SplineGraph_Z", "Spline_Z"),
    FUELGX_CLASS_ROW("UserDefine_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Txt_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Binary_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Animation_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("GenWorldSurface_Z", "Object_Z"),
    FUELGX_CLASS_ROW("WorldRef_Z", "Object_Z"),
    FUELGX_CLASS_ROW("GwRoad_Z", "ResourceObject_Z"),

    // 3D renderer, mesh, skin, surface, particle, warp, sound classes (0x0081CF40)
    FUELGX_CLASS_ROW("Material_Z", "BaseObject_Z"),
    FUELGX_CLASS_ROW("Skin_Z", "Points_Z"),
    FUELGX_CLASS_ROW("SkinPc_Z", "Skin_Z"),
    FUELGX_CLASS_ROW("Skel_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("Mesh_Z", "Points_Z"),
    FUELGX_CLASS_ROW("MeshPc_Z", "Mesh_Z"),
    FUELGX_CLASS_ROW("MeshData_Z", "PointsData_Z"),
    FUELGX_CLASS_ROW("Lod_Z", "Object_Z"),
    FUELGX_CLASS_ROW("LodData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("RotShape_Z", "Object_Z"),
    FUELGX_CLASS_ROW("RotShapePc_Z", "RotShape_Z"),
    FUELGX_CLASS_ROW("RotShapeData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("Sound_Z", "ResourceObject_Z"),
    FUELGX_CLASS_ROW("Surface_Z", "Points_Z"),
    FUELGX_CLASS_ROW("SurfacePc_Z", "Surface_Z"),
    FUELGX_CLASS_ROW("SurfaceDatas_Z", "PointsData_Z"),
    FUELGX_CLASS_ROW("Particles_Z", "Object_Z"),
    FUELGX_CLASS_ROW("ParticlesPc_Z", "Particles_Z"),
    FUELGX_CLASS_ROW("ParticlesData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("Warp_Z", "Object_Z"),
    FUELGX_CLASS_ROW("WarpPc_Z", "Warp_Z"),
    FUELGX_CLASS_ROW("HField_Z", "Object_Z"),
    FUELGX_CLASS_ROW("Flare_Z", "Object_Z"),
    FUELGX_CLASS_ROW("FlareData_Z", "ObjectData_Z"),
    FUELGX_CLASS_ROW("InGameObjects_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("MovieManipulator_Z", "ManipulatorDraw_Z"),

    // Engine manipulators (0x0068A2C0)
    FUELGX_CLASS_ROW("Manipulator_Z", "BaseObject_Z"),
    FUELGX_CLASS_ROW("ManipulatorDraw_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("ManipulatorSceneDraw_Z", "ManipulatorDraw_Z"),
    FUELGX_CLASS_ROW("BasePlayAnim_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("PlayAnim_Z", "BasePlayAnim_Z"),
    FUELGX_CLASS_ROW("PlayBlendAnim_Z", "BasePlayAnim_Z"),
    FUELGX_CLASS_ROW("DynamicAnim_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("DynamicAnim2_Z", "DynamicAnim_Z"),
    FUELGX_CLASS_ROW("SequenceAnim_Z", "BaseObject_Z"),
    FUELGX_CLASS_ROW("SequenceMixAnim_Z", "SequenceAnim_Z"),
    FUELGX_CLASS_ROW("CameraOccluder_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("CameraStream_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("CameraEngine_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("CameraEngineZone_Z", "CameraEngine_Z"),
    FUELGX_CLASS_ROW("ObjectMove_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("ObjectThrow_Z", "ObjectMove_Z"),
    FUELGX_CLASS_ROW("LodMove_Z", "ObjectThrow_Z"),
    FUELGX_CLASS_ROW("VehiculeMove_Z", "LodMove_Z"),
    FUELGX_CLASS_ROW("ObjectGame_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("ObjectsGame_Z", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("PhysicObj_Z", "LodMove_Z"),
    FUELGX_CLASS_ROW("PhysicWorld_Z", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("ObjectsGameClip_Z", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("RtcPlayer_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("InGameDatas_Z", "ManipulatorDraw_Z"),
    FUELGX_CLASS_ROW("PlayParticles_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("SuperSpray_Z", "PlayParticles_Z"),
    FUELGX_CLASS_ROW("InGameObjectsManipulator_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("StreamFile_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("ConsoleInterp_Z", "Manipulator_Z"),

    // Agent hierarchy (0x00691B50)
    FUELGX_CLASS_ROW("ABC_Agent", "BaseObject_Z"),
    FUELGX_CLASS_ROW("Agent_Z", "ABC_Agent"),
    FUELGX_CLASS_ROW("CameraAgent_Z", "Agent_Z"),
    FUELGX_CLASS_ROW("AnimatedMsgAgent_Z", "Agent_Z"),
    FUELGX_CLASS_ROW("AnimatedAgent_Z", "AnimatedMsgAgent_Z"),
    FUELGX_CLASS_ROW("LodDynAgent_Z", "AnimatedAgent_Z"),
    FUELGX_CLASS_ROW("SkinAgent_Z", "AnimatedAgent_Z"),
    FUELGX_CLASS_ROW("MovingAgent_Z", "AnimatedAgent_Z"),
    FUELGX_CLASS_ROW("Throwable_Z", "MovingAgent_Z"),
    FUELGX_CLASS_ROW("LodAgent_Z", "Throwable_Z"),
    FUELGX_CLASS_ROW("PhysAgent_Z", "LodAgent_Z"),
    FUELGX_CLASS_ROW("RtcAgent_Z", "AnimatedMsgAgent_Z"),
    FUELGX_CLASS_ROW("VolumeAgent_Z", "Agent_Z"),
    FUELGX_CLASS_ROW("SubLevelVolumeAgent_Z", "VolumeAgent_Z"),
    FUELGX_CLASS_ROW("ParticlesAgent_Z", "Agent_Z"),

    // Game-specific _G / _C classes (0x004D8380)
    FUELGX_CLASS_ROW("PhysicObj_G", "PhysicObj_Z"),
    FUELGX_CLASS_ROW("IT_DYNOBJMove_G", "PhysicObj_G"),
    FUELGX_CLASS_ROW("IT_DYNCOLLECTMove_G", "IT_DYNOBJMove_G"),
    FUELGX_CLASS_ROW("CameraUser_Z", "Manipulator_Z"),
    FUELGX_CLASS_ROW("TornadoManipulator_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("SmallTornadoManipulator_G", "TornadoManipulator_G"),
    FUELGX_CLASS_ROW("MotherTornadoManipulator_G", "TornadoManipulator_G"),
    FUELGX_CLASS_ROW("IT_HelicoMove", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_PilotMove", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_DynPilotMove_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_SPINCOLLECTManipulator_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_LIVERYManipulator_G", "IT_SPINCOLLECTManipulator_G"),
    FUELGX_CLASS_ROW("IT_PANORAMAPOINTManipulator_G", "IT_SPINCOLLECTManipulator_G"),
    FUELGX_CLASS_ROW("IT_FUELManipulator_G", "IT_SPINCOLLECTManipulator_G"),
    FUELGX_CLASS_ROW("F14Move_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("IT_BirdMove_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("RollingBushMove_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_TornadoPathMove", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_TornadoDebrisManipulator", "LodMove_Z"),
    FUELGX_CLASS_ROW("IT_POWERJOBManipulator_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("DaylightManipulator_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("TrafficManipulator_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("IAManipulator_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("PATH_ATV_MANAGER", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("IAPathBlockManager", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("WeatherManager_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("SpecialEffectsManager_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("CreaturesMove_G", "LodMove_Z"),
    FUELGX_CLASS_ROW("PlayerMove_G", "CreaturesMove_G"),
    FUELGX_CLASS_ROW("EnemiesMove_G", "CreaturesMove_G"),
    FUELGX_CLASS_ROW("CameraMove_G", "CameraEngineZone_Z"),
    FUELGX_CLASS_ROW("MVehicle_Manager_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("ProGroundMgr_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("Game_SoundMgr", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("GameParticleMgr_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("BaseInGameDatas_G", "InGameDatas_Z"),
    FUELGX_CLASS_ROW("FrontGlobalInGameData_G", "BaseInGameDatas_G"),
    FUELGX_CLASS_ROW("InGamePlayer_G", "BaseInGameDatas_G"),
    FUELGX_CLASS_ROW("InGameCreatures_G", "InGameDatas_Z"),
    FUELGX_CLASS_ROW("MenuManager_G", "BaseInGameDatas_G"),
    FUELGX_CLASS_ROW("BackGlobalInGameData_G", "BaseInGameDatas_G"),
    FUELGX_CLASS_ROW("FlashScreenFxManipulator_G", "ManipulatorDraw_Z"),
    FUELGX_CLASS_ROW("CareerModeManager_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("LoadingDraw_C", "ManipulatorDraw_Z"),
    FUELGX_CLASS_ROW("PermanentDraw", "ManipulatorDraw_Z"),
    FUELGX_CLASS_ROW("TextGameDraw_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("FXParticlesDraw_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("ActionHelper_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("FakeShadows_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("IT_Condition", "Manipulator_Z"),
    FUELGX_CLASS_ROW("LiquidFlow_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("PaddleChecker_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("IT_COLLECTMove_G", "ObjectMove_Z"),
    FUELGX_CLASS_ROW("IT_SOURCEENERGYMove_G", "ObjectMove_Z"),
    FUELGX_CLASS_ROW("RtcScripted_G", "RtcPlayer_Z"),
    FUELGX_CLASS_ROW("MemoryCardManager_C", "Manipulator_Z"),
    FUELGX_CLASS_ROW("VibrationManager_C", "Manipulator_Z"),
    FUELGX_CLASS_ROW("MusicManager_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("IT_DebrisMove", "PhysicObj_G"),
    FUELGX_CLASS_ROW("IT_SmallDebrisMove", "IT_DebrisMove"),
    FUELGX_CLASS_ROW("ThrownMove_G", "PhysicObj_G"),
    FUELGX_CLASS_ROW("LinkedThrownMove_G", "ThrownMove_G"),
    FUELGX_CLASS_ROW("IT_Dyn_VehicleMove_G", "PhysicObj_G"),
    FUELGX_CLASS_ROW("ItemMgr_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("GPSMgr_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("EnemyGenerator_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("LevelData_G", "BaseObject_Z"),
    FUELGX_CLASS_ROW("CharsData_G", "BaseObject_Z"),
    FUELGX_CLASS_ROW("LevelAdvancement_G", "BaseObject_Z"),
    FUELGX_CLASS_ROW("VolumeDelayedStartMove_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("VolumeRTCMove_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("InGameFX_G", "ManipulatorSceneDraw_Z"),
    FUELGX_CLASS_ROW("CreaturesBoneManip", "Manipulator_Z"),
    FUELGX_CLASS_ROW("IT_BreakMove", "Manipulator_Z"),
    FUELGX_CLASS_ROW("MissionManager_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("LevelManipulator_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("FadeManager_G", "Manipulator_Z"),
    FUELGX_CLASS_ROW("DialogGroup_G", "BaseObject_Z"),
    FUELGX_CLASS_ROW("StatesMachine_G", "BaseObject_Z"),
    FUELGX_CLASS_ROW("CreaturesStatesMachine_G", "StatesMachine_G"),
    FUELGX_CLASS_ROW("CommandStatesMachine_G", "StatesMachine_G"),
    FUELGX_CLASS_ROW("VisibleObjectMgr_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("MissionStatus_G", "ObjectGame_Z"),
    FUELGX_CLASS_ROW("StyleStatus_G", "ObjectGame_Z"),
};

#undef FUELGX_CLASS_ROW

constexpr size_t kZounaClassTableCount = sizeof(kZounaClassTable) / sizeof(kZounaClassTable[0]);

bool IsWorldStreamedTargetClass(uint32_t classCrc)
{
    return classCrc == kClassCrcWorldZ ||
           classCrc == kClassCrcNodeZ ||
           classCrc == kClassCrcWarpZ ||
           classCrc == kClassCrcMaterialAnimZ ||
           classCrc == kClassCrcLightZ ||
           classCrc == kClassCrcLightDataZ ||
           classCrc == kClassCrcHFogZ ||
           classCrc == kClassCrcHFogDataZ ||
           classCrc == kClassCrcOmniZ ||
           classCrc == kClassCrcCameraZ ||
           classCrc == kClassCrcLodDataZ ||
           classCrc == kClassCrcLodZ ||
           classCrc == kClassCrcUserDefineZ ||
           classCrc == kClassCrcGameObjZ ||
           classCrc == kClassCrcRotShapeZ ||
           classCrc == kClassCrcRotShapeDataZ;
}

bool ProcessWorldDpcRecord(WorldScene* out, const uint8_t* rec, size_t availBytes, size_t* consumedOut,
                           std::vector<uint8_t>* unpackScratch)
{
    if (availBytes < kDpcRecordHeaderBytes)
    {
        ++out->framingErrors;
        return false;
    }

    const uint32_t dataSize   = ReadLe32(rec + 0x00u);
    const uint32_t headerSize = ReadLe32(rec + 0x04u);
    const uint32_t unpSize    = ReadLe32(rec + 0x08u);
    const uint32_t cmpSize    = ReadLe32(rec + 0x0Cu);
    const uint32_t classCrc   = ReadLe32(rec + 0x10u);
    const uint32_t linkId     = ReadLe32(rec + 0x14u);

    if (headerSize > dataSize || static_cast<size_t>(dataSize) > (availBytes - kDpcRecordHeaderBytes))
    {
        ++out->framingErrors;
        return false;
    }

    const size_t totalRecordBytes = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
    *consumedOut = totalRecordBytes;

    const uint32_t rawBodyBytes = dataSize - headerSize;
    if (cmpSize != 0u)
    {
        if (cmpSize != rawBodyBytes)
        {
            ++out->framingErrors;
            return false;
        }
    }
    else if (unpSize != rawBodyBytes)
    {
        ++out->framingErrors;
        return false;
    }

    if (!GetZounaClassName(classCrc))
        ++out->unknownClassObjects;

    if (!IsWorldStreamedTargetClass(classCrc))
        return true;

    const uint8_t* hdrPtr = rec + kDpcRecordHeaderBytes;
    const uint8_t* rawBody = hdrPtr + headerSize;
    const uint8_t* bodyPtr = rawBody;
    const size_t bodySize = unpSize;

    if (cmpSize != 0u)
    {
        unpackScratch->resize(unpSize);
        if (!DpcDecodeRS(rawBody, cmpSize, unpackScratch->data(), unpSize))
        {
            ++out->decompressionErrors;
            return false;
        }
        bodyPtr = unpackScratch->data();
    }

    bool ok = true;
    if (classCrc == kClassCrcWorldZ)
    {
        WorldRecord w;
        w.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &w.nameCrc) &&
             ParseWorldPayload(bodyPtr, bodySize, &w);
        if (ok)
            out->worlds.push_back(static_cast<WorldRecord&&>(w));
    }
    else if (classCrc == kClassCrcNodeZ)
    {
        WorldNode n;
        n.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &n.nameCrc) &&
             ParseNodePayload(bodyPtr, bodySize, &n);
        if (ok)
            out->nodes.push_back(static_cast<WorldNode&&>(n));
    }
    else if (classCrc == kClassCrcWarpZ)
    {
        WorldWarp w;
        w.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &w.nameCrc) &&
             ParseWarpPayload(bodyPtr, bodySize, &w);
        if (ok)
            out->warps.push_back(static_cast<WorldWarp&&>(w));
    }
    else if (classCrc == kClassCrcMaterialAnimZ)
    {
        MaterialAnimLink ma;
        ma.animLinkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &ma.nameCrc) &&
             ParseMaterialAnimPayload(bodyPtr, bodySize, &ma);
        if (ok)
            out->materialAnims.push_back(ma);
    }
    else if (classCrc == kClassCrcLightZ)
    {
        WorldLight l;
        l.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &l.header, nullptr, out->isLegacy07) &&
             ParseLightPayload(bodyPtr, bodySize, &l);
        if (ok)
            out->lights.push_back(l);
    }
    else if (classCrc == kClassCrcLightDataZ)
    {
        WorldLightData ld;
        ld.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &ld.nameCrc) &&
             ParseLightDataPayload(bodyPtr, bodySize, &ld);
        if (ok)
            out->lightDatas.push_back(ld);
    }
    else if (classCrc == kClassCrcHFogZ)
    {
        WorldHFog hf;
        hf.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &hf.header, nullptr, out->isLegacy07) &&
             ParseHFogPayload(bodyPtr, bodySize, &hf);
        if (ok)
            out->hfogs.push_back(hf);
    }
    else if (classCrc == kClassCrcHFogDataZ)
    {
        WorldHFogData hfd;
        hfd.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &hfd.nameCrc) &&
             ParseHFogDataPayload(bodyPtr, bodySize, &hfd);
        if (ok)
            out->hfogDatas.push_back(hfd);
    }
    else if (classCrc == kClassCrcOmniZ)
    {
        WorldOmni om;
        om.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &om.header, nullptr, out->isLegacy07) &&
             ParseOmniPayload(bodyPtr, bodySize, &om);
        if (ok)
            out->omnis.push_back(om);
    }
    else if (classCrc == kClassCrcCameraZ)
    {
        WorldCamera cam;
        cam.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &cam.header, nullptr, out->isLegacy07);
        if (ok && headerSize >= 0x56u)
        {
            // Object_Z +0x4C/+0x50 fade/clip floats when positive and finite.
            const float cNear = ReadLeF32(hdrPtr + 0x4Cu);
            const float cFar  = ReadLeF32(hdrPtr + 0x50u);
            if (IsFiniteFloat(cNear) && cNear > 0.01f && cNear < 100.0f)
                cam.nearZ = cNear;
            if (IsFiniteFloat(cFar) && cFar > cam.nearZ && cFar <= 100000.0f)
                cam.farZ = cFar;
        }
        ok = ok && ParseCameraPayload(bodyPtr, bodySize, &cam);
        if (ok)
            out->cameras.push_back(cam);
    }
    else if (classCrc == kClassCrcLodDataZ)
    {
        WorldLodData ld;
        ld.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &ld.nameCrc) &&
             ParseLodDataPayload(bodyPtr, bodySize, &ld);
        if (ok)
            out->lodDatas.push_back(static_cast<WorldLodData&&>(ld));
    }
    else if (classCrc == kClassCrcLodZ)
    {
        DpcLod dl;
        dl.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &dl.header, nullptr, out->isLegacy07) &&
             ParseLodPayload(bodyPtr, bodySize, &dl);
        if (ok)
        {
            WorldLodLink ll;
            ll.linkId = linkId;
            ll.header = dl.header;
            ll.drawRange = dl.drawRange;
            ll.partLinkIds = static_cast<std::vector<uint32_t>&&>(dl.partLinkIds);
            ll.skelLinkId = dl.skelLinkId;
            ll.userDefineLinkId = dl.worldRefLinkId;
            out->lodLinks.push_back(static_cast<WorldLodLink&&>(ll));
        }
    }
    else if (classCrc == kClassCrcUserDefineZ)
    {
        WorldUserDefine ud;
        ud.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &ud.nameCrc) &&
             ParseUserDefinePayload(bodyPtr, bodySize, &ud);
        if (ok)
            out->userDefines.push_back(static_cast<WorldUserDefine&&>(ud));
    }
    else if (classCrc == kClassCrcParticlesZ)
    {
        ParticlesDef pd;
        pd.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &pd.header, nullptr, out->isLegacy07) &&
             ParseParticlesPayload(bodyPtr, bodySize, &pd);
        if (ok)
            out->particles.push_back(static_cast<ParticlesDef&&>(pd));
    }
    else if (classCrc == kClassCrcGameObjZ)
    {
        WorldGameObj go;
        go.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &go.nameCrc) &&
             ParseGameObjPayload(bodyPtr, bodySize, &go);
        if (ok)
            out->gameObjs.push_back(static_cast<WorldGameObj&&>(go));
    }
    else if (classCrc == kClassCrcRotShapeZ)
    {
        WorldRotShape rs;
        rs.linkId = linkId;
        ok = ParseObjectHeaderPayload(hdrPtr, headerSize, &rs.header, nullptr, out->isLegacy07) &&
             ParseRotShapePayload(bodyPtr, bodySize, rs.header.objectFlags, &rs);
        if (ok)
            out->rotShapes.push_back(static_cast<WorldRotShape&&>(rs));
    }
    else if (classCrc == kClassCrcRotShapeDataZ)
    {
        WorldRotShapeData rsd;
        rsd.linkId = linkId;
        ok = ParseResourceHeaderNameCrc(hdrPtr, headerSize, out->isLegacy07, &rsd.nameCrc) &&
             ParseRotShapeDataPayload(bodyPtr, bodySize, &rsd);
        if (ok)
            out->rotShapeDatas.push_back(rsd);
    }

    if (!ok)
        ++out->payloadParseErrors;
    return true;
}

// Low-memory stream abstraction for LoadWorldSceneFromFile (sceIo* on PS Vita, FILE* on host).
struct FileStreamReader
{
#ifdef __vita__
    SceUID fd = -1;

    bool open(const char* path, size_t* outSize)
    {
        fd = sceIoOpen(path, SCE_O_RDONLY, 0);
        if (fd < 0)
            return false;
        const SceOff end = sceIoLseek(fd, 0, SCE_SEEK_END);
        if (end < static_cast<SceOff>(kDpcHeaderBytes) || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0)
        {
            close();
            return false;
        }
        *outSize = static_cast<size_t>(end);
        return true;
    }

    bool readAt(size_t offset, void* dst, size_t bytes)
    {
        if (fd < 0)
            return false;
        if (sceIoLseek(fd, static_cast<SceOff>(offset), SCE_SEEK_SET) < 0)
            return false;
        uint8_t* p = static_cast<uint8_t*>(dst);
        size_t got = 0u;
        while (got < bytes)
        {
            const card_priority::Hold hold; // also a thread of low priority reads (archahead)
            const int r = sceIoRead(fd, p + got, static_cast<unsigned>(card_first::Piece(bytes - got)));
            if (r <= 0)
                return false;
            got += static_cast<size_t>(r);
        }
        return true;
    }

    void close()
    {
        if (fd >= 0)
        {
            sceIoClose(fd);
            fd = -1;
        }
    }
#else
    FILE* fp = nullptr;

    bool open(const char* path, size_t* outSize)
    {
        fp = fopen(path, "rb");
        if (!fp)
            return false;
        if (fseek(fp, 0, SEEK_END) != 0)
        {
            close();
            return false;
        }
        const long end = ftell(fp);
        if (end < static_cast<long>(kDpcHeaderBytes) || fseek(fp, 0, SEEK_SET) != 0)
        {
            close();
            return false;
        }
        *outSize = static_cast<size_t>(end);
        return true;
    }

    bool readAt(size_t offset, void* dst, size_t bytes)
    {
        if (!fp)
            return false;
        if (fseek(fp, static_cast<long>(offset), SEEK_SET) != 0)
            return false;
        return bytes == 0u || fread(dst, 1u, bytes, fp) == bytes;
    }

    void close()
    {
        if (fp)
        {
            fclose(fp);
            fp = nullptr;
        }
    }
#endif

    ~FileStreamReader() { close(); }
};

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. ClassManager_Z lookups
// ---------------------------------------------------------------------------------------------------------

const ZounaClassInfo* GetZounaClassTable(size_t* outCount)
{
    if (outCount)
        *outCount = kZounaClassTableCount;
    return kZounaClassTable;
}

const ZounaClassInfo* FindZounaClassInfo(uint32_t classCrc)
{
    if (classCrc == 0u)
        return nullptr;
    for (size_t i = 0u; i < kZounaClassTableCount; ++i)
    {
        if (kZounaClassTable[i].classCrc == classCrc)
            return &kZounaClassTable[i];
    }
    return nullptr;
}

const char* GetZounaClassName(uint32_t classCrc)
{
    const ZounaClassInfo* info = FindZounaClassInfo(classCrc);
    return info ? info->className : nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// 2. WorldScene member lookups & MaterialAnim_Z -> Material_Z resolution
// ---------------------------------------------------------------------------------------------------------

uint32_t WorldScene::ResolveMaterialLinkId(uint32_t linkOrAnimId) const
{
    if (linkOrAnimId == 0u)
        return 0u;
    for (size_t i = 0u; i < materialAnims.size(); ++i)
    {
        if (materialAnims[i].animLinkId == linkOrAnimId && materialAnims[i].matLinkId != 0u)
            return materialAnims[i].matLinkId;
    }
    return linkOrAnimId;
}

const WorldNode* WorldScene::FindNode(uint32_t linkId) const
{
    const int32_t idx = FindNodeIndex(linkId);
    return (idx >= 0) ? &nodes[static_cast<size_t>(idx)] : nullptr;
}

int32_t WorldScene::FindNodeIndex(uint32_t linkId) const
{
    if (!linkId) return -1;
    for (size_t i = 0u; i < nodes.size(); ++i)
        if (nodes[i].linkId == linkId) return static_cast<int32_t>(i);
    return -1;
}

const WorldWarp* WorldScene::FindWarp(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < warps.size(); ++i)
        if (warps[i].linkId == linkId) return &warps[i];
    return nullptr;
}

const WorldLight* WorldScene::FindLight(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < lights.size(); ++i)
        if (lights[i].linkId == linkId) return &lights[i];
    return nullptr;
}

const WorldLightData* WorldScene::FindLightData(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < lightDatas.size(); ++i)
        if (lightDatas[i].linkId == linkId) return &lightDatas[i];
    return nullptr;
}

const WorldHFog* WorldScene::FindHFog(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < hfogs.size(); ++i)
        if (hfogs[i].linkId == linkId) return &hfogs[i];
    return nullptr;
}

const WorldLodData* WorldScene::FindLodData(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < lodDatas.size(); ++i)
        if (lodDatas[i].linkId == linkId) return &lodDatas[i];
    return nullptr;
}

const WorldUserDefine* WorldScene::FindUserDefine(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < userDefines.size(); ++i)
        if (userDefines[i].linkId == linkId) return &userDefines[i];
    return nullptr;
}

const WorldRotShape* WorldScene::FindRotShape(uint32_t linkId) const
{
    if (!linkId) return nullptr;
    for (size_t i = 0u; i < rotShapes.size(); ++i)
        if (rotShapes[i].linkId == linkId) return &rotShapes[i];
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// 3. Transform math & raw payload parsers
// ---------------------------------------------------------------------------------------------------------

Mat4 BuildNodeLocalMatrix(const Vec3f& translation, const Vec4f& rotationQuat, const Vec3f& scale)
{
    float qx = rotationQuat.x;
    float qy = rotationQuat.y;
    float qz = rotationQuat.z;
    float qw = rotationQuat.w;

    const float lenSq = qx * qx + qy * qy + qz * qz + qw * qw;
    if (!IsFiniteFloat(lenSq) || lenSq < 1e-12f)
    {
        qx = 0.0f;
        qy = 0.0f;
        qz = 0.0f;
        qw = 1.0f;
    }
    else if (fabsf(lenSq - 1.0f) > 1e-3f)
    {
        const float inv = 1.0f / sqrtf(lenSq);
        qx *= inv;
        qy *= inv;
        qz *= inv;
        qw *= inv;
    }

    // Exact Zouna Mat4x4::SetTRS (0x00644D40 / 0x00830020): row-major D3D row-vector convention.
    const float xx2 = 2.0f * qx * qx;
    const float yy2 = 2.0f * qy * qy;
    const float zz2 = 2.0f * qz * qz;
    const float xy2 = 2.0f * qx * qy;
    const float xz2 = 2.0f * qx * qz;
    const float yz2 = 2.0f * qy * qz;
    const float wx2 = 2.0f * qw * qx;
    const float wy2 = 2.0f * qw * qy;
    const float wz2 = 2.0f * qw * qz;

    const float sx = IsFiniteFloat(scale.x) ? scale.x : 1.0f;
    const float sy = IsFiniteFloat(scale.y) ? scale.y : 1.0f;
    const float sz = IsFiniteFloat(scale.z) ? scale.z : 1.0f;

    Mat4 m = {};
    m.m[0]  = (1.0f - yy2 - zz2) * sx;
    m.m[1]  = (xy2 + wz2) * sx;
    m.m[2]  = (xz2 - wy2) * sx;
    m.m[3]  = 0.0f;

    m.m[4]  = (xy2 - wz2) * sy;
    m.m[5]  = (1.0f - xx2 - zz2) * sy;
    m.m[6]  = (yz2 + wx2) * sy;
    m.m[7]  = 0.0f;

    m.m[8]  = (xz2 + wy2) * sz;
    m.m[9]  = (yz2 - wx2) * sz;
    m.m[10] = (1.0f - xx2 - yy2) * sz;
    m.m[11] = 0.0f;

    m.m[12] = IsFiniteFloat(translation.x) ? translation.x : 0.0f;
    m.m[13] = IsFiniteFloat(translation.y) ? translation.y : 0.0f;
    m.m[14] = IsFiniteFloat(translation.z) ? translation.z : 0.0f;
    m.m[15] = 1.0f;
    return m;
}

void MovedObjects::Clear()
{
    nodes.clear();
    pieces.clear();
    memset(filter, 0, sizeof(filter));
}

void MovedObjects::Add(uint32_t nodeLinkId, const Pose& pose)
{
    nodes[nodeLinkId] = pose;
    filter[(nodeLinkId >> 5) & 15u] |= 1u << (nodeLinkId & 31u);
}

Vec3f MovedPoint(const MovedObjects::Pose& pose, const Vec3f& point)
{
    const float d[3] = {point.x - pose.from.x, point.y - pose.from.y, point.z - pose.from.z};
    float out[3] = {pose.to.x, pose.to.y, pose.to.z};
    for (int k = 0; k < 3; ++k)
        out[k] += d[0] * pose.turn[0][k] + d[1] * pose.turn[1][k] + d[2] * pose.turn[2][k];
    return {out[0], out[1], out[2]};
}

Mat4 MovedMatrix(const MovedObjects::Pose& pose, const Mat4& world)
{
    Mat4 out = world;
    for (int row = 0; row < 3; ++row)
        for (int k = 0; k < 3; ++k)
            out.m[4 * row + k] = world.m[4 * row] * pose.turn[0][k] + world.m[4 * row + 1] * pose.turn[1][k] +
                                 world.m[4 * row + 2] * pose.turn[2][k];
    const Vec3f at = MovedPoint(pose, {world.m[12], world.m[13], world.m[14]});
    out.m[12] = at.x;
    out.m[13] = at.y;
    out.m[14] = at.z;
    return out;
}

Mat4 MulMat4RowMajor(const Mat4& a, const Mat4& b)
{
    Mat4 out = {};
    for (int r = 0; r < 4; ++r)
    {
        for (int c = 0; c < 4; ++c)
        {
            out.m[r * 4 + c] =
                a.m[r * 4 + 0] * b.m[0 * 4 + c] +
                a.m[r * 4 + 1] * b.m[1 * 4 + c] +
                a.m[r * 4 + 2] * b.m[2 * 4 + c] +
                a.m[r * 4 + 3] * b.m[3 * 4 + c];
        }
    }
    return out;
}

// World_Z::Load (0x007AB360) -> WorldResources_Z::Load (0x007AAD40) + 2x SeadHandle_Z::Load (0x00643740) + link arrays.
bool ParseWorldPayload(const uint8_t* data, size_t size, WorldRecord* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};

    if (!r.u32(&out->rootNodeLinkId) ||
        !r.u32(&out->warpLinkId) ||
        !r.u32(&out->gameObjLinkId) ||
        !r.u32(&out->subWorldLinkId) ||
        !r.u32(&out->genWorldLinkId) ||
        !r.u32(&out->worldChecksum))
    {
        return false;
    }

    if (!r.u32Array(&out->resourceLinkIds))
        return false;

    uint32_t scriptLen = 0u;
    if (!r.u32(&scriptLen) || !r.has(scriptLen))
        return false;
    out->scriptText = SanitizeZounaScriptText(data + r.pos, scriptLen);
    r.pos += scriptLen;

    out->hasBounds = false;
    out->bboxMin = {0.0f, 0.0f, 0.0f};
    out->bboxMax = {0.0f, 0.0f, 0.0f};

    if (!ParseSeadHandle(&r, &out->displaySeadGridCount, &out->displaySeadEntryCount,
                         &out->bboxMin, &out->bboxMax, &out->hasBounds))
        return false;
    if (!ParseSeadHandle(&r, &out->collideSeadGridCount, &out->collideSeadEntryCount,
                         &out->bboxMin, &out->bboxMax, &out->hasBounds))
        return false;

    if (!r.u32Array(&out->cameraZoneLinkIds) ||
        !r.u32Array(&out->occluderLinkIds) ||
        !r.u32Array(&out->splineZoneLinkIds) ||
        !r.u32Array(&out->splineLinkIds) ||
        !r.u32Array(&out->navLinkIds) ||
        !r.u32Array(&out->extraZoneLinkIds))
    {
        return false;
    }

    // 0x007AB60B: add [esi + 4], 4 (one reserved 32-bit word before materialAnimLinkIds).
    if (!r.u32(&out->reservedTailWord) || !r.u32Array(&out->materialAnimLinkIds))
        return false;

    return r.pos == r.size;
}

// Node_Z::Load (0x00771D20): 10 u32 linkIds (40B) + 0x82-byte transform/sphere block + 0x40-byte worldMatrix = 234B.
bool ParseNodePayload(const uint8_t* data, size_t size, WorldNode* out)
{
    if (!data || !out || size != 0xEAu)
        return false;

    SliceReader r{data, size, 0u};
    r.u32(&out->parentLinkId);
    r.u32(&out->headSonLinkId);
    r.u32(&out->prevLinkId);
    r.u32(&out->nextLinkId);
    r.u32(&out->objectLinkId);
    r.u32(&out->objectDatasLinkId);
    r.u32(&out->userDefineLinkId);
    r.u32(&out->lightLinkId);
    r.u32(&out->radiosityBitmapLinkId0);
    r.u32(&out->radiosityBitmapLinkId1);
    out->hfogLinkId = 0u;

    uint8_t blk[0x82];
    if (!r.bytes(blk, sizeof(blk)))
        return false;

    out->worldRotation = {ReadLeF32(blk + 0x00u), ReadLeF32(blk + 0x04u), ReadLeF32(blk + 0x08u), ReadLeF32(blk + 0x0Cu)};
    out->localTranslation = {ReadLeF32(blk + 0x10u), ReadLeF32(blk + 0x14u), ReadLeF32(blk + 0x18u)};
    out->flags = ReadLe32(blk + 0x1Cu) | 0x80u;
    out->localRotation = {ReadLeF32(blk + 0x20u), ReadLeF32(blk + 0x24u), ReadLeF32(blk + 0x28u), ReadLeF32(blk + 0x2Cu)};
    out->localScale = ReadLeF32(blk + 0x30u);
    out->localScale3 = {out->localScale, out->localScale, out->localScale};
    out->worldScale = ReadLeF32(blk + 0x34u);
    out->color = {ReadLeF32(blk + 0x40u), ReadLeF32(blk + 0x44u), ReadLeF32(blk + 0x48u), ReadLeF32(blk + 0x4Cu)};
    out->bsphereCenter = {ReadLeF32(blk + 0x50u), ReadLeF32(blk + 0x54u), ReadLeF32(blk + 0x58u)};
    out->bsphereRadius = ReadLeF32(blk + 0x5Cu);

    if (!r.mat4(&out->serializedWorldMatrix))
        return false;
    out->hasSerializedWorldMatrix = true;
    out->worldMatrix = out->serializedWorldMatrix;
    return r.pos == r.size;
}

// Warp_Z::Load (0x00805100): 0x70-byte box block + 6 face material/anim linkIds + extraLinkId + extra array.
bool ParseWarpPayload(const uint8_t* data, size_t size, WorldWarp* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};

    if (!r.u32(&out->flags))
        return false;
    for (int i = 0; i < 8; ++i)
    {
        if (!r.vec3(&out->corners[i]))
            return false;
    }
    if (!r.f32(&out->paramA) || !r.f32(&out->paramB) || !r.f32(&out->radius))
        return false;
    for (int f = 0; f < 6; ++f)
    {
        if (!r.u32(&out->faceMaterialLinkIds[f]))
            return false;
        out->resolvedFaceMaterialLinkIds[f] = out->faceMaterialLinkIds[f];
    }
    if (!r.u32(&out->extraLinkId) || !r.u32Array(&out->extraLinkIds))
        return false;
    if (r.pos != r.size)
        return false;

    PopulateWarpFaces(out);
    return true;
}

// MaterialAnim_Z::Load (0x00800570): texture keyframe track + 8 flagged keyframer tracks + 2 unflagged tracks + 9B footer.
bool ParseMaterialAnimPayload(const uint8_t* data, size_t size, MaterialAnimLink* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};

    uint32_t texKeyCount = 0u;
    if (!r.u32(&texKeyCount) || static_cast<size_t>(texKeyCount) > (r.size - r.pos) / 8u)
        return false;
    out->firstTexLinkId = (texKeyCount > 0u) ? ReadLe32(data + r.pos) : 0u;
    r.pos += static_cast<size_t>(texKeyCount) * 8u;

    static constexpr size_t kFlaggedStrides[8] = {12u, 12u, 8u, 16u, 16u, 8u, 20u, 20u};
    for (int t = 0; t < 8; ++t)
    {
        uint16_t trackFlag = 0u;
        if (!r.u16(&trackFlag) || !r.skipCounted(kFlaggedStrides[t]))
            return false;
    }
    for (int t = 0; t < 2; ++t)
    {
        if (!r.skipCounted(8u))
            return false;
    }

    if (!r.u32(&out->matLinkId) || !r.f32(&out->maxTime) || !r.u8(&out->playFlags))
        return false;
    return r.pos == r.size;
}

// Light_Z::Load (0x007CAB90): 0x44 (68) bytes.
bool ParseLightPayload(const uint8_t* data, size_t size, WorldLight* out)
{
    if (!data || !out || size != 0x44u)
        return false;
    SliceReader r{data, size, 0u};
    return r.vec4(&out->rotation) &&
           r.vec3(&out->direction) &&
           r.vec3(&out->color) &&
           r.f32(&out->intensity) &&
           r.vec3(&out->ambient) &&
           r.vec3(&out->position) &&
           r.pos == r.size;
}

// LightData_Z::Load (0x007CABC0): u32 flags + 0x34 (52) bytes = 0x38 (56) bytes.
bool ParseLightDataPayload(const uint8_t* data, size_t size, WorldLightData* out)
{
    if (!data || !out || size != 0x38u)
        return false;
    SliceReader r{data, size, 0u};
    return r.u32(&out->flags) &&
           r.vec3(&out->direction) &&
           r.vec3(&out->color) &&
           r.vec3(&out->position) &&
           r.u32(&out->lightFlags) &&
           r.vec3(&out->ambient) &&
           r.pos == r.size;
}

// HFog_Z::Load (0x007C1C90): 0x74 bytes (Mat4 + rot + color + pos + scale) + 1B active = 0x75 (117) bytes.
bool ParseHFogPayload(const uint8_t* data, size_t size, WorldHFog* out)
{
    if (!data || !out || size != 0x75u)
        return false;
    SliceReader r{data, size, 0u};
    uint8_t activeByte = 0u;
    if (!r.mat4(&out->localMatrix) ||
        !r.vec4(&out->rotation) ||
        !r.vec3(&out->color) ||
        !r.vec3(&out->position) ||
        !r.vec3(&out->scale) ||
        !r.u8(&activeByte))
    {
        return false;
    }
    out->active = (activeByte != 0u);
    ExtractFogRangeFromMatrix(out->localMatrix, out->scale, &out->startDist, &out->endDist, &out->density);
    return r.pos == r.size;
}

// HFogData_Z::Load (0x007C1CC0): u32 flags + 0x4C bytes (Mat4 + Vec3f color) + 1B active = 0x51 (81) bytes.
bool ParseHFogDataPayload(const uint8_t* data, size_t size, WorldHFogData* out)
{
    if (!data || !out || size != 0x51u)
        return false;
    SliceReader r{data, size, 0u};
    uint8_t activeByte = 0u;
    if (!r.u32(&out->flags) ||
        !r.mat4(&out->fogMatrix) ||
        !r.vec3(&out->color) ||
        !r.u8(&activeByte))
    {
        return false;
    }
    out->active = (activeByte != 0u);
    const Vec3f unitScale = {1.0f, 1.0f, 1.0f};
    ExtractFogRangeFromMatrix(out->fogMatrix, unitScale, &out->startDist, &out->endDist, &out->density);
    return r.pos == r.size;
}

// Omni_Z::Load (0x00690B50): 0xC0 bytes + 2 * u32 texture linkIds = 0xC8 (200) bytes.
bool ParseOmniPayload(const uint8_t* data, size_t size, WorldOmni* out)
{
    if (!data || !out || size != 0xC8u)
        return false;
    SliceReader r{data, size, 0u};
    if (!r.mat4(&out->localMatrix) || !r.mat4(&out->projMatrix))
        return false;
    if (!r.vec3(&out->color) || !r.f32(&out->luminance) ||
        !r.vec3(&out->scaledColor) || !r.vec3(&out->attenuation))
    {
        return false;
    }
    float spotPad[3] = {};
    if (!r.f32(&out->spotInner) || !r.f32(&out->spotOuter) ||
        !r.f32(&spotPad[0]) || !r.f32(&spotPad[1]) || !r.f32(&spotPad[2]) || !r.f32(&out->radius))
    {
        return false;
    }
    if (!r.u32(&out->textureLinkIds[0]) || !r.u32(&out->textureLinkIds[1]))
        return false;

    out->position = {out->localMatrix.m[12], out->localMatrix.m[13], out->localMatrix.m[14]};
    out->worldPosition = out->position;
    if (!IsFiniteFloat(out->radius) || out->radius <= 0.0f)
        out->radius = (out->header.bsphereRadius > 0.0f) ? out->header.bsphereRadius : 10.0f;
    return r.pos == r.size;
}

// Camera_Z::Load (0x00664740): 12 bytes (<f32 fovRadians, f32 rollRadians, u32 targetNodeLinkId>).
bool ParseCameraPayload(const uint8_t* data, size_t size, WorldCamera* out)
{
    if (!data || !out || size != 12u)
        return false;
    SliceReader r{data, size, 0u};
    if (!r.f32(&out->fovRadians) || !r.f32(&out->rollRadians) || !r.u32(&out->targetNodeLinkId))
        return false;
    return r.pos == r.size;
}

// LodData_Z::Load (0x00883AB0): u32 flags + u32Array partDataLinkIds + u32 extraLinkId + u8 hasLight + optional 0x5C light.
bool ParseLodDataPayload(const uint8_t* data, size_t size, WorldLodData* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};
    if (!r.u32(&out->flags) || !r.u32Array(&out->partDataLinkIds, 65536u) || !r.u32(&out->extraLinkId))
        return false;

    uint8_t hasLight = 0u;
    if (!r.u8(&hasLight))
        return false;
    out->hasInlineLight = (hasLight != 0u);
    if (out->hasInlineLight)
    {
        if (!r.skip(0x20u))
            return false;
        uint8_t lightBytes[0x38];
        if (!r.bytes(lightBytes, sizeof(lightBytes)))
            return false;
        if (!ParseLightDataPayload(lightBytes, sizeof(lightBytes), &out->inlineLight))
            return false;
        if (!r.u32(&out->lightObjectLinkId))
            return false;
    }
    return r.pos == r.size;
}

// UserDefine_Z::Load (0x007B1CD0 + 0x00686250): u32 len + len bytes of script/tag text.
bool ParseUserDefinePayload(const uint8_t* data, size_t size, WorldUserDefine* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};
    uint32_t len = 0u;
    if (!r.u32(&len) || !r.has(len))
        return false;
    out->text = SanitizeZounaScriptText(data + r.pos, len);
    r.pos += len;
    return r.pos == r.size;
}

namespace
{

// u16 type, u32 count, count * { f32 time, f32 value[components] }
bool ReadParticleTrack(SliceReader* r, uint32_t components, ParticleTrack* out)
{
    uint8_t type[2];
    uint32_t count = 0u;
    if (!r->bytes(type, sizeof(type)) || !r->u32(&count) || count > (r->size - r->pos) / (4u * (components + 1u)))
        return false;
    out->stepped = (type[0] & 8u) != 0u;
    out->keys.resize(count);
    for (uint32_t i = 0u; i < count; ++i)
    {
        uint8_t raw[20];
        if (!r->bytes(raw, 4u * (components + 1u)))
            return false;
        out->keys[i].time = ReadLeF32(raw);
        for (uint32_t c = 0u; c < components; ++c)
            out->keys[i].value[c] = ReadLeF32(raw + 4u + 4u * c);
    }
    return true;
}

} // namespace

// Particles_Z body: u32 count + emitters { 0x4C fixed bytes, 7 tracks, u32 material link }, u32 count + 64-byte boxes,
// f32, u16 sum of the maximum counts.
bool ParseParticlesPayload(const uint8_t* data, size_t size, ParticlesDef* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};
    uint32_t count = 0u;
    if (!r.u32(&count) || count > 64u)
        return false;
    out->emitters.assign(count, ParticleEmitterDef());
    for (uint32_t i = 0u; i < count; ++i)
    {
        ParticleEmitterDef& e = out->emitters[i];
        uint8_t raw[0x4C];
        if (!r.bytes(raw, sizeof(raw)))
            return false;
        e.maxCount = static_cast<int16_t>(ReadLe16(raw));
        e.rate = static_cast<int16_t>(ReadLe16(raw + 0x02u));
        e.duration = ReadLeF32(raw + 0x04u);
        e.speed = ReadLeF32(raw + 0x08u);
        e.rotationSpeed = ReadLeF32(raw + 0x0Cu);
        for (uint32_t k = 0u; k < 4u; ++k)
            e.shape[k] = ReadLeF32(raw + 0x10u + 4u * k);
        e.life = ReadLeF32(raw + 0x24u);
        e.scaleX = ReadLeF32(raw + 0x28u);
        e.scaleY = ReadLeF32(raw + 0x2Cu);
        e.swirlAmplitude = ReadLeF32(raw + 0x30u);
        e.swirlPeriod = ReadLeF32(raw + 0x34u);
        e.variation = ReadLeF32(raw + 0x38u);
        e.gravity = ReadLeF32(raw + 0x3Cu);
        e.flags = ReadLe32(raw + 0x48u);
        if (e.maxCount < 0 || !ReadParticleTrack(&r, 2u, &e.birthTrack) || !ReadParticleTrack(&r, 4u, &e.emitterTrack) ||
            !ReadParticleTrack(&r, 4u, &e.lifeTrack) || !ReadParticleTrack(&r, 1u, &e.scaleYTrack) ||
            !ReadParticleTrack(&r, 3u, &e.birthColorTrack) || !ReadParticleTrack(&r, 3u, &e.lifeColorTrack) ||
            !ReadParticleTrack(&r, 1u, &e.gravityTrack) || !r.u32(&e.materialLinkId))
        {
            return false;
        }
    }
    uint32_t boxes = 0u;
    if (!r.u32(&boxes) || boxes > (r.size - r.pos) / 64u)
        return false;
    r.pos += static_cast<size_t>(boxes) * 64u + 6u;
    return r.pos == r.size;
}

namespace
{

// Splits a user define into its words (line ends separate words too).
std::vector<std::string> UserDefineWords(const std::string& text)
{
    std::vector<std::string> words;
    std::string word;
    for (size_t i = 0u; i <= text.size(); ++i)
    {
        const char ch = (i < text.size()) ? text[i] : ' ';
        if (ch != ' ' && ch != '\t' && ch != '\r' && ch != '\n' && ch != '\0')
            word += ch;
        else if (!word.empty())
        {
            words.push_back(word);
            word.clear();
        }
    }
    return words;
}

bool HasWord(const std::vector<std::string>& words, const char* wanted)
{
    for (size_t i = 0u; i < words.size(); ++i)
        if (strcasecmp(words[i].c_str(), wanted) == 0)
            return true;
    return false;
}

struct NodeCondition
{
    int16_t shownInRace = kNodeAlwaysShown;
    bool withSons = false;
    bool poppingCourse = false; // MISSION_COURSE with EditRacePoppingCheckpoint
    int16_t courseRace = kNodeNeverShown; // N of its EditRaceName CR<N>-...
    bool checkpoint = false;    // EditRaceCheck
    bool blocksRoad = false;    // IA_BLOCK_ROAD
};

// N of the "CR<N>-..." after `key`, 0 = there is none.
int16_t CareerRaceAfter(const std::vector<std::string>& words, const char* key)
{
    int16_t found = 0;
    for (size_t i = 0u; i + 1u < words.size(); ++i)
        if (strcasecmp(words[i].c_str(), key) == 0 && strncasecmp(words[i + 1u].c_str(), "CR", 2u) == 0)
        {
            const long number = strtol(words[i + 1u].c_str() + 2, nullptr, 10);
            if (number > 0 && number <= INT16_MAX)
                found = static_cast<int16_t>(number);
        }
    return found;
}

NodeCondition ParseNodeCondition(const std::string& text)
{
    NodeCondition c;
    const std::vector<std::string> words = UserDefineWords(text);
    c.poppingCourse = HasWord(words, "MISSION_COURSE") && HasWord(words, "EditRacePoppingCheckpoint");
    if (const int16_t race = CareerRaceAfter(words, "EditRaceName"))
        c.courseRace = race;
    c.checkpoint = HasWord(words, "EditRaceCheck");
    c.blocksRoad = HasWord(words, "IA_BLOCK_ROAD");
    if (words.empty() || strcasecmp(words[0].c_str(), "CONDITION_OBJECT") != 0 || !HasWord(words, "DEFAULTHIDE") ||
        HasWord(words, "DONTHIDEUNHIDE"))
    {
        return c;
    }
    c.withSons = words.size() > 1u && strcasecmp(words[1].c_str(), "SONS") == 0;
    const int16_t race = CareerRaceAfter(words, "UNHIDE_M_RUNNING");
    c.shownInRace = race ? race : kNodeNeverShown;
    return c;
}

} // namespace

int32_t RaceThatStreams(const std::string& userDefineText)
{
    const std::vector<std::string> words = UserDefineWords(userDefineText);
    if (words.empty() || strcasecmp(words[0].c_str(), "CONDITION_OBJECT") != 0)
        return 0;
    return CareerRaceAfter(words, "STREAM_M_TELEPORT");
}

bool BitmapIsSolid(const DpcBitmap& bitmap)
{
    constexpr uint8_t kFormatDxt1 = 14u, kFormatDxt5 = 16u;
    const uint8_t* p = bitmap.pixels.data();
    const size_t size = bitmap.pixels.size();
    if (size == 0u)
        return bitmap.solid;
    if (bitmap.formatCode == kFormatDxt1)
    {
        for (size_t i = 0u; i + 8u <= size; i += 8u)
        {
            uint16_t c0, c1;
            uint32_t bits;
            memcpy(&c0, p + i, 2u);
            memcpy(&c1, p + i + 2u, 2u);
            memcpy(&bits, p + i + 4u, 4u);
            if (c0 <= c1 && (bits & (bits >> 1) & 0x55555555u) != 0u) // a texel with index 3 = transparent
                return false;
        }
        return true;
    }
    if (bitmap.formatCode != kFormatDxt5)
        return false;
    for (size_t i = 0u; i + 16u <= size; i += 16u)
    {
        const int a0 = p[i], a1 = p[i + 1u];
        uint64_t bits = 0u;
        memcpy(&bits, p + i + 2u, 6u);
        for (int k = 0; k < 16; ++k, bits >>= 3)
        {
            const int q = static_cast<int>(bits & 7u);
            int a = q ? a1 : a0;
            if (q >= 2 && a0 > a1)
                a = ((8 - q) * a0 + (q - 1) * a1) / 7;
            else if (q >= 2)
                a = q == 6 ? 0 : q == 7 ? 255 : ((6 - q) * a0 + (q - 1) * a1) / 5;
            if (a < 128)
                return false;
        }
    }
    return true;
}

static tune::Tunable gCasterHoles("casterholes", 0); // see world_streaming.cpp

int BitmapEmptyPercent(const DpcBitmap& bitmap)
{
    constexpr uint8_t kFormatDxt1 = 14u, kFormatDxt5 = 16u;
    const bool dxt1 = bitmap.formatCode == kFormatDxt1;
    if (bitmap.pixels.empty())
        return bitmap.emptyPercent;
    if (!dxt1 && bitmap.formatCode != kFormatDxt5)
        return 0;
    const size_t bytes = dxt1 ? 8u : 16u;
    const size_t mip = static_cast<size_t>((bitmap.width + 3) / 4) * static_cast<size_t>((bitmap.height + 3) / 4);
    const size_t held = bitmap.pixels.size() / bytes;
    const size_t blocks = mip < held ? mip : held;
    size_t empty = 0u;
    for (size_t b = 0u; b < blocks; ++b)
    {
        const uint8_t* p = bitmap.pixels.data() + b * bytes;
        if (dxt1)
        {
            uint16_t c0, c1;
            uint32_t bits;
            memcpy(&c0, p, 2u);
            memcpy(&c1, p + 2u, 2u);
            memcpy(&bits, p + 4u, 4u);
            for (uint32_t holes = c0 <= c1 ? bits & (bits >> 1) & 0x55555555u : 0u; holes; holes &= holes - 1u)
                ++empty;
            continue;
        }
        const int a0 = p[0], a1 = p[1];
        uint64_t bits = 0u;
        memcpy(&bits, p + 2u, 6u);
        for (int k = 0; k < 16; ++k, bits >>= 3)
        {
            const int q = static_cast<int>(bits & 7u);
            int a = q ? a1 : a0;
            if (q >= 2 && a0 > a1)
                a = ((8 - q) * a0 + (q - 1) * a1) / 7;
            else if (q >= 2)
                a = q == 6 ? 0 : q == 7 ? 255 : ((6 - q) * a0 + (q - 1) * a1) / 5;
            empty += a < 128 ? 1u : 0u;
        }
    }
    return blocks ? static_cast<int>(empty * 100u / (blocks * 16u)) : 0;
}

bool BitmapMean(const DpcBitmap& bitmap, uint8_t rgba[4])
{
    const bool dxt1 = bitmap.formatCode == 14u, dxt5 = bitmap.formatCode == 16u;
    const size_t bytes = dxt1 ? 8u : 16u;
    if ((!dxt1 && !dxt5) || bitmap.pixels.size() < bytes || (std::max(bitmap.width, bitmap.height) >> bitmap.mipsMinusOne) != 1)
        return false;
    const uint8_t* p = bitmap.pixels.data() + bitmap.pixels.size() - bytes;
    int alpha = 255;
    if (dxt5)
    {
        const int a0 = p[0], a1 = p[1], q = p[2] & 7;
        alpha = q == 0 ? a0 : q == 1 ? a1 : a0 > a1 ? ((8 - q) * a0 + (q - 1) * a1) / 7
                : q == 6 ? 0 : q == 7 ? 255 : ((6 - q) * a0 + (q - 1) * a1) / 5;
        p += 8;
    }
    const uint32_t c0 = p[0] | static_cast<uint32_t>(p[1]) << 8, c1 = p[2] | static_cast<uint32_t>(p[3]) << 8, pick = p[4] & 3u;
    const bool four = dxt5 || c0 > c1;
    const uint32_t shift[3] = {11u, 5u, 0u}, most[3] = {31u, 63u, 31u};
    for (int c = 0; c < 3; ++c)
    {
        const uint32_t a = (c0 >> shift[c] & most[c]) * 255u / most[c], b = (c1 >> shift[c] & most[c]) * 255u / most[c];
        rgba[c] = static_cast<uint8_t>(pick == 0u ? a : pick == 1u ? b : !four ? (pick == 2u ? (a + b) / 2u : 0u)
                                       : pick == 2u ? (2u * a + b) / 3u : (a + 2u * b) / 3u);
    }
    rgba[3] = static_cast<uint8_t>(!four && pick == 3u ? 0 : alpha);
    return true;
}

bool HasGloss(const EngineMaterial* mat)
{
    if (!mat)
        return false;
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(mat);
    uint16_t maps = 0u;
    float specular[3] = {};
    memcpy(&maps, raw + 0x44u, sizeof(maps));
    memcpy(specular, raw + 0x5Cu, sizeof(specular));
    return (maps & 0x10u) != 0u && fmaxf(specular[0], fmaxf(specular[1], specular[2])) > 0.0f;
}

void NoteSolidBitmap(DpcBitmap* bitmap)
{
    if (!bitmap->pixels.empty() && !BitmapMean(*bitmap, bitmap->mean))
        bitmap->mean[3] = 0u;
    bitmap->solid = BitmapIsSolid(*bitmap);
    if (bitmap->solid)
        bitmap->emptyPercent = 0u;
    else if (gCasterHoles.get() > 0)
        bitmap->emptyPercent = static_cast<uint8_t>(BitmapEmptyPercent(*bitmap));
}

void ResolveNodeConditions(std::vector<WorldNode>* nodes, const std::vector<WorldUserDefine>& userDefines)
{
    std::unordered_map<uint32_t, NodeCondition> byUserDefine; // only those with a meaning here
    for (size_t i = 0u; i < userDefines.size(); ++i)
    {
        const NodeCondition c = ParseNodeCondition(userDefines[i].text);
        if (c.shownInRace != kNodeAlwaysShown || c.poppingCourse || c.checkpoint || c.blocksRoad)
            byUserDefine[userDefines[i].linkId] = c;
    }
    if (byUserDefine.empty())
        return;
    auto conditionOf = [&](const WorldNode& n) -> const NodeCondition* {
        const auto it = (n.userDefineLinkId != 0u) ? byUserDefine.find(n.userDefineLinkId) : byUserDefine.end();
        return (it != byUserDefine.end()) ? &it->second : nullptr;
    };

    // By parent link: the wired parentIndex is missing for the nodes at the root of an archive.
    std::unordered_map<uint32_t, uint32_t> indexByLink;
    indexByLink.reserve(nodes->size());
    for (size_t i = 0u; i < nodes->size(); ++i)
        indexByLink[(*nodes)[i].linkId] = static_cast<uint32_t>(i);

    // The popping checkpoints of each course, counted in the order of the sons.
    std::unordered_map<uint32_t, int16_t> gateOf;
    for (const WorldNode& course : *nodes)
    {
        const NodeCondition* c = conditionOf(course);
        if (!c || !c->poppingCourse)
            continue;
        int16_t gate = 0;
        uint32_t son = course.headSonLinkId;
        for (uint32_t guard = 0u; son != 0u && guard < 1024u; ++guard)
        {
            const auto it = indexByLink.find(son);
            if (it == indexByLink.end())
                break;
            const NodeCondition* check = conditionOf((*nodes)[it->second]);
            if (check && check->checkpoint)
                gateOf[son] = gate++;
            son = (*nodes)[it->second].nextLinkId;
        }
    }

    for (size_t i = 0u; i < nodes->size(); ++i)
    {
        const WorldNode* n = &(*nodes)[i];
        int16_t shown = kNodeAlwaysShown;
        int16_t gate = -1;
        for (uint32_t depth = 0u; n && depth < 64u && shown == kNodeAlwaysShown; ++depth)
        {
            if (const NodeCondition* c = conditionOf(*n))
            {
                if (c->poppingCourse && gate >= 0)
                    shown = c->courseRace;
                else if (depth == 0u || c->withSons)
                    shown = c->shownInRace;
            }
            if (const auto it = gateOf.find(n->linkId); it != gateOf.end())
                gate = it->second;
            const auto parent = (n->parentLinkId != 0u) ? indexByLink.find(n->parentLinkId) : indexByLink.end();
            n = (parent != indexByLink.end()) ? &(*nodes)[parent->second] : nullptr;
        }
        (*nodes)[i].shownInRace = shown;
        (*nodes)[i].shownAtGate = gate;
        const NodeCondition* own = conditionOf((*nodes)[i]);
        (*nodes)[i].blocksRoad = own && own->blocksRoad;
    }
}

// GameObj_Z::Load (0x007B7560 -> 0x0077C270): u32 entryCount + entryCount * { u32 nameLen, char[nameLen], u32 tagCrc, u32Array linkIds }.
bool ParseGameObjPayload(const uint8_t* data, size_t size, WorldGameObj* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};
    uint32_t entryCount = 0u;
    if (!r.u32(&entryCount) || entryCount > 65536u)
        return false;

    out->entries.clear();
    out->entries.reserve(entryCount);
    for (uint32_t i = 0u; i < entryCount; ++i)
    {
        uint32_t nameLen = 0u;
        if (!r.u32(&nameLen) || nameLen > 4096u || !r.has(nameLen))
            return false;
        WorldGameObjEntry e;
        size_t actualLen = nameLen;
        while (actualLen > 0u && data[r.pos + actualLen - 1u] == '\0')
            --actualLen;
        e.name.assign(reinterpret_cast<const char*>(data + r.pos), actualLen);
        r.pos += nameLen;

        if (!r.u32(&e.tagCrc) || !r.u32Array(&e.objectLinkIds, 65536u))
            return false;
        out->entries.push_back(static_cast<WorldGameObjEntry&&>(e));
    }
    return r.pos == r.size;
}

// RotShape_Z::Load (0x0087C8C0): positions + rotations + matIndices + optional override u32s + sizeParams + uvs + matLinks + f32 + u16.
bool ParseRotShapePayload(const uint8_t* data, size_t size, uint32_t objectFlags, WorldRotShape* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};

    uint32_t posCount = 0u;
    if (!r.u32(&posCount) || posCount > 65536u || !r.has(static_cast<size_t>(posCount) * 12u))
        return false;
    out->localPositions.resize(posCount);
    for (uint32_t i = 0u; i < posCount; ++i)
        r.vec3(&out->localPositions[i]);

    uint32_t rotCount = 0u;
    if (!r.u32(&rotCount) || rotCount > 65536u || !r.has(static_cast<size_t>(rotCount) * 16u))
        return false;
    out->rotations.resize(rotCount);
    for (uint32_t i = 0u; i < rotCount; ++i)
        r.vec4(&out->rotations[i]);

    if (!r.u32Array(&out->materialIndices, 65536u))
        return false;

    out->extraIndices.clear();
    if ((objectFlags & 0x02u) != 0u)
    {
        const size_t n = out->materialIndices.size();
        if (!r.has(n * 4u))
            return false;
        out->extraIndices.resize(n);
        for (size_t i = 0u; i < n; ++i)
            r.u32(&out->extraIndices[i]);
    }

    uint32_t sizeCount = 0u;
    if (!r.u32(&sizeCount) || sizeCount > 131072u || !r.has(static_cast<size_t>(sizeCount) * 12u))
        return false;
    out->sizeParams.resize(sizeCount);
    for (uint32_t i = 0u; i < sizeCount; ++i)
        r.vec3(&out->sizeParams[i]);

    uint32_t uvCount = 0u;
    if (!r.u32(&uvCount) || uvCount > 262144u || !r.has(static_cast<size_t>(uvCount) * 8u))
        return false;
    out->uvs.resize(uvCount);
    for (uint32_t i = 0u; i < uvCount; ++i)
        r.vec2(&out->uvs[i]);

    if (!r.u32Array(&out->materialLinkIds, 65536u))
        return false;
    out->resolvedMaterialLinkIds = out->materialLinkIds;

    if (!r.f32(&out->nearFade) || !r.u16(&out->billboardType))
        return false;
    return r.pos == r.size;
}

// RotShapeData_Z::Load (0x0087CB40): u32 flags + u32 count + count*2B + count*28B.
bool ParseRotShapeDataPayload(const uint8_t* data, size_t size, WorldRotShapeData* out)
{
    if (!data || !out)
        return false;
    SliceReader r{data, size, 0u};
    if (!r.u32(&out->flags) || !r.u32(&out->entryCount))
        return false;
    if (static_cast<size_t>(out->entryCount) > (r.size - r.pos) / 30u)
        return false;
    r.pos += static_cast<size_t>(out->entryCount) * 30u;
    return r.pos == r.size;
}

// ---------------------------------------------------------------------------------------------------------
// 4. Hierarchy evaluation & post-load scene link resolution
// ---------------------------------------------------------------------------------------------------------

bool EvaluateWorldHierarchy(WorldScene* ws)
{
    if (!ws)
        return false;

    // 1. Resolve MaterialAnim_Z -> Material_Z on skyboxes and billboard sets.
    for (size_t wi = 0u; wi < ws->warps.size(); ++wi)
    {
        WorldWarp& w = ws->warps[wi];
        for (int f = 0; f < 6; ++f)
            w.resolvedFaceMaterialLinkIds[f] = ws->ResolveMaterialLinkId(w.faceMaterialLinkIds[f]);
        PopulateWarpFaces(&w);
    }
    for (size_t ri = 0u; ri < ws->rotShapes.size(); ++ri)
    {
        WorldRotShape& rs = ws->rotShapes[ri];
        rs.resolvedMaterialLinkIds.resize(rs.materialLinkIds.size());
        for (size_t mi = 0u; mi < rs.materialLinkIds.size(); ++mi)
            rs.resolvedMaterialLinkIds[mi] = ws->ResolveMaterialLinkId(rs.materialLinkIds[mi]);
    }

    const size_t nodeCount = ws->nodes.size();
    std::unordered_map<uint32_t, int32_t> linkToNode;
    linkToNode.reserve(nodeCount * 2u + 1u);
    for (size_t i = 0u; i < nodeCount; ++i)
    {
        ws->nodes[i].parentIndex = -1;
        ws->nodes[i].childIndices.clear();
        if (ws->nodes[i].linkId != 0u)
            linkToNode[ws->nodes[i].linkId] = static_cast<int32_t>(i);
    }

    auto createsCycle = [&](int32_t candidateParent, int32_t child) -> bool {
        int32_t cur = candidateParent;
        for (size_t step = 0u; step <= nodeCount && cur >= 0; ++step)
        {
            if (cur == child)
                return true;
            cur = ws->nodes[static_cast<size_t>(cur)].parentIndex;
        }
        return false;
    };

    // 2. Wire parent -> child links from headSonLinkId + nextLinkId sibling chains first.
    for (size_t p = 0u; p < nodeCount; ++p)
    {
        uint32_t sonLink = ws->nodes[p].headSonLinkId;
        size_t guard = 0u;
        while (sonLink != 0u && guard < nodeCount)
        {
            ++guard;
            const auto it = linkToNode.find(sonLink);
            if (it == linkToNode.end())
                break;
            const int32_t sonIdx = it->second;
            if (sonIdx == static_cast<int32_t>(p) || ws->nodes[static_cast<size_t>(sonIdx)].parentIndex >= 0 ||
                createsCycle(static_cast<int32_t>(p), sonIdx))
            {
                break;
            }
            ws->nodes[static_cast<size_t>(sonIdx)].parentIndex = static_cast<int32_t>(p);
            ws->nodes[p].childIndices.push_back(sonIdx);
            sonLink = ws->nodes[static_cast<size_t>(sonIdx)].nextLinkId;
        }
    }

    // 3. Wire remaining parentLinkId references (e.g. synthetic Node_Z trees or subtrees without headSonLinkId).
    for (size_t i = 0u; i < nodeCount; ++i)
    {
        WorldNode& n = ws->nodes[i];
        if (n.parentIndex >= 0 || n.parentLinkId == 0u)
            continue;
        const auto it = linkToNode.find(n.parentLinkId);
        if (it == linkToNode.end())
            continue;
        const int32_t pIdx = it->second;
        if (pIdx == static_cast<int32_t>(i) || createsCycle(pIdx, static_cast<int32_t>(i)))
            continue;
        n.parentIndex = pIdx;
        ws->nodes[static_cast<size_t>(pIdx)].childIndices.push_back(static_cast<int32_t>(i));
    }

    ResolveNodeConditions(&ws->nodes, ws->userDefines);

    // Map Lod_Z -> UserDefine_Z (Lod_Z trailing worldRefLinkId points to UserDefine_Z in CHALGE1.DPC / world archives).
    std::unordered_map<uint32_t, uint32_t> lodToUserDefine;
    for (size_t li = 0u; li < ws->lodLinks.size(); ++li)
    {
        const WorldLodLink& ll = ws->lodLinks[li];
        if (ll.linkId != 0u && ll.userDefineLinkId != 0u && ws->FindUserDefine(ll.userDefineLinkId) != nullptr)
            lodToUserDefine[ll.linkId] = ll.userDefineLinkId;
    }

    for (size_t i = 0u; i < nodeCount; ++i)
    {
        WorldNode& n = ws->nodes[i];
        if (n.userDefineLinkId == 0u && n.objectLinkId != 0u)
        {
            const auto it = lodToUserDefine.find(n.objectLinkId);
            if (it != lodToUserDefine.end())
                n.userDefineLinkId = it->second;
        }
        if (n.hfogLinkId == 0u && n.objectLinkId != 0u && ws->FindHFog(n.objectLinkId) != nullptr)
            n.hfogLinkId = (n.objectDatasLinkId != 0u) ? n.objectDatasLinkId : n.objectLinkId;
        if (n.lightLinkId == 0u && n.objectLinkId != 0u && ws->FindLight(n.objectLinkId) != nullptr)
            n.lightLinkId = (n.objectDatasLinkId != 0u) ? n.objectDatasLinkId : n.objectLinkId;
    }

    // 4. Topological root-to-leaf traversal & worldMatrix evaluation.
    std::vector<int32_t> order;
    order.reserve(nodeCount);
    std::vector<uint8_t> visited(nodeCount, 0u);

    for (size_t i = 0u; i < nodeCount; ++i)
    {
        if (ws->nodes[i].parentIndex < 0)
        {
            visited[i] = 1u;
            order.push_back(static_cast<int32_t>(i));
        }
    }

    size_t qHead = 0u;
    while (order.size() < nodeCount)
    {
        if (qHead >= order.size())
        {
            // Break any malformed disconnected cycle so every node is guaranteed evaluated.
            for (size_t i = 0u; i < nodeCount; ++i)
            {
                if (!visited[i])
                {
                    ws->nodes[i].parentIndex = -1;
                    visited[i] = 1u;
                    order.push_back(static_cast<int32_t>(i));
                    break;
                }
            }
        }
        while (qHead < order.size())
        {
            const int32_t curIdx = order[qHead++];
            const std::vector<int32_t>& kids = ws->nodes[static_cast<size_t>(curIdx)].childIndices;
            for (size_t k = 0u; k < kids.size(); ++k)
            {
                const int32_t cIdx = kids[k];
                if (cIdx >= 0 && static_cast<size_t>(cIdx) < nodeCount && !visited[static_cast<size_t>(cIdx)])
                {
                    visited[static_cast<size_t>(cIdx)] = 1u;
                    order.push_back(cIdx);
                }
            }
        }
    }

    bool allFinite = true;
    Vec3f sceneMin = {0.0f, 0.0f, 0.0f};
    Vec3f sceneMax = {0.0f, 0.0f, 0.0f};
    bool sceneHasBounds = false;

    for (size_t oi = 0u; oi < order.size(); ++oi)
    {
        WorldNode& n = ws->nodes[static_cast<size_t>(order[oi])];

        Vec3f effScale = n.localScale3;
        if (n.localScale3.x == 1.0f && n.localScale3.y == 1.0f && n.localScale3.z == 1.0f && n.localScale != 1.0f)
            effScale = {n.localScale, n.localScale, n.localScale};
        else if (n.localScale3.x == n.localScale && n.localScale3.y == n.localScale && n.localScale3.z == n.localScale)
            effScale = {n.localScale, n.localScale, n.localScale};
        else
            effScale = {n.localScale3.x * n.localScale, n.localScale3.y * n.localScale, n.localScale3.z * n.localScale};

        const Mat4 localMat = BuildNodeLocalMatrix(n.localTranslation, n.localRotation, effScale);

        if (n.parentIndex < 0)
        {
            if (n.hasSerializedWorldMatrix && (n.flags & 0x10u) == 0u && IsFiniteAffineMat4(n.serializedWorldMatrix))
                n.worldMatrix = n.serializedWorldMatrix;
            else
                n.worldMatrix = localMat;
        }
        else
        {
            const WorldNode& parent = ws->nodes[static_cast<size_t>(n.parentIndex)];
            n.worldMatrix = MulMat4RowMajor(localMat, parent.worldMatrix);
            // Propagate inherited light / HFog links down the hierarchy (Node_Z::UpdateLink 0x0065FA20).
            if (n.lightLinkId == 0u)
                n.lightLinkId = parent.lightLinkId;
            if (n.hfogLinkId == 0u)
                n.hfogLinkId = parent.hfogLinkId;
        }

        if (!IsFiniteMat4(n.worldMatrix))
        {
            allFinite = false;
            n.worldMatrix = IdentityMat4();
        }

        const Vec3f worldPos = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
        const float maxScale = MaxAxisScaleRowMajor(n.worldMatrix);
        n.worldScale = maxScale;

        if (IsFiniteFloat(n.bsphereRadius) && n.bsphereRadius > 0.0f && IsFiniteVec3(n.bsphereCenter))
        {
            if (n.hasSerializedWorldMatrix)
            {
                n.worldBsphereCenter = n.bsphereCenter;
                n.worldBsphereRadius = n.bsphereRadius;
            }
            else
            {
                n.worldBsphereCenter = TransformPointRowMajor(n.bsphereCenter, n.worldMatrix);
                n.worldBsphereRadius = n.bsphereRadius * maxScale;
            }
            const Vec3f rVec = {n.worldBsphereRadius, n.worldBsphereRadius, n.worldBsphereRadius};
            ExpandAabb(&sceneMin, &sceneMax, &sceneHasBounds,
                       {n.worldBsphereCenter.x - rVec.x, n.worldBsphereCenter.y - rVec.y, n.worldBsphereCenter.z - rVec.z});
            ExpandAabb(&sceneMin, &sceneMax, &sceneHasBounds,
                       {n.worldBsphereCenter.x + rVec.x, n.worldBsphereCenter.y + rVec.y, n.worldBsphereCenter.z + rVec.z});
        }
        else
        {
            n.worldBsphereCenter = worldPos;
            n.worldBsphereRadius = 0.0f;
            ExpandAabb(&sceneMin, &sceneMax, &sceneHasBounds, worldPos);
        }
    }

    // 5. Resolve WorldCamera & WorldOmni poses from owning / target Node_Z transforms.
    for (size_t ci = 0u; ci < ws->cameras.size(); ++ci)
    {
        WorldCamera& cam = ws->cameras[ci];
        cam.hasWorldPose = false;
        cam.ownerNodeLinkId = 0u;
        for (size_t ni = 0u; ni < nodeCount; ++ni)
        {
            const WorldNode& n = ws->nodes[ni];
            if (n.objectLinkId != cam.linkId)
                continue;
            cam.ownerNodeLinkId = n.linkId;
            cam.worldEye = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
            cam.worldUp = NormalizeVec3Or({n.worldMatrix.m[4], n.worldMatrix.m[5], n.worldMatrix.m[6]},
                                          {0.0f, 1.0f, 0.0f});
            bool resolvedTarget = false;
            if (cam.targetNodeLinkId != 0u)
            {
                if (const WorldNode* tn = ws->FindNode(cam.targetNodeLinkId))
                {
                    const Vec3f tpos = {tn->worldMatrix.m[12], tn->worldMatrix.m[13], tn->worldMatrix.m[14]};
                    const float dx = tpos.x - cam.worldEye.x;
                    const float dy = tpos.y - cam.worldEye.y;
                    const float dz = tpos.z - cam.worldEye.z;
                    if (dx * dx + dy * dy + dz * dz > 1e-6f)
                    {
                        cam.worldTarget = tpos;
                        resolvedTarget = true;
                    }
                }
            }
            if (!resolvedTarget)
            {
                const Vec3f fwd = NormalizeVec3Or({n.worldMatrix.m[8], n.worldMatrix.m[9], n.worldMatrix.m[10]},
                                                  {0.0f, 0.0f, 1.0f});
                cam.worldTarget = {
                    cam.worldEye.x + fwd.x * 10.0f,
                    cam.worldEye.y + fwd.y * 10.0f,
                    cam.worldEye.z + fwd.z * 10.0f,
                };
            }
            cam.hasWorldPose = IsFiniteVec3(cam.worldEye) && IsFiniteVec3(cam.worldTarget);
            break;
        }
    }

    for (size_t oi = 0u; oi < ws->omnis.size(); ++oi)
    {
        WorldOmni& om = ws->omnis[oi];
        for (size_t ni = 0u; ni < nodeCount; ++ni)
        {
            const WorldNode& n = ws->nodes[ni];
            if (n.objectLinkId == om.linkId)
            {
                om.ownerNodeLinkId = n.linkId;
                om.worldPosition = TransformPointRowMajor(om.position, n.worldMatrix);
                break;
            }
        }
    }

    // 6. Merge World_Z SEAD bounds and evaluated Node_Z bounds.
    for (size_t wi = 0u; wi < ws->worlds.size(); ++wi)
    {
        WorldRecord& w = ws->worlds[wi];
        if (w.hasBounds)
        {
            ExpandAabb(&sceneMin, &sceneMax, &sceneHasBounds, w.bboxMin);
            ExpandAabb(&sceneMin, &sceneMax, &sceneHasBounds, w.bboxMax);
        }
        else if (sceneHasBounds)
        {
            w.bboxMin = sceneMin;
            w.bboxMax = sceneMax;
            w.hasBounds = true;
        }
    }
    if (sceneHasBounds)
    {
        ws->bboxMin = sceneMin;
        ws->bboxMax = sceneMax;
        ws->hasBounds = true;
    }

    return allFinite;
}

// ---------------------------------------------------------------------------------------------------------
// 5. Low-memory block-streamed & in-memory .DPC BigFile world loaders
// ---------------------------------------------------------------------------------------------------------

bool LoadWorldSceneFromMemory(const uint8_t* data, size_t size, WorldScene* out)
{
    if (!data || !out || size < kDpcHeaderBytes)
        return false;
    *out = WorldScene();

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

    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(data + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(data + descOff + 0x04u);
        if (blockFileOff > size || static_cast<size_t>(blockBytes) > (size - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessWorldDpcRecord(out, data + blockFileOff + pos,
                                       static_cast<size_t>(blockBytes) - pos, &step, &unpackScratch))
            {
                return false;
            }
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

    const uint32_t streamIndexSectors = ReadLe32(data + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(data + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff <= size && (size - streamOff) >= kDpcRecordHeaderBytes)
        {
            size_t step = 0u;
            if (!ProcessWorldDpcRecord(out, data + streamOff, size - streamOff, &step, &unpackScratch))
                return false;
            const size_t alignedStep = (step + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u || alignedStep > (size - streamOff))
            {
                ++out->streamedObjects;
                break;
            }
            streamOff += alignedStep;
            ++out->streamedObjects;
        }
    }

    const bool hierOk = EvaluateWorldHierarchy(out);
    return hierOk &&
           out->framingErrors == 0u &&
           out->decompressionErrors == 0u &&
           out->payloadParseErrors == 0u;
}

bool LoadWorldSceneFromFile(const char* path, WorldScene* out)
{
    if (!path || !out)
        return false;

    FileStreamReader file;
    size_t fileSize = 0u;
    if (!file.open(path, &fileSize))
        return false;

    uint8_t hdr[kDpcHeaderBytes];
    if (!file.readAt(0u, hdr, kDpcHeaderBytes))
        return false;

    *out = WorldScene();
    memcpy(out->versionString, hdr, 255u);
    out->versionString[255] = '\0';
    out->isLegacy07 = VersionHeaderIsLegacy07(out->versionString);

    const uint32_t blockCount = ReadLe32(hdr + 0x104u);
    if (blockCount == 0u || blockCount > 64u || 0x120u + static_cast<size_t>(blockCount) * 0x18u > 0x720u)
    {
        ++out->framingErrors;
        return false;
    }
    out->blockCount = blockCount;

    // Stream strictly one BigFile block at a time to keep PS Vita RAM footprint minimal (~1 block buffer).
    std::vector<uint8_t> blockBuf;
    std::vector<uint8_t> unpackScratch;
    size_t blockFileOff = kDpcHeaderBytes;

    for (uint32_t bi = 0u; bi < blockCount; ++bi)
    {
        const size_t descOff = 0x120u + static_cast<size_t>(bi) * 0x18u;
        const uint32_t objCount = ReadLe32(hdr + descOff + 0x00u);
        const uint32_t blockBytes = ReadLe32(hdr + descOff + 0x04u);
        if (blockFileOff > fileSize || static_cast<size_t>(blockBytes) > (fileSize - blockFileOff))
        {
            ++out->framingErrors;
            return false;
        }

        blockBuf.resize(blockBytes);
        if (blockBytes > 0u && !file.readAt(blockFileOff, blockBuf.data(), blockBytes))
        {
            ++out->framingErrors;
            return false;
        }

        size_t pos = 0u;
        for (uint32_t oi = 0u; oi < objCount; ++oi)
        {
            size_t step = 0u;
            if (!ProcessWorldDpcRecord(out, blockBuf.data() + pos,
                                       static_cast<size_t>(blockBytes) - pos, &step, &unpackScratch))
            {
                return false;
            }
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

    const uint32_t streamIndexSectors = ReadLe32(hdr + 0x720u);
    const uint32_t streamStartSector  = ReadLe32(hdr + 0x724u);
    if (streamIndexSectors > 0u && streamStartSector > 0u)
    {
        size_t streamOff = static_cast<size_t>(streamStartSector + streamIndexSectors) * 0x800u;
        while (streamOff <= fileSize && (fileSize - streamOff) >= kDpcRecordHeaderBytes)
        {
            uint8_t recHdr[kDpcRecordHeaderBytes];
            if (!file.readAt(streamOff, recHdr, kDpcRecordHeaderBytes))
            {
                ++out->framingErrors;
                return false;
            }

            const uint32_t dataSize   = ReadLe32(recHdr + 0x00u);
            const uint32_t headerSize = ReadLe32(recHdr + 0x04u);
            const uint32_t unpSize    = ReadLe32(recHdr + 0x08u);
            const uint32_t cmpSize    = ReadLe32(recHdr + 0x0Cu);
            const uint32_t classCrc   = ReadLe32(recHdr + 0x10u);

            if (headerSize > dataSize || static_cast<size_t>(dataSize) > (fileSize - streamOff - kDpcRecordHeaderBytes))
            {
                ++out->framingErrors;
                return false;
            }
            const uint32_t rawBodyBytes = dataSize - headerSize;
            if ((cmpSize != 0u && cmpSize != rawBodyBytes) || (cmpSize == 0u && unpSize != rawBodyBytes))
            {
                ++out->framingErrors;
                return false;
            }

            if (!GetZounaClassName(classCrc))
                ++out->unknownClassObjects;

            const size_t totalRec = kDpcRecordHeaderBytes + static_cast<size_t>(dataSize);
            if (IsWorldStreamedTargetClass(classCrc))
            {
                blockBuf.resize(totalRec);
                memcpy(blockBuf.data(), recHdr, kDpcRecordHeaderBytes);
                if (dataSize > 0u && !file.readAt(streamOff + kDpcRecordHeaderBytes,
                                                  blockBuf.data() + kDpcRecordHeaderBytes, dataSize))
                {
                    ++out->framingErrors;
                    return false;
                }
                size_t step = 0u;
                if (!ProcessWorldDpcRecord(out, blockBuf.data(), totalRec, &step, &unpackScratch))
                    return false;
            }

            ++out->streamedObjects;
            const size_t alignedStep = (totalRec + 0x7FFu) & ~static_cast<size_t>(0x7FFu);
            if (alignedStep == 0u || alignedStep > (fileSize - streamOff))
                break;
            streamOff += alignedStep;
        }
    }

    // Release temporary block buffer memory before returning.
    std::vector<uint8_t>().swap(blockBuf);
    std::vector<uint8_t>().swap(unpackScratch);
    file.close();

    const bool hierOk = EvaluateWorldHierarchy(out);
    return hierOk &&
           out->framingErrors == 0u &&
           out->decompressionErrors == 0u &&
           out->payloadParseErrors == 0u;
}

// ---------------------------------------------------------------------------------------------------------
// 6. Camera, vehicle spawn, and active directional sun + fog queries
// ---------------------------------------------------------------------------------------------------------

bool FindVehicleSpawnFromNodes(const WorldScene& ws, Vec3f* outPos, float* outYaw)
{
    auto emitFromNode = [&](const WorldNode& n) -> bool {
        const Vec3f pos = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
        if (!IsFiniteVec3(pos))
            return false;
        if (outPos)
            *outPos = pos;
        if (outYaw)
        {
            const float fx = n.worldMatrix.m[8];
            const float fz = n.worldMatrix.m[10];
            *outYaw = (IsFiniteFloat(fx) && IsFiniteFloat(fz) && (fx * fx + fz * fz > 1e-8f))
                          ? atan2f(fx, fz)
                          : 0.0f;
        }
        return true;
    };

    // 1. Prefer Node_Z entries tagged via UserDefine_Z with spawn/start/player/vehicle keywords.
    static const char* const kSpawnKeywords[] = {
        "spawn", "start", "player", "veh", "car", "grid", "hub", "checkpoint",
    };
    for (size_t k = 0u; k < sizeof(kSpawnKeywords) / sizeof(kSpawnKeywords[0]); ++k)
    {
        for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
        {
            const WorldNode& n = ws.nodes[ni];
            if (n.userDefineLinkId == 0u)
                continue;
            const WorldUserDefine* ud = ws.FindUserDefine(n.userDefineLinkId);
            if (ud && CaseInsensitiveContains(ud->text, kSpawnKeywords[k]) && emitFromNode(n))
                return true;
        }
    }

    // 2. Fallback to any Camera_Z with a valid world pose.
    for (size_t ci = 0u; ci < ws.cameras.size(); ++ci)
    {
        const WorldCamera& cam = ws.cameras[ci];
        if (!cam.hasWorldPose)
            continue;
        if (outPos)
            *outPos = cam.worldTarget;
        if (outYaw)
        {
            const float dx = cam.worldTarget.x - cam.worldEye.x;
            const float dz = cam.worldTarget.z - cam.worldEye.z;
            *outYaw = (dx * dx + dz * dz > 1e-8f) ? atan2f(dx, dz) : 0.0f;
        }
        return true;
    }

    // 3. Fallback to first drawable child Node_Z (or root child cluster centroid).
    uint32_t rootId = ws.worlds.empty() ? 0u : ws.worlds[0].rootNodeLinkId;
    for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
    {
        const WorldNode& n = ws.nodes[ni];
        if (n.linkId != rootId && n.objectLinkId != 0u && emitFromNode(n))
            return true;
    }
    for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
    {
        const WorldNode& n = ws.nodes[ni];
        if (n.linkId != rootId && emitFromNode(n))
            return true;
    }
    if (!ws.nodes.empty() && emitFromNode(ws.nodes[0]))
        return true;

    return false;
}

bool FindCameraSpawn(const WorldScene& ws, Vec3f* outEye, Vec3f* outTarget, float* outFov)
{
    constexpr float kDefaultFovRad = 1.04719755f; // 60 degrees

    // 1. Prefer an authored Camera_Z record with a resolved world pose.
    for (size_t ci = 0u; ci < ws.cameras.size(); ++ci)
    {
        const WorldCamera& cam = ws.cameras[ci];
        if (!cam.hasWorldPose)
            continue;
        const float dx = cam.worldTarget.x - cam.worldEye.x;
        const float dy = cam.worldTarget.y - cam.worldEye.y;
        const float dz = cam.worldTarget.z - cam.worldEye.z;
        if (dx * dx + dy * dy + dz * dz < 1e-6f)
            continue;
        if (outEye)
            *outEye = cam.worldEye;
        if (outTarget)
            *outTarget = cam.worldTarget;
        if (outFov)
            *outFov = (IsFiniteFloat(cam.fovRadians) && cam.fovRadians > 0.1f && cam.fovRadians < 2.8f)
                          ? cam.fovRadians
                          : kDefaultFovRad;
        return true;
    }

    // 2. Next check UserDefine_Z camera tags or vehicle spawn nodes.
    for (size_t ni = 0u; ni < ws.nodes.size(); ++ni)
    {
        const WorldNode& n = ws.nodes[ni];
        if (n.userDefineLinkId == 0u)
            continue;
        const WorldUserDefine* ud = ws.FindUserDefine(n.userDefineLinkId);
        if (!ud || !CaseInsensitiveContains(ud->text, "cam"))
            continue;
        const Vec3f eye = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
        if (!IsFiniteVec3(eye))
            continue;
        const Vec3f fwd = NormalizeVec3Or({n.worldMatrix.m[8], n.worldMatrix.m[9], n.worldMatrix.m[10]},
                                          {0.0f, 0.0f, 1.0f});
        if (outEye)
            *outEye = eye;
        if (outTarget)
            *outTarget = {eye.x + fwd.x * 15.0f, eye.y + fwd.y * 15.0f, eye.z + fwd.z * 15.0f};
        if (outFov)
            *outFov = kDefaultFovRad;
        return true;
    }

    Vec3f vehPos = {0.0f, 0.0f, 0.0f};
    float vehYaw = 0.0f;
    if (FindVehicleSpawnFromNodes(ws, &vehPos, &vehYaw))
    {
        const float sx = sinf(vehYaw);
        const float cz = cosf(vehYaw);
        if (outEye)
            *outEye = {vehPos.x - sx * 7.5f, vehPos.y + 3.0f, vehPos.z - cz * 7.5f};
        if (outTarget)
            *outTarget = {vehPos.x + sx * 8.0f, vehPos.y + 1.2f, vehPos.z + cz * 8.0f};
        if (outFov)
            *outFov = kDefaultFovRad;
        return true;
    }

    if (ws.hasBounds)
    {
        const Vec3f center = {
            0.5f * (ws.bboxMin.x + ws.bboxMax.x),
            0.5f * (ws.bboxMin.y + ws.bboxMax.y),
            0.5f * (ws.bboxMin.z + ws.bboxMax.z),
        };
        const float ex = ws.bboxMax.x - ws.bboxMin.x;
        const float ez = ws.bboxMax.z - ws.bboxMin.z;
        float dist = 0.5f * ((ex > ez) ? ex : ez);
        if (dist < 10.0f) dist = 10.0f;
        if (dist > 250.0f) dist = 250.0f;
        if (outEye)
            *outEye = {center.x, center.y + dist * 0.35f, center.z - dist};
        if (outTarget)
            *outTarget = center;
        if (outFov)
            *outFov = kDefaultFovRad;
        return true;
    }

    return false;
}

void ResolveActiveSunAndFog(const WorldScene& ws, WorldLightingState* out)
{
    if (!out)
        return;

    WorldLightingState st;
    st.sunDir = NormalizeVec3Or({0.45f, 0.78f, -0.43f}, {0.0f, 1.0f, 0.0f});
    st.sunColor = {1.0f, 0.96f, 0.88f};
    st.ambientColor = {0.38f, 0.42f, 0.48f};
    st.skyDir = {0.0f, 1.0f, 0.0f};
    st.skyColor = st.ambientColor;
    st.skyAmbient = st.ambientColor;
    st.fogEnabled = false;
    st.fogColor = {0.65f, 0.75f, 0.88f};
    st.fogStart = 150.0f;
    st.fogEnd = 2500.0f;
    st.fogDensity = 0.0f;
    st.fogPlane = {0.0f, 0.0f, 0.0f, 1.0f};

    auto applyDirectional = [&](const Vec3f& rawDir, const Vec3f& col, const Vec3f& amb, float intensity) -> bool {
        if (!IsFiniteVec3(rawDir) || !IsFiniteVec3(col) || !IsFiniteVec3(amb))
            return false;
        const float colLum = fabsf(col.x) + fabsf(col.y) + fabsf(col.z);
        const float ambLum = fabsf(amb.x) + fabsf(amb.y) + fabsf(amb.z);
        if (colLum + ambLum < 1e-4f)
            return false;

        Vec3f dir = NormalizeVec3Or(rawDir, st.sunDir);
        // Ensure sun direction points into the upper hemisphere so horizontal terrain receives positive N.L.
        if (dir.y < 0.0f)
            dir = {-dir.x, -dir.y, -dir.z};
        st.sunDir = dir;

        const float scale = (IsFiniteFloat(intensity) && intensity > 0.01f && intensity <= 8.0f) ? intensity : 1.0f;
        if (colLum >= 1e-4f)
            st.sunColor = {col.x * scale, col.y * scale, col.z * scale};
        if (ambLum >= 1e-4f)
            st.ambientColor = amb;
        st.skyDir = {0.0f, 1.0f, 0.0f};
        st.skyColor = st.ambientColor;
        st.skyAmbient = st.ambientColor;
        return true;
    };

    bool foundSun = false;
    // Prefer root Node_Z's linked LightData_Z if present.
    if (!ws.worlds.empty() && ws.worlds[0].rootNodeLinkId != 0u)
    {
        if (const WorldNode* rn = ws.FindNode(ws.worlds[0].rootNodeLinkId))
        {
            if (rn->lightLinkId != 0u)
            {
                if (const WorldLightData* ld = ws.FindLightData(rn->lightLinkId))
                    foundSun = applyDirectional(ld->direction, ld->color, ld->ambient, 1.0f);
            }
        }
    }
    for (size_t i = 0u; !foundSun && i < ws.lights.size(); ++i)
        foundSun = applyDirectional(ws.lights[i].direction, ws.lights[i].color, ws.lights[i].ambient, ws.lights[i].intensity);
    for (size_t i = 0u; !foundSun && i < ws.lightDatas.size(); ++i)
        foundSun = applyDirectional(ws.lightDatas[i].direction, ws.lightDatas[i].color, ws.lightDatas[i].ambient, 1.0f);
    for (size_t i = 0u; !foundSun && i < ws.lodDatas.size(); ++i)
    {
        if (ws.lodDatas[i].hasInlineLight)
        {
            const WorldLightData& ld = ws.lodDatas[i].inlineLight;
            foundSun = applyDirectional(ld.direction, ld.color, ld.ambient, 1.0f);
        }
    }

    auto applyFog = [&](const Vec3f& color, float startDist, float endDist, float density) {
        if (!IsFiniteVec3(color))
            return;
        st.fogEnabled = true;
        st.fogColor = {
            (color.x < 0.0f) ? 0.0f : ((color.x > 1.0f) ? 1.0f : color.x),
            (color.y < 0.0f) ? 0.0f : ((color.y > 1.0f) ? 1.0f : color.y),
            (color.z < 0.0f) ? 0.0f : ((color.z > 1.0f) ? 1.0f : color.z),
        };
        st.fogStart = (IsFiniteFloat(startDist) && startDist >= 0.0f) ? startDist : 150.0f;
        st.fogEnd = (IsFiniteFloat(endDist) && endDist > st.fogStart + 1.0f) ? endDist : (st.fogStart + 1500.0f);
        st.fogDensity = (IsFiniteFloat(density) && density >= 0.0f) ? density : (1.0f / (st.fogEnd - st.fogStart));
        const float invRange = 1.0f / (st.fogEnd - st.fogStart);
        st.fogPlane = {0.0f, 0.0f, -invRange, st.fogEnd * invRange};
    };

    bool foundFog = false;
    for (size_t i = 0u; !foundFog && i < ws.hfogs.size(); ++i)
    {
        if (ws.hfogs[i].active)
        {
            applyFog(ws.hfogs[i].color, ws.hfogs[i].startDist, ws.hfogs[i].endDist, ws.hfogs[i].density);
            foundFog = true;
        }
    }
    for (size_t i = 0u; !foundFog && i < ws.hfogDatas.size(); ++i)
    {
        if (ws.hfogDatas[i].active)
        {
            applyFog(ws.hfogDatas[i].color, ws.hfogDatas[i].startDist, ws.hfogDatas[i].endDist, ws.hfogDatas[i].density);
            foundFog = true;
        }
    }

    *out = st;
}

// ---------------------------------------------------------------------------------------------------------
// 7. PS Vita GXM 3D World & Skybox Render Integration
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

void MergeCasterRuns(std::vector<GxmWorldCasterMesh>* meshes)
{
    std::sort(meshes->begin(), meshes->end(), [](const GxmWorldCasterMesh& a, const GxmWorldCasterMesh& b) {
        if (a.mesh.indices != b.mesh.indices)
            return a.mesh.indices < b.mesh.indices;
        return a.mesh.startIndex < b.mesh.startIndex;
    });
    size_t n = 0u;
    for (size_t i = 0u; i < meshes->size(); ++i)
    {
        const GxmWorldCasterMesh& g = (*meshes)[i];
        const EngineMesh& m = g.mesh;
        if (n > 0u)
        {
            GxmWorldCasterMesh& run = (*meshes)[n - 1u];
            if (run.twoSided == g.twoSided && run.mesh.stream0 == m.stream0 && run.mesh.indices == m.indices &&
                run.mesh.baseVertexIndex == m.baseVertexIndex && run.mesh.startVertex == m.startVertex &&
                run.mesh.startIndex + run.mesh.primCount * 3u == m.startIndex)
            {
                const uint32_t end = std::max<uint32_t>(run.mesh.minVertexIndex + run.mesh.numVertices,
                                                        m.minVertexIndex + m.numVertices);
                run.mesh.minVertexIndex = std::min(run.mesh.minVertexIndex, m.minVertexIndex);
                run.mesh.numVertices = end - run.mesh.minVertexIndex;
                run.mesh.primCount += m.primCount;
                continue;
            }
        }
        (*meshes)[n++] = g;
    }
    meshes->resize(n);
}

bool EnqueueStaticCaster(Renderer* r, const EngineMaterial* material, const EngineMesh* mesh, bool twoSided, bool solid)
{
    r->SetMaterial(material);
    uint32_t rflags = flag::kDefault;
    if (solid) // the pixel shader without the alpha test, which also lets the GPU reject hidden pixels
        rflags |= flag::kAlphaTestOff;
    if (twoSided)
        rflags &= ~static_cast<uint32_t>(flag::kCullCCW | flag::kCullCW);
    QueueItem& cur = CurrentQueueItem();
    cur.setKind(1u);
    cur.setVariant(RetailSceneVariant());
    cur.setSort(1u, 0u, 0u);
    cur.setDepthKey(0.0f);
    cur.setFeatureMaskOr(0u);
    cur.setFeatureMaskAnd(0xFFFFu);
    cur.setRenderFlags(static_cast<uint16_t>(rflags));
    return r->EnqueueDrawItem(mesh, 0u) >= 0;
}

namespace
{

constexpr uint32_t kEngineMaterialStride = 0xC4u;
constexpr uint32_t kVertexNdStride = 36u;

void PackWorldVertexND(uint8_t* dst, const Vec3f& pos, const Vec3f& nrm, float u, float v)
{
    memcpy(dst + 0u, &pos.x, 4u);
    memcpy(dst + 4u, &pos.y, 4u);
    memcpy(dst + 8u, &pos.z, 4u);

    auto packUnorm = [](float x) -> uint8_t {
        float c = (x * 0.5f + 0.5f) * 255.0f;
        if (c < 0.0f) c = 0.0f;
        if (c > 255.0f) c = 255.0f;
        return static_cast<uint8_t>(c + 0.5f);
    };

    // Tangent (+12) and normal (+16) in D3DCOLOR BGRA order (EnsureVertexBufferD3dColorSwapped converts on draw).
    dst[12] = 128u;
    dst[13] = 128u;
    dst[14] = 255u;
    dst[15] = 255u;
    dst[16] = packUnorm(nrm.z);
    dst[17] = packUnorm(nrm.y);
    dst[18] = packUnorm(nrm.x);
    dst[19] = 255u;
    memcpy(dst + 20u, &u, 4u);
    memcpy(dst + 24u, &v, 4u);
    memcpy(dst + 28u, &u, 4u);
    memcpy(dst + 32u, &v, 4u);
}

void InitSyntheticFallbackMaterial(uint8_t rec[kEngineMaterialStride],
                                   float r, float g, float b,
                                   float er, float eg, float eb)
{
    memset(rec, 0, kEngineMaterialStride);
    const float diffuse[3] = {r, g, b};
    const float opacity = 1.0f;
    const float emissive[3] = {er, eg, eb};
    const float uvRow0[3] = {1.0f, 0.0f, 0.0f};
    const float uvRow1[3] = {0.0f, 1.0f, 0.0f};
    const uint16_t bits = 1u; // Selects bDefault with fallback white 2D diffuse texture
    memcpy(rec + 0x0Cu, diffuse, sizeof(diffuse));
    memcpy(rec + 0x18u, &opacity, sizeof(opacity));
    memcpy(rec + 0x1Cu, emissive, sizeof(emissive));
    memcpy(rec + 0x2Cu, &uvRow0[0], 4u);
    memcpy(rec + 0x3Cu, &uvRow0[1], 4u);
    memcpy(rec + 0x4Cu, &uvRow0[2], 4u);
    memcpy(rec + 0x30u, &uvRow1[0], 4u);
    memcpy(rec + 0x40u, &uvRow1[1], 4u);
    memcpy(rec + 0x50u, &uvRow1[2], 4u);
    memcpy(rec + 0x44u, &bits, sizeof(bits));
}

const EngineMaterial* LookupUploadedMaterial(const WorldScene& ws, const GxmUploadedScene& gpuScene, uint32_t rawLinkId)
{
    if (rawLinkId == 0u)
        return nullptr;
    const uint32_t resolvedId = ws.ResolveMaterialLinkId(rawLinkId);
    for (size_t i = 0u; i < gpuScene.materialLinkIds.size(); ++i)
    {
        if (gpuScene.materialLinkIds[i] == resolvedId)
            return reinterpret_cast<const EngineMaterial*>(gpuScene.materialStorage.data() + i * kEngineMaterialStride);
    }
    if (resolvedId != rawLinkId)
    {
        for (size_t i = 0u; i < gpuScene.materialLinkIds.size(); ++i)
        {
            if (gpuScene.materialLinkIds[i] == rawLinkId)
                return reinterpret_cast<const EngineMaterial*>(gpuScene.materialStorage.data() + i * kEngineMaterialStride);
        }
    }
    return nullptr;
}

void ReadEngineMaterialProps(const EngineMaterial* mat, uint32_t* outFlags, float* outOpacity)
{
    *outFlags = 0u;
    *outOpacity = 1.0f;
    if (!mat)
        return;
    const uint8_t* raw = reinterpret_cast<const uint8_t*>(mat);
    memcpy(outFlags, raw + bitmap::kMatOffFlags, 4u);
    memcpy(outOpacity, raw + 0x18u, 4u);
}

void ComputeLocalObjectSphere(const DpcScene& geomScene, uint32_t geomLinkId,
                              Vec3f* ioMin, Vec3f* ioMax, bool* ioHasBounds)
{
    if (const DpcMesh* m = geomScene.FindMesh(geomLinkId))
    {
        if (m->hasBounds)
        {
            ExpandAabb(ioMin, ioMax, ioHasBounds, m->bboxMin);
            ExpandAabb(ioMin, ioMax, ioHasBounds, m->bboxMax);
        }
        else if (m->header.bsphereRadius > 0.0f)
        {
            const Vec3f c = m->header.bsphereCenter;
            const float r = m->header.bsphereRadius;
            ExpandAabb(ioMin, ioMax, ioHasBounds, {c.x - r, c.y - r, c.z - r});
            ExpandAabb(ioMin, ioMax, ioHasBounds, {c.x + r, c.y + r, c.z + r});
        }
    }
    else if (const DpcSurface* sf = geomScene.FindSurface(geomLinkId))
    {
        if (sf->hasBounds)
        {
            ExpandAabb(ioMin, ioMax, ioHasBounds, sf->bboxMin);
            ExpandAabb(ioMin, ioMax, ioHasBounds, sf->bboxMax);
        }
    }
}

constexpr uint16_t kShaderIdCards = 7u; // mesh.vhl vh_rbase: TEXCOORD1 is the corner offset of a camera facing card

// Bounding sphere of one draw group, from the vertices its index range really uses.
void ComputeDrawGroupSphere(const DpcMesh& mesh, uint32_t groupIndex, Vec3f* outCenter, float* outRadius, Vec3f* outHalf)
{
    if (groupIndex >= mesh.groups.size())
        return;
    const DpcDrawGroup& dg = mesh.groups[groupIndex];
    if (dg.vbIndex >= mesh.vbs.size() || dg.ibIndex >= mesh.ibs.size())
        return;
    const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
    const std::vector<uint16_t>& idx = mesh.ibs[dg.ibIndex].indices;
    const size_t count = (dg.primType == PrimitiveTriangleList) ? static_cast<size_t>(dg.primCount) * 3u
                                                                : static_cast<size_t>(dg.primCount) + 2u;
    if (vb.stride < 12u || dg.startIndex + count > idx.size())
        return;
    Vec3f lo = {0.0f, 0.0f, 0.0f};
    Vec3f hi = {0.0f, 0.0f, 0.0f};
    bool has = false;
    float cardReach = 0.0f;
    for (size_t k = 0u; k < count; ++k)
    {
        const int64_t vi = static_cast<int64_t>(idx[dg.startIndex + k]) + dg.baseVertexIndex;
        if (vi < 0 || (static_cast<size_t>(vi) + 1u) * vb.stride > vb.bytes.size())
            return;
        Vec3f p;
        memcpy(&p, vb.bytes.data() + static_cast<size_t>(vi) * vb.stride, sizeof(p));
        ExpandAabb(&lo, &hi, &has, p);
        if (dg.shaderId == kShaderIdCards && vb.stride >= 36u)
        {
            float corner[2];
            memcpy(corner, vb.bytes.data() + static_cast<size_t>(vi) * vb.stride + 28u, sizeof(corner));
            cardReach = fmaxf(cardReach, sqrtf(corner[0] * corner[0] + corner[1] * corner[1]));
        }
    }
    if (!has)
        return;
    *outCenter = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    *outRadius = 0.5f * Distance(lo, hi) + cardReach;
    *outHalf = {0.5f * (hi.x - lo.x) + cardReach, 0.5f * (hi.y - lo.y) + cardReach, 0.5f * (hi.z - lo.z) + cardReach};
}

// Everything a group's vertices are asked for while the lists are made.
DrawGroupMeasure MeasureDrawGroup(const DpcMesh& mesh, uint32_t groupIndex)
{
    DrawGroupMeasure m;
    ComputeDrawGroupSphere(mesh, groupIndex, &m.center, &m.radius, &m.half);
    const DpcDrawGroup& dg = mesh.groups[groupIndex];
    if (dg.vbIndex >= mesh.vbs.size() || dg.ibIndex >= mesh.ibs.size())
        return m;
    const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
    const std::vector<uint16_t>& idx = mesh.ibs[dg.ibIndex].indices;
    if (vb.stride != kVertexNdStride || static_cast<size_t>(dg.startIndex) + dg.primCount * 3u > idx.size())
        return m;
    for (uint32_t k = 0u; k < dg.primCount * 3u; ++k)
    {
        const int64_t vi = static_cast<int64_t>(idx[dg.startIndex + k]) + dg.baseVertexIndex;
        if (vi < 0 || (static_cast<size_t>(vi) + 1u) * kVertexNdStride > vb.bytes.size())
            return m;
    }
    m.castable = true;
    return m;
}

static_assert(kBatchFrameSlots == 3u * (FUELGX_DISPLAY_BUFFERS + 1u), "uses per frame x frames in flight");
constexpr uint32_t kBatchMinCopies = 3u;
constexpr uint32_t kBatchRingStart = 4u; // times all indices: the first size of batchFrameIb
constexpr uint32_t kBatchMaxCopyVertices = 512u;
constexpr uint32_t kBatchMaxVertices = 0xFFFFu;
// KiB of copied vertices per archive; 0: no batches. Read while an archive loads. More than kBatchMainKb only in video memory.
constexpr uint32_t kBatchMainKb = 2048u;
static tune::Tunable g_batchKb("batchkb", 4096);
// 1: vertices and index lists of the batches in video memory, the lists in a buffer of the size they need. 0: in main memory, with room
// for every list at its longest. Read while an archive loads.
static tune::Tunable g_batchVideo("batchvideo", 1);
// Bytes of copied vertices the next archive may have.
uint32_t BatchBytes()
{
    const uint32_t bytes = static_cast<uint32_t>(std::max(0, static_cast<int>(g_batchKb.get()))) * 1024u;
    const bool video = g_batchVideo.get() > 0 && gxm::VideoMemoryLeft(bytes + bytes / 2u, 16u); // the lists are less than half of it
    return video ? bytes : std::min(bytes, kBatchMainKb * 1024u);
}
uint32_t BatchBufferFlags() { return BufferWriteOnly | (g_batchVideo.get() > 0 ? BufferVideoMemory : 0u); }

struct BatchCandidate
{
    uint32_t submesh = 0;
    const DpcMesh* mesh = nullptr;
    uint32_t groupIndex = 0;
    const Mat4* world = nullptr;
};

float Determinant3(const Mat4& w)
{
    const float* m = w.m;
    return m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]);
}

// Direction stored as a D3DCOLOR (x in R, y in G, z in B, 0..255 = -1..1), rotated by the node matrix.
void RotatePackedDirection(uint8_t* c, const Mat4& w)
{
    const float x = c[2] / 127.5f - 1.0f, y = c[1] / 127.5f - 1.0f, z = c[0] / 127.5f - 1.0f;
    const Vec3f d = NormalizeVec3Or({x * w.m[0] + y * w.m[4] + z * w.m[8], x * w.m[1] + y * w.m[5] + z * w.m[9],
                                     x * w.m[2] + y * w.m[6] + z * w.m[10]}, {0.0f, 1.0f, 0.0f});
    const float v[3] = {d.z, d.y, d.x};
    for (int i = 0; i < 3; ++i)
        c[i] = static_cast<uint8_t>((v[i] + 1.0f) * 127.5f + 0.5f);
}

// Copies the group of `c` into the batch arrays. False (nothing added) when the group does not qualify.
// `remap` is scratch: source vertex -> batch vertex, all kNotCopied before and after.
constexpr uint16_t kNotCopied = 0xFFFFu;
bool AppendBatchCopy(const BatchCandidate& c, const Vec3f& origin, std::vector<uint8_t>* verts,
                     std::vector<uint16_t>* indices, std::vector<uint16_t>* remap)
{
    const DpcDrawGroup& dg = c.mesh->groups[c.groupIndex];
    const DpcVertexStream& vb = c.mesh->vbs[dg.vbIndex];
    const std::vector<uint16_t>& idx = c.mesh->ibs[dg.ibIndex].indices;
    const uint32_t firstVertex = static_cast<uint32_t>(verts->size() / kVertexNdStride);
    const size_t firstIndex = indices->size();
    std::vector<uint32_t> copied; // source vertices
    if (remap->size() < vb.bytes.size() / kVertexNdStride)
        remap->resize(vb.bytes.size() / kVertexNdStride, kNotCopied);
    const auto clearRemap = [&]() {
        for (const uint32_t v : copied)
            (*remap)[v] = kNotCopied;
    };
    const float cardScale = sqrtf(c.world->m[0] * c.world->m[0] + c.world->m[1] * c.world->m[1] +
                                  c.world->m[2] * c.world->m[2]);
    for (uint32_t k = 0u; k < dg.primCount * 3u; ++k)
    {
        const uint32_t vi = static_cast<uint32_t>(static_cast<int32_t>(idx[dg.startIndex + k]) + dg.baseVertexIndex);
        const bool inside = (static_cast<size_t>(vi) + 1u) * kVertexNdStride <= vb.bytes.size();
        if (!inside || (*remap)[vi] == kNotCopied)
        {
            if (!inside || copied.size() >= kBatchMaxCopyVertices || firstVertex + copied.size() >= kBatchMaxVertices)
            {
                clearRemap();
                indices->resize(firstIndex);
                return false;
            }
            (*remap)[vi] = static_cast<uint16_t>(firstVertex + copied.size());
            copied.push_back(vi);
        }
        indices->push_back((*remap)[vi]);
    }
    clearRemap();
    // Only now: once a batch is full, most of what is tried does not fit any more.
    for (const uint32_t vi : copied)
    {
        uint8_t v[kVertexNdStride];
        memcpy(v, vb.bytes.data() + static_cast<size_t>(vi) * kVertexNdStride, sizeof(v));
        Vec3f p;
        memcpy(&p, v, sizeof(p));
        p = TransformPointRowMajor(p, *c.world);
        p = {p.x - origin.x, p.y - origin.y, p.z - origin.z};
        memcpy(v, &p, sizeof(p));
        RotatePackedDirection(v + 12u, *c.world);
        RotatePackedDirection(v + 16u, *c.world);
        if (dg.shaderId == kShaderIdCards) // the shader scales the card corner by the object matrix
        {
            float corner[2];
            memcpy(corner, v + 28u, sizeof(corner));
            corner[0] *= cardScale;
            corner[1] *= cardScale;
            memcpy(v + 28u, corner, sizeof(corner));
        }
        verts->insert(verts->end(), v, v + sizeof(v));
    }
    return true;
}

// Every byte of a vertex that is turned, compared and copied here counts as so many of a finished one (UploadPieces).
constexpr uint32_t kListWork = 3u;
constexpr uint32_t kCasterWork = 2u; // the same for the shadow casters: less is turned

// BuildStaticBatches between two pictures.
struct BatchWork
{
    std::unordered_map<uint64_t, std::vector<size_t>> byMaterial;
    std::vector<uint64_t> order; // deterministic
    std::vector<size_t> chosen;
    size_t next = 0, nextCopy = 0; // of `chosen`, and of the copies of that one
    std::vector<uint16_t> remap;
    std::vector<uint8_t> verts;
    size_t indexStart = 0;
    std::vector<GxmWorldSubmeshRef*> copies;
    bool begun = false;
};

// Merges small repeated groups by material (GxmWorldStaticBatch). Needs the CPU copies of the vertices. False: goes on with the next call.
bool BuildStaticBatches(Renderer* r, const std::vector<BatchCandidate>& candidates, GxmWorldRenderPack* out, BatchWork* work,
                        UploadPieces* pieces)
{
    if (candidates.empty() || g_batchKb.get() <= 0)
        return true;
    auto& byMaterial = work->byMaterial;
    auto& order = work->order;
    if (!work->begun)
    {
        out->batchOrigin = {candidates[0].world->m[12], candidates[0].world->m[13], candidates[0].world->m[14]};
        for (size_t i = 0u; i < candidates.size(); ++i)
        {
            const GxmWorldSubmeshRef& sub = out->boundSubmeshes[candidates[i].submesh];
            const uint64_t key = (static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sub.material)) << 9) |
                                 (static_cast<uint64_t>(sub.mesh.shaderId) << 1) | (sub.twoSided ? 1u : 0u);
            std::vector<size_t>& list = byMaterial[key];
            if (list.empty())
                order.push_back(key);
            list.push_back(i);
        }

        std::vector<BatchCost> costs;
        for (const uint64_t key : order)
        {
            const std::vector<size_t>& list = byMaterial[key];
            BatchCost cost;
            cost.copies = static_cast<uint32_t>(list.size());
            for (const size_t k : list)
                cost.bytes += out->boundSubmeshes[candidates[k].submesh].mesh.numVertices * kVertexNdStride;
            costs.push_back(cost);
        }

        work->chosen = ChooseBatches(costs, kBatchMinCopies, BatchBytes());
        work->begun = true;
    }

    std::vector<uint8_t>& verts = work->verts;
    std::vector<GxmWorldSubmeshRef*>& copies = work->copies;
    for (; work->next < work->chosen.size(); ++work->next, work->nextCopy = 0u)
    {
        const std::vector<size_t>& list = byMaterial[order[work->chosen[work->next]]];
        if (work->nextCopy == 0u)
        {
            verts.clear();
            copies.clear();
            work->indexStart = out->batchIndices.size();
        }
        const size_t indexStart = work->indexStart;
        for (size_t& k = work->nextCopy; k < list.size(); ++k)
        {
            if (!pieces->More())
                return false;
            const size_t before = verts.size();
            GxmWorldSubmeshRef& sub = out->boundSubmeshes[candidates[list[k]].submesh];
            const uint32_t first = static_cast<uint32_t>(out->batchIndices.size());
            if (!AppendBatchCopy(candidates[list[k]], out->batchOrigin, &verts, &out->batchIndices, &work->remap))
            {
                pieces->Spent(0u);
                continue;
            }
            pieces->Spent(static_cast<uint32_t>(verts.size() - before) * kListWork);
            sub.batchFirstIndex = first;
            sub.batchIndexCount = static_cast<uint32_t>(out->batchIndices.size()) - first;
            copies.push_back(&sub);
        }
        VertexBuffer* vb = nullptr;
        if (copies.size() >= kBatchMinCopies)
            vb = r->CreateVertexBuffer(static_cast<uint32_t>(verts.size()), BufferPoolManaged | BatchBufferFlags());
        void* dst = vb ? gxm::LockVertexBuffer(vb, 0u, 0u, 0u) : nullptr;
        if (!dst)
        {
            if (vb)
                r->DestroyVertexBuffer(vb);
            out->batchIndices.resize(indexStart);
            continue;
        }
        memcpy(dst, verts.data(), verts.size());
        gxm::UnlockVertexBuffer(vb);
        out->ownedVertexBuffers.push_back(vb);

        GxmWorldStaticBatch batch;
        batch.mesh = copies[0]->mesh;
        batch.mesh.stream0 = vb;
        batch.mesh.minVertexIndex = 0u;
        batch.mesh.numVertices = static_cast<uint32_t>(verts.size() / kVertexNdStride);
        batch.mesh.baseVertexIndex = 0;
        batch.mesh.startVertex = 0u;
        batch.mesh.stride = static_cast<uint16_t>(kVertexNdStride);
        batch.material = copies[0]->material;
        batch.twoSided = copies[0]->twoSided;
        for (size_t k = 0u; k < copies.size(); ++k)
            copies[k]->batchIndex = static_cast<int32_t>(out->batches.size());
        out->batches.push_back(static_cast<GxmWorldStaticBatch&&>(batch));
    }
    if (out->batches.empty())
        return true;
    const uint32_t most = static_cast<uint32_t>(out->batchIndices.size());
    const uint32_t ring = g_batchVideo.get() > 0 ? most * kBatchRingStart : static_cast<uint32_t>(BatchRingFull(most));
    out->batchFrameIb = r->CreateIndexBuffer(ring, BatchBufferFlags());
    out->batchRing.Reset(ring);
    if (!out->batchFrameIb)
    {
        for (size_t i = 0u; i < out->boundSubmeshes.size(); ++i)
            out->boundSubmeshes[i].batchIndex = -1;
        out->batches.clear();
        return true;
    }
    out->ownedIndexBuffers.push_back(out->batchFrameIb);
    return true;
}

static_assert(kCasterFrameSlots == 2u * (FUELGX_DISPLAY_BUFFERS + 1u), "slices per frame x frames in flight");
constexpr uint32_t kCasterMaxPartVertices = 512u;
constexpr uint32_t kCasterMaxPackVertices = 48u * 1024u;
constexpr uint32_t kCasterMaxJoinedIndices = 256u * 1024u;

struct CasterGroup
{
    const DpcMesh* mesh = nullptr;
    uint32_t groupIndex = 0;
    const EngineMaterial* material = nullptr; // null: solid
    GxmWorldCasterMesh draw;
    Vec3f center = {}, half = {}; // ComputeDrawGroupSphere
    float radius = -1.0f;
};

// Whether the alpha test of the caster shader gives the same with both: diffuse map and texture matrix.
bool SameCasterMaterial(const EngineMaterial* a, const EngineMaterial* b)
{
    if (!a || !b)
        return a == b;
    const uint8_t* pa = reinterpret_cast<const uint8_t*>(a);
    const uint8_t* pb = reinterpret_cast<const uint8_t*>(b);
    for (const uint32_t offset : {bitmap::kMatOffTextureHandle0, 0x2Cu, 0x3Cu, 0x4Cu, 0x30u, 0x40u, 0x50u}) // PackMaterial
        if (memcmp(pa + offset, pb + offset, 4u) != 0)
            return false;
    return true;
}

// The solid or the alpha tested groups of one Lod_Z part in object space.
struct CasterGeometry
{
    struct Vertex
    {
        Vec3f p;
        uint8_t normal[4];
        float uv[2];
    };
    struct ClassIndices
    {
        uint32_t classIndex = 0;
        std::vector<uint16_t> indices;
    };
    std::vector<Vertex> verts; // more than kCasterMaxPartVertices: incomplete, not for the caster buffer
    std::vector<ClassIndices> classes;
    uint32_t firstMesh = 0; // GxmWorldRenderPack::casterMeshes
    uint32_t meshCount = 0;
};

// The pieces of the groups that a run is made of; `starts`: where each group begins in the run's index buffer. A group that is not
// cut is one piece of its own.
void AddCasterPieces(const std::vector<CasterGroup>& groups, const std::vector<uint32_t>& starts, GxmWorldRenderPack* pack, GxmWorldCasterMesh* run)
{
    std::vector<std::pair<uint32_t, const CasterGroup*>> inRun;
    bool cut = false;
    for (size_t i = 0u; i < groups.size(); ++i)
    {
        const uint32_t end = run->mesh.startIndex + run->mesh.primCount * 3u;
        if (groups[i].draw.twoSided != run->twoSided || starts[i] < run->mesh.startIndex || starts[i] >= end)
            continue;
        inRun.push_back({starts[i], &groups[i]});
        cut = cut || groups[i].mesh->groups[groups[i].groupIndex].pieceCount > 0u;
    }
    if (!cut)
        return;
    std::sort(inRun.begin(), inRun.end());
    const size_t first = pack->pieces.size();
    uint32_t at = run->mesh.startIndex;
    for (const auto& part : inRun)
    {
        const DpcMesh& mesh = *part.second->mesh;
        const DpcDrawGroup& dg = mesh.groups[part.second->groupIndex];
        const Vec3f center = part.second->center, half = part.second->half;
        if (part.first != at || (dg.pieceCount == 0u && part.second->radius < 0.0f))
        {
            pack->pieces.resize(first); // drawn whole
            return;
        }
        if (dg.pieceCount > 0u)
            pack->pieces.insert(pack->pieces.end(), mesh.pieces.begin() + dg.firstPiece, mesh.pieces.begin() + dg.firstPiece + dg.pieceCount);
        else
            pack->pieces.push_back({dg.primCount, {center.x - half.x, center.y - half.y, center.z - half.z},
                                    {center.x + half.x, center.y + half.y, center.z + half.z}});
        at += dg.primCount * 3u;
    }
    run->firstPiece = static_cast<uint32_t>(first);
    run->pieceCount = static_cast<uint32_t>(pack->pieces.size() - first);
}

// One draw per cull mode for the solid groups of a part that alpha tested groups separate in the index buffer.
void JoinCasterRuns(Renderer* r, const std::vector<CasterGroup>& groups, uint32_t* joinedIndices, GxmWorldRenderPack* pack,
                    std::vector<GxmWorldCasterMesh>* runs, std::vector<uint32_t>* starts)
{
    size_t modes = 0u;
    for (const bool twoSided : {false, true})
        modes += std::any_of(runs->begin(), runs->end(), [&](const GxmWorldCasterMesh& c) { return c.twoSided == twoSided; });
    size_t total = 0u;
    for (const GxmWorldCasterMesh& c : *runs)
    {
        const EngineMesh& m = c.mesh;
        const EngineMesh& m0 = runs->front().mesh;
        if (m.stream0 != m0.stream0 || m.baseVertexIndex != m0.baseVertexIndex || m.startVertex != m0.startVertex)
            return;
        total += m.primCount * 3u;
    }
    if (runs->size() <= modes || *joinedIndices + total > kCasterMaxJoinedIndices)
        return;
    IndexBuffer* ib = r->CreateIndexBuffer(static_cast<uint32_t>(total), BufferPoolManaged | BufferWriteOnly);
    if (!ib)
        return;
    pack->ownedIndexBuffers.push_back(ib);
    uint16_t* dst = static_cast<uint16_t*>(gxm::LockIndexBuffer(ib, 0u, 0u, 0u));
    if (!dst)
        return;
    std::vector<GxmWorldCasterMesh> joined;
    uint32_t used = 0u;
    for (const bool twoSided : {false, true})
    {
        const uint32_t first = used;
        uint32_t minVertex = 0xFFFFu, endVertex = 0u;
        for (size_t i = 0u; i < groups.size(); ++i)
        {
            const CasterGroup& g = groups[i];
            if (g.draw.twoSided != twoSided)
                continue;
            (*starts)[i] = used;
            const DpcDrawGroup& dg = g.mesh->groups[g.groupIndex];
            memcpy(dst + used, g.mesh->ibs[dg.ibIndex].indices.data() + dg.startIndex, dg.primCount * 3u * sizeof(uint16_t));
            used += dg.primCount * 3u;
            minVertex = std::min<uint32_t>(minVertex, dg.minVertexIndex);
            endVertex = std::max<uint32_t>(endVertex, dg.minVertexIndex + dg.numVertices);
        }
        if (used == first)
            continue;
        GxmWorldCasterMesh cm = runs->front();
        cm.twoSided = twoSided;
        cm.mesh.indices = ib;
        cm.mesh.startIndex = first;
        cm.mesh.primCount = (used - first) / 3u;
        cm.mesh.minVertexIndex = static_cast<uint16_t>(minVertex);
        cm.mesh.numVertices = endVertex - minVertex;
        joined.push_back(cm);
    }
    gxm::UnlockIndexBuffer(ib);
    *joinedIndices += used;
    runs->swap(joined);
}

// Equal vertices of a part, compared byte by byte: kCasterMaxPartVertices and the one too many, in a table that is never full.
class CasterVertexTable
{
public:
    CasterVertexTable() { std::fill(slots_, slots_ + kSlots, kFree); }
    uint16_t Add(const CasterGeometry::Vertex& v, std::vector<CasterGeometry::Vertex>* verts)
    {
        static_assert(sizeof(v) == 24u, "no padding");
        uint32_t words[6];
        memcpy(words, &v, sizeof(words));
        uint32_t hash = 2166136261u;
        for (const uint32_t w : words)
            hash = (hash ^ w) * 16777619u, hash ^= hash >> 15;
        for (uint32_t at = hash % kSlots;; at = (at + 1u) % kSlots)
        {
            if (slots_[at] == kFree)
            {
                slots_[at] = static_cast<uint16_t>(verts->size());
                verts->push_back(v);
                return slots_[at];
            }
            if (memcmp(&(*verts)[slots_[at]], &v, sizeof(v)) == 0)
                return slots_[at];
        }
    }

private:
    static constexpr uint32_t kSlots = 2048u;
    static constexpr uint16_t kFree = 0xFFFFu;
    static_assert(kSlots > kCasterMaxPartVertices + 1u, "never full");
    uint16_t slots_[kSlots];
};

// Returns how many indices it went through.
uint32_t BuildCasterGeometry(Renderer* r, const std::vector<CasterGroup>& groups, uint32_t* joinedIndices,
                         GxmWorldRenderPack* pack, CasterGeometry* out)
{
    CasterVertexTable known;
    uint32_t seen = 0u;
    for (const CasterGroup& g : groups)
    {
        uint32_t ci = 0u;
        while (ci < pack->casterClasses.size() && (!SameCasterMaterial(pack->casterClasses[ci].material, g.material) ||
                                                   pack->casterClasses[ci].twoSided != g.draw.twoSided))
            ++ci;
        if (ci == pack->casterClasses.size())
        {
            GxmWorldCasterClass cls;
            cls.material = g.material;
            cls.twoSided = g.draw.twoSided;
            pack->casterClasses.push_back(cls);
        }
        size_t slot = 0u;
        while (slot < out->classes.size() && out->classes[slot].classIndex != ci)
            ++slot;
        if (slot == out->classes.size())
        {
            out->classes.push_back(CasterGeometry::ClassIndices());
            out->classes.back().classIndex = ci;
        }

        if (out->verts.size() > kCasterMaxPartVertices)
            continue; // too many already: only its class counts
        const DpcDrawGroup& dg = g.mesh->groups[g.groupIndex];
        const DpcVertexStream& vb = g.mesh->vbs[dg.vbIndex];
        const std::vector<uint16_t>& idx = g.mesh->ibs[dg.ibIndex].indices;
        for (uint32_t k = 0u; k < dg.primCount * 3u; ++k)
        {
            const size_t vi = static_cast<size_t>(static_cast<int64_t>(idx[dg.startIndex + k]) + dg.baseVertexIndex);
            const uint8_t* src = vb.bytes.data() + vi * kVertexNdStride;
            CasterGeometry::Vertex v = {};
            memcpy(&v.p, src, sizeof(v.p));
            memcpy(v.normal, src + 16u, sizeof(v.normal));
            if (g.material) // seams of the texture do not matter to a solid caster
                memcpy(v.uv, src + 20u, sizeof(v.uv));
            const uint16_t index = known.Add(v, &out->verts);
            ++seen;
            if (out->verts.size() > kCasterMaxPartVertices)
                break;
            out->classes[slot].indices.push_back(index);
        }
    }
    if (groups.empty() || groups[0].material)
        return seen;

    std::vector<GxmWorldCasterMesh> runs;
    std::vector<uint32_t> starts;
    for (const CasterGroup& g : groups)
    {
        runs.push_back(g.draw);
        starts.push_back(g.draw.mesh.startIndex);
    }
    MergeCasterRuns(&runs);
    if (out->verts.size() > kCasterMaxPartVertices)
        JoinCasterRuns(r, groups, joinedIndices, pack, &runs, &starts);
    if (std::all_of(groups.begin(), groups.end(), [&](const CasterGroup& g) { return g.draw.mesh.indices == groups[0].draw.mesh.indices; }))
        for (GxmWorldCasterMesh& run : runs)
            AddCasterPieces(groups, starts, pack, &run);
    out->firstMesh = static_cast<uint32_t>(pack->casterMeshes.size());
    out->meshCount = static_cast<uint32_t>(runs.size());
    pack->casterMeshes.insert(pack->casterMeshes.end(), runs.begin(), runs.end());
    return seen;
}

struct CasterCandidate
{
    size_t instance = 0;
    size_t part = 0;
    uint32_t span = 0; // GxmWorldLodPart::casterSpan
    const CasterGeometry* geometry = nullptr;
};

// BuildCasterBuffer between two pictures.
struct CasterWork
{
    size_t count = 0, vertexCount = 0, next = 0, written = 0; // vertices
    std::unordered_map<size_t, std::unordered_map<size_t, uint32_t>> instanceParts; // one part is drawn at a time
    VertexBuffer* vb = nullptr; // filled in place: 1.7 MiB at the most
    bool chosen = false, begun = false;
};

// Fills the caster buffer, small parts first: they save the most draws per byte. False: goes on with the next call.
bool BuildCasterBuffer(Renderer* r, std::vector<CasterCandidate>& candidates, GxmWorldRenderPack* out, CasterWork* work,
                       UploadPieces* pieces)
{
    size_t& count = work->count;
    size_t& vertexCount = work->vertexCount;
    auto& instanceParts = work->instanceParts;
    if (!work->chosen)
    {
        std::stable_sort(candidates.begin(), candidates.end(), [](const CasterCandidate& a, const CasterCandidate& b) {
            return a.geometry->verts.size() < b.geometry->verts.size();
        });
        while (count < candidates.size() && vertexCount + candidates[count].geometry->verts.size() <= kCasterMaxPackVertices)
            vertexCount += candidates[count++].geometry->verts.size();
        if (count == 0u)
            return true;
        if (out->batches.empty())
            out->batchOrigin = out->instances[candidates[0].instance].pivot;
        work->chosen = true;
    }
    const auto giveUp = [&] {
        for (size_t c = 0u; c < count; ++c)
            out->instances[candidates[c].instance].parts[candidates[c].part].casterSpan[candidates[c].span].count = 0u;
        return true;
    };
    const uint32_t vertexBytes = static_cast<uint32_t>(vertexCount * kVertexNdStride);
    if (!work->begun)
    {
        if (!pieces->Whole() && gxm::BlockIsComing(vertexBytes))
            return false;
        if (!pieces->Alone())
            return false;
        work->vb = r->CreateVertexBuffer(vertexBytes, BufferPoolManaged | BufferWriteOnly);
        if (!work->vb)
            return giveUp();
        out->ownedVertexBuffers.push_back(work->vb);
        work->begun = true;
    }
    VertexBuffer* const vb = work->vb;
    uint8_t* const verts = work->next < count ? static_cast<uint8_t*>(gxm::LockVertexBuffer(vb, 0u, 0u, gxm::kLockNoOverwrite)) : nullptr;
    if (!verts && work->next < count)
        return giveUp();
    gxm::UnlockVertexBuffer(vb); // nobody draws with it yet

    for (; work->next < count; ++work->next)
    {
        if (!pieces->More())
            return false;
        const size_t c = work->next;
        const CasterGeometry& g = *candidates[c].geometry;
        const Mat4& world = out->instances[candidates[c].instance].worldMatrix;
        const uint32_t firstVertex = static_cast<uint32_t>(work->written);
        for (const CasterGeometry::Vertex& src : g.verts)
        {
            uint8_t v[kVertexNdStride] = {};
            Vec3f p = TransformPointRowMajor(src.p, world);
            p = {p.x - out->batchOrigin.x, p.y - out->batchOrigin.y, p.z - out->batchOrigin.z};
            memcpy(v, &p, sizeof(p));
            memcpy(v + 16u, src.normal, sizeof(src.normal));
            RotatePackedDirection(v + 16u, world);
            memcpy(v + 20u, src.uv, sizeof(src.uv));
            memcpy(verts + work->written++ * kVertexNdStride, v, sizeof(v));
        }
        GxmWorldLodPart::CasterSpan& span =
            out->instances[candidates[c].instance].parts[candidates[c].part].casterSpan[candidates[c].span];
        span.first = static_cast<uint32_t>(out->casterRanges.size());
        span.count = static_cast<uint32_t>(g.classes.size());
        uint32_t partIndices = 0u;
        for (const CasterGeometry::ClassIndices& cls : g.classes)
        {
            GxmWorldCasterRange range;
            range.classIndex = cls.classIndex;
            range.firstIndex = static_cast<uint32_t>(out->casterIndices.size());
            range.indexCount = static_cast<uint32_t>(cls.indices.size());
            Vec3f lo = {1e30f, 1e30f, 1e30f}, hi = {-1e30f, -1e30f, -1e30f};
            for (const uint16_t i : cls.indices)
            {
                out->casterIndices.push_back(static_cast<uint16_t>(firstVertex + i));
                const Vec3f p = TransformPointRowMajor(g.verts[i].p, world);
                lo = {fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z)};
                hi = {fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z)};
            }
            range.center = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
            range.half = {0.5f * (hi.x - lo.x), 0.5f * (hi.y - lo.y), 0.5f * (hi.z - lo.z)};
            partIndices += range.indexCount;
            out->casterRanges.push_back(range);
        }
        instanceParts[candidates[c].instance][candidates[c].part] += partIndices;
        pieces->Spent((static_cast<uint32_t>(g.verts.size() * kVertexNdStride) + partIndices * 2u) * kCasterWork);
    }
    uint32_t slotIndices = 0u;
    for (const auto& parts : instanceParts)
    {
        uint32_t most = 0u;
        for (const auto& part : parts.second)
            most = std::max(most, part.second);
        slotIndices += most;
    }
    if (!pieces->Whole() && gxm::BlockIsComing(slotIndices * kCasterFrameSlots * 2u))
        return false;
    if (!pieces->Alone())
        return false;
    out->casterSlotIndices = slotIndices;
    IndexBuffer* const ib = r->CreateIndexBuffer(slotIndices * kCasterFrameSlots, BufferWriteOnly);
    if (!ib)
        return giveUp();
    out->ownedIndexBuffers.push_back(ib);
    out->casterMesh.stream0 = vb;
    out->casterMesh.indices = ib;
    out->casterMesh.primType = PrimitiveTriangleList;
    out->casterMesh.numVertices = static_cast<uint32_t>(vertexCount);
    out->casterMesh.stride = static_cast<uint16_t>(kVertexNdStride);
    out->casterFrameMesh.resize(kCasterFrameSlots * out->casterClasses.size());
    return true;
}

void SetInstanceDrawRules(const WorldNode& n, GxmWorldInstance* inst)
{
    inst->pivot = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
    inst->nodeScale = n.worldScale;
    inst->alpha = n.color.w;
    inst->shownInRace = n.shownAtGate < 0 ? n.shownInRace : kNodeNeverShown; // USA1.DPC has all popping checkpoints
    inst->farVisible = (n.flags & kNodeFarVisible) != 0u;
}

// `drawn`: for the picture itself, where a part that keeps its look takes room.
uint32_t InstancePart(const GxmWorldInstance& inst, float pivotDist, const WorldCullView& view, bool drawn)
{
    const int previous = (view.lodHistory && !view.resetLodHistory) ? inst.currentPart : -1;
    const uint32_t count = static_cast<uint32_t>(inst.parts.size());
    const uint32_t part = SelectPart(view, pivotDist, Distance(inst.worldCenter, view.eye) - inst.worldRadius, inst.worldRadius / fmaxf(inst.nodeScale, 1.0e-3f),
                                     inst.range.lodDistance, inst.nodeScale, count, previous);
    const auto look = [&inst](uint32_t k) -> const PartLook& { return inst.parts[k].look; };
    const auto visible = [] { return true; }; // the others are left out before
    return KeepLook(view, pivotDist, inst.range.lodDistance, inst.nodeScale, count, previous, part, look, &inst.keptLook,
                    drawn ? &visible : nullptr);
}

// The part to draw for `inst`, or -1. A wanted part that is not loaded is replaced by a loaded one, as
// LodData_Z slot 21 (0x00883C80) does; coarser parts are tried first.
int PickInstancePart(const GxmWorldInstance& inst, float pivotDist, const WorldCullView& view)
{
    const int count = static_cast<int>(inst.parts.size());
    const int wanted = static_cast<int>(InstancePart(inst, pivotDist, view, true));
    if (view.lodHistory)
        inst.currentPart = static_cast<int16_t>(wanted);
    for (int i = wanted; i < count; ++i)
        if (inst.parts[static_cast<size_t>(i)].submeshCount > 0u)
            return i;
    for (int i = wanted - 1; i >= 0; --i)
        if (inst.parts[static_cast<size_t>(i)].submeshCount > 0u)
            return i;
    return -1;
}

} // namespace

uint32_t FixupUploadedSceneMaterialAnims(const WorldScene& ws, GxmUploadedScene* gpuScene)
{
    if (!gpuScene)
        return 0u;
    uint32_t fixed = 0u;
    for (size_t i = 0u; i < gpuScene->submeshes.size(); ++i)
    {
        GxmDrawSubmesh& sub = gpuScene->submeshes[i];
        if (sub.material || sub.materialLinkId == 0u)
            continue;
        const uint32_t resolvedId = ws.ResolveMaterialLinkId(sub.materialLinkId);
        if (const EngineMaterial* mat = LookupUploadedMaterial(ws, *gpuScene, sub.materialLinkId))
        {
            sub.material = mat;
            sub.materialLinkId = resolvedId;
            ++fixed;
        }
    }
    return fixed;
}

static float CullRadius(const GxmWorldInstance& inst) { return inst.worldRadius > 0.0f ? inst.worldRadius : 1.0f; }

// Lists the great instances. Without `wallcull` only their walls stay in memory.
static void KeepWalls(GxmWorldRenderPack* pack)
{
    std::vector<OccluderTriangle> kept;
    std::unordered_map<uint32_t, uint32_t> newFirst;
    const float keptRadius = GreatWallKeptRadius();
    for (uint32_t i = 0u; i < pack->instances.size(); ++i)
    {
        GxmWorldInstance& inst = pack->instances[i];
        const bool great = LandHideOn() && inst.walls && inst.worldRadius >= keptRadius;
        if (great)
            pack->greatInstances.push_back(i);
        if (WallCullOn())
            continue;
        inst.walls = great;
        for (GxmWorldLodPart& part : inst.parts)
        {
            if (!great || part.wallCount == 0u)
            {
                part.firstWall = part.wallCount = 0u;
                continue;
            }
            const auto known = newFirst.emplace(part.firstWall, static_cast<uint32_t>(kept.size()));
            if (known.second)
                kept.insert(kept.end(), pack->walls.begin() + part.firstWall, pack->walls.begin() + part.firstWall + part.wallCount);
            part.firstWall = known.first->second;
        }
    }
    if (!WallCullOn())
        pack->walls = std::vector<OccluderTriangle>(kept.begin(), kept.end());
}

bool BuildGxmWorldRenderPack(Renderer* r, const WorldScene& ws, const DpcScene& geomScene,
                             GxmUploadedScene* gpuScene, GxmWorldRenderPack* out)
{
    if (!gpuScene)
        return false;
    FixupUploadedSceneMaterialAnims(ws, gpuScene);
    return BuildGxmWorldRenderPack(r, ws, geomScene, static_cast<const GxmUploadedScene&>(*gpuScene), out);
}

// What the parts of a node count as in UploadPieces.
constexpr uint32_t kNodeBeginWork = 16u * 1024u, kNodeWork = 2048u, kCasterIndexWork = 32u, kWallWork = 128u;

// What the steps of WorldPackWork hand on. It points into the scenes.
struct WorldPackWork::State
{
    struct WallSource
    {
        size_t part;
        const DpcMesh* mesh;
        uint32_t group;
    };
    // The same for every copy of an uploaded group.
    struct GroupFacts
    {
        bool known = false, solidCaster = false, noCaster = false, alphaCaster = false;
        float localRadius = -1.0f;
        Vec3f localCenter = {0.0f, 0.0f, 0.0f};
        Vec3f localHalf = {0.0f, 0.0f, 0.0f};
        uint32_t firstPiece = 0u, pieceCount = 0u;
    };
    // Between two calls of Nodes
    bool nodesBegun = false;
    size_t nextNode = 0u;
    std::unordered_map<uint32_t, uint32_t> rotShapeSetIndex; // objectLinkId -> index in out->rotShapeSets
    std::unordered_map<uint32_t, std::vector<size_t>> submeshesByGeomLink;
    uint32_t joinedIndices = 0u;
    std::unordered_map<uint32_t, bool> solidMaps;                          // by Bitmap_Z
    std::unordered_map<uint32_t, std::pair<uint32_t, uint32_t>> partWalls; // by Lod_Z part: first and count
    std::vector<GroupFacts> groupFacts;

    enum class Step { Nodes, Batches, Casters, Done } step = Step::Nodes;
    std::vector<BatchCandidate> batchCandidates;
    std::unordered_map<uint64_t, CasterGeometry> casterGeometry; // by Lod_Z part and span
    std::vector<CasterCandidate> casterCandidates;
    BatchWork batches;
    CasterWork casters;
    bool Nodes(Renderer* r, const WorldScene& ws, const DpcScene& geomScene, const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out,
               const RotShapeSource* external, UploadPieces* pieces, const DrawGroupMeasures* measures);
    void BeginNodes(Renderer* r, const WorldScene& ws, const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out);
};

WorldPackWork::WorldPackWork() = default;
WorldPackWork::~WorldPackWork() = default;

bool WorldPackWork::Go(Renderer* r, const WorldScene& ws, const DpcScene& geomScene, const GxmUploadedScene& gpuScene,
                       GxmWorldRenderPack* out, const RotShapeSource* external, UploadPieces* pieces, const DrawGroupMeasures* measures)
{
    using Step = State::Step;
    if (!state_)
        state_.reset(new State());
    State& s = *state_;
    if (s.step == Step::Nodes)
    {
        if (!s.Nodes(r, ws, geomScene, gpuScene, out, external, pieces, measures))
            return false;
        KeepWalls(out);
        out->searchSpheres.reserve(out->instances.size());
        for (const GxmWorldInstance& inst : out->instances)
            out->searchSpheres.push_back({inst.worldCenter, CullRadius(inst), inst.nodeLinkId});
        s.step = Step::Batches;
    }
    if (s.step == Step::Batches)
    {
        if (!BuildStaticBatches(r, s.batchCandidates, out, &s.batches, pieces))
            return false;
        s.step = Step::Casters;
    }
    if (s.step == Step::Casters)
    {
        if (!BuildCasterBuffer(r, s.casterCandidates, out, &s.casters, pieces))
            return false;
        for (GxmWorldInstance& inst : out->instances)
            for (GxmWorldLodPart& part : inst.parts)
            {
                part.casterCoversAll = true;
                for (uint32_t i = 0u; i < part.submeshCount; ++i)
                {
                    const GxmWorldSubmeshRef& sub = out->boundSubmeshes[part.firstSubmesh + i];
                    part.casterCoversAll &= sub.noCaster || sub.solidCaster || (sub.alphaCaster && part.casterSpan[1].count > 0u);
                }
            }
        if (!out->pieces.empty())
            out->pieceMesh.resize(kBatchFrameSlots * kPieceMeshes);
        out->pieces.shrink_to_fit();
        s.step = Step::Done;
    }
    return true;
}

bool BuildGxmWorldRenderPack(Renderer* r, const WorldScene& ws, const DpcScene& geomScene,
                             const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out,
                             const RotShapeSource* external)
{
    if (!r || !out)
        return false;
    UploadPieces whole(UploadPieces::kWhole);
    WorldPackWork().Go(r, ws, geomScene, gpuScene, out, external, &whole);
    return out->hasSkybox || !out->instances.empty() || !out->rotShapeInstances.empty();
}

void MeasureDrawGroups(const DpcScene& scene, DrawGroupMeasures* out)
{
    out->first.clear();
    out->groups.clear();
    for (const DpcMesh& mesh : scene.meshes)
    {
        out->first.push_back(static_cast<uint32_t>(out->groups.size()));
        for (uint32_t i = 0u; i < mesh.groups.size(); ++i)
            out->groups.push_back(MeasureDrawGroup(mesh, i));
    }
}

void WorldPackWork::State::BeginNodes(Renderer* r, const WorldScene& ws, const GxmUploadedScene& gpuScene, GxmWorldRenderPack* out)
{
    ReleaseGxmWorldRenderPack(r, out);
    *out = GxmWorldRenderPack();

    InitSyntheticFallbackMaterial(out->fallbackWorldMaterial, 0.78f, 0.78f, 0.78f, 0.0f, 0.0f, 0.0f);
    InitSyntheticFallbackMaterial(out->fallbackSkyboxMaterial, 0.50f, 0.68f, 0.90f, 0.0f, 0.0f, 0.0f);
    const EngineMaterial* defaultSkyMat   = reinterpret_cast<const EngineMaterial*>(out->fallbackSkyboxMaterial);

    ResolveActiveSunAndFog(ws, &out->lighting);

    // 1. Upload Warp_Z skybox VB/IB in VertexND_Z format (shaderId = 0, stride = 36).
    const WorldWarp* activeWarp = nullptr;
    for (size_t wi = 0u; wi < ws.worlds.size() && !activeWarp; ++wi)
    {
        if (ws.worlds[wi].warpLinkId != 0u)
            activeWarp = ws.FindWarp(ws.worlds[wi].warpLinkId);
    }
    if (!activeWarp && !ws.warps.empty())
        activeWarp = &ws.warps[0];

    if (activeWarp && (activeWarp->flags & 0x80u) == 0u)
    {
        // Tessellate each Warp_Z face into a 4x4 grid with smooth radial inward normals vNrm = Normalize(-pos)
        // so vertex Gouraud sky lighting produces a continuous zenith-to-horizon + solar gradient without seams.
        constexpr uint32_t kSkySubdiv = 4u;
        constexpr uint32_t kVertsPerFace = (kSkySubdiv + 1u) * (kSkySubdiv + 1u); // 25
        constexpr uint32_t kIdxPerFace   = kSkySubdiv * kSkySubdiv * 6u;          // 96
        uint8_t skyVerts[6u * kVertsPerFace * kVertexNdStride];
        uint16_t skyIdx[6u * kIdxPerFace];

        for (int f = 0; f < 6; ++f)
        {
            const WorldWarpFace& face = activeWarp->faces[f];
            // Warp_Z quad corners are in triangle-strip order (0=TL/00, 1=TR/10, 2=BL/01, 3=BR/11).
            const uint32_t vBase = static_cast<uint32_t>(f) * kVertsPerFace;
            const uint32_t iBase = static_cast<uint32_t>(f) * kIdxPerFace;

            for (uint32_t iy = 0u; iy <= kSkySubdiv; ++iy)
            {
                const float ty = static_cast<float>(iy) / static_cast<float>(kSkySubdiv);
                for (uint32_t ix = 0u; ix <= kSkySubdiv; ++ix)
                {
                    const float tx = static_cast<float>(ix) / static_cast<float>(kSkySubdiv);
                    const float w00 = (1.0f - tx) * (1.0f - ty);
                    const float w10 = tx * (1.0f - ty);
                    const float w01 = (1.0f - tx) * ty;
                    const float w11 = tx * ty;

                    const Vec3f pos = {
                        w00 * face.positions[0].x + w10 * face.positions[1].x + w01 * face.positions[2].x + w11 * face.positions[3].x,
                        w00 * face.positions[0].y + w10 * face.positions[1].y + w01 * face.positions[2].y + w11 * face.positions[3].y,
                        w00 * face.positions[0].z + w10 * face.positions[1].z + w01 * face.positions[2].z + w11 * face.positions[3].z,
                    };
                    const float u = w00 * face.uvs[0].x + w10 * face.uvs[1].x + w01 * face.uvs[2].x + w11 * face.uvs[3].x;
                    const float v = w00 * face.uvs[0].y + w10 * face.uvs[1].y + w01 * face.uvs[2].y + w11 * face.uvs[3].y;
                    const Vec3f inwardNrm = NormalizeVec3Or({-pos.x, -pos.y, -pos.z}, {0.0f, -1.0f, 0.0f});

                    const uint32_t vi = vBase + iy * (kSkySubdiv + 1u) + ix;
                    PackWorldVertexND(skyVerts + static_cast<size_t>(vi) * kVertexNdStride, pos, inwardNrm, u, v);
                }
            }

            uint32_t ii = iBase;
            for (uint32_t iy = 0u; iy < kSkySubdiv; ++iy)
            {
                for (uint32_t ix = 0u; ix < kSkySubdiv; ++ix)
                {
                    const uint16_t a = static_cast<uint16_t>(vBase + iy * (kSkySubdiv + 1u) + ix);
                    const uint16_t b = static_cast<uint16_t>(a + 1u);
                    const uint16_t c = static_cast<uint16_t>(a + (kSkySubdiv + 1u));
                    const uint16_t d = static_cast<uint16_t>(c + 1u);
                    skyIdx[ii++] = a;
                    skyIdx[ii++] = b;
                    skyIdx[ii++] = c;
                    skyIdx[ii++] = c;
                    skyIdx[ii++] = b;
                    skyIdx[ii++] = d;
                }
            }
        }

        VertexBuffer* vb = r->CreateVertexBuffer(sizeof(skyVerts), BufferPoolManaged | BufferWriteOnly);
        IndexBuffer* ib  = r->CreateIndexBuffer(6u * kIdxPerFace, BufferPoolManaged | BufferWriteOnly);
        if (vb && ib)
        {
            out->ownedVertexBuffers.push_back(vb);
            out->ownedIndexBuffers.push_back(ib);
            void* vdst = gxm::LockVertexBuffer(vb, 0u, 0u, 0u);
            void* idst = gxm::LockIndexBuffer(ib, 0u, 0u, 0u);
            if (vdst && idst)
            {
                memcpy(vdst, skyVerts, sizeof(skyVerts));
                memcpy(idst, skyIdx, sizeof(skyIdx));
                gxm::UnlockVertexBuffer(vb);
                gxm::UnlockIndexBuffer(ib);

                out->hasSkybox = true;
                out->skyboxWarpLinkId = activeWarp->linkId;
                out->skyboxRadius = (IsFiniteFloat(activeWarp->radius) && activeWarp->radius > 1.0f)
                                        ? activeWarp->radius
                                        : 50.0f;
                out->skyboxVb = vb;
                out->skyboxIb = ib;

                for (int f = 0; f < 6; ++f)
                {
                    GxmWorldSkyboxFace& sf = out->skyboxFaces[f];
                    sf.mesh = EngineMesh();
                    sf.mesh.stream0 = vb;
                    sf.mesh.indices = ib;
                    sf.mesh.reserved0C = 0u;
                    sf.mesh.primType = PrimitiveTriangleList;
                    sf.mesh.shaderId = 0u;
                    sf.mesh.minVertexIndex = static_cast<uint16_t>(static_cast<uint32_t>(f) * kVertsPerFace);
                    sf.mesh.numVertices = 6u * kVertsPerFace;
                    sf.mesh.startIndex = static_cast<uint32_t>(f) * kIdxPerFace;
                    sf.mesh.primCount = kSkySubdiv * kSkySubdiv * 2u;
                    sf.mesh.stride = static_cast<uint16_t>(kVertexNdStride);
                    sf.materialLinkId = ws.ResolveMaterialLinkId(activeWarp->faceMaterialLinkIds[f]);
                    sf.material = LookupUploadedMaterial(ws, gpuScene, activeWarp->faceMaterialLinkIds[f]);
                    if (!sf.material)
                        sf.material = defaultSkyMat;
                    sf.enabled = ((activeWarp->flags & (1u << f)) == 0u);
                }
            }
            else
            {
                if (vdst) gxm::UnlockVertexBuffer(vb);
                if (idst) gxm::UnlockIndexBuffer(ib);
            }
        }
        else
        {
            if (vb) r->DestroyVertexBuffer(vb);
            if (ib) r->DestroyIndexBuffer(ib);
        }
    }

    // 2. Index uploaded submeshes by their source Mesh_Z / Surface_Z linkId.
    for (size_t si = 0u; si < gpuScene.submeshes.size(); ++si)
    {
        const uint32_t gid = gpuScene.submeshes[si].meshLinkId;
        if (gid != 0u)
            submeshesByGeomLink[gid].push_back(si);
    }
    groupFacts.resize(gpuScene.submeshes.size());
}

// All but the two buffers for many copies at once. A node is the smallest piece; false: goes on with the next call.
bool WorldPackWork::State::Nodes(Renderer* r, const WorldScene& ws, const DpcScene& geomScene, const GxmUploadedScene& gpuScene,
                                 GxmWorldRenderPack* out, const RotShapeSource* external, UploadPieces* pieces, const DrawGroupMeasures* measures)
{
    if (!pieces->More())
        return false;
    if (!nodesBegun)
    {
        BeginNodes(r, ws, gpuScene, out);
        nodesBegun = true;
        pieces->Spent(kNodeBeginWork);
    }
    const EngineMaterial* defaultWorldMat = reinterpret_cast<const EngineMaterial*>(out->fallbackWorldMaterial);
    if (measures && measures->first.size() != geomScene.meshes.size())
        measures = nullptr;

    // 3. RotShape_Z billboard sets are built on first use by a node (below).
    auto findRotShapeSet = [&](uint32_t objectLinkId) -> int32_t {
        const auto built = rotShapeSetIndex.find(objectLinkId);
        if (built != rotShapeSetIndex.end())
            return static_cast<int32_t>(built->second);

        const WorldRotShape* rs = ws.FindRotShape(objectLinkId);
        const bool isExternal = !rs;
        if (!rs && external && external->shapes)
        {
            const auto it = external->shapes->find(objectLinkId);
            if (it != external->shapes->end())
                rs = &it->second;
        }
        if (!rs)
            return -1;

        std::vector<const EngineMaterial*> materials;
        materials.reserve(rs->materialLinkIds.size());
        for (const uint32_t link : rs->materialLinkIds)
        {
            const EngineMaterial* mat = isExternal ? nullptr : LookupUploadedMaterial(ws, gpuScene, link);
            if (!mat && external && external->material)
                mat = external->material(external->context, link);
            materials.push_back(mat);
        }
        RetailRotShapeSet set;
        if (!BuildRetailRotShapeSet(r, *rs, materials, &set))
            return -1;
        const uint32_t index = static_cast<uint32_t>(out->rotShapeSets.size());
        out->rotShapeSets.push_back(static_cast<RetailRotShapeSet&&>(set));
        rotShapeSetIndex.emplace(objectLinkId, index);
        return static_cast<int32_t>(index);
    };

    // 4. Pre-bind every drawable Node_Z to Lod_Z -> Skin_Z/Mesh_Z/Surface_Z, direct Mesh_Z/Surface_Z, or RotShape_Z.
    std::vector<uint32_t> targetGeomIds;
    std::vector<uint32_t> singlePart;
    std::vector<WallSource> wallSources; // of the instance: what its walls may be picked from
    const int holeLimit = static_cast<int>(gCasterHoles.get());
    auto classifyCaster = [&](GxmWorldSubmeshRef* ref, const GxmDrawSubmesh& src, bool castable) {
        if (holeLimit > 0 && !ref->usesSkinning)
        {
            const DpcMaterial* cut = geomScene.FindMaterial(ws.ResolveMaterialLinkId(src.materialLinkId));
            const DpcBitmap* bitmap = cut && cut->textureLinkIds[0] ? geomScene.FindBitmap(cut->textureLinkIds[0]) : nullptr;
            ref->noCaster = bitmap && BitmapEmptyPercent(*bitmap) >= holeLimit;
            if (ref->noCaster)
                return;
        }
        if (!castable || src.isSurface || ref->usesSkinning || ref->mesh.shaderId != 0u || ref->mesh.extraStreams ||
            ref->mesh.primType != PrimitiveTriangleList || (ref->materialFlags & 0x1000u) != 0u) // additive: casts nothing
            return;
        const DpcMaterial* mat = geomScene.FindMaterial(ws.ResolveMaterialLinkId(src.materialLinkId));
        const uint32_t map = mat ? mat->textureLinkIds[0] : 0u;
        const auto known = solidMaps.emplace(map, false);
        if (known.second)
        {
            const DpcBitmap* bitmap = map ? geomScene.FindBitmap(map) : nullptr;
            known.first->second = bitmap && BitmapIsSolid(*bitmap);
        }
        ref->solidCaster = known.first->second;
        ref->alphaCaster = !ref->solidCaster;
    };
    for (; nextNode < ws.nodes.size(); ++nextNode)
    {
        const size_t ni = nextNode;
        const WorldNode& n = ws.nodes[ni];
        if (n.objectLinkId == 0u)
            continue;
        if (!pieces->More())
            return false;
        uint32_t work = kNodeWork;

        const int32_t rotShapeSet = findRotShapeSet(n.objectLinkId);
        if (rotShapeSet >= 0)
        {
            const RetailRotShapeSet& set = out->rotShapeSets[static_cast<size_t>(rotShapeSet)];
            GxmWorldRotShapeInstance inst;
            inst.nodeIndex = static_cast<uint32_t>(ni);
            inst.setIndex = static_cast<uint32_t>(rotShapeSet);
            inst.worldMatrix = n.worldMatrix;
            inst.pivot = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
            inst.nodeScale = n.worldScale;
            inst.alpha = n.color.w;
            inst.farVisible = (n.flags & kNodeFarVisible) != 0u;
            inst.worldCenter = TransformPointRowMajor(set.localCenter, n.worldMatrix);
            inst.worldRadius = set.localRadius * MaxAxisScaleRowMajor(n.worldMatrix);
            out->rotShapeInstances.push_back(inst);
            pieces->Spent(work);
            continue;
        }

        // The parts of a Lod_Z, in order; any other object is its own single part.
        singlePart.assign(1u, n.objectLinkId);
        const std::vector<uint32_t>* partIds = &singlePart;
        GxmWorldInstance inst;
        SetInstanceDrawRules(n, &inst);
        if (const DpcLod* lod = geomScene.FindLod(n.objectLinkId))
        {
            partIds = &lod->partLinkIds;
            inst.fadeDistance = lod->header.fadeDistance;
            inst.range = lod->drawRange;
        }
        else
        {
            for (size_t li = 0u; li < ws.lodLinks.size(); ++li)
            {
                if (ws.lodLinks[li].linkId == n.objectLinkId)
                {
                    partIds = &ws.lodLinks[li].partLinkIds;
                    inst.fadeDistance = ws.lodLinks[li].header.fadeDistance;
                    inst.range = ws.lodLinks[li].drawRange;
                    break;
                }
            }
        }

        if (external && external->skinRigs)
        {
            const auto it = external->skinRigs->find(n.objectLinkId);
            inst.skinRig = (it != external->skinRigs->end()) ? &it->second : nullptr;
        }

        Vec3f localMin = {0.0f, 0.0f, 0.0f};
        Vec3f localMax = {0.0f, 0.0f, 0.0f};
        bool hasLocalBounds = false;
        uint32_t totalSubmeshes = 0u;
        wallSources.clear();
        const size_t firstNodeSubmesh = out->boundSubmeshes.size();
        const bool mirrored = Determinant3(n.worldMatrix) <= 0.0f;

        for (size_t pi = 0u; pi < partIds->size(); ++pi)
        {
            const uint32_t partId = (*partIds)[pi];
            targetGeomIds.clear();
            if (const DpcSkin* sk = (partId != 0u) ? geomScene.FindSkin(partId) : nullptr)
                targetGeomIds = sk->meshLinkIds;
            else if (partId != 0u)
                targetGeomIds.push_back(partId);

            GxmWorldLodPart part;
            part.firstSubmesh = static_cast<uint32_t>(out->boundSubmeshes.size());
            uint32_t triangles = 0u;
            PartLookSum look;
            std::vector<CasterGroup> casterGroups[2];
            const bool newWalls = (WallCullOn() || LandHideOn()) && !inst.skinRig && partWalls.count(partId) == 0u;
            for (size_t gi = 0u; gi < targetGeomIds.size(); ++gi)
            {
                const uint32_t gid = targetGeomIds[gi];
                const auto smIt = submeshesByGeomLink.find(gid);
                if (smIt == submeshesByGeomLink.end())
                    continue;

                ComputeLocalObjectSphere(geomScene, gid, &localMin, &localMax, &hasLocalBounds);
                const DpcMesh* srcMesh = geomScene.FindMesh(gid);
                if (srcMesh)
                {
                    part.fadeDistance = srcMesh->header.fadeDistance;
                    part.range = srcMesh->drawRange;
                }

                const std::vector<size_t>& subList = smIt->second;
                for (size_t k = 0u; k < subList.size(); ++k)
                {
                    const GxmDrawSubmesh& srcSub = gpuScene.submeshes[subList[k]];
                    const EngineMaterial* mat = srcSub.material;
                    if (!mat && srcSub.materialLinkId != 0u)
                        mat = LookupUploadedMaterial(ws, gpuScene, srcSub.materialLinkId);
                    if (!mat)
                        mat = defaultWorldMat;

                    GxmWorldSubmeshRef ref;
                    ref.mesh = srcSub.mesh;
                    ref.groupIndex = srcSub.groupIndex;
                    ref.material = mat;
                    ReadEngineMaterialProps(mat, &ref.materialFlags, &ref.opacity);
                    if (!MaterialIsDrawn(ref.materialFlags))
                        continue;
                    ref.usesSkinning = srcSub.usesSkinning;
                    ref.meshLinkId = gid;
                    ref.skinPalette = inst.skinRig ? inst.skinRig->FindPalette(gid, srcSub.groupIndex) : nullptr;
                    ref.isTranslucent = ((ref.materialFlags & 0x3020u) != 0u) || (ref.opacity < 0.999f);
                    ref.twoSided = srcSub.isSurface || MaterialDrawsTwoSided(ref.materialFlags);
                    GroupFacts& facts = groupFacts[subList[k]];
                    if (!facts.known)
                    {
                        DrawGroupMeasure measured;
                        if (srcMesh && !srcSub.isSurface && !srcSub.usesSkinning)
                            measured = measures ? measures->groups[measures->first[static_cast<size_t>(srcMesh - geomScene.meshes.data())] + srcSub.groupIndex]
                                                : MeasureDrawGroup(*srcMesh, srcSub.groupIndex);
                        ref.localCenter = measured.center;
                        ref.localRadius = measured.radius;
                        ref.localHalf = measured.half;
                        classifyCaster(&ref, srcSub, measured.castable);
                        facts = {true, ref.solidCaster, ref.noCaster, ref.alphaCaster, ref.localRadius, ref.localCenter, ref.localHalf, 0u, 0u};
                        const DpcDrawGroup* dg = srcMesh && !srcSub.isSurface ? &srcMesh->groups[srcSub.groupIndex] : nullptr;
                        if (dg && dg->pieceCount > 0u && !srcSub.usesSkinning && !ref.isTranslucent)
                        {
                            facts.firstPiece = static_cast<uint32_t>(out->pieces.size());
                            facts.pieceCount = dg->pieceCount;
                            out->pieces.insert(out->pieces.end(), srcMesh->pieces.begin() + dg->firstPiece,
                                               srcMesh->pieces.begin() + dg->firstPiece + dg->pieceCount);
                        }
                    }
                    ref.localCenter = facts.localCenter;
                    ref.localRadius = facts.localRadius;
                    ref.localHalf = facts.localHalf;
                    ref.solidCaster = facts.solidCaster;
                    ref.noCaster = facts.noCaster;
                    ref.alphaCaster = facts.alphaCaster;
                    ref.firstPiece = facts.firstPiece;
                    ref.pieceCount = facts.pieceCount;
                    if (ref.localRadius >= 0.0f && !ref.isTranslucent && !mirrored &&
                        (ref.mesh.shaderId == 0u || ref.mesh.shaderId == kShaderIdCards) &&
                        ref.mesh.primType == PrimitiveTriangleList && !ref.mesh.extraStreams &&
                        srcMesh->vbs[srcMesh->groups[srcSub.groupIndex].vbIndex].stride == kVertexNdStride &&
                        ref.mesh.primCount <= kBatchMaxCopyVertices)
                    {
                        BatchCandidate cand;
                        cand.submesh = static_cast<uint32_t>(out->boundSubmeshes.size());
                        cand.mesh = srcMesh;
                        cand.groupIndex = srcSub.groupIndex;
                        cand.world = &n.worldMatrix;
                        batchCandidates.push_back(cand);
                    }
                    if (newWalls && ref.solidCaster && !ref.isTranslucent && ref.localRadius >= kLeastWallRadius)
                        wallSources.push_back({pi, srcMesh, srcSub.groupIndex});
                    if (ref.solidCaster || ref.alphaCaster)
                    {
                        CasterGroup cg;
                        cg.mesh = srcMesh;
                        cg.groupIndex = srcSub.groupIndex;
                        cg.material = ref.solidCaster ? nullptr : ref.material;
                        cg.draw.mesh = ref.mesh;
                        cg.draw.twoSided = ref.twoSided;
                        cg.center = ref.localCenter;
                        cg.half = ref.localHalf;
                        cg.radius = ref.localRadius;
                        casterGroups[ref.solidCaster ? 0 : 1].push_back(cg);
                    }
                    triangles += ref.mesh.primCount;
                    if (partIds->size() > 1u)
                    {
                        const DpcMaterial* own = geomScene.FindMaterial(ws.ResolveMaterialLinkId(srcSub.materialLinkId));
                        const DpcBitmap* map = own ? geomScene.FindBitmap(own->textureLinkIds[0]) : nullptr;
                        look.Add(ref.mesh.primCount, HasGloss(mat), map && map->mean[3] != 0u ? map->mean : nullptr,
                                 own ? own->diffuse : Vec3f{1.0f, 1.0f, 1.0f});
                    }
                    out->boundSubmeshes.push_back(ref);
                    work += kNodeWork;
                }
            }
            part.heavy = triangles >= kHeavyTriangles; // the box is known after the last part
            part.look = look.Look();
            for (uint32_t span = 0u; span < 2u; ++span)
            {
                if (casterGroups[span].empty())
                    continue;
                const auto built = casterGeometry.emplace((static_cast<uint64_t>(partId) << 1) | span, CasterGeometry());
                CasterGeometry& g = built.first->second; // stays where it is when the map grows
                if (built.second)
                    work += BuildCasterGeometry(r, casterGroups[span], &joinedIndices, out, &g) * kCasterIndexWork;
                if (span == 0u)
                {
                    part.firstCasterMesh = g.firstMesh;
                    part.casterMeshCount = g.meshCount;
                }
                if (!mirrored && g.verts.size() <= kCasterMaxPartVertices)
                {
                    CasterCandidate cand;
                    cand.instance = out->instances.size();
                    cand.part = inst.parts.size();
                    cand.span = span;
                    cand.geometry = &g;
                    casterCandidates.push_back(cand);
                }
            }
            part.submeshCount = static_cast<uint32_t>(out->boundSubmeshes.size()) - part.firstSubmesh;
            totalSubmeshes += part.submeshCount;
            inst.parts.push_back(part);
        }

        if (totalSubmeshes == 0u)
        {
            pieces->Spent(work);
            continue;
        }

        inst.nodeIndex = static_cast<uint32_t>(ni);
        inst.nodeLinkId = n.linkId;
        inst.solid = (n.flags & kNodeCollides) != 0u;
        inst.objectLinkId = n.objectLinkId;
        inst.worldMatrix = n.worldMatrix;
        inst.matrixScale = MaxAxisScaleRowMajor(n.worldMatrix);
        for (GxmWorldLodPart& part : inst.parts)
            part.heavy = part.heavy && hasLocalBounds && IsHeavy(kHeavyTriangles, localMin, localMax);

        if (inst.skinRig)
        {
            inst.worldCenter = TransformPointRowMajor(inst.skinRig->boundsCenter, n.worldMatrix);
            inst.worldRadius = inst.skinRig->boundsRadius * inst.matrixScale;
        }
        else if (hasLocalBounds)
        {
            const Vec3f localCenter = {
                0.5f * (localMin.x + localMax.x),
                0.5f * (localMin.y + localMax.y),
                0.5f * (localMin.z + localMax.z),
            };
            const float dx = 0.5f * (localMax.x - localMin.x);
            const float dy = 0.5f * (localMax.y - localMin.y);
            const float dz = 0.5f * (localMax.z - localMin.z);
            inst.worldCenter = TransformPointRowMajor(localCenter, n.worldMatrix);
            inst.worldRadius = sqrtf(dx * dx + dy * dy + dz * dz) * inst.matrixScale + 0.5f;
        }
        else if (n.worldBsphereRadius > 0.0f)
        {
            inst.worldCenter = n.worldBsphereCenter;
            inst.worldRadius = n.worldBsphereRadius;
        }
        else
        {
            inst.worldCenter = {n.worldMatrix.m[12], n.worldMatrix.m[13], n.worldMatrix.m[14]};
            inst.worldRadius = 5.0f * inst.matrixScale;
        }
        // The mesh box holds only the anchor points of camera facing cards: grow the sphere over the groups' own.
        for (size_t si = firstNodeSubmesh; si < out->boundSubmeshes.size(); ++si)
        {
            const GxmWorldSubmeshRef& sub = out->boundSubmeshes[si];
            if (sub.mesh.shaderId == kShaderIdCards && sub.localRadius >= 0.0f)
                inst.worldRadius = fmaxf(inst.worldRadius,
                                         Distance(TransformPointRowMajor(sub.localCenter, n.worldMatrix), inst.worldCenter) +
                                             sub.localRadius * inst.matrixScale);
        }
        // Only now its size is known: without `wallcull` the triangles of small things are not even read (loading time).
        if ((WallCullOn() || (LandHideOn() && inst.worldRadius >= GreatWallKeptRadius())) && !inst.skinRig)
            for (size_t pi = 0u; pi < inst.parts.size(); ++pi)
            {
                GxmWorldLodPart& part = inst.parts[pi];
                const auto known = partWalls.emplace((*partIds)[pi], std::make_pair(static_cast<uint32_t>(out->walls.size()), 0u));
                if (known.second)
                {
                    OccluderPicker picker(2.0f, LandHideOn() ? kMostGreatTriangles : 64u);
                    for (const WallSource& w : wallSources)
                        if (w.part == pi)
                        {
                            PickWalls(*w.mesh, w.group, &picker);
                            work += w.mesh->groups[w.group].primCount * kWallWork;
                        }
                    std::vector<OccluderTriangle> walls = picker.Take();
                    for (OccluderTriangle& t : walls)
                        for (uint32_t s = 0u; s < part.submeshCount; ++s)
                        {
                            const GxmWorldSubmeshRef& ref = out->boundSubmeshes[part.firstSubmesh + s];
                            if (ref.groupIndex == t.group && ref.solidCaster)
                                t.twoSided = ref.twoSided;
                        }
                    known.first->second.second = static_cast<uint32_t>(walls.size());
                    out->walls.insert(out->walls.end(), walls.begin(), walls.end());
                }
                part.firstWall = known.first->second.first;
                part.wallCount = known.first->second.second;
                inst.walls = inst.walls || part.wallCount != 0u;
            }
        out->instances.push_back(inst);
        pieces->Spent(work);
    }
    return true;
}

namespace
{

// The small casters of this slice: their indices are gathered in a region of this use of the index buffer.
uint32_t EnqueueCasterBuffer(Renderer* r, const GxmWorldRenderPack& pack, WorldDrawStats* stats)
{
    if (!pack.casterMesh.stream0)
        return 0u;
    pack.casterFrameSlot = (pack.casterFrameSlot + 1u) % kCasterFrameSlots;
    const uint32_t slotStart = pack.casterFrameSlot * pack.casterSlotIndices;
    uint16_t* dst = static_cast<uint16_t*>(gxm::LockIndexBuffer(pack.casterMesh.indices, 0u, 0u, gxm::kLockNoOverwrite));

    Mat4 world = IdentityMat4();
    world.m[12] = pack.batchOrigin.x;
    world.m[13] = pack.batchOrigin.y;
    world.m[14] = pack.batchOrigin.z;
    r->SetObjectMatrix(world);

    uint32_t used = 0u;
    uint32_t queued = 0u;
    for (size_t c = 0u; c < pack.casterClasses.size(); ++c)
    {
        const GxmWorldCasterClass& cls = pack.casterClasses[c];
        const uint32_t first = used;
        const bool skipped = pack.skipTestedCasters && cls.material; // casterskip 1
        for (size_t k = 0u; dst && !skipped && k < cls.visible.size(); ++k)
        {
            const GxmWorldCasterRange& range = pack.casterRanges[cls.visible[k]];
            memcpy(dst + slotStart + used, pack.casterIndices.data() + range.firstIndex, range.indexCount * sizeof(uint16_t));
            used += range.indexCount;
        }
        cls.visible.clear();
        if (used == first)
            continue;
        EngineMesh& mesh = pack.casterFrameMesh[pack.casterFrameSlot * pack.casterClasses.size() + c];
        mesh = pack.casterMesh; // the queue keeps the pointer until the frame is drawn
        mesh.startIndex = slotStart + first;
        mesh.primCount = (used - first) / 3u;
        const EngineMaterial* solid = reinterpret_cast<const EngineMaterial*>(pack.fallbackWorldMaterial);
        if (EnqueueStaticCaster(r, cls.material ? cls.material : solid, &mesh, cls.twoSided, !cls.material))
        {
            ++queued;
            ++stats->submeshesQueued;
            stats->trianglesQueued += mesh.primCount;
        }
    }
    if (dst)
        gxm::UnlockIndexBuffer(pack.casterMesh.indices);
    return queued;
}

// Where this use may write its `count` indices. With no room for them the lists go on in a larger buffer; the old one stays for what is
// queued and in work, until the archive goes.
uint32_t PlaceBatchLists(Renderer* r, const GxmWorldRenderPack& pack, uint32_t count)
{
    uint32_t start = 0u;
    const uint32_t most = static_cast<uint32_t>(pack.batchIndices.size());
    while (!pack.batchRing.Place(count, &start))
    {
        const uint32_t size = BatchRingGrown(pack.batchRing.Size(), most);
        IndexBuffer* const larger = size > pack.batchRing.Size() ? r->CreateIndexBuffer(size, BatchBufferFlags()) : nullptr;
        FUELGX_LOG("%s batch lists: from %u to %u indices, %u in the archive\n", larger ? "PERFNOTE" : "FAIL", (unsigned)pack.batchRing.Size(),
                   (unsigned)size, (unsigned)most);
        if (larger)
        {
            pack.ownedIndexBuffers.push_back(larger);
            pack.batchFrameIb = larger;
        }
        pack.batchRing.Reset(larger ? size : pack.batchRing.Size()); // never smaller than `most`: the next round ends
    }
    return start;
}

// One draw per batch with visible copies: their indices are gathered in a region of this use of the index buffer.
uint32_t EnqueueStaticBatches(Renderer* r, const GxmWorldRenderPack& pack, WorldDrawStats* stats)
{
    if (pack.batches.empty())
        return 0u;
    uint32_t needed = 0u;
    for (const GxmWorldStaticBatch& batch : pack.batches)
        for (const GxmWorldSubmeshRef* sub : batch.visible)
            needed += sub->batchIndexCount;
    pack.batchFrameSlot = (pack.batchFrameSlot + 1u) % kBatchFrameSlots;
    const uint32_t slotStart = PlaceBatchLists(r, pack, needed);
    // Frames still in flight read other parts of it, so the buffer need not be renamed.
    uint16_t* dst = static_cast<uint16_t*>(gxm::LockIndexBuffer(pack.batchFrameIb, 0u, 0u, gxm::kLockNoOverwrite));

    Mat4 world = IdentityMat4();
    world.m[12] = pack.batchOrigin.x;
    world.m[13] = pack.batchOrigin.y;
    world.m[14] = pack.batchOrigin.z;
    r->SetObjectMatrix(world);

    QueueItem& cur = CurrentQueueItem();
    uint32_t used = 0u;
    uint32_t queued = 0u;
    for (size_t bi = 0u; bi < pack.batches.size(); ++bi)
    {
        const GxmWorldStaticBatch& batch = pack.batches[bi];
        if (batch.visible.empty())
            continue;
        const uint32_t first = used;
        for (size_t k = 0u; dst && k < batch.visible.size(); ++k)
        {
            const GxmWorldSubmeshRef& sub = *batch.visible[k];
            memcpy(dst + slotStart + used, pack.batchIndices.data() + sub.batchFirstIndex,
                   sub.batchIndexCount * sizeof(uint16_t));
            used += sub.batchIndexCount;
        }
        const uint32_t copies = static_cast<uint32_t>(batch.visible.size());
        batch.visible.clear();
        const HeadlightCullScope beam(!batch.inBeam);
        batch.inBeam = false;
        if (used == first)
            continue;

        EngineMesh mesh = batch.mesh;
        mesh.indices = pack.batchFrameIb;
        mesh.startIndex = slotStart + first;
        mesh.primCount = (used - first) / 3u;
        batch.frameMesh[pack.batchFrameSlot] = mesh; // the queue keeps the pointer until the frame is drawn

        r->SetMaterial(batch.material);
        if (!pack.lighting.fogEnabled)
        {
            if (uint8_t* fog = static_cast<uint8_t*>(r->AcquireStateBlock(15u)))
            {
                const float zero = 0.0f;
                memcpy(fog + 0x2Cu, &zero, 4u);
            }
        }
        uint16_t rflags = flag::kDefault;
        if (batch.twoSided)
            rflags = static_cast<uint16_t>(rflags & ~static_cast<uint16_t>(flag::kCullCCW | flag::kCullCW));
        cur.setKind(1u);
        cur.setVariant(RetailSceneVariant(batch.nearestDepth));
        cur.setSort(1u, 0u, 0u);
        cur.setDepthKey(batch.nearestDist);
        cur.setFeatureMaskOr(0u);
        cur.setFeatureMaskAnd(0xFFFFu);
        cur.setRenderFlags(rflags);
        if (r->EnqueueDrawItem(&batch.frameMesh[pack.batchFrameSlot], 0u) >= 0)
        {
            ++queued;
            ++stats->submeshesQueued;
            stats->batchedSubmeshes += copies;
            stats->trianglesQueued += mesh.primCount;
        }
    }
    if (dst)
        gxm::UnlockIndexBuffer(pack.batchFrameIb);
    return queued;
}

} // namespace

// 1: objects that stand fully behind the walls of others are not drawn (occlusion.h); 0 before loading: no walls are kept.
// 1: casters, 2: the picture, 3: both. What passes the sphere test has to pass one with its box as well (BoxInView).
static tune::Tunable g_boxCull("boxcull", 0);
bool BoxCullOn(bool casters)
{
    return (static_cast<int>(g_boxCull.get()) & (casters ? 1 : 2)) != 0;
}
// Of great draws only the pieces are drawn that can be seen (mesh_pieces.h). 1: casters, 2: the picture, 3: both; 4 more: they are cut
// while loading but drawn whole, so that a drive can switch between 4 and 5 to 7. 0 while loading: nothing is cut.
static tune::Tunable g_cutBig("cutbig", 0);
static bool CutBigOn(bool casters) { return (static_cast<int>(g_cutBig.get()) & (casters ? 1 : 2)) != 0; }
static tune::Tunable g_wallCull("wallcull", 0);
bool WallCullOn() { return g_wallCull.get() > 0; }

// 1: ground fully behind great things is not drawn (great_walls.h), 3: only while the chip needs it (WallNeed), 2: never, but the
// walls are there; 0 before loading: no walls are kept.
static tune::Tunable g_landHide("landhide", 0);
bool LandHideOn() { return g_landHide.get() > 0; }
// With wallload 8 a drive can switch wallradius between 30 and 8; without it the smaller walls come only with the places that load afterwards.
static tune::Tunable g_wallRadius("wallradius", kGreatWallRadius), g_wallLoad("wallload", 0);
float GreatWallRadius() { return GreatWallRadii(g_wallRadius.get(), g_wallLoad.get()).used; }
float GreatWallKeptRadius() { return GreatWallRadii(g_wallRadius.get(), g_wallLoad.get()).kept; }
bool LandHideUsed(bool needed) { return g_landHide.get() == 1 || (needed && g_landHide.get() == 3); }

void PickWalls(const DpcMesh& mesh, uint32_t groupIndex, OccluderPicker* picker)
{
    const DpcDrawGroup& dg = mesh.groups[groupIndex];
    const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
    const std::vector<uint16_t>& ib = mesh.ibs[dg.ibIndex].indices;
    const bool strip = dg.primType == PrimitiveTriangleStrip;
    const size_t stride = dg.stride ? dg.stride : vb.stride;
    if (!strip && dg.primType != PrimitiveTriangleList)
        return;
    const auto corner = [&](size_t index, Vec3f* out) {
        const int64_t v = index < ib.size() ? static_cast<int64_t>(ib[index]) + dg.baseVertexIndex : -1;
        const size_t at = v < 0 ? 0u : static_cast<size_t>(v) * stride;
        if (v < 0 || at + sizeof(Vec3f) > vb.bytes.size())
            return false;
        memcpy(out, vb.bytes.data() + at, sizeof(Vec3f));
        return true;
    };
    for (size_t t = 0u; t < dg.primCount; ++t)
    {
        const size_t first = dg.startIndex + (strip ? t : 3u * t);
        const size_t turn = strip ? t & 1u : 0u; // every second triangle of a strip goes the other way round
        Vec3f a, b, c;
        if (corner(first, &a) && corner(first + 1u + turn, &b) && corner(first + 2u - turn, &c))
            picker->Add(a, b, c, static_cast<uint16_t>(groupIndex));
    }
}

namespace
{
// The part of an instance whose walls stand in the picture as they are: in full colour, where the map has it. Null: none.
const GxmWorldLodPart* PartWithWalls(const GxmWorldRenderPack& pack, const GxmWorldInstance& inst, const WorldCullView& view,
                                     float maxDrawDist)
{
    if (!inst.walls || !NodeIsShown(inst.shownInRace, pack.activeCareerRace) ||
        (pack.moved && !pack.moved->nodes.empty() && pack.moved->Find(inst.nodeLinkId)))
        return nullptr;
    const float dist = Distance(inst.worldCenter, view.eye);
    // From 25 times its radius away it covers a few cells only.
    if (dist > maxDrawDist + inst.worldRadius || dist > 25.0f * inst.worldRadius ||
        !SphereInView(view, inst.worldCenter, inst.worldRadius) ||
        (!inst.farVisible && SphereBeyondViewDistance(view, inst.worldCenter, inst.worldRadius)))
        return nullptr;
    const float pivotDist = Distance(inst.pivot, view.eye);
    if (ObjectFade(inst.fadeDistance, inst.range, inst.nodeScale * view.fadeScale, pivotDist, inst.alpha) *
            (inst.farVisible ? 1.0f : ViewDistanceFade(view, pivotDist)) < 0.999f)
        return nullptr;
    const size_t index = InstancePart(inst, pivotDist, view, false);
    if (index >= inst.parts.size() || inst.parts[index].submeshCount == 0u)
        return nullptr;
    const GxmWorldLodPart& part = inst.parts[index];
    if (part.wallCount == 0u ||
        ObjectFade(part.fadeDistance, part.range, inst.nodeScale * view.fadeScale, pivotDist, inst.alpha) < 0.999f)
        return nullptr;
    return &part;
}
} // namespace

void EnterWorldWalls(const GxmWorldRenderPack& pack, const WorldCullView& view, float maxDrawDist)
{
    for (const GxmWorldInstance& inst : pack.instances)
        if (const GxmWorldLodPart* part = PartWithWalls(pack, inst, view, maxDrawDist))
            for (uint32_t w = part->firstWall; w < part->firstWall + part->wallCount; ++w)
                view.walls->AddTriangle(pack.walls[w], inst.worldMatrix,
                                        pack.walls[w].twoSided ? OcclusionPicture::Cull::None : OcclusionPicture::Cull::CounterClockwise);
}

void CollectGreatWalls(const GxmWorldRenderPack& pack, const WorldCullView& view, float maxDrawDist, GreatWalls* out)
{
    const float least = GreatWallRadius();
    for (const uint32_t i : pack.greatInstances)
    {
        const GxmWorldInstance& inst = pack.instances[i];
        if (inst.worldRadius < least)
            continue;
        if (const GxmWorldLodPart* part = PartWithWalls(pack, inst, view, maxDrawDist))
            out->Add(&pack.walls[part->firstWall], part->wallCount, inst.worldMatrix, Distance(inst.worldCenter, view.eye) - inst.worldRadius);
    }
}

uint32_t EnqueueWorldDraws(Renderer* r, const GxmWorldRenderPack& pack,
                           const WorldCullView& view, float maxDrawDist,
                           WorldDrawStats* statsOut)
{
    const Vec3f& camPos = view.eye;
    WorldDrawStats stats;
    stats.totalInstances = static_cast<uint32_t>(pack.instances.size());
    if (!r || (!pack.hasSkybox && pack.instances.empty() && pack.rotShapeInstances.empty()))
    {
        if (statsOut)
            *statsOut = stats;
        return 0u;
    }

    const EngineMaterial* fallbackMat = reinterpret_cast<const EngineMaterial*>(pack.fallbackWorldMaterial);
    const EngineMaterial* fallbackSky = reinterpret_cast<const EngineMaterial*>(pack.fallbackSkyboxMaterial);

    QueueItem& cur = CurrentQueueItem();
    const uint8_t savedKind      = cur.kind();
    const uint8_t savedSortA     = cur.sortA();
    const uint8_t savedSortB     = cur.sortB();
    const uint8_t savedSortC     = cur.sortC();
    const uint8_t savedVariant   = cur.variant();
    const uint16_t savedFlags    = cur.renderFlags();
    const uint16_t savedMaskOr   = cur.featureMaskOr();
    const uint16_t savedMaskAnd  = cur.featureMaskAnd();
    const float savedDepthKey    = cur.depthKey();

    uint32_t totalQueued = 0u;

    // 1. Enqueue Warp_Z skybox centered at camPos (sortA = 0, unlit full ambient, cull disabled, depth test/write off).
    if (pack.hasSkybox && pack.skyboxVb && pack.skyboxIb)
    {
        UploadRetailLight(r, CurrentRetailLight());

        Mat4 skyWorld = IdentityMat4();
        skyWorld.m[12] = camPos.x;
        skyWorld.m[13] = camPos.y;
        skyWorld.m[14] = camPos.z;
        r->SetObjectMatrix(skyWorld);

        cur.setKind(1u);
        cur.setVariant(RetailSceneVariant());
        cur.setSort(0u, 0u, 0u);
        cur.setDepthKey(65000.0f);
        cur.setFeatureMaskOr(0u);
        cur.setFeatureMaskAnd(0xFFFFu);
        cur.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kAlphaTestOff));

        for (int f = 0; f < 6; ++f)
        {
            const GxmWorldSkyboxFace& sf = pack.skyboxFaces[f];
            if (!sf.enabled || !sf.mesh.stream0 || sf.mesh.primCount == 0u)
                continue;

            const EngineMaterial* skyMat = fallbackSky;
            if (sf.material)
            {
                uint32_t texH0 = 0u;
                memcpy(&texH0, reinterpret_cast<const uint8_t*>(sf.material) + bitmap::kMatOffTextureHandle0, 4u);
                if (texH0 != 0u)
                    skyMat = sf.material;
            }
            r->SetMaterial(skyMat);
            // Suppress HDR skybox material emissive (+0x40..+0x48 = c[59].xyz, often 0.5 -> 1.0 post-2x modulation)
            // and normalize skybox diffuse (+0x30..+0x38 = c[58].xyz) to 1.0 so atmospheric sky lighting drives colour.
            if (uint8_t* matBlk = static_cast<uint8_t*>(r->AcquireStateBlock(13u)))
            {
                const float one3[3]  = {1.0f, 1.0f, 1.0f};
                const float zero3[3] = {0.0f, 0.0f, 0.0f};
                memcpy(matBlk + 0x30u, one3, sizeof(one3));
                memcpy(matBlk + 0x40u, zero3, sizeof(zero3));
            }
            // SetMaterial enables fog switch in slot 15 (+0x2C) for non-additive materials; force fog off on skybox.
            if (uint8_t* fog = static_cast<uint8_t*>(r->AcquireStateBlock(15u)))
            {
                const float zero = 0.0f;
                memcpy(fog + 0x2Cu, &zero, 4u);
            }

            if (r->EnqueueDrawItem(&sf.mesh, 0u) >= 0)
            {
                ++stats.skyboxFacesQueued;
                stats.trianglesQueued += sf.mesh.primCount;
                ++totalQueued;
            }
        }
    }

    // 2. Configure active directional sun + ambient (slot 14) and fog (slot 15) for 3D world geometry lazily on first draw.
    bool lightUploaded = false;
    const auto ensureLight = [&]() {
        if (!lightUploaded)
        {
            UploadRetailLight(r, CurrentRetailLight());
            lightUploaded = true;
        }
    };

    const float effMaxDist = (IsFiniteFloat(maxDrawDist) && maxDrawDist > 0.0f) ? maxDrawDist : 5000.0f;

    WorldSkinUploader skinUploader;
    const bool casters = view.minRadius > 0.0f; // a shadow slice
    const bool skipTested = casters && pack.skipTestedCasters;
    const bool boxes = BoxCullOn(casters);
    const bool hasMoved = pack.moved && !pack.moved->nodes.empty();
    bool anyStaticBatchVisible = false;
    bool anyCasterClassVisible = false;

    // What is drawn of a mesh: all of it, or the runs of its pieces in view, each with a mesh of its own that lives as long as the queue.
    const bool cut = CutBigOn(casters) && !pack.pieces.empty() && !pack.pieceMesh.empty();
    if (cut)
        pack.pieceSlot = (pack.pieceSlot + 1u) % kBatchFrameSlots;
    uint32_t pieceMeshes = 0u;
    const EngineMesh* drawn[kMostPieceRuns];
    const auto chooseDrawn = [&](const EngineMesh& mesh, uint32_t firstPiece, uint32_t pieceCount, const Mat4& worldMatrix) -> uint32_t {
        drawn[0] = &mesh;
        if (!cut || pieceCount == 0u || pieceMeshes + kMostPieceRuns > kPieceMeshes)
            return 1u;
        PieceRun runs[kMostPieceRuns];
        const uint32_t count = PieceRuns(&pack.pieces[firstPiece], pieceCount, [&](const DpcMeshPiece& p) {
            return BoxInView(view, PlacedBox(p.lo, p.hi, worldMatrix)) &&
                   (casters || !view.Walls() || !view.Walls()->BoxHidden(p.lo, p.hi, worldMatrix));
        }, runs);
        for (uint32_t i = 0u; i < count; ++i)
        {
            EngineMesh& run = pack.pieceMesh[pack.pieceSlot * kPieceMeshes + pieceMeshes++];
            run = mesh;
            run.startIndex += runs[i].first * 3u;
            run.primCount = runs[i].count;
            drawn[i] = &run;
        }
        return count;
    };

    const auto note = [casters](uint32_t node, solid_check::Fate fate) {
        if (!casters)
            solid_check::Note(node, fate);
    };
    static std::vector<uint32_t> chosen; // game thread
    const int search = solid_check::g_notes || pack.searchSpheres.size() != pack.instances.size() ? 0 : static_cast<int>(g_worldSearch.get());
    if (search > 0)
    {
        SearchLeftOut left;
        SearchSpheres(pack.searchSpheres, view, hasMoved ? pack.moved->filter : nullptr, SearchMargin(search, -3.0f), &chosen, &left);
        if (search == 1)
        {
            stats.culledBySize += left.small;
            stats.culledByFrustum += left.outOfView;
        }
    }
    SearchCheck check(chosen);
    const size_t toLookAt = search == 1 ? chosen.size() : pack.instances.size();
    for (size_t k = 0u; k < toLookAt; ++k)
    {
        const size_t ii = search == 1 ? chosen[k] : k;
        const GxmWorldInstance& inst = pack.instances[ii];
        if (!NodeIsShown(inst.shownInRace, pack.activeCareerRace))
        {
            note(inst.nodeLinkId, solid_check::Fate::Hidden);
            continue;
        }
        const MovedObjects::Pose* moved = hasMoved ? pack.moved->Find(inst.nodeLinkId) : nullptr;
        if (moved && moved->gone)
            continue;
        const float radius = CullRadius(inst);
        if (casters && radius < view.minRadius)
        {
            ++stats.culledBySize;
            continue;
        }
        const Vec3f worldCenter = moved ? MovedPoint(*moved, inst.worldCenter) : inst.worldCenter;
        if (!inst.farVisible && SphereBeyondViewDistance(view, worldCenter, radius))
        {
            ++stats.culledByDistance;
            continue;
        }
        const float cdx = worldCenter.x - camPos.x;
        const float cdy = worldCenter.y - camPos.y;
        const float cdz = worldCenter.z - camPos.z;
        const float centerDistSq = cdx * cdx + cdy * cdy + cdz * cdz;
        const float maxCenterDist = effMaxDist + radius;
        if (centerDistSq > maxCenterDist * maxCenterDist)
        {
            ++stats.culledByDistance;
            continue;
        }
        if (!SphereInView(view, worldCenter, radius))
        {
            note(inst.nodeLinkId, solid_check::Fate::OutOfView);
            ++stats.culledByFrustum;
            continue;
        }
        if (!casters && view.pixelsPerUnit > 0.0f)
        {
            const float proj = radius * view.pixelsPerUnit;
            if (proj * proj < view.minProjectedPixels * view.minProjectedPixels * centerDistSq)
            {
                note(inst.nodeLinkId, solid_check::Fate::Small);
                ++stats.culledBySize;
                continue;
            }
        }
        const float centerDist = sqrtf(centerDistSq);
        if (!casters && view.pixelsPerUnit <= 0.0f && SphereTooSmall(view, radius, centerDist))
        {
            ++stats.culledBySize;
            continue;
        }
        if (view.Walls() && !casters && view.Walls()->SphereHidden(worldCenter, radius))
        {
            note(inst.nodeLinkId, solid_check::Fate::Drawn); // it is there, behind a wall
            ++stats.culledByWalls;
            continue;
        }
        const Vec3f pivot = moved ? MovedPoint(*moved, inst.pivot) : inst.pivot;
        const float pivotDist = Distance(pivot, camPos);
        const bool seen = inst.solid && solid_check::SolidSeen();
        const float fadeScale =
            seen ? SolidFadeScale(inst.fadeDistance, inst.nodeScale, view.fadeScale) : view.fadeScale;
        const float objectFade = ObjectFade(inst.fadeDistance, inst.range, inst.nodeScale * fadeScale, pivotDist,
                                            inst.alpha) *
                                 (inst.farVisible ? 1.0f : ViewDistanceFade(view, pivotDist));
        if (objectFade < kMinVisibleFade)
        {
            note(inst.nodeLinkId, solid_check::Fate::Faded);
            ++stats.culledByDistance;
            continue;
        }
        if (search > 1 && !check.Chosen(ii))
            FUELGX_LOG("FAIL worldsearch: object %08x of an archive was not chosen (%s)\n", static_cast<unsigned>(inst.nodeLinkId), casters ? "shadow" : "view");
        const int partIndex = PickInstancePart(inst, pivotDist, view);
        if (partIndex < 0)
        {
            note(inst.nodeLinkId, solid_check::Fate::NotLoaded);
            continue;
        }
        const GxmWorldLodPart& part = inst.parts[static_cast<size_t>(partIndex)];
        // A caster part chosen from a nearer distance does not fade out there.
        const float partFade = view.lodHistory
                               ? fminf(objectFade,
                                       ObjectFade(part.fadeDistance, part.range,
                                                  inst.nodeScale * (seen ? SolidFadeScale(part.fadeDistance, inst.nodeScale,
                                                                                          view.fadeScale)
                                                                         : view.fadeScale),
                                                  pivotDist, inst.alpha))
                               : objectFade;
        if (partFade < kMinVisibleFade)
        {
            note(inst.nodeLinkId, solid_check::Fate::Faded);
            ++stats.culledByDistance;
            continue;
        }
        const float fade = partFade * HeavyFade(view, part.heavy, radius, centerDist);
        if (fade < kMinVisibleFade)
        {
            note(inst.nodeLinkId, solid_check::Fate::Small);
            ++stats.culledBySize;
            continue;
        }

        note(inst.nodeLinkId, solid_check::Fate::Drawn);
        ++stats.visibleInstances;
        if (partIndex > 0)
            ++stats.reducedLodInstances;

        // The caster buffer holds the objects where the map has them: a moved one draws its own meshes.
        const bool buffered = casters && !moved;
        const bool alphaBuffered = buffered && part.casterSpan[1].count > 0u;
        const bool coversAll = casters && part.casterCoversAll && (buffered || part.casterSpan[1].count == 0u);
        for (uint32_t k = 0u; buffered && k < 2u; ++k)
            for (uint32_t c = part.casterSpan[k].first; c < part.casterSpan[k].first + part.casterSpan[k].count; ++c)
            {
                const GxmWorldCasterRange& range = pack.casterRanges[c];
                if (boxes && !BoxInView(view, {range.center, {range.half.x, 0.0f, 0.0f}, {0.0f, range.half.y, 0.0f}, {0.0f, 0.0f, range.half.z}}))
                    continue;
                pack.casterClasses[range.classIndex].visible.push_back(c);
                anyCasterClassVisible = true;
            }
        const bool ownMeshes = casters && (moved || part.casterSpan[0].count == 0u) && part.casterMeshCount > 0u;
        if (coversAll && !ownMeshes)
            continue;
        const Mat4 worldMatrix = moved ? MovedMatrix(*moved, inst.worldMatrix) : inst.worldMatrix;
        bool objMatrixSet = false;
        const auto ensureObjectMatrix = [&]() {
            if (!objMatrixSet)
            {
                ensureLight();
                r->SetObjectMatrix(worldMatrix);
                objMatrixSet = true;
            }
        };
        if (ownMeshes)
        {
            ensureObjectMatrix();
            for (uint32_t m = 0u; m < part.casterMeshCount; ++m)
            {
                const GxmWorldCasterMesh& cm = pack.casterMeshes[part.firstCasterMesh + m];
                const uint32_t draws = chooseDrawn(cm.mesh, cm.firstPiece, cm.pieceCount, worldMatrix);
                for (uint32_t d = 0u; d < draws; ++d)
                    if (EnqueueStaticCaster(r, fallbackMat, drawn[d], cm.twoSided, true))
                    {
                        ++stats.submeshesQueued;
                        stats.trianglesQueued += drawn[d]->primCount;
                        ++totalQueued;
                    }
            }
        }
        if (coversAll || skipTested)
            continue;
        const float matrixScale = moved ? MaxAxisScaleRowMajor(worldMatrix) : inst.matrixScale;
        bool skinBegun = false;
        const float depthKey = (centerDist > 0.0f) ? centerDist : 0.0f;
        const float objectDepth = NearestViewDepth(view, worldCenter, radius);

        for (uint32_t s = 0u; s < part.submeshCount; ++s)
        {
            const GxmWorldSubmeshRef& sub = pack.boundSubmeshes[part.firstSubmesh + s];
            if (!sub.mesh.stream0 || sub.mesh.primCount == 0u ||
                (casters && (sub.noCaster || sub.solidCaster || (sub.alphaCaster && alphaBuffered))))
                continue;
            float subDepth = objectDepth;
            float blendDist = depthKey;
            if (sub.localRadius >= 0.0f)
            {
                const float subRadius = sub.localRadius * matrixScale;
                if (casters && subRadius < view.minRadius)
                    continue;
                const Vec3f c = TransformPointRowMajor(sub.localCenter, worldMatrix);
                if (!SphereInView(view, c, subRadius))
                    continue;
                const Vec3f lo = {sub.localCenter.x - sub.localHalf.x, sub.localCenter.y - sub.localHalf.y,
                                  sub.localCenter.z - sub.localHalf.z};
                const Vec3f hi = {sub.localCenter.x + sub.localHalf.x, sub.localCenter.y + sub.localHalf.y,
                                  sub.localCenter.z + sub.localHalf.z};
                if (boxes && !sub.usesSkinning && !BoxInView(view, PlacedBox(lo, hi, worldMatrix)))
                    continue;
                if (view.Walls() && !casters && !sub.usesSkinning &&
                    view.Walls()->BoxHidden(lo, hi, worldMatrix))
                {
                    ++stats.culledByWalls;
                    continue;
                }
                const float sdx = c.x - camPos.x;
                const float sdy = c.y - camPos.y;
                const float sdz = c.z - camPos.z;
                const float subDistSq = sdx * sdx + sdy * sdy + sdz * sdz;
                if (!casters && view.pixelsPerUnit > 0.0f)
                {
                    const float proj = subRadius * view.pixelsPerUnit;
                    if (proj * proj < view.minProjectedPixels * view.minProjectedPixels * subDistSq)
                        continue;
                }
                subDepth = NearestViewDepth(view, c, subRadius);
                if (sub.isTranslucent && !casters && BlendedBeyondDistance(view, sqrtf(subDistSq)))
                    continue;
                // What touches the car is drawn on its own: only then does it get the car's occlusion box (below).
                if (sub.batchIndex >= 0 && fade >= 0.999f && !moved &&
                    (casters || !CarOcclusionTouches({c.x - subRadius, c.y - subRadius, c.z - subRadius},
                                                     {c.x + subRadius, c.y + subRadius, c.z + subRadius})))
                {
                    const float subDist = sqrtf(subDistSq);
                    if (!casters && SphereTooSmall(view, subRadius, subDist))
                        continue;
                    const GxmWorldStaticBatch& batch = pack.batches[static_cast<size_t>(sub.batchIndex)];
                    if (batch.visible.empty() || subDist < batch.nearestDist)
                        batch.nearestDist = subDist;
                    if (batch.visible.empty() || subDepth < batch.nearestDepth)
                        batch.nearestDepth = subDepth;
                    batch.visible.push_back(&sub);
                    batch.inBeam |= !OutsideHeadlightBeam(c, subRadius);
                    anyStaticBatchVisible = true;
                    continue;
                }
                if (!casters && view.pixelsPerUnit <= 0.0f && SphereTooSmall(view, subRadius, sqrtf(subDistSq)))
                    continue;
            }
            else if (sub.isTranslucent && !casters && BlendedBeyondDistance(view, blendDist) &&
                     !((sub.materialFlags & 0x1000u) != 0u && IsFalling(inst.skinRig, pack.fallen, inst.nodeLinkId))) // the bolt that fells it
                continue;
            const uint32_t draws = chooseDrawn(sub.mesh, sub.firstPiece, sub.pieceCount, worldMatrix);
            if (draws == 0u)
                continue;

            ensureObjectMatrix();
            if (sub.usesSkinning)
            {
                if (!skinBegun)
                {
                    skinUploader.BeginObject(inst.skinRig, &inst.clipClock, pivot, pivotDist, pack.worldTimeSec, pack.fallen,
                                             inst.nodeLinkId);
                    skinBegun = true;
                }
                if (!skinUploader.MeshVisible(sub.meshLinkId))
                    continue;
                skinUploader.Upload(r, sub.skinPalette);
            }

            r->SetMaterial(sub.material ? sub.material : fallbackMat);
            if (!pack.lighting.fogEnabled)
            {
                if (uint8_t* fog = static_cast<uint8_t*>(r->AcquireStateBlock(15u)))
                {
                    const float zero = 0.0f;
                    memcpy(fog + 0x2Cu, &zero, 4u);
                }
            }

            uint16_t rflags = flag::kDefault;
            if (sub.twoSided)
                rflags = static_cast<uint16_t>(rflags & ~static_cast<uint16_t>(flag::kCullCCW | flag::kCullCW));
            const bool translucent = sub.isTranslucent || fade < 0.999f;
            if (translucent)
            {
                rflags = static_cast<uint16_t>((rflags | flag::kBlend | flag::kAlphaTestOff) &
                                               ~static_cast<uint16_t>(flag::kDepthWrite));
            }

            cur.setKind(1u);
            cur.setVariant(RetailSceneVariant(subDepth));
            cur.setSort(translucent ? 2u : 1u, 0u, 0u);
            cur.setDepthKey(depthKey);
            cur.setFeatureMaskOr(0u);
            cur.setFeatureMaskAnd(0xFFFFu);
            cur.setRenderFlags(rflags);

            // Fade band of the retail draw distance: scales the material opacity (slot 13 +0x4C) of this draw only.
            uint8_t* fadedMat = (fade < 0.999f) ? static_cast<uint8_t*>(r->AcquireStateBlock(13u)) : nullptr;
            float opacity = 1.0f;
            if (fadedMat)
            {
                memcpy(&opacity, fadedMat + 0x4Cu, 4u);
                const float fadedOpacity = opacity * fade;
                memcpy(fadedMat + 0x4Cu, &fadedOpacity, 4u);
            }
            const Vec3f subCenter =
                sub.localRadius >= 0.0f ? TransformPointRowMajor(sub.localCenter, worldMatrix) : worldCenter;
            const float reach = sub.localRadius >= 0.0f ? sub.localRadius * matrixScale : radius;
            const HeadlightCullScope beam(subCenter, reach);
            // Meshes of these shaders have a technique with the car's occlusion box (as in Usa1SectorStreamer). The camp's
            // painted ground is a blended one: without the box it stays white under the car.
            const bool boxed =
                !casters && (sub.mesh.shaderId == 0u || sub.mesh.shaderId == 2u || sub.mesh.shaderId == 4u) &&
                CarOcclusionTouches({subCenter.x - reach, subCenter.y - reach, subCenter.z - reach},
                                    {subCenter.x + reach, subCenter.y + reach, subCenter.z + reach});
            if (boxed)
                UseCarOcclusion(r, true);
            uint32_t queued = 0u, triangles = 0u;
            for (uint32_t d = 0u; d < draws; ++d)
                if (r->EnqueueDrawItem(drawn[d], 0u) >= 0)
                {
                    ++queued;
                    triangles += drawn[d]->primCount;
                }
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
            if (queued > 0u)
            {
                stats.submeshesQueued += queued;
                if (sub.usesSkinning)
                    ++stats.skinnedSubmeshesQueued;
                stats.trianglesQueued += triangles;
                totalQueued += queued;
            }
        }
    }

    if (anyStaticBatchVisible)
    {
        ensureLight();
        totalQueued += EnqueueStaticBatches(r, pack, &stats);
    }
    if (casters && anyCasterClassVisible)
    {
        ensureLight();
        totalQueued += EnqueueCasterBuffer(r, pack, &stats);
    }

    for (const GxmWorldRotShapeInstance& inst : pack.rotShapeInstances)
    {
        if (skipTested)
            break;
        if (casters && inst.worldRadius < view.minRadius)
        {
            ++stats.culledBySize;
            continue;
        }
        if (!inst.farVisible && SphereBeyondViewDistance(view, inst.worldCenter, inst.worldRadius))
        {
            ++stats.culledByDistance;
            continue;
        }
        const float rdx = inst.worldCenter.x - camPos.x;
        const float rdy = inst.worldCenter.y - camPos.y;
        const float rdz = inst.worldCenter.z - camPos.z;
        const float centerDistSq = rdx * rdx + rdy * rdy + rdz * rdz;
        const float maxR = effMaxDist + inst.worldRadius;
        if (centerDistSq > maxR * maxR)
        {
            ++stats.culledByDistance;
            continue;
        }
        if (!SphereInView(view, inst.worldCenter, inst.worldRadius))
        {
            ++stats.culledByFrustum;
            continue;
        }
        const float centerDist = sqrtf(centerDistSq);
        if (SphereTooSmall(view, inst.worldRadius, centerDist))
        {
            ++stats.culledBySize;
            continue;
        }
        const RetailRotShapeSet& set = pack.rotShapeSets[inst.setIndex];
        const float pivotDist = Distance(inst.pivot, camPos);
        const float fade = ObjectFade(set.fadeDistance, DpcDrawRange{set.nearFade}, inst.nodeScale * view.fadeScale, pivotDist,
                                      inst.alpha) *
                           (inst.farVisible ? 1.0f : ViewDistanceFade(view, pivotDist));
        if (fade < kMinVisibleFade)
        {
            ++stats.culledByDistance;
            continue;
        }
        ensureLight();
        const uint32_t queued = EnqueueRetailRotShape(r, set, inst.worldMatrix, inst.nodeScale, fade, centerDist,
                                                      NearestViewDepth(view, inst.worldCenter, inst.worldRadius));
        if (queued > 0u)
        {
            ++stats.billboardInstancesQueued;
            stats.submeshesQueued += queued;
            stats.trianglesQueued += queued * 2u;
            totalQueued += queued;
        }
    }

    // Restore queue item defaults so subsequent 2D/UI or custom draws start cleanly.
    cur.setKind(savedKind);
    cur.setSort(savedSortA, savedSortB, savedSortC);
    cur.setVariant(savedVariant);
    cur.setRenderFlags(savedFlags);
    cur.setFeatureMaskOr(savedMaskOr);
    cur.setFeatureMaskAnd(savedMaskAnd);
    cur.setDepthKey(savedDepthKey);

    if (statsOut)
        *statsOut = stats;
    return totalQueued;
}

void ReleaseGxmWorldRenderPack(Renderer* r, GxmWorldRenderPack* pack)
{
    if (!pack)
        return;
    if (r)
    {
        for (RetailRotShapeSet& set : pack->rotShapeSets)
            DestroyRetailRotShapeSet(r, &set);
        for (size_t i = 0u; i < pack->ownedVertexBuffers.size(); ++i)
        {
            if (pack->ownedVertexBuffers[i])
                r->DestroyVertexBuffer(pack->ownedVertexBuffers[i]);
        }
        for (size_t i = 0u; i < pack->ownedIndexBuffers.size(); ++i)
        {
            if (pack->ownedIndexBuffers[i])
                r->DestroyIndexBuffer(pack->ownedIndexBuffers[i]);
        }
    }
    *pack = GxmWorldRenderPack();
}

#endif // __vita__

} // namespace fuelgx
