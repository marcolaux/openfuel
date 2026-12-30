// fuelgx/renderer_z_base.h
//
// Portable C++17 representation of Zouna's `Renderer_Z` (0x3200 bytes on 32-bit ARMv7-A / x86, vtable
// 0x009C6514 in Engine/Includes/Renderer_Z.h) and its base-class methods (0x0064FAF0..0x00658F60 and
// 0x007731B0..0x00773530).
//
// Fixed-width 32-bit fields (`uint32_t` for 32-bit engine handles and pointers) guarantee that
// `sizeof(RendererZState) == 0x3200` and every `offsetof(RendererZState, ...)` static_assert hold
// identically on both 64-bit host unit tests and 32-bit PS Vita ARMv7-A builds.
#pragma once

#include <cstddef>
#include <cstdint>
#include <type_traits>

#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{

struct RendererZState;
struct RendererZHooks;

// ---------------------------------------------------------------------------------------------------------
// Constants matching Renderer_Z (0x0064FAF0..0x00658F60)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kRendererZSizeBytes = 0x3200u;
constexpr uint32_t kViewportZSizeBytes = 0x022Cu;
constexpr int32_t kRendererZViewportSlots = 6; // 0..3 split-screen viewports, 4 global/UI, 5 HUD/debug overlay

// ViewportZState::flags bits (0x00665F40, 0x006514C0, 0x00652870, 0x00843100).
constexpr uint32_t kViewportZDefaultFlags = 0x000F0800u;
constexpr uint32_t kViewportZManualDrawFlag = 0x00200000u; // skipped by slot 8 automatic loop (set on slot 5)
constexpr uint32_t kViewportZRenderToTargetFlag = 0x02000000u;

// RendererZState::engineFlags (+0x110C) bits (0x0064FAF0, 0x00658640, 0x00658650, 0x00843B80).
constexpr uint32_t kEngineFlagClearFrame = 0x0001u;
constexpr uint32_t kEngineFlagVsync = 0x0002u;
constexpr uint32_t kEngineFlagDefault = kEngineFlagClearFrame | kEngineFlagVsync; // 3 in 0x0064FAF0
constexpr uint32_t kEngineFlagAviCapture = 0x0400u;
constexpr uint32_t kEngineFlagCaptureShot = 0x0800u;

// Default QueueItem::renderFlags (+0x0D26 / +0x0E36) set by 0x0064FAF0, 0x00658F00, and 0x00858B50.
constexpr uint16_t kQueueItemDefaultRenderFlags = 0x008Fu;

// ---------------------------------------------------------------------------------------------------------
// Sub-structures inside Renderer_Z
// ---------------------------------------------------------------------------------------------------------

// 12-byte entry of the 16-level Gaussian blur pyramid table at Renderer_Z +0x1158 (0x007A9250).
struct GaussianLevelEntry
{
    float delta;    // +0x00
    int32_t scale;  // +0x04 (fixed-point 128 == 1.0)
    uint8_t flag;   // +0x08 (1 when step <= 1.0f)
    uint8_t pad[3]; // +0x09..+0x0B
};
static_assert(sizeof(GaussianLevelEntry) == 0x0Cu, "GaussianLevelEntry must be 12 bytes");

// Directional light layout read by Renderer_Z slot 79 (0x00657260: dir +0x10, color +0x1C, ambient +0x38).
struct BaseDirLight
{
    uint8_t pad00[0x10];
    Vec3f direction; // +0x10..+0x1B
    Vec3f color;     // +0x1C..+0x27
    uint8_t pad28[0x10];
    Vec3f ambient;   // +0x38..+0x43
};
static_assert(offsetof(BaseDirLight, direction) == 0x10u, "BaseDirLight::direction offset");
static_assert(offsetof(BaseDirLight, color) == 0x1Cu, "BaseDirLight::color offset");
static_assert(offsetof(BaseDirLight, ambient) == 0x38u, "BaseDirLight::ambient offset");

// Portable CPU buffer wrapper returned by Renderer_Z fallback slots 64..67 (0x007731B0..0x007732B0).
// Original 32-bit record is 12 bytes: { vptr (+0), reserved (+4), mallocData (+8) }.
struct BaseCpuBuffer
{
    uint32_t vptrPlaceholder = 0;
    uint32_t byteSize = 0;
    uint8_t* data = nullptr;
    uint32_t flags = 0;
    bool isIndexBuffer = false;
};

// One 0x22C-byte Viewport_Z slot inside Renderer_Z (+0x0004 + index * 0x22C, constructor 0x00665F40).
struct ViewportZState
{
    uint32_t vptrPlaceholder;     // +0x000: 0x009C6C5C in x86 COFF
    int32_t x;                    // +0x004
    int32_t y;                    // +0x008
    int32_t w;                    // +0x00C
    int32_t h;                    // +0x010
    uint32_t flags;               // +0x014: default 0x000F0800
    uint32_t worldHandle;         // +0x018: World_Z handle (0x00666320)
    uint32_t zoneOrSkyHandle;     // +0x01C
    uint32_t cameraNodeHandle;    // +0x020: Camera Node_Z handle (0x006663C0, 0x00843100, 0x00843890)
    uint32_t occluderNodeHandle;  // +0x024: Camera occluder Node_Z handle (0x00651770)
    uint32_t renderTargetHandle;  // +0x028: Target Bitmap_Z handle (0x00650F80 at renderer +0x2C + i*0x22C)
    float tanHalfFov;             // +0x02C: tan(fov * 0.5f) (0x006663C0)
    float lodTanScale;            // +0x030: LOD FOV ratio (0x00663790)
    float ratioScale;             // +0x034: w / (2 * tanHalfFov), default -1.0f
    float invAspect075;           // +0x038: 0.75f * (w / h), default -1.0f
    float projX;                  // +0x03C: 1 / P._11 = 0.75f * (w / h) * tanHalfFov * (pixelRatio / displayAspect)
    float projY;                  // +0x040: 1 / P._22 = 0.75f * tanHalfFov
    float frustumScaleX;          // +0x044: (3700.0f / w) * projX
    float frustumScaleY;          // +0x048: (3700.0f / w) * projY
    float invProjX;               // +0x04C: dfovX = (w * 0.5f) / projX, default -1.0f
    float invProjY;               // +0x050: dfovY = (h * 0.5f) / projY, default -1.0f
    float centerX;                // +0x054: x + w * 0.5f, default -1.0f
    float centerY;                // +0x058: y + h * 0.5f, default -1.0f
    uint16_t matrixId;            // +0x05C: matrix buffer id (0x00665F40 / 0x00650BC0)
    uint16_t pad_05E;             // +0x05E
    float cameraState[74];        // +0x060..+0x187: 0x128-byte atmospheric/scatter camera state (0x00780CE0)
    float hdrParams188[8];        // +0x188..+0x1A7: Bloom LuminanceScale/Bias/Scale/Star, ScreenLuminance, FakeHDR
    float tintParams1A8[4];       // +0x1A8..+0x1B7: ToneMapping Tint R, G, B, Lerp (default 1, 1, 1, 0)
    float toneMapParams1B8[4];    // +0x1B8..+0x1C7: AvgGray (0.9), WhiteLevel (25), 0.45, 2.0
    float postParams1C8[4];       // +0x1C8..+0x1D7: 0.2, 0.3, 1.0, 0.1
    float field1D8;               // +0x1D8: default 0.0f (copied to slot 32 +0x60 in 0x00843100)
    float field1DC;               // +0x1DC: default 0.0f (motion-blur param d in SetViewportDerivedConstants)
    float field1E0;               // +0x1E0: default 0.0f
    uint32_t manipulators[16];    // +0x1E4..+0x223: sorted ViewportManipulator handles (0x00666990)
    int32_t manipulatorCount;     // +0x224: active manipulator count (0..16)
    uint32_t rendererPtr;         // +0x228: 32-bit back-pointer to owning Renderer_Z

    // 0x00665F40 + 0x00780CE0 + 0x00780E10: initializes viewport & scatter defaults.
    void InitDefaults();

    // 0x006662A0: sets (x, y, w, h) and updates centerX = x + 0.5f * w, centerY = y + 0.5f * h.
    void SetRect(int32_t rx, int32_t ry, int32_t rw, int32_t rh);

    // 0x006662F0: reads (x, y, w, h).
    void GetRect(int32_t* outX, int32_t* outY, int32_t* outW, int32_t* outH) const;

    // 0x006663C0 + 0x00663790: computes frustum / projection ratios from horizontal FOV (radians),
    // viewport dimensions (w, h), global pixelRatio (0x00A2E8F4, default 4/3), and displayAspect (+0x1260).
    void UpdateFrustum(float fovRadians, float pixelRatio = 4.0f / 3.0f, float displayAspect = 4.0f / 3.0f,
                       float lodParam0 = 0.0f, float lodParam1 = 1.0f);

    // 0x00843100: builds the row-major D3DMATRIX projection matrix from projX, projY, nearZ, farZ.
    // Note: 0x00843100 clamps camera near >= 0.05f and subtracts 0.001f before calling this when a camera
    // is present; pass the effective nearZ/farZ directly or use BuildCameraProjectionMatrix.
    Mat4 BuildProjectionMatrix(float nearZ, float farZ) const;
    Mat4 BuildCameraProjectionMatrix(float cameraNear, float cameraFar, float* outEffectiveNear = nullptr) const;

    // Conversion helpers bridging ViewportZState (+0x0004 + i*0x22C) and fuelgx::ViewportRecord (gxm_targets.h).
    ViewportRecord ToViewportRecord(TargetHandle resolvedTarget = kNoTarget) const;
    void ApplyViewportRecord(const ViewportRecord& rec);
};
static_assert(std::is_standard_layout<ViewportZState>::value, "ViewportZState must be standard-layout");
static_assert(sizeof(ViewportZState) == kViewportZSizeBytes, "ViewportZState must be 0x22C bytes");
static_assert(offsetof(ViewportZState, x) == 0x004u, "ViewportZState::x");
static_assert(offsetof(ViewportZState, y) == 0x008u, "ViewportZState::y");
static_assert(offsetof(ViewportZState, w) == 0x00Cu, "ViewportZState::w");
static_assert(offsetof(ViewportZState, h) == 0x010u, "ViewportZState::h");
static_assert(offsetof(ViewportZState, flags) == 0x014u, "ViewportZState::flags");
static_assert(offsetof(ViewportZState, worldHandle) == 0x018u, "ViewportZState::worldHandle");
static_assert(offsetof(ViewportZState, cameraNodeHandle) == 0x020u, "ViewportZState::cameraNodeHandle");
static_assert(offsetof(ViewportZState, renderTargetHandle) == 0x028u, "ViewportZState::renderTargetHandle");
static_assert(offsetof(ViewportZState, tanHalfFov) == 0x02Cu, "ViewportZState::tanHalfFov");
static_assert(offsetof(ViewportZState, projX) == 0x03Cu, "ViewportZState::projX");
static_assert(offsetof(ViewportZState, projY) == 0x040u, "ViewportZState::projY");
static_assert(offsetof(ViewportZState, invProjX) == 0x04Cu, "ViewportZState::invProjX");
static_assert(offsetof(ViewportZState, invProjY) == 0x050u, "ViewportZState::invProjY");
static_assert(offsetof(ViewportZState, centerX) == 0x054u, "ViewportZState::centerX");
static_assert(offsetof(ViewportZState, centerY) == 0x058u, "ViewportZState::centerY");
static_assert(offsetof(ViewportZState, matrixId) == 0x05Cu, "ViewportZState::matrixId");
static_assert(offsetof(ViewportZState, cameraState) == 0x060u, "ViewportZState::cameraState");
static_assert(offsetof(ViewportZState, hdrParams188) == 0x188u, "ViewportZState::hdrParams188");
static_assert(offsetof(ViewportZState, tintParams1A8) == 0x1A8u, "ViewportZState::tintParams1A8");
static_assert(offsetof(ViewportZState, toneMapParams1B8) == 0x1B8u, "ViewportZState::toneMapParams1B8");
static_assert(offsetof(ViewportZState, postParams1C8) == 0x1C8u, "ViewportZState::postParams1C8");
static_assert(offsetof(ViewportZState, field1D8) == 0x1D8u, "ViewportZState::field1D8");
static_assert(offsetof(ViewportZState, field1DC) == 0x1DCu, "ViewportZState::field1DC");
static_assert(offsetof(ViewportZState, manipulators) == 0x1E4u, "ViewportZState::manipulators");
static_assert(offsetof(ViewportZState, manipulatorCount) == 0x224u, "ViewportZState::manipulatorCount");
static_assert(offsetof(ViewportZState, rendererPtr) == 0x228u, "ViewportZState::rendererPtr");

// Embedded 0x1008-byte 3D Perlin / fBm noise table at Renderer_Z +0x21E4..+0x31EB (0x00657B60).
struct PerlinNoiseZState
{
    float persistence;        // +0x0000: default 0.5f
    int32_t octaves;          // +0x0004: default 16 (0x10)
    float fbmGrid[512];       // +0x0008..+0x0807: 8x8x8 pre-evaluated fBm table
    float baseNoiseGrid[512]; // +0x0808..+0x1007: 8x8x8 smoothed base lattice noise

    // 0x00657B60 + 0x00657E40: initializes baseNoiseGrid and fbmGrid using a deterministic MSVC-compatible LCG.
    void InitDefaults(uint32_t seed = 1u);

    // 0x006582A0 + 0x00658580: trilinearly samples baseNoiseGrid wrapped mod 8, scaled by 0.125f.
    float SampleNoise3D(float x, float y, float z) const;

    // 0x006581A0: multi-octave fBm sum over [0, octaves).
    float SampleFbm3D(float x, float y, float z) const;
};
static_assert(std::is_standard_layout<PerlinNoiseZState>::value, "PerlinNoiseZState must be standard-layout");
static_assert(sizeof(PerlinNoiseZState) == 0x1008u, "PerlinNoiseZState must be 0x1008 bytes");
static_assert(offsetof(PerlinNoiseZState, persistence) == 0x0000u, "PerlinNoiseZState::persistence");
static_assert(offsetof(PerlinNoiseZState, octaves) == 0x0004u, "PerlinNoiseZState::octaves");
static_assert(offsetof(PerlinNoiseZState, fbmGrid) == 0x0008u, "PerlinNoiseZState::fbmGrid");
static_assert(offsetof(PerlinNoiseZState, baseNoiseGrid) == 0x0808u, "PerlinNoiseZState::baseNoiseGrid");

// ---------------------------------------------------------------------------------------------------------
// Decoupled callback / adapter hooks connecting RendererZState to fuelgx::Renderer & engine managers
// ---------------------------------------------------------------------------------------------------------

struct RendererZHooks
{
    // Optional back-end Renderer (e.g. GxmRenderer or test double). Base methods invoke virtuals on it
    // (Virtual106, SetupViewport, SetMaterial, ReleaseTextureSlot, DrawQuadRect, DrawString).
    Renderer* backend = nullptr;

    // Optional shared QueueItem* (e.g. &CurrentQueueItem()) kept synchronized with currentItem (+0x0D1C).
    QueueItem* sharedQueueItem = nullptr;

    // Optional handle resolver matching SetEngineHandleResolver (0x00A7C088 lookup).
    EngineHandleResolver resolveHandle = nullptr;

    // Default material for slot 60 (0x00652B00: resolves defaultMaterialHandle via resolveHandle first,
    // falling back to defaultMaterial when handle is 0 or unresolved).
    uint32_t defaultMaterialHandle = 0;
    const EngineMaterial* defaultMaterial = nullptr;
    uint32_t defaultMaterialGuestAddr = 0;

    // Optional callback for slot 77 (0x00650F80): invoked for every live resolved handle (vtable slot 13
    // MarkHandles in Zouna). Receives (handle, resolvedObject, user).
    void (*onMarkHandle)(uint32_t handle, void* resolvedObject, void* user) = nullptr;

    // Optional callback for slot 45 (0x00658A50): evaluates animated bitmap object at `depthKey` (+0x0D1C).
    // Returns true if valid/active so it should be bound in specialBitmaps[slotIdx].
    bool (*evalAnimatedBitmap)(uint32_t animBitmapAddr, float depthKey, void* user) = nullptr;

    // Optional callback for slot 7 (0x00651810 -> 0x00666660): draws world & manipulators for viewport `vpIndex`.
    void (*onDrawViewportWorld)(RendererZState& state, int32_t vpIndex, float dt, void* user) = nullptr;

    // Optional callback for slot 6 (0x00652900): trims per-viewport World_Z scratch buffers when dt != 0.
    void (*onTrimWorldScratch)(uint32_t worldHandle, void* resolvedWorld, void* user) = nullptr;

    // Optional callbacks synchronizing ViewportRecord (SetViewportRecord) and motion-blur derived constants
    // (gxm::SetViewportDerivedConstants) without link-time coupling to Vita-only translation units.
    void (*syncViewportRecord)(int index, const ViewportRecord& rec, void* user) = nullptr;
    void (*syncDerivedConstants)(float a, float b, float c, float d, float e, void* user) = nullptr;

    // Optional callback for slot 12 (0x00773530 -> 0x00773480): drains pending VB/IB deletion queues.
    void (*onTrimPools)(RendererZState& state, void* user) = nullptr;

    // Optional debug overlay gate (0x00A7D340 bit 0x10 in 0x00651810).
    bool enableDebugOverlay = false;

    void* user = nullptr;
};

// ---------------------------------------------------------------------------------------------------------
// RendererZState: exact 0x3200-byte memory layout of Zouna's Renderer_Z + portable C++17 base methods
// ---------------------------------------------------------------------------------------------------------

struct RendererZState
{
    // +0x0000..+0x0003: 32-bit vptr slot (0x009C6514 in Engine/Includes/Renderer_Z.h).
    uint32_t vptrPlaceholder;

    // +0x0004..+0x0D0B: 6 x 0x22C-byte Viewport_Z records (6 * 0x22C = 0x0D08 bytes -> ends at +0x0D0C).
    ViewportZState viewports[kRendererZViewportSlots];

    // +0x0D0C..+0x0D1B: viewport counts, back-buffer dimensions, and render-flag masks.
    int8_t nbViewports;          // +0x0D0C: active split-screen viewport count (1..4)
    int8_t activeViewport;       // +0x0D0D: currently selected viewport index (0..5)
    uint8_t pad_0D0E[2];         // +0x0D0E..+0x0D0F
    int32_t width;               // +0x0D10: back-buffer width (default 100, updated by SetSize 0x006514C0)
    int32_t height;              // +0x0D14: back-buffer height (default 100, updated by SetSize 0x006514C0)
    uint16_t renderFlagMaskOr;   // +0x0D18: default 0x0000 (0x00658F00)
    uint16_t renderFlagMaskAnd;  // +0x0D1A: default 0xFFFF (0x00658F00)

    // +0x0D1C..+0x0E2B: 0x110-byte current QueueItem record copied into the per-viewport list on EnqueueDrawItem.
    QueueItem currentItem;

    // +0x0E2C..+0x0F3B: 0x110-byte applied QueueItem record tracking GPU-bound state across draws:
    //   +0x0E30 (appliedItem + 0x04) = curKind
    //   +0x0E36 (appliedItem + 0x0A) = appliedRenderFlags
    //   +0x0E38 (appliedItem + 0x0C) = appliedFeatureMaskOr
    //   +0x0E3A (appliedItem + 0x0E) = appliedFeatureMaskAnd
    //   +0x0E80 (appliedItem + 0x54) = field_E80[176] (0xB0-byte applied StateSlotBinding)
    QueueItem appliedItem;

    // +0x0F3C..+0x0FEB: 0xB0-byte scratch StateSlotBinding synced against +0x0E80 during draw execution.
    uint8_t pendingSlotBinding[0xB0];
    uint32_t field_0FEC; // +0x0FEC..+0x0FEF

    // +0x0FF0..+0x108F: 40 named render-target Material_Z / Bitmap_Z handles (marked by slot 77 0x00650F80).
    uint32_t shadowSliceMaterialHandles[4]; // +0x0FF0..+0x0FFF ("GetShadowSliceMaterial" at [0], read by slot 48)
    uint32_t shadowSliceTargetHandles[4];   // +0x1000..+0x100F ("GetShadowSliceTarget" at [0], slot 46)
    uint32_t shadowSliceZBufferHandles[4];  // +0x1010..+0x101F ("GetShadowSliceZBuffer" at [0], slot 47)
    uint32_t cubeMapMaterialHandle;         // +0x1020 ("gCubeMapMaterial", slot 53)
    uint32_t cubeMapBitmapHandle;           // +0x1024 ("gCubeMapBitmap", slot 53)
    uint32_t cubeFaceMaterialHandles[6];    // +0x1028..+0x103F (read by slot 51: +0x1028 + 4*index)
    uint32_t cubeFaceBitmapHandles[6];      // +0x1040..+0x1057
    uint32_t cubeMapZHandles[6];            // +0x1058..+0x106F ("gCubeMapZ" at [0], slot 50)
    uint32_t extraTargetMaterialHandle;     // +0x1070
    uint32_t extraTargetBitmapHandle;       // +0x1074
    uint32_t gBufferMaterialHandle;         // +0x1078 ("gGBufferMaterial", slots 54 & 55)
    uint32_t gBufferBitmapHandle;           // +0x107C ("gGBufferBitmap", slot 54)
    uint32_t lightBufferMaterialHandle;     // +0x1080 ("gLightBufferMaterial", slots 58 & 59)
    uint32_t lightBufferBitmapHandle;       // +0x1084 ("gLightBufferBitmap", slot 58)
    uint32_t zBufferMaterialHandle;         // +0x1088 ("gZBufferMaterial", slots 56 & 57)
    uint32_t zBufferBitmapHandle;           // +0x108C ("gZBufferBitmap", slot 56)

    // +0x1090..+0x1157: LOD, queue double-buffer index, lighting/filtering settings, engine flags, motion blur.
    uint32_t dummyStateBlockPtr;      // +0x1090: returned by base slot 40 (0x00658AF0)
    float lodDistScale;               // +0x1094: default 10.0f
    float lodBias2;                   // +0x1098: default -1.0f
    int32_t lodRender;                // +0x109C: default 8 (1..8, "SetLodRender")
    int32_t lodFlag;                  // +0x10A0: default 1
    int32_t statsCounters[9];         // +0x10A4..+0x10C7: frame geometry/light/patch counters
    uint8_t queueBufferIdx;           // +0x10C8: double-buffered queue index (0 or 1)
    uint8_t pad_10C9[3];              // +0x10C9..+0x10CB
    float blinkTimer;                 // +0x10CC: default 0.0f
    float envScale[3];                // +0x10D0..+0x10DB: default (1, 1, 1) (slots 71, 72, 79)
    float activeCamPos[3];            // +0x10DC..+0x10E7: default (0, 0, 0) (slot 78)
    uint8_t field_10E8;               // +0x10E8: default 0
    uint8_t lightingType;             // +0x10E9: default 0 in Renderer_Z, 2 in D3D_Renderer_Z ("SetLIghtingType")
    uint8_t pad_10EA[2];              // +0x10EA..+0x10EB
    int32_t lodTexture;               // +0x10EC: default 0 ("SetLodTexture")
    int32_t textureQuality;           // +0x10F0: default 0
    int32_t textureFiltering;         // +0x10F4: default 0 (0..3, "SetTExtureFiltering")
    int32_t maxAnisotropy;            // +0x10F8: default 1 ("SetMaxAnisotropy")
    int32_t field_10FC;               // +0x10FC: default 0
    float mipmapLodBias;              // +0x1100: default 0.0f ("Tweak/Misc/MipmapLodBias")
    float prevMipmapLodBias;          // +0x1104: default -1.0f
    uint8_t vsyncFlag;                // +0x1108: default 0
    uint8_t pad_1109[3];              // +0x1109..+0x110B
    uint32_t engineFlags;             // +0x110C: default 3 (kEngineFlagDefault)
    float defaultColor4[4];           // +0x1110..+0x111F: default (0.5f, 0.5f, 0.5f, 1.0f)
    uint32_t field_1120[2];           // +0x1120..+0x1127
    float axisZ[3];                   // +0x1128..+0x1133: default (0.0f, 0.0f, 1.0f)
    float axisX[3];                   // +0x1134..+0x113F: default (1.0f, 0.0f, 0.0f)
    float field_1140;                 // +0x1140: default 10.0f
    float motionBlurScale;            // +0x1144: default 34.0f (written by slot 28 0x00658F60)
    float motionBlurMinRadius;        // +0x1148: default 0.0f ("Tweak/MotionBlur/MinRadius", S9b `a`)
    float motionBlurMaxRadius;        // +0x114C: default 1.0f ("Tweak/MotionBlur/MaxRadius", S9b `b`)
    float motionBlurFallOff;          // +0x1150: default 6.0f ("Tweak/MotionBlur/FallOff", S9b `c`)
    float motionBlurWeightDecrease;   // +0x1154: default 0.95f ("Tweak/MotionBlur/WeightDecrease", S9c `e`)

    // +0x1158..+0x12B8: Gaussian pyramid table, debug lighting colors, active frustum, compile thread & stats.
    GaussianLevelEntry gaussianTapTable[16]; // +0x1158..+0x1217 (0x007A9250)
    int32_t gaussianLevelCount;              // +0x1218
    float lightingColors[4][3];              // +0x121C..+0x124B (slots 73, 74, 79)
    float activeFrustum[5];                  // +0x124C..+0x125F: dfovX, dfovY, zScale, centerX, centerY (slots 16, 105)
    float displayAspect;                     // +0x1260: default 4.0f/3.0f (0x3FAAAAAB)
    float perfTimers[5];                     // +0x1264..+0x1277: default (30, 0, 30, 0, 30)
    uint32_t compileThreadObj[13];           // +0x1278..+0x12AB: embedded Thread_Z (0x34 bytes, stackSize +0x10 = 0x10000)
    uint8_t compileThreadStopFlag;           // +0x12AC
    uint8_t pad_12AD[3];                     // +0x12AD..+0x12AF
    uint32_t criticalSectionPtr;             // +0x12B0
    uint16_t compileShaderMask;              // +0x12B4 (slot 70)
    uint16_t pad_12B6;                       // +0x12B6
    float shaderCompileProgress;             // +0x12B8 (slot 69 0x00652AD0)

    // +0x12BC..+0x21E3: debug overlay formatted text buffers and smoothed frame-rate trackers (0x00651810).
    char debugTimeStr[0x100];         // +0x12BC..+0x13BB
    float debugRefreshCountdown;      // +0x13BC: default 0.0f
    char debugGpuStr[0x100];          // +0x13C0..+0x14BF
    float smoothedGpuFps;             // +0x14C0: default 60.0f
    char debugCpuStr[0x100];          // +0x14C4..+0x15C3
    float smoothedCpuFps;             // +0x15C4: default 60.0f
    char debugFpsStr[0x100];          // +0x15C8..+0x16C7
    float smoothedFps;                // +0x16C8: default 60.0f
    char debugStatLines[10][0x100];   // +0x16CC..+0x20CB
    int32_t globalMemStats[3];        // +0x20CC..+0x20D7
    char debugGifMemStr[0x100];       // +0x20D8..+0x21D7
    int32_t gifMemStats[3];           // +0x21D8..+0x21E3

    // +0x21E4..+0x31EB: embedded 3D Perlin / fBm noise generator (0x1008 bytes).
    PerlinNoiseZState perlinNoise;

    // +0x31EC..+0x31FF: DynArray_Z<VertexBuffer_Z*> (+0x31EC), DynArray_Z<IndexBuffer_Z*> (+0x31F4), tail dword.
    uint32_t vertexBuffersPacked; // +0x31EC: (count << 14) | spare
    uint32_t vertexBuffersPtr;    // +0x31F0: 32-bit pointer / handle to buffer array
    uint32_t indexBuffersPacked;  // +0x31F4: (count << 14) | spare
    uint32_t indexBuffersPtr;     // +0x31F8: 32-bit pointer / handle to buffer array
    uint32_t field_31FC;          // +0x31FC..+0x31FF

    // -----------------------------------------------------------------------------------------------------
    // Convenience field accessors for sub-fields inside appliedItem (+0x0E2C) and DynArray_Z headers
    // -----------------------------------------------------------------------------------------------------

    uint8_t curKind() const { return appliedItem.raw[0x04]; }               // +0x0E30
    void setCurKind(uint8_t k) { appliedItem.raw[0x04] = k; }               // +0x0E30
    uint16_t appliedRenderFlags() const { return appliedItem.renderFlags(); }      // +0x0E36
    void setAppliedRenderFlags(uint16_t f) { appliedItem.setRenderFlags(f); }      // +0x0E36
    uint16_t appliedFeatureMaskOr() const { return appliedItem.featureMaskOr(); }  // +0x0E38
    void setAppliedFeatureMaskOr(uint16_t m) { appliedItem.setFeatureMaskOr(m); }  // +0x0E38
    uint16_t appliedFeatureMaskAnd() const { return appliedItem.featureMaskAnd(); } // +0x0E3A
    void setAppliedFeatureMaskAnd(uint16_t m) { appliedItem.setFeatureMaskAnd(m); } // +0x0E3A

    uint32_t cpuVertexBufferCount() const { return vertexBuffersPacked >> 14; }
    uint32_t cpuVertexBufferSpare() const { return vertexBuffersPacked & 0x3FFFu; }
    uint32_t cpuIndexBufferCount() const { return indexBuffersPacked >> 14; }
    uint32_t cpuIndexBufferSpare() const { return indexBuffersPacked & 0x3FFFu; }

    // -----------------------------------------------------------------------------------------------------
    // Constructor / Destructor / Non-virtual Renderer_Z methods
    // -----------------------------------------------------------------------------------------------------

    // 0x0064FAF0: initializes all 0x3200 bytes to exact Renderer_Z constructor defaults.
    void InitDefaults(uint32_t noiseSeed = 1u);

    // Initializes +0x0004..+0x31FF to exact Renderer_Z constructor defaults without touching +0x0000
    // (safe when aliased by 32-bit polymorphic RendererZBase whose live C++ vptr resides at +0x0000).
    void InitFieldsDefaults(uint32_t noiseSeed = 1u);

    // 0x00650BA0 (slot 0) / 0x00650BC0: frees any CPU fallback vertex/index buffers owned by this state.
    void CleanupBaseResources();

    // 0x0064FB30 / 0x00858B50: resets a 0x110-byte QueueItem to default state (kind=1, flags=0x8F, maskAnd=0xFFFF).
    static void ResetQueueItemDefaults(QueueItem& item);

    // 0x006514C0: sets back-buffer size (+0x0D10/+0x0D14) and updates viewports 4 and 5.
    void SetSize(int32_t newWidth, int32_t newHeight, uint32_t selfGuestAddr = 0u);

    // 0x00658F00: updates renderFlagMaskOr (+0x0D18), renderFlagMaskAnd (+0x0D1A), and currentItem.renderFlags (+0x0D26).
    void SetRenderFlagMasks(uint16_t maskOr, uint16_t maskAnd);

    // 0x006516F0 / 0x00651720: bitwise OR / AND-NOT `flagMask` across active split-screen viewports 0..nbViewports-1.
    void EnableViewportFlags(uint32_t flagMask);
    void DisableViewportFlags(uint32_t flagMask);

    // 0x00652B50: returns index in [0, nbViewports) strictly containing (px, py), or -1.
    int32_t FindViewportAtPoint(int32_t px, int32_t py) const;

    // Synchronizes currentItem (+0x0D1C), viewports (+0x0004), and motion-blur derived constants (+0x1148..+0x1154)
    // with the attached RendererZHooks.
    void SyncToHooks(const RendererZHooks* hooks) const;

    // -----------------------------------------------------------------------------------------------------
    // Decompiled Renderer_Z base-class virtuals (Engine/Includes/Renderer_Z.h, vtable 0x009C6514)
    // -----------------------------------------------------------------------------------------------------

    // Slot 1, 0x00651470: calls SetSize(w, h), sets pixelRatio = 4/3, builds gaussianTapTable (+0x1158..+0x1218).
    bool BaseInitResolution(int32_t newWidth, int32_t newHeight, float* outGlobalPixelRatio = nullptr,
                            uint32_t selfGuestAddr = 0u);

    // Slot 6, 0x00652900: RenderAndPresent base pre-hook (calls slot 106 Virtual106, trims per-viewport world lists).
    void BasePreRender(float dt, const RendererZHooks* hooks = nullptr);

    // Slot 7, 0x00651810: SetupViewport base implementation (calls slot 105, dispatches world/HUD, updates FPS stats).
    void BaseSetupViewport(int32_t vpIndex, float dt, const RendererZHooks* hooks = nullptr);

    // Slot 8, 0x00652870: iterates active viewports 0..nbViewports-1 and 4..5, calling slot 7 when 0x200000 is clear.
    void BaseDrawActiveViewports(float dt, const RendererZHooks* hooks = nullptr);

    // Slot 12, 0x00773530 (-> 0x00773480): drains pending buffer deletion queues and returns 1.
    int8_t BaseTrimPools(const RendererZHooks* hooks = nullptr);

    // Slot 15, 0x00651560: configures 1..4 split-screen viewports across (width, height) and sets nbViewports (+0x0D0C).
    void BaseInitViewports(int32_t splitCount, uint32_t selfGuestAddr = 0u);

    // Slot 16, 0x00658C80 (base) & 0x00843840 (D3D_Renderer_Z override, negating activeFrustum[1]).
    void BaseGetActiveProjectionParams(float* out0, float* out1, float* out2, float* out3, float* out4) const;
    void GetActiveProjectionParamsD3D(float* out0, float* out1, float* out2, float* out3, float* out4) const;

    // Slot 17, 0x00658C70 (base returns false) & 0x00843890 (D3D_Renderer_Z per-viewport projection query).
    static bool BaseQueryViewportProjection(int32_t, float*, float*, float*, float*, float*) { return false; }
    bool QueryViewportProjectionD3D(int32_t vpIndex, float* out0, float* out1, float* out2, float* out3, float* out4,
                                    const RendererZHooks* hooks = nullptr) const;

    // Slots 22..25, 0x00658C00..0x00658BD0: global clear color setter & base color-correction getters (0, 1, 1).
    static void BaseSetClearColor(const Vec4f& color, Vec4f* outGlobalClearColor);
    float BaseGetColorCorrectionA() const { return 0.0f; } // Slot 23, 0x00658BF0
    float BaseGetColorCorrectionB() const { return 1.0f; } // Slot 24, 0x00658BE0
    float BaseGetColorCorrectionC() const { return 1.0f; } // Slot 25, 0x00658BD0

    // Slot 28, 0x00658F60: stores motion-blur scale at +0x1144.
    void BaseSetMotionBlurScale(float scale) { motionBlurScale = scale; }

    // Slot 29, 0x00658BA0: base EnqueueDrawItem returns -1.
    int32_t BaseEnqueueDrawItem(uint32_t = 0u, uint32_t = 0u) const { return -1; }

    // Slot 40, 0x00658AF0: base AcquireStateBlock returns +0x1090.
    uint32_t BaseAcquireStateBlock(uint32_t = 0u) const { return dummyStateBlockPtr; }

    // Slot 43, 0x00658AC0: base SetMaterial writes +0x0D30 (currentItem + 0x14).
    void BaseSetMaterial(uint32_t materialAddr, const RendererZHooks* hooks = nullptr);

    // Slot 44, 0x00658AA0: writes specialBitmaps[slotIdx] at +0x0D34 + 4 * slotIdx.
    void BaseSetSpecialBitmap(uint32_t bitmapAddr, int32_t slotIdx, const RendererZHooks* hooks = nullptr);

    // Slot 45, 0x00658A50: evaluates animated bitmap at currentItem.depthKey() (+0x0D1C) and binds or clears slotIdx.
    void BaseSetAnimatedSpecialBitmap(uint32_t animBitmapAddr, int32_t slotIdx, const RendererZHooks* hooks = nullptr);

    // Slot 60, 0x00652B00: resolves engine default material handle/pointer and forwards to SetMaterial.
    void BaseSetDefaultMaterial(const RendererZHooks* hooks = nullptr);

    // Slot 62, 0x00658940: calls slot 61 ReleaseTextureSlot(slotId) and returns 0xFFFF.
    uint16_t BaseReleaseBitmapSlot(uint16_t slotId, const RendererZHooks* hooks = nullptr);

    // Slot 63, 0x00658930: returns -1.0f.
    float BaseVirtual63() const { return -1.0f; }

    // Slots 64..67, 0x007731B0..0x007732B0: CPU-backed VertexBuffer / IndexBuffer fallback pool (+0x31EC / +0x31F4).
    BaseCpuBuffer* BaseCreateVertexBuffer(uint32_t lengthBytes, uint32_t flags = 0u);
    BaseCpuBuffer* BaseCreateIndexBuffer(uint32_t indexCount, uint32_t flags = 0u);
    void BaseDestroyVertexBuffer(BaseCpuBuffer* buffer);
    void BaseDestroyIndexBuffer(BaseCpuBuffer* buffer);

    // Slots 68..70, 0x00658920, 0x00652AD0, 0x00658910: shader build progress & thread defaults.
    float BaseBuildShaderPrograms(uint32_t = 0u) const { return 1.0f; }       // Slot 68, 0x00658920
    float BaseGetShaderCompileProgress() const { return shaderCompileProgress; } // Slot 69, 0x00652AD0
    bool BaseStartShaderCompileThread(int32_t = 0) const { return true; }     // Slot 70, 0x00658910

    // Slots 71..74, 0x00657200..0x00658840: environment lighting scale & debug highlight colors.
    void BaseSetEnvLightingScale(float dirScale, float ambScale, float extraScale);
    void BaseGetEnvLightingScale(float* outDirScale, float* outAmbScale, float* outExtraScale) const;
    void BaseApplyDebugHighlightColors(Vec3f* outCol0, Vec3f* outCol1, uint32_t nodeFlags2C) const;
    void BaseSetDebugLightingColors(const Vec3f& ambOverride, const Vec3f& dirOverride, const Vec3f& debugCol0,
                                    const Vec3f& debugCol1);

    // Slots 75..76, 0x00658830, 0x00658820.
    int32_t BaseVirtual75() const { return 0; }
    float BaseVirtual76(int32_t = 0) const { return 0.0f; }

    // Slot 77, 0x00650F80: walks all 6 viewport renderTargetHandles + all 40 named target handles (+0x0FF0..+0x108C)
    // and invokes hooks->onMarkHandle on each resolved live object. Returns the number of live handles marked.
    uint32_t BaseMarkHandles(const RendererZHooks* hooks) const;

    // Slot 78, 0x006587F0: stores active camera world position at +0x10DC..+0x10E4.
    void BaseSetActiveCameraPos(const Vec3f& pos);

    // Slot 79, 0x00657260: directional + ambient vertex lighting modulation, clamped per channel to [0, 1].
    void BaseApplyDirectionalLighting(uint32_t drawInfoFlags110, Vec3f* inoutColor, const Vec3f& normal,
                                      const BaseDirLight& light) const;

    // Slot 80, 0x006573F0: plane-distance alpha fade: inoutPosAlpha->w = 1 - clamp(dot3 + plane.w, 0, 255) / 255.
    void BaseApplyPlaneFadeAlpha(Vec4f* inoutPosAlpha, const Vec4f& plane) const;

    // Slots 99..100, 0x006586B0, 0x00658690: fills remap[0..count-1] with identity permutation 0..count-1.
    int32_t BaseOptimizeVertices(const void* indices, uint32_t faceCount, int32_t vertexCount, bool is32BitIndices,
                                 uint32_t* vertexRemap) const;
    int32_t BaseOptimizeFaces(void* indices, int32_t faceCount, uint32_t vertexCount, uint8_t is32BitIndices,
                              uint32_t* faceRemap) const;

    // Slots 103..104, 0x00658650, 0x00658640: sets / clears kEngineFlagAviCapture (0x400) in engineFlags (+0x110C).
    void BaseBeginAviCapture(int32_t fps = 30, int32_t quality = 30, uint32_t* inoutGlobalFlagsLow = nullptr);
    void BaseEndAviCapture();

    // Slot 105, 0x00651770: selects activeViewport (+0x0D0D), zeroes activeCamPos, calls Virtual106, copies
    // lightingType (+0x10E9) to currentItem.variant (+0x0D24), and copies viewport projection fields to +0x124C..+0x125C.
    void BaseSetActiveViewport(int32_t vpIndex, const RendererZHooks* hooks = nullptr);
};

// ---------------------------------------------------------------------------------------------------------
// Standalone math & font helpers decompiled from Renderer_Z / LIBPC_TNL
// ---------------------------------------------------------------------------------------------------------

// 0x00412320: second-order Taylor exponential smoother used by Renderer_Z slot 7 (0x00651810) for FPS/GPU/CPU stats.
float SmoothExponentialZ(float current, float target, float factor, float dt);

// 0x007A9150 + 0x007A9250: populates up to 15 levels in `outTable[0..15]` for a target of `width x height`.
int32_t ComputeGaussianPyramidTable(int32_t width, int32_t height, GaussianLevelEntry outTable[16]);

// 0x00657690: 8-tap normalized power-decay blur weights into `outFloat4x8[k * 4 + 2]` (z component of each float4).
void ComputeMotionBlurTapWeights(float* outFloat4x8, float decay);

// 0x00851ED0: populates the 256-entry debug font glyph UV table (codes 32..254 in a 128x128 16x16-cell 8x8 atlas,
// +0.25 texel bias) suitable for fuelgx::SetFont.
void BuildDebugFontGlyphTable(FontGlyph outGlyphs[256]);

// ---------------------------------------------------------------------------------------------------------
// Polymorphic Renderer_Z base deriving directly from Renderer on all platforms:
//   - 32-bit (ARMv7-A PS Vita): Renderer supplies the single 4-byte vptr at +0x0000, followed by 0x31FC
//     state bytes so sizeof(RendererZBase) == 0x3200 and ZState() aliases `this` with zero pointer adjustment.
//   - 64-bit (host unit tests): embeds RendererZState zState_ while preserving sizeof(RendererZState) == 0x3200.
// ---------------------------------------------------------------------------------------------------------
class RendererZBase : public Renderer
{
public:
    RendererZBase() { InitZStateDefaults(); }
    ~RendererZBase() override = default;

#if UINTPTR_MAX == 0xFFFFFFFFu
    alignas(4) uint8_t stateBytes_[kRendererZSizeBytes - sizeof(void*)];

    RendererZState& ZState() { return *reinterpret_cast<RendererZState*>(this); }
    const RendererZState& ZState() const { return *reinterpret_cast<const RendererZState*>(this); }
#else
    RendererZState zState_;

    RendererZState& ZState() { return zState_; }
    const RendererZState& ZState() const { return zState_; }
#endif

    // Initializes +0x0004..+0x31FF (and vptrPlaceholder on 64-bit) without disturbing the live C++ vptr at +0x0000.
    void InitZStateDefaults(uint32_t noiseSeed = 1u)
    {
#if UINTPTR_MAX == 0xFFFFFFFFu
        ZState().InitFieldsDefaults(noiseSeed);
#else
        zState_.InitDefaults(noiseSeed);
#endif
    }
};
#if UINTPTR_MAX == 0xFFFFFFFFu
static_assert(sizeof(RendererZBase) == kRendererZSizeBytes, "32-bit RendererZBase must be exactly 0x3200 bytes");
static_assert(alignof(RendererZBase) == alignof(RendererZState),
              "32-bit RendererZBase alignment must match RendererZState");
#endif

// ---------------------------------------------------------------------------------------------------------
// Compile-time layout & offset verification across both 64-bit host and 32-bit PS Vita
// ---------------------------------------------------------------------------------------------------------

static_assert(std::is_standard_layout<RendererZState>::value, "RendererZState must be standard-layout");
static_assert(sizeof(RendererZState) == kRendererZSizeBytes, "RendererZState must be exactly 0x3200 bytes");

static_assert(offsetof(RendererZState, vptrPlaceholder) == 0x0000u, "+0x0000 vptr");
static_assert(offsetof(RendererZState, viewports) == 0x0004u, "+0x0004 viewports[0..5]");
static_assert(offsetof(RendererZState, viewports) + 6u * sizeof(ViewportZState) == 0x0D0Cu, "6 * 0x22C == 0x0D08");
static_assert(offsetof(RendererZState, nbViewports) == 0x0D0Cu, "+0x0D0C nbViewports");
static_assert(offsetof(RendererZState, activeViewport) == 0x0D0Du, "+0x0D0D activeViewport");
static_assert(offsetof(RendererZState, width) == 0x0D10u, "+0x0D10 width");
static_assert(offsetof(RendererZState, height) == 0x0D14u, "+0x0D14 height");
static_assert(offsetof(RendererZState, renderFlagMaskOr) == 0x0D18u, "+0x0D18 renderFlagMaskOr");
static_assert(offsetof(RendererZState, renderFlagMaskAnd) == 0x0D1Au, "+0x0D1A renderFlagMaskAnd");
static_assert(offsetof(RendererZState, currentItem) == 0x0D1Cu, "+0x0D1C currentItem (0x110 bytes)");
static_assert(offsetof(RendererZState, appliedItem) == 0x0E2Cu, "+0x0E2C appliedItem (0x110 bytes)");
static_assert(offsetof(RendererZState, appliedItem) + 0x04u == 0x0E30u, "+0x0E30 curKind");
static_assert(offsetof(RendererZState, appliedItem) + 0x0Au == 0x0E36u, "+0x0E36 appliedRenderFlags");
static_assert(offsetof(RendererZState, appliedItem) + 0x0Cu == 0x0E38u, "+0x0E38 appliedFeatureMaskOr");
static_assert(offsetof(RendererZState, appliedItem) + 0x0Eu == 0x0E3Au, "+0x0E3A appliedFeatureMaskAnd");
static_assert(offsetof(RendererZState, appliedItem) + 0x54u == 0x0E80u, "+0x0E80 field_E80[176]");
static_assert(offsetof(RendererZState, pendingSlotBinding) == 0x0F3Cu, "+0x0F3C pendingSlotBinding[176]");
static_assert(offsetof(RendererZState, shadowSliceMaterialHandles) == 0x0FF0u, "+0x0FF0 shadowSliceMaterialHandles");
static_assert(offsetof(RendererZState, shadowSliceTargetHandles) == 0x1000u, "+0x1000 shadowSliceTargetHandles");
static_assert(offsetof(RendererZState, shadowSliceZBufferHandles) == 0x1010u, "+0x1010 shadowSliceZBufferHandles");
static_assert(offsetof(RendererZState, cubeMapMaterialHandle) == 0x1020u, "+0x1020 cubeMapMaterialHandle");
static_assert(offsetof(RendererZState, cubeMapBitmapHandle) == 0x1024u, "+0x1024 cubeMapBitmapHandle");
static_assert(offsetof(RendererZState, cubeFaceMaterialHandles) == 0x1028u, "+0x1028 cubeFaceMaterialHandles");
static_assert(offsetof(RendererZState, cubeFaceBitmapHandles) == 0x1040u, "+0x1040 cubeFaceBitmapHandles");
static_assert(offsetof(RendererZState, cubeMapZHandles) == 0x1058u, "+0x1058 cubeMapZHandles");
static_assert(offsetof(RendererZState, extraTargetMaterialHandle) == 0x1070u, "+0x1070 extraTargetMaterialHandle");
static_assert(offsetof(RendererZState, extraTargetBitmapHandle) == 0x1074u, "+0x1074 extraTargetBitmapHandle");
static_assert(offsetof(RendererZState, gBufferMaterialHandle) == 0x1078u, "+0x1078 gBufferMaterialHandle");
static_assert(offsetof(RendererZState, gBufferBitmapHandle) == 0x107Cu, "+0x107C gBufferBitmapHandle");
static_assert(offsetof(RendererZState, lightBufferMaterialHandle) == 0x1080u, "+0x1080 lightBufferMaterialHandle");
static_assert(offsetof(RendererZState, lightBufferBitmapHandle) == 0x1084u, "+0x1084 lightBufferBitmapHandle");
static_assert(offsetof(RendererZState, zBufferMaterialHandle) == 0x1088u, "+0x1088 zBufferMaterialHandle");
static_assert(offsetof(RendererZState, zBufferBitmapHandle) == 0x108Cu, "+0x108C zBufferBitmapHandle");
static_assert(offsetof(RendererZState, dummyStateBlockPtr) == 0x1090u, "+0x1090 dummyStateBlockPtr");
static_assert(offsetof(RendererZState, lodDistScale) == 0x1094u, "+0x1094 lodDistScale");
static_assert(offsetof(RendererZState, lodBias2) == 0x1098u, "+0x1098 lodBias2");
static_assert(offsetof(RendererZState, lodRender) == 0x109Cu, "+0x109C lodRender");
static_assert(offsetof(RendererZState, lodFlag) == 0x10A0u, "+0x10A0 lodFlag");
static_assert(offsetof(RendererZState, statsCounters) == 0x10A4u, "+0x10A4 statsCounters");
static_assert(offsetof(RendererZState, queueBufferIdx) == 0x10C8u, "+0x10C8 queueBufferIdx");
static_assert(offsetof(RendererZState, blinkTimer) == 0x10CCu, "+0x10CC blinkTimer");
static_assert(offsetof(RendererZState, envScale) == 0x10D0u, "+0x10D0 envScale");
static_assert(offsetof(RendererZState, activeCamPos) == 0x10DCu, "+0x10DC activeCamPos");
static_assert(offsetof(RendererZState, lightingType) == 0x10E9u, "+0x10E9 lightingType");
static_assert(offsetof(RendererZState, lodTexture) == 0x10ECu, "+0x10EC lodTexture");
static_assert(offsetof(RendererZState, textureQuality) == 0x10F0u, "+0x10F0 textureQuality");
static_assert(offsetof(RendererZState, textureFiltering) == 0x10F4u, "+0x10F4 textureFiltering");
static_assert(offsetof(RendererZState, maxAnisotropy) == 0x10F8u, "+0x10F8 maxAnisotropy");
static_assert(offsetof(RendererZState, mipmapLodBias) == 0x1100u, "+0x1100 mipmapLodBias");
static_assert(offsetof(RendererZState, prevMipmapLodBias) == 0x1104u, "+0x1104 prevMipmapLodBias");
static_assert(offsetof(RendererZState, vsyncFlag) == 0x1108u, "+0x1108 vsyncFlag");
static_assert(offsetof(RendererZState, engineFlags) == 0x110Cu, "+0x110C engineFlags");
static_assert(offsetof(RendererZState, defaultColor4) == 0x1110u, "+0x1110 defaultColor4");
static_assert(offsetof(RendererZState, field_1140) == 0x1140u, "+0x1140 field_1140");
static_assert(offsetof(RendererZState, motionBlurScale) == 0x1144u, "+0x1144 motionBlurScale");
static_assert(offsetof(RendererZState, motionBlurMinRadius) == 0x1148u, "+0x1148 motionBlurMinRadius");
static_assert(offsetof(RendererZState, motionBlurMaxRadius) == 0x114Cu, "+0x114C motionBlurMaxRadius");
static_assert(offsetof(RendererZState, motionBlurFallOff) == 0x1150u, "+0x1150 motionBlurFallOff");
static_assert(offsetof(RendererZState, motionBlurWeightDecrease) == 0x1154u, "+0x1154 motionBlurWeightDecrease");
static_assert(offsetof(RendererZState, gaussianTapTable) == 0x1158u, "+0x1158 gaussianTapTable");
static_assert(offsetof(RendererZState, gaussianLevelCount) == 0x1218u, "+0x1218 gaussianLevelCount");
static_assert(offsetof(RendererZState, lightingColors) == 0x121Cu, "+0x121C lightingColors");
static_assert(offsetof(RendererZState, activeFrustum) == 0x124Cu, "+0x124C activeFrustum[0..4]");
static_assert(offsetof(RendererZState, displayAspect) == 0x1260u, "+0x1260 displayAspect");
static_assert(offsetof(RendererZState, perfTimers) == 0x1264u, "+0x1264 perfTimers");
static_assert(offsetof(RendererZState, compileThreadObj) == 0x1278u, "+0x1278 compileThreadObj");
static_assert(offsetof(RendererZState, compileThreadStopFlag) == 0x12ACu, "+0x12AC compileThreadStopFlag");
static_assert(offsetof(RendererZState, criticalSectionPtr) == 0x12B0u, "+0x12B0 criticalSectionPtr");
static_assert(offsetof(RendererZState, compileShaderMask) == 0x12B4u, "+0x12B4 compileShaderMask");
static_assert(offsetof(RendererZState, shaderCompileProgress) == 0x12B8u, "+0x12B8 shaderCompileProgress");
static_assert(offsetof(RendererZState, debugTimeStr) == 0x12BCu, "+0x12BC debugTimeStr");
static_assert(offsetof(RendererZState, debugRefreshCountdown) == 0x13BCu, "+0x13BC debugRefreshCountdown");
static_assert(offsetof(RendererZState, debugGpuStr) == 0x13C0u, "+0x13C0 debugGpuStr");
static_assert(offsetof(RendererZState, smoothedGpuFps) == 0x14C0u, "+0x14C0 smoothedGpuFps");
static_assert(offsetof(RendererZState, debugCpuStr) == 0x14C4u, "+0x14C4 debugCpuStr");
static_assert(offsetof(RendererZState, smoothedCpuFps) == 0x15C4u, "+0x15C4 smoothedCpuFps");
static_assert(offsetof(RendererZState, debugFpsStr) == 0x15C8u, "+0x15C8 debugFpsStr");
static_assert(offsetof(RendererZState, smoothedFps) == 0x16C8u, "+0x16C8 smoothedFps");
static_assert(offsetof(RendererZState, debugStatLines) == 0x16CCu, "+0x16CC debugStatLines");
static_assert(offsetof(RendererZState, globalMemStats) == 0x20CCu, "+0x20CC globalMemStats");
static_assert(offsetof(RendererZState, debugGifMemStr) == 0x20D8u, "+0x20D8 debugGifMemStr");
static_assert(offsetof(RendererZState, gifMemStats) == 0x21D8u, "+0x21D8 gifMemStats");
static_assert(offsetof(RendererZState, perlinNoise) == 0x21E4u, "+0x21E4 perlinNoise");
static_assert(offsetof(RendererZState, vertexBuffersPacked) == 0x31ECu, "+0x31EC vertexBuffersPacked");
static_assert(offsetof(RendererZState, vertexBuffersPtr) == 0x31F0u, "+0x31F0 vertexBuffersPtr");
static_assert(offsetof(RendererZState, indexBuffersPacked) == 0x31F4u, "+0x31F4 indexBuffersPacked");
static_assert(offsetof(RendererZState, indexBuffersPtr) == 0x31F8u, "+0x31F8 indexBuffersPtr");
static_assert(offsetof(RendererZState, field_31FC) == 0x31FCu, "+0x31FC field_31FC");

} // namespace fuelgx
