// fuelgx/gxm_gameshader.h
//
// Drawing with the translated game shaders (docs/SHADERS.md section 12). Three parts:
//   1. the 32 vertex declarations of the original (element arrays read from the decompiled binary data) and how
//      their elements become SceGxmVertexAttribute for a translated vertex program;
//   2. the program selection as the original makes it (0x00854FF0): key -> technique -> (vertex, pixel) program per pass;
//   3. one draw entry: bind the programs of a pair, upload the uniforms (UploadUniformsForDraw with the name table of
//      gxm_gamenames.cpp), bind textures per sampler name, draw.
//
// Needs the shader build (Renderer::BuildShaderPrograms finished and registered), an initialised GxmRenderer and an open
// scene (Renderer::Clear opens the display scene). Single render thread. Vita only.
#pragma once

#include <psp2/gxm.h>

#include <stdint.h>

#include "fuelgx/gxm_textures.h"
#include "fuelgx/shader_build.h"

namespace fuelgx
{

// Scene geometry submitted through gameshader::Draw since the last reset (render-thread counters).
// Items carry the category that was set when they were enqueued; everything drawn into the shadow atlas counts as Shadow.
enum class GeometryCategory : uint8_t
{
    Other = 0,
    World,   // streamed USA1 buildings and props
    Prop,    // vegetation, fuel barrels
    Terrain, // ground, roads, water
    Vehicle, // vehicles and riders
    Shadow,
    Count
};
constexpr uint32_t kGeometryCategoryCount = static_cast<uint32_t>(GeometryCategory::Count);
// A mark for the draws of the player's own vehicle ("blendshadow 2"); the statistics count them as Vehicle.
constexpr GeometryCategory kPlayerVehicleCategory = GeometryCategory::Count;
const char* GeometryCategoryName(GeometryCategory c);
void SetGeometryCategory(GeometryCategory c);
GeometryCategory CurrentGeometryCategory();
// Per-draw shader simplification tier (0 = retail, 1 = 1-bump ground / cheap distant water, 2 = 0-bump ground).
void SetShaderTier(uint8_t tier);
constexpr uint8_t kShaderTierFoam = 4u; // added to 1 or 3 of the lake: foam where it is shallow (tunable lakefoam)
uint8_t CurrentShaderTier();

namespace gameshader
{
// Visibility test per (pixel program, category) of the main scene, "set pixcount 1" (perf.cfg or a measured segment).
void PixelCountBegin();                             // clears the counters
void PixelCountPause(bool pause);                   // nothing is counted meanwhile
void PixelCountReport(const char* segment, uint32_t frames); // "PERFPIX" lines
void PixelCountBeforeScene(SceGxmContext* context); // sets the visibility buffer
// Makes the cache files of all pixel programs the three quality presets can ask for (tools/prebuild_shaders.sh) and writes
// their names to `listPath`. False when it stopped after `maxCompiles`; leaves a preset of its own behind, so the program
// has to end afterwards.
shaders::PrebuildStats PrebuildShaders(uint32_t maxCompiles, const char* listPath, int lastQuality = 2,
                                       shaders::PrebuildMode mode = shaders::PrebuildMode::Files);
} // namespace gameshader

struct FrameGeometryStats
{
    uint32_t draws = 0u;
    uint32_t triangles = 0u;
    uint32_t categoryDraws[kGeometryCategoryCount] = {};
    uint32_t categoryTriangles[kGeometryCategoryCount] = {};
    uint32_t categoryVertices[kGeometryCategoryCount] = {}; // of the meshes as they are; the chip may work out one of them twice
    uint32_t shadowRecvDraws = 0u;     // main-scene draws with shadow-receiving shader variant (7)
    uint32_t shadowRecvTriangles = 0u;
    uint32_t presentUs = 0u; // end of the frame: scene end and the wait for the display queue
    uint32_t submitUs = 0u; // CPU time of the queue run (sort, uniforms, state, draw calls)
};
FrameGeometryStats GetFrameGeometryStats(bool reset);
void PublishFrameStats(); // the draws of a frame that is through
void AddFramePresentMicros(uint32_t us);
void AddFrameSubmitMicros(uint32_t us);

struct QueueDrawInfo;
namespace gameshader
{

// ---- 1. vertex declarations --------------------------------------------------------------------------------------
// D3DDECLTYPE and D3DDECLUSAGE values as in the original's element arrays (D3DVERTEXELEMENT9, method always DEFAULT).
enum DeclType : uint8_t
{
    T_FLOAT1 = 0, T_FLOAT2 = 1, T_FLOAT3 = 2, T_FLOAT4 = 3, T_D3DCOLOR = 4, T_UBYTE4 = 5, T_SHORT2 = 6, T_SHORT4 = 7,
    T_UBYTE4N = 8, T_SHORT2N = 9, T_SHORT4N = 10, T_USHORT2N = 11, T_USHORT4N = 12, T_UDEC3 = 13, T_DEC3N = 14,
    T_FLOAT16_2 = 15, T_FLOAT16_4 = 16
};
enum DeclUsage : uint8_t
{
    U_POSITION = 0, U_BLENDWEIGHT = 1, U_BLENDINDICES = 2, U_NORMAL = 3, U_PSIZE = 4, U_TEXCOORD = 5, U_TANGENT = 6,
    U_BINORMAL = 7, U_COLOR = 10
};

struct DeclElement
{
    uint8_t stream;
    uint16_t offset;
    uint8_t type;      // DeclType
    uint8_t usage;     // DeclUsage
    uint8_t usageIndex;
};

constexpr int kDeclCount = 32;       // docs: shaderlib/decls.tsv, the order of the technique table's declaration index
constexpr int kMaxDeclElements = 12;
constexpr int kMaxStreams = 5;

struct Decl
{
    const char* name;                // "VertexND_Z::GetDecl()", ...
    uint32_t elementArrayAddress;    // address in the original binary
    uint8_t elementCount;
    DeclElement element[kMaxDeclElements];
};

const Decl* DeclAt(int index);
// Vertex size of a stream: end of the last element of the vertex class rounded up to 4. The original takes the stride from
// the mesh's vertex buffer. A shadow declaration names only some elements of the vertex but has the stride of all of them:
// retail draws RotshapeVertex_Z casters (elements up to byte 28) with stride 36, GroundVertex_Z (36) with stride 72.
uint32_t DeclStride(int index, int stream);
int DeclStreamCount(int index);       // highest stream index + 1
// Bytes of one element for D3D: FLOAT3 = 12, D3DCOLOR = 4, ...
uint32_t DeclTypeSize(uint8_t type);
// Where a D3D type lands in GXM. False for types with no GXM attribute format here (UDEC3, DEC3N, USHORT*).
bool DeclTypeToGxm(uint8_t type, SceGxmAttributeFormat* format, uint8_t* components);
// True for D3DCOLOR. D3D9 delivers a D3DCOLOR attribute (dword 0xAARRGGBB, memory bytes B, G, R, A) to the vertex shader as
// (r, g, b, a); the translated game programs are written for that. GXM has no attribute swizzle and delivers the memory bytes as
// (x, y, z, w) = (B, G, R, A). The 2D path of this library swizzles in its own vertex program (`.bgra`); the translated programs
// are shared between declarations (a COLOR0 input is a D3DCOLOR in one and a float4 in another), so the data is converted instead:
// SwapD3dColorElements below must run once over every vertex buffer written in the engine's layout before it is drawn.
inline bool DeclTypeIsD3dColor(uint8_t type) { return type == T_D3DCOLOR; }
// In place: swaps bytes 0 and 2 of every D3DCOLOR element of `stream` of declaration `decl` for `vertexCount` vertices, so that
// GXM reads (r, g, b, a). Calling it twice undoes it. Returns the number of elements converted per vertex.
int SwapD3dColorElements(int decl, int stream, void* vertices, uint32_t vertexCount);

// ---- 2. program selection (the original's 0x00854FF0 / 0x008560C0) ---------------------------------------------------
// Renderer fields that 0x008560C0 reads (+0x3C5D8, +0x3C5DC, +0x3C5E0). Their meaning is not known; 0 (the zero-initialised
// state) is the default here.
struct SelectionSettings
{
    int32_t s3C5D8 = 0, s3C5DC = 0, s3C5E0 = 0;
};

struct PassKey
{
    uint8_t variantSelector = 0;     // item byte +8 (QueueItem::variant()), remapped by RemapVariant
    uint32_t shaderId = 0;           // the mesh's vertex-format id (mesh word +0x12), masked with 0x7F in the original's hash
    uint8_t kind = 0;                // item pass kind (item byte +9); the original promotes 0 to 3 when lights are present
    uint32_t materialFlags = 0;      // material +0x48 (only the low 5 bits enter the key)
    uint16_t materialBits = 1;       // material +0x44 & 0x1FF; the original uses 1 when there is no material
    uint16_t rendererMaskA = 0xFFFF; // renderer u16 +0xE38 (OR-ed with the material bits)
    uint16_t rendererMaskB = 0xFFFF; // renderer u16 +0xE3A (AND-ed)
    uint32_t disableMask = 0;        // global 0x00A65884 (cleared bits of the mask)
    uint16_t lightCount = 0;         // renderer word +0xFD0
    int32_t passOverride = 0;        // renderer +0x3C618 (target descriptor's pass kind override), 0 none
    SelectionSettings settings;
};

// 0x008560C0: the selector of the item remapped by the three renderer settings.
uint8_t RemapVariant(uint8_t selector, const SelectionSettings& s);
// ((u16 +0xE38 | material bits) & u16 +0xE3A) & ~global
uint16_t FeatureMask(const PassKey& k);
// The kind actually looked up (override, 0 -> 3 with lights).
uint8_t EffectiveKind(const PassKey& k);

// The part of `materialBits` that a mesh of the scene (variants 6 and 7, RetailSceneVariant) can be drawn with: all bits,
// or without the maps that no technique accepts. 0: `materialFlags` has a technique type that this vertex format lacks.
uint16_t SceneMaterialBits(uint32_t shaderId, uint32_t materialFlags, uint16_t materialBits);

struct PassProgram
{
    int vsRequest = -1, psRequest = -1;  // request ids of the technique record (-1 none)
    int vsProgram = -1, psProgram = -1;  // program table index of the request, -1 when the request has no program
                                         // (e.g. a two-colour pixel program that the build skipped)
};

struct Selection
{
    const shaders::Technique* technique = nullptr;
    uint8_t variant = 0;                 // variant after RemapVariant
    int passCount = 0;                   // technique passes (the original caps kind 3 by the light count: LimitPasses)
    int decl = -1;                       // index into the declarations
    PassProgram pass[3];
};

// False when the table has no technique for the key (the original then does not draw the item).
bool SelectTechnique(const PassKey& key, Selection* out);
// Kind 3: 2 or 3 lights -> at most 2 passes, 4 or 5 -> at most 3, otherwise 1 (the original's cap).
int LimitPasses(uint8_t kind, uint16_t lightCount, int passCount);

// ---- 3. the draw ---------------------------------------------------------------------------------------------------
struct TextureBinding
{
    const char* sampler;         // sampler name of the translated program ("sDiffuse", "sRadiosityMap", ...)
    uint16_t slot;               // texture slot (fuelgx::CreateTextureSlot)
    gxm::SamplerState state;
};

struct Geometry
{
    const void* stream[kMaxStreams] = {};  // GPU-readable memory, one pointer per declaration stream the program reads
    const void* indices = nullptr;         // 16-bit indices, GPU-readable
    uint32_t indexCount = 0;
    SceGxmPrimitiveType primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
};

struct DrawRequest
{
    int vsProgram = -1, psProgram = -1;    // program table indices (shaders::Program)
    int decl = -1;                         // declaration index of the technique
    int fragmentVariant = 0;               // FragmentVariantIndex(...)
    uint32_t packedFlags = flag::kDefault; // formats.h flag::*: cull, depth, colour mask, blend bit, alpha-test bits
    Geometry geometry;
    const TextureBinding* textures = nullptr;
    uint32_t textureCount = 0;
    // Samplers without a binding get these (2D / cube); kNoTextureSlot leaves them unbound (counted).
    uint16_t defaultTexture2D = kNoTextureSlot;
    uint16_t defaultTextureCube = kNoTextureSlot;
};

enum class DrawStatus : uint8_t
{
    Ok,
    NoScene,           // no scene open / no context
    BadProgram,        // program index out of range, wrong stage, not registered
    UnsupportedFormat, // a declaration element has a type with no GXM format
    MissingElement,    // a vertex input has no element with its semantic in the declaration
    MissingAttribute,  // a compiled attribute has no manifest entry (cannot be classified)
    VertexProgramFail, // sceGxmShaderPatcherCreateVertexProgram failed
    FragmentProgramFail,
    UniformFail,       // reserving or filling a default uniform buffer failed
    MissingStream,     // the geometry has no data for a stream the program reads
    DrawFail,          // sceGxmDraw returned an error
    Count
};
const char* StatusName(DrawStatus s);

struct DrawOutcome
{
    DrawStatus status = DrawStatus::Ok;
    int gxmCode = 0;                // the failing sceGxm call's return value, 0 if none
    uint32_t unmappedUniforms = 0;  // uniforms of the pixel program that no name-table entry feeds (they read 0)
    uint32_t noDataUniforms = 0;    // mapped to a field the library has no producer for (read 0 or the block default)
    uint32_t unboundSamplers = 0;   // samplers drawn with no texture bound by this call
    uint32_t defaultedSamplers = 0; // samplers that got the default texture of the request
    char detail[24] = "";          // MissingElement: the semantic the declaration lacks ("TANGENT0")
};

// Draws at once, inside the scene that is open (NoScene otherwise). Renderer::Clear with no scene open is deferred to the start of the
// back buffer scene of RenderAndPresent, so a caller that draws immediately opens the scene itself (BeginTargetScene) and clears
// inside it; the draw order is then the call order. Draws made like this are not items of the queue.
DrawOutcome Draw(const DrawRequest& r);

// Draws one queued EngineMesh item (0x00854D50 -> 0x00854FF0): restores the item's snapshotted state blocks, selects the
// technique, resolves material / light / target textures, converts D3DCOLOR vertex data once if needed, and draws each pass.
// Note: materialBits comes from *(uint16_t*)(mat + 0x44) & 0x1FF (or 1 when mat is null); synthetic test materials should set
// *(uint16_t*)(mat + 0x44) = 1 (or set QueueItem::featureMaskOr() bit 0) so technique selection matches bDefault.
bool DrawQueuedItem(const QueueDrawInfo& info, DrawOutcome* lastOutcome = nullptr);
// What the draws before worked out counts no more from the next picture on (draw_memo.h). From any thread.
void DropDrawMemo();

// Enables/disables PCF shadow-map sampling (+bShadowMap, variant 7 preserved via s3C5E0=1) and reversed-Z
// kTargetShadowAtlas auto-clear in RunQueues. Default false so backend_targets stays unaffected.
void SetShadowMapEnabled(bool enabled);
bool IsShadowMapEnabled();

// Texture slot of the live environment cube. While set it replaces special bitmap 5 as sGlobalCube.
void SetGlobalCubeSlot(uint16_t slot);

// Releases the vertex programs this module created (after a sceGxmFinish). Renderer::Shutdown does it as well, in the right order,
// so calling it is optional; it is idempotent.
void Release();
// Number of distinct vertex programs created so far.
uint32_t VertexProgramCount();

// ---- 4. name table (read-only view for reports) -------------------------------------------------------------------
enum class UniformStatus : uint8_t
{
    Mapped,        // a source exists and the library fills it
    MappedNoData,  // the field is identified, but the library has no producer for its content (reads zero / default)
    Unmapped       // no source known
};
struct UniformEntry
{
    const char* name;      // compiled parameter name ("gMaterial.Diffuse")
    UniformStatus status;
    const char* source;    // layout.h field / state slot, or "-"
    const char* note;      // confidence or reason
};
uint32_t UniformEntryCount();
const UniformEntry* UniformEntryAt(uint32_t i);
const UniformEntry* FindUniformEntry(const char* name);   // nullptr: the name is not in the table at all

// Sampler name -> the original's texture input it most likely is (kTextureInputs), "" when unknown.
const char* SamplerInput(const char* samplerName);

} // namespace gameshader
} // namespace fuelgx
