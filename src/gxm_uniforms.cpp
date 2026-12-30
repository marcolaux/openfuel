// Uniform upload and the renderer virtuals that feed it (docs/BACKEND.md).
// The portable part (storage, dirty tracking, matrix and packing code) is in uniform_layout.*, tested on the host.
// This file adds the only sceGxm calls: parameter lookup and the default uniform buffers.
#include "fuelgx/far_shade.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "uniform_layout.h"
#include "vertex_registers.h"

#include <stdlib.h>
#include <math.h>
#include <string.h>

namespace fuelgx
{
namespace gxm
{
namespace
{

constexpr uint32_t kBindingCacheWays = 4;
constexpr uint32_t kBindingCacheSets = 64; // a frame uses some dozens of programs; a miss looks all names up again
constexpr int kNameSlots = kFragmentFieldCount + 2; // every layout.h field, then alpha test, then colour correction
constexpr int kMaxGameBinds = 64; // uniforms of a translated pixel program that the name table feeds (gxm_gamenames.cpp)
constexpr uint32_t kMaxLodBiasCache = 16u;
constexpr uint32_t kAlphaTestFlagMask = flag::kAlphaRef80 | flag::kAlphaTestOff;

tune::Tunable g_fastUniforms("fastuniforms", 1);
// 1: only the vertex registers that the program reads are copied (vertex_registers.h). 2, test aid: the others get a number that no
// picture survives.
tune::Tunable g_regMask("regmask", 0);
float g_vertexShadow[2][20]; // SetVertexShadow, SetVertexFarShadow: the same for all draws of a frame
bool g_farSlice = false;     // UseFarShadowSlice
float g_vertexHead[32];   // SetVertexHeadlights, likewise
const float* g_objectHaze = nullptr; // SetObjectHaze
float g_vertexShade[kShadeRows * 4u] = {0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1}; // SetFarShade: FarShade::NoShade
const FarShade* g_farShade = nullptr;
// PrepareSunShare, for a draw that reads the shadow map but not the far shade. Up to 1: how far the object's own shadow has faded, as
// there is nothing left for it to take. From kAllShadow on: the whole object lies in shadow, and what is above it is the light left.
float g_ownShadowGone = 0.0f;
constexpr float kAllShadow = 2.0f, kDarkEnough = 0.0625f;
tune::Tunable gPaintShade("paintshade", 1); // 0: far shade takes only the sun's colour from paint with a cube map, not its gloss
SceGxmTexture g_shadeTexture;
bool g_shadeTextureReady = false; // for this frame
GpuBlock g_shadeFlat;             // a texture for the frames without a map: the shaders read one all the same

// Parameters of one program, resolved once. `generation` follows the name overrides.
struct Binding
{
    const SceGxmProgram* program = nullptr;
    uint32_t generation = 0;
    const SceGxmProgramParameter* vertexC = nullptr; // parameter "c"
    const SceGxmProgramParameter* vertexShadow = nullptr; // "fuelShadow" of a fast pair
    uint32_t vertexShadowFloats = 16;                      // 20 with FUEL_WIDE
    const SceGxmProgramParameter* vertexHead = nullptr;   // "fuelHead" of a night fast pair
    int32_t vertexHeadAt = -1;
    const SceGxmProgramParameter* vertexShade = nullptr; // "fuelShade"
    int32_t vertexShadeAt = -1, vertexShadeUnit = -1;    // PlainAt, texture unit of "fuelShadeMap"
    const SceGxmProgramParameter* vertexHaze = nullptr;  // "fuelHaze"
    int32_t vertexHazeAt = -1;
    const SceGxmProgramParameter* vertexGloss = nullptr; // "fuelGloss"
    uint32_t vertexFloats = 0;                       // float capacity of "c"
    int32_t vertexCAt = -1, vertexShadowAt = -1;     // PlainAt of both
    uint64_t vtxSlotMask = 0;                        // state slots with registers < (vertexFloats+3)/4
    const SceGxmProgramParameter* frag[kNameSlots] = {};
    uint32_t fragFloats[kNameSlots] = {};
    struct FragOp
    {
        const SceGxmProgramParameter* param;
        uint16_t vec4;
        uint16_t floats;
        uint8_t fieldIdx;
        int32_t at; // PlainAt
    };
    FragOp activeFrag[kNameSlots];
    uint32_t activeFragCount = 0;
    // Translated game shaders: parameters found in the name table (HLSL names such as "gMaterial.Diffuse").
    struct GameBind
    {
        const SceGxmProgramParameter* param;
        const GameUniform* entry;
        uint16_t comps, array, copyFloats;
        int8_t fieldIdx;
        int32_t at; // PlainAt
    };
    GameBind game[kMaxGameBinds];
    uint32_t gameCount = 0;
    uint64_t fragFieldMask = 0;       // fields of kFragmentFields (+ alpha test, colour correction) this program reads
    uint64_t fragExtrasFieldMask = 0; // subset of fragFieldMask that reads FragmentExtras
    uint64_t fragSlotMask = 0;        // state slots feeding fragFieldMask
    bool fragReadsAlphaTest = false;
    bool fragReadsExtras = false;
    // Per-program CPU staging copy of the fragment default uniform buffer: only dirty uniforms are re-packed via
    // sceGxmSetUniformDataF, then the staging buffer is memcpy'd into the reserved GXM ring buffer.
    uint8_t* staging = nullptr;
    uint32_t stagingBytes = 0;
    bool stagingValid = false;
    uint32_t stagingSlotGen[kStateSlotCount] = {};
    uint32_t stagingExtrasGen = 0;
    uint32_t stagingAlphaFlags = 0xFFFFFFFFu;
    uint32_t stagingLodCount = 0;
    LodBiasUniform stagingLod[kMaxLodBiasCache] = {};
};

// Chunked byte arena for per-frame state-block snapshots (stable pointers for the frame; chunks reused across frames).
struct SnapArena
{
    static constexpr uint32_t kChunkBytes = 64u * 1024u;
    uint8_t** chunks = nullptr;
    uint32_t chunkCount = 0, chunkCap = 0;
    uint32_t curChunk = 0, curOffset = 0;

    uint8_t* Alloc(uint32_t bytes)
    {
        const uint32_t sz = (bytes + 15u) & ~15u;
        if (sz > kChunkBytes)
            return nullptr;
        if (curChunk < chunkCount && curOffset + sz > kChunkBytes)
        {
            ++curChunk;
            curOffset = 0;
        }
        if (curChunk == chunkCount)
        {
            if (chunkCount == chunkCap)
            {
                const uint32_t cap = chunkCap ? chunkCap * 2u : 8u;
                uint8_t** nb = static_cast<uint8_t**>(realloc(chunks, cap * sizeof(uint8_t*)));
                if (!nb)
                    return nullptr;
                chunks = nb;
                chunkCap = cap;
            }
            uint8_t* mem = static_cast<uint8_t*>(malloc(kChunkBytes));
            if (!mem)
                return nullptr;
            chunks[chunkCount++] = mem;
        }
        uint8_t* out = chunks[curChunk] + curOffset;
        curOffset += sz;
        return out;
    }

    void Reset()
    {
        curChunk = 0;
        curOffset = 0;
    }

    void Term()
    {
        for (uint32_t i = 0; i < chunkCount; ++i)
            free(chunks[i]);
        free(chunks);
        chunks = nullptr;
        chunkCount = chunkCap = curChunk = curOffset = 0;
    }
};

constexpr uint64_t kSnapSlotsMask = ((1ull << kStateSlotCount) - 1ull) & ~(1ull << 31);

struct UniformState
{
    uniform::StateBlockSet blocks;
    uniform::RegisterFile regs;
    uniform::ClipFixup clip;
    uniform::FragmentExtras extras;
    float fragBlock[uniform::kFragmentBlockVec4 * 4];
    const char* nameOverride[kNameSlots] = {};
    uint32_t generation = 1;
    Binding cache[kBindingCacheSets][kBindingCacheWays];
    uint8_t nextVictim[kBindingCacheSets] = {};
    const void* currentMaterial = nullptr;

    // Per-slot generation + snapshot dedup cache for queued 3D items.
    uint32_t slotGen[kStateSlotCount] = {};
    uint32_t extrasGen = 1;
    uint32_t view2dGen = 1;
    uint32_t view2dCachedGen = 0;
    View2D view2dCached;
    uint8_t* snapCachedPtr[kStateSlotCount] = {};
    uint32_t snapCachedGen[kStateSlotCount] = {};
    uint32_t snapItemPtrs[kStateSlotCount] = {};
    uint64_t snapDirtyMask = kSnapSlotsMask;
    SnapArena snapArena;
    // Default uniform buffer reuse cache (valid only within one ItemStateRun).
    uint32_t lastVtxRun = 0;
    const SceGxmProgram* lastVtxProg = nullptr;
    const void* lastVtxBuf = nullptr;
    uniform::ClipFixup lastVtxClip;
    uint64_t lastVtxValidMask = 0;
    bool lastVtxFarSlice = false;
    float lastVtxOwnShadowGone = 0.0f;
    const float* lastVtxHaze = nullptr;
    float clipRows[16] = {};
    bool clipRowsValid = false;
    uint32_t clipRowsSlot3Gen = 0;
    uniform::ClipFixup clipRowsFor;
    uint32_t lastFragRun = 0;
    const SceGxmProgram* lastFragProg = nullptr;
    const void* lastFragBuf = nullptr;
    uint32_t lastFragAlphaFlags = 0;
    uint32_t lastFragExtrasGen = 0;
    uint32_t lastFragSlotGen[kStateSlotCount] = {};
    uint32_t lastFragLodCount = 0;
    LodBiasUniform lastFragLod[kMaxLodBiasCache] = {};
    // Engine data hooks (gxm_engine.h).
    EngineHandleResolver resolver = nullptr;
    const EngineMaterial* defaultMaterial = nullptr;
    EngineBitmap* defaultBitmap = nullptr;
    const EngineMaterial* fontMaterial = nullptr;
    const FontGlyph* fontGlyphs = nullptr;
    EngineBitmap* lightTexture[3] = {};
    bool useLightFlags = false; // renderer +0xD3C != 0
    bool warnedNoDefaultMaterial = false;
    bool ready = false;
};

UniformState g_u; // one renderer, one device: the state is a file-level singleton

struct SavedItemState
{
    uniform::StateBlockSet blocks;
    const void* currentMaterial = nullptr;
    EngineBitmap* lightTexture[3] = {};
};
SavedItemState g_savedItemState;

UniformState& U()
{
    if (!g_u.ready)
    {
        g_u.ready = true;
        // Slot 7 vec4 0 holds g1 / g2 as they are when the defaults are built (0.02 and 0), written once as in the original.
        g_u.blocks.InitDefaults(uniform::kDefaultGlobalG1, uniform::kDefaultGlobalG2);
        for (int s = 0; s < kStateSlotCount; ++s)
            g_u.slotGen[s] = 1;
    }
    return g_u;
}

void BumpSlotGen(UniformState& u, uint32_t slot)
{
    if (slot < kStateSlotCount)
    {
        if (++u.slotGen[slot] == 0)
            u.slotGen[slot] = 1;
        u.snapDirtyMask |= 1ull << slot;
        if (slot == 0u || slot == 3u)
        {
            if (++u.view2dGen == 0)
                u.view2dGen = 1;
        }
    }
}

void BumpExtrasGen(UniformState& u)
{
    if (++u.extrasGen == 0)
        u.extrasGen = 1;
}

void InvalidateUniformCache(UniformState& u)
{
    u.lastVtxRun = 0;
    u.lastVtxProg = nullptr;
    u.lastVtxBuf = nullptr;
    u.lastFragRun = 0;
    u.lastFragProg = nullptr;
    u.lastFragBuf = nullptr;
}

uint8_t* AcquireSlot(UniformState& u, uint32_t slot)
{
    load_turn::Require("render state");
    uint8_t* b = u.blocks.Acquire(slot);
    if (b)
        BumpSlotGen(u, slot);
    return b;
}

const char* NameOf(const UniformState& u, int slot)
{
    if (u.nameOverride[slot]) return u.nameOverride[slot];
    if (slot < kFragmentFieldCount) return kFragmentFields[slot].name;
    return slot == kFragmentFieldCount ? "gAlphaTest" : "gColorCorrection";
}

uint32_t FloatCapacity(const SceGxmProgramParameter* p)
{
    return sceGxmProgramParameterGetComponentCount(p) * sceGxmProgramParameterGetArraySize(p);
}

// First float of a parameter in the default uniform buffer when its values lie there as given: floats, without gaps between the
// elements of an array. -1: only sceGxmSetUniformDataF knows how to pack it.
int32_t PlainAt(const SceGxmProgram* prog, const SceGxmProgramParameter* p)
{
    if (!p || sceGxmProgramParameterGetType(p) != SCE_GXM_PARAMETER_TYPE_F32 ||
        (sceGxmProgramParameterGetComponentCount(p) != 4u && sceGxmProgramParameterGetArraySize(p) != 1u))
        return -1;
    const uint32_t at = sceGxmProgramParameterGetResourceIndex(p);
    return (at + FloatCapacity(p)) * 4u <= sceGxmProgramGetDefaultUniformBufferSize(prog) ? static_cast<int32_t>(at) : -1;
}

// As sceGxmSetUniformDataF, but one copy where it can be.
inline bool SetFloats(void* buffer, const SceGxmProgramParameter* p, int32_t at, uint32_t first, uint32_t floats, const float* from)
{
    if (at < 0)
        return sceGxmSetUniformDataF(buffer, p, first, floats, from) == 0;
    memcpy(static_cast<float*>(buffer) + at + first, from, floats * sizeof(float));
    return true;
}

const SceGxmProgramParameter* FindUniform(const SceGxmProgram* prog, const char* name)
{
    const SceGxmProgramParameter* p = sceGxmProgramFindParameterByName(prog, name);
    if (!p || sceGxmProgramParameterGetCategory(p) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM) return nullptr;
    return p;
}

Binding& BindingFor(UniformState& u, const SceGxmProgram* prog, bool vertex)
{
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(prog));
    const uint32_t set = ((address >> 4) ^ (address >> 9) ^ (address >> 14)) % kBindingCacheSets;
    for (Binding& b : u.cache[set])
        if (b.program == prog && b.generation == u.generation) return b;
    Binding& b = u.cache[set][u.nextVictim[set]];
    u.nextVictim[set] = static_cast<uint8_t>((u.nextVictim[set] + 1u) % kBindingCacheWays);
    free(b.staging);
    b = Binding();
    b.program = prog;
    b.generation = u.generation;
    if (vertex)
    {
        b.vertexC = FindUniform(prog, "c");
        b.vertexShadow = FindUniform(prog, "fuelShadow");
        b.vertexShadowFloats = b.vertexShadow && sceGxmProgramParameterGetArraySize(b.vertexShadow) == 5u ? 20u : 16u;
        b.vertexHead = FindUniform(prog, "fuelHead");
        b.vertexHeadAt = PlainAt(prog, b.vertexHead);
        b.vertexShade = FindUniform(prog, "fuelShade");
        b.vertexShadeAt = PlainAt(prog, b.vertexShade);
        b.vertexHaze = FindUniform(prog, "fuelHaze");
        b.vertexHazeAt = PlainAt(prog, b.vertexHaze);
        b.vertexGloss = FindUniform(prog, "fuelGloss");
        if (const SceGxmProgramParameter* map = sceGxmProgramFindParameterByName(prog, "fuelShadeMap"))
            b.vertexShadeUnit = static_cast<int32_t>(sceGxmProgramParameterGetResourceIndex(map));
        b.vertexFloats = b.vertexC ? FloatCapacity(b.vertexC) : 0;
        b.vertexCAt = PlainAt(prog, b.vertexC);
        b.vertexShadowAt = PlainAt(prog, b.vertexShadow);
        const uint32_t nRegs = (b.vertexFloats + 3u) >> 2;
        uint64_t vmask = 0;
        for (int s = 0; s < kStateSlotCount; ++s)
            if (SlotHasRegisters(s) && static_cast<uint32_t>(kVertexSlots[s].first) < nRegs)
                vmask |= 1ull << s;
        b.vtxSlotMask = vmask;
    }
    else
    {
        for (int i = 0; i < kNameSlots; ++i)
        {
            b.frag[i] = FindUniform(prog, NameOf(u, i));
            b.fragFloats[i] = b.frag[i] ? FloatCapacity(b.frag[i]) : 0;
            if (!b.frag[i])
                continue;
            const uint32_t off = i < kFragmentFieldCount
                                     ? static_cast<uint32_t>(kFragmentFieldOffsets.at[i])
                                     : static_cast<uint32_t>(i == kFragmentFieldCount ? uniform::kAlphaTestVec4Index
                                                                                      : uniform::kColorCorrectionVec4Index);
            const uint32_t vec4 = i < kFragmentFieldCount ? static_cast<uint32_t>(FragmentFieldVec4(i)) : 1u;
            uint32_t n = vec4 * 4u;
            if (b.fragFloats[i] < n)
                n = b.fragFloats[i];
            b.activeFrag[b.activeFragCount++] = {b.frag[i], static_cast<uint16_t>(off), static_cast<uint16_t>(n),
                                                 static_cast<uint8_t>(i), PlainAt(prog, b.frag[i])};
            b.fragFieldMask |= 1ull << i;
            if (i < kFragmentFieldCount)
                b.fragSlotMask |= uniform::FragmentFieldSlotMask(i);
            else if (i == kFragmentFieldCount)
                b.fragReadsAlphaTest = true;
            if (uniform::FragmentFieldReadsExtras(i))
            {
                b.fragReadsExtras = true;
                b.fragExtrasFieldMask |= 1ull << i;
            }
        }
        // Every uniform the game name table knows (translated programs name struct members separately).
        const uint32_t pc = sceGxmProgramGetParameterCount(prog);
        for (uint32_t k = 0; k < pc && b.gameCount < kMaxGameBinds; ++k)
        {
            const SceGxmProgramParameter* q = sceGxmProgramGetParameter(prog, k);
            if (sceGxmProgramParameterGetCategory(q) != SCE_GXM_PARAMETER_CATEGORY_UNIFORM) continue;
            const char* nm = sceGxmProgramParameterGetName(q);
            const GameUniform* g = nm ? FindGameUniform(nm) : nullptr;
            if (!g || g->vec4 < 0) continue;
            const uint16_t comps = static_cast<uint16_t>(sceGxmProgramParameterGetComponentCount(q));
            const uint16_t arr = static_cast<uint16_t>(sceGxmProgramParameterGetArraySize(q));
            const uint32_t total = static_cast<uint32_t>(comps) * static_cast<uint32_t>(arr);
            const uint32_t cap = 4u * static_cast<uint32_t>(g->vec4Count);
            const uint16_t copyFloats = static_cast<uint16_t>(total < cap ? total : cap);
            const int fi = uniform::FragmentFieldIndexForVec4(g->vec4);
            b.game[b.gameCount++] = {q, g, comps, arr, copyFloats, static_cast<int8_t>(fi), PlainAt(prog, q)};
            if (fi >= 0)
            {
                b.fragFieldMask |= 1ull << fi;
                b.fragSlotMask |= uniform::FragmentFieldSlotMask(fi);
                if (uniform::FragmentFieldReadsExtras(fi))
                {
                    b.fragReadsExtras = true;
                    b.fragExtrasFieldMask |= 1ull << fi;
                }
            }
        }
        const uint32_t fBytes = sceGxmProgramGetDefaultUniformBufferSize(prog);
        if (fBytes > 0u)
        {
            b.staging = static_cast<uint8_t*>(calloc(1u, fBytes));
            if (b.staging)
                b.stagingBytes = fBytes;
        }
    }
    return b;
}

} // namespace

void SetClipFixup(bool flipY, bool zMinusWToW)
{
    UniformState& u = U();
    u.clip.flipY = flipY;
    u.clip.z = zMinusWToW ? uniform::ZClip::MinusWToW : uniform::ZClip::ZeroToW;
    u.clipRowsValid = false;
    if (++u.view2dGen == 0)
        u.view2dGen = 1;
    BumpExtrasGen(u);
}

bool ClipYFlipped() { return U().clip.flipY; }

float ClipZForDepth(float depth) { return U().clip.z == uniform::ZClip::MinusWToW ? 2.0f * depth - 1.0f : depth; }

// The one place that ties the viewport z mapping to the clip fix-up. The D3D viewport maps NDC z (0 .. 1 after the divide)
// to [minZ, maxZ]. Under z' = 2z - w the NDC z that reaches the viewport transform is in [-1, 1], so the mapping is
// offset = (minZ + maxZ) / 2, scale = (maxZ - minZ) / 2: minZ = 0, maxZ = 1 gives 0.5 / 0.5, the context default. Without
// the fix-up it is offset = minZ, scale = maxZ - minZ. A fixed 0 / 1 under the fix-up clamps every depth below 0.5.
void ViewportDepthTransform(float minZ, float maxZ, float* zOffset, float* zScale)
{
    if (U().clip.z == uniform::ZClip::MinusWToW)
    {
        *zOffset = 0.5f * (minZ + maxZ);
        *zScale = 0.5f * (maxZ - minZ);
    }
    else
    {
        *zOffset = minZ;
        *zScale = maxZ - minZ;
    }
}

void SetFragmentUniformName(int slot, const char* name)
{
    if (slot < 0 || slot >= kNameSlots) return;
    UniformState& u = U();
    u.nameOverride[slot] = name;
    ++u.generation; // cached bindings are stale
    InvalidateUniformCache(u);
}

void SetUniformGlobals(float g1, float g2)
{
    UniformState& u = U();
    u.extras.globalPair[0] = g1;
    u.extras.globalPair[1] = g2;
    BumpExtrasGen(u);
}

void SetVertexShadow(const float rows[5][4]) { memcpy(g_vertexShadow[0], rows, sizeof(g_vertexShadow[0])); }
void SetVertexFarShadow(const float rows[4][4]) { memcpy(g_vertexShadow[1], rows, 16u * sizeof(float)); }
void UseFarShadowSlice(bool on) { g_farSlice = on; }

void SetObjectHaze(const float* rows) { g_objectHaze = rows; }
void SetVertexHeadlights(const float rows[8][4]) { memcpy(g_vertexHead, rows, sizeof(g_vertexHead)); }

namespace
{
bool InitShadeTexture(const void* texels, uint32_t width, uint32_t height)
{
    if (sceGxmTextureInitLinear(&g_shadeTexture, texels, SCE_GXM_TEXTURE_FORMAT_F16F16_GR, width, height, 0) != 0)
        return false;
    sceGxmTextureSetMinFilter(&g_shadeTexture, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetMagFilter(&g_shadeTexture, SCE_GXM_TEXTURE_FILTER_LINEAR);
    sceGxmTextureSetUAddrMode(&g_shadeTexture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    sceGxmTextureSetVAddrMode(&g_shadeTexture, SCE_GXM_TEXTURE_ADDR_CLAMP);
    return true;
}

bool BindShadeTexture(SceGxmContext* ctx, uint32_t unit)
{
    if (!g_shadeTextureReady)
    {
        constexpr uint32_t kSide = 8u;
        if (!g_shadeFlat.base)
        {
            if (!GpuBlockAlloc(g_shadeFlat, FUELGX_MEM_LPDDR, kSide * kSide * 2u, 16u, SCE_GXM_MEMORY_ATTRIB_READ))
                return false;
            memset(g_shadeFlat.base, 0, kSide * kSide * 2u * kShadeTexChannels);
        }
        if (!InitShadeTexture(g_shadeFlat.base, kSide, kSide))
            return false;
        g_shadeTextureReady = true;
    }
    return sceGxmSetVertexTexture(ctx, unit, &g_shadeTexture) == 0;
}
} // namespace

void SetFarShade(const FarShade* shade, const void* texels, const float (*vertex)[4])
{
    g_shadeTextureReady = shade && texels && InitShadeTexture(texels, kShadeTexWidth, kShadeTexHeight);
    g_farShade = g_shadeTextureReady ? shade : nullptr;
    if (g_farShade)
        memcpy(g_vertexShade, vertex, sizeof(g_vertexShade));
    else
    {
        float none[kShadeRows][4];
        FarShade::NoShade(none);
        memcpy(g_vertexShade, none, sizeof(g_vertexShade));
    }
}

const FarShade* CurrentFarShade() { return g_farShade; }

bool PrepareSunShare(const SceGxmProgram* vertexProgram, bool mainScene)
{
    UniformState& u = U();
    float share = 1.0f, lit = 1.0f;
    const uint8_t *view = u.blocks.Block(2), *object = u.blocks.Block(12);
    if (mainScene && g_farShade && view && object && vertexProgram && !BindingFor(u, vertexProgram, true).vertexShade)
    {
        // WriteObject: the place of the object is counted from the camera. What is in world coordinates has no place of its own.
        float at[3], eye[3];
        for (int i = 0; i < 3; ++i)
        {
            memcpy(&at[i], object + 0x1C + 16 * i, 4u);
            memcpy(&eye[i], view + 0x50 + 4 * i, 4u);
        }
        const Vec3f place = {at[0] + eye[0], at[1] + eye[1], at[2] + eye[2]};
        if (fabsf(place.x) + fabsf(place.y) + fabsf(place.z) > 1.0f)
            lit = g_farShade->Lit(place, sqrtf(at[0] * at[0] + at[1] * at[1] + at[2] * at[2]));
        lit = floorf(lit * 64.0f + 0.5f) * (1.0f / 64.0f); // few steps: objects side by side share their constants
        share = 0.1f + 0.9f * lit;
    }
    // In full shade the pixel half does what the original's does, told by constants that every point of the object is in shadow.
    // At the edge, and for programs without a shadow map, the colours of sun and gloss are dimmed instead.
    float gloss = 1.0f;
    g_ownShadowGone = 0.0f;
    if (share < 1.0f && gPaintShade.get() > 0)
    {
        const Binding& b = BindingFor(u, vertexProgram, true);
        if (lit <= kDarkEnough && b.vertexShadow)
        {
            g_ownShadowGone = kAllShadow + lit;
            share = 1.0f;
        }
        else
        {
            g_ownShadowGone = 1.0f - lit;
            gloss = uniform::GlossInShade(lit);
        }
    }
    if (share != u.extras.sunShare || gloss != u.extras.glossShare)
    {
        u.extras.sunShare = share;
        u.extras.glossShare = gloss;
        BumpExtrasGen(u);
    }
    return g_ownShadowGone >= kAllShadow;
}

void SetShadowSliceDistances(const float distances[4])
{
    UniformState& u = U();
    memcpy(u.extras.shadowSliceDist, distances, sizeof(u.extras.shadowSliceDist));
    BumpExtrasGen(u);
}

void SetViewportDerivedConstants(float a, float b, float c, float d, float e)
{
    UniformState& u = U();
    uniform::ViewportDerivedConstants(a, b, c, d, e, u.extras.rendererConst[1], u.extras.rendererConst[2]);
    BumpExtrasGen(u);
}

void SetSampleOffsetWeight(const float taps16x4[16][4])
{
    UniformState& u = U();
    if (!taps16x4)
        memset(u.extras.rendererBlock, 0, sizeof(u.extras.rendererBlock));
    else
        memcpy(u.extras.rendererBlock, taps16x4, sizeof(u.extras.rendererBlock));
    BumpExtrasGen(u);
}

void SetSampleOffsetWeightFlat(const float* floats64)
{
    UniformState& u = U();
    if (!floats64)
        memset(u.extras.rendererBlock, 0, sizeof(u.extras.rendererBlock));
    else
        memcpy(u.extras.rendererBlock, floats64, sizeof(u.extras.rendererBlock));
    BumpExtrasGen(u);
}

void GetSampleOffsetWeight(float out16x4[16][4])
{
    if (!out16x4)
        return;
    const UniformState& u = U();
    memcpy(out16x4, u.extras.rendererBlock, sizeof(u.extras.rendererBlock));
}

void SetPostFxGaussianKernel(float scale, float dirX, float dirY, int tapCount)
{
    UniformState& u = U();
    uniform::BuildGaussianSampleBlock(u.extras.rendererBlock, scale, dirX, dirY, tapCount);
    BumpExtrasGen(u);
}

void SetPostFxDownsampleKernel(uint32_t srcWidth, uint32_t srcHeight)
{
    UniformState& u = U();
    uniform::BuildTexelSizeSampleBlock(u.extras.rendererBlock, srcWidth, srcHeight);
    BumpExtrasGen(u);
}

void SetPostFxMotionBlurKernel(float decay)
{
    UniformState& u = U();
    uniform::BuildMotionBlurSampleBlock(u.extras.rendererBlock, decay);
    BumpExtrasGen(u);
}

void SetLightFlagMode(bool useLightFlags) { U().useLightFlags = useLightFlags; }

} // namespace gxm

void SetEngineHandleResolver(EngineHandleResolver resolver) { gxm::U().resolver = resolver; }
void SetDefaultMaterial(const EngineMaterial* material) { gxm::U().defaultMaterial = material; }
void SetDefaultBitmap(EngineBitmap* bitmap) { gxm::U().defaultBitmap = bitmap; }
void SetFont(const EngineMaterial* fontMaterial, const FontGlyph* glyphs256)
{
    gxm::U().fontMaterial = fontMaterial;
    gxm::U().fontGlyphs = glyphs256;
}

namespace gxm
{

const void* ResolveEngineHandle(uint32_t handle)
{
    if (handle == 0u)
        return nullptr;
    if (const void* internal = ResolveInternalTargetHandle(handle))
        return internal;
    const UniformState& u = U();
    return u.resolver ? u.resolver(handle) : nullptr;
}

namespace
{
struct HandleCacheEntry
{
    uint32_t handle = 0;
    const void* record = nullptr;
};
constexpr uint32_t kHandleCacheSize = 1024u; // direct mapped
HandleCacheEntry g_handleCache[kHandleCacheSize];
} // namespace

void ResetHandleCache() { memset(static_cast<void*>(g_handleCache), 0, sizeof(g_handleCache)); }

const void* ResolveEngineHandleCached(uint32_t handle)
{
    if (handle == 0u)
        return nullptr;
    HandleCacheEntry& e = g_handleCache[(handle ^ (handle >> 16)) & (kHandleCacheSize - 1u)];
    if (e.handle != handle)
    {
        e.record = ResolveEngineHandle(handle);
        e.handle = handle;
    }
    return e.record;
}

const EngineMaterial* DefaultMaterial() { return U().defaultMaterial; }
EngineBitmap* DefaultBitmap() { return U().defaultBitmap; }
const EngineMaterial* FontMaterial() { return U().fontMaterial; }
const FontGlyph* FontGlyphs() { return U().fontGlyphs; }
EngineBitmap* LightTextureBitmap(int i) { return (i >= 0 && i < 3) ? U().lightTexture[i] : nullptr; }
const uint8_t* CurrentMaterialRecord() { return static_cast<const uint8_t*>(U().currentMaterial); }

uint32_t View2DGeneration() { return U().view2dGen; }

// No-camera projection of SetupViewport (W5.cpp:244-250): used until SetProjectionMatrix has been called.
View2D GetView2D()
{
    UniformState& u = U();
    if (u.view2dCachedGen == u.view2dGen)
        return u.view2dCached;
    View2D v;
    v.centre[0] = (float)FUELGX_SCREEN_W * 0.5f;
    v.centre[1] = (float)FUELGX_SCREEN_H * 0.5f;
    v.half[0] = (float)FUELGX_SCREEN_W * 0.5f;
    v.half[1] = -(float)FUELGX_SCREEN_H * 0.5f;
    if (const uint8_t* b0 = u.blocks.Block(0))
    {
        memcpy(&v.half[0], b0 + 0x10, 4);
        memcpy(&v.half[1], b0 + 0x14, 4);
        memcpy(&v.centre[0], b0 + 0x20, 4);
        memcpy(&v.centre[1], b0 + 0x24, 4);
    }
    v.p11 = v.p22 = v.p34 = 1.0f;
    v.p33 = 1.00049019f;
    v.p43 = -0.0490240231f;
    v.hasProjection = false;
    if (const float* d = u.blocks.Data(3))
    {
        v.p11 = d[0];
        v.p22 = d[5];
        v.p34 = d[14];
        v.p33 = d[10];
        v.p43 = d[11];
        v.hasProjection = true;
    }
    v.flipY = u.clip.flipY;
    v.zMinusWToW = u.clip.z == uniform::ZClip::MinusWToW;
    u.view2dCached = v;
    u.view2dCachedGen = u.view2dGen;
    return v;
}

namespace
{
UniformRingStats g_ring;
uint32_t g_ringVtx = 0, g_ringFrag = 0, g_ringDraws = 0;
} // namespace

const UniformRingStats& GetUniformRingStats() { return g_ring; }

void UniformRingEndFrame()
{
    if (g_ringVtx > g_ring.peakVertexBytes)
        g_ring.peakVertexBytes = g_ringVtx;
    if (g_ringFrag > g_ring.peakFragmentBytes)
        g_ring.peakFragmentBytes = g_ringFrag;
    if (g_ringDraws > g_ring.peakDraws)
        g_ring.peakDraws = g_ringDraws;
    if (!g_ring.overBudget && (g_ringVtx > FUELGX_VERTEX_RING_BYTES / FUELGX_DISPLAY_BUFFERS ||
                               g_ringFrag > FUELGX_FRAGMENT_RING_BYTES / FUELGX_DISPLAY_BUFFERS))
    {
        g_ring.overBudget = true;
        FUELGX_LOG("WARN uniform ring: %u draws used %u vertex + %u fragment bytes in one frame, above 1/%d of the "
                   "%u / %u byte context rings: draws still in flight can be overwritten\n",
                   (unsigned)g_ringDraws, (unsigned)g_ringVtx, (unsigned)g_ringFrag, FUELGX_DISPLAY_BUFFERS,
                   (unsigned)FUELGX_VERTEX_RING_BYTES, (unsigned)FUELGX_FRAGMENT_RING_BYTES);
    }
    g_ringVtx = g_ringFrag = g_ringDraws = 0;
}

bool UploadUniformsForDraw(SceGxmContext* ctx, const SceGxmProgram* vertexProgram, const SceGxmProgram* fragmentProgram,
                           uint32_t packedFlags, const LodBiasUniform* lodBias, uint32_t lodBiasCount, uint64_t registerBlocks)
{
    UniformState& u = U();
    u.blocks.Flush(u.regs); // state blocks -> shadow registers (only dirty slots, only changed registers go dirty)
    perf::MarkFine(perf::kSecFlushBlocks);
    bool ok = true;
    ++g_ringDraws;

    const bool fast = g_fastUniforms.get() != 0;
    const uint32_t run = ItemStateRunSerial();
    if (!fast)
        InvalidateUniformCache(u);

    // Vertex: one parameter "c" (float4 c[N]); D3D register r is at float offset 4*r.
    const uint32_t vBytes = vertexProgram ? sceGxmProgramGetDefaultUniformBufferSize(vertexProgram) : 0u;
    if (vBytes != 0u)
    {
        Binding& b = BindingFor(u, vertexProgram, true);
        const uint32_t n = b.vertexFloats < kVertexRegisterCount * 4u ? b.vertexFloats : kVertexRegisterCount * 4u;
        const uint32_t nRegs = (n + 3u) >> 2;
        const bool masked = fast && registerBlocks != uniform::kAllRegisterBlocks && b.vertexCAt >= 0 && g_regMask.get() != 0;
        const uint64_t valid = u.blocks.ValidMask();
        const uint64_t relevantValid = valid & b.vtxSlotMask;
        const bool reuseVtx = fast && run != 0u && u.lastVtxRun == run && u.lastVtxProg == vertexProgram &&
                              u.lastVtxBuf != nullptr && u.lastVtxClip.flipY == u.clip.flipY &&
                              u.lastVtxClip.z == u.clip.z && u.lastVtxValidMask == relevantValid && u.lastVtxFarSlice == g_farSlice && u.lastVtxOwnShadowGone == g_ownShadowGone &&
                              (!b.vertexHaze || u.lastVtxHaze == g_objectHaze) &&
                              !(masked ? u.regs.AnyDirty(registerBlocks) : u.regs.AnyDirty(0, static_cast<int>(nRegs)));
        if (reuseVtx)
        {
            ok &= sceGxmSetVertexDefaultUniformBuffer(ctx, u.lastVtxBuf) == 0;
            perf::Count(perf::kCntVertexReused);
        }
        else
        {
            void* buf = nullptr;
            if (sceGxmReserveVertexDefaultUniformBuffer(ctx, &buf) != 0 || !buf)
            {
                ok = false;
                u.lastVtxBuf = nullptr;
            }
            else
            {
                perf::MarkFine(perf::kSecVertexReserve);
                g_ringVtx += vBytes;
                perf::Count(perf::kCntVertexBuffers);
                if (b.vertexShadow)
                {
                    // Row 2: depth in the map; row 3: how the shadow fades out with the distance (mesh_vp.inc)
                    float rows[20];
                    memcpy(rows, g_vertexShadow[g_farSlice], sizeof(rows));
                    if (g_ownShadowGone >= kAllShadow)
                    {
                        rows[8] = rows[9] = rows[10] = rows[12] = 0.0f;
                        rows[11] = -1.0f; // before every depth of the map
                        rows[16] = rows[17] = rows[18] = 0.0f; // row 4, blurred map: a metre below what covers it
                        rows[19] = -1.1f;
                        rows[13] = g_ownShadowGone - kAllShadow;
                    }
                    else
                        rows[13] += g_ownShadowGone;
                    ok &= SetFloats(buf, b.vertexShadow, b.vertexShadowAt, 0, b.vertexShadowFloats, rows);
                }
                if (b.vertexHead)
                    ok &= SetFloats(buf, b.vertexHead, b.vertexHeadAt, 0, 32u, g_vertexHead);
                if (b.vertexGloss)
                {
                    const float shown = GroundGloss();
                    ok &= SetFloats(buf, b.vertexGloss, -1, 0, 1u, &shown);
                }
                if (b.vertexShade)
                    ok &= SetFloats(buf, b.vertexShade, b.vertexShadeAt, 0, kShadeRows * 4u, g_vertexShade);
                if (b.vertexHaze && g_objectHaze)
                    ok &= SetFloats(buf, b.vertexHaze, b.vertexHazeAt, 0, 24u, g_objectHaze);
                if (b.vertexShadeUnit >= 0)
                    ok &= BindShadeTexture(ctx, static_cast<uint32_t>(b.vertexShadeUnit));
                if (b.vertexC)
                {
                    if (fast)
                    {
                        constexpr uint64_t kOmniMask = (1ull << 23) | (1ull << 24) | (1ull << 25);
                        uint32_t writtenFloats = 0u;
                        if (masked)
                        {
                            if (g_regMask.get() == 2)
                                for (uint32_t i = 0; i < n; ++i)
                                    static_cast<float*>(buf)[b.vertexCAt + static_cast<int32_t>(i)] = 1.0e30f;
                            writtenFloats = uniform::CopyRegisterBlocks(static_cast<float*>(buf) + b.vertexCAt, u.regs.Data(), n, registerBlocks);
                        }
                        else if (nRegs > 108u && (valid & kOmniMask) == 0ull)
                        {
                            // Non-omni shader reading registers above c107: skip the c72..c107 omni gap, but upload
                            // the full upper span up to n so no register referenced by the program is left uninitialised
                            // in the ring buffer.
                            ok &= SetFloats(buf, b.vertexC, b.vertexCAt, 0, 72u * 4u, u.regs.Data());
                            writtenFloats += 72u * 4u;
                            const uint32_t hiFloats = n - 108u * 4u;
                            ok &= SetFloats(buf, b.vertexC, b.vertexCAt, 108u * 4u, hiFloats, u.regs.Data() + 108u * 4u);
                            writtenFloats += hiFloats;
                        }
                        else if (n)
                        {
                            ok &= SetFloats(buf, b.vertexC, b.vertexCAt, 0, n, u.regs.Data());
                            writtenFloats += n;
                        }
                        if (n >= 29u * 4u && (u.clip.flipY || u.clip.z != uniform::ZClip::ZeroToW))
                        {
                            if (!u.clipRowsValid || u.clipRowsSlot3Gen != u.slotGen[3] ||
                                u.clipRowsFor.flipY != u.clip.flipY || u.clipRowsFor.z != u.clip.z)
                            {
                                memcpy(u.clipRows, u.regs.Reg(25), sizeof(u.clipRows));
                                uniform::ApplyClipFixup(u.clipRows, u.clip);
                                u.clipRowsValid = true;
                                u.clipRowsSlot3Gen = u.slotGen[3];
                                u.clipRowsFor = u.clip;
                            }
                            ok &= SetFloats(buf, b.vertexC, b.vertexCAt, 25u * 4u, 4u * 4u, u.clipRows);
                        }
                        perf::Count(perf::kCntUniformBytes, writtenFloats * 4u);
                        u.regs.ClearDirty();
                        u.lastVtxRun = run;
                        u.lastVtxProg = vertexProgram;
                        u.lastVtxBuf = run != 0u ? buf : nullptr;
                        u.lastVtxClip = u.clip;
                        u.lastVtxValidMask = relevantValid;
                        u.lastVtxFarSlice = g_farSlice;
                        u.lastVtxOwnShadowGone = g_ownShadowGone;
                        u.lastVtxHaze = g_objectHaze;
                    }
                    else
                    {
                        perf::Count(perf::kCntUniformBytes, vBytes);
                        ok &= sceGxmSetUniformDataF(buf, b.vertexC, 0, n, u.regs.Data()) == 0;
                        if (n >= 29 * 4 && (u.clip.flipY || u.clip.z != uniform::ZClip::ZeroToW))
                        {
                            float clipRows[4 * 4]; // c25..c28
                            memcpy(clipRows, u.regs.Reg(25), sizeof(clipRows));
                            uniform::ApplyClipFixup(clipRows, u.clip);
                            ok &= sceGxmSetUniformDataF(buf, b.vertexC, 25 * 4, 4 * 4, clipRows) == 0;
                        }
                    }
                }
                else
                {
                    perf::Count(perf::kCntUniformBytes, vBytes);
                }
            }
        }
    }

    perf::MarkFine(perf::kSecVertexWrite);
    // Fragment: by parameter name (layout.h names or SetFragmentUniformName overrides); fields the program does not
    // declare are skipped.
    const uint32_t fBytes = fragmentProgram ? sceGxmProgramGetDefaultUniformBufferSize(fragmentProgram) : 0u;
    if (fBytes != 0u)
    {
        Binding& b = BindingFor(u, fragmentProgram, false);
        const uint32_t alphaFlags = packedFlags & kAlphaTestFlagMask;
        bool reuseFrag = false;
        if (fast && run != 0u && u.lastFragRun == run && u.lastFragProg == fragmentProgram &&
            u.lastFragBuf != nullptr && (!b.fragReadsAlphaTest || u.lastFragAlphaFlags == alphaFlags) &&
            (!b.fragReadsExtras || u.lastFragExtrasGen == u.extrasGen) &&
            lodBiasCount <= kMaxLodBiasCache && lodBiasCount == u.lastFragLodCount &&
            (lodBiasCount == 0u || memcmp(lodBias, u.lastFragLod, lodBiasCount * sizeof(LodBiasUniform)) == 0))
        {
            reuseFrag = true;
            uint64_t sm = b.fragSlotMask;
            while (sm)
            {
                const int s = __builtin_ctzll(sm);
                sm &= sm - 1ull;
                if (u.slotGen[s] != u.lastFragSlotGen[s])
                {
                    reuseFrag = false;
                    break;
                }
            }
        }
        if (reuseFrag)
        {
            ok &= sceGxmSetFragmentDefaultUniformBuffer(ctx, u.lastFragBuf) == 0;
            perf::Count(perf::kCntFragmentReused);
        }
        else
        {
            void* buf = nullptr;
            if (sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buf) != 0 || !buf)
            {
                ok = false;
                u.lastFragBuf = nullptr;
            }
            else
            {
                perf::MarkFine(perf::kSecPixelReserve);
                g_ringFrag += fBytes;
                perf::Count(perf::kCntFragmentBuffers);
                perf::Count(perf::kCntUniformBytes, fBytes);
                if (fast)
                {
                    if (b.staging && b.stagingBytes == fBytes)
                    {
                        uint64_t changedSlots = 0;
                        if (b.stagingValid)
                        {
                            uint64_t sm = b.fragSlotMask;
                            while (sm)
                            {
                                const int s = __builtin_ctzll(sm);
                                sm &= sm - 1ull;
                                if (b.stagingSlotGen[s] != u.slotGen[s])
                                    changedSlots |= 1ull << s;
                            }
                        }
                        const bool extrasChanged =
                            b.fragReadsExtras && (!b.stagingValid || b.stagingExtrasGen != u.extrasGen);
                        const bool alphaChanged =
                            b.fragReadsAlphaTest && (!b.stagingValid || b.stagingAlphaFlags != alphaFlags);
                        const bool lodChanged =
                            !b.stagingValid || lodBiasCount != b.stagingLodCount ||
                            (lodBiasCount > 0u &&
                             (lodBiasCount > kMaxLodBiasCache ||
                              memcmp(lodBias, b.stagingLod, lodBiasCount * sizeof(LodBiasUniform)) != 0));
                        uint64_t dirtyFieldMask = 0;
                        if (!b.stagingValid)
                        {
                            dirtyFieldMask = b.fragFieldMask;
                        }
                        else
                        {
                            if (changedSlots)
                            {
                                uint64_t fm = b.fragFieldMask & ((1ull << kFragmentFieldCount) - 1ull);
                                while (fm)
                                {
                                    const int fi = __builtin_ctzll(fm);
                                    fm &= fm - 1ull;
                                    if (uniform::FragmentFieldSlotMask(fi) & changedSlots)
                                        dirtyFieldMask |= 1ull << fi;
                                }
                            }
                            if (extrasChanged)
                                dirtyFieldMask |= b.fragExtrasFieldMask;
                            if (alphaChanged)
                                dirtyFieldMask |= 1ull << kFragmentFieldCount;
                        }
                        if (dirtyFieldMask)
                        {
                            if (alphaChanged)
                                u.extras.alphaTest = MakeAlphaTest(packedFlags);
                            if (extrasChanged)
                                u.extras.depthNdcSigned = u.clip.z == uniform::ZClip::MinusWToW;
                            uniform::GatherFragmentUniformsMasked(u.blocks, u.extras, u.fragBlock, dirtyFieldMask);
                            for (uint32_t i = 0; i < b.activeFragCount; ++i)
                            {
                                const Binding::FragOp& op = b.activeFrag[i];
                                if ((dirtyFieldMask >> op.fieldIdx) & 1ull)
                                    ok &= SetFloats(b.staging, op.param, op.at, 0, op.floats, u.fragBlock + 4u * op.vec4);
                            }
                            for (uint32_t k = 0; k < b.gameCount; ++k)
                            {
                                const Binding::GameBind& g = b.game[k];
                                if (g.fieldIdx >= 0 && !((dirtyFieldMask >> g.fieldIdx) & 1ull))
                                    continue;
                                if (g.entry->shape == GameUniformShape::Copy)
                                {
                                    if (g.copyFloats)
                                        ok &= SetFloats(b.staging, g.param, g.at, 0, g.copyFloats,
                                                        u.fragBlock + 4u * static_cast<uint32_t>(g.entry->vec4));
                                }
                                else
                                {
                                    float tmp[64 * 4];
                                    const uint32_t n = PackGameUniform(*g.entry, u.fragBlock, g.comps, g.array, tmp,
                                                                       sizeof(tmp) / sizeof(tmp[0]));
                                    if (n)
                                        ok &= SetFloats(b.staging, g.param, g.at, 0, n, tmp);
                                }
                            }
                        }
                        if (lodChanged)
                        {
                            for (uint32_t k = 0; k < lodBiasCount; ++k)
                                ok &= sceGxmSetUniformDataF(b.staging, lodBias[k].param, 0, 1, &lodBias[k].bias) == 0;
                        }
                        perf::MarkFine(perf::kSecPixelGather);
                        memcpy(buf, b.staging, fBytes);
                        perf::MarkFine(perf::kSecPixelWrite);
                        uint64_t updateSlots = b.stagingValid ? changedSlots : b.fragSlotMask;
                        b.stagingValid = true;
                        while (updateSlots)
                        {
                            const int s = __builtin_ctzll(updateSlots);
                            updateSlots &= updateSlots - 1ull;
                            b.stagingSlotGen[s] = u.slotGen[s];
                        }
                        b.stagingExtrasGen = u.extrasGen;
                        b.stagingAlphaFlags = alphaFlags;
                        b.stagingLodCount = lodBiasCount <= kMaxLodBiasCache ? lodBiasCount : 0xFFFFFFFFu;
                        if (lodBiasCount > 0u && lodBiasCount <= kMaxLodBiasCache)
                            memcpy(b.stagingLod, lodBias, lodBiasCount * sizeof(LodBiasUniform));
                    }
                    else
                    {
                        if (b.fragReadsAlphaTest)
                            u.extras.alphaTest = MakeAlphaTest(packedFlags);
                        if (b.fragReadsExtras)
                            u.extras.depthNdcSigned = u.clip.z == uniform::ZClip::MinusWToW;
                        uniform::GatherFragmentUniformsMasked(u.blocks, u.extras, u.fragBlock, b.fragFieldMask);
                        for (uint32_t i = 0; i < b.activeFragCount; ++i)
                        {
                            const Binding::FragOp& op = b.activeFrag[i];
                            ok &= sceGxmSetUniformDataF(buf, op.param, 0, op.floats, u.fragBlock + 4u * op.vec4) == 0;
                        }
                        for (uint32_t k = 0; k < b.gameCount; ++k)
                        {
                            const Binding::GameBind& g = b.game[k];
                            if (g.entry->shape == GameUniformShape::Copy)
                            {
                                if (g.copyFloats)
                                    ok &= sceGxmSetUniformDataF(buf, g.param, 0, g.copyFloats,
                                                                u.fragBlock + 4u * static_cast<uint32_t>(g.entry->vec4)) == 0;
                            }
                            else
                            {
                                float tmp[64 * 4];
                                const uint32_t n = PackGameUniform(*g.entry, u.fragBlock, g.comps, g.array, tmp,
                                                                   sizeof(tmp) / sizeof(tmp[0]));
                                if (n)
                                    ok &= sceGxmSetUniformDataF(buf, g.param, 0, n, tmp) == 0;
                            }
                        }
                        for (uint32_t k = 0; k < lodBiasCount; ++k)
                            ok &= sceGxmSetUniformDataF(buf, lodBias[k].param, 0, 1, &lodBias[k].bias) == 0;
                    }

                    u.lastFragRun = run;
                    u.lastFragProg = fragmentProgram;
                    u.lastFragBuf = (run != 0u && lodBiasCount <= kMaxLodBiasCache) ? buf : nullptr;
                    u.lastFragAlphaFlags = alphaFlags;
                    u.lastFragExtrasGen = u.extrasGen;
                    uint64_t sm = b.fragSlotMask;
                    while (sm)
                    {
                        const int s = __builtin_ctzll(sm);
                        sm &= sm - 1ull;
                        u.lastFragSlotGen[s] = u.slotGen[s];
                    }
                    u.lastFragLodCount = lodBiasCount <= kMaxLodBiasCache ? lodBiasCount : 0u;
                    if (u.lastFragLodCount)
                        memcpy(u.lastFragLod, lodBias, u.lastFragLodCount * sizeof(LodBiasUniform));
                }
                else
                {
                    u.extras.alphaTest = MakeAlphaTest(packedFlags);
                    u.extras.depthNdcSigned = u.clip.z == uniform::ZClip::MinusWToW;
                    uniform::GatherFragmentUniforms(u.blocks, u.extras, u.fragBlock);
                    for (int i = 0; i < kNameSlots; ++i)
                    {
                        if (!b.frag[i]) continue;
                        uint32_t off, vec4;
                        if (i < kFragmentFieldCount)
                        {
                            off = kFragmentFieldOffsets.at[i];
                            vec4 = FragmentFieldVec4(i);
                        }
                        else
                        {
                            off = i == kFragmentFieldCount ? uniform::kAlphaTestVec4Index : uniform::kColorCorrectionVec4Index;
                            vec4 = 1;
                        }
                        uint32_t n = vec4 * 4;
                        if (b.fragFloats[i] < n) n = b.fragFloats[i];
                        ok &= sceGxmSetUniformDataF(buf, b.frag[i], 0, n, u.fragBlock + 4 * off) == 0;
                    }
                    for (uint32_t k = 0; k < b.gameCount; ++k)
                    {
                        float tmp[64 * 4];
                        const Binding::GameBind& g = b.game[k];
                        const uint32_t n = PackGameUniform(*g.entry, u.fragBlock, g.comps, g.array, tmp, sizeof(tmp) / sizeof(tmp[0]));
                        if (n) ok &= sceGxmSetUniformDataF(buf, g.param, 0, n, tmp) == 0;
                    }
                    for (uint32_t k = 0; k < lodBiasCount; ++k)
                        ok &= sceGxmSetUniformDataF(buf, lodBias[k].param, 0, 1, &lodBias[k].bias) == 0;
                }
            }
        }
    }
    return ok;
}

void SnapshotActiveStateBlocks(QueueItem& item)
{
    UniformState& u = U();
    uint64_t dirty = u.snapDirtyMask & kSnapSlotsMask;
    if (dirty)
    {
        u.snapDirtyMask = 0;
        while (dirty)
        {
            const int s = __builtin_ctzll(dirty);
            dirty &= dirty - 1ull;
            const uint8_t* live = u.blocks.Block(static_cast<uint32_t>(s));
            if (!live)
            {
                u.snapItemPtrs[s] = 0;
                continue;
            }
            const uint32_t bytes = uniform::BlockBytes(s);
            uint8_t* dst = u.snapCachedPtr[s];
            if (dst && u.snapCachedGen[s] == u.slotGen[s])
            {
                u.snapItemPtrs[s] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(dst));
                continue;
            }
            if (dst && memcmp(dst, live, bytes) == 0)
            {
                u.snapCachedGen[s] = u.slotGen[s];
                u.snapItemPtrs[s] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(dst));
                continue;
            }
            dst = u.snapArena.Alloc(bytes);
            if (!dst)
            {
                u.snapItemPtrs[s] = 0;
                continue;
            }
            memcpy(dst, live, bytes);
            u.snapCachedPtr[s] = dst;
            u.snapCachedGen[s] = u.slotGen[s];
            u.snapItemPtrs[s] = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(dst));
        }
    }
    // Slot 31 is RenderTargetConstant_Z (QueueItem::targetDescriptor at +0xD4); keep it untouched.
    memcpy(item.raw + 0x58u, &u.snapItemPtrs[0], 31u * sizeof(uint32_t));
    memcpy(item.raw + 0xD8u, &u.snapItemPtrs[32], 4u * sizeof(uint32_t));
}

void InvalidateStateBlock(uint32_t slot)
{
    if (slot >= kStateSlotCount)
        return;
    UniformState& u = U();
    if (!u.blocks.IsValid(slot))
        return;
    u.blocks.Invalidate(slot);
    u.snapCachedPtr[slot] = nullptr;
    BumpSlotGen(u, slot);
}

void ResetStateBlockSnapshots()
{
    UniformState& u = U();
    u.snapArena.Reset();
    memset(u.snapCachedPtr, 0, sizeof(u.snapCachedPtr));
    memset(u.snapCachedGen, 0, sizeof(u.snapCachedGen));
    memset(u.snapItemPtrs, 0, sizeof(u.snapItemPtrs));
    u.snapDirtyMask = kSnapSlotsMask;
    InvalidateUniformCache(u);
}

void TermStateBlockSnapshots()
{
    if (!g_u.ready)
        return;
    g_u.snapArena.Term();
    for (auto& set : g_u.cache)
        for (Binding& b : set)
        {
            free(b.staging);
            b.staging = nullptr;
            b.stagingBytes = 0;
            b.stagingValid = false;
        }
    memset(g_u.snapCachedPtr, 0, sizeof(g_u.snapCachedPtr));
    memset(g_u.snapCachedGen, 0, sizeof(g_u.snapCachedGen));
    memset(g_u.snapItemPtrs, 0, sizeof(g_u.snapItemPtrs));
    g_u.snapDirtyMask = kSnapSlotsMask;
}

namespace
{

// Slots whose registers overlap slot s (few do): they must be written again when s changes the shared registers.
struct SlotOverlapTable
{
    uint64_t any[kStateSlotCount] = {};
    uint64_t later[kStateSlotCount] = {};
    SlotOverlapTable()
    {
        for (int a = 0; a < kStateSlotCount; ++a)
            for (int b = 0; b < kStateSlotCount; ++b)
                if (SlotsOverlap(a, b))
                {
                    any[a] |= 1ull << b;
                    if (b > a)
                        later[a] |= 1ull << b;
                }
    }
};

struct ItemStateRun
{
    bool active = false;
    bool shadowPass = false;
    bool lightLocalized = false; // true if live slot 14 differs from unmodified snapshot applied[14]
    uint32_t serial = 0;
    uint32_t applied[kStateSlotCount] = {}; // snapshot pointer live in each slot, 0 = invalid
};
ItemStateRun g_itemRun;

// Slots that shadow-atlas caster shaders never read (scattering, shadow-receive matrices, water, deferred omni, fog,
// omni lights, post-FX viewport constants).
constexpr uint64_t kShadowSkipSlotMask = (1ull << 4) | (1ull << 6) | (1ull << 10) | (1ull << 11) | (1ull << 15) |
                                         (1ull << 23) | (1ull << 24) | (1ull << 25) | (1ull << 32);

// Retail writes DLIGHT_DIR, DSKY_DIR and EYE_LOCAL per object in the space of the object (unit directions); the shaders
// light with untransformed normals. The state blocks of an item hold world directions, turned here with the 3 x 3 part of
// WORLD_MAT (block 12, rows = world axes, translation relative to the camera). Returns true if `light` was modified.
bool LocalizeLight(uint8_t* light, uint8_t* object)
{
    float w[12];
    memcpy(w, object + 0x10, sizeof(w));
    const bool identityRot = w[0] == 1.0f && w[5] == 1.0f && w[10] == 1.0f && w[1] == 0.0f && w[2] == 0.0f &&
                             w[4] == 0.0f && w[6] == 0.0f && w[8] == 0.0f && w[9] == 0.0f;
    if (identityRot)
    {
        bool touchedLight = false;
        auto normIfNeeded = [&](uint32_t off) {
            float d[3];
            memcpy(d, light + off, sizeof(d));
            const float n = d[0] * d[0] + d[1] * d[1] + d[2] * d[2];
            if (n < 1e-12f || fabsf(n - 1.0f) <= 1e-5f)
                return;
            const float inv = 1.0f / sqrtf(n);
            d[0] *= inv;
            d[1] *= inv;
            d[2] *= inv;
            memcpy(light + off, d, sizeof(d));
            touchedLight = true;
        };
        normIfNeeded(0x20);
        normIfNeeded(0x50);
        const float eye[4] = {-w[3], -w[7], -w[11], 1.0f};
        memcpy(object + 0x50, eye, sizeof(eye));
        return touchedLight;
    }
    auto toLocal = [&](uint32_t off) {
        float d[3];
        memcpy(d, light + off, sizeof(d));
        float l[3];
        for (int i = 0; i < 3; ++i)
            l[i] = w[i] * d[0] + w[4 + i] * d[1] + w[8 + i] * d[2];
        const float n = l[0] * l[0] + l[1] * l[1] + l[2] * l[2];
        if (n < 1e-12f)
            return;
        const float inv = 1.0f / sqrtf(n);
        for (float& v : l)
            v *= inv;
        memcpy(light + off, l, sizeof(l));
    };
    toLocal(0x20);
    toLocal(0x50);

    // Eye: inverse of the affine map applied to the camera, which is the origin. Cofactors of the 3 x 3 part.
    const float c00 = w[5] * w[10] - w[6] * w[9], c01 = w[6] * w[8] - w[4] * w[10], c02 = w[4] * w[9] - w[5] * w[8];
    const float det = w[0] * c00 + w[1] * c01 + w[2] * c02;
    if (fabsf(det) < 1e-20f)
        return true;
    const float k = -1.0f / det;
    const float t[3] = {w[3], w[7], w[11]};
    const float eye[4] = {
        k * (c00 * t[0] + (w[2] * w[9] - w[1] * w[10]) * t[1] + (w[1] * w[6] - w[2] * w[5]) * t[2]),
        k * (c01 * t[0] + (w[0] * w[10] - w[2] * w[8]) * t[1] + (w[2] * w[4] - w[0] * w[6]) * t[2]),
        k * (c02 * t[0] + (w[1] * w[8] - w[0] * w[9]) * t[1] + (w[0] * w[5] - w[1] * w[4]) * t[2]), 1.0f};
    memcpy(object + 0x50, eye, sizeof(eye));
    return true;
}
} // namespace

void ApplyItemState(const QueueItem& item, bool shadowPass)
{
    uint32_t ptrs[kStateSlotCount];
    memcpy(&ptrs[0], item.raw + 0x58u, 31u * sizeof(uint32_t));
    ptrs[31] = 0u;
    memcpy(&ptrs[32], item.raw + 0xD8u, 4u * sizeof(uint32_t));
    uint32_t any = ptrs[32] | ptrs[33] | ptrs[34] | ptrs[35];
    for (int s = 0; s < 31; ++s)
        any |= ptrs[s];
    if (!any)
    {
        EndItemStateRun(); // drawn with the caller's state
        return;
    }
    static const SlotOverlapTable overlap;
    UniformState& u = U();
    if (g_itemRun.active && g_itemRun.shadowPass != shadowPass)
        EndItemStateRun();
    const bool first = !g_itemRun.active;
    if (first)
    {
        g_savedItemState.blocks = u.blocks;
        g_savedItemState.currentMaterial = u.currentMaterial;
        for (int i = 0; i < 3; ++i)
            g_savedItemState.lightTexture[i] = u.lightTexture[i];
        g_itemRun.active = true;
        g_itemRun.shadowPass = shadowPass;
        g_itemRun.lightLocalized = false;
        if (++g_itemRun.serial == 0u)
            g_itemRun.serial = 1u;
    }
    if (shadowPass)
    {
        uint64_t sm = kShadowSkipSlotMask;
        while (sm)
        {
            const int s = __builtin_ctzll(sm);
            sm &= sm - 1ull;
            ptrs[s] = 0u;
        }
    }
    if (!first && memcmp(ptrs, g_itemRun.applied, 31u * sizeof(uint32_t)) == 0 &&
        memcmp(ptrs + 32, g_itemRun.applied + 32, 4u * sizeof(uint32_t)) == 0)
    {
        u.currentMaterial = reinterpret_cast<const void*>(static_cast<uintptr_t>(item.material()));
        if (!shadowPass)
            for (int i = 0; i < 3; ++i)
                u.lightTexture[i] = reinterpret_cast<EngineBitmap*>(static_cast<uintptr_t>(item.specialBitmap(10 + i)));
        return;
    }

    // Registers are written in slot order, so the last valid slot wins where ranges overlap. Keep that result when
    // only some slots are written: a change makes later overlapping slots dirty, a dropped slot all of them.
    uint64_t rewrite = 0;
    const bool objChanged = first || ptrs[12] != g_itemRun.applied[12];
    const bool lightChanged = first || ptrs[14] != g_itemRun.applied[14];
    const uint64_t skipMask = shadowPass ? (kShadowSkipSlotMask | (1ull << 31)) : (1ull << 31);
    if (first && shadowPass)
    {
        uint64_t drop = kShadowSkipSlotMask;
        while (drop)
        {
            const int s = __builtin_ctzll(drop);
            drop &= drop - 1ull;
            g_itemRun.applied[s] = 0u;
            if (u.blocks.IsValid(static_cast<uint32_t>(s)))
            {
                u.blocks.Invalidate(static_cast<uint32_t>(s));
                BumpSlotGen(u, static_cast<uint32_t>(s));
                rewrite |= overlap.any[s];
            }
        }
    }
    for (int s = 0; s < kStateSlotCount; ++s)
    {
        if ((skipMask >> s) & 1ull)
            continue;
        const uint32_t ptr = ptrs[s];
        if (!first && ptr == g_itemRun.applied[s])
            continue;
        g_itemRun.applied[s] = ptr;
        if (s == 14)
            g_itemRun.lightLocalized = false;
        if (ptr)
        {
            memcpy(u.blocks.Acquire(static_cast<uint32_t>(s)), reinterpret_cast<const void*>(static_cast<uintptr_t>(ptr)),
                   uniform::BlockBytes(s));
            BumpSlotGen(u, static_cast<uint32_t>(s));
            rewrite |= overlap.later[s];
        }
        else
        {
            u.blocks.Invalidate(static_cast<uint32_t>(s));
            BumpSlotGen(u, static_cast<uint32_t>(s));
            rewrite |= overlap.any[s];
        }
    }
    if (rewrite)
        for (int s = 0; s < kStateSlotCount; ++s)
            if (((rewrite >> s) & 1u) && !((skipMask >> s) & 1ull) && u.blocks.IsValid(static_cast<uint32_t>(s)))
            {
                u.blocks.Acquire(static_cast<uint32_t>(s));
                BumpSlotGen(u, static_cast<uint32_t>(s));
                rewrite |= overlap.later[s];
            }
    if ((objChanged || lightChanged) && ptrs[12] && ptrs[14])
    {
        const uint8_t* objCur = u.blocks.Block(12);
        float w[12];
        memcpy(w, objCur + 0x10, sizeof(w));
        const bool identityRot = w[0] == 1.0f && w[5] == 1.0f && w[10] == 1.0f && w[1] == 0.0f && w[2] == 0.0f &&
                                 w[4] == 0.0f && w[6] == 0.0f && w[8] == 0.0f && w[9] == 0.0f;
        if (identityRot)
        {
            // Object rotation is identity: only write EYE_LOCAL in slot 12; avoid mutating or bumping slot 14 unless
            // a prior rotated draw left slot 14 localized or the light directions are non-unit.
            uint8_t* obj = u.blocks.Acquire(12);
            const float eye[4] = {-w[3], -w[7], -w[11], 1.0f};
            memcpy(obj + 0x50, eye, sizeof(eye));
            BumpSlotGen(u, 12);
            if (g_itemRun.lightLocalized)
            {
                uint8_t* light = u.blocks.Acquire(14);
                memcpy(light, reinterpret_cast<const void*>(static_cast<uintptr_t>(ptrs[14])), uniform::BlockBytes(14));
                g_itemRun.lightLocalized = LocalizeLight(light, obj);
                BumpSlotGen(u, 14);
            }
            else if (lightChanged)
            {
                // Newly copied slot 14 snapshot: check normalization in place without bumping again if already unit.
                uint8_t* light = const_cast<uint8_t*>(u.blocks.Block(14));
                if (LocalizeLight(light, obj))
                {
                    u.blocks.Acquire(14);
                    BumpSlotGen(u, 14);
                    g_itemRun.lightLocalized = true;
                }
            }
        }
        else
        {
            uint8_t* light = u.blocks.Acquire(14);
            memcpy(light, reinterpret_cast<const void*>(static_cast<uintptr_t>(ptrs[14])), uniform::BlockBytes(14));
            LocalizeLight(light, u.blocks.Acquire(12));
            BumpSlotGen(u, 12);
            BumpSlotGen(u, 14);
            g_itemRun.lightLocalized = true;
        }
    }
    u.currentMaterial = reinterpret_cast<const void*>(static_cast<uintptr_t>(item.material()));
    if (!shadowPass)
        for (int i = 0; i < 3; ++i)
            u.lightTexture[i] = reinterpret_cast<EngineBitmap*>(static_cast<uintptr_t>(item.specialBitmap(10 + i)));
}

uint32_t ItemStateRunSerial() { return g_itemRun.active ? g_itemRun.serial : 0u; }

void EndItemStateRun()
{
    if (!g_itemRun.active)
        return;
    g_itemRun.active = false;
    g_itemRun.shadowPass = false;
    g_itemRun.lightLocalized = false;
    UniformState& u = U();
    InvalidateUniformCache(u);
    u.blocks = g_savedItemState.blocks;
    for (int s = 0; s < kStateSlotCount; ++s)
        if (u.blocks.IsValid(static_cast<uint32_t>(s)))
        {
            u.blocks.Acquire(static_cast<uint32_t>(s));
            BumpSlotGen(u, static_cast<uint32_t>(s));
        }
    u.snapDirtyMask = kSnapSlotsMask;
    u.currentMaterial = g_savedItemState.currentMaterial;
    for (int i = 0; i < 3; ++i)
        u.lightTexture[i] = g_savedItemState.lightTexture[i];
}

ScopedPostFxView::ScopedPostFxView(uint32_t dstW, uint32_t dstH)
{
    static_assert(uniform::BlockBytes(0) <= sizeof(saved0_), "slot 0 buffer size");
    static_assert(uniform::BlockBytes(3) <= sizeof(saved3_), "slot 3 buffer size");
    UniformState& u = U();
    if (const uint8_t* b0 = u.blocks.Block(0))
    {
        savedValid0_ = true;
        memcpy(saved0_, b0, uniform::BlockBytes(0));
    }
    if (const uint8_t* b3 = u.blocks.Block(3))
    {
        savedValid3_ = true;
        memcpy(saved3_, b3, uniform::BlockBytes(3));
    }
    const float w = dstW ? static_cast<float>(dstW) : static_cast<float>(FUELGX_SCREEN_W);
    const float h = dstH ? static_cast<float>(dstH) : static_cast<float>(FUELGX_SCREEN_H);
    if (uint8_t* b0 = u.blocks.Acquire(0))
    {
        memset(b0, 0, uniform::BlockBytes(0));
        auto put16 = [&](unsigned off, uint16_t v) { memcpy(b0 + off, &v, 2); };
        auto putf = [&](unsigned off, float v) { memcpy(b0 + off, &v, 4); };
        putf(0x10, w * 0.5f);
        putf(0x14, -h * 0.5f);
        putf(0x18, 1.0f / w);
        putf(0x1C, 1.0f / h);
        putf(0x20, w * 0.5f);
        putf(0x24, h * 0.5f);
        put16(0x28, 0);
        put16(0x2A, 0);
        put16(0x2C, static_cast<uint16_t>(dstW));
        put16(0x2E, static_cast<uint16_t>(dstH));
    }
    BumpSlotGen(u, 0);
    if (uint8_t* b3 = u.blocks.Acquire(3))
    {
        float proj[16] = {};
        proj[0] = 1.0f;
        proj[5] = 1.0f;
        proj[10] = 0.5f; // with z=1, clip z=0.5 in [0,1] and z'=2z-w=0.0 in [-1,1]
        proj[11] = 1.0f;
        proj[14] = 0.0f;
        uniform::WriteProjection(b3, proj);
    }
    BumpSlotGen(u, 3);
}

ScopedPostFxView::~ScopedPostFxView()
{
    UniformState& u = U();
    if (savedValid0_)
        memcpy(u.blocks.Acquire(0), saved0_, uniform::BlockBytes(0));
    else
        u.blocks.Invalidate(0);
    BumpSlotGen(u, 0);
    if (savedValid3_)
        memcpy(u.blocks.Acquire(3), saved3_, uniform::BlockBytes(3));
    else
        u.blocks.Invalidate(3);
    BumpSlotGen(u, 3);
}

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// Renderer virtuals owned by this file (moved from gxm_state.cpp).
// ---------------------------------------------------------------------------------------------------------

void GxmRenderer::SetColorCorrection(float a, float b, float c)
{
    colorCorrection_[0] = a;
    colorCorrection_[1] = b;
    colorCorrection_[2] = c;
    gxm::UniformState& u = gxm::U();
    for (int i = 0; i < 3; ++i) u.extras.colorCorrection[i] = colorCorrection_[i];
    gxm::BumpExtrasGen(u);
}
void GxmRenderer::SetColorCorrectionA(float a) { SetColorCorrection(a, colorCorrection_[1], colorCorrection_[2]); }
void GxmRenderer::SetColorCorrectionB(float b) { SetColorCorrection(colorCorrection_[0], b, colorCorrection_[2]); }
void GxmRenderer::SetColorCorrectionC(float c) { SetColorCorrection(colorCorrection_[0], colorCorrection_[1], c); }
float GxmRenderer::GetColorCorrectionA() { return colorCorrection_[0]; }
float GxmRenderer::GetColorCorrectionB() { return colorCorrection_[1]; }
float GxmRenderer::GetColorCorrectionC() { return colorCorrection_[2]; }

void* GxmRenderer::AcquireStateBlock(uint32_t slotIndex)
{
    uint8_t* b = gxm::AcquireSlot(gxm::U(), slotIndex);
    if (!b) FUELGX_LOG("AcquireStateBlock: slot %u out of range\n", (unsigned)slotIndex);
    return b; // nullptr for a bad slot: the callers write into it, so the crash is the honest outcome
}

void GxmRenderer::ReleaseOverlappingStateBlocks(uint32_t slotIndex)
{
    gxm::UniformState& u = gxm::U();
    const uint64_t prev = u.blocks.ValidMask();
    u.blocks.ReleaseOverlapping(slotIndex);
    uint64_t dropped = prev & ~u.blocks.ValidMask();
    while (dropped)
    {
        const int s = __builtin_ctzll(dropped);
        dropped &= dropped - 1ull;
        u.snapCachedPtr[s] = nullptr;
        gxm::BumpSlotGen(u, static_cast<uint32_t>(s));
    }
}

void GxmRenderer::SetProjectionMatrix(const Mat4& m)
{
    projection_ = m;
    uniform::WriteProjection(gxm::AcquireSlot(gxm::U(), 3), m.m);
}

void GxmRenderer::SetViewMatrix(const Mat4& m)
{
    view_ = m;
    uniform::WriteView(gxm::AcquireSlot(gxm::U(), 2), m.m);
}

void GxmRenderer::SetObjectMatrix(const Mat4& m) { SetObjectMatrixEx(m, 0); }

// Slot 36. The second argument is a MATRIX POINTER in the original (CONVENTIONS_CHECK S15c, 0x0084FAD0 / 0x007D3AF0), not a
// flag; renderer.h still declares `int32_t flag`. Proposed header change: `SetObjectMatrixEx(const Mat4& m, const Mat4*
// extra)` (docs/BACKEND.md, open questions). The body is written for the pointer: when `extra` is non-null and the camera
// block (slot 0, the object at +0xD74) exists, block 12 +0x50..+0x5C = extra * (camera position, block 0 +0x30..+0x38), as
// x' = M[0] x + M[4] y + M[8] z + M[12] (float indices), w = 1. Until the header changes, the int argument is taken as the
// 32-bit address of that matrix (engine pointers are 32 bits, see PtrAt below); 0 means none.
namespace
{
void ApplyObjectExtra(uint8_t* block12, const uint8_t* camBlock0, const float* m)
{
    if (!m || !camBlock0)
        return;
    float p[3];
    memcpy(p, camBlock0 + 0x30, sizeof(p));
    const float out[4] = {m[8] * p[2] + m[4] * p[1] + m[0] * p[0] + m[12], m[9] * p[2] + m[5] * p[1] + m[1] * p[0] + m[13],
                          m[10] * p[2] + m[6] * p[1] + m[2] * p[0] + m[14], 1.0f};
    memcpy(block12 + 0x50, out, sizeof(out));
}
} // namespace

void GxmRenderer::SetObjectMatrixEx(const Mat4& m, int32_t flag)
{
    static_assert(sizeof(void*) == 4, "the matrix pointer argument is a 32-bit address");
    object_ = m;
    objectFlag_ = flag;
    gxm::UniformState& u = gxm::U();
    uint8_t* b12 = gxm::AcquireSlot(u, 12);
    uniform::WriteObject(b12, m.m, u.blocks.Block(2));
    ApplyObjectExtra(b12, u.blocks.Block(0), reinterpret_cast<const float*>(static_cast<uintptr_t>(static_cast<uint32_t>(flag))));
}

void GxmRenderer::SetMaterial(const EngineMaterial* material)
{
    gxm::UniformState& u = gxm::U();
    if (!material)
    {
        // Base slot 60 (0x00652B00): sets the engine's default material (global 0x00A7C0BC, record +0x44). The owner
        // supplies it with SetDefaultMaterial; without one there is nothing to install: no current material.
        material = u.defaultMaterial;
        if (!material)
        {
            FUELGX_STUB();
            u.currentMaterial = nullptr;
            CurrentQueueItem().setMaterial(0);
            return;
        }
    }
    load_turn::Require("SetMaterial"); // it may find its block in place
    const uint8_t* src = reinterpret_cast<const uint8_t*>(material);
    uint32_t flags;
    memcpy(&flags, src + 0x48, 4);
    if (u.currentMaterial != material || !u.blocks.IsValid(13))
    {
        u.currentMaterial = material;
        uniform::PackMaterial(src, gxm::AcquireSlot(u, 13), flags);
    }
    CurrentQueueItem().setMaterial(static_cast<uint32_t>(reinterpret_cast<uintptr_t>(u.currentMaterial)));
    // Tail of 0x0084F470: slot 15 (fog) vec4 1 w is the fog switch, 0 when the material blends additively.
    const float sw = uniform::FogSwitchFromMaterialFlags(flags);
    const uint8_t* fogCur = u.blocks.Block(15);
    if (!fogCur || memcmp(fogCur + 0x2C, &sw, 4) != 0)
    {
        uint8_t* fog = gxm::AcquireSlot(u, 15);
        memcpy(fog + 0x2C, &sw, 4);
    }
}

// Engine pointers are 32-bit (the original is a 32-bit x86 process and the Vita is ARM32).
static_assert(sizeof(void*) == 4, "engine records hold 32-bit pointers");
static const uint8_t* PtrAt(const uint8_t* p)
{
    const uint8_t* v;
    memcpy(&v, p, 4);
    return v;
}

void GxmRenderer::SetLights(const EngineObject* lightSet)
{
    // Engine layout (32-bit target): count at +0x3070, light pointers at +0x3078 (0x0084F1C0). A set without lights
    // (or no set) must still empty the three slots: returning early left the previous lights active (found by the
    // draw3d self-test, docs/BACKEND.md).
    const uint8_t* base = reinterpret_cast<const uint8_t*>(lightSet);
    int32_t count = 0;
    if (base) memcpy(&count, base + 0x3070, 4);
    if (count < 0) count = 0;
    if (count > 3) count = 3; // three OmniConstant slots, 23..25
    gxm::UniformState& u = gxm::U();
    int used = 0;
    for (int i = 0; i < count; ++i)
    {
        const uint8_t* light = PtrAt(base + 0x3078 + 4 * i);
        if (!light) break;
        const uint8_t* holder = PtrAt(light + 0x4C); // *(light + 0x4C) -> +0x60 -> data block
        const uint8_t* data = holder ? PtrAt(holder + 0x60) : nullptr;
        if (!data) break;
        // renderer +0xD3C: SetLightFlagMode (default off, both switches 1).
        uniform::PackOmniLight(light, data, gxm::AcquireSlot(u, static_cast<uint32_t>(23 + i)), u.useLightFlags);
        // Light texture (0x0084F240 tail): handle at data +0x134 -> object -> handle at +0x9C -> bitmap, bound as stage
        // 10 + i by the pass binder. Resolved here when the owner supplied a handle resolver; nothing binds it yet.
        u.lightTexture[i] = nullptr;
        uint32_t h1 = 0;
        memcpy(&h1, data + 0x134, 4);
        if (const uint8_t* obj = static_cast<const uint8_t*>(gxm::ResolveEngineHandle(h1)))
        {
            uint32_t h2 = 0;
            memcpy(&h2, obj + 0x9C, 4);
            u.lightTexture[i] = static_cast<EngineBitmap*>(const_cast<void*>(gxm::ResolveEngineHandle(h2)));
        }
        ++used;
    }
    for (int i = used; i < 3; ++i) u.lightTexture[i] = nullptr;
    // Unused slots: with at least one light the original fills them with its default light record (0x0084F390, renderer
    // +0x3C9D4): all zero except the float at +0x24 = 1.0 (E4.cpp:143-165, colour from the zero vector). Non-null, so the
    // fragment light list does not end early and the light contributes nothing. With no light the slots become invalid.
    for (int i = used; i < 3; ++i)
    {
        if (count > 0)
        {
            uint8_t* rec = gxm::AcquireSlot(u, static_cast<uint32_t>(23 + i));
            memset(rec, 0, uniform::BlockBytes(23 + i));
            const float one = 1.0f;
            memcpy(rec + 0x24, &one, 4);
        }
        else
        {
            u.blocks.Invalidate(static_cast<uint32_t>(23 + i));
            u.snapCachedPtr[23 + i] = nullptr;
            gxm::BumpSlotGen(u, static_cast<uint32_t>(23 + i));
        }
    }
    QueueItem& cur = CurrentQueueItem();
    cur.setLightCount(static_cast<uint16_t>(used));
    for (int i = 0; i < 3; ++i)
        cur.setSpecialBitmap(10 + i, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(u.lightTexture[i])));
}

} // namespace fuelgx
