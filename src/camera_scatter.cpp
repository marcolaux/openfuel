// Portable camera, frustum, optical-depth, atmospheric-scatter, and viewport state-block builders.
// No Vita SDK includes.
#include "camera_scatter.h"

#include <math.h>
#include <string.h>

#include "uniform_layout.h"

namespace fuelgx
{
namespace
{

float ReadF32(const void* base, uint32_t off)
{
    float v = 0.0f;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

int32_t ReadI32(const void* base, uint32_t off)
{
    int32_t v = 0;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

uint32_t ReadU32(const void* base, uint32_t off)
{
    uint32_t v = 0;
    memcpy(&v, static_cast<const uint8_t*>(base) + off, 4);
    return v;
}

void WriteF32(void* base, uint32_t off, float v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

void WriteI32(void* base, uint32_t off, int32_t v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

void WriteU32(void* base, uint32_t off, uint32_t v)
{
    memcpy(static_cast<uint8_t*>(base) + off, &v, 4);
}

} // namespace

void ViewportRecordFromEngine(const void* engineVp0x22C, ViewportRecord* out)
{
    if (!engineVp0x22C || !out)
        return;
    ViewportRecord rec;
    const uint8_t* src = static_cast<const uint8_t*>(engineVp0x22C);
    rec.hasEngineViewport = true;
    rec.x = ReadI32(src, 0x04);
    rec.y = ReadI32(src, 0x08);
    rec.w = ReadI32(src, 0x0C);
    rec.h = ReadI32(src, 0x10);
    rec.flags = ReadU32(src, 0x14);
    rec.targetHandle = ReadU32(src, 0x20);
    rec.renderedHandle = ReadU32(src, 0x28);
    rec.projX = ReadF32(src, 0x3C);
    rec.projY = ReadF32(src, 0x40);
    for (uint32_t i = 0; i < 4; ++i)
        rec.frustumParams[i] = ReadF32(src, 0x4Cu + 4u * i);
    memcpy(rec.cameraState, src + 0x60, camera::kCameraStateBytes);
    memcpy(rec.block188, src + 0x188, sizeof(rec.block188));
    memcpy(rec.block1A8, src + 0x1A8, sizeof(rec.block1A8));
    memcpy(rec.block1B8, src + 0x1B8, sizeof(rec.block1B8));
    memcpy(rec.block1C8, src + 0x1C8, sizeof(rec.block1C8));
    rec.field1D8 = ReadF32(src, 0x1D8);
    rec.field1DC = ReadF32(src, 0x1DC);
    *out = rec;
}

namespace camera
{

// 0x00781000 (D3DTnL_Renderer_F5.cpp:17).
float CameraStateScalar(const void* cameraState, int index)
{
    if (!cameraState)
        return 0.0f;
    switch (index)
    {
    case 0:
        return ReadF32(cameraState, 0x18);
    case 1:
        return ReadF32(cameraState, 0x1C);
    case 2:
        return ReadF32(cameraState, 0x20) * ReadF32(cameraState, 0x10);
    case 3:
        return ReadF32(cameraState, 0x14);
    case 4:
        return ReadF32(cameraState, 0x0C);
    case 5:
        return ReadF32(cameraState, 0x24);
    case 6:
        return ReadF32(cameraState, 0x28);
    case 7:
        return ReadF32(cameraState, 0x2C);
    case 8:
        return ReadF32(cameraState, 0x30);
    case 9:
        return ReadF32(cameraState, 0x3C);
    case 10:
        return ReadF32(cameraState, 0x40);
    case 11:
        return ReadF32(cameraState, 0x44);
    case 12:
        return ReadF32(cameraState, 0x34);
    default:
        return ReadF32(cameraState, 0x18);
    }
}

// 0x007813D0 (D3DTnL_Renderer_F5.cpp:59).
float CameraOpticalDepth(const void* cameraState, const Vec3f& a, const Vec3f& b)
{
    if (!cameraState)
        return 0.0f;
    const float hi = (a.y > b.y) ? a.y : b.y;
    const float lo = (a.y < b.y) ? a.y : b.y;

    const float inv5 = 1.0f / CameraStateScalar(cameraState, 5);
    const float n4 = hi * inv5;
    const float n8 = lo * inv5;

    const float inv7 = 1.0f / CameraStateScalar(cameraState, 7);
    const float y0 = inv7 * hi;
    const float y1 = inv7 * lo;

    const float d2 = y0 - y1;
    const float c2 = (inv5 < d2) ? d2 : inv5;
    const double p = (y0 < 1.0f) ? static_cast<double>(y0) : 1.0;
    const double q = (y1 < 1.0f) ? static_cast<double>(y1) : 1.0;
    const float e = static_cast<float>(p - q);
    const float c4 = (e > inv5) ? e : inv5;
    const float g = c4 * (1.0f / c2);

    const float m14 = (n4 < 1.0f) ? n4 : 1.0f;
    const float m18 = (n8 < 1.0f) ? n8 : 1.0f;
    const float d1 = n4 - n8;
    const double d3 = static_cast<double>(m14) - static_cast<double>(m18);
    const float c1 = (inv5 < d1) ? d1 : inv5;
    const double c3 = (inv5 < d3) ? d3 : static_cast<double>(inv5);
    const float f = static_cast<float>(c3 * static_cast<double>(1.0f / c1));

    const float t = 1.0f - (m18 + m14) * 0.5f;
    const float v = static_cast<float>(1.0 - (p + q) * 0.5);

    const float a1 = CameraStateScalar(cameraState, 6) * t * f;
    const float a2 = CameraStateScalar(cameraState, 8) * v * g;

    const float dx = b.x - a.x;
    const float dy = b.y - a.y;
    const float dz = b.z - a.z;
    const float len = sqrtf(dz * dz + dy * dy + dx * dx);
    const float ny = (1.0f / len) * dy;
    const float w = (a2 + a1) * len;

    const float s10a = CameraStateScalar(cameraState, 10);
    const float x1 = (hi > s10a) ? hi : s10a;
    const float s10b = CameraStateScalar(cameraState, 10);
    const float x2 = (lo > s10b) ? lo : s10b;
    const float s11a = CameraStateScalar(cameraState, 11);
    const float z1 = (x1 < s11a) ? x1 : s11a;
    const float s11b = CameraStateScalar(cameraState, 11);
    const float z2 = (x2 < s11b) ? x2 : s11b;
    const float len2 = ((z1 - z2) * (1.0f / (hi - lo))) * len;

    const float ny0 = (ny > 0.0f) ? ny : 0.0f;
    const float k = (ny0 - 0.5f) * 4.8309173583984375f;
    float kc;
    if (k <= 1.0f)
        kc = (0.0f > k) ? 0.0f : k;
    else
        kc = 1.0f;
    return CameraStateScalar(cameraState, 9) * kc * len2 + w;
}

// E5Curve (D3DTnL_Renderer_E5.cpp:139).
double SaturationCurve(double x)
{
    if (0.0 < x)
    {
        double q = 1.0 - x;
        q *= q;
        q *= q;
        q *= q;
        return 1.0 - q;
    }
    double q = 1.0 + x;
    q *= q;
    q *= q;
    q *= q;
    return q - 1.0;
}

// 0x00410050: threshold 0x00995FC4 = 0x358637BD (1e-6f).
bool NormalizeVec3ToLength(Vec3f* v, float length)
{
    if (!v)
        return false;
    const float lenSq = v->x * v->x + v->y * v->y + v->z * v->z;
    if (lenSq >= 1e-6f)
    {
        const float scale = length / sqrtf(lenSq);
        v->x *= scale;
        v->y *= scale;
        v->z *= scale;
        return true;
    }
    return false;
}

// 0x007816C0 (D3DTnL_Renderer_E5.cpp:162).
float* UpdateCameraScatterState(void* cameraState0x128, const Vec3f& position)
{
    if (!cameraState0x128)
        return nullptr;
    uint8_t* cs = static_cast<uint8_t*>(cameraState0x128);

    const float nearScale = CameraStateScalar(cs, 0);
    const float farScale = CameraStateScalar(cs, 1);

    WriteF32(cs, 0xA8, ReadF32(cs, 0x48) * nearScale);
    WriteF32(cs, 0xAC, ReadF32(cs, 0x4C) * nearScale);
    WriteF32(cs, 0xB0, ReadF32(cs, 0x50) * nearScale);
    WriteF32(cs, 0xB4, 1.0f);

    WriteF32(cs, 0xB8, ReadF32(cs, 0x54) * nearScale);
    WriteF32(cs, 0xBC, ReadF32(cs, 0x58) * nearScale);
    WriteF32(cs, 0xC0, ReadF32(cs, 0x5C) * nearScale);
    WriteF32(cs, 0xC4, 1.0f);

    WriteF32(cs, 0xC8, ReadF32(cs, 0x60) * farScale);
    WriteF32(cs, 0xCC, ReadF32(cs, 0x64) * farScale);
    WriteF32(cs, 0xD0, ReadF32(cs, 0x68) * farScale);
    WriteF32(cs, 0xD4, 1.0f);

    WriteF32(cs, 0xD8, ReadF32(cs, 0x6C) * farScale);
    WriteF32(cs, 0xDC, ReadF32(cs, 0x70) * farScale);
    WriteF32(cs, 0xE0, ReadF32(cs, 0x74) * farScale);
    WriteF32(cs, 0xE4, 1.0f);

    const float e8 = ReadF32(cs, 0xA8) + ReadF32(cs, 0xC8);
    const float ec = ReadF32(cs, 0xCC) + ReadF32(cs, 0xAC);
    const float f0 = ReadF32(cs, 0xD0) + ReadF32(cs, 0xB0);
    const float f4 = ReadF32(cs, 0xD4) + ReadF32(cs, 0xB4);
    WriteF32(cs, 0xE8, e8);
    WriteF32(cs, 0xEC, ec);
    WriteF32(cs, 0xF0, f0);
    WriteF32(cs, 0xF4, f4);

    WriteF32(cs, 0xF8, (1e-6f < e8) ? (1.0f / e8) : e8);
    WriteF32(cs, 0xFC, (1e-6f < ec) ? (1.0f / ec) : ec);
    WriteF32(cs, 0x100, (1e-6f < f0) ? (1.0f / f0) : f0);
    WriteF32(cs, 0x104, 100000.0f);

    const float s4 = CameraStateScalar(cs, 4);
    const float s9 = CameraStateScalar(cs, 9);
    WriteF32(cs, 0x108, 1.0f - s4 * s4); // retail frames: g = .9 gives .19, 1.9, 1.8
    WriteF32(cs, 0x10C, s4 + 1.0f);
    WriteF32(cs, 0x110, s4 + s4);
    WriteF32(cs, 0x114, s9);

    const float log2e = static_cast<float>(1.0 / log(2.0));
    const Vec3f camOrigin = {ReadF32(cs, 0x00), ReadF32(cs, 0x04), ReadF32(cs, 0x08)};
    const float r = CameraOpticalDepth(cs, position, camOrigin);
    // Preserve exact original addition association: (F0 + EC) + E8.
    float sum = f0;
    sum += ec;
    sum += e8;
    const double p = pow(2.0, static_cast<double>(r * (sum * log2e * -0.33f)));
    float u = static_cast<float>(SaturationCurve(SaturationCurve(p)));
    if (!(0.1f < u))
        u = 0.1f;

    const float s10 = CameraStateScalar(cs, 10);
    WriteF32(cs, 0x78, u);
    WriteF32(cs, 0x7C, s10);
    WriteF32(cs, 0x80, u * 4.0f);
    WriteF32(cs, 0x84, 0.0f);

    const float s7 = CameraStateScalar(cs, 7);
    const float s8 = CameraStateScalar(cs, 8);
    const float s6 = CameraStateScalar(cs, 6);
    WriteF32(cs, 0x88, log2e);
    WriteF32(cs, 0x8C, s6);
    WriteF32(cs, 0x90, s8);
    WriteF32(cs, 0x94, 1.0f / s7);

    const float s3 = CameraStateScalar(cs, 3);
    const float s2 = CameraStateScalar(cs, 2);
    const float s5 = CameraStateScalar(cs, 5);
    const float s11 = CameraStateScalar(cs, 11);
    WriteF32(cs, 0x98, s3);
    WriteF32(cs, 0x9C, s2);
    WriteF32(cs, 0xA0, s11);
    WriteF32(cs, 0xA4, 1.0f / s5);

    Vec3f dir = {camOrigin.x - position.x, camOrigin.y - position.y, camOrigin.z - position.z};
    NormalizeVec3ToLength(&dir, 1.0f);
    const float s12 = CameraStateScalar(cs, 12);
    WriteF32(cs, 0x118, dir.x);
    WriteF32(cs, 0x11C, dir.y);
    WriteF32(cs, 0x120, dir.z);
    WriteF32(cs, 0x124, s12);

    return reinterpret_cast<float*>(cs + 0x78);
}

// 0x0077A0F0: 44-dword (0xB0-byte = 11-vec4) copy from cameraState + 0x78 into slot 4 + 0x10.
void CopyScatterBlock(const void* src0xB0, void* dst0xB0)
{
    if (!src0xB0 || !dst0xB0)
        return;
    memcpy(dst0xB0, src0xB0, kScatterCopyBytes);
}

void BuildScatterStateBlock(const uint8_t cameraStateIn[kCameraStateBytes], const Vec3f& position,
                            uint8_t* slot4BlockBase)
{
    if (!cameraStateIn || !slot4BlockBase)
        return;
    alignas(16) uint8_t scratch[kCameraStateBytes];
    memcpy(scratch, cameraStateIn, kCameraStateBytes);
    const float* scatter = UpdateCameraScatterState(scratch, position);
    CopyScatterBlock(scatter, slot4BlockBase + 0x10);
}

void BuildCameraProjection(float projX, float projY, float nearZ, float farZ, Mat4* outProj)
{
    if (!outProj)
        return;
    memset(outProj, 0, sizeof(*outProj));
    const float denom = farZ - nearZ;
    const float q = (fabsf(denom) > 1e-9f) ? (farZ / denom) : 1.0f;
    outProj->m[0] = (projX != 0.0f) ? (1.0f / projX) : 1.0f;
    outProj->m[5] = (projY != 0.0f) ? (1.0f / projY) : 1.0f;
    outProj->m[10] = q;
    outProj->m[11] = 1.0f;
    outProj->m[14] = -(q * nearZ);
}

void BuildNoCameraProjection(Mat4* outProj)
{
    if (!outProj)
        return;
    memset(outProj, 0, sizeof(*outProj));
    outProj->m[0] = 1.0f;
    outProj->m[5] = 1.0f;
    outProj->m[10] = 1.00049019f;
    outProj->m[11] = 1.0f;
    outProj->m[14] = -0.0490240231f;
}

void EvaluateEngineCamera(const void* cameraData, float projX, float projY, CameraSetupResult* out)
{
    if (!out)
        return;
    *out = CameraSetupResult();
    out->nearZ = 0.05f - 0.001f;
    out->nearGlobal = out->nearZ + 0.001f;

    if (!cameraData)
    {
        BuildNoCameraProjection(&out->projection);
        return;
    }

    const uint8_t* data = static_cast<const uint8_t*>(cameraData);
    float n = ReadF32(data, kCamDataOffNear);
    if (n < 0.05f)
        n = 0.05f;
    out->nearZ = n - 0.001f;
    out->farZ = ReadF32(data, kCamDataOffFar);
    out->nearGlobal = out->nearZ + 0.001f;
    out->position = {ReadF32(data, kCamDataOffPos), ReadF32(data, kCamDataOffPos + 4u),
                     ReadF32(data, kCamDataOffPos + 8u)};

    BuildCameraProjection(projX, projY, out->nearZ, out->farZ, &out->projection);
    memcpy(out->cameraWorld.m, data + kCamDataOffWorldMat, sizeof(out->cameraWorld.m));

    // W5.cpp:195 reads column 2 of the cached inverse camera matrix at data + 0x798 (+ 0x40 * bufferIdx);
    // 0x00663E00 fills data + 0x798 via Inverse(data + 0x758). If a synthetic caller only populated data + 0x758,
    // derive the view matrix from data + 0x758 so both real and synthetic camera records work identically.
    float view[16];
    memcpy(view, data + kCamDataOffViewMat, sizeof(view));
    float fx = view[2];
    float fy = view[6];
    float fz = view[10];
    if (fx * fx + fy * fy + fz * fz <= 1e-12f)
    {
        float invWorld[16];
        if (uniform::Inverse4(out->cameraWorld.m, invWorld))
        {
            fx = invWorld[2];
            fy = invWorld[6];
            fz = invWorld[10];
        }
    }

    // World up _0x00A06320 = {0.0f, 1.0f, 0.0f} (verified with fn.py --data 0x00A06320 12).
    constexpr float kWorldUpX = 0.0f, kWorldUpY = 1.0f, kWorldUpZ = 0.0f;
    float rx = fy * kWorldUpZ - fz * kWorldUpY;
    float ry = fz * kWorldUpX - fx * kWorldUpZ;
    float rz = fx * kWorldUpY - fy * kWorldUpX;
    const float rLenSq = rx * rx + ry * ry + rz * rz;
    if (rLenSq >= 1e-6f)
    {
        const float rInv = 1.0f / sqrtf(rLenSq);
        rx *= rInv;
        ry *= rInv;
        rz *= rInv;
    }

    const float ux = ry * fz - rz * fy;
    const float uy = rz * fx - rx * fz;
    const float uz = rx * fy - ry * fx;
    const float uLenSq = ux * ux + uy * uy + uz * uz;
    const float uInv = (uLenSq > 0.0f) ? (1.0f / sqrtf(uLenSq)) : 0.0f;

    out->slot0Pos = {out->position.x, out->position.y, out->position.z, 1.0f};
    out->slot0Up = {ux * uInv, uy * uInv, uz * uInv, 1.0f};
    out->slot0NegRight = {-rx, -ry, -rz, 1.0f};
    out->hasCamera = true;
}

void WriteCameraBasisToSlot0(uint8_t* slot0BlockBase, const CameraSetupResult& cam)
{
    if (!slot0BlockBase)
        return;
    memcpy(slot0BlockBase + 0x30, &cam.slot0Pos, sizeof(Vec4f));
    memcpy(slot0BlockBase + 0x40, &cam.slot0Up, sizeof(Vec4f));
    memcpy(slot0BlockBase + 0x50, &cam.slot0NegRight, sizeof(Vec4f));
}

void WriteThreadViewportBlock(uint8_t* slot32BlockBase, const ViewportRecord& rec, int32_t effX, int32_t effY,
                              int32_t effW, int32_t effH, float dt, const void* resolvedRenderedObj)
{
    if (!slot32BlockBase)
        return;
    WriteI32(slot32BlockBase, 0x70, effX);
    WriteI32(slot32BlockBase, 0x74, effY);
    WriteI32(slot32BlockBase, 0x78, effW);
    WriteI32(slot32BlockBase, 0x7C, effH);
    WriteU32(slot32BlockBase, 0x80, rec.flags);

    memcpy(slot32BlockBase + 0x30, rec.block188, sizeof(rec.block188));
    WriteF32(slot32BlockBase, 0x40, powf(0.94f, dt * 30.0f));
    memcpy(slot32BlockBase + 0x50, rec.block1A8, sizeof(rec.block1A8));

    memcpy(slot32BlockBase + 0x8C, &resolvedRenderedObj, sizeof(resolvedRenderedObj));

    memcpy(slot32BlockBase + 0x10, rec.block1B8, sizeof(rec.block1B8));
    memcpy(slot32BlockBase + 0x20, rec.block1C8, sizeof(rec.block1C8));
    WriteF32(slot32BlockBase, 0x60, rec.field1D8);
}

} // namespace camera
} // namespace fuelgx
