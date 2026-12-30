// Private header of the fuelgx_gxm library. Not installed, not for samples.
#pragma once

#include <psp2/gxm.h>
#include <psp2/kernel/clib.h>

#include <stdint.h>

#include <vector>

#include "fuelgx/formats.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/renderer.h"
#include "fuelgx/renderer_z_base.h"

#define FUELGX_LOG(...) sceClibPrintf("[fuelgx] " __VA_ARGS__)

namespace fuelgx
{
class UploadPieces; // upload_pieces.h

// ---- stub bookkeeping (gxm_renderer.cpp) -------------------------------------------------------------
struct StubSite
{
    const char* name;
    uint32_t calls;
    StubSite* next;
};
void StubEnter(StubSite& site);

// One macro for every unimplemented body: the first call of each function logs its name, every call is
// counted. Not thread safe (the renderer is single threaded so far).
#define FUELGX_STUB()                                                         \
    do                                                                        \
    {                                                                         \
        static ::fuelgx::StubSite fuelgxStubSite = {__func__, 0, nullptr};    \
        ::fuelgx::StubEnter(fuelgxStubSite);                                  \
    } while (0)

// ---- engine record types the back end defines itself ------------------------------------------------------
namespace gxm
{

struct GpuBlock
{
    void* base = nullptr;
    SceUID uid = -1;
    uint32_t size = 0;
    bool mapped = false;
};

// gxm_memory.cpp
// Whether `bytes` more leave at least `keepMiB` of the video memory free.
bool VideoMemoryLeft(uint32_t bytes, uint32_t keepMiB);
// Around the upload of an archive that comes while driving: its large pieces may lie in the shared blocks of 2 MiB.
void ArchiveInPieces(bool on);
// In such an upload: a block for `bytes` of main memory is being made beside the game and none is there. Waiting a picture is cheaper than
// asking the system for another one.
bool BlockIsComing(uint32_t bytes);
bool GpuBlockAlloc(GpuBlock& b, int kind, uint32_t size, uint32_t align, SceGxmMemoryAttribFlags attr);
void GpuBlockFree(GpuBlock& b);

enum class UsseKind
{
    Vertex,
    Fragment
};
struct UsseBlock
{
    GpuBlock mem;
    uint32_t offset = 0;
    UsseKind kind = UsseKind::Vertex;
};
bool UsseAlloc(UsseBlock& b, UsseKind kind, uint32_t size);
void UsseFree(UsseBlock& b);

// gxm_buffers.cpp: per-frame bump allocator in LPDDR for data the GPU reads once (dynamic batches, clear quads).
class FrameRing
{
public:
    bool Init(uint32_t bytesPerFrame, uint32_t frames);
    void Term();
    void BeginFrame();
    void* Alloc(uint32_t size, uint32_t align); // nullptr when the frame's part is full
    uint32_t HighWater() const { return highWater_; }

private:
    GpuBlock mem_;
    uint32_t per_ = 0, frames_ = 0, cur_ = 0, off_ = 0, highWater_ = 0;
    bool warned_ = false;
};

// gxm_state.cpp
SceGxmBlendInfo MakeBlendInfo(uint8_t colorMask);
// Sets cull, depth function / write and the stencil-off state from packed render flags (formats.h flag::*).
void ApplyRenderFlags(SceGxmContext* ctx, uint32_t packedFlags, bool yFlipped);
// Sets the depth / stencil state used by a clear draw.
void ApplyClearState(SceGxmContext* ctx, bool clearDepth, bool clearStencil, uint8_t stencilValue);

// gxm_shader.cpp
struct ClearPipeline
{
    SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    SceGxmFragmentProgram* fpColor = nullptr;  // writes RGBA
    SceGxmFragmentProgram* fpNoColor = nullptr; // colour mask none (depth / stencil only)
    const SceGxmProgramParameter* pDepth = nullptr;
    const SceGxmProgramParameter* pColor = nullptr;
    const SceGxmProgram* vs = nullptr;
    const SceGxmProgram* fs = nullptr;
};
bool BuildClearPipeline(SceGxmShaderPatcher* patcher, ClearPipeline& out);
void DestroyClearPipeline(SceGxmShaderPatcher* patcher, ClearPipeline& p);
// Cache hooks (stubs): compile cache on the memory card, see docs/SHADERS.md section 6/7.
bool ShaderCacheLoad(const char* key, const SceGxmProgram** program);
void ShaderCacheStore(const char* key, const SceGxmProgram* program, unsigned size);
// Cache lookup, else compile through SceShaccCg. Returns a malloc'ed GXP or nullptr.
const SceGxmProgram* CompileOrLoad(const char* key, const char* cgSource, SceShaccCgTargetProfile profile, int ccFlags = 0);

// gxm_targets.cpp
struct RenderTarget
{
    SceGxmRenderTarget* rt = nullptr;
    SceGxmColorSurface surface;
    SceGxmTexture texture;
    GpuBlock mem;
    uint32_t width = 0, height = 0;
    bool valid = false;
};
// gxmColorFormat: SceGxmColorFormat, gxmTexFormat: SceGxmTextureFormat (see formats.h kRenderTargetFormats).
bool CreateRenderTarget(RenderTarget& t, uint32_t w, uint32_t h, uint32_t gxmColorFormat, uint32_t gxmTexFormat,
                        uint32_t bytesPerPixel);
void DestroyRenderTarget(RenderTarget& t);

constexpr uint32_t kShadowAtlasWidth = 512;
constexpr uint32_t kShadowAtlasHeight = 2048;

// gxm_texture.cpp
struct Texture
{
    SceGxmTexture tex;
    GpuBlock mem;
    bool valid = false;
};
// --- draw2d --- (gxm_draw2d.cpp)
bool Draw2DInit(SceGxmShaderPatcher* patcher);
void Draw2DTerm(SceGxmShaderPatcher* patcher);
// Draw2DSetTexture(slot, SamplerState) is public: fuelgx/gxm_textures.h.
// --- end draw2d ---
// --- texture ---
// SamplerState: fuelgx/gxm_textures.h.
// Binds a slot of the texture table to a fragment texture unit (sceGxmSetFragmentTexture) with `s`. False if the slot
// is not valid or is the colour surface of a target whose scene is open (nothing is bound then; the second case is logged).
bool BindFragmentTexture(SceGxmContext* ctx, uint32_t unit, uint16_t slot, const SamplerState& s);
// The slot's texture as created (default sampler state), nullptr if invalid. Read only: use TextureSlotInitLinearStrided
// to change it.
const SceGxmTexture* TextureSlotGet(uint16_t slot);
// Re-initialises the slot's texture onto memory the slot table does not own (render target colour surfaces). Returns the
// sceGxmTextureInitLinearStrided result, -1 for an invalid slot.
// The same for a swizzled cube without mip levels, and for a tiled surface (the depth-stencil surface).
int TextureSlotInitCube(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t size);
uint32_t CubeFaceStride(uint32_t fullChainBytes); // fullChainBytes: tight size of a face's mip chain down to 1 x 1
int TextureSlotInitTiled(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h);
int TextureSlotInitLinear(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h); // a frame of a film
int TextureSlotInitSwizzled(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h);
int TextureSlotInitLinearStrided(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h,
                                 uint32_t strideBytes);
const uint16_t* TextureSlotSerials(); // one for each slot, another number whenever it holds another texture
uint8_t TextureSlotMinAlpha(uint16_t slot); // minimum mip-0 texel alpha (0..255); 255 = proven fully opaque
// gxm_bitmap.cpp: texture slot of an engine bitmap record, created at the first use from the record (CONVENTIONS_CHECK
// T1, T2, T3, T5, T7, T8) and written to the record's +0x10, as the original does. kNoTextureSlot when the record cannot be
// turned into a texture (logged once per bitmap). `lodBias` (may be null) receives the D3D bias for the bind (T11).
uint16_t SlotForBitmap(EngineBitmap* bitmap, float* lodBias);
// gxm_texture.cpp: a large texture in pieces. Between FillLater(true) and FillLater(false) CreateTextureSlot leaves the pixels of one with more
// than kFillAtOnce bytes to FillTexture; who made it hands over the memory they lie in with KeepFillPixels (false: not needed, free it).
// Nobody may draw with it before FillTexture says true: nothing is left to do.
constexpr uint32_t kFillAtOnce = 128u * 1024u;
void FillLater(bool on);
bool KeepFillPixels(std::vector<uint8_t>* pixels);
bool KeepFillPixels(uint8_t* allocated);
bool FillTexture(UploadPieces* pieces);
// The texture of a bitmap record goes, if it is the record's own: the number in it may be stale or, in an empty one, 0.
void ReleaseBitmapTexture(Renderer* r, void* bitmapRec);
void BitmapSlotForget(uint16_t slot); // ReleaseTextureSlot: the slot no longer belongs to a bitmap
void BitmapSlotForgetAll();
bool BitmapHasTexture(const void* bitmapRec); // its texture exists: SlotForBitmap does not read the pixels again
// Makes an existing slot the texture of a bitmap record (a texture rendered at run time behind an engine bitmap).
void BitmapSlotAdopt(void* bitmapRec, uint16_t slot);
// Frees every slot and every deferred block at once. Call after sceGxmFinish, before the memory is unmapped.
void TextureTableTerm();

} // namespace gxm

// Opaque records of renderer.h, defined here.
struct VertexBuffer
{
    gxm::GpuBlock mem;
    uint32_t lengthBytes;
    uint32_t flags;
};
struct IndexBuffer
{
    gxm::GpuBlock mem;
    uint32_t indexCount;
    uint32_t flags;
};

namespace gxm
{
// gxm_buffers.cpp
VertexBuffer* VertexBufferCreate(uint32_t lengthBytes, uint32_t flags);
IndexBuffer* IndexBufferCreate(uint32_t indexCount, uint32_t flags);
void VertexBufferDestroy(VertexBuffer* b);
void IndexBufferDestroy(IndexBuffer* b);
} // namespace gxm

// --- uniforms ---
struct QueueItem;
namespace gxm
{
// gxm_state.cpp
SceGxmBlendInfo MakeBlendInfo(bool blendEnabled, BlendMode mode, uint8_t colorMask);
void SetStencilState(const StencilState& s);
const StencilState& GetStencilState();
void ApplyStencilState(SceGxmContext* ctx, const StencilState& s, bool yFlipped);
// gxm_uniforms.cpp
// Writes the state blocks (dirty ones) into the shadow registers, reserves the default uniform buffers of the bound
// programs and fills them: vertex parameter "c" from the register shadow, fragment fields by parameter name,
// plus the alpha-test vec4 from packedFlags. Call after sceGxmSetVertexProgram / SetFragmentProgram and before the draw.
// `lodBias`: the mip bias uniforms of the pixel program (sb::ShaderLodBias() mode only).
struct LodBiasUniform
{
    const SceGxmProgramParameter* param;
    float bias;
};
void SetObjectHaze(const float* rows); // of the draw that comes: 6 x 4 numbers (object_haze.h) for "fuelHaze", null: its program has none
// Before UploadUniformsForDraw: the far shade (SetFarShade) for a draw whose vertex program does not read it itself. True: the whole object
// lies in shadow; a blurred shadow map (sShadowSoft) must then be a white texture, a plain one stays bound.
bool PrepareSunShare(const SceGxmProgram* vertexProgram, bool mainScene);
bool UploadUniformsForDraw(SceGxmContext* ctx, const SceGxmProgram* vertexProgram, const SceGxmProgram* fragmentProgram,
                           uint32_t packedFlags, const LodBiasUniform* lodBias = nullptr, uint32_t lodBiasCount = 0,
                           uint64_t registerBlocks = ~0ull); // shaders::ProgramInfo::cBlocks of the vertex program
// Bytes UploadUniformsForDraw took from the context's vertex / fragment ring buffers, peak per frame. GXM cuts the
// default uniform buffers from those rings, and up to FUELGX_DISPLAY_BUFFERS frames are in flight, so one frame may
// use at most 1 / FUELGX_DISPLAY_BUFFERS of a ring. UniformRingEndFrame (once per frame) logs the first frame over it.
struct UniformRingStats
{
    uint32_t peakVertexBytes = 0;
    uint32_t peakFragmentBytes = 0;
    uint32_t peakDraws = 0;
    bool overBudget = false;
};
const UniformRingStats& GetUniformRingStats();
void UniformRingEndFrame();
// Per-item state-block snapshotting for queued 3D draws (gxm_uniforms.cpp). Slot 31 (RenderTargetConstant_Z /
// QueueItem::targetDescriptor) is never touched so the item's target descriptor stays intact.
void SnapshotActiveStateBlocks(QueueItem& item);
void ResetStateBlockSnapshots();
void TermStateBlockSnapshots();
// Makes the item's snapshot the live state for its draw. Consecutive items share most snapshots, so only the slots that
// differ from the previous item are copied; the caller's own state is saved once, by the first item of a run.
// When `shadowPass` is true (kTargetShadowAtlas), slots that shadow casters never read are skipped.
void ApplyItemState(const QueueItem& item, bool shadowPass = false);
// Puts the caller's state back. RunQueues calls it before anything that is not a queued 3D item and at the end.
void EndItemStateRun();
// Number of the current run, 0 outside one. Within a run only gameshader::Draw changes the context state.
uint32_t ItemStateRunSerial();
// Temporarily sets slot 0 (ViewportConstant_Z) to (0, 0, dstW, dstH) and slot 3 (Projection) to a neutral z-pass-through
// matrix so translated Vertex2D_Z (`vh_2d`) post-FX quads map pixel coords directly to NDC on any destination target.
class ScopedPostFxView
{
public:
    ScopedPostFxView(uint32_t dstW, uint32_t dstH);
    ~ScopedPostFxView();
    ScopedPostFxView(const ScopedPostFxView&) = delete;
    ScopedPostFxView& operator=(const ScopedPostFxView&) = delete;

private:
    bool savedValid0_ = false;
    bool savedValid3_ = false;
    uint8_t saved0_[0x120];
    uint8_t saved3_[0x120];
};
void SetClipFixup(bool flipY, bool zMinusWToW); // clip-space correction of c25..c28 (default: y not flipped, z' = 2z - w)
bool ClipYFlipped();                            // pass to ApplyRenderFlags as yFlipped
void SetFragmentUniformName(int slot, const char* name); // slot: kFragmentFields index, 35 = alpha test, 36 = colour correction
// View data of the 2D path and DrawLineProjected, read from the state blocks (docs/CONVENTIONS_CHECK.md D11, D12, L1).
struct View2D
{
    float centre[2];      // viewport block 0 +0x20 / +0x24 (rectangle centre in target pixels)
    float half[2];        // block 0 +0x10 / +0x14 (half width, negative half height); 480 / -272 without a viewport
    float p11, p22, p34;  // projection block 3 (transposed store): data[0], data[5], data[14]
    float p33, p43;       // data[10], data[11]; the no-camera values 1.00049019 / -0.0490240231 without a projection
    bool hasProjection;   // block 3 written by SetProjectionMatrix
    bool flipY;           // clip fix-up
    bool zMinusWToW;      // clip fix-up: z' = 2z - w
};
View2D GetView2D();
uint32_t View2DGeneration();
// The record last passed to SetMaterial (or the default material), nullptr when none: the 2D draws read fade (+0x18) and
// flags (+0x48) from it.
const uint8_t* CurrentMaterialRecord();
// Engine data hooks of gxm_engine.h that other files read.
const void* ResolveInternalTargetHandle(uint32_t handle);
const void* ResolveEngineHandle(uint32_t handle);
// Same, through a table that is valid for one RunQueues call (bitmaps cannot move while the queue is drawn).
const void* ResolveEngineHandleCached(uint32_t handle);
void ResetHandleCache();
const EngineMaterial* DefaultMaterial();
EngineBitmap* DefaultBitmap();
const EngineMaterial* FontMaterial();
const FontGlyph* FontGlyphs();
// Resolved light texture bitmap of light i (0..2), nullptr when none (S15b).
EngineBitmap* LightTextureBitmap(int i);
} // namespace gxm

// --- shaders ---
namespace gxm
{
// gxm_shader_build.cpp (docs/SHADERS.md). Public view: fuelgx/shader_build.h.
float ShaderBuildRun(SceGxmShaderPatcher* patcher, uint32_t mask); // BuildShaderPrograms; progress 0..1, -1 on failure
bool ShaderBuildStartWorker();                                     // StartShaderCompileThread
void ShaderBuildRelease(SceGxmShaderPatcher* patcher);             // before the patcher is destroyed; patcher may be null
} // namespace gxm
// --- end shaders ---

// --- draw3d --- (gxm_draw3d.cpp)
namespace gxm
{
// One vertex attribute of a mesh vertex program, found by parameter name in the compiled vertex program.
struct MeshAttribute
{
    const char* name;
    uint32_t offset;        // byte offset in the vertex
    uint32_t format;        // SceGxmAttributeFormat
    uint8_t componentCount; // 1..4
};
// A vertex + fragment program pair ready to bind (stream 0, 16-bit indices). The SceGxmProgram pointers stay owned by
// the caller (they are what UploadUniformsForDraw looks the uniforms up in).
struct MeshProgram
{
    const SceGxmProgram* vs = nullptr;
    const SceGxmProgram* fs = nullptr;
    SceGxmShaderPatcherId vid = nullptr, fid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    SceGxmFragmentProgram* fp = nullptr;
};
// Registers vs / fs with the patcher and creates the vertex and fragment program. blend: colour mask and blend of the
// fragment program (MakeBlendInfo); nullptr = no blend, all channels written.
bool CreateMeshProgram(SceGxmShaderPatcher* patcher, const SceGxmProgram* vs, const SceGxmProgram* fs,
                       const MeshAttribute* attrs, uint32_t attrCount, uint32_t vertexStride, const SceGxmBlendInfo* blend,
                       MeshProgram& out);
void DestroyMeshProgram(SceGxmShaderPatcher* patcher, MeshProgram& p);
// One indexed mesh draw: applies the packed render flags (cull, depth, stencil; y flip from ClipYFlipped()), binds the
// programs, calls UploadUniformsForDraw (state blocks, matrices, light, material, alpha test from the flags), sets
// stream 0 to `vertices` and draws `indexCount` 16-bit `indices`. Both pointers must be GPU-mapped (read) memory that
// stays valid until the frame is done. The matrices etc. are the ones stored through Renderer::Set*Matrix,
// SetMaterial, SetLights and AcquireStateBlock. Needs an open scene. False when a call failed (logged).
bool DrawMeshIndexed(SceGxmContext* ctx, const MeshProgram& program, const void* vertices, const void* indices,
                     uint32_t indexCount, SceGxmPrimitiveType primitive, uint32_t packedFlags);
// Clip-space z (with w = 1) that writes the D3D depth value `depth` (0..1) into the depth buffer: `depth` itself when the
// projection keeps z in [0, w], 2 * depth - 1 under the default z' = 2z - w fix-up (SetClipFixup). For clear quads.
float ClipZForDepth(float depth);
// Viewport z offset / scale for a D3D depth range [minZ, maxZ], consistent with the clip fix-up (gxm_uniforms.cpp). Every
// explicit sceGxmSetViewport in the library takes its z values from here.
void ViewportDepthTransform(float minZ, float maxZ, float* zOffset, float* zScale);
} // namespace gxm
// --- end draw3d ---

// --- gameshader --- (docs/SHADERS.md section 12; gxm_gamenames.cpp, gxm_drawgame.cpp, hooked into UploadUniformsForDraw)
namespace gxm
{
// How the compiled parameter (comps x arraySize, as sceGxmProgramParameter reports it) is made from the dense fragment block.
enum class GameUniformShape : uint8_t
{
    Copy,            // copy min(floats, 4 * vec4Count) floats of consecutive vec4 (scalar, vec3, vec4, float4[n], float4x4 rows)
    Vec3PerElement,  // float3[n]: the .xyz of consecutive vec4, packed tight
    Transpose        // matrix: D3D registers hold columns, Cg parameters rows: row i = (reg0[i], reg1[i], ...)
};
// One name of a translated pixel program mapped into the dense fragment block of UploadUniformsForDraw (layout.h
// kFragmentFields in table order, kAlphaTestVec4Index and kColorCorrectionVec4Index after them).
struct GameUniform
{
    const char* name;
    int16_t vec4;           // first vec4 in the dense block, -1: no source
    uint8_t vec4Count;      // vec4 the source spans
    GameUniformShape shape;
    uint8_t status;         // gameshader::UniformStatus
    const char* source;
    const char* note;
};
const GameUniform* FindGameUniform(const char* name); // exact compiled name, nullptr if not in the table
uint32_t GameUniformCount();
const GameUniform* GameUniformAt(uint32_t i);
// Writes the parameter's floats into out (capacity outCap floats); returns the number written (0 when it has no source).
uint32_t PackGameUniform(const GameUniform& u, const float* dense, uint32_t comps, uint32_t arraySize, float* out, uint32_t outCap);
} // namespace gxm
// --- end gameshader ---

// --- quadpool ---
namespace gxm
{
// gxm_buffers.cpp: frame number for the buffer renaming rule, and release of the deferred blocks (Term only).
void BuffersSetFrame(uint32_t frame);
void FreeReleasedBuffers(); // all at once; the GPU must have finished
void BuffersTerm();
// gxm_quadpool.cpp: releases the pool memory and programs (the pipeline is created on first use). Needs the patcher.
void QuadPoolTerm(SceGxmShaderPatcher* patcher);
} // namespace gxm
// --- end quadpool ---

// --- queued ---
// Queued drawing (docs/BACKEND.md): the 2D draws, the dynamic batch and the quad pool create draw items that
// RenderAndPresent draws from the queue. A draw item's `mesh` is a 0x38-byte record from Virtual87.
class GxmRenderer;
namespace gxm
{
constexpr uint32_t kLibRecordMagic = 0x44455551u; // "QUED" at record +0x0C (padding in the original's record)
constexpr uint16_t kVertexFormatPool = 0x0F;      // record +0x12: the pool helper passes 0xF
constexpr uint16_t kVertexFormatBatch = 0x10;     // 0x10: Vertex2D_Z, the dynamic batch (0x00851C00)
constexpr uint32_t kBatchVertexCount = 0x8000;    // vertices per batch buffer (0x00851B70)
constexpr uint32_t kBatchBufferBytes = kBatchVertexCount * sizeof(Vertex2D); // 0xC0000

// The draw record the pool helper (0x008502E0) and the batch (0x00851C00) hand to EnqueueDrawItem; field offsets as M3.cpp
// M3Rec. +0x08 is 0 in the original; here it points to the DrawData of the record.
struct LibRecord
{
    uint32_t vb;           // +0x00 GPU address of the vertex buffer block (the original: the buffer wrapper)
    uint32_t f04;          // +0x04 quads: GPU address of the quad index list
    uint32_t data;         // +0x08 DrawData* (library extension)
    uint32_t magic;        // +0x0C kLibRecordMagic (library extension)
    uint16_t primType;     // +0x10 2 line list, 4 triangle list, 5 triangle strip (0xC8 quads are 4 after the commit)
    uint16_t vertexFormat; // +0x12
    uint16_t w14, pad16;
    int32_t f18, f1C;      // quads: vertex count, 0
    int32_t primCount;     // +0x20 (the batch writes it when the segment closes)
    int32_t f24;           // +0x24 quads: first vertex
    int32_t startVertex;   // +0x28
    int16_t stride;        // +0x2C
    uint16_t pad2E;
    uint8_t pad30[8];
};
static_assert(sizeof(LibRecord) == 0x38, "draw record size");

// What a batch segment is made of: the original's four compare fields (material, packed flags, primitive type, extra) and
// what this back end resolves when the segment opens (texture slot and sampler, the 2D view data, the viewport list and
// the render-target descriptor of the current item). A change in any of them opens a new segment (and draw item).
struct BatchKey
{
    const void* material = nullptr; // +0x24 in the original (the object at renderer +0xD30); null for lines
    uint32_t flags = 0;             // +0x28 packed render flags (formats.h flag::*)
    int32_t primType = -1;          // +0x2C 2 = line list, 5 = triangle strip
    int32_t extra = 0;              // +0x30 EnqueueDrawItem's second argument
    bool textured = false;
    uint16_t slot = kNoTextureSlot;
    SamplerState sampler;
    BlendMode blendMode = BlendMode::SrcAlphaInvSrcAlpha;
    View2D view = {};
    int32_t viewport = 0;
    uint32_t descriptor = 0;
};
bool SameBatchKey(const BatchKey& a, const BatchKey& b);

// Per-record data the draw needs, valid for the frame (the set) the record was made in.
struct DrawData
{
    uint32_t frame;      // BuffersFrame() at creation: an item that outlives its frame is skipped
    BatchKey key;        // batch segments
    bool blend;          // pool
    const uint8_t* snap; // pool: snapshot of the state blocks 2, 3, 12 (gxm_quadpool.cpp)
};

// gxm_buffers.cpp
uint32_t BuffersFrame(); // the frame number the sets are chosen by (set = frame % FUELGX_DISPLAY_BUFFERS)
// Dynamic batch (0x00851880 / 0x00851B10 / 0x00851B70 / 0x00851C00 / 0x00851D80 / 0x008519D0). BatchReserve returns the
// write pointer for `count` vertices (nullptr: refused, logged) and queues a draw item when it opens a segment.
Vertex2D* BatchReserve(GxmRenderer& r, const BatchKey& key, int32_t count);
// Fast path for consecutive 2D strips sharing material/flags/blend/viewport/descriptor/viewGen (returns nullptr on miss).
Vertex2D* BatchReserveSameStrip(const void* material, uint32_t vflags, BlendMode mode, int32_t viewport,
                                uint32_t descriptor, uint32_t viewGen, int32_t count);
void BatchSetViewGen(uint32_t viewGen);
void BatchJoin(float x, float y, float z);    // 0x00851D80: join vertices to the previous strip of the segment
void BatchSetLast(float x, float y, float z); // b->vec: last vertex of the strip just written
// Room for `count` vertices at the end of the batch buffer that this picture fills next, for a worker to write (not to read) while the
// batch grows from the front. nullptr: none left. BatchDrawPlaced queues what was written there as a strip of its own.
Vertex2D* BatchSetAside(uint32_t count);
bool BatchDrawPlaced(GxmRenderer& r, const BatchKey& key, const Vertex2D* strip, uint32_t count);
void BatchReset(bool frameStart);             // 0x00851B10 + the field resets of Virtual106 (frameStart: also the buffer index)
void BatchTrim();
void BatchTerm();
// gxm_draw2d.cpp
BatchKey MakeBatchKey(bool useMaterial, uint32_t vflags, BlendMode mode, int32_t primType, int32_t extra);
bool Draw2DDrawRecord(SceGxmContext* ctx, const LibRecord& rec, const DrawData& d);
void EndDraw2DRun(SceGxmContext* ctx);
// gxm_quadpool.cpp
DrawData* AllocDrawData(); // from the arena of the current frame's set
bool IsLibRecord(const void* p);
bool DrawLibRecord(SceGxmContext* ctx, const void* mesh); // false: not drawn (stale or bad record); logs once
void QuadPoolFrameReset();                                // the pool part of 0x00858B50
void QuadPoolCloseBuffer();                               // the pool part of 0x008437A0 (unlock: the next reserve takes a new buffer)
// gxm_queue.cpp: Clear calls made while no scene is open run at the start of the back buffer scene (call order).
bool DeferClear(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth, uint32_t stencil,
                uint32_t flags);
} // namespace gxm
// --- end queued ---

// ---------------------------------------------------------------------------------------------------------
// The renderer. Declared here, the virtuals are defined in the file that owns their subsystem
// (docs/BACKEND.md has the table).
// ---------------------------------------------------------------------------------------------------------
class GxmRenderer final : public RendererZBase
{
public:
    GxmRenderer();
    ~GxmRenderer() override;

    void Virtual8(float a1) override;
    void Virtual16(float* out0, float* out1, float* out2, float* out3, float* out4) override;
    bool Virtual17(int32_t viewportIndex, float* out0, float* out1, float* out2, float* out3, float* out4) override;
    void SetColorCorrection(float a, float b, float c) override;
    void SetColorCorrectionA(float a) override;
    void SetColorCorrectionB(float b) override;
    void SetColorCorrectionC(float c) override;
    float GetColorCorrectionA() override;
    float GetColorCorrectionB() override;
    float GetColorCorrectionC() override;
    void SetProjectionMatrix(const Mat4& m) override;
    void SetViewMatrix(const Mat4& m) override;
    void Virtual35(const Mat4& m, const Vec3f* v) override;
    void SetObjectMatrixEx(const Mat4& m, int32_t flag) override;
    void SetObjectMatrix(const Mat4& m) override;
    void Virtual38(const EngineObject* lightSet) override;
    void SetLights(const EngineObject* lightSet) override;
    void* AcquireStateBlock(uint32_t slotIndex) override;
    void ReleaseOverlappingStateBlocks(uint32_t slotIndex) override;
    void SetMaterial(const EngineMaterial* material) override;
    VertexBuffer* CreateVertexBuffer(uint32_t lengthBytes, uint32_t flags) override;
    IndexBuffer* CreateIndexBuffer(uint32_t indexCount, uint32_t flags) override;
    void DestroyVertexBuffer(VertexBuffer* buffer) override;
    void DestroyIndexBuffer(IndexBuffer* buffer) override;
    int32_t OptimizeVertices(const void* indices, uint32_t faceCount, uint32_t vertexCount, bool is32BitIndices, uint32_t* vertexRemap) override;
    int32_t OptimizeFaces(void* indices, uint32_t faceCount, uint32_t vertexCount, uint8_t is32BitIndices, uint32_t* faceRemap) override;
    void ReleaseTextureSlot(uint32_t slotId) override;
    EngineBitmap* GetShadowSliceTarget(int32_t unused) override;
    EngineBitmap* GetShadowSliceZBuffer(int32_t unused) override;
    EngineObject* Virtual48(int32_t unused) override;
    EngineObject* Virtual49(int32_t unused) override;
    EngineBitmap* GetCubeMapZ(int32_t unused) override;
    EngineObject* Virtual51(int32_t index) override;
    EngineObject* Virtual52() override;
    EngineMaterial* GetCubeMapMaterial() override;
    EngineBitmap* GetGBufferBitmap() override;
    EngineMaterial* FindGBufferMaterial() override;
    EngineBitmap* GetZBufferBitmap() override;
    EngineMaterial* FindZBufferMaterial() override;
    EngineBitmap* GetLightBufferBitmap() override;
    EngineMaterial* FindLightBufferMaterial() override;
    void SetupViewport(int32_t index, float dt) override;
    void Virtual14(const EngineObject* passState) override;
    int32_t EnqueueDrawItem(const void* mesh, uint32_t a2) override;
    void Virtual30() override;
    int32_t GetQueuedItemCount() override;
    void Clear(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth, uint32_t stencil, uint32_t clearFlags) override;
    QuadVertexRecord* ReserveRecords(int32_t count, int32_t unused0, uint32_t primitiveType, int32_t unused1) override;
    void CommitRecords(int32_t count) override;
    void DrawTriangleRecords(const QuadVertexRecord* r0, const QuadVertexRecord* r1, const QuadVertexRecord* r2) override;
    void DrawStrip2D(const Vec2f* points, int32_t triangleCount, const Vec4f* color, float z) override;
    void DrawStripRecords(const QuadVertexRecord* records, int32_t triangleCount, int32_t a3) override;
    void DrawStripRecords2(const QuadVertexRecord* records, int32_t triangleCount, int32_t a3) override;
    void* Virtual87() override;
    void DrawLine2D(const Vec2f* p0, const Vec2f* p1, const Vec4f* color, float z) override;
    void DrawLineProjected(const Vec3f* p0, const Vec3f* p1, const Vec4f* color, uint8_t flag, int32_t a5) override;
    void DrawCrossMarker(const Vec3f* point, const Vec4f* color, float halfExtent, uint8_t flag) override;
    int32_t Virtual92(const Vec3f* v, int32_t a2, uint8_t a3, int32_t a4, int32_t a5) override;
    void Virtual93(int32_t a1, int32_t a2) override;
    void DrawQuad2D(const Vec2f* positions, const Vec3f* colors, const Vec2f* uvs, float z, float alpha, uint8_t flag) override;
    void DrawQuadRect(const Vec2f* p, const Vec2f* q, const float* r, const float* s, const Vec4f* colorTop, const Vec4f* colorBottom, float z, uint8_t flag) override;
    void DrawTriangle2D(const Vec2f* p0, const Vec2f* p1, const Vec2f* p2, const Vec4f* color, float z) override;
    void DrawFan2D(const Vec2f* points, int32_t count, const Vec4f* color, float z) override;
    void Virtual77() override;
    void DrawString(const Vec2f* pos, const char* text, const Vec4f* baseColor, float z, int32_t a5, uint8_t flag) override;
    bool CaptureFrame(uint8_t** pixels, int32_t* width, int32_t* height, int32_t* bitsPerPixel, bool flipVertical) override;
    void Virtual102(int32_t unused) override;
    bool Initialize(int32_t width, int32_t height, int32_t adapter, bool allowHwVertexProcessing) override;
    void Shutdown() override;
    void Virtual5() override;
    void RenderAndPresent(float a1) override;
    void SubmitFrame(); // gxm_queue.cpp: the queue of the frame to the GPU, its picture to the display queue
    void Virtual11() override;
    int8_t TrimPools() override;
    void Virtual106() override;
    float BuildShaderPrograms(uint32_t mask) override;
    bool StartShaderCompileThread(int32_t a1) override;
    void Virtual113(int32_t value) override;
    int32_t Virtual114() override;

private:
    void EnsureScene();           // gxm_renderer.cpp: opens the display scene on first use in a frame
    void EndFrame();              // gxm_renderer.cpp
    void ReleaseAll();            // gxm_renderer.cpp
    bool DrawClearQuad(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth,
                       uint32_t stencil, uint32_t flags);

    bool initialized_ = false;
    bool deviceUp_ = false;
    bool cgUp_ = false;
    bool patcherUp_ = false;
    bool sceneOpen_ = false;
    uint32_t frame_ = 0;

    FuelgxDevice dev_ = {};
    SceGxmShaderPatcher* patcher_ = nullptr;
    gxm::ClearPipeline clear_;
    gxm::GpuBlock clearIndices_;
    gxm::FrameRing ring_;
    gxm::RenderTarget shadowAtlas_;

    // CPU-side copies of state set through the interface (nothing is uploaded to the GPU yet).
    float colorCorrection_[3] = {0, 1, 1}; // Initialize sets a = 0, b = 1, c = 1 (asm 0x00836E69..0x00836E91)
    Mat4 projection_ = {};
    Mat4 view_ = {};
    Mat4 object_ = {};
    int32_t objectFlag_ = 0; // second argument of SetObjectMatrixEx (a matrix pointer in the original)
    int32_t multisampleType_ = 0;

    // --- targets --- (gxm_targets.cpp, gxm_queue.cpp; state is in gxm_targets_internal.h)
public:
    // Opens the scene of `target` (TargetHandle). False if a scene is already open. flags: TargetSceneFlags.
    bool BeginTargetScene(int32_t target, uint32_t flags, float backgroundDepth, uint8_t backgroundStencil,
                          bool applyCurrentViewport);
    void EndTargetScene(); // ends the open scene (the back buffer is not presented here)
    bool DrawRectDepthImpl(float x0, float y0, float x1, float y1, const float* rgba, float z, int compare,
                           bool depthWrite);
    // The same for a convex polygon, corners in the picture's coordinates.
    bool DrawPolygonDepth(const float (*corners)[2], uint32_t count, const float* rgba, float z, int compare, bool depthWrite);
private:
    void RunQueues();       // the draw loop of RenderAndPresent
    bool InitTargets();     // Initialize: device-level targets and the queue pipeline
    void TermTargets();     // ReleaseAll
    // --- end targets ---
};

} // namespace fuelgx
