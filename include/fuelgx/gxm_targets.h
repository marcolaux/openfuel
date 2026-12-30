// fuelgx/gxm_targets.h
//
// Render targets, scenes per target, viewport records and the frame draw queue of the GXM back end
// (docs/BACKEND.md has the full description and every open point). Non-virtual on purpose: renderer.h is
// untouched. Single renderer instance, single render thread; every function needs an initialised GxmRenderer.
// Vita only (SDK headers).
#pragma once

#include <functional>
#include <stdint.h>

#include "fuelgx/renderer.h"
#include "fuelgx/ui_depth_tiles.h"

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------------------
// 1. Targets
// ---------------------------------------------------------------------------------------------------------

using TargetHandle = int32_t;
constexpr TargetHandle kNoTarget = -1;

enum class TargetColorFormat : uint8_t
{
    None,      // depth only
    U8U8U8U8,  // GXM U8U8U8U8_ARGB (formats.h kRenderTargetFormats, "main / screen copy / shrunk copy / bloom")
    F32_R,     // R32F (shadow atlas colour)
    F16x4,     // A16B16G16R16F (HDR scene)
    U16_R,     // R16 UNORM (shadow atlas measurement variant)
    F16_R,     // R16F (shadow atlas measurement variant)
};

// The targets of the frame (docs/RENDER_GRAPH.md section 1, docs/LIGHTING.md). The first seven exist after Initialize or on
// first use (the shadow atlas is created on first use, as the original's getter does); user targets follow.
enum NamedTarget : TargetHandle
{
    kTargetBackBuffer = 0,  // T01 display buffer (current of 3) + T02 depth-stencil. No texture slot.
    kTargetShadowAtlas = 1, // T15 colour F32_R 512 x 2048 + T16 depth S8D24 (created on first use)
    kTargetMain = 2,        // T03 "RenderTarget texture": 960 x 544 F16x4 (linear HDR), colour only
    kTargetScreenCopy = 3,  // T04 "ScreenCopy texture": 960 x 544 F16x4, colour only (refraction)
    kTargetShrunkCopy = 4,  // T05 "ShrinkedScreenCopy texture": 128 x 128 F16x4 as in retail, one scene pixel per texel (start of the post effects)
    kTargetBloomA = 5,      // T11 work target A: 128 x 128 U8U8U8U8, colour only
    kTargetBloomB = 6,      // T11 work target B
    kNamedTargetCount = 7,
};

constexpr uint32_t kBloomSize = 128;

struct TargetCreateDesc
{
    uint16_t width = 0;
    uint16_t height = 0;
    TargetColorFormat color = TargetColorFormat::U8U8U8U8;
    bool depthStencil = false; // S8D24 surface, bound to every scene of the target
    const char* name = "user"; // for the log; must stay valid
};

// Creates a user target (colour surface and / or depth-stencil, SceGxmRenderTarget, texture slot of the colour part).
// Returns kNoTarget on failure (logged). Call after Initialize.
TargetHandle CreateTarget(const TargetCreateDesc& desc);
struct TargetDescriptor;
// A cube of F16x4 faces with depth, drawn one face per frame; TargetTextureSlot gives its texture. Vita3K does not sample
// surfaces it has drawn as a cube: with sb::ShaderLodBias() the target is a strip of the faces, one below the other, and
// the pixel shaders look it up as such (hlsl2cg::Options::cube_strip_samplers).
TargetHandle CreateCubeTarget(uint16_t size, const char* name);
// Chooses the face (+X, -X, +Y, -Y, +Z, -Z) of the next frame and fills in the descriptor of its draws, which have to
// cover it.
bool SetCubeTargetFace(TargetHandle h, uint32_t face, TargetDescriptor* out);
// Releases a user target. Named targets are released by Shutdown. Never call while its scene is open.
void DestroyTarget(TargetHandle h);

bool IsTargetValid(TargetHandle h); // creates a lazily created named target (the shadow atlas) on first ask
// Texture slot (gxm_textures.h) that samples the colour surface of the target; kNoTextureSlot if there is none (back
// buffer, depth-only target, failure). The slot belongs to the target: do not release it. Sampling a target inside
// its own scene is a hazard the library does not check for the immediate textured path (docs/BACKEND.md).
uint16_t TargetTextureSlot(TargetHandle h);

struct TargetInfo
{
    uint32_t width = 0, height = 0;
    TargetColorFormat color = TargetColorFormat::None;
    bool hasDepth = false;
    uint32_t colorBytes = 0, depthBytes = 0; // allocated (CDRAM blocks of 256 KiB), not raw pixel bytes
    uint32_t scenes = 0;                     // scenes begun on this target so far
};
bool GetTargetInfo(TargetHandle h, TargetInfo* out);
uint32_t TargetMemoryBytes(); // sum of colourBytes + depthBytes over all live targets

// ---------------------------------------------------------------------------------------------------------
// 2. Scenes. One scene at a time (GXM: one sceGxmBeginScene .. sceGxmEndScene on the context).
// ---------------------------------------------------------------------------------------------------------

enum TargetSceneFlags : uint32_t
{
    kSceneDepthForceLoad = 1u, // depth-stencil is loaded from memory at scene start (resume of a split scene)
    kSceneDepthForceStore = 2u, // depth-stencil is written back at scene end (a later scene or a sample reads it)
};

struct TargetSceneDesc
{
    uint32_t flags = 0;          // TargetSceneFlags. Default = the graph's rule for S0 / S7: no load, no store.
    float backgroundDepth = 1.0f; // depth the scene starts with when it does not load
    uint8_t backgroundStencil = 0;
};

// Begins the scene of `target`. False (logged) if a scene is already open (end it first), the target is invalid, or
// sceGxmBeginScene fails. The scene starts with the viewport and region clip of the whole target. The colour surface
// is not cleared (GXM has no colour clear: draw a clear with Renderer::Clear, which draws a quad).
bool BeginTargetScene(TargetHandle target, const TargetSceneDesc& desc = TargetSceneDesc());
// Call while queuing a frame whose post-UI draws depth-test against the 3D scene (the POI light beams): the main scene
// then stores its depth and the back buffer scene loads it. Holds until the frame is presented.
void KeepSceneDepthForUi();
// The same for a shape between these corners (pixels of the screen): with a smaller world the depth is written back only there.
void KeepSceneDepthForUi(float left, float top, float right, float bottom);
// Ends the open scene. For the back buffer this only ends the scene; RenderAndPresent presents.
void EndTargetScene();
TargetHandle ActiveTargetScene(); // kNoTarget when no scene is open
// Blocks until all queued GPU scenes on the GXM context have completed rasterization/fragment execution (`sceGxmFinish`).
void FinishTargetScenes();

// ---------------------------------------------------------------------------------------------------------
// 3. Viewport records (SetupViewport)
// ---------------------------------------------------------------------------------------------------------

constexpr uint32_t kViewportRenderToTarget = 0x2000000u; // flags bit of the engine's viewport record (0x00843100)
constexpr int kViewportCount = 6;                        // lists of the frame queue: viewport index 0..5

// What the original's SetupViewport reads from the engine's viewport record at +4 + 0x22C * index (x +4, y +8, w +0xC,
// h +0x10, flags +0x14, target handle +0x20). The engine owns those records, so the integration copies them here before
// it calls Renderer::SetupViewport(index, dt).
struct ViewportRecord
{
    int32_t x = 0, y = 0, w = 0, h = 0; // w == 0 or h == 0: the whole target
    uint32_t flags = 0;
    TargetHandle target = kNoTarget;    // used with kViewportRenderToTarget: the viewport draws into this target
    // Extra scissor inside the viewport (our addition: the original has none). w == 0 or h == 0: none.
    int32_t scissorX = 0, scissorY = 0, scissorW = 0, scissorH = 0;
    float minZ = 0.0f, maxZ = 1.0f; // D3DVIEWPORT9 MinZ / MaxZ of the original (0, 1)

    // Optional engine viewport / camera fields (W5Viewport, 0x22C bytes, 0x00843100).
    // When hasEngineViewport is false, SetupViewport leaves matrices and slots 4 / 32 untouched.
    bool hasEngineViewport = false;
    uint32_t targetHandle = 0;        // +0x20: render-target bitmap when flags & kViewportRenderToTarget, else camera handle
    uint32_t renderedHandle = 0;      // +0x28: ViewportRenderedMaterial handle
    float projX = 1.0f, projY = 1.0f; // +0x3C, +0x40
    float frustumParams[4] = {};      // +0x4C..+0x58 (read by Virtual17 and base slot 105 -> Virtual16)
    uint8_t cameraState[0x128] = {};  // +0x60..+0x187 (input to 0x007816C0)
    uint32_t block188[8] = {};        // +0x188 (blue-shift & HDR settings)
    uint32_t block1A8[4] = {};        // +0x1A8 (tint lerp)
    float block1B8[4] = {};           // +0x1B8 (tone-mapping)
    uint32_t block1C8[4] = {};        // +0x1C8 (bloom)
    float field1D8 = 0.0f;            // +0x1D8 (global wetness)
    float field1DC = 0.0f;            // +0x1DC (motion-blur camera scalar d)
};
void ViewportRecordFromEngine(const void* engineVp0x22C, ViewportRecord* out);
void SetViewportRecord(int index, const ViewportRecord& rec);
bool GetViewportRecord(int index, ViewportRecord* out);

// ---------------------------------------------------------------------------------------------------------
// 4. Frame draw queue (EnqueueDrawItem, RenderAndPresent)
// ---------------------------------------------------------------------------------------------------------

// Render-target descriptor of an item (the original's record at item +0xD4, read by 0x00854FF0). The back end indexes
// its own target table with TargetHandle where the original indexes its texture table (documented divergence).
struct TargetDescriptor
{
    uint8_t pad00[0x14];
    int32_t bind;          // +0x14: -1 = this descriptor selects the targets; anything else: default target
    int32_t face;          // +0x18: cube face (unused, see SetCubeTargetFace)
    TargetHandle colorTarget;  // +0x1C: -1 = default target of the viewport
    TargetHandle colorTarget1; // +0x20: second colour target; not representable (one colour surface per scene)
    uint16_t vpX;              // +0x24: optional sub-viewport X (applied per item in RunQueues when vpW > 0 && vpH > 0)
    uint16_t vpY;              // +0x26: optional sub-viewport Y
    uint16_t vpW;              // +0x28: optional sub-viewport width (0 = use list viewport)
    uint16_t vpH;              // +0x2A: optional sub-viewport height (0 = use list viewport)
    TargetHandle depthTarget;  // +0x2C: -1 = default depth surface (the target's own). Ignored otherwise (a scene binds
                               // the depth surface of its colour target).
    int32_t passOverride;      // +0x30: pass kind override
};
static_assert(sizeof(TargetDescriptor) == 0x34, "descriptor layout");

// Optional extra vertex streams (streams 1..4) referenced by EngineMesh::extraStreams for multi-stream declarations.
struct EngineMeshStreams
{
    VertexBuffer* stream[4] = {};
};

// Queued 3D mesh record handed to Renderer::EnqueueDrawItem (original 0x38 bytes, 0x00773540 / 0x00854BC0).
// reserved0C (+0x0C) must stay 0 so IsLibRecord (which checks kLibRecordMagic = 0x44455551 at +0x0C) distinguishes
// engine meshes from internal 2D batch / quad-pool records.
// For DrawQueuedItem, the current material record's +0x44 (u16 materialBits) should have bit 0 set (1) unless
// QueueItem::featureMaskOr() supplies the bit; synthetic zeroed test materials must set *(uint16_t*)(mat + 0x44) = 1.
struct EngineMesh
{
    VertexBuffer* stream0 = nullptr;           // +0x00
    IndexBuffer* indices = nullptr;            // +0x04
    void* extraStreams = nullptr;              // +0x08: optional EngineMeshStreams* for streams 1..4; nullptr = single stream
    uint32_t reserved0C = 0;                   // +0x0C: 0 (library records write kLibRecordMagic here)
    uint16_t primType = PrimitiveTriangleList; // +0x10: 4 = triangle list, 5 = triangle strip, 0xC8 = private quads
    uint16_t shaderId = 0;                     // +0x12: vertex-format ID 0..0x2F (0x2E = no technique)
    uint16_t minVertexIndex = 0;               // +0x14
    uint16_t smokeBlend = 0;                   // +0x16: 1: smoke made for BlendMode::Smoke (padding in the original)
    uint32_t numVertices = 0;                  // +0x18
    uint32_t startIndex = 0;                   // +0x1C
    uint32_t primCount = 0;                    // +0x20
    int32_t baseVertexIndex = 0;               // +0x24
    uint32_t startVertex = 0;                  // +0x28
    uint16_t stride = 0, pad2E = 0;            // +0x2C..+0x2F
    uint32_t pad30[2] = {};                    // +0x30..+0x37
};
#if UINTPTR_MAX == 0xFFFFFFFFu
static_assert(sizeof(EngineMesh) == 0x38, "EngineMesh layout");
#endif

// The 0x110-byte record the original copies from the renderer's current state block (+0xD1C) into the per-viewport
// list at every EnqueueDrawItem. Only the fields the decompiled queue code reads have names; the rest is opaque.
struct QueueItem
{
    uint8_t raw[0x110];

    float depthKey() const { return load<float>(0x00); }  // sort key source: 65535 / (value + 1) as U16 (kind 2: 0)
    uint8_t kind() const { return raw[0x04]; }            // pass-kind byte of 0x008562C0 (0xE, 0x10, 0x15..0x17 ...)
    uint8_t sortA() const { return raw[0x05]; }           // radix sort byte 5 (most significant)
    uint8_t sortB() const { return raw[0x06]; }           // byte 4
    uint8_t sortC() const { return raw[0x07]; }           // byte 2
    uint8_t variant() const { return raw[0x08]; }
    uint8_t passKind() const { return raw[0x09]; }        // EnqueueDrawItem's second argument (0x0084F5A0 stores it at 0xD25)
    uint16_t renderFlags() const { return load<uint16_t>(0x0A); }
    uint16_t featureMaskOr() const { return load<uint16_t>(0x0C); }
    uint16_t featureMaskAnd() const { return load<uint16_t>(0x0E); }
    uint32_t mesh() const { return load<uint32_t>(0x10); }     // 32-bit pointer (the Vita is 32 bit)
    uint32_t material() const { return load<uint32_t>(0x14); }
    uint32_t specialBitmap(int i) const { return (i >= 0 && i < 15) ? load<uint32_t>(0x18u + 4u * (unsigned)i) : 0u; }
    uint32_t stateBlockPtr(int slot) const { return (slot >= 0 && slot < 36) ? load<uint32_t>(0x58u + 4u * (unsigned)slot) : 0u; }
    uint32_t targetDescriptor() const { return load<uint32_t>(0xD4); } // 32-bit pointer to a TargetDescriptor or 0 (slot 31)
    uint16_t lightCount() const { return load<uint16_t>(0xE8); }
    int32_t chainHead() const { return load<int32_t>(0x108); } // < 0 for a chain head / ordinary item
    int32_t chainNext() const { return load<int32_t>(0x10C); } // index of the next item of a chain, < 0 at the end

    void setDepthKey(float v) { store(0x00, v); }
    void setKind(uint8_t v) { raw[0x04] = v; }
    void setSort(uint8_t a, uint8_t b, uint8_t c) { raw[0x05] = a; raw[0x06] = b; raw[0x07] = c; }
    void setVariant(uint8_t v) { raw[0x08] = v; }
    void setRenderFlags(uint16_t v) { store(0x0A, v); }
    void setFeatureMaskOr(uint16_t v) { store(0x0C, v); }
    void setFeatureMaskAnd(uint16_t v) { store(0x0E, v); }
    void setMaterial(uint32_t v) { store(0x14, v); }
    void setSpecialBitmap(int i, uint32_t ptr)
    {
        if (i >= 0 && i < 15)
            store(0x18u + 4u * (unsigned)i, ptr);
    }
    void setStateBlockPtr(int slot, uint32_t ptr)
    {
        if (slot >= 0 && slot < 36)
            store(0x58u + 4u * (unsigned)slot, ptr);
    }
    void setTargetDescriptor(uint32_t v) { store(0xD4, v); }
    void setLightCount(uint16_t v) { store(0xE8, v); }
    void setChain(int32_t head, int32_t next) { store(0x108, head); store(0x10C, next); }

private:
    template <typename T> T load(unsigned off) const
    {
        T v;
        __builtin_memcpy(&v, raw + off, sizeof(T));
        return v;
    }
    template <typename T> void store(unsigned off, T v) { __builtin_memcpy(raw + off, &v, sizeof(T)); }
};
static_assert(sizeof(QueueItem) == 0x110, "queue item size");

// The renderer's current state block (+0xD1C, 0x110 bytes). The engine side fills it before EnqueueDrawItem. Nothing in
// this library writes the material, matrices or lights into it yet (SetMaterial and the others do not know it).
QueueItem& CurrentQueueItem();

// Until EndShadowCasters every EnqueueDrawItem adds a shadow caster to the rectangle of `target` (which must stay valid
// until RunQueues) and that rectangle is cleared first. Alpha blended meshes cast through the alpha test, additive ones and billboards do not.
// See retail_shadow.h.
void BeginShadowCasters(const TargetDescriptor* target, uint32_t slice);
// Of the rectangle begun last: outside this convex polygon (RetailShadowMask) no caster is drawn. Fewer than 3 corners: everywhere.
void MaskShadowCasters(const float (*corners)[2], uint32_t count);
void ResumeShadowCasters(const TargetDescriptor* target, uint32_t slice);
void EndShadowCasters();
// The next casters with the alpha test and the shader of the plants are drawn in the order of `rank`, 1 first; 0 (as after BeginShadowCasters):
// together by material.
void RankShadowCasters(uint8_t rank);

// Until EndLightPass every EnqueueDrawItem of a solid mesh goes into `target` (which must stay valid until RunQueues)
// with its own vertex program; that target is cleared and drawn before the scene. See headlights.h.
void BeginLightPass(const TargetDescriptor* target);
void EndLightPass();

// While set, 3D items are drawn on the finished picture (after post effects) and below the 2D batches, with a depth buffer of
// their own: the vehicle and the driver of the garage.
void SetOverlayScene(bool on);

// Automatic resolution (auto_res.h, tunable autores): a race begins, or its share of pictures at each size is logged.
void AutoResScripted(); // a scripted run: autores only when perf.cfg or the list sets it
void AutoResRaceStart();
void AutoResPlaceLoaded(); // a place was loaded: a size of the world that could not be made is tried again
void AutoResReport(const char* what);
// What held up the last pictures: false while the automatic resolution measures nothing.
bool AutoResLoad(bool* smallest, float* gpuMs, float* cpuMs); // cpuMs: from picture to picture without the wait for the display
float AutoResPartScale(float full); // tunable objauto: the factor for WorldCullView::lodScale, `full` (lodscale) or less
float AutoResDetail(); // how far the detail step is down (tunable detailstep): 0 full view distance, 1 the reduced one

// 2D quads on the finished picture, but behind the SetOverlayScene items: the picture behind the menu while the world loads.
void DrawOverlayBackdrop(Renderer* r, const std::function<void()>& draw);

// The mesh the original passes for Virtual14's two marker items (global 0x00A06610). Draw callbacks recognise it by
// address; it has no geometry.
const void* MarkerMesh();

// Capability flags that gate item kinds in the draw loop (the original's +0x3CBDA / +0x3CBDC / +0x3CBDD and the global
// 0x00A7D340 & 2). Defaults: postFx and stencil on, occlusion off (no query path), no wireframe.
struct QueueCaps
{
    bool postFx = true;     // +0x3CBDA: kinds 0x15, 0x16, 0x17 enabled in viewport lists 0..3
    bool stencil = true;    // +0x3CBDC: kind 0xE enabled in viewport lists 0..3
    bool occlusion = false; // +0x3CBDD: kind 0x14 enabled
    bool wireframe = false; // global 0x00A7D340 bit 1: disables the post-fx kinds
};
void SetQueueCaps(const QueueCaps& caps);

// What the draw loop hands to the item draw routine.
struct QueueDrawInfo
{
    const QueueItem* item;
    int32_t viewportIndex;   // 0..5, the list the item was queued in
    ViewportRecord viewport; // the viewport record of that index (as given to SetViewportRecord)
    TargetHandle target;     // the target whose scene is open
    uint32_t itemIndex;      // index in the list
    bool marker;             // item.mesh() == MarkerMesh()
    int32_t passOverride;    // descriptor passOverride, 0 if none
    uint8_t category = 0;    // GeometryCategory set when the item was queued (statistics only)
    uint8_t shaderTier = 0;  // per-draw shader simplification tier (0 = retail)
    bool outsideBeam = false; // headcull: the headlights do not reach it (headlights.h)
    bool farBeam = false;     // all of it beyond kHeadlightNear of the lamps
    const float* haze = nullptr; // rows of its object (object_haze.h), null: the vertex program works it out
};

// Stand-in for 0x00854D50 (draw one queued item: set-up of state, programs, textures, the draw call). That routine needs
// the shader library, the pass binding and the mesh type, none of which exist here, so the engine integration (or a test)
// registers it. Return false to stop the item's chain, as the original does when 0x00854D50 returns 0.
using QueueDrawFn = bool (*)(const QueueDrawInfo& info, void* user);
// Stand-in for the pass-kind callback 0x008562C0 (post-processing, stencil clear): called when an item's kind differs
// from the kind of the previous drawn item (the kind persists across frames, as +0xE30 does).
using QueueKindChangeFn = void (*)(uint8_t newKind, uint8_t oldKind, int32_t viewportIndex, void* user);
struct QueueCallbacks
{
    QueueDrawFn draw = nullptr;
    QueueKindChangeFn kindChange = nullptr;
    void* user = nullptr;
};
void SetQueueCallbacks(const QueueCallbacks& cb);

// The original clears depth and stencil at the start of every frame scene and the colour only when a flag of the engine
// (+0x110C bit 0) is set, with a colour taken from three globals. Default: no colour clear (the engine calls Clear).
// color == nullptr disables it; otherwise a full-surface clear quad of that colour is drawn when the back buffer scene
// opens (once per frame).
void SetFrameClearColor(const Vec4f* color);

// ---------------------------------------------------------------------------------------------------------
// 5. Helper draw with explicit depth state (test support for the queue callback; the 2D path of this library draws
//    with depth ALWAYS and no write, so it cannot show a depth test)
// ---------------------------------------------------------------------------------------------------------

enum class DepthCompare : uint8_t
{
    Always,
    Less,
    LessEqual,
    Greater,
    GreaterEqual,
};

// Axis-aligned rectangle, positions in the 960 x 544 pixel space of the 2D path (through the current viewport),
// z = the D3D depth value 0..1 that is written (converted to clip z for the clip fix-up). depthWrite: write the depth buffer. For an F32_R target the colour's red channel is
// the stored value. Needs an open scene; draws into it. False on failure (logged).
bool DrawRectDepth(const Vec2f& topLeft, const Vec2f& bottomRight, const Vec4f& color, float z, DepthCompare compare,
                   bool depthWrite);

// ---------------------------------------------------------------------------------------------------------
// 6. Bitmap records returned by the target getters (GetShadowSliceTarget, GetShadowSliceZBuffer)
// ---------------------------------------------------------------------------------------------------------

// The engine bitmap type (Bitmap_Z) is not defined in this repository (renderer.h: `struct EngineBitmap;`). The getters
// return a pointer to one of these, owned by the back end, cast to EngineBitmap*. Only the fields the decompiled getters
// and 0x00858E60 touch are placed at the original's offsets: +0x10 resource id (U16, 0xFFFF = none), +0x14 width,
// +0x18 height, +0x28 and +0x2C format code (0x14 = R32F, 0x19 = depth surface D24X8). Everything else is zero. The
// resource id of a colour bitmap is the texture slot of the target; of a depth bitmap it is 0x8000 | TargetHandle (the
// original's id indexes one table of {texture, surface} entries, ours has two tables). Open question for the integration:
// replace by the engine's Bitmap_Z once its layout is known.
struct TargetBitmap
{
    uint8_t pad00[0x10];
    uint16_t resourceId;
    uint8_t pad12[2];
    int32_t width;
    int32_t height;
    uint8_t pad1C[0x0C];
    int32_t formatA; // +0x28
    int32_t formatB; // +0x2C
    TargetHandle target;
    uint8_t pad34[0x40 - 0x34];
};
static_assert(sizeof(TargetBitmap) == 0x40, "bitmap record");

} // namespace fuelgx
