// fuelgx/renderer.h
//
// Portable C++ view of the 86 virtuals that D3D_Renderer_Z (Zouna engine, FUEL 2009) defines on top of
// Renderer_Z. No x86 register conventions, no Direct3D or Windows types.
//
// Status: DESIGN DRAFT. Nothing here has been linked or run. Nothing has been checked against a running
// game. Every method carries the original vtable slot and the address of the D3D_Renderer_Z override.
// Where a comment says "inference", the purpose or an argument meaning is a reading of the decompiled
// body, not something established by running the code. docs/INTERFACE.md has the full table and the open
// questions.
//
// Argument convention: the decompiled signatures take `int` for everything, because the original
// pointers and floats were passed as 32-bit values. This header restores the types that the bodies
// show (pointer, float, byte flag). Where the body shows that an `int` argument is really a float bit
// pattern (slots 19, 21, 91, 98) it is declared as float here.
//
// Types shared with other headers are not defined here: texture formats, blend and stencil state live in
// fuelgx/formats.h and the uniform and texture-unit layout in fuelgx/layout.h (all three share namespace
// fuelgx and compile together; the host and the Vita compilers were run on a file including all of them).
// This header has no use for those types yet: it declares no texture-creation entry point and no render-state
// call (open question 1 in docs/INTERFACE.md), so the formats are not opaque here, they are simply absent.
// EngineBitmap carries the engine format code that formats.h `kTextureFormats` is indexed by.

#pragma once

#include <cstddef>
#include <cstdint>

namespace fuelgx
{

// ---------------------------------------------------------------------------------------------
// Small POD types
// ---------------------------------------------------------------------------------------------

struct Vec2f
{
    float x, y;
};

struct Vec3f
{
    float x, y, z;
};

// Also used as an RGBA colour in 0..1 floats (the immediate-mode draw calls pack it to 8 bits per channel
// themselves: clamp, times 255, plus 0.5, floor; see fuel-tools/docs/VITA_PORT.md, "Colour packing").
struct Vec4f
{
    float x, y, z, w;
};

// Buffers written anew in every picture, one for each picture the GPU may still read (FUELGX_DISPLAY_BUFFERS);
// gxm::FrameSet() is the one of this picture.
constexpr uint32_t kFrameSets = 3u;

// Row-major 4x4 float matrix with the memory layout of a D3DMATRIX (row 3 holds the translation).
// The original transposes it while copying into the vertex-constant block (slots 33, 35, 36).
struct Mat4
{
    float m[16];
};

// Integer rectangle in render-target pixels.
struct Rect
{
    int32_t x, y, w, h;
};

// Vertex of the dynamic 2D / debug batch (original: 0x18 bytes, shader id 0x10 "Vertex2D_Z" in
// RENDERER_NOTES.md). Established by the bodies of slots 88 and 89: position xyz, packed colour dword, uv.
// `color` is established as a D3DCOLOR (dword 0xAARRGGBB, memory bytes B, G, R, A from packer 0x004ADA20);
// immediate-mode draw calls take Vec3f / Vec4f floats and pack to this order, and callers writing vertices
// returned by slot 92 (Virtual92) must use the same B, G, R, A byte order.
struct Vertex2D
{
    float x, y, z;
    uint32_t color;
    float u, v;
};
static_assert(sizeof(Vertex2D) == 24, "Vertex2D must stay 24 bytes (original stride 0x18)");

// 40-byte record of the "quad pool" (original +0x3EB00, vertices of 0x28 bytes). The field layout is NOT
// established: slots 85 and 86 only read the float at byte offset 0x1C (alpha-like, they test it against 1.0)
// and copy the rest. Treat as opaque ten-dword blob until the pool consumer (0x008502E0 / 0x00850510) is
// read for its vertex declaration.
struct QuadVertexRecord
{
    uint32_t dword[10];
};
static_assert(sizeof(QuadVertexRecord) == 40, "QuadVertexRecord must stay 40 bytes (original 0x28)");

// Primitive type values seen in the quad pool helper 0x00850510 (RENDERER_NOTES.md, "Geometry"). 4 and 5
// are the Direct3D enum values; 0xC8 is a private "quads" type that the original converts to an indexed
// triangle list on submission.
enum PrimitiveType : uint32_t
{
    PrimitiveTriangleList = 4,
    PrimitiveTriangleStrip = 5,
    PrimitiveQuadsPrivate = 0xC8,
};

// Flag word of the buffer-creation slots 64 and 65. Decoded from the bodies: bits 0..3 select the pool
// (first set bit wins: 1 default, 2 managed, 4 system memory, 8 scratch), 0x10 = dynamic, 0x20 = write-only.
// The engine passes 0x22 (managed, write-only) for static meshes and the dynamic batch.
enum BufferFlags : uint32_t
{
    BufferPoolDefault = 0x01,
    BufferPoolManaged = 0x02,
    BufferPoolSystemMemory = 0x04,
    BufferPoolScratch = 0x08,
    BufferDynamic = 0x10,
    BufferWriteOnly = 0x20,
    BufferVideoMemory = 0x100, // the port's own: in video memory while more than 16 MiB of it stay free
};

// Flags of Clear (slot 32). The original passes them straight to ClearConstant_Z which calls the
// Direct3D Clear, so the values are the D3DCLEAR bits. Note: slot 7's overlap clear passes flags
// 5 = ClearTarget | ClearStencil (depth is not cleared).
enum ClearFlags : uint32_t
{
    ClearTarget = 0x1,
    ClearDepth = 0x2,
    ClearStencil = 0x4,
};

// Opaque handle types. The original returns raw pointers to engine objects as `int`; those objects are
// owned by the engine, the back end only reads them (except writing the allocated texture slot to EngineBitmap +0x10).
// Established partial layouts (32-bit records, see src/bitmap_adapt.h and docs/CONVENTIONS_CHECK.md):
//   EngineBitmap ("Bitmap_Z"): +0x04 hash (u32), +0x0C data ptr (32-bit, texels or whole DDS for format 30),
//     +0x10 slot (i16, -1 = none), +0x12 kind (u16: 0 = 2D, 2 = cube), +0x14/+0x18 w/h (i32),
//     +0x1C dataSize (i32, DDS), +0x20 filterFlags (u8, bit 0x04 clear forces point filters),
//     +0x24 lodBias (float), +0x29 mips-1 (u8), +0x2C format (u8 engine format code).
//   EngineMaterial ("Material_Z"): +0x0C..+0x14 diffuse RGB, +0x18 fade (float), +0x1C..+0x24 emissive RGB,
//     +0x2C..+0x90 UV transform and specular/params, +0x44 feature bits (u16, & 0x1FF), +0x48 flags (u32),
//     +0x9C 8 texture handles (+0x9C + 4 * i, 32-bit handles).
struct EngineObject;   // any engine-side object the back end must read fields from (layout not defined here)
struct EngineBitmap;   // engine "Bitmap_Z" (partial layout above)
struct EngineMaterial; // engine "Material_Z" (partial layout above)
struct VertexBuffer;   // wrapper record returned by slot 64 (original D3DTnL_VertexBuffer_Z)
struct IndexBuffer;    // wrapper record returned by slot 65 (original D3DTnL_IndexBuffer_Z)

// ---------------------------------------------------------------------------------------------
// The interface
// ---------------------------------------------------------------------------------------------

class Renderer
{
public:
    // Slot 0, 0x008362D0 (scalar deleting destructor). The engine deletes the renderer through the base
    // pointer; slot 2 (Shutdown) is separate and runs first.
    virtual ~Renderer() = default;

    // =========================================================================================
    // State
    // =========================================================================================

    // Slot 8, 0x008430D0. Calls the base-class slot 8 only when two global flags are in a given state
    // (0x00A7D7A6 clear, 0x00A7D7A7 set). Purpose unknown.
    virtual void Virtual8(float a1) = 0;

    // Slot 16, 0x00843840. Writes five floats from renderer +0x124C..+0x125C (the second one negated).
    // Purpose unknown (inference: projection or frustum parameters of the current viewport).
    virtual void Virtual16(float* out0, float* out1, float* out2, float* out3, float* out4) = 0;

    // Slot 17, 0x00843890. Same five values read from the state of viewport `viewportIndex` (stride 0x22C,
    // base +4); the third output is always 1.0. Returns 1 when the viewport's camera handle resolves,
    // otherwise 0 and the outputs are untouched. Purpose unknown (inference: per-viewport projection
    // parameters).
    virtual bool Virtual17(int32_t viewportIndex, float* out0, float* out1, float* out2, float* out3,
                           float* out4) = 0;

    // Slot 18, 0x00843A00. Stores three float settings at +0x3C50C..+0x3C514 (clamped: third in [0.5, 6],
    // others as noted in the body), builds a 256-entry gamma ramp with pow() and applies it with
    // SetGammaRamp. The three parameters feed the ramp; which one is gamma, contrast or brightness is
    // not established. On GXM there is no gamma ramp; apply in the final composite pass (inference).
    virtual void SetColorCorrection(float a, float b, float c) = 0;

    // Slot 19, 0x00839CD0. Sets the first colour-correction value and re-applies via slot 18. The decompiled
    // `int` argument is a float bit pattern.
    virtual void SetColorCorrectionA(float a) = 0;

    // Slot 20, 0x00839CA0. Sets the second value (+0x3C510) and re-applies via slot 18.
    virtual void SetColorCorrectionB(float b) = 0;

    // Slot 21, 0x00839C70. Sets the third value (+0x3C514) and re-applies via slot 18. The decompiled `int`
    // argument is a float bit pattern.
    virtual void SetColorCorrectionC(float c) = 0;

    // Slot 23, 0x00839C60. Returns the first colour-correction value.
    virtual float GetColorCorrectionA() = 0;
    // Slot 24, 0x00839C50. Returns the second value.
    virtual float GetColorCorrectionB() = 0;
    // Slot 25, 0x00839C40. Returns the third value.
    virtual float GetColorCorrectionC() = 0;

    // Slot 33, 0x0084F980. Writes the transpose of `m` into the matrix at +0x10 of state block 3
    // (`MatConstant_Z`, vertex registers c25..c28). Slot 7 calls it with the projection matrix it builds.
    virtual void SetProjectionMatrix(const Mat4& m) = 0;

    // Slot 34, 0x0084FA20. Builds a view-style transform in state block 2 (`MatPosConstant_Z`): +0x10 =
    // transpose(inverse(rotation part of `m`)), +0x50 = translation of `m`. Slot 7 passes the camera's
    // matrix. The name is inference from that caller.
    virtual void SetViewMatrix(const Mat4& m) = 0;

    // Slot 35, 0x0084F9A0. Loads state block 2's matrix (+0x10) with the transpose of `m` and its vector
    // (+0x50) with `v` (w = 0). `v` is a pointer to three floats (inference). Purpose unknown.
    virtual void Virtual35(const Mat4& m, const Vec3f* v) = 0;

    // Slot 36, 0x0084FAD0. Object transform: stores the transpose of `m` in state block 12 (`MatPos`, second
    // instance) and subtracts the camera origin from the translation row (camera-relative rendering). `flag`
    // is actually a 32-bit `const Mat4*` pointer in 0x0084FAD0 (0 = none): when non-zero and a camera
    // viewport block is active (+0xD74 / state block 0), transforms the camera position (slot 0 +0x30..+0x38)
    // by that matrix into state block 12 +0x50..+0x5C (w = 1).
    virtual void SetObjectMatrixEx(const Mat4& m, int32_t flag) = 0;
#if UINTPTR_MAX == 0xFFFFFFFFu
    void SetObjectMatrixEx(const Mat4& m, const Mat4* extra) { SetObjectMatrixEx(m, static_cast<int32_t>(reinterpret_cast<uintptr_t>(extra))); }
#endif

    // Slot 37, 0x00839C20. Forwards to slot 36 with flag 0.
    virtual void SetObjectMatrix(const Mat4& m) = 0;

    // Slot 38, 0x0084EC10. Calls slot 39, then a helper on the sub-object at +0x3C4FC. Purpose of the second
    // step unknown.
    virtual void Virtual38(const EngineObject* lightSet) = 0;

    // Slot 39, 0x0084F1C0. Reads a count (+0x3070) and up to three entries (+0x3078) of the argument's light
    // list and uploads per-light data, then finalises (0x0084F390). The limit of three matches the three
    // `OmniConstant_Z` state slots 23..25; name is inference.
    virtual void SetLights(const EngineObject* lightSet) = 0;

    // Slot 40, 0x00839BD0. Returns the state block for state slot `slotIndex` (0..35, see
    // RENDERER_NOTES.md "Vertex-shader constants and the state slots"), allocated from the slot's pool in
    // the queued state set, and marks it as used. Callers write the block's fields directly, so the
    // back end defines the block layout (fuelgx/layout.h). The block stays valid until the frame's queues
    // are reset (slots 5, 11 or 106; inference).
    virtual void* AcquireStateBlock(uint32_t slotIndex) = 0;

    // Slot 42, 0x00856230. For state slot `slotIndex`: frees every other cached slot whose vertex-register
    // range overlaps this one (tables at 0x00A44C78 / 0x00A44D08). Name from the body.
    virtual void ReleaseOverlappingStateBlocks(uint32_t slotIndex) = 0;

    // Slot 43, 0x0084F470. Makes `material` the current material (stored at +0xD30). When it changed, copies
    // its colour and transform data into state block 13 (`MtlConstant_Z`). Then applies the material's
    // state through one of two helpers depending on flags 0x3000. A null material calls base slot 60.
    // Later draw calls (slots 81..98) read the current material.
    virtual void SetMaterial(const EngineMaterial* material) = 0;

    // =========================================================================================
    // Buffers
    // =========================================================================================

    // Slot 64, 0x0084C1D0. Creates a vertex buffer of `lengthBytes` bytes and returns a wrapper record from
    // a pool (record +8 held the Direct3D buffer). `flags` are BufferFlags. The wrapper has its own virtual
    // Lock / Unlock / destructor that are NOT part of the renderer vtable (open question).
    virtual VertexBuffer* CreateVertexBuffer(uint32_t lengthBytes, uint32_t flags) = 0;

    // Slot 65, 0x0084C270. Creates a 16-bit index buffer holding `indexCount` indices (the original
    // multiplies by 2 for the byte length). `flags` as slot 64.
    virtual IndexBuffer* CreateIndexBuffer(uint32_t indexCount, uint32_t flags) = 0;

    // Slot 66, 0x0084C250. Destroys a vertex buffer wrapper: calls its destructor virtual and returns the
    // record to the pool. Null is ignored.
    virtual void DestroyVertexBuffer(VertexBuffer* buffer) = 0;

    // Slot 67, 0x0084C2F0. Same for an index buffer. Null is ignored.
    virtual void DestroyIndexBuffer(IndexBuffer* buffer) = 0;

    // Slot 99, 0x00839BC0. Tail call to D3DXOptimizeVertices(indices, faceCount, vertexCount, is32Bit,
    // vertexRemap). A GXM back end may fill `vertexRemap` with the identity permutation (inference: the
    // result only improves cache use). Returns an HRESULT-style int (0 = success).
    virtual int32_t OptimizeVertices(const void* indices, uint32_t faceCount, uint32_t vertexCount,
                                     bool is32BitIndices, uint32_t* vertexRemap) = 0;

    // Slot 100, 0x00839BB0. Forward to D3DXOptimizeFaces(indices, faceCount, vertexCount, is32Bit,
    // faceRemap). Same remark as slot 99. Returns an HRESULT-style value (0 = success).
    virtual int32_t OptimizeFaces(void* indices, uint32_t faceCount, uint32_t vertexCount, uint8_t is32BitIndices,
                                  uint32_t* faceRemap) = 0;

    // =========================================================================================
    // Textures
    // =========================================================================================
    // The renderer has NO texture-creation virtual. Textures are created lazily from engine bitmaps while a
    // pass is bound (0x0084CBD0 uploads on first use; 0x0084CA80 / 0x0084CB80 bind). That path is not a
    // virtual of the 86 and needs its own entry point in the back end (open question).

    // Slot 61, 0x0084D250. Releases the texture slot `slotId` (low 16 bits; 0xFFFF = none): releases both
    // device objects of the slot, clears the slot and its bit in the in-use bitmap and decrements the used
    // count. Guarded by the texture critical section in the original.
    virtual void ReleaseTextureSlot(uint32_t slotId) = 0;

    // =========================================================================================
    // Render targets
    // =========================================================================================
    // Slots 46..59 look up or create engine-owned Bitmap_Z / Material_Z resources by name and (re)size
    // them for the current resolution. The back end allocates the matching GPU surfaces when the bitmap
    // is first bound or rendered to. Argument values are ignored by all of them.

    // Slot 46, 0x00837660. Creates on first use and returns the "GetShadowSliceTarget" bitmap, 1024 x 4096
    // (2048 x 8192 with the "-HS" command line option), format code 0x14, together with the
    // "GetShadowSliceMaterial" material. Exceeds the 4096 texture limit with "-HS" (fuel-tools/docs/VITA_PORT.md; that limit
    // is not verified against the SDK headers, docs/STATE_MAPPING.md 11(c)).
    virtual EngineBitmap* GetShadowSliceTarget(int32_t unused) = 0;

    // Slot 47, 0x00837830. Creates on first use and returns the "GetShadowSliceZBuffer" bitmap, a depth surface
    // of width 1024 (2048 with "-HS") and height 4 * width, so 1024 x 4096 (2048 x 8192), the size of slot 46's
    // colour target; returns null if it cannot be resolved.
    virtual EngineBitmap* GetShadowSliceZBuffer(int32_t unused) = 0;

    // Slot 48, 0x00837800. Lookup only: returns the object registered for the handle at +0xFF0, or null.
    // Which resource that is has not been established.
    virtual EngineObject* Virtual48(int32_t unused) = 0;

    // Slot 49, 0x00837940. Forwards to slot 52. Purpose unknown.
    virtual EngineObject* Virtual49(int32_t unused) = 0;

    // Slot 50, 0x00837950. Creates on first use and returns the "gCubeMapZ" bitmap, 128 x 128 (depth cube
    // map surface, inference from helper 0x0084D2D0 which creates D24X8 depth surfaces).
    virtual EngineBitmap* GetCubeMapZ(int32_t unused) = 0;

    // Slot 51, 0x00837A40. Lookup of the object registered for the handle at +0x1028 + 4 * index. Which
    // resources the array holds is not established.
    virtual EngineObject* Virtual51(int32_t index) = 0;

    // Slot 52, 0x00837A80. Calls slot 53 and returns the object registered for the handle stored at +0x9C of
    // the returned material (inference: the cube map bitmap of the cube map material).
    virtual EngineObject* Virtual52() = 0;

    // Slot 53, 0x00837AC0. Creates on first use "gCubeMapMaterial" and "gCubeMapBitmap" (128 x 128, format
    // code 0x17, kind 2 = cube map) and returns the material.
    virtual EngineMaterial* GetCubeMapMaterial() = 0;

    // Slot 54, 0x00837CE0. Creates on first use "gGBufferBitmap" and "gGBufferMaterial", (re)sizes the bitmap
    // for the current resolution (format code 0x0C), uploads it, and returns the bitmap.
    virtual EngineBitmap* GetGBufferBitmap() = 0;

    // Slot 55, 0x00837C80. Lookup only: the "gGBufferMaterial" handle at +0x1078.
    virtual EngineMaterial* FindGBufferMaterial() = 0;

    // Slot 56, 0x00837FE0. Creates on first use "gZBufferBitmap" and "gZBufferMaterial", sized for the
    // current resolution (format code 0x14), returns the bitmap.
    virtual EngineBitmap* GetZBufferBitmap() = 0;

    // Slot 57, 0x00837C50. Lookup only: the "gZBufferMaterial" handle at +0x1088.
    virtual EngineMaterial* FindZBufferMaterial() = 0;

    // Slot 58, 0x00837E60. Creates on first use "gLightBufferBitmap" and "gLightBufferMaterial", sized for
    // the current resolution (format code 0x17), returns the bitmap.
    virtual EngineBitmap* GetLightBufferBitmap() = 0;

    // Slot 59, 0x00837CB0. Lookup only: the "gLightBufferMaterial" handle at +0x1080.
    virtual EngineMaterial* FindLightBufferMaterial() = 0;

    // =========================================================================================
    // Draw
    // =========================================================================================

    // Slot 7, 0x00843100. Sets up viewport `index`: applies its rectangle (clears it first when it overlaps an
    // earlier viewport, passing clear flags 5 = ClearTarget | ClearStencil; depth is not cleared), fills state
    // block 32 (viewport) and block 4 (camera), builds the projection (slot 33) and view (slot 34) from the
    // viewport's camera object, then chains to the base implementation. `dt` is a frame time in seconds
    // (used as pow(0.94, dt * 30) in block 32).
    virtual void SetupViewport(int32_t index, float dt) = 0;

    // Slot 14, 0x0084FC80. Argument is an engine object whose mode word (+0xD8) is tested (< 4). Queues the
    // stencil / shadow-volume pass items (pass kinds 0x17 and 0x0E) via slots 43 and 29 when the matching
    // capability bytes (+0x3CBDA, +0x3CBDC) are set. Purpose unknown (inference: shadow-volume or
    // screen-copy set-up).
    virtual void Virtual14(const EngineObject* passState) = 0;

    // Slot 29, 0x0084F5A0. Takes the next 0x110-byte item from the queued-item pool, initialises it from the
    // current state block (+0xD1C) and stores `mesh` (+0xD2C) and a byte `a2` (+0xD25). Returns the item
    // index. Name is inference from the pool code; what `mesh` points to (the mesh record read by the draw
    // pass, see RENDERER_NOTES.md "Draw submission") and what `a2` selects are not established. The
    // matching consumer is outside the 86 (the sort and draw loop 0x00854D50 inside 0x00858E60).
    virtual int32_t EnqueueDrawItem(const void* mesh, uint32_t a2) = 0;

    // Slot 30, 0x0084F750. Re-queues every qualifying 0x110-byte item of the current queue (item type
    // 0x28..0x3B, certain flags and bitmap formats) with its state rewritten, after creating two helper
    // objects from the current viewport rectangle. Purpose unknown.
    virtual void Virtual30() = 0;

    // Slot 31, 0x0084F580. Returns the number of items in the current queue (the used counter of the
    // pool that slot 29 increments).
    virtual int32_t GetQueuedItemCount() = 0;

    // Slot 32, 0x0084FB60. Queues a Clear command (state block 1, `ClearConstant_Z`): rectangle, colour,
    // depth, stencil, ClearFlags. `color` points to four floats. The decompiled signature
    // (8 ints) is read from the body; `depth` is a float bit pattern there.
    virtual void Clear(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth,
                       uint32_t stencil, uint32_t clearFlags) = 0;

    // Slot 81, 0x00850090. Reserves room for `count` 40-byte records in the quad pool for the current
    // material and primitive type `primitiveType` (PrimitiveType) and returns the write pointer. `unused0`
    // and `unused1` are not read by the body. Name from helper 0x008502E0.
    virtual QuadVertexRecord* ReserveRecords(int32_t count, int32_t unused0, uint32_t primitiveType,
                                             int32_t unused1) = 0;

    // Slot 82, 0x008500C0. Finishes a reservation made with slot 81: returns the unused part to the pool and
    // submits the draw record (helper 0x00850510).
    virtual void CommitRecords(int32_t count) = 0;

    // Slot 83, 0x008500E0. Draws one triangle from three records (strip of 3, current material).
    virtual void DrawTriangleRecords(const QuadVertexRecord* r0, const QuadVertexRecord* r1,
                                     const QuadVertexRecord* r2) = 0;

    // Slot 84, 0x00850D30. Appends one triangle strip of `triangleCount + 2` points given as x,y pairs to
    // the dynamic batch, stitched to the previous strip with degenerate vertices. `color` is four floats,
    // `z` is clamped to >= 0.05.
    virtual void DrawStrip2D(const Vec2f* points, int32_t triangleCount, const Vec4f* color, float z) = 0;

    // Slot 85, 0x008501E0. Copies `triangleCount + 2` records and draws them as a triangle strip with the
    // current material. Blend flag set when any record's float at byte 0x1C is below 1.0. `a3` is unused.
    virtual void DrawStripRecords(const QuadVertexRecord* records, int32_t triangleCount, int32_t a3) = 0;

    // Slot 86, 0x00850260. Same operation as slot 85 in the decompiled source (identical helper call). Why
    // the original has two is not established.
    virtual void DrawStripRecords2(const QuadVertexRecord* records, int32_t triangleCount, int32_t a3) = 0;

    // Slot 87, 0x0084F630. Queue draw dispatch (not a record allocator): draws a library record (quad pool /
    // dynamic batch) or dispatches a mesh draw item for the queue selected by (+0x10C8, +0xD0D).
    virtual void* Virtual87() = 0;

    // Slot 88, 0x00851250. Appends a screen-space line (two points, x,y, with depth z >= 0.05) in the colour
    // `color` (four floats) to the dynamic batch.
    virtual void DrawLine2D(const Vec2f* p0, const Vec2f* p1, const Vec4f* color, float z) = 0;

    // Slot 89, 0x00851400. Appends a line between two view-space 3D points projected with the diagonal of the
    // projection matrix (+0xD80 / state block 3) and the current viewport; colour from `color`. `flag` (low byte)
    // selects depth test + write on (non-zero, base flags 3) versus off (0); `a5` is not read.
    virtual void DrawLineProjected(const Vec3f* p0, const Vec3f* p1, const Vec4f* color, uint8_t flag,
                                   int32_t a5) = 0;

    // Slot 91, 0x008515E0. Appends a screen-space cross marker (four vertices) around the view-space `point`
    // projected as in slot 89 (skipped when point->z < 0), colour `color`, half-extent `halfExtent` (the
    // decompiled `int` is a float bit pattern); `flag` (low byte) selects depth test + write on / off.
    virtual void DrawCrossMarker(const Vec3f* point, const Vec4f* color, float halfExtent, uint8_t flag) = 0;

    // Slot 92, 0x008517C0 (ReserveDynamicVertices). Reserves `a2` 24-byte Vertex2D vertices of primitive type
    // `a4` (2 = line list, 5 = strip) with pass-kind `a5` in the dynamic batch for the current material (blend
    // enabled when `a3` != 0, material fade +0x18 < 1, or material flag 0x20 is set), records `v` as the strip-join
    // start position, and returns the 32-bit vertex write pointer as `int32_t`.
    virtual int32_t Virtual92(const Vec3f* v, int32_t a2, uint8_t a3, int32_t a4, int32_t a5) = 0;

    // Slot 93, 0x00851860 (SetStripJoinMode). Partial commit / strip-join position update on the dynamic batch
    // (helper 0x008519D0 with (a2, a1)): returns unused reserved vertices and records the last vertex position
    // for the next strip join.
    virtual void Virtual93(int32_t a1, int32_t a2) = 0;

    // Slot 94, 0x008508D0. Appends a textured quad as two triangles: four positions, four RGB colours, four
    // uvs (arrays of Vec2f[4], Vec3f[4], Vec2f[4]), common depth `z` (>= 0.05), alpha `alpha` (clamped to
    // <= 1); `flag` (low byte) selects depth test + write on / off (as slot 89).
    virtual void DrawQuad2D(const Vec2f* positions, const Vec3f* colors, const Vec2f* uvs, float z, float alpha,
                            uint8_t flag) = 0;

    // Slot 95, 0x008505F0. Appends a screen-space quad: rectangle corners `p` (min) and `q` (max), uv corners
    // `r` and `s`, colour `colorTop` for the first two vertices and `colorBottom` for the last two, depth `z`
    // (>= 0.05); `flag` (low byte) selects depth test + write on / off (as slot 89). Slot 98 draws every glyph
    // with it.
    virtual void DrawQuadRect(const Vec2f* p, const Vec2f* q, const float* r, const float* s,
                              const Vec4f* colorTop, const Vec4f* colorBottom, float z, uint8_t flag) = 0;

    // Slot 96, 0x00850B20. Appends a flat-coloured triangle drawn with the current material (uv not
    // written, vertex alpha is the raw colour alpha). Positions are Vec2f, colour four floats, depth `z`.
    virtual void DrawTriangle2D(const Vec2f* p0, const Vec2f* p1, const Vec2f* p2, const Vec4f* color,
                                float z) = 0;

    // Slot 97, 0x00850F70. Draws a triangle fan (centre = first point) as a strip with degenerate triangles;
    // `count` is the decompiled a2 (5 * count - 2 vertices are emitted). Points are x,y pairs.
    virtual void DrawFan2D(const Vec2f* points, int32_t count, const Vec4f* color, float z) = 0;

    // =========================================================================================
    // Text
    // =========================================================================================

    // Slot 77, 0x00836F80. Calls the base slot 77, then calls virtual slot 13 (byte offset 0x34) of the
    // font object held at +0x3CE9C, the same object slot 98 draws with. Purpose unknown.
    virtual void Virtual77() = 0;

    // Slot 98, 0x00854230. Draws `text` with the bitmap font at +0x3CE9C (glyph table at +0x3CEA0,
    // restored afterwards). Control characters: '\n' and '~' new line (+11 pixels), 0xA3 right-align
    // (applied once per string), 0xB5 toggles a 1-pixel outline (four shadow quads), '^rgb' sets the
    // colour to digits * 0.1 times `baseColor`. Each glyph is drawn with slot 95. `pos` is a Vec2f
    // (truncated to integer pixels). `z` is the depth (the decompiled `int` a4 is a float bit
    // pattern), `a5` is not read by the body, `flag` goes to slot 95. STATUS.md notes up to 1 ulp of
    // colour arithmetic difference against the original.
    virtual void DrawString(const Vec2f* pos, const char* text, const Vec4f* baseColor, float z, int32_t a5,
                          uint8_t flag) = 0;

    // =========================================================================================
    // Capture
    // =========================================================================================

    // Slot 101, 0x00854600. Reads back the displayed frame into a malloc'ed pixel buffer and returns 1 on
    // success. `*pixels` receives the buffer (24 or 32 bits per pixel, BGR(A), the caller frees it with
    // free()), `*width` and `*height` the size, `*bitsPerPixel` is written only on the 32-bit raw-copy
    // path (formats 0x14..0x16, 0x20, 0x21), 555 and 565 sources are expanded to 24-bit BGR. `flipVertical`
    // flips the rows. Unsupported formats return 0.
    virtual bool CaptureFrame(uint8_t** pixels, int32_t* width, int32_t* height, int32_t* bitsPerPixel,
                              bool flipVertical) = 0;

    // Slot 102, 0x00843B80. Sets bit 0x800 in the flag dword at +0x110C; the argument is ignored. The bit
    // is not read by any of the 86 (inference: a screenshot request flag). Purpose unknown.
    virtual void Virtual102(int32_t unused) = 0;

    // =========================================================================================
    // Device and life cycle
    // =========================================================================================

    // Slot 109 (a new slot of D3D_Renderer_Z, not in Renderer_Z), 0x00836840. Device initialisation:
    // reads video settings, creates the device and default state, render targets, shader library and
    // static meshes. Returns true on success. The original fails fatally without shader model 3.
    // `adapter` and `allowHwVertexProcessing` are D3D concepts; a GXM back end ignores them.
    virtual bool Initialize(int32_t width, int32_t height, int32_t adapter, bool allowHwVertexProcessing) = 0;

    // Slot 2, 0x00836EC0. Shutdown: stops the shader compile thread, resets the frame queues (via slot 11's
    // helper), frees the pools, then releases the device.
    virtual void Shutdown() = 0;

    // Slot 5, 0x00858AC0. Runs the device-lost recovery poll (D3D only) and then resets the frame queues
    // with argument 1 (helper 0x00858B50). Purpose of the argument 1 is unknown. Name unknown.
    virtual void Virtual5() = 0;

    // Slot 6, 0x00858AE0. Calls base slot 6, then renders the frame with the buffer flag (+0x10C8) flipped:
    // helper 0x00858E60 contains BeginScene, the draw loop, EndScene and Present, so this is the
    // render-and-present entry. The meaning of the float (a frame time?) is not established. Name
    // is inference.
    virtual void RenderAndPresent(float a1) = 0;

    // Slot 11, 0x00858B30. Resets the frame queues (helper 0x00858B50, argument 0, called twice).
    virtual void Virtual11() = 0;

    // Slot 12, 0x008385D0. Shrinks and frees the pooled buffers of the renderer (reallocs to packed size).
    // Always returns 0.
    virtual int8_t TrimPools() = 0;

    // Slot 106, 0x008437A0. Releases the current command-stream state: resets the dynamic batch and the
    // current quad-pool items. Purpose unknown beyond that.
    virtual void Virtual106() = 0;

    // Slot 68, 0x0086C990. Incrementally creates the device shader objects of the technique queue.
    // `mask` is a 16-bit mask of pass kinds (queue is built from it on first call). Returns -1 on
    // failure, otherwise the fraction of entries processed (1.0 = finished). Per call it does at most 5
    // loader steps while a global flag is set, else 100. On GXM this is the entry point for the run-time
    // Cg compile (inference).
    virtual float BuildShaderPrograms(uint32_t mask) = 0;

    // Slot 70, 0x0086C840. Starts the "CompileShader" worker thread (64 KB stack, priority 2) if it is not
    // running, with `a1` stored as a 16-bit value at +0x12B4. Always returns 1.
    virtual bool StartShaderCompileThread(int32_t a1) = 0;

    // Slot 113, 0x00839BA0. Stores `value` at +0x37D4. Inference: +0x37D4 is the multisample type (0x00836840
    // copies it into the present parameters' MultiSampleType; 0x00836600 sets it to 0 when HDR is usable), so
    // slots 113 / 114 would be set / get multisample type; no caller was read, name kept.
    virtual void Virtual113(int32_t value) = 0;

    // Slot 114, 0x00839B90. Returns the value stored by slot 113 (+0x37D4, see there).
    virtual int32_t Virtual114() = 0;
};

// Virtuals that are deliberately NOT in this class (see docs/INTERFACE.md for the reasons):
//   slot 4   0x008521B0  hot-reload polling of file-backed resources
//   slot 41  0x00856220  empty override
//   slot 75  0x0086FE50  returns 0 (same as base)
//   slot 76  0x0086FE70  returns 0.0 (ignores its argument)
//   slot 103 0x00854A60  start AVI capture
//   slot 104 0x00854B10  stop AVI capture
//   slot 105 0x00843790  calls the base implementation
//   slot 107 0x00843BC0  returns 0
//   slot 108 0x00843BD0  empty override
//   slot 110 0x0086E110  device Reset, one direction of a display-mode switch
//   slot 111 0x0086E190  device Reset, the other direction
//   slot 112 0x0086E0D0  chooses between 110 and 111

} // namespace fuelgx
