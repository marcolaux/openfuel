// Portable (host-testable) camera, frustum, optical-depth, atmospheric-scatter, and viewport state-block builders.
// No Vita SDK includes here or in camera_scatter.cpp.
// Decompiled references (FUELDecompilation/LIBPC_TNL):
//   - 0x00781000 (F5.cpp): 13-scalar camera state getter
//   - 0x007813D0 (F5.cpp): optical depth integral along a 3D segment
//   - 0x007816C0 (E5.cpp) + 0x0077A0F0: frustum corners, E5Curve, 11-vec4 ScatterConstant_Z (slot 4)
//   - 0x00843100 (W5.cpp): ThreadViewportConstant_Z (slot 32), camera D3D projection, view basis in slot 0
#pragma once

#include <stdint.h>

#include "fuelgx/gxm_targets.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{
namespace camera
{

constexpr uint32_t kEngineViewportBytes = 0x22Cu;
constexpr uint32_t kCameraStateBytes = 0x128u;
constexpr uint32_t kScatterCopyBytes = 0xB0u; // 11 vec4 (44 dwords) copied by 0x0077A0F0 into slot 4 +0x10..+0xBF

// Camera data block offsets (pointed to by *(cameraObj + 0x98), read by 0x00843100 in W5.cpp:164-195).
constexpr uint32_t kCamDataOffNear = 0x728u;
constexpr uint32_t kCamDataOffFar = 0x730u;
constexpr uint32_t kCamDataOffWorldMat = 0x758u;
constexpr uint32_t kCamDataOffViewMat = 0x798u;
constexpr uint32_t kCamDataOffPos = 0x82Cu;

// 0x00781000 (F5.cpp): reads one of the 13 derived scalars (indices 0..12) from a 0x128-byte cameraState block.
float CameraStateScalar(const void* cameraState, int index);

// 0x007813D0 (F5.cpp): fog / atmospheric optical-depth integral along segment a -> b.
float CameraOpticalDepth(const void* cameraState, const Vec3f& a, const Vec3f& b);

// E5Curve (E5.cpp): odd-symmetric 8th-power saturation curve: 1 - (1 - x)^8 for x > 0, (1 + x)^8 - 1 for x <= 0.
double SaturationCurve(double x);

// 0x00410050: normalises *v in place to `length` when |v|^2 >= 1e-6f; returns false and leaves *v untouched otherwise.
bool NormalizeVec3ToLength(Vec3f* v, float length);

// 0x007816C0 (E5.cpp): updates derived frustum/scatter fields inside a mutable 0x128-byte cameraState buffer for
// camera world `position` and returns `(float*)((uint8_t*)cameraState + 0x78)` (start of the 0xB0-byte scatter block).
float* UpdateCameraScatterState(void* cameraState0x128, const Vec3f& position);

// 0x0077A0F0: copies the 0xB0-byte (11 vec4) scatter block returned by 0x007816C0 into `dst` (slot 4 + 0x10).
void CopyScatterBlock(const void* src0xB0, void* dst0xB0);

// Runs 0x007816C0 on a mutable stack copy of `cameraStateIn` (so ViewportRecord stays immutable) and copies the
// 11 vec4s via 0x0077A0F0 into `slot4BlockBase + 0x10`.
void BuildScatterStateBlock(const uint8_t cameraStateIn[kCameraStateBytes], const Vec3f& position,
                            uint8_t* slot4BlockBase);

// D3D row-major projection matrix builders from 0x00843100 (W5.cpp:175-191, 241-249).
void BuildCameraProjection(float projX, float projY, float nearZ, float farZ, Mat4* outProj);
void BuildNoCameraProjection(Mat4* outProj);

struct CameraSetupResult
{
    float nearZ = 0.049f;                   // max(rawNear, 0.05f) - 0.001f (0.049f when no camera)
    float farZ = 0.0f;                      // cameraData +0x730
    float nearGlobal = 0.05f;               // nearZ + 0.001f (global 0x00A021D0)
    Vec3f position = {0.0f, 0.0f, 0.0f};    // cameraData +0x82C..+0x834 ({0,0,0} when no camera)
    Mat4 projection = {};                   // D3D projection matrix for SetProjectionMatrix
    Mat4 cameraWorld = {};                  // cameraData +0x758 for SetViewMatrix (valid when hasCamera)
    Vec4f slot0Pos = {0.0f, 0.0f, 0.0f, 1.0f};      // slot 0 +0x30
    Vec4f slot0Up = {0.0f, 1.0f, 0.0f, 1.0f};       // slot 0 +0x40
    Vec4f slot0NegRight = {-1.0f, 0.0f, 0.0f, 1.0f}; // slot 0 +0x50
    bool hasCamera = false;
};

// Evaluates camera projection, view matrix, near/far planes, and slot-0 orthonormal basis from `cameraData`
// (`*(cameraObj + 0x98)`). Passing `cameraData == nullptr` produces the original's no-camera defaults.
void EvaluateEngineCamera(const void* cameraData, float projX, float projY, CameraSetupResult* out);

// Writes `slot0Pos`, `slot0Up`, and `slot0NegRight` into `slot0BlockBase + 0x30..+0x5C` (W5.cpp:214-226).
void WriteCameraBasisToSlot0(uint8_t* slot0BlockBase, const CameraSetupResult& cam);

// Populates slot 32 (ThreadViewportConstant_Z) at exact W5.cpp:131-155 offsets (+0x10..+0x8C).
void WriteThreadViewportBlock(uint8_t* slot32BlockBase, const ViewportRecord& rec, int32_t effX, int32_t effY,
                              int32_t effW, int32_t effH, float dt, const void* resolvedRenderedObj);

} // namespace camera
} // namespace fuelgx
