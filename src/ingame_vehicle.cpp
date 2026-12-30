// src/ingame_vehicle.cpp
//
// Stage E4a implementation:
//   1. Skel_Z (0x007B4830) & SkinPc_Z (0x00842250 / 0x00842770 / 0x00845620) vehicle catalog,
//      bone-role classifier, hierarchical pose evaluator, and BlendMatPacket_Z slot-19 packer/uploader.
//   2. MVehicle_G off-road driving physics (sub-stepped 4-corner terrain sampling, spring-damper
//      suspension, Ackermann speed-sensitive steering, 5-speed automatic gearbox + reverse, road/dirt
//      lateral tire model, pad mapping, and pure-pursuit road autopilot).
//   3. The player camera (retail_camera.h) as matrices and native Camera_Z / ViewportRecord for SetupViewport.

#include "fuelgx/load_turn.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/coarse_shadow.h"
#include "fuelgx/world_axes.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>

#ifdef __vita__
#include "bitmap_adapt.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/vehicle_effects.h"
#include "fuelgx/weather_daylight.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{
namespace
{

constexpr float kPi        = 3.14159265358979323846f;
constexpr float kTwoPi     = 6.28318530717958647692f;
constexpr float kHalfPi    = 1.57079632679489661923f;
constexpr float kDegToRad  = kPi / 180.0f;

// ---- Basic finite & vector/matrix math (self-contained: no link dependency on uniform_layout/camera_scatter) --------

inline float ClampF(float v, float lo, float hi)
{
    return (v < lo) ? lo : ((v > hi) ? hi : v);
}

inline float LerpF(float a, float b, float t)
{
    return a + (b - a) * t;
}

inline float WrapAnglePi(float a)
{
    while (a > kPi)
        a -= kTwoPi;
    while (a < -kPi)
        a += kTwoPi;
    return a;
}

inline Vec3f Add3(const Vec3f& a, const Vec3f& b)
{
    return {a.x + b.x, a.y + b.y, a.z + b.z};
}

inline Vec3f Sub3(const Vec3f& a, const Vec3f& b)
{
    return {a.x - b.x, a.y - b.y, a.z - b.z};
}

inline Vec3f Scale3(const Vec3f& v, float s)
{
    return {v.x * s, v.y * s, v.z * s};
}

inline float Dot3(const Vec3f& a, const Vec3f& b)
{
    return a.x * b.x + a.y * b.y + a.z * b.z;
}

// Standard 3D cross product. For the vehicle basis (local +X = left side, +Y up, +Z forward; det = +1):
//   Cross3(up, forward) == left, Cross3(forward, left) == up, Cross3(left, up) == forward.
inline Vec3f Cross3(const Vec3f& a, const Vec3f& b)
{
    return {
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    };
}

inline float LengthSq3(const Vec3f& v)
{
    return v.x * v.x + v.y * v.y + v.z * v.z;
}

inline Vec3f Normalize3(const Vec3f& v, const Vec3f& fallback = {0.0f, 1.0f, 0.0f})
{
    const float lenSq = LengthSq3(v);
    if (!(lenSq > 1.0e-12f) || !std::isfinite(lenSq))
        return fallback;
    const float inv = 1.0f / std::sqrt(lenSq);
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

// Row-major D3D matrix multiply `C = A * B` (row-vector convention: `v * C = (v * A) * B`, matching 0x005857B0).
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

// General 4x4 cofactor inverse matching 0x004128A0; falls back to Identity if singular/non-finite.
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

// Row-vector X rotation: positive `rad` rotates +Y toward +Z (top of wheel moves forward along +Z).
Mat4 MakeRotationX(float rad)
{
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    Mat4 m = IdentityMat4();
    m.m[5]  =  c;
    m.m[6]  =  s;
    m.m[9]  = -s;
    m.m[10] =  c;
    return m;
}

// Row-vector Y rotation: positive `rad` rotates +Z toward +X (steering left: +X is the vehicle's left side).
Mat4 MakeRotationY(float rad)
{
    const float c = std::cos(rad);
    const float s = std::sin(rad);
    Mat4 m = IdentityMat4();
    m.m[0]  =  c;
    m.m[2]  = -s;
    m.m[8]  =  s;
    m.m[10] =  c;
    return m;
}

Mat4 MakeTranslation(float tx, float ty, float tz)
{
    Mat4 m = IdentityMat4();
    m.m[12] = tx;
    m.m[13] = ty;
    m.m[14] = tz;
    return m;
}

Mat4 ExtractRotation3x3(const Mat4& g)
{
    Mat4 r = g;
    r.m[3]  = 0.0f;
    r.m[7]  = 0.0f;
    r.m[11] = 0.0f;
    r.m[12] = 0.0f;
    r.m[13] = 0.0f;
    r.m[14] = 0.0f;
    r.m[15] = 1.0f;
    return r;
}

bool IsSkinnedShader(uint16_t shaderId)
{
    return shaderId == 2u || shaderId == 3u || shaderId == 4u || shaderId == 5u;
}

// Decodes up to 4 (palSlot, weight) influences from a raw D3D9 skinned vertex.
int DecodeVertexBlendInfluences(uint16_t shaderId, const uint8_t* rawVertexBytes,
                                int outSlots[4], float outWeights[4])
{
    if (!rawVertexBytes)
        return 0;
    if (shaderId == 2u)
    {
        // Vertex1Blend_Z (stride 48): float4 matid @ +28, float weight @ +44.
        float matid0 = 0.0f;
        float w0 = 1.0f;
        std::memcpy(&matid0, rawVertexBytes + 28u, 4u);
        std::memcpy(&w0, rawVertexBytes + 44u, 4u);
        if (!std::isfinite(w0) || w0 <= 0.0f)
            w0 = 1.0f;
        const int slot = std::isfinite(matid0) ? static_cast<int>(std::lround(matid0 / 6.0f)) : 0;
        outSlots[0] = (slot >= 0 && slot < static_cast<int>(kMaxVehicleBonePalette)) ? slot : 0;
        outWeights[0] = 1.0f;
        return 1;
    }
    if (shaderId == 4u)
    {
        // Vertex4Blend_Z (stride 60): float4 matid @ +28, float4 weight @ +44.
        float matids[4] = {};
        float weights[4] = {};
        std::memcpy(matids, rawVertexBytes + 28u, 16u);
        std::memcpy(weights, rawVertexBytes + 44u, 16u);
        int n = 0;
        for (int c = 0; c < 4; ++c)
        {
            if (!std::isfinite(weights[c]) || weights[c] <= 1.0e-5f)
                continue;
            const int slot = std::isfinite(matids[c]) ? static_cast<int>(std::lround(matids[c] / 6.0f)) : 0;
            outSlots[n] = (slot >= 0 && slot < static_cast<int>(kMaxVehicleBonePalette)) ? slot : 0;
            outWeights[n] = weights[c];
            ++n;
        }
        if (n == 0)
        {
            const int slot = std::isfinite(matids[0]) ? static_cast<int>(std::lround(matids[0] / 6.0f)) : 0;
            outSlots[0] = (slot >= 0 && slot < static_cast<int>(kMaxVehicleBonePalette)) ? slot : 0;
            outWeights[0] = 1.0f;
            return 1;
        }
        return n;
    }
    if (shaderId == 3u || shaderId == 5u)
    {
        // Morph skinned variants (stride 32): UBYTE4 matid @ +24, float1 (sh=3) or UBYTE4N (sh=5) @ +28.
        uint8_t mid[4] = {};
        std::memcpy(mid, rawVertexBytes + 24u, 4u);
        if (shaderId == 3u)
        {
            const int slot = static_cast<int>(mid[0]) / 6;
            outSlots[0] = (slot >= 0 && slot < static_cast<int>(kMaxVehicleBonePalette)) ? slot : 0;
            outWeights[0] = 1.0f;
            return 1;
        }
        uint8_t wb[4] = {};
        std::memcpy(wb, rawVertexBytes + 28u, 4u);
        int n = 0;
        for (int c = 0; c < 4; ++c)
        {
            if (wb[c] == 0u)
                continue;
            const int slot = static_cast<int>(mid[c]) / 6;
            outSlots[n] = (slot >= 0 && slot < static_cast<int>(kMaxVehicleBonePalette)) ? slot : 0;
            outWeights[n] = static_cast<float>(wb[c]) / 255.0f;
            ++n;
        }
        if (n == 0)
        {
            outSlots[0] = 0;
            outWeights[0] = 1.0f;
            return 1;
        }
        return n;
    }
    return 0;
}

// Per-palette-slot vertex cluster statistics gathered across a vehicle's draw groups.
struct PaletteClusterStats
{
    uint32_t vertexRefs = 0;
    float weightSum = 0.0f;
    Vec3f weightedSum = {0.0f, 0.0f, 0.0f};
    Vec3f bboxMin = { 1.0e9f,  1.0e9f,  1.0e9f};
    Vec3f bboxMax = {-1.0e9f, -1.0e9f, -1.0e9f};

    Vec3f BoxCenter() const
    {
        if (vertexRefs == 0u)
            return {0.0f, 0.0f, 0.0f};
        return {
            0.5f * (bboxMin.x + bboxMax.x),
            0.5f * (bboxMin.y + bboxMax.y),
            0.5f * (bboxMin.z + bboxMax.z),
        };
    }

    Vec3f Centroid() const
    {
        if (weightSum <= 1.0e-6f)
            return BoxCenter();
        return {weightedSum.x / weightSum, weightedSum.y / weightSum, weightedSum.z / weightSum};
    }
};

void AccumulateGroupSlotClusters(const DpcMesh& mesh, const DpcDrawGroup& dg,
                                 PaletteClusterStats stats[kMaxVehicleBonePalette])
{
    if (!IsSkinnedShader(dg.shaderId) || dg.vbIndex >= mesh.vbs.size() || dg.ibIndex >= mesh.ibs.size())
        return;
    const DpcVertexStream& vb = mesh.vbs[dg.vbIndex];
    const DpcIndexStream& ib = mesh.ibs[dg.ibIndex];
    const uint32_t expectedMinStride = (dg.shaderId == 4u) ? 60u : ((dg.shaderId == 2u) ? 48u : 32u);
    if (vb.stride < expectedMinStride || vb.vertexCount == 0u)
        return;

    std::vector<uint8_t> visited(vb.vertexCount, 0u);
    const uint32_t indexLimit = (dg.primType == PrimitiveTriangleStrip)
        ? (dg.primCount + 2u)
        : (dg.primCount * 3u);
    for (uint32_t i = 0; i < indexLimit && (dg.startIndex + i) < ib.indices.size(); ++i)
    {
        const int32_t vi = dg.baseVertexIndex + static_cast<int32_t>(ib.indices[dg.startIndex + i]);
        if (vi < 0 || static_cast<uint32_t>(vi) >= vb.vertexCount || visited[static_cast<size_t>(vi)])
            continue;
        visited[static_cast<size_t>(vi)] = 1u;

        const uint8_t* raw = vb.bytes.data() + static_cast<size_t>(vi) * vb.stride;
        float pos[3] = {};
        std::memcpy(pos, raw, 12u);
        if (!std::isfinite(pos[0]) || !std::isfinite(pos[1]) || !std::isfinite(pos[2]))
            continue;

        int slots[4] = {};
        float weights[4] = {};
        const int count = DecodeVertexBlendInfluences(dg.shaderId, raw, slots, weights);
        for (int c = 0; c < count; ++c)
        {
            PaletteClusterStats& st = stats[slots[c]];
            ++st.vertexRefs;
            st.weightSum += weights[c];
            st.weightedSum.x += pos[0] * weights[c];
            st.weightedSum.y += pos[1] * weights[c];
            st.weightedSum.z += pos[2] * weights[c];
            if (pos[0] < st.bboxMin.x) st.bboxMin.x = pos[0];
            if (pos[1] < st.bboxMin.y) st.bboxMin.y = pos[1];
            if (pos[2] < st.bboxMin.z) st.bboxMin.z = pos[2];
            if (pos[0] > st.bboxMax.x) st.bboxMax.x = pos[0];
            if (pos[1] > st.bboxMax.y) st.bboxMax.y = pos[1];
            if (pos[2] > st.bboxMax.z) st.bboxMax.z = pos[2];
        }
    }
}

// True when `skel` was populated synthetically with valid local matrices and parentIndex < b,
// false when `skel` comes from retail ParseSkelPayload (where bone.localMatrix holds OriginalNode_Z
// bytes with NaNs and bone.inverseBindMatrix holds the clean globalRest matrix).
bool IsSyntheticLocalHierarchy(const DpcSkel& skel)
{
    if (skel.bones.empty())
        return false;
    if (skel.bones[0].parentIndex != -1)
        return false;
    for (size_t b = 0; b < skel.bones.size(); ++b)
    {
        const DpcSkelBone& bone = skel.bones[b];
        if (bone.parentIndex < -1 || bone.parentIndex >= static_cast<int32_t>(b))
            return false;
        if (!IsFiniteAffineMat4(bone.localMatrix))
            return false;
    }
    return true;
}

void ExtractSkelRestHierarchy(const DpcSkel& skel, std::vector<VehicleBoneInfo>* outBones)
{
    outBones->clear();
    if (skel.bones.empty())
        return;

    const bool syntheticLocal = IsSyntheticLocalHierarchy(skel);
    outBones->resize(skel.bones.size());

    for (size_t b = 0; b < skel.bones.size(); ++b)
    {
        const DpcSkelBone& src = skel.bones[b];
        VehicleBoneInfo& dst = (*outBones)[b];
        dst.boneIndex = static_cast<int32_t>(b);
        dst.nameCrc = src.nameCrc;

        if (syntheticLocal)
        {
            dst.parentIndex = src.parentIndex;
            Mat4 localMat;
            std::memcpy(localMat.m, src.localMatrix, sizeof(localMat.m));
            dst.globalRest = (dst.parentIndex >= 0)
                ? MultiplyMat4(localMat, (*outBones)[static_cast<size_t>(dst.parentIndex)].globalRest)
                : localMat;
            if (IsFiniteAffineMat4(src.inverseBindMatrix))
                std::memcpy(dst.inverseBind.m, src.inverseBindMatrix, sizeof(dst.inverseBind.m));
            else
                InverseMat4(dst.globalRest, &dst.inverseBind);
        }
        else
        {
            // Retail Skel_Z::Load (0x007B4830) + SkinPc_Z (0x0084253C):
            //   - src.inverseBindMatrix is actually the clean globalRest matrix in vehicle object space.
            //   - Bone 0 is SOL (root), Bone 1 is HIPS (chassis child of SOL), Bones 2..N-1 attach under HIPS.
            if (b == 0u)
                dst.parentIndex = -1;
            else if (b == 1u)
                dst.parentIndex = 0;
            else
                dst.parentIndex = 1;

            if (IsFiniteAffineMat4(src.inverseBindMatrix))
                std::memcpy(dst.globalRest.m, src.inverseBindMatrix, sizeof(dst.globalRest.m));
            else
                dst.globalRest = IdentityMat4();
            InverseMat4(dst.globalRest, &dst.inverseBind);
        }

        dst.restHubPos = {dst.globalRest.m[12], dst.globalRest.m[13], dst.globalRest.m[14]};
    }
}

int8_t KnownWheelCornerForCrc(uint32_t crc)
{
    if (crc == kBoneCrcLeftHand  || crc == DpcNameId("DYN_FL"))
        return static_cast<int8_t>(kWheelFrontLeft);  // +X, +Z
    if (crc == kBoneCrcRightHand || crc == DpcNameId("DYN_FR"))
        return static_cast<int8_t>(kWheelFrontRight); // -X, +Z
    if (crc == kBoneCrcLeftFoot  || crc == DpcNameId("DYN_BL"))
        return static_cast<int8_t>(kWheelRearLeft);   // +X, -Z
    if (crc == kBoneCrcRightFoot || crc == DpcNameId("DYN_BR"))
        return static_cast<int8_t>(kWheelRearRight);  // -X, -Z
    return -1;
}

bool IsKnownChassisCrc(uint32_t crc)
{
    return crc == kBoneCrcSol || crc == kBoneCrcHips || crc == kBoneCrcHead ||
           crc == DpcNameId("SPINE") || crc == DpcNameId("SPINE1") || crc == DpcNameId("SPINE2");
}

int32_t MatchPaletteEntryToBone(int32_t palEntry, const PaletteClusterStats& cluster,
                                const std::vector<VehicleBoneInfo>& bones, bool zIsLongAxis)
{
    if (bones.empty())
        return -1;

    // 1. Direct small bone index (used by synthetic tests putting 0..boneCount-1 into bonePalette).
    if (palEntry >= 0 && static_cast<size_t>(palEntry) < bones.size())
        return palEntry;

    const uint32_t crc = static_cast<uint32_t>(palEntry);

    // 2. Direct nameCrc match when populated on DpcSkelBone.
    if (crc != 0u)
    {
        for (size_t b = 0; b < bones.size(); ++b)
        {
            if (bones[b].nameCrc == crc)
                return static_cast<int32_t>(b);
        }
    }

    // 3. Known root / chassis CRCs -> SOL (0) or HIPS (1).
    if (crc == kBoneCrcSol)
        return 0;
    if (IsKnownChassisCrc(crc))
        return (bones.size() > 1u) ? 1 : 0;

    // 4. Known wheel corner CRCs (LEFTHAND/RIGHTHAND/LEFTFOOT/RIGHTFOOT/DYN_*) + 3D vertex cluster proximity.
    const int8_t corner = KnownWheelCornerForCrc(crc);
    const bool hasCluster = (cluster.vertexRefs > 0u);
    const Vec3f targetPos = hasCluster ? cluster.BoxCenter() : Vec3f{0.0f, 0.0f, 0.0f};

    int32_t bestBone = -1;
    float bestDistSq = 1.0e30f;

    const size_t startBone = (bones.size() > 2u) ? 2u : 0u;
    for (size_t b = startBone; b < bones.size(); ++b)
    {
        const Vec3f& hub = bones[b].restHubPos;
        const float lat = zIsLongAxis ? hub.x : hub.z;
        const float lon = zIsLongAxis ? hub.z : hub.x;

        if (corner >= 0)
        {
            const bool wantLeft  = (corner == static_cast<int8_t>(kWheelFrontLeft) ||
                                    corner == static_cast<int8_t>(kWheelRearLeft));
            const bool wantFront = (corner == static_cast<int8_t>(kWheelFrontLeft) ||
                                    corner == static_cast<int8_t>(kWheelFrontRight));
            if ((wantLeft && lat < -0.05f) || (!wantLeft && lat > 0.05f))
                continue;
            if ((wantFront && lon < 0.0f) || (!wantFront && lon > 0.0f))
                continue;
        }

        float score = 0.0f;
        if (hasCluster)
        {
            score = LengthSq3(Sub3(hub, targetPos));
        }
        else if (corner >= 0)
        {
            // Prefer outermost corner wheel hub when no vertex cluster is present in this section.
            score = -(std::fabs(lat) + std::fabs(lon));
        }
        else
        {
            continue;
        }

        if (score < bestDistSq)
        {
            bestDistSq = score;
            bestBone = static_cast<int32_t>(b);
        }
    }

    if (bestBone >= 0)
        return bestBone;

    return (bones.size() > 1u) ? 1 : 0;
}

int32_t FindMeshIndexByLink(const DpcScene& scene, uint32_t linkId)
{
    if (linkId == 0u)
        return -1;
    for (size_t i = 0; i < scene.meshes.size(); ++i)
    {
        if (scene.meshes[i].linkId == linkId)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t FindSkinIndexByLink(const DpcScene& scene, uint32_t linkId)
{
    if (linkId == 0u)
        return -1;
    for (size_t i = 0; i < scene.skins.size(); ++i)
    {
        if (scene.skins[i].linkId == linkId)
            return static_cast<int32_t>(i);
    }
    return -1;
}

int32_t FindSkelIndexForModel(const DpcScene& scene, const DpcLod* lod, const DpcSkin* skin)
{
    const uint32_t candidates[3] = {
        lod ? lod->skelLinkId : 0u,
        skin ? skin->header.datasLinkId : 0u,
        lod ? lod->header.datasLinkId : 0u,
    };
    for (int c = 0; c < 3; ++c)
    {
        if (candidates[c] == 0u)
            continue;
        for (size_t i = 0; i < scene.skels.size(); ++i)
        {
            if (scene.skels[i].linkId == candidates[c])
                return static_cast<int32_t>(i);
        }
    }
    if (skin && skin->header.nameCrc != 0u)
    {
        for (size_t i = 0; i < scene.skels.size(); ++i)
        {
            if (scene.skels[i].nameCrc == skin->header.nameCrc)
                return static_cast<int32_t>(i);
        }
    }
    return -1;
}

void SafeSampleTerrain(TerrainSampleFn fn, void* user, float x, float z,
                       float* outY, Vec3f* outNormal, bool* outOnRoad)
{
    float y = 0.0f;
    Vec3f n = {0.0f, 1.0f, 0.0f};
    bool road = true;
    if (fn)
    {
        fn(x, z, &y, &n, &road, user);
        if (!std::isfinite(y))
            y = 0.0f;
        n = Normalize3(n, {0.0f, 1.0f, 0.0f});
        if (n.y < 0.0f)
            n = Scale3(n, -1.0f);
    }
    if (outY)
        *outY = y;
    if (outNormal)
        *outNormal = n;
    if (outOnRoad)
        *outOnRoad = road;
}

void RebuildVehicleChassisBasis(VehicleState* s)
{
    const float sh = std::sin(s->headingRad);
    const float ch = std::cos(s->headingRad);
    const Vec3f flatForward = {sh, 0.0f, ch};
    const Vec3f worldUp     = {0.0f, 1.0f, 0.0f};

    const float cp = std::cos(s->pitchRad);
    const float sp = std::sin(s->pitchRad);
    const Vec3f pitchedFwd = Normalize3({flatForward.x * cp, sp, flatForward.z * cp}, flatForward);
    const Vec3f baseLeft   = Normalize3(Cross3(worldUp, pitchedFwd), {ch, 0.0f, -sh});
    const Vec3f baseUp     = Normalize3(Cross3(pitchedFwd, baseLeft), worldUp);

    const float totalRoll = s->rollRad + s->bikeLeanRad;
    const float cr = std::cos(totalRoll);
    const float sr = std::sin(totalRoll);

    s->forward = pitchedFwd;
    s->left    = Normalize3(Sub3(Scale3(baseLeft, cr), Scale3(baseUp, sr)), baseLeft);
    s->up      = Normalize3(Cross3(s->forward, s->left), baseUp);
}

void SyncEngineCameraRecord(ChaseCameraEngineView* ev, const ChaseCameraState& cam)
{
    if (!ev)
        return;
    std::memset(ev->camObj, 0, sizeof(ev->camObj));
    std::memset(ev->camData, 0, sizeof(ev->camData));

    const uint8_t* dataPtr = ev->camData;
    std::memcpy(ev->camObj + 0x98u, &dataPtr, sizeof(dataPtr));

    std::memcpy(ev->camData + 0x728u, &cam.nearZ, sizeof(float));
    std::memcpy(ev->camData + 0x730u, &cam.farZ, sizeof(float));
    std::memcpy(ev->camData + 0x758u, cam.cameraWorldMatrix.m, sizeof(cam.cameraWorldMatrix.m));
    std::memcpy(ev->camData + 0x798u, cam.viewMatrix.m, sizeof(cam.viewMatrix.m));
    std::memcpy(ev->camData + 0x82Cu, &cam.eye, sizeof(Vec3f));
}

alignas(16) ChaseCameraEngineView g_activeChaseCameraView;
bool g_hasActiveChaseCameraView = false;

} // namespace

// ---------------------------------------------------------------------------------------------------------
// 1. BuildVehicleCatalog & Bone Hierarchy / Slot-19 Skinning
// ---------------------------------------------------------------------------------------------------------

bool BuildVehicleCatalog(const DpcScene& vehScene, VehicleCatalog* out)
{
    if (!out)
        return false;
    out->vehicles.clear();

    struct CandidateSpec
    {
        int32_t lodIndex = -1;
        int32_t skinIndex = -1;
        int32_t skelIndex = -1;
        std::vector<uint32_t> meshIndices;
        bool fromSkinOrLod = false;
    };

    std::vector<CandidateSpec> candidates;
    std::vector<uint8_t> claimedSkins(vehScene.skins.size(), 0u);
    std::vector<uint8_t> claimedMeshes(vehScene.meshes.size(), 0u);

    auto meshVertexTotal = [&](uint32_t mi) -> uint32_t {
        const DpcMesh& m = vehScene.meshes[mi];
        if (!m.bodyLoaded)
            return 0u;
        uint32_t total = 0u;
        for (size_t v = 0; v < m.vbs.size(); ++v)
            total += m.vbs[v].vertexCount;
        if (total == 0u)
            total = static_cast<uint32_t>(m.cpuPoints.size());
        return total;
    };

    // Pass A: Enumerate Lod_Z records -> pick highest-detail loaded Skin_Z or Mesh_Z part.
    for (size_t li = 0; li < vehScene.lods.size(); ++li)
    {
        const DpcLod& lod = vehScene.lods[li];
        int32_t bestSkinIdx = -1;
        int32_t bestDirectMeshIdx = -1;
        uint32_t bestVerts = 0u;

        for (size_t pi = 0; pi < lod.partLinkIds.size(); ++pi)
        {
            const uint32_t partLink = lod.partLinkIds[pi];
            const int32_t sIdx = FindSkinIndexByLink(vehScene, partLink);
            if (sIdx >= 0)
            {
                const DpcSkin& sk = vehScene.skins[static_cast<size_t>(sIdx)];
                uint32_t skinVerts = 0u;
                for (size_t m = 0; m < sk.meshLinkIds.size(); ++m)
                {
                    const int32_t mIdx = FindMeshIndexByLink(vehScene, sk.meshLinkIds[m]);
                    if (mIdx >= 0)
                        skinVerts += meshVertexTotal(static_cast<uint32_t>(mIdx));
                }
                if (skinVerts > bestVerts)
                {
                    bestVerts = skinVerts;
                    bestSkinIdx = sIdx;
                    bestDirectMeshIdx = -1;
                }
                continue;
            }

            const int32_t mIdx = FindMeshIndexByLink(vehScene, partLink);
            if (mIdx >= 0)
            {
                const uint32_t mv = meshVertexTotal(static_cast<uint32_t>(mIdx));
                if (mv > bestVerts)
                {
                    bestVerts = mv;
                    bestDirectMeshIdx = mIdx;
                    bestSkinIdx = -1;
                }
            }
        }

        if (bestSkinIdx >= 0)
        {
            if (claimedSkins[static_cast<size_t>(bestSkinIdx)])
                continue; // Deduplicate LODs sharing the exact same Skin_Z (e.g. VEH.DPC LOD[12] & LOD[13])
            claimedSkins[static_cast<size_t>(bestSkinIdx)] = 1u;

            const DpcSkin& sk = vehScene.skins[static_cast<size_t>(bestSkinIdx)];
            CandidateSpec spec;
            spec.lodIndex = static_cast<int32_t>(li);
            spec.skinIndex = bestSkinIdx;
            spec.skelIndex = FindSkelIndexForModel(vehScene, &lod, &sk);
            spec.fromSkinOrLod = true;
            for (size_t m = 0; m < sk.meshLinkIds.size(); ++m)
            {
                const int32_t mIdx = FindMeshIndexByLink(vehScene, sk.meshLinkIds[m]);
                if (mIdx >= 0 && vehScene.meshes[static_cast<size_t>(mIdx)].bodyLoaded)
                {
                    spec.meshIndices.push_back(static_cast<uint32_t>(mIdx));
                    claimedMeshes[static_cast<size_t>(mIdx)] = 1u;
                }
            }
            if (!spec.meshIndices.empty())
                candidates.push_back(spec);
        }
        else if (bestDirectMeshIdx >= 0 && !claimedMeshes[static_cast<size_t>(bestDirectMeshIdx)])
        {
            claimedMeshes[static_cast<size_t>(bestDirectMeshIdx)] = 1u;
            CandidateSpec spec;
            spec.lodIndex = static_cast<int32_t>(li);
            spec.skelIndex = FindSkelIndexForModel(vehScene, &lod, nullptr);
            spec.meshIndices.push_back(static_cast<uint32_t>(bestDirectMeshIdx));
            spec.fromSkinOrLod = true;
            candidates.push_back(spec);
        }
    }

    // Pass B: Enumerate any unclaimed Skin_Z records (such as P_MOTO.DPC where Lod_Z::partLinkIds is empty).
    for (size_t si = 0; si < vehScene.skins.size(); ++si)
    {
        if (claimedSkins[si])
            continue;
        const DpcSkin& sk = vehScene.skins[si];
        CandidateSpec spec;
        spec.skinIndex = static_cast<int32_t>(si);
        spec.skelIndex = FindSkelIndexForModel(vehScene, nullptr, &sk);
        spec.fromSkinOrLod = true;
        if (! vehScene.lods.empty() && vehScene.lods.size() == 1u && vehScene.lods[0].partLinkIds.empty())
            spec.lodIndex = 0;

        for (size_t m = 0; m < sk.meshLinkIds.size(); ++m)
        {
            const int32_t mIdx = FindMeshIndexByLink(vehScene, sk.meshLinkIds[m]);
            if (mIdx >= 0 && !claimedMeshes[static_cast<size_t>(mIdx)] &&
                vehScene.meshes[static_cast<size_t>(mIdx)].bodyLoaded)
            {
                spec.meshIndices.push_back(static_cast<uint32_t>(mIdx));
                claimedMeshes[static_cast<size_t>(mIdx)] = 1u;
            }
        }
        if (!spec.meshIndices.empty())
        {
            claimedSkins[si] = 1u;
            candidates.push_back(spec);
        }
    }

    // Pass C: Enumerate unclaimed standalone Mesh_Z objects that have full playable vehicle proportions.
    for (size_t mi = 0; mi < vehScene.meshes.size(); ++mi)
    {
        if (claimedMeshes[mi])
            continue;
        const DpcMesh& m = vehScene.meshes[mi];
        if (m.isVehiclePart || !m.bodyLoaded || !m.hasBounds || meshVertexTotal(static_cast<uint32_t>(mi)) < 12u)
            continue;
        CandidateSpec spec;
        spec.meshIndices.push_back(static_cast<uint32_t>(mi));
        spec.fromSkinOrLod = false;
        candidates.push_back(spec);
    }

    // Evaluate each candidate's bounds, playable vehicle filter, wheel/bone classification, and section palettes.
    for (size_t ci = 0; ci < candidates.size(); ++ci)
    {
        const CandidateSpec& spec = candidates[ci];
        Vec3f bmin = { 1.0e9f,  1.0e9f,  1.0e9f};
        Vec3f bmax = {-1.0e9f, -1.0e9f, -1.0e9f};
        bool hasBounds = false;
        bool hasSkinnedGroup = false;
        uint32_t totalVerts = 0u;
        uint32_t totalTris  = 0u;

        for (size_t i = 0; i < spec.meshIndices.size(); ++i)
        {
            const DpcMesh& m = vehScene.meshes[spec.meshIndices[i]];
            totalVerts += meshVertexTotal(spec.meshIndices[i]);
            for (size_t g = 0; g < m.groups.size(); ++g)
            {
                totalTris += m.groups[g].primCount;
                if (IsSkinnedShader(m.groups[g].shaderId))
                    hasSkinnedGroup = true;
            }
            if (m.hasBounds)
            {
                if (m.bboxMin.x < bmin.x) bmin.x = m.bboxMin.x;
                if (m.bboxMin.y < bmin.y) bmin.y = m.bboxMin.y;
                if (m.bboxMin.z < bmin.z) bmin.z = m.bboxMin.z;
                if (m.bboxMax.x > bmax.x) bmax.x = m.bboxMax.x;
                if (m.bboxMax.y > bmax.y) bmax.y = m.bboxMax.y;
                if (m.bboxMax.z > bmax.z) bmax.z = m.bboxMax.z;
                hasBounds = true;
            }
        }

        if (!hasBounds || totalVerts < 12u)
            continue;
        if (!std::isfinite(bmin.x) || !std::isfinite(bmin.y) || !std::isfinite(bmin.z) ||
            !std::isfinite(bmax.x) || !std::isfinite(bmax.y) || !std::isfinite(bmax.z))
            continue;

        const float spanX = bmax.x - bmin.x;
        const float spanY = bmax.y - bmin.y;
        const float spanZ = bmax.z - bmin.z;
        const bool zIsLongAxis = (spanZ >= spanX);
        const float width  = zIsLongAxis ? spanX : spanZ;
        const float length = zIsLongAxis ? spanZ : spanX;
        const float height = spanY;

        // Filter out detached small sub-parts (e.g. 0.40 m suspension struts, single off-center tires, half-bumpers).
        if (length < 1.40f || length > 8.50f || width < 0.45f || width > 5.20f || height < 0.65f || height > 5.00f)
            continue;
        if (length < 1.12f * height)
            continue;

        if (!spec.fromSkinOrLod && !hasSkinnedGroup)
        {
            const float latCenter = zIsLongAxis ? (0.5f * (bmin.x + bmax.x)) : (0.5f * (bmin.z + bmax.z));
            const float lonMin    = zIsLongAxis ? bmin.z : bmin.x;
            const float lonMax    = zIsLongAxis ? bmax.z : bmax.x;
            // Complete standalone vehicles sit near ground level, are laterally centered, and span front & rear.
            if (bmin.y > 0.40f || std::fabs(latCenter) > 0.25f * width || lonMin > -0.35f || lonMax < 0.35f)
                continue;
        }

        VehicleModel vm;
        vm.lodIndex  = spec.lodIndex;
        vm.skinIndex = spec.skinIndex;
        vm.skelIndex = spec.skelIndex;
        vm.lodLinkId  = (spec.lodIndex >= 0)  ? vehScene.lods[static_cast<size_t>(spec.lodIndex)].linkId   : 0u;
        vm.skinLinkId = (spec.skinIndex >= 0) ? vehScene.skins[static_cast<size_t>(spec.skinIndex)].linkId : 0u;
        vm.skelLinkId = (spec.skelIndex >= 0) ? vehScene.skels[static_cast<size_t>(spec.skelIndex)].linkId : 0u;
        vm.meshIndices = spec.meshIndices;
        for (size_t i = 0; i < spec.meshIndices.size(); ++i)
            vm.meshLinkIds.push_back(vehScene.meshes[spec.meshIndices[i]].linkId);
        vm.totalVertices = totalVerts;
        vm.totalTriangles = totalTris;
        vm.bboxMin = bmin;
        vm.bboxMax = bmax;
        vm.dimensions = {width, height, length};
        vm.groundClearanceOffsetY = -bmin.y;
        vm.usesSkinning = hasSkinnedGroup;
        vm.isTwoWheeler = (width <= 1.15f && length >= 1.8f * width);

        // Default forward axis before checking wheel bone asymmetry.
        vm.forwardAxis = zIsLongAxis ? Vec3f{0.0f, 0.0f, 1.0f} : Vec3f{1.0f, 0.0f, 0.0f};
        vm.forwardYawOffsetRad = zIsLongAxis ? 0.0f : -kHalfPi;

        // Gather per-palette-slot vertex clusters across all draw groups of the vehicle.
        PaletteClusterStats globalSlotStats[kMaxVehicleBonePalette];
        for (size_t mi = 0; mi < vm.meshIndices.size(); ++mi)
        {
            const DpcMesh& mesh = vehScene.meshes[vm.meshIndices[mi]];
            for (size_t gi = 0; gi < mesh.groups.size(); ++gi)
                AccumulateGroupSlotClusters(mesh, mesh.groups[gi], globalSlotStats);
        }

        for (const VehicleRig& rig : vehScene.vehicleRigs)
        {
            if (vm.lodLinkId != 0u && rig.lodLinkId == vm.lodLinkId)
                vm.rig = rig;
        }

        const DpcSkin* skin = (vm.skinIndex >= 0) ? &vehScene.skins[static_cast<size_t>(vm.skinIndex)] : nullptr;
        const DpcSkel* skel = (vm.skelIndex >= 0) ? &vehScene.skels[static_cast<size_t>(vm.skelIndex)] : nullptr;

        if (skel && !skel->bones.empty())
        {
            ExtractSkelRestHierarchy(*skel, &vm.classifiedBones);
            vm.usesSynthesizedPaletteBones = false;

            // Resolve section palettes (applying SkinPc_Z 0x0084566C -1 inherit / -2 stop semantics).
            for (size_t mi = 0; mi < vm.meshIndices.size(); ++mi)
            {
                const DpcMesh& mesh = vehScene.meshes[vm.meshIndices[mi]];
                const DpcSkinMeshBinding* binding = nullptr;
                if (skin)
                {
                    for (size_t bi = 0; bi < skin->bindings.size(); ++bi)
                    {
                        if (skin->bindings[bi].meshLinkId == mesh.linkId)
                        {
                            binding = &skin->bindings[bi];
                            break;
                        }
                    }
                    if (!binding && mi < skin->bindings.size())
                        binding = &skin->bindings[mi];
                }

                int32_t inheritedPal[kMaxVehicleBonePalette];
                for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
                    inheritedPal[k] = -1;

                for (size_t gi = 0; gi < mesh.groups.size(); ++gi)
                {
                    PaletteClusterStats groupStats[kMaxVehicleBonePalette];
                    AccumulateGroupSlotClusters(mesh, mesh.groups[gi], groupStats);

                    if (binding && gi < binding->sections.size())
                    {
                        const DpcSkinSection& sec = binding->sections[gi];
                        for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
                        {
                            if (sec.bonePalette[k] == -2)
                                break;
                            if (sec.bonePalette[k] != -1)
                                inheritedPal[k] = sec.bonePalette[k];
                        }
                    }

                    VehicleSectionPaletteMap map;
                    map.meshLinkId = mesh.linkId;
                    map.localMeshIndex = static_cast<uint32_t>(mi);
                    map.groupIndex = static_cast<uint32_t>(gi);

                    for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
                    {
                        const PaletteClusterStats& st =
                            (groupStats[k].vertexRefs > 0u) ? groupStats[k] : globalSlotStats[k];
                        if (inheritedPal[k] != -1)
                        {
                            map.slotToBone[k] =
                                MatchPaletteEntryToBone(inheritedPal[k], st, vm.classifiedBones, zIsLongAxis);
                        }
                        else if (k < vm.classifiedBones.size())
                        {
                            map.slotToBone[k] = static_cast<int32_t>(k);
                        }
                        else
                        {
                            map.slotToBone[k] = (vm.classifiedBones.size() > 1u) ? 1 : 0;
                        }

                        // Propagate known CRC onto the matched bone if ParseSkelPayload left nameCrc == 0.
                        const int32_t bIdx = map.slotToBone[k];
                        if (inheritedPal[k] != -1 && bIdx >= 0 &&
                            static_cast<size_t>(bIdx) < vm.classifiedBones.size() &&
                            vm.classifiedBones[static_cast<size_t>(bIdx)].nameCrc == 0u)
                        {
                            vm.classifiedBones[static_cast<size_t>(bIdx)].nameCrc =
                                static_cast<uint32_t>(inheritedPal[k]);
                        }
                    }
                    vm.sectionPalettes.push_back(map);
                }
            }

            // Classify wheel, steering, and suspension bones from matched CRCs + 3D rest hub positions.
            for (size_t b = 0; b < vm.classifiedBones.size(); ++b)
            {
                const int8_t c = KnownWheelCornerForCrc(vm.classifiedBones[b].nameCrc);
                if (c >= 0 && vm.wheelSpinBones[c] < 0)
                    vm.wheelSpinBones[c] = static_cast<int32_t>(b);
            }

            if (vm.isTwoWheeler)
            {
                int32_t bestFront = vm.wheelSpinBones[kWheelFrontLeft];
                int32_t bestRear  = vm.wheelSpinBones[kWheelRearLeft];
                float bestFrontLon = 0.15f;
                float bestRearLon  = -0.15f;
                for (size_t b = 1; b < vm.classifiedBones.size(); ++b)
                {
                    const Vec3f& hub = vm.classifiedBones[b].restHubPos;
                    const float lon = zIsLongAxis ? hub.z : hub.x;
                    if (bestFront < 0 && lon > bestFrontLon)
                    {
                        bestFrontLon = lon;
                        bestFront = static_cast<int32_t>(b);
                    }
                    if (bestRear < 0 && lon < bestRearLon)
                    {
                        bestRearLon = lon;
                        bestRear = static_cast<int32_t>(b);
                    }
                }
                vm.wheelSpinBones[kWheelFrontLeft]  = bestFront;
                vm.wheelSpinBones[kWheelFrontRight] = -1;
                vm.wheelSpinBones[kWheelRearLeft]   = bestRear;
                vm.wheelSpinBones[kWheelRearRight]  = -1;
            }
            else
            {
                // Fill any remaining 4-corner wheel slots by outermost quadrant hub position.
                for (int corner = 0; corner < 4; ++corner)
                {
                    if (vm.wheelSpinBones[corner] >= 0)
                        continue;
                    const bool wantLeft  = (corner == static_cast<int>(kWheelFrontLeft) ||
                                            corner == static_cast<int>(kWheelRearLeft));
                    const bool wantFront = (corner == static_cast<int>(kWheelFrontLeft) ||
                                            corner == static_cast<int>(kWheelFrontRight));
                    int32_t bestB = -1;
                    float bestScore = 0.25f;
                    for (size_t b = 1; b < vm.classifiedBones.size(); ++b)
                    {
                        const Vec3f& hub = vm.classifiedBones[b].restHubPos;
                        const float lat = zIsLongAxis ? hub.x : hub.z;
                        const float lon = zIsLongAxis ? hub.z : hub.x;
                        if ((wantLeft ? lat : -lat) < 0.15f || (wantFront ? lon : -lon) < 0.25f)
                            continue;
                        // Exclude rear exhaust tips far behind the main axle (> 0.80 * halfLength with tiny radius).
                        if (std::fabs(lon) > 0.42f * length && std::fabs(lat) < 0.30f * width)
                            continue;
                        const float score = std::fabs(lat) + std::fabs(lon);
                        if (score > bestScore)
                        {
                            bestScore = score;
                            bestB = static_cast<int32_t>(b);
                        }
                    }
                    vm.wheelSpinBones[corner] = bestB;
                }
            }
        }
        else if (vm.usesSkinning)
        {
            // Legacy .07 skinned vehicle without parsed Skel_Z bones (e.g. retail P_MOTO.DPC):
            // synthesize virtual palette bones directly from the mesh's palette-slot vertex clusters!
            vm.usesSynthesizedPaletteBones = true;
            uint32_t maxSlotPlusOne = 1u;
            for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
            {
                if (globalSlotStats[k].vertexRefs > 0u)
                    maxSlotPlusOne = k + 1u;
            }
            vm.classifiedBones.resize(maxSlotPlusOne);
            for (uint32_t k = 0; k < maxSlotPlusOne; ++k)
            {
                VehicleBoneInfo& bi = vm.classifiedBones[k];
                bi.boneIndex = static_cast<int32_t>(k);
                bi.parentIndex = (k == 0u) ? -1 : 0;
                bi.nameCrc = (k == 0u) ? kBoneCrcHips : 0u;
                bi.restHubPos = (k == 0u) ? Vec3f{0.0f, 0.0f, 0.0f} : globalSlotStats[k].BoxCenter();
                bi.globalRest = MakeTranslation(bi.restHubPos.x, bi.restHubPos.y, bi.restHubPos.z);
                bi.inverseBind = MakeTranslation(-bi.restHubPos.x, -bi.restHubPos.y, -bi.restHubPos.z);
            }

            for (size_t mi = 0; mi < vm.meshIndices.size(); ++mi)
            {
                const DpcMesh& mesh = vehScene.meshes[vm.meshIndices[mi]];
                for (size_t gi = 0; gi < mesh.groups.size(); ++gi)
                {
                    VehicleSectionPaletteMap map;
                    map.meshLinkId = mesh.linkId;
                    map.localMeshIndex = static_cast<uint32_t>(mi);
                    map.groupIndex = static_cast<uint32_t>(gi);
                    for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
                        map.slotToBone[k] = (k < maxSlotPlusOne) ? static_cast<int32_t>(k) : 0;
                    vm.sectionPalettes.push_back(map);
                }
            }

            if (vm.isTwoWheeler)
            {
                int32_t frontSlot = -1, rearSlot = -1;
                float bestFrontZ = 0.15f, bestRearZ = -0.15f;
                for (uint32_t k = 1u; k < maxSlotPlusOne; ++k)
                {
                    if (globalSlotStats[k].vertexRefs == 0u)
                        continue;
                    const float lon = zIsLongAxis ? vm.classifiedBones[k].restHubPos.z
                                                  : vm.classifiedBones[k].restHubPos.x;
                    if (lon > bestFrontZ)
                    {
                        bestFrontZ = lon;
                        frontSlot = static_cast<int32_t>(k);
                    }
                    if (lon < bestRearZ)
                    {
                        bestRearZ = lon;
                        rearSlot = static_cast<int32_t>(k);
                    }
                }
                vm.wheelSpinBones[kWheelFrontLeft] = frontSlot;
                vm.wheelSpinBones[kWheelRearLeft]  = rearSlot;
            }
            else
            {
                for (uint32_t k = 1u; k < maxSlotPlusOne; ++k)
                {
                    if (globalSlotStats[k].vertexRefs == 0u)
                        continue;
                    const Vec3f& hub = vm.classifiedBones[k].restHubPos;
                    const float lat = zIsLongAxis ? hub.x : hub.z;
                    const float lon = zIsLongAxis ? hub.z : hub.x;
                    if (std::fabs(lat) < 0.1f || std::fabs(lon) < 0.15f)
                        continue;
                    const uint32_t c = (lon >= 0.0f)
                        ? ((lat > 0.0f) ? kWheelFrontLeft : kWheelFrontRight)
                        : ((lat > 0.0f) ? kWheelRearLeft  : kWheelRearRight);
                    if (vm.wheelSpinBones[c] < 0)
                        vm.wheelSpinBones[c] = static_cast<int32_t>(k);
                }
            }
        }

        // Populate steering & suspension bone roles (checking for dedicated parent knuckle/arm bones first).
        for (uint32_t c = 0; c < kVehicleWheelCount; ++c)
        {
            const int32_t wb = vm.wheelSpinBones[c];
            if (wb < 0 || static_cast<size_t>(wb) >= vm.classifiedBones.size())
                continue;

            VehicleBoneInfo& wInfo = vm.classifiedBones[static_cast<size_t>(wb)];
            wInfo.cornerIndex = static_cast<int8_t>(c);
            wInfo.isWheelSpin = true;

            int32_t steerBone = wb;
            int32_t suspBone  = wb;
            const int32_t par = wInfo.parentIndex;
            if (par > 1 && static_cast<size_t>(par) < vm.classifiedBones.size())
            {
                VehicleBoneInfo& pInfo = vm.classifiedBones[static_cast<size_t>(par)];
                if (LengthSq3(Sub3(pInfo.restHubPos, wInfo.restHubPos)) < 0.65f * 0.65f)
                {
                    pInfo.cornerIndex = static_cast<int8_t>(c);
                    steerBone = par;
                    suspBone  = par;
                }
            }

            vm.suspBones[c] = suspBone;
            vm.classifiedBones[static_cast<size_t>(suspBone)].isSuspension = true;

            if (c == kWheelFrontLeft || c == kWheelFrontRight)
            {
                vm.steerBones[c] = steerBone;
                vm.classifiedBones[static_cast<size_t>(steerBone)].isSteering = true;
            }
        }

        // Compute wheelHubRestPos, wheelbase, trackWidth, and wheelRadius from classified wheels or bbox proportions.
        float radiusSum = 0.0f;
        uint32_t radiusCount = 0u;
        for (uint32_t c = 0; c < kVehicleWheelCount; ++c)
        {
            const int32_t wb = vm.wheelSpinBones[c];
            if (wb >= 0 && static_cast<size_t>(wb) < vm.classifiedBones.size())
            {
                vm.wheelHubRestPos[c] = vm.classifiedBones[static_cast<size_t>(wb)].restHubPos;
                const float rFromGround = vm.wheelHubRestPos[c].y - vm.bboxMin.y;
                if (rFromGround >= 0.18f && rFromGround <= 1.25f)
                {
                    radiusSum += rFromGround;
                    ++radiusCount;
                }
            }
        }

        if (vm.isTwoWheeler)
        {
            const int32_t fb = vm.wheelSpinBones[kWheelFrontLeft];
            const int32_t rb = vm.wheelSpinBones[kWheelRearLeft];
            if (fb >= 0 && rb >= 0)
            {
                const float fLon = zIsLongAxis ? vm.wheelHubRestPos[kWheelFrontLeft].z : vm.wheelHubRestPos[kWheelFrontLeft].x;
                const float rLon = zIsLongAxis ? vm.wheelHubRestPos[kWheelRearLeft].z  : vm.wheelHubRestPos[kWheelRearLeft].x;
                vm.wheelbase = ClampF(std::fabs(fLon - rLon), 1.15f, length * 0.92f);
                vm.wheelHubRestPos[kWheelFrontRight] = vm.wheelHubRestPos[kWheelFrontLeft];
                vm.wheelHubRestPos[kWheelRearRight]  = vm.wheelHubRestPos[kWheelRearLeft];
            }
            else
            {
                vm.wheelbase = ClampF(length * 0.66f, 1.20f, 2.20f);
            }
            vm.trackWidth = ClampF(width * 0.25f, 0.16f, 0.45f);
            vm.wheelRadius = (radiusCount > 0u) ? (radiusSum / static_cast<float>(radiusCount))
                                                : ClampF(height * 0.29f, 0.28f, 0.48f);
        }
        else
        {
            const bool hasAll4 = (vm.wheelSpinBones[0] >= 0 && vm.wheelSpinBones[1] >= 0 &&
                                  vm.wheelSpinBones[2] >= 0 && vm.wheelSpinBones[3] >= 0);
            if (hasAll4)
            {
                const float frontZ = 0.5f * ((zIsLongAxis ? vm.wheelHubRestPos[0].z : vm.wheelHubRestPos[0].x) +
                                             (zIsLongAxis ? vm.wheelHubRestPos[1].z : vm.wheelHubRestPos[1].x));
                const float rearZ  = 0.5f * ((zIsLongAxis ? vm.wheelHubRestPos[2].z : vm.wheelHubRestPos[2].x) +
                                             (zIsLongAxis ? vm.wheelHubRestPos[3].z : vm.wheelHubRestPos[3].x));
                const float leftX  = 0.5f * ((zIsLongAxis ? vm.wheelHubRestPos[0].x : vm.wheelHubRestPos[0].z) +
                                             (zIsLongAxis ? vm.wheelHubRestPos[2].x : vm.wheelHubRestPos[2].z));
                const float rightX = 0.5f * ((zIsLongAxis ? vm.wheelHubRestPos[1].x : vm.wheelHubRestPos[1].z) +
                                             (zIsLongAxis ? vm.wheelHubRestPos[3].x : vm.wheelHubRestPos[3].z));
                vm.wheelbase  = ClampF(std::fabs(frontZ - rearZ), 1.30f, length);
                vm.trackWidth = ClampF(std::fabs(rightX - leftX), 0.80f, width);
                if (frontZ < rearZ)
                {
                    vm.forwardAxis = Scale3(vm.forwardAxis, -1.0f);
                    vm.forwardYawOffsetRad = WrapAnglePi(vm.forwardYawOffsetRad + kPi);
                }
            }
            else
            {
                vm.wheelbase  = ClampF(length * 0.62f, 1.60f, 4.20f);
                vm.trackWidth = ClampF(width * 0.78f, 1.00f, 3.80f);
            }
            vm.wheelRadius = (radiusCount > 0u) ? (radiusSum / static_cast<float>(radiusCount))
                                                : ClampF(height * 0.24f, 0.30f, 0.95f);
        }

        out->vehicles.push_back(vm);
    }

    return !out->vehicles.empty();
}

uint32_t GetVehicleSkinMatrixCount(const VehicleModel& model, const DpcSkel* skel)
{
    if (skel && !skel->bones.empty())
        return static_cast<uint32_t>(skel->bones.size());
    if (!model.classifiedBones.empty())
        return static_cast<uint32_t>(model.classifiedBones.size());
    return 1u;
}

VehicleRigInput MakeVehicleRigInput(const VehicleModel& model, float steerRad,
                                    const float (&wheelSpinRad)[kVehicleMaxWheels],
                                    const float (&suspOffset)[kVehicleMaxWheels])
{
    VehicleRigInput in;
    in.steerRad = steerRad;
    for (uint32_t c = 0u; c < kVehicleMaxWheels; ++c)
    {
        in.wheelSpinRad[c] = wheelSpinRad[c];
        in.suspOffset[c] = suspOffset[c];
    }
    if (model.isTwoWheeler)
    {
        // The state simulates four contact points; a bike's wheels are the means of each pair.
        for (int c = 0; c < 4; c += 2)
        {
            in.wheelSpinRad[c] = in.wheelSpinRad[c + 1] = 0.5f * (wheelSpinRad[c] + wheelSpinRad[c + 1]);
            in.suspOffset[c] = in.suspOffset[c + 1] = 0.5f * (suspOffset[c] + suspOffset[c + 1]);
        }
    }
    return in;
}

namespace
{
bool g_headlights = false;
}

void SetVehicleHeadlights(bool on)
{
    g_headlights = on;
}

bool VehicleHeadlights()
{
    return g_headlights;
}

VehicleRigInput MakeDrawnRigInput(const VehicleModel& model, const VehicleState& state)
{
    const DrawnVehicle& d = state.drawn;
    VehicleRigInput in = MakeVehicleRigInput(model, d.ready ? d.steerRad[0] : state.steerAngleRad, state.wheelSpinRad,
                                             d.ready ? state.drawnTravel : state.suspTravel);
    if (d.ready)
        in.frontRightExtraRad = d.steerRad[1] - d.steerRad[0];
    return in;
}

bool EvalVehicleBonePalette(const VehicleModel& model, const DpcSkel* skel, float steerRad,
                            const float (&wheelSpinRad)[kVehicleMaxWheels],
                            const float (&suspOffset)[kVehicleMaxWheels], Mat4* outSkinMatrices,
                            const VehicleRigInput* rigInput)
{
    if (!outSkinMatrices)
        return false;

    std::vector<VehicleBoneInfo> tempBones;
    const std::vector<VehicleBoneInfo>* bonesPtr = &model.classifiedBones;
    if (skel && !skel->bones.empty() && model.classifiedBones.size() != skel->bones.size())
    {
        ExtractSkelRestHierarchy(*skel, &tempBones);
        bonesPtr = &tempBones;
    }

    if (bonesPtr->empty())
    {
        outSkinMatrices[0] = IdentityMat4();
        return true;
    }

    const std::vector<VehicleBoneInfo>& bones = *bonesPtr;
    const size_t boneCount = bones.size();
    if (!model.rig.parts.empty())
    {
        // The skinned mesh holds every part in rest pose, bound to the part's bone.
        const std::vector<VehicleRigPart>& parts = model.rig.parts;
        std::vector<VehiclePartPose> rest(parts.size()), posed(parts.size());
        VehicleRigInput input;
        EvalVehicleRig(model.rig, input, rest.data());
        input = rigInput ? *rigInput : MakeVehicleRigInput(model, steerRad, wheelSpinRad, suspOffset);
        EvalVehicleRig(model.rig, input, posed.data());
        for (size_t b = 0; b < boneCount; ++b)
            outSkinMatrices[b] = IdentityMat4();
        for (size_t i = parts.size(); i-- > 0u;) // Two parts on one bone: the first one counts
        {
            Mat4 invRest;
            if (parts[i].boneIndex < boneCount && InverseMat4(rest[i].toChassis, &invRest))
                outSkinMatrices[parts[i].boneIndex] = MultiplyMat4(invRest, posed[i].toChassis);
        }
        return true;
    }
    std::vector<Mat4> animGlobal(boneCount, IdentityMat4());

    // Align vehicle-space articulation delta (+X axle spin, +Y steering kingpin, +Y suspension travel)
    // with model's rest orientation if forwardYawOffsetRad != 0.
    const Mat4 toStdYaw   = MakeRotationY(model.forwardYawOffsetRad);
    const Mat4 fromStdYaw = MakeRotationY(-model.forwardYawOffsetRad);

    for (size_t b = 0; b < boneCount; ++b)
    {
        const VehicleBoneInfo& info = bones[b];
        const int32_t par = info.parentIndex;
        const bool hasValidParent = (par >= 0 && static_cast<size_t>(par) < b);

        // Local rest transform relative to parent: `localRest[b] = globalRest[b] * Inverse(globalRest[parent])`.
        Mat4 localRest = info.globalRest;
        if (hasValidParent)
        {
            Mat4 invParGlobal;
            InverseMat4(bones[static_cast<size_t>(par)].globalRest, &invParGlobal);
            localRest = MultiplyMat4(info.globalRest, invParGlobal);
        }

        Mat4 localDelta = IdentityMat4();
        if ((info.isWheelSpin || info.isSteering || info.isSuspension) &&
            info.cornerIndex >= 0 && info.cornerIndex < static_cast<int8_t>(kVehicleWheelCount))
        {
            const int c = static_cast<int>(info.cornerIndex);
            float spin = wheelSpinRad[c];
            float susp = suspOffset[c];
            if (model.isTwoWheeler)
            {
                if (c == static_cast<int>(kWheelFrontLeft))
                {
                    spin = (wheelSpinRad[1] != 0.0f) ? (0.5f * (wheelSpinRad[0] + wheelSpinRad[1])) : wheelSpinRad[0];
                    susp = (suspOffset[1] != 0.0f) ? (0.5f * (suspOffset[0] + suspOffset[1])) : suspOffset[0];
                }
                else if (c == static_cast<int>(kWheelRearLeft))
                {
                    spin = (wheelSpinRad[3] != 0.0f) ? (0.5f * (wheelSpinRad[2] + wheelSpinRad[3])) : wheelSpinRad[2];
                    susp = (suspOffset[3] != 0.0f) ? (0.5f * (suspOffset[2] + suspOffset[3])) : suspOffset[2];
                }
            }

            Mat4 vehDelta = IdentityMat4();
            if (info.isWheelSpin && std::fabs(spin) > 1.0e-7f)
                vehDelta = MultiplyMat4(vehDelta, MakeRotationX(spin));
            if (info.isSteering && std::fabs(steerRad) > 1.0e-7f)
                vehDelta = MultiplyMat4(vehDelta, MakeRotationY(steerRad));
            if (info.isSuspension && std::fabs(susp) > 1.0e-7f)
                vehDelta = MultiplyMat4(vehDelta, MakeTranslation(0.0f, susp, 0.0f));

            if (std::fabs(model.forwardYawOffsetRad) > 1.0e-6f)
                vehDelta = MultiplyMat4(MultiplyMat4(toStdYaw, vehDelta), fromStdYaw);

            // Conjugate vehicle-space delta into bone `b`'s local basis `R_b`: `localDelta = R_b * vehDelta * R_b^-1`.
            const Mat4 rb = ExtractRotation3x3(info.globalRest);
            Mat4 invRb;
            if (InverseMat4(rb, &invRb))
                localDelta = MultiplyMat4(MultiplyMat4(rb, vehDelta), invRb);
            else
                localDelta = vehDelta;
        }

        const Mat4 localPose = MultiplyMat4(localDelta, localRest);
        animGlobal[b] = hasValidParent ? MultiplyMat4(localPose, animGlobal[static_cast<size_t>(par)]) : localPose;

        // Skinning matrix in D3D row-vector convention (`v' = v * skinMatrix[b]`):
        //   `skinMatrix[b] = invBind[b] * animGlobal[b]`.
        outSkinMatrices[b] = MultiplyMat4(info.inverseBind, animGlobal[b]);
    }

    return true;
}

void ResolveSectionBonePalette21(const VehicleModel& model, uint32_t localMeshIndex, uint32_t groupIndex,
                                 const Mat4* skinMatrices, uint32_t skinMatrixCount,
                                 Mat4 outPalette21[kMaxVehicleBonePalette])
{
    if (!outPalette21)
        return;

    const Mat4 ident = IdentityMat4();
    if (!skinMatrices || skinMatrixCount == 0u)
    {
        for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
            outPalette21[k] = ident;
        return;
    }

    const VehicleSectionPaletteMap* foundMap = nullptr;
    for (size_t i = 0; i < model.sectionPalettes.size(); ++i)
    {
        if (model.sectionPalettes[i].localMeshIndex == localMeshIndex &&
            model.sectionPalettes[i].groupIndex == groupIndex)
        {
            foundMap = &model.sectionPalettes[i];
            break;
        }
    }

    for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
    {
        int32_t boneIdx = -1;
        if (foundMap)
            boneIdx = foundMap->slotToBone[k];
        else if (k < skinMatrixCount)
            boneIdx = static_cast<int32_t>(k);

        if (boneIdx >= 0 && static_cast<uint32_t>(boneIdx) < skinMatrixCount)
            outPalette21[k] = skinMatrices[boneIdx];
        else
            outPalette21[k] = ident;
    }
}

void PackBonePaletteToSlot19(const Mat4 palette21[kMaxVehicleBonePalette], void* slot19BlockBase)
{
    if (!palette21 || !slot19BlockBase)
        return;

    // Slot 19 (BlendMatPacket_Z, vertex registers c[125..250]):
    //   data starts at +0x10; 21 bones * 6 vec4s (24 floats) = 126 vec4s.
    //   vec4 0..2 = transposed 4x3 position rows of D3D row-major M (translation in .w)
    //   vec4 3..5 = transposed 3x3 rotation rows of D3D row-major M (.w = 0)
    float* regs = reinterpret_cast<float*>(static_cast<uint8_t*>(slot19BlockBase) + 0x10u);
    for (uint32_t k = 0; k < kMaxVehicleBonePalette; ++k)
    {
        const float* m = palette21[k].m;
        float* bm = regs + k * 24u;

        // cache_mat0[k * 3 + 0..2]
        bm[0]  = m[0]; bm[1]  = m[4]; bm[2]  = m[8];  bm[3]  = m[12];
        bm[4]  = m[1]; bm[5]  = m[5]; bm[6]  = m[9];  bm[7]  = m[13];
        bm[8]  = m[2]; bm[9]  = m[6]; bm[10] = m[10]; bm[11] = m[14];

        // cache_rot0[k * 3 + 0..2]
        bm[12] = m[0]; bm[13] = m[4]; bm[14] = m[8];  bm[15] = 0.0f;
        bm[16] = m[1]; bm[17] = m[5]; bm[18] = m[9];  bm[19] = 0.0f;
        bm[20] = m[2]; bm[21] = m[6]; bm[22] = m[10]; bm[23] = 0.0f;
    }
}

Vec3f TransformVertexBySlot19(const void* slot19BlockBase, const Vec3f& bindPos, uint16_t shaderId,
                              const uint8_t* rawVertexBytes)
{
    if (!slot19BlockBase || !IsSkinnedShader(shaderId) || !rawVertexBytes)
        return bindPos;

    int slots[4] = {};
    float weights[4] = {};
    const int count = DecodeVertexBlendInfluences(shaderId, rawVertexBytes, slots, weights);
    if (count <= 0)
        return bindPos;

    const float* regs = reinterpret_cast<const float*>(static_cast<const uint8_t*>(slot19BlockBase) + 0x10u);
    Vec3f out = {0.0f, 0.0f, 0.0f};
    float totalW = 0.0f;
    for (int c = 0; c < count; ++c)
    {
        const float w = weights[c];
        const float* bm = regs + static_cast<uint32_t>(slots[c]) * 24u;
        const float px = bm[0] * bindPos.x + bm[1] * bindPos.y + bm[2]  * bindPos.z + bm[3];
        const float py = bm[4] * bindPos.x + bm[5] * bindPos.y + bm[6]  * bindPos.z + bm[7];
        const float pz = bm[8] * bindPos.x + bm[9] * bindPos.y + bm[10] * bindPos.z + bm[11];
        out.x += px * w;
        out.y += py * w;
        out.z += pz * w;
        totalW += w;
    }
    if (totalW > 1.0e-5f && std::fabs(totalW - 1.0f) > 1.0e-3f)
    {
        const float invW = 1.0f / totalW;
        out = Scale3(out, invW);
    }
    return out;
}

// ---------------------------------------------------------------------------------------------------------
// 2. MVehicle_G Off-Road Driving Physics
// ---------------------------------------------------------------------------------------------------------

void InitVehicleState(VehicleState* state, const VehicleModel* model, const Vec3f& spawnPos,
                      float spawnHeadingRad, TerrainSampleFn terrainFn, void* terrainUser)
{
    if (!state)
        return;
    *state = VehicleState();
    state->spawnPos = spawnPos;
    state->spawnHeadingRad = WrapAnglePi(spawnHeadingRad);
    state->position = spawnPos;
    state->groundY = spawnPos.y;
    state->groundNormal = {0.0f, 1.0f, 0.0f};
    state->headingRad = state->spawnHeadingRad;
    state->gear = 1;
    state->rpm = 1050.0f;

    if (terrainFn)
    {
        const float wb = ClampF(model ? model->wheelbase : 2.60f, 1.20f, 4.50f);
        const float tw = ClampF(model ? model->trackWidth : 1.60f, 0.20f, 3.80f);
        const float sh = std::sin(state->headingRad);
        const float ch = std::cos(state->headingRad);
        const Vec3f flatFwd   = {sh, 0.0f, ch};
        const Vec3f flatLeft = {ch, 0.0f, -sh};

        float centerY = spawnPos.y;
        Vec3f centerN = {0.0f, 1.0f, 0.0f};
        SafeSampleTerrain(terrainFn, terrainUser, spawnPos.x, spawnPos.z, &centerY, &centerN, nullptr);

        const float halfTw = (model && model->isTwoWheeler) ? 0.08f : (0.5f * tw);
        const float halfWb = 0.5f * wb;
        const float cx[4] = {+halfTw, -halfTw, +halfTw, -halfTw};
        const float cz[4] = {+halfWb, +halfWb, -halfWb, -halfWb};
        float gy[4] = {};
        for (int c = 0; c < 4; ++c)
        {
            const float wx = spawnPos.x + flatLeft.x * cx[c] + flatFwd.x * cz[c];
            const float wz = spawnPos.z + flatLeft.z * cx[c] + flatFwd.z * cz[c];
            SafeSampleTerrain(terrainFn, terrainUser, wx, wz, &gy[c], nullptr, nullptr);
        }

        const float avgCornerY = 0.25f * (gy[0] + gy[1] + gy[2] + gy[3]);
        state->position.y = (centerY > avgCornerY) ? centerY : avgCornerY;
        state->groundY = state->position.y;
        state->spawnPos.y = state->position.y;
        const float dzDiff = 0.5f * (gy[0] + gy[1]) - 0.5f * (gy[2] + gy[3]);
        const float dxDiff = 0.5f * (gy[0] + gy[2]) - 0.5f * (gy[1] + gy[3]); // +X = left side
        const float dzSlope = dzDiff / wb;
        const float dxSlope = dxDiff / std::max(tw, 0.5f);
        const Vec3f cornerN = Normalize3({
            -(flatLeft.x * dxSlope + flatFwd.x * dzSlope),
            1.0f,
            -(flatLeft.z * dxSlope + flatFwd.z * dzSlope),
        }, centerN);
        state->groundNormal = Normalize3(Add3(centerN, cornerN), {0.0f, 1.0f, 0.0f});
        state->pitchRad = std::atan2(dzDiff, wb);
        state->rollRad = (model && model->isTwoWheeler)
            ? 0.0f
            : std::atan2(-dxDiff, std::max(tw, 0.5f));
    }

    RebuildVehicleChassisBasis(state);
}

void PlaceVehicleOn(VehicleState* state, const VehicleModel* model, const Vec3f& place, float headingRad, TerrainSampleFn terrainFn,
                    void* terrainUser)
{
    InitVehicleState(state, model, place, headingRad, terrainFn, terrainUser);
    // The terrain query knows no bridge. 1 m as in StartRetailVehicle, which keeps such a height.
    if (!state || !std::isfinite(place.y) || place.y < state->position.y + 1.0f)
        return;
    state->position.y = state->groundY = state->spawnPos.y = place.y;
    state->groundNormal = {0.0f, 1.0f, 0.0f};
    state->pitchRad = state->rollRad = 0.0f;
    RebuildVehicleChassisBasis(state);
}

void PutVehicleBackOnTrail(VehicleState* state, const VehicleModel* model, float distance, bool repair,
                           TerrainSampleFn terrainFn, void* terrainUser)
{
    if (!state)
        return;
    VehicleTrail& trail = state->trail;
    const auto away = [&](const VehicleTrail::Point& p)
    { return std::hypot(state->position.x - p.position.x, state->position.z - p.position.z); };
    VehicleTrail::Point to;
    to.position = state->position;
    to.headingRad = state->headingRad;
    bool onTrail = false; // Where all wheels stood: the height counts too
    if (trail.count > 0u)
    {
        // The last one if it is far enough; else an older one that is, or that is back on the road; else the farthest
        uint32_t chosen = trail.count - 1u;
        if (away(trail.points[chosen]) <= distance)
        {
            const bool lastOnRoad = trail.points[chosen].onRoad;
            float farthest = 0.0f;
            uint32_t pick = trail.count;
            for (uint32_t i = chosen; i-- > 0u;)
            {
                const float d = away(trail.points[i]);
                if (d > farthest)
                {
                    farthest = d;
                    pick = i;
                }
                if (d > distance || (!lastOnRoad && trail.points[i].onRoad))
                {
                    pick = i;
                    break;
                }
            }
            chosen = pick;
        }
        if (chosen < trail.count)
        {
            to = trail.points[chosen];
            onTrail = true;
            trail.count = chosen + 1u;
        }
    }

    const VehicleState before = *state;
    (onTrail ? PlaceVehicleOn : InitVehicleState)(state, model, to.position, to.headingRad, terrainFn, terrainUser);
    state->spawnPos = before.spawnPos;
    state->spawnHeadingRad = before.spawnHeadingRad;
    state->trail = before.trail;
    state->recovery = before.recovery;
    if (!repair)
    {
        std::copy(std::begin(before.retail.damage), std::end(before.retail.damage), state->retail.damage);
        std::copy(std::begin(before.retail.dirt), std::end(before.retail.dirt), state->retail.dirt);
        state->damageNormalized = before.damageNormalized;
        state->dirtiness = before.dirtiness;
    }
}

VehicleInput BuildVehicleInputFromPad(const platform::PadState& pad)
{
    VehicleInput in;

    // The original hands the stick on linearly (0x0083B340, 0x0083B710); the vehicle step limits the steering speed.
    float steer = std::isfinite(pad.lx) ? pad.lx : 0.0f;
    if (pad.IsHeld(platform::kPadLeft))
        steer -= 1.0f;
    if (pad.IsHeld(platform::kPadRight))
        steer += 1.0f;
    // Stick right is +x, a right turn decreases the yaw (VehicleInput::steer > 0 turns towards +X = left).
    in.steer = -ClampF(steer, -1.0f, 1.0f);

    // Left-stick Y pitch / weight transfer (+1 pull back: wheelie & nose-up air pitch; -1 push forward: nose-down).
    // The D-pad's up and down do the same, as on the PlayStation 3 ("Steer/Lean").
    float pitch = std::isfinite(pad.ly) ? pad.ly : 0.0f;
    if (pad.IsHeld(platform::kPadUp))
        pitch -= 1.0f;
    if (pad.IsHeld(platform::kPadDown))
        pitch += 1.0f;
    in.pitchInput = ClampF(pitch, -1.0f, 1.0f);

    // R trigger (kPadR1) OR Cross (kPadConfirm) -> throttle.
    if (pad.IsHeld(platform::kPadR1) || pad.IsHeld(platform::kPadConfirm))
        in.throttle = 1.0f;

    // While driving the buttons are the PlayStation 3 version's (PageOptionsControllerConfigPS3.tsc): Square is the
    // handbrake, Triangle puts the vehicle back, Circle is the 3D GPS (GpsTogglePressed), SELECT the map (the program's).
    in.handbrake = pad.IsHeld(platform::kPadSquare);

    // L trigger -> brake / reverse.
    if (pad.IsHeld(platform::kPadL1))
        in.brake = 1.0f;

    in.resetToTrack = pad.WasPressed(platform::kPadTriangle) || pad.IsHeld(platform::kPadTriangle);

    return in;
}

bool GpsTogglePressed(const platform::PadState& pad)
{
    return pad.WasPressed(platform::kPadBack);
}

VehicleInput ComputeAutopilotInput(const VehicleState& state, const Vec3f& targetPos, const Vec3f& lookaheadPos,
                                   float targetSpeedKmh)
{
    VehicleInput out;
    if (targetSpeedKmh <= 0.1f)
    {
        out.brake = (std::fabs(state.speedMps) > 0.25f) ? 1.0f : 0.0f;
        return out;
    }

    const float sh = std::sin(state.headingRad);
    const float ch = std::cos(state.headingRad);
    const Vec3f flatFwd   = {sh, 0.0f, ch};
    const Vec3f flatLeft = {ch, 0.0f, -sh};

    const float toTgtX = targetPos.x - state.position.x;
    const float toTgtZ = targetPos.z - state.position.z;
    const float distToTarget = std::sqrt(toTgtX * toTgtX + toTgtZ * toTgtZ);

    // Blend gently toward lookaheadPos only when approaching close to targetPos so corners aren't cut wide/short.
    const float nearBlend = (distToTarget < 10.0f) ? (0.30f * (1.0f - distToTarget / 10.0f)) : 0.0f;
    const Vec3f aimPos = {
        LerpF(targetPos.x, lookaheadPos.x, nearBlend),
        LerpF(targetPos.y, lookaheadPos.y, nearBlend),
        LerpF(targetPos.z, lookaheadPos.z, nearBlend),
    };

    const float dx = aimPos.x - state.position.x;
    const float dz = aimPos.z - state.position.z;
    const float localX = dx * flatLeft.x + dz * flatLeft.z;
    const float localZ = dx * flatFwd.x   + dz * flatFwd.z;
    const float distXZ = std::sqrt(dx * dx + dz * dz);

    // Pure-pursuit curvature with speed-scaled lookahead distance `L_pp` (`2 * wb * sin(alpha) / L_pp`).
    constexpr float kRefWheelbase = 2.60f;
    constexpr float kMaxSteerRef  = 0.58f;
    float desiredSteerAngle = 0.0f;
    if (distXZ > 0.15f)
    {
        if (localZ > 0.10f)
        {
            const float sinAlpha = localX / distXZ;
            const float lookaheadDist = std::min(distXZ, ClampF(0.72f * std::fabs(state.speedMps), 6.5f, 17.0f));
            desiredSteerAngle = std::atan2(2.0f * kRefWheelbase * sinAlpha, std::max(lookaheadDist, 2.5f));
        }
        else
        {
            desiredSteerAngle = (localX >= 0.0f) ? kMaxSteerRef : -kMaxSteerRef;
        }
    }

    // Add gentle yaw-rate damping to prevent weaving on fast straights.
    const float dampedSteer = (desiredSteerAngle - 0.06f * state.yawRateRad) / kMaxSteerRef;
    out.steer = ClampF(dampedSteer, -1.0f, 1.0f);

    // Cornering speed modulation only on sharp upcoming turns (> ~25 deg deflection).
    const Vec3f seg1 = {toTgtX, 0.0f, toTgtZ};
    const Vec3f seg2 = {lookaheadPos.x - targetPos.x, 0.0f, lookaheadPos.z - targetPos.z};
    float turnPenalty = 0.0f;
    if (std::fabs(out.steer) > 0.45f)
        turnPenalty = 0.35f * (std::fabs(out.steer) - 0.45f) / 0.55f;
    if (LengthSq3(seg1) > 1.0f && LengthSq3(seg2) > 1.0f && distToTarget < 28.0f)
    {
        const float cosCorner = ClampF(Dot3(Normalize3(seg1), Normalize3(seg2)), -1.0f, 1.0f);
        if (cosCorner < 0.85f)
            turnPenalty = std::max(turnPenalty, 0.40f * ((0.85f - cosCorner) / 0.85f));
    }
    const float minCornerKmh = std::min(targetSpeedKmh, 28.0f);
    const float desiredKmh = std::max(minCornerKmh, targetSpeedKmh * (1.0f - ClampF(turnPenalty, 0.0f, 0.50f)));

    // If stuck in reverse, apply forward throttle to exit reverse cleanly.
    if (state.reversing || state.speedKmh < -1.0f)
    {
        out.throttle = 1.0f;
        out.brake = 0.0f;
        return out;
    }

    const float errKmh = desiredKmh - state.speedKmh;
    if (errKmh > 0.3f)
    {
        out.throttle = ClampF(0.28f + errKmh * 0.085f, 0.0f, 1.0f);
        out.brake = 0.0f;
    }
    else if (errKmh < -3.0f)
    {
        out.throttle = 0.0f;
        out.brake = ClampF((-errKmh - 3.0f) * 0.08f, 0.0f, 1.0f);
    }
    else
    {
        out.throttle = ClampF(0.28f + errKmh * 0.06f, 0.0f, 0.55f);
        out.brake = 0.0f;
    }

    return out;
}

Mat4 BuildVehicleChassisWorldMatrix(const VehicleModel& model, const VehicleState& physState)
{
    // Rotate model-local horizontal axes by `forwardYawOffsetRad` if model's rest forward was not +Z.
    const float cy = std::cos(model.forwardYawOffsetRad);
    const float sy = std::sin(model.forwardYawOffsetRad);

    const DrawnVehicle& drawn = physState.drawn;
    const auto vec = [](const float v[3]) { return Vec3f{v[0], v[1], v[2]}; };
    const Vec3f left = drawn.ready ? vec(drawn.left) : physState.left;
    const Vec3f up = drawn.ready ? vec(drawn.up) : physState.up;
    const Vec3f forward = drawn.ready ? vec(drawn.forward) : physState.forward;
    const Vec3f worldX = Normalize3(Sub3(Scale3(left, cy), Scale3(forward, sy)), left);
    const Vec3f worldY = Normalize3(up, {0.0f, 1.0f, 0.0f});
    const Vec3f worldZ = Normalize3(Add3(Scale3(left, sy), Scale3(forward, cy)), forward);

    // Offset along the simulated `up` by `groundClearanceOffsetY` minus the mean wheel travel, so the tyres rest on
    // `position`; a leaning body turns about its origin.
    const float avgSuspHeave = 0.25f * (physState.suspTravel[0] + physState.suspTravel[1] +
                                        physState.suspTravel[2] + physState.suspTravel[3]);
    Vec3f origin = Add3(physState.position, Scale3(Normalize3(physState.up, {0.0f, 1.0f, 0.0f}),
                                                   model.groundClearanceOffsetY - avgSuspHeave));
    if (drawn.ready)
        origin = Add3(origin, vec(drawn.originShift));

    Mat4 m = {};
    m.m[0]  = worldX.x; m.m[1]  = worldX.y; m.m[2]  = worldX.z; m.m[3]  = 0.0f;
    m.m[4]  = worldY.x; m.m[5]  = worldY.y; m.m[6]  = worldY.z; m.m[7]  = 0.0f;
    m.m[8]  = worldZ.x; m.m[9]  = worldZ.y; m.m[10] = worldZ.z; m.m[11] = 0.0f;
    m.m[12] = origin.x; m.m[13] = origin.y; m.m[14] = origin.z; m.m[15] = 1.0f;
    return m;
}

HazeBox VehicleHazeBox(const VehicleModel& model, const Mat4& chassisWorld)
{
    constexpr float kRiderAbove = 0.6f; // metres that a rider's head is above the vehicle
    const Vec3f lo = model.bboxMin, hi = {model.bboxMax.x, model.bboxMax.y + kRiderAbove, model.bboxMax.z};
    const float middle[3] = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const float half[3] = {0.5f * (hi.x - lo.x), 0.5f * (hi.y - lo.y), 0.5f * (hi.z - lo.z)};
    const float* m = chassisWorld.m;
    HazeBox box = {{m[12], m[13], m[14]}, {}};
    for (int k = 0; k < 3; ++k)
    {
        const Vec3f axis = {m[4 * k], m[4 * k + 1], m[4 * k + 2]};
        box.at = Add3(box.at, Scale3(axis, middle[k]));
        box.half[k] = Scale3(axis, half[k]);
    }
    return box;
}

void PlaceVehicleChassis(VehicleState* state, const VehicleModel& model, const Vec3f& origin, const Vec3f& forward,
                         const Vec3f& up, const float suspTravel[4], float steerRad)
{
    state->forward = Normalize3(forward, {0.0f, 0.0f, 1.0f});
    state->left = Normalize3(Cross3(up, state->forward), {1.0f, 0.0f, 0.0f});
    state->up = Cross3(state->forward, state->left);
    state->headingRad = std::atan2(state->forward.x, state->forward.z);
    state->steerAngleRad = steerRad;
    state->drawn.ready = false;
    float heave = 0.0f;
    for (int c = 0; c < 4; ++c)
    {
        state->suspTravel[c] = suspTravel[c];
        heave += 0.25f * suspTravel[c];
    }
    state->position = Sub3(origin, Scale3(state->up, model.groundClearanceOffsetY - heave));
}

void ComputeVehicleWheelHubs(const VehicleModel& model, const VehicleState& state, Vec3f outHubs[4])
{
    const Mat4 chassis = BuildVehicleChassisWorldMatrix(model, state);
    std::vector<VehiclePartPose> poses(model.rig.parts.size());
    EvalVehicleRig(model.rig, MakeDrawnRigInput(model, state), poses.data());
    for (int c = 0; c < 4; ++c)
    {
        outHubs[c] = {0.0f, 0.0f, 0.0f};
        for (size_t i = 0u; i < model.rig.parts.size(); ++i)
        {
            if (model.rig.parts[i].kind != VehiclePartKind::Wheel || model.rig.parts[i].corner != c)
                continue;
            const Mat4 m = MultiplyMat4(poses[i].toChassis, chassis);
            outHubs[c] = {m.m[12], m.m[13], m.m[14]};
        }
    }
}

bool VehicleHeadlampsWorld(const VehicleModel& model, const VehicleState& state, Vec3f out[2], Vec3f* up, Vec3f* forward)
{
    if (model.rig.headlamps.size() != 2u)
        return false;
    const Mat4 chassis = BuildVehicleChassisWorldMatrix(model, state);
    std::vector<VehiclePartPose> poses(model.rig.parts.size());
    EvalVehicleRig(model.rig, MakeDrawnRigInput(model, state), poses.data());
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        const VehicleHeadlamp& lamp = model.rig.headlamps[i];
        if (lamp.part >= poses.size())
            return false;
        const Mat4 m = MultiplyMat4(poses[lamp.part].toChassis, chassis);
        const Vec3f& a = lamp.at;
        out[i] = {a.x * m.m[0] + a.y * m.m[4] + a.z * m.m[8] + m.m[12], a.x * m.m[1] + a.y * m.m[5] + a.z * m.m[9] + m.m[13],
                  a.x * m.m[2] + a.y * m.m[6] + a.z * m.m[10] + m.m[14]};
    }
    *up = {chassis.m[4], chassis.m[5], chassis.m[6]};
    *forward = {chassis.m[8], chassis.m[9], chassis.m[10]};
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// 3. Player Camera & Engine Viewport Integration
// ---------------------------------------------------------------------------------------------------------

void RebuildChaseCameraMatrices(ChaseCameraState* cam)
{
    if (!cam)
        return;
    Vec3f toTarget = Sub3(cam->target, cam->eye);
    if (LengthSq3(toTarget) < 1.0e-8f)
        toTarget = {0.0f, 0.0f, 1.0f};

    const axes::CameraBasis basis = axes::RollCamera(axes::MakeCameraBasis(toTarget), cam->rollRad);
    cam->right   = basis.right;
    cam->up      = basis.up;
    cam->forward = basis.forward;
    cam->cameraWorldMatrix = axes::CameraToWorld(basis, cam->eye); // SetViewMatrix argument, Camera_Z +0x758
    cam->viewMatrix        = axes::WorldToCamera(basis, cam->eye); // Camera_Z +0x798

    const float aspect   = (cam->aspect > 0.1f) ? cam->aspect : (960.0f / 544.0f);
    const float tanHalfY = std::tan(ClampF(cam->fovDeg, 20.0f, 115.0f) * kDegToRad * 0.5f);
    cam->projMatrix = axes::PerspectiveProjection(aspect * tanHalfY, tanHalfY, cam->nearZ, cam->farZ);

    SyncEngineCameraRecord(&cam->engineView, *cam);
}

void SetFixedChaseCamera(ChaseCameraState* cam, const Vec3f& eye, const Vec3f& target, float fovYDeg)
{
    if (!cam)
        return;
    cam->eye = eye;
    cam->target = target;
    cam->rollRad = 0.0f;
    cam->fovDeg = fovYDeg;
    RebuildChaseCameraMatrices(cam);
}

namespace
{

void WaitBehindVehicle(ChaseCameraState* cam, const VehicleState& veh)
{
    const Vec3f back = {-std::sin(veh.headingRad), 0.0f, -std::cos(veh.headingRad)};
    cam->eye = Add3(veh.position, Add3(Scale3(back, 3.3f), {0.0f, 1.9f, 0.0f}));
    cam->target = Add3(veh.position, {0.0f, 1.0f, 0.0f});
    cam->rollRad = 0.0f;
    cam->fovDeg = RetailVerticalFovDeg(cam->retail.fov43Deg);
    cam->nearZ = 1.0f;
    cam->farZ = cam->retail.farZ;
    cam->retail.snap = true;
    RebuildChaseCameraMatrices(cam);
}

// The rear tyres decide whether the vehicle slides, with two rear axles all four (0x0052F100).
bool IsSliding(const RetailVehicleDynamics& d)
{
    const auto over = [&d](int w) {
        const RetailWheelState& wheel = d.wheels[w];
        return wheel.compression > 0.0f && wheel.capacity >= 1.0e-6f && wheel.demand > wheel.capacity;
    };
    return over(1) && (d.wheelCount <= 2 || over(3)) && (d.wheelCount <= 5 || (over(4) && over(5)));
}

} // namespace

void InitChaseCamera(ChaseCameraState* cam, const VehicleState& veh, RetailCameraView view)
{
    if (!cam)
        return;
    *cam = ChaseCameraState();
    cam->retail.view = view;
    cam->initialized = true;
    WaitBehindVehicle(cam, veh);
}

void StepChaseCamera(ChaseCameraState* cam, const VehicleState& veh, const float* vehicleParams,
                     const RetailCameraWorld& world, float rightStickX, float rightStickY, float dt)
{
    if (!cam || !(dt > 0.0f) || !std::isfinite(dt))
        return;
    cam->initialized = true;
    const RetailVehicleDynamics& d = veh.retail;
    if (!vehicleParams || !d.ready)
    {
        WaitBehindVehicle(cam, veh);
        return;
    }

    RetailCameraVehicle car;
    // Collisions moved the vehicle after its step
    const Vec3f moved = Sub3(veh.position, veh.retailSeen.position);
    const float move[3] = {moved.x, moved.y, moved.z};
    std::copy(d.orientation, d.orientation + 4, car.orientation);
    for (int k = 0; k < 3; ++k)
    {
        car.position[k] = d.position[k] + move[k];
        car.angularVelocity[k] = d.angularVelocity[k];
        car.frameAccel[k] = d.frameAccel[k];
    }
    car.velocity[0] = veh.velocity.x;
    car.velocity[1] = veh.velocity.y;
    car.velocity[2] = veh.velocity.z;
    car.gear = d.gear;
    car.sliding = IsSliding(d);
    car.wheelContact = std::any_of(d.wheels, d.wheels + d.wheelCount,
                                   [](const RetailWheelState& w) { return w.compression > 0.0f; });
    car.airTime = d.airTime;
    car.height = car.position[1] - d.groundHeight;
    car.surfaceBump = veh.surfaceBump;

    RetailCameraState& r = cam->retail;
    const Vec3f arm = Sub3({car.position[0], car.position[1], car.position[2]}, {r.eye[0], r.eye[1], r.eye[2]});
    r.snap = r.snap || LengthSq3(arm) > 40.0f * 40.0f; // The vehicle was placed somewhere else
    StepRetailCamera(&r, vehicleParams, car, world, RetailLookAxis(rightStickX), RetailLookAxis(rightStickY),
                     std::min(dt, 0.10f));
    cam->eye = {r.eye[0], r.eye[1], r.eye[2]};
    cam->target = {r.target[0], r.target[1], r.target[2]};
    cam->rollRad = r.rollRad;
    cam->fovDeg = RetailVerticalFovDeg(r.fov43Deg);
    cam->nearZ = r.nearZ;
    cam->farZ = r.farZ;
    RebuildChaseCameraMatrices(cam);
}

void PopulateViewportForRenderer(const ChaseCameraState& cam, int32_t screenW, int32_t screenH,
                                 ViewportZState* outVpZ, ViewportRecord* outVpRec)
{
    const int32_t w = (screenW > 0) ? screenW : 960;
    const int32_t h = (screenH > 0) ? screenH : 544;

    // Publish a stable aligned active Camera_Z record for `ResolveChaseCameraHandle(kChaseCameraEngineHandle)`.
    ChaseCameraState camCopy = cam;
    camCopy.aspect = static_cast<float>(w) / static_cast<float>(h);
    RebuildChaseCameraMatrices(&camCopy);
    g_activeChaseCameraView = camCopy.engineView;
    {
        const uint8_t* dataPtr = g_activeChaseCameraView.camData;
        std::memcpy(g_activeChaseCameraView.camObj + 0x98u, &dataPtr, sizeof(dataPtr));
    }
    g_hasActiveChaseCameraView = true;

    // Build exact 0x22C-byte ViewportZState (Rayleigh/Mie scatter defaults + frustum matching cam.fovDeg).
    ViewportZState vpZ;
    vpZ.InitDefaults();
    // Scale HDR solar irradiance (45.0f) to non-HDR 8-bit backbuffer range so atmospheric haze doesn't clip to white.
    vpZ.cameraState[4] = 2.5f;
    vpZ.SetRect(0, 0, w, h);
    vpZ.cameraNodeHandle = kChaseCameraEngineHandle;

    // Convert vertical FOV `cam.fovDeg` into Zouna's 4:3 horizontal FOV input (`projY = 0.75 * tan(hfov43 / 2)`),
    // so `vpZ.projY == tan(vfov / 2)` and `vpZ.projX == (w / h) * tan(vfov / 2)`.
    const float vfovRad = ClampF(camCopy.fovDeg, 20.0f, 100.0f) * kDegToRad;
    const float tanHalfV = std::tan(vfovRad * 0.5f);
    const float hfov43Rad = 2.0f * std::atan(tanHalfV / 0.75f);
    vpZ.UpdateFrustum(hfov43Rad, 4.0f / 3.0f, 4.0f / 3.0f);

    if (outVpZ)
        *outVpZ = vpZ;

    if (outVpRec)
    {
        ViewportRecord rec;
        rec.x = vpZ.x;
        rec.y = vpZ.y;
        rec.w = vpZ.w;
        rec.h = vpZ.h;
        rec.flags = vpZ.flags;
        rec.target = kNoTarget;
        rec.hasEngineViewport = true;
        rec.targetHandle = vpZ.cameraNodeHandle;
        rec.renderedHandle = vpZ.renderTargetHandle;
        rec.projX = vpZ.projX;
        rec.projY = vpZ.projY;
        rec.frustumParams[0] = vpZ.invProjX;
        rec.frustumParams[1] = vpZ.invProjY;
        rec.frustumParams[2] = vpZ.centerX;
        rec.frustumParams[3] = vpZ.centerY;
        std::memcpy(rec.cameraState, vpZ.cameraState, sizeof(rec.cameraState));
        std::memcpy(rec.block188, vpZ.hdrParams188, sizeof(rec.block188));
        std::memcpy(rec.block1A8, vpZ.tintParams1A8, sizeof(rec.block1A8));
        std::memcpy(rec.block1B8, vpZ.toneMapParams1B8, sizeof(rec.block1B8));
        std::memcpy(rec.block1C8, vpZ.postParams1C8, sizeof(rec.block1C8));
        rec.field1D8 = vpZ.field1D8;
        rec.field1DC = vpZ.field1DC;
        *outVpRec = rec;
    }
}

void* ResolveChaseCameraHandle(uint32_t handle)
{
    if (handle == kChaseCameraEngineHandle && g_hasActiveChaseCameraView)
        return g_activeChaseCameraView.camObj;
    return nullptr;
}

// ---------------------------------------------------------------------------------------------------------
// 4. Vita GXM Articulated Vehicle Draw Submission
// ---------------------------------------------------------------------------------------------------------
#ifdef __vita__

namespace
{

constexpr int kMaxChaseRegisteredScenes = 32;
constexpr int kMaxChaseExtraResolvers   = 8;
const GxmUploadedScene* g_chaseRegisteredScenes[kMaxChaseRegisteredScenes] = {};
EngineHandleResolver g_chaseExtraResolvers[kMaxChaseExtraResolvers] = {};
EngineHandleResolver g_chaseFallbackResolver = nullptr;

void* CombinedChaseCameraHandleResolver(uint32_t handle)
{
    if (void* camObj = ResolveChaseCameraHandle(handle))
        return camObj;
    if (void* fxBmp = ResolveVehicleEffectBitmap(handle))
        return fxBmp;
    if (void* skyBmp = ResolveSkyDomeBitmapHandle(handle))
        return skyBmp;
    for (int i = 0; i < kMaxChaseExtraResolvers; ++i)
    {
        if (!g_chaseExtraResolvers[i])
            continue;
        if (void* ext = g_chaseExtraResolvers[i](handle))
            return ext;
    }
    for (int i = 0; i < kMaxChaseRegisteredScenes; ++i)
    {
        if (!g_chaseRegisteredScenes[i])
            continue;
        if (void* bm = g_chaseRegisteredScenes[i]->ResolveBitmapHandle(handle))
            return bm;
    }
    if (void* bm = ResolveRegisteredUploadedSceneHandle(handle))
        return bm;
    return g_chaseFallbackResolver ? g_chaseFallbackResolver(handle) : nullptr;
}

const EngineMaterial* GetBuiltinFallbackVehicleMaterial()
{
    alignas(16) static uint8_t s_mat[0xC4] = {};
    static bool s_built = false;
    if (!s_built)
    {
        std::memset(s_mat, 0, sizeof(s_mat));
        const float diffuse[3] = {0.82f, 0.82f, 0.82f};
        const float one = 1.0f;
        const uint16_t bits = 1u; // bDefault diffuse technique
        std::memcpy(s_mat + 0x0Cu, diffuse, sizeof(diffuse));
        std::memcpy(s_mat + 0x18u, &one, sizeof(float));
        std::memcpy(s_mat + 0x2Cu, &one, sizeof(float));
        std::memcpy(s_mat + 0x40u, &one, sizeof(float));
        std::memcpy(s_mat + 0x44u, &bits, sizeof(uint16_t));
        s_built = true;
    }
    return reinterpret_cast<const EngineMaterial*>(s_mat);
}

} // namespace

void RegisterChaseCameraSceneHandles(const GxmUploadedScene* scene)
{
    const load_turn::Hold turn("handles");
    if (scene)
    {
        bool exists = false;
        for (int i = 0; i < kMaxChaseRegisteredScenes; ++i)
        {
            if (g_chaseRegisteredScenes[i] == scene)
            {
                exists = true;
                break;
            }
        }
        if (!exists)
        {
            for (int i = 0; i < kMaxChaseRegisteredScenes; ++i)
            {
                if (!g_chaseRegisteredScenes[i])
                {
                    g_chaseRegisteredScenes[i] = scene;
                    break;
                }
            }
        }
    }
    SetPreserveCustomHandleResolver(true);
    SetEngineHandleResolver(&CombinedChaseCameraHandleResolver);
}

void UnregisterChaseCameraSceneHandles(const GxmUploadedScene* scene)
{
    if (!scene)
        return;
    const load_turn::Hold turn("handles");
    for (int i = 0; i < kMaxChaseRegisteredScenes; ++i)
    {
        if (g_chaseRegisteredScenes[i] == scene)
            g_chaseRegisteredScenes[i] = nullptr;
    }
}

void RegisterExtraEngineHandleResolver(EngineHandleResolver resolver)
{
    if (!resolver)
        return;
    const load_turn::Hold turn("handles");
    for (int i = 0; i < kMaxChaseExtraResolvers; ++i)
    {
        if (g_chaseExtraResolvers[i] == resolver)
            return;
    }
    for (int i = 0; i < kMaxChaseExtraResolvers; ++i)
    {
        if (!g_chaseExtraResolvers[i])
        {
            g_chaseExtraResolvers[i] = resolver;
            return;
        }
    }
}

void InstallChaseCameraHandleResolver(EngineHandleResolver fallback)
{
    g_chaseFallbackResolver = fallback;
    SetPreserveCustomHandleResolver(true);
    SetEngineHandleResolver(&CombinedChaseCameraHandleResolver);
}

namespace
{

// Vertex constants of the car shaders: C_USER0 (slot 9) and gGouraudDefault (slot 14).
constexpr uint32_t kSlotUserConstants = 9u;
constexpr uint32_t kSlotTargetMorph = 16u;
constexpr uint32_t kSlotSceneLight = 14u;

// The traced frames draw the whole car before the water, but the depth the water reads (their pre-pass) holds no
// wheels or suspension arms: the water refracts them and does not foam over them. The port's water reads the depth
// buffer itself, so in water those parts are drawn twice: in colour only before the water (sort B 1, after the
// opaque scene) and again after it (sort B 3). The water queues with sort B 2 (retail_water.cpp).
constexpr uint8_t kRunningGearSortB = 1u, kAfterWaterSortB = 3u;

bool IsRunningGear(VehiclePartKind kind)
{
    return kind == VehiclePartKind::Wheel || kind == VehiclePartKind::Caliper || kind == VehiclePartKind::AimAtWheel ||
           kind == VehiclePartKind::Axle;
}

// Draws every part mesh of a retail vehicle in its own space, as the game does: scattering technique with all
// feature bits of the material, glass blended after the opaque scene.
void EnqueueVehiclePartDraws(Renderer* r, const VehicleModel& model, const VehicleState& state,
                             const Mat4& chassisWorld, const GxmUploadedScene& gpu, uint32_t paintIndex,
                             bool receiveShadows, const VehicleDamageDraw* damage, uint32_t* drawn)
{
    const std::vector<VehicleRigPart>& parts = model.rig.parts;
    const VehicleRigInput input = MakeDrawnRigInput(model, state);
    const bool dented = damage && damage->meshes;
    const size_t looseCount = damage && damage->loose ? model.rig.loose.size() : 0u;
    std::vector<VehiclePartPose> poses(parts.size());
    EvalVehicleRig(model.rig, input, poses.data());

    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(kSlotUserConstants)))
    {
        const float dirt = ClampF(state.dirtiness, 0.0f, 1.0f);
        const float user0[4] = {dirt, dirt, dirt, dirt};
        std::memcpy(block + 0x10u, user0, sizeof(user0));
    }
    float savedGouraud[4] = {1.0f, 1.0f, 1.0f, 1.0f};
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(kSlotSceneLight)))
    {
        std::memcpy(savedGouraud, block + 0x10u, sizeof(savedGouraud));
        const std::vector<Vec3f>& paints = model.rig.paintColors;
        const bool colour = (paintIndex & kPaintIsColour) != 0u;
        if (colour || !paints.empty())
        {
            const Vec3f c = colour ? PaintColour(paintIndex) : paints[paintIndex % paints.size()];
            const float paint[4] = {c.x, c.y, c.z, 1.0f};
            std::memcpy(block + 0x10u, paint, sizeof(paint));
        }
    }

    QueueItem& q = CurrentQueueItem();
    const uint8_t savedSortA = q.sortA(), savedSortB = q.sortB(), savedSortC = q.sortC();
    const uint8_t savedVariant = q.variant();
    const uint16_t savedMaskOr = q.featureMaskOr(), savedMaskAnd = q.featureMaskAnd();
    const uint16_t savedFlags = q.renderFlags();
    q.setVariant((receiveShadows && gameshader::IsShadowMapEnabled()) ? 7u : 6u);
    q.setFeatureMaskOr(1u);
    // The reflection comes from the scene's cube map (0x100), never from the material's sEnvmap (0x002).
    q.setFeatureMaskAnd(q.specialBitmap(5) != 0u ? 0xFFFDu : 0xFEFDu);

    for (size_t i = 0u; i < parts.size(); ++i)
    {
        bool placed = false, morphing = false;
        std::unique_ptr<HazeScope> lost; // a part that came off lies somewhere else
        for (const GxmDrawSubmesh& sub : gpu.submeshes)
        {
            if (sub.meshLinkId != parts[i].meshLinkId || !sub.material)
                continue;
            const EngineMesh* mesh = &sub.mesh;
            const bool dentable = dented && damage->meshes[&sub - gpu.submeshes.data()].stream0;
            if (dentable)
                mesh = &damage->meshes[&sub - gpu.submeshes.data()];
            if (IsLampMaterial(sub.materialNameCrc) &&
                !IsLampLit(sub.materialNameCrc, state.retail.brakePedal, state.gear, VehicleHeadlights()))
                continue;
            if (!placed)
            {
                placed = true;
                Mat4 toWorld = chassisWorld;
                for (size_t k = 0u; k < looseCount; ++k)
                {
                    const LoosePartState& loose = damage->loose->parts[k];
                    if (model.rig.loose[k].part != i || !LoosePartMoves(loose))
                        continue;
                    if (loose.mode == LoosePartState::kOff)
                        lost.reset(new HazeScope(nullptr));
                    toWorld = loose.mode == LoosePartState::kOff
                                  ? loose.world
                                  : MultiplyMat4(LoosePartSwing(model.rig.loose[k], loose), chassisWorld);
                }
                r->SetObjectMatrix(MultiplyMat4(poses[i].toChassis, toWorld));
                if (sub.usesSkinning)
                {
                    Mat4 palette[kMaxVehicleBonePalette];
                    for (uint32_t k = 0u; k < kMaxVehicleBonePalette; ++k)
                    {
                        const Vec3f& t = poses[i].stretch;
                        palette[k] = (parts[i].stretchSlots >> k) & 1u ? MakeTranslation(t.x, t.y, t.z) : IdentityMat4();
                    }
                    r->ReleaseOverlappingStateBlocks(19u);
                    if (void* block = r->AcquireStateBlock(19u))
                        PackBonePaletteToSlot19(palette, block);
                }
            }

            if (dentable && !morphing)
            {
                // C_TARGET_MORPH0, the share of the offsets: the registers of the bone palette
                r->ReleaseOverlappingStateBlocks(kSlotTargetMorph);
                if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(kSlotTargetMorph)))
                {
                    float ratio[9 * 4] = {1.0f};
                    std::memcpy(block + 0x10u, ratio, sizeof(ratio));
                }
                morphing = true;
            }

            uint32_t matFlags = 0u;
            std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(sub.material) + bitmap::kMatOffFlags, 4u);
            const bool blended = (matFlags & kMaterialBlended) != 0u;
            uint32_t flags = flag::kDefault;
            if ((matFlags & 0x2u) == 0u)
                flags |= flag::kAlphaTestOff;
            if (blended)
                flags = (flags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
            r->SetMaterial(sub.material);
            if (!blended && state.waterDepthMeters > 0.0f && IsRunningGear(parts[i].kind))
            {
                q.setSort(savedSortA, kRunningGearSortB, 1u);
                q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(flags & ~flag::kDepthWrite), matFlags));
                r->EnqueueDrawItem(mesh, 0u);
                q.setSort(savedSortA, kAfterWaterSortB, savedSortC);
            }
            else
                q.setSort(blended ? 2u : savedSortA, savedSortB, savedSortC);
            q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(flags), matFlags));
            if (r->EnqueueDrawItem(mesh, 0u) >= 0)
                ++*drawn;
        }
        if (morphing)
            r->ReleaseOverlappingStateBlocks(19u); // nothing behind the vehicle finds the ratio in its palette
    }

    q.setSort(savedSortA, savedSortB, savedSortC);
    q.setVariant(savedVariant);
    q.setFeatureMaskOr(savedMaskOr);
    q.setFeatureMaskAnd(savedMaskAnd);
    q.setRenderFlags(savedFlags);
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(kSlotSceneLight)))
        std::memcpy(block + 0x10u, savedGouraud, sizeof(savedGouraud));
    r->SetObjectMatrix(chassisWorld);
}

} // namespace

bool EnqueueVehicleDraws(Renderer* r, const VehicleCatalog& cat, uint32_t vehicleIdx,
                         const VehicleState& physState, const DpcScene& vehScene,
                         const GxmUploadedScene& vehGpu, const EngineMaterial* fallbackMat,
                         uint32_t* outSubmeshesDrawn,
                         uint32_t paintIndex,
                         bool receiveShadows,
                         bool shadowCasterPass,
                         const VehicleDamageDraw* damage)
{
    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = 0u;
    if (!r || vehicleIdx >= cat.vehicles.size())
        return false;

    const VehicleModel& model = cat.vehicles[vehicleIdx];
    const Mat4 chassisWorld = BuildVehicleChassisWorldMatrix(model, physState);
    r->SetObjectMatrix(chassisWorld);
    const HazeScope haze(VehicleHazeBox(model, chassisWorld), shadowCasterPass ? 0 : VehicleHazeLimit(), &physState);
    uint32_t drawn = 0u;

    if (!model.rig.parts.empty() && !shadowCasterPass)
    {
        EnqueueVehiclePartDraws(r, model, physState, chassisWorld, vehGpu, paintIndex, receiveShadows, damage, &drawn);
        if (outSubmeshesDrawn)
            *outSubmeshesDrawn = drawn;
        return drawn > 0u;
    }

    // One skinned mesh: shadow casters, and models without separate parts.
    const DpcSkel* skel = (model.skelIndex >= 0 && static_cast<size_t>(model.skelIndex) < vehScene.skels.size())
        ? &vehScene.skels[static_cast<size_t>(model.skelIndex)]
        : vehScene.FindSkel(model.skelLinkId);
    const uint32_t skinMatCount = GetVehicleSkinMatrixCount(model, skel);
    std::vector<Mat4> skinMats(skinMatCount);
    const VehicleRigInput rigInput = MakeDrawnRigInput(model, physState);
    EvalVehicleBonePalette(model, skel, physState.steerAngleRad, physState.wheelSpinRad, physState.suspTravel,
                           skinMats.data(), &rigInput);

    const EngineMaterial* safeFallback = fallbackMat ? fallbackMat : GetBuiltinFallbackVehicleMaterial();
    QueueItem& q = CurrentQueueItem();
    const uint8_t savedVariant  = q.variant();
    const uint16_t savedMaskOr  = q.featureMaskOr();
    const uint16_t savedMaskAnd = q.featureMaskAnd();
    const uint16_t savedFlags   = q.renderFlags();
    Mat4 palette21[kMaxVehicleBonePalette];

    for (size_t si = 0; si < vehGpu.submeshes.size(); ++si)
    {
        const GxmDrawSubmesh& sub = vehGpu.submeshes[si];
        if (sub.isSurface)
            continue;

        int32_t localMeshIdx = -1;
        for (size_t m = 0; m < model.meshLinkIds.size(); ++m)
        {
            if ((sub.meshLinkId != 0u && model.meshLinkIds[m] == sub.meshLinkId) ||
                (m < model.meshIndices.size() && model.meshIndices[m] == sub.meshIndex))
            {
                localMeshIdx = static_cast<int32_t>(m);
                break;
            }
        }
        if (localMeshIdx < 0)
            continue;

        ResolveSectionBonePalette21(model, static_cast<uint32_t>(localMeshIdx), sub.groupIndex,
                                    skinMats.data(), skinMatCount, palette21);

        // Release overlapping union slots (e.g. Slot 10 WaterConstant_Z, Slot 21 VizQuery, Slot 29 FlareConstant_Z
        // at c[125]) so higher slot indices never overwrite Bone 0 (`c[125..130]`) or Morph (`c[122]`).
        r->ReleaseOverlappingStateBlocks(19u);
        r->ReleaseOverlappingStateBlocks(28u);
        if (void* block19 = r->AcquireStateBlock(19u))
            PackBonePaletteToSlot19(palette21, block19);
        if (uint8_t* block28 = static_cast<uint8_t*>(r->AcquireStateBlock(28u)))
            std::memset(block28 + 0x10u, 0, 16u);

        const EngineMaterial* mat = sub.material ? sub.material : safeFallback;
        uint32_t matFlags = 0u;
        std::memcpy(&matFlags, reinterpret_cast<const uint8_t*>(mat) + bitmap::kMatOffFlags, 4u);
        uint32_t passKind = 0u;
        if (shadowCasterPass)
        {
            q.setVariant(7u);
            q.setFeatureMaskOr(1u);
            q.setFeatureMaskAnd(1u);
            passKind = 7u;
        }
        else
        {
            q.setVariant(2u);
            q.setFeatureMaskOr(0u);
            q.setFeatureMaskAnd(0xFFFFu);
        }
        r->SetMaterial(mat);
        // Casters come first in the frame, when the queue item has no flags yet; without depth write they are rejected.
        const uint32_t baseFlags = shadowCasterPass ? static_cast<uint32_t>(flag::kDefault | flag::kAlphaTestOff) : savedFlags;
        q.setRenderFlags(WithMaterialCull(static_cast<uint16_t>(baseFlags), matFlags));
        if (r->EnqueueDrawItem(shadowCasterPass ? CasterMesh(vehGpu, si) : &sub.mesh, passKind) >= 0)
            ++drawn;
    }

    q.setVariant(savedVariant);
    q.setRenderFlags(savedFlags);
    q.setFeatureMaskOr(savedMaskOr);
    q.setFeatureMaskAnd(savedMaskAnd);

    if (outSubmeshesDrawn)
        *outSubmeshesDrawn = drawn;
    return drawn > 0u;
}

#endif // __vita__

} // namespace fuelgx
