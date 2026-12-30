// Drawing with the translated game shaders: program selection as the original makes it, vertex programs from the original's
// vertex declarations, and one draw entry (docs/SHADERS.md section 12).
#include <psp2/kernel/processmgr.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <atomic>
#include <map>
#include <string>
#include <vector>

#include "fuelgx/draw_memo.h"
#include "fuelgx/headlights.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/log_seldom.h"
#include "fuelgx/retail_decals.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/shader_build.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/tunable.h"
#include "vehicle_effects_gxm.h"
#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/object_haze.h"
#include "fuelgx/retail_light.h"
#include "gxm_headlights.h"
#include "gxm_internal.h"
#include "gxm_shader_build.h"
#include "gxm_targets_internal.h"
#include "hlsl2cg/hlsl2cg.h"

namespace fuelgx
{

namespace
{
FrameGeometryStats g_geometryStats;  // of the thread that draws
FrameGeometryStats g_publishedStats; // of whole frames, for the game thread
GeometryCategory g_enqueueCategory = GeometryCategory::Other;
uint8_t g_enqueueShaderTier = 0u;
uint32_t g_drawCategory = 0u; // category of the queue item being drawn
bool g_drawShadowRecv = false;
bool g_drawTested = false; // with the alpha test
}

const char* GeometryCategoryName(GeometryCategory c)
{
    static const char* const kNames[kGeometryCategoryCount] = {"other", "world", "prop", "terrain", "vehicle", "shadow"};
    return c < GeometryCategory::Count ? kNames[static_cast<uint32_t>(c)] : "?";
}
void SetGeometryCategory(GeometryCategory c) { g_enqueueCategory = c; }
GeometryCategory CurrentGeometryCategory() { return g_enqueueCategory; }
void SetShaderTier(uint8_t tier) { g_enqueueShaderTier = tier; }
uint8_t CurrentShaderTier() { return g_enqueueShaderTier; }
void AddFramePresentMicros(uint32_t us) { g_publishedStats.presentUs += us; }
void AddFrameSubmitMicros(uint32_t us) { g_publishedStats.submitUs += us; }

FrameGeometryStats GetFrameGeometryStats(bool reset)
{
    const FrameGeometryStats st = g_publishedStats;
    if (reset)
        g_publishedStats = FrameGeometryStats();
    return st;
}

void PublishFrameStats()
{
    FrameGeometryStats& to = g_publishedStats;
    const FrameGeometryStats& from = g_geometryStats;
    to.draws += from.draws;
    to.triangles += from.triangles;
    for (uint32_t c = 0u; c < kGeometryCategoryCount; ++c)
    {
        to.categoryDraws[c] += from.categoryDraws[c];
        to.categoryTriangles[c] += from.categoryTriangles[c];
        to.categoryVertices[c] += from.categoryVertices[c];
    }
    to.shadowRecvDraws += from.shadowRecvDraws;
    to.shadowRecvTriangles += from.shadowRecvTriangles;
    g_geometryStats = FrameGeometryStats();
}

namespace gxm
{
uint16_t g_lightBufferSlot = kNoTextureSlot;
void SetLightBufferSlot(uint16_t slot) { g_lightBufferSlot = slot; }
} // namespace gxm

namespace gameshader
{

const char* StatusName(DrawStatus s)
{
    switch (s)
    {
    case DrawStatus::Ok: return "ok";
    case DrawStatus::NoScene: return "no scene";
    case DrawStatus::BadProgram: return "bad program";
    case DrawStatus::UnsupportedFormat: return "declaration type without GXM format";
    case DrawStatus::MissingElement: return "vertex input without declaration element";
    case DrawStatus::MissingAttribute: return "compiled attribute without manifest entry";
    case DrawStatus::VertexProgramFail: return "CreateVertexProgram failed";
    case DrawStatus::FragmentProgramFail: return "CreateFragmentProgram failed";
    case DrawStatus::UniformFail: return "uniform buffer failed";
    case DrawStatus::MissingStream: return "stream not supplied";
    case DrawStatus::DrawFail: return "sceGxmDraw failed";
    default: return "?";
    }
}

// ---------------------------------------------------------------------------------------------------------
// Selection: 0x008560C0 and the key of 0x00854FF0 (RENDERER_NOTES "Draw submission").
// ---------------------------------------------------------------------------------------------------------
uint8_t RemapVariant(uint8_t v, const SelectionSettings& s)
{
    if (v == 7)
        return s.s3C5E0 == 0 ? 6 : v;
    if (v == 0)
        return (s.s3C5D8 == 0 && s.s3C5DC == 0) ? 1 : v;
    if (v == 2)
        return (s.s3C5D8 == 0 && s.s3C5DC == 0) ? 3 : v;
    if (v == 4)
    {
        if (s.s3C5D8 == 0 && s.s3C5DC == 0)
            return (uint8_t)((s.s3C5E0 != 0) * 4 + 1);
        return s.s3C5E0 == 0 ? 0 : v;
    }
    if (v == 5)
        return s.s3C5E0 == 0 ? 1 : v;
    return v;
}

uint16_t FeatureMask(const PassKey& k)
{
    return (uint16_t)((((uint32_t)k.rendererMaskA | k.materialBits) & k.rendererMaskB) & ~k.disableMask);
}

uint8_t EffectiveKind(const PassKey& k)
{
    int kind = k.kind;
    if (!kind && k.lightCount)
        kind = 3;
    if (k.passOverride)
        kind = k.passOverride;
    return (uint8_t)kind;
}

int LimitPasses(uint8_t kind, uint16_t lightCount, int passCount)
{
    if (kind != 3)
        return passCount;
    const uint32_t lights = (uint32_t)lightCount - 2u;
    if (lights <= 3)
    {
        const int limit = lights < 2 ? 2 : 3;
        return passCount > limit ? limit : passCount;
    }
    return 1;
}

uint16_t SceneMaterialBits(uint32_t shaderId, uint32_t materialFlags, uint16_t materialBits)
{
    const auto drawable = [&](uint16_t bits) {
        PassKey key;
        key.shaderId = shaderId;
        key.materialFlags = materialFlags;
        key.materialBits = bits;
        key.rendererMaskA = 0u;
        key.settings.s3C5E0 = 1; // keeps variant 7
        Selection s;
        key.variantSelector = 6u;
        if (!SelectTechnique(key, &s))
            return false;
        key.variantSelector = 7u;
        return SelectTechnique(key, &s);
    };
    if (drawable(materialBits))
        return materialBits;
    uint16_t kept = 1u; // the diffuse map
    if (!drawable(kept))
        return 0u;
    for (uint32_t bit = 2u; bit < 0x200u; bit <<= 1u)
        if ((materialBits & bit) != 0u && drawable(static_cast<uint16_t>(kept | bit)))
            kept = static_cast<uint16_t>(kept | bit);
    return kept;
}

namespace
{
tune::Tunable g_fastDraw("fastdraw", 1);

constexpr uint32_t kTechCacheSize = 256u;
struct TechCacheEntry
{
    uint64_t key = 0;
    bool valid = false;
    bool found = false;
    Selection sel;
};
TechCacheEntry g_techCache[kTechCacheSize];
const Selection* SelectTechniqueFast(const PassKey& key, Selection* fallback)
{
    if (key.shaderId == 0x2E) // the original: this id never has a technique
        return nullptr;
    const uint8_t variant = RemapVariant(key.variantSelector, key.settings);
    const uint8_t kind = EffectiveKind(key);
    const uint8_t flags5 = static_cast<uint8_t>(key.materialFlags & 0x1Fu);
    const uint16_t mask = FeatureMask(key);
    const bool useCache = g_fastDraw.get() != 0 && key.shaderId < 0x10000u;
    uint64_t cacheKey = 0;
    TechCacheEntry* ce = nullptr;
    if (useCache)
    {
        const uint8_t lightBucket = kind == 3u ? static_cast<uint8_t>(key.lightCount < 6u ? key.lightCount : 6u) : 0u;
        cacheKey = static_cast<uint64_t>(variant) | (static_cast<uint64_t>(kind) << 8) |
                   (static_cast<uint64_t>(flags5) << 16) | (static_cast<uint64_t>(mask) << 24) |
                   (static_cast<uint64_t>(key.shaderId) << 40) | (static_cast<uint64_t>(lightBucket) << 56);
        const uint32_t idx =
            static_cast<uint32_t>((cacheKey ^ (cacheKey >> 17) ^ (cacheKey >> 35)) & (kTechCacheSize - 1u));
        ce = &g_techCache[idx];
        if (ce->valid && ce->key == cacheKey)
            return ce->found ? &ce->sel : nullptr;
    }
    const shaders::Technique* t = shaders::FindTechnique(variant, key.shaderId, kind, flags5, mask);
    if (!t)
    {
        if (ce)
        {
            ce->key = cacheKey;
            ce->valid = true;
            ce->found = false;
        }
        return nullptr;
    }
    Selection& dst = ce ? ce->sel : *fallback;
    dst = Selection();
    dst.technique = t;
    dst.variant = variant;
    dst.decl = t->decl;
    dst.passCount = LimitPasses(kind, key.lightCount, t->passCount);
    for (int p = 0; p < 3 && p < t->passCount; ++p)
    {
        PassProgram& pp = dst.pass[p];
        pp.vsRequest = t->vsRequest[p];
        pp.psRequest = t->psRequest[p];
        const shaders::RequestInfo* rv = shaders::Request((uint32_t)pp.vsRequest);
        const shaders::RequestInfo* rp = shaders::Request((uint32_t)pp.psRequest);
        pp.vsProgram = rv ? rv->program : -1;
        pp.psProgram = rp ? rp->program : -1;
    }
    if (ce)
    {
        ce->key = cacheKey;
        ce->valid = true;
        ce->found = true;
        return &ce->sel;
    }
    return fallback;
}
} // namespace

bool SelectTechnique(const PassKey& key, Selection* out)
{
    if (!out)
        return false;
    const load_turn::Hold turn("technique");
    Selection tmp;
    const Selection* s = SelectTechniqueFast(key, &tmp);
    if (!s)
    {
        *out = Selection();
        return false;
    }
    *out = *s;
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// Vertex programs
// ---------------------------------------------------------------------------------------------------------
namespace
{

struct VpEntry
{
    SceGxmVertexProgram* vp = nullptr;
    DrawStatus status = DrawStatus::Ok;
    int code = 0;
    uint8_t streamMask = 0;
    int8_t defaultStream = -1;
    char detail[24] = ""; // the semantic of the input that failed (MissingElement)
};
std::map<uint32_t, VpEntry> g_vp;

// Lazy fallback textures, default (0,0,0,1) vertex attribute block, and non-indexed index buffers; released in Release().
uint16_t g_fallbackWhite2D = kNoTextureSlot;
uint16_t g_fallbackWhiteCube = kNoTextureSlot;
uint16_t g_fallbackBlack2D = kNoTextureSlot;
uint16_t g_globalCubeSlot = kNoTextureSlot;
bool g_shadowMapEnabled = false;
gxm::GpuBlock g_defaultVertexAttr;
gxm::GpuBlock g_seqIndices;
gxm::GpuBlock g_quadIndices;
constexpr uint32_t kSeqIndexCount = 65536u;
constexpr uint32_t kQuadIndexQuads = 0x2000u;
constexpr uint32_t kShaderIdGround = 0x22u; // GroundVertex_Z
constexpr uint32_t kShaderIdPlants = 0x26u; // bushes and trees (retail_vegetation_gxm.cpp)
constexpr uint32_t kShaderIdGrass = 0x28u;
constexpr uint32_t kShaderIdParticle = 13u; // VertexParticle_Z (world_particles.cpp)

const void* EnsureDefaultVertexAttr()
{
    if (!g_defaultVertexAttr.base)
    {
        if (!gxm::GpuBlockAlloc(g_defaultVertexAttr, FUELGX_MEM_LPDDR, 32u, 16u, SCE_GXM_MEMORY_ATTRIB_READ))
            return nullptr;
        float* p = static_cast<float*>(g_defaultVertexAttr.base);
        p[0] = 0.0f;
        p[1] = 0.0f;
        p[2] = 0.0f;
        p[3] = 1.0f;
        p[4] = 0.0f;
        p[5] = 0.0f;
        p[6] = 0.0f;
        p[7] = 1.0f;
    }
    return g_defaultVertexAttr.base;
}

uint16_t EnsureFallbackWhite(bool cube)
{
    uint16_t& slot = cube ? g_fallbackWhiteCube : g_fallbackWhite2D;
    if (slot != kNoTextureSlot && IsTextureSlotValid(slot))
        return slot;
    uint32_t white[6] = {0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu, 0xFFFFFFFFu};
    TextureCreateDesc td;
    td.engineFormat = 12;
    td.width = 1;
    td.height = 1;
    td.mipCount = 1;
    td.cube = cube;
    td.pixels = white;
    slot = CreateTextureSlot(td);
    return slot;
}

uint16_t EnsureFallbackBlack2D()
{
    if (g_fallbackBlack2D != kNoTextureSlot && IsTextureSlotValid(g_fallbackBlack2D))
        return g_fallbackBlack2D;
    uint32_t black = 0x00000000u;
    TextureCreateDesc td;
    td.engineFormat = 12;
    td.width = 1;
    td.height = 1;
    td.mipCount = 1;
    td.cube = false;
    td.pixels = &black;
    g_fallbackBlack2D = CreateTextureSlot(td);
    return g_fallbackBlack2D;
}

const uint16_t* EnsureSeqIndices()
{
    if (!g_seqIndices.base)
    {
        if (!gxm::GpuBlockAlloc(g_seqIndices, FUELGX_MEM_LPDDR, kSeqIndexCount * 2u, 16, SCE_GXM_MEMORY_ATTRIB_READ))
            return nullptr;
        uint16_t* p = static_cast<uint16_t*>(g_seqIndices.base);
        for (uint32_t i = 0; i < kSeqIndexCount; ++i)
            p[i] = static_cast<uint16_t>(i);
    }
    return static_cast<const uint16_t*>(g_seqIndices.base);
}

const uint16_t* EnsureQuadIndices()
{
    if (!g_quadIndices.base)
    {
        if (!gxm::GpuBlockAlloc(g_quadIndices, FUELGX_MEM_LPDDR, kQuadIndexQuads * 6u * 2u, 16, SCE_GXM_MEMORY_ATTRIB_READ))
            return nullptr;
        uint16_t* p = static_cast<uint16_t*>(g_quadIndices.base);
        for (uint32_t q = 0, v = 0; q < kQuadIndexQuads; ++q, v += 4u)
        {
            *p++ = static_cast<uint16_t>(v);
            *p++ = static_cast<uint16_t>(v + 1u);
            *p++ = static_cast<uint16_t>(v + 2u);
            *p++ = static_cast<uint16_t>(v + 2u);
            *p++ = static_cast<uint16_t>(v + 3u);
            *p++ = static_cast<uint16_t>(v);
        }
    }
    return static_cast<const uint16_t*>(g_quadIndices.base);
}

int UsageFromName(const char* n)
{
    static const struct { const char* n; int u; } t[] = {
        {"POSITION", U_POSITION}, {"BLENDWEIGHT", U_BLENDWEIGHT}, {"BLENDINDICES", U_BLENDINDICES}, {"NORMAL", U_NORMAL},
        {"PSIZE", U_PSIZE}, {"TEXCOORD", U_TEXCOORD}, {"TANGENT", U_TANGENT}, {"BINORMAL", U_BINORMAL}, {"COLOR", U_COLOR}};
    for (const auto& r : t)
        if (strcmp(r.n, n) == 0) return r.u;
    return -1;
}

bool EndsWithMember(const char* param, const char* member)
{
    if (strcmp(param, member) == 0) return true;
    const size_t pl = strlen(param), ml = strlen(member);
    return pl > ml + 1 && param[pl - ml - 1] == '.' && strcmp(param + pl - ml, member) == 0;
}

VpEntry BuildVertexProgram(int vs, int decl)
{
    VpEntry e;
    const shaders::ProgramInfo* pi = shaders::Program((uint32_t)vs);
    const Decl* d = DeclAt(decl);
    SceGxmShaderPatcher* patcher = shaders::Patcher();
    if (!pi || pi->stage != 0 || !pi->patcherId || !d || !patcher)
    {
        e.status = DrawStatus::BadProgram;
        return e;
    }
    SceGxmVertexAttribute at[16];
    memset(at, 0, sizeof(at));
    uint32_t n = 0;
    uint8_t mask = 0;
    bool needDefault = false;
    const uint32_t inputs = shaders::VertexInputCount((uint32_t)vs);
    for (uint32_t k = 0; k < pi->paramCount && n < 16; ++k)
    {
        const shaders::ParamUse& pu = pi->params[k];
        if (pu.category != SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE)
            continue;
        shaders::VertexInput vi;
        bool found = false;
        for (uint32_t i = 0; i < inputs && !found; ++i)
            if (shaders::VertexInputAt((uint32_t)vs, i, &vi) && EndsWithMember(pu.name, vi.name))
                found = true;
        if (!found)
        {
            e.status = DrawStatus::MissingAttribute;
            return e;
        }
        const int usage = UsageFromName(vi.usage);
        const DeclElement* el = nullptr;
        for (int i = 0; i < d->elementCount; ++i)
            if (d->element[i].usage == usage && d->element[i].usageIndex == vi.usageIndex)
                el = &d->element[i];
        if (!el)
        {
            // Direct3D 9 programmable vertex shaders supply (0, 0, 0, 1) for any input absent from the declaration.
            at[n].streamIndex = 0xFFFFu;
            at[n].offset = 0;
            at[n].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
            at[n].componentCount = 4;
            at[n].regIndex = pu.resourceIndex;
            needDefault = true;
            ++n;
            continue;
        }
        SceGxmAttributeFormat fmt;
        uint8_t comps;
        if (!DeclTypeToGxm(el->type, &fmt, &comps))
        {
            e.status = DrawStatus::UnsupportedFormat;
            return e;
        }
        at[n].streamIndex = el->stream;
        at[n].offset = el->offset;
        at[n].format = (uint8_t)fmt;
        at[n].componentCount = comps;
        at[n].regIndex = pu.resourceIndex;
        mask |= (uint8_t)(1u << el->stream);
        ++n;
    }
    if (n == 0)
    {
        e.status = DrawStatus::MissingAttribute;
        return e;
    }
    int maxRealStream = -1;
    for (int s = 0; s < kMaxStreams; ++s)
        if (mask & (1u << s)) maxRealStream = s;
    int defaultStream = -1;
    if (needDefault)
    {
        defaultStream = maxRealStream + 1;
        for (uint32_t i = 0; i < n; ++i)
            if (at[i].streamIndex == 0xFFFFu)
                at[i].streamIndex = (uint16_t)defaultStream;
    }
    const int streamCount = needDefault ? (defaultStream + 1) : (maxRealStream + 1);
    SceGxmVertexStream st[kMaxStreams + 1];
    memset(st, 0, sizeof(st));
    for (int s = 0; s <= maxRealStream; ++s)
    {
        st[s].stride = (uint16_t)DeclStride(decl, s);
        st[s].indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    }
    if (needDefault)
    {
        st[defaultStream].stride = 0;
        st[defaultStream].indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    }
    const uint64_t start = sceKernelGetProcessTimeWide();
    const int r = sceGxmShaderPatcherCreateVertexProgram(patcher, pi->patcherId, at, n, st, (unsigned)streamCount, &e.vp);
    perf::AddColumn(perf::kColShaderMake, static_cast<uint32_t>(sceKernelGetProcessTimeWide() - start));
    if (r < 0)
    {
        e.status = DrawStatus::VertexProgramFail;
        e.code = r;
        e.vp = nullptr;
        FUELGX_LOG("FAIL CreateVertexProgram(vs %d, decl %d) -> 0x%08X\n", vs, decl, (unsigned)r);
        return e;
    }
    e.streamMask = mask;
    e.defaultStream = (int8_t)defaultStream;
    return e;
}

// Context state set by the previous draw of the same item run (gxm::ItemStateRunSerial).
constexpr uint32_t kContextUnits = 16u;
// Packed flag bits that affect GXM context state in ApplyRenderFlags (blend/color-mask live in the FP; alpha test in uniforms).
constexpr uint32_t kContextRenderFlagMask =
    flag::kDepthTest | flag::kDepthWrite | flag::kCullCCW | flag::kCullCW | flag::kStencil | flag::kDepthGreaterEqual;
struct PsUse;

struct ContextCache
{
    struct Unit
    {
        uint16_t slot = kNoTextureSlot;
        gxm::SamplerState state;
    };
    uint32_t run = 0;
    bool flagsValid = false;
    bool flipY = false;
    uint32_t flags = 0;
    const SceGxmVertexProgram* vp = nullptr;
    const SceGxmFragmentProgram* fp = nullptr;
    const void* stream[kMaxStreams + 1] = {};
    // 1-entry lookup cache for consecutive draws sharing (vs, decl) or (ps, vs, variant, outFmt).
    uint32_t lastVpKey = 0xFFFFFFFFu;
    const VpEntry* lastVe = nullptr;
    const shaders::ProgramInfo* lastVsInfo = nullptr;
    int lastRawPs = -1;
    bool lastOpaqueOff = false;
    int lastResolvedPs = -1;
    uint64_t lastFpKey = 0xFFFFFFFFFFFFFFFFull;
    SceGxmFragmentProgram* lastFpObj = nullptr;
    const shaders::ProgramInfo* lastPsInfo = nullptr;
    const PsUse* lastPsUse = nullptr;
    Unit unit[kContextUnits];
};
ContextCache g_contextCache;

inline bool SameSamplerState(const gxm::SamplerState& a, const gxm::SamplerState& b)
{
    return a.minFilter == b.minFilter && a.magFilter == b.magFilter && a.mipFilter == b.mipFilter &&
           a.addrU == b.addrU && a.addrV == b.addrV && a.lodBiasRaw == b.lodBiasRaw && a.lodBias == b.lodBias;
}

inline void ApplyContextRenderFlags(SceGxmContext* ctx, ContextCache& cc, uint32_t packedFlags, bool flipY)
{
    const uint32_t ctxFlags = packedFlags & kContextRenderFlagMask;
    if (!cc.flagsValid || cc.flipY != flipY || ((ctxFlags | cc.flags) & flag::kStencil) != 0u)
    {
        gxm::ApplyRenderFlags(ctx, packedFlags, flipY);
    }
    else if (ctxFlags != cc.flags)
    {
        const uint32_t diff = ctxFlags ^ cc.flags;
        const RenderFlagsDecoded d = DecodeRenderFlags(ctxFlags);
        if (diff & (flag::kCullCCW | flag::kCullCW))
            sceGxmSetCullMode(ctx, (SceGxmCullMode)CullForGxm(d.cullMode, flipY));
        if (diff & (flag::kDepthTest | flag::kDepthGreaterEqual))
        {
            sceGxmSetFrontDepthFunc(ctx, (SceGxmDepthFunc)d.depthFunc);
            sceGxmSetBackDepthFunc(ctx, (SceGxmDepthFunc)d.depthFunc);
        }
        if (diff & (flag::kDepthTest | flag::kDepthWrite))
        {
            sceGxmSetFrontDepthWriteEnable(ctx, (SceGxmDepthWriteMode)d.depthWrite);
            sceGxmSetBackDepthWriteEnable(ctx, (SceGxmDepthWriteMode)d.depthWrite);
        }
    }
    cc.flagsValid = true;
    cc.flipY = flipY;
    cc.flags = ctxFlags;
}

// What a pixel program declares, worked out once per program instead of by name on every draw.
enum SamplerKind : uint8_t
{
    kSampMat0 = 0, // sDiffuse
    kSampMat1,     // sEnvmap
    kSampMat2,     // sOcclusion
    kSampMat3,     // sNormal
    kSampMat4,     // sSpecular
    kSampMat5,     // sNormalLocal
    kSampMat6,     // sDirt
    kSampMat7,     // sAddNormalLocal
    kSampDiffuseShadowMap,
    kSampProjSpot0,
    kSampProjSpot1,
    kSampProjSpot2,
    kSampRadiosity,
    kSampGlobalCube,
    kSampLightBuffer,
    kSampBump0,
    kSampBump1,
    kSampBump2,
    kSampShadowMap,
    kSampScreenCopy,
    kSampShrinkedScreenCopy,
    kSampRenderTarget,
    kSampZBuffer,
    kSampShadowSoft,
    kSampOther,
};

SamplerKind ClassifySampler(const char* name)
{
    static const char* const kNames[] = {
        "sDiffuse", "sEnvmap", "sOcclusion", "sNormal", "sSpecular", "sNormalLocal", "sDirt", "sAddNormalLocal",
        "sDiffuseShadowMap", "sProjSpotMap0", "sProjSpotMap1", "sProjSpotMap2", "sRadiosityMap", "sGlobalCube",
        "sLightBuffer", "sBumpMap0", "sBumpMap1", "sBumpMap2", "sShadowMap", "sScreenCopy", "sShrinkedScreenCopy",
        "sRenderTarget", "sZBuffer", "sShadowSoft",
    };
    if (!name)
        return kSampOther;
    for (uint32_t i = 0; i < sizeof(kNames) / sizeof(kNames[0]); ++i)
        if (strcmp(name, kNames[i]) == 0)
            return static_cast<SamplerKind>(i);
    return kSampOther;
}

struct PsSampler
{
    const char* name = nullptr;
    uint32_t resourceIndex = 0;
    SamplerKind kind = kSampOther;
    bool cube = false;
    const SceGxmProgramParameter* lodBias = nullptr; // its mip bias uniform, only with sb::ShaderLodBias()
};
struct PsUse
{
    bool ready = false;
    uint32_t unmappedUniforms = 0;
    uint32_t noDataUniforms = 0;
    std::vector<PsSampler> samplers;
};
std::vector<PsUse> g_psUse;

const PsUse& PixelProgramUse(int psProg, const shaders::ProgramInfo& info)
{
    if (g_psUse.size() <= static_cast<size_t>(psProg))
        g_psUse.resize(static_cast<size_t>(psProg) + 1u);
    PsUse& use = g_psUse[static_cast<size_t>(psProg)];
    if (use.ready)
        return use;
    use.ready = true;
    for (uint32_t k = 0; k < info.paramCount; ++k)
    {
        const shaders::ParamUse& p = info.params[k];
        if (p.category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM)
        {
            if (strncmp(p.name, hlsl2cg::kLodBiasPrefix, strlen(hlsl2cg::kLodBiasPrefix)) == 0)
                continue; // set from the sampler state of the draw
            const UniformEntry* e = FindUniformEntry(p.name);
            if (!e || e->status == UniformStatus::Unmapped)
                ++use.unmappedUniforms;
            else if (e->status == UniformStatus::MappedNoData)
                ++use.noDataUniforms;
        }
        else if (p.category == SCE_GXM_PARAMETER_CATEGORY_SAMPLER)
        {
            PsSampler s;
            s.name = p.name;
            s.resourceIndex = p.resourceIndex;
            s.kind = ClassifySampler(p.name);
            for (uint32_t i = 0; i < info.samplerCount; ++i)
                if (strcmp(info.samplerName[i], p.name) == 0)
                    s.cube = shaders::SamplerIsCube(static_cast<uint32_t>(psProg), i);
            if (gxm::sb::ShaderLodBias())
                s.lodBias = sceGxmProgramFindParameterByName(info.program, (std::string(hlsl2cg::kLodBiasPrefix) + p.name).c_str());
            use.samplers.push_back(s);
        }
    }
    return use;
}

constexpr uint32_t kVpCacheSize = 256u;
struct VpCacheEntry
{
    uint32_t key = 0;
    const VpEntry* entry = nullptr;
};
VpCacheEntry g_vpCache[kVpCacheSize];

const VpEntry& GetVertexProgram(int vs, int decl)
{
    const uint32_t key = ((uint32_t)vs << 8) | (uint32_t)(decl & 0xFF);
    const bool useCache = g_fastDraw.get() != 0;
    VpCacheEntry* ce = nullptr;
    if (useCache)
    {
        ce = &g_vpCache[(key ^ (key >> 8)) & (kVpCacheSize - 1u)];
        if (ce->entry && ce->key == key)
            return *ce->entry;
    }
    std::map<uint32_t, VpEntry>::iterator it = g_vp.find(key);
    const VpEntry& res = (it != g_vp.end()) ? it->second : g_vp.insert(std::make_pair(key, BuildVertexProgram(vs, decl))).first->second;
    if (ce)
    {
        ce->key = key;
        ce->entry = &res;
    }
    return res;
}

} // namespace

uint32_t VertexProgramCount()
{
    uint32_t n = 0;
    for (const auto& kv : g_vp)
        if (kv.second.vp) ++n;
    return n;
}

void SetShadowMapEnabled(bool enabled) { g_shadowMapEnabled = enabled; }
bool IsShadowMapEnabled() { return g_shadowMapEnabled; }
void SetGlobalCubeSlot(uint16_t slot) { g_globalCubeSlot = slot; }

void Release()
{
    // The GPU (and Vita3K's render thread) may still hold draws that use these programs.
    if (gxm::g_tt.ctx)
        sceGxmFinish(gxm::g_tt.ctx);
    SceGxmShaderPatcher* patcher = shaders::Patcher();
    if (patcher)
        for (auto& kv : g_vp)
            if (kv.second.vp)
                sceGxmShaderPatcherReleaseVertexProgram(patcher, kv.second.vp);
    DropDrawMemo();
    g_vp.clear();
    g_psUse.clear();
    for (VpCacheEntry& e : g_vpCache)
        e = VpCacheEntry();
    for (TechCacheEntry& e : g_techCache)
        e.valid = false;
    if (gxm::g_tt.owner)
    {
        if (g_fallbackWhite2D != kNoTextureSlot)
            gxm::g_tt.owner->ReleaseTextureSlot(g_fallbackWhite2D);
        if (g_fallbackWhiteCube != kNoTextureSlot)
            gxm::g_tt.owner->ReleaseTextureSlot(g_fallbackWhiteCube);
        if (g_fallbackBlack2D != kNoTextureSlot)
            gxm::g_tt.owner->ReleaseTextureSlot(g_fallbackBlack2D);
    }
    g_fallbackWhite2D = kNoTextureSlot;
    g_fallbackWhiteCube = kNoTextureSlot;
    g_fallbackBlack2D = kNoTextureSlot;
    g_shadowMapEnabled = false;
    gxm::GpuBlockFree(g_defaultVertexAttr);
    gxm::GpuBlockFree(g_seqIndices);
    gxm::GpuBlockFree(g_quadIndices);
}

// ---------------------------------------------------------------------------------------------------------
// Measurement: shader variants of the main scene and pixel counts
// ---------------------------------------------------------------------------------------------------------
namespace
{
// Which part of the picture a program covers and in how many layers, where nothing counts pixels (Vita3K). 1: all that is
// not blended; else 4 x the number "orig" of a PERFPIX line + 0 opaque, 1 with holes, 2 blended: a tenth of white a layer, the rest black
tune::Tunable g_paint("paint", 0);
tune::Tunable g_flat("flat", 0);           // 1: constant colour no blend/discard, 2: keep blend/mask, 3: keep blend/mask+discard
tune::Tunable g_shadowReads("shadowreads", 9); // 9, 5 (tex2Dproj gather4), 4, 1, 0 (no lookup)
tune::Tunable g_ccopt("ccopt", 1);         // 1: FP -O3 (default)
tune::Tunable g_pixcount("pixcount", 0);
tune::Tunable g_waterDbg("waterdbg", 0);      // bit 2: sZBuffer reads a far value, not the depth surface (retail_water.cpp)
// What reads far everywhere from sZBuffer: a smaller picture, as the texture of the depth surface covers the whole screen, and the dust of
// the tornado (pass 37) and of the wind (pass 12), drawn while the depth is still in the tiles and memory holds that of an earlier
// picture. wind_tank.cpp thins the dust of the wind towards the ground instead.
bool ReadsFarDepth(const QueueItem& item)
{
    return (g_waterDbg.get() & 2) != 0 || (gxm::g_tt.active == kTargetBackBuffer && gxm::RenderScaled()) || item.passKind() == 37u || item.passKind() == 12u;
}
tune::Tunable g_partShadow("partshadow", 1);   // 0: unshadowed variant 6 for scat_part particles
tune::Tunable g_blendShadow("blendshadow", 1); // 0: unshadowed variant 6 for other blended draws but the wheel tracks; 2: as 0, but not the player's vehicle
tune::Tunable g_noWetness("nowetness", 1);     // 1: bNoWetness ground variant when gGlobalWetness <= 0.01
tune::Tunable g_fixAlphaOff("fixalphaoff", 1); // 1: set kAlphaTestOff when diffuse texture minAlpha > alphaRef
tune::Tunable g_halfPs("halfps", 1);           // 1: keep half precision on ground/scat_mesh/scat_part
// Percent of wetness up to which the ground counts as dry. The original mixes in at most a quarter of it as a reflection of the sky,
// so an overcast day (15) shows under 4 %; every step above 1 lets the fast ground shader draw such weather too.
tune::Tunable g_dryWet("drywet", 1);
// src/fast_shaders with directbb=1. 1: ground, 2: objects and vehicles, 4: dust and smoke, 8: plants, 16: wheel tracks,
// 32 (with 2): also riders and other skinned meshes by day, and body panels whose only normal map is that of the damage
tune::Tunable g_fastShade("fastshade", 0);
tune::Tunable g_skinBlend("skinblend", 0); // riders: one blended bone matrix per vertex, not four transforms (kBlendMatrices)
tune::Tunable g_softShadow("softshadow", 0);
tune::Tunable g_softMarks("softmarks", 0); // with softshadow: also on 1: painted ground next to the car, 2: solid objects there (a wooden deck), 3: all in reach of the shadows, 4: vehicles and riders too
// The blurred shadow also on 1: grass, 2: bushes and trees too. With softwide; 42 instructions a pixel instead of 38.
tune::Tunable g_grassSoft("grasssoft", 0);
tune::Tunable g_cardScreen("cardscreen", 1); // 1: additive cards of directbb=1 are screened onto the picture
tune::Tunable g_premultiply("premultiply", 1); // 1: blended meshes of directbb=1 multiply by alpha before the curve
tune::Tunable g_shadowSlices("shadowslices", 4);
tune::Tunable g_groundGloss("groundgloss", 0); // 1: the fast ground shader mirrors the sun like the original's
tune::Tunable g_groundExt("groundext", 0); // 1: roads and other decals of the fast ground shader are as bright by day as the original's
} // namespace
} // namespace gameshader
namespace gxm
{
bool SceneReadsLightBuffer() { return !(postfx::DirectBackBufferEnabled() && (gameshader::g_fastShade.get() & 3) == 3); }
bool SceneHasFastHeadlights() { return postfx::DirectBackBufferEnabled() && (gameshader::g_fastShade.get() & 3) != 0; }
bool g_fastHeadlights = false;
void SetFastHeadlights(bool on) { g_fastHeadlights = on; }
bool SceneHasGroundGloss()
{
    return gameshader::g_groundGloss.get() > 0 && gameshader::g_groundExt.get() > 0 && postfx::DirectBackBufferEnabled() && (gameshader::g_fastShade.get() & 1) != 0;
}
static float g_glossShown = 0.0f;
void SetGroundGloss(float shown) { g_glossShown = shown; }
float GroundGloss() { return g_glossShown; }
} // namespace gxm
namespace gameshader
{
namespace
{
bool g_drawDry = true;
bool g_programInterim = false; // MainSceneProgram gave a program that is there in place of the right one, which is still being read
uint8_t g_drawShaderTier = 0u;
bool g_drawOutsideBeam = false;
bool g_drawFarBeam = false;

// The program variant of a draw of the main scene with the present settings. PrebuildShaders asks the same function, so
// that the pre-built cache holds what the draws will want.
shaders::PixelVariant MainSceneVariant(bool opaque, bool dry, uint8_t tier, bool directBb)
{
    shaders::PixelVariant v;
    v.opaque = opaque;
    v.shadowReads = g_shadowReads.get();
    v.optimize = (g_ccopt.get() & 1) != 0;
    v.noWetness = g_noWetness.get() > 0 && dry;
    v.halfPs = g_halfPs.get() > 0;
    v.tier = tier;
    v.directBb = directBb;
    v.fast = static_cast<uint8_t>(g_fastShade.get() & 63);
    v.oneShadowSlice = g_shadowSlices.get() == 1;
    v.softShadow = g_softShadow.get() > 0;
    v.softWide = postfx::SoftShadowTarget() != kNoTarget;
    v.headlights = gxm::g_fastHeadlights;
    v.headPlants = HeadlightsOnPlants();
    v.skinBlend = g_skinBlend.get() > 0;
    v.fullExtinction = g_groundExt.get() > 0;
    return v;
}

} // namespace
} // namespace gameshader
namespace gxm
{
uint32_t g_beamDraws[2] = {}; // headcull: draws that have a night form, and of those the ones that took it
} // namespace gxm
void TakeHeadlightDrawCounts(uint32_t* all, uint32_t* lit)
{
    *all = gxm::g_beamDraws[0];
    *lit = gxm::g_beamDraws[1];
    gxm::g_beamDraws[0] = gxm::g_beamDraws[1] = 0u;
}
namespace gameshader
{
namespace
{

// The program of a draw of the main scene in place of `ps`, or -1. A fast pair also replaces the vertex program.
// kLateProgram: it is still being read, the draw is left out of this picture.
int MainSceneProgram(int ps, int* vs, bool opaque, bool dry, uint8_t tier, bool directBb, bool flatTracks = false,
                     bool screen = false, bool outsideBeam = false, bool farBeam = false, bool* premultiplied = nullptr,
                     bool softBlend = false, bool haze = false)
{
    shaders::PixelVariant v = MainSceneVariant(opaque, dry, tier, directBb);
    const bool counted = v.headlights && HeadlightCullState().on;
    v.headlights = v.headlights && !outsideBeam;
    v.headNear = v.headlights && !farBeam;
    v.flatTracks = flatTracks;
    v.screen = screen;
    v.premultiplied = premultiplied && *premultiplied;
    v.softBlend = softBlend;
    v.haze = haze;
    v.gloss = v.fullExtinction && gxm::GroundGloss() > 0.0f;
    // PrebuildShaders lists only the programs of the display for Performance and Quality: an off-screen one in these presets is
    // a program the player's cache does not have. The line says "shader MISS", so tools/check_fuel_ingame.py fails on it.
    static tune::Tunable quality("quality", tune::kQualityPerformance);
    if (!directBb && quality.get() != tune::kQualityOriginal && postfx::DirectBackBufferEnabled())
    {
        static bool logged = false;
        if (!logged)
            FUELGX_LOG("shader MISS not listed: an off-screen program in Performance or Quality (ps %d, target %d)\n", ps,
                       (int)gxm::g_tt.active);
        logged = true;
    }
    // The answer for a pair of programs never changes, but finding it compares the names of all defines of both.
    struct Known
    {
        uint64_t key = ~0ull;
        int32_t ps = -1, vs = -1;
        bool night = false; // the pair has a night form (only looked up with headcull)
        bool premultiplied = false;
        uint8_t rest = 0u; // haze, skinBlend, gloss, fullExtinction and the foam of a lake: the key has no bit left
    };
    static Known table[1024]; // direct mapped
    const uint64_t key = static_cast<uint64_t>(static_cast<uint16_t>(ps)) << 48 |
                         static_cast<uint64_t>(static_cast<uint16_t>(*vs)) << 32 | (v.opaque ? 1u : 0u) |
                         (v.optimize ? 2u : 0u) | (v.noWetness ? 4u : 0u) | (v.halfPs ? 8u : 0u) | (v.directBb ? 16u : 0u) |
                         (v.oneShadowSlice ? 32u : 0u) | (v.softShadow ? 64u : 0u) | (v.fast & 7u) << 7 | (v.fast & 24u) << 17 |
                         (v.flatTracks ? 1u << 22 : 0u) | (v.headlights ? 1u << 23 : 0u) | (v.screen ? 1u << 24 : 0u) |
                         (counted ? 1u << 25 : 0u) | (v.premultiplied ? 1u << 26 : 0u) | (v.headNear ? 1u << 27 : 0u) |
                         (v.softBlend ? 1u << 28 : 0u) | (v.softWide ? 1u << 29 : 0u) | (v.fast & 32u) << 25 | (v.headPlants ? 1u << 31 : 0u) |
                         (v.tier & 3u) << 10 | (static_cast<uint32_t>(v.shadowReads) & 0xFFu) << 12;
    const uint8_t rest = static_cast<uint8_t>((haze ? 1u : 0u) | (v.skinBlend ? 2u : 0u) | (v.gloss ? 4u : 0u) | (v.fullExtinction ? 8u : 0u) |
                                              (v.tier & kShaderTierFoam ? 16u : 0u));
    Known& known = table[(key + rest) * 0x9E3779B97F4A7C15ull >> 54];
    if (known.key != key || known.rest != rest)
    {
        if (!shaders::Stats().registered)
            return -1; // still loading
        int32_t fastPs, fastVs;
        bool fast = v.fast != 0u && *vs >= 0 && shaders::GetFastPair((uint32_t)ps, (uint32_t)*vs, v, &fastPs, &fastVs);
        const bool waits = fast && fastPs == shaders::kLateProgram && v.gloss;
        if (waits) // the ground without its gloss until the program is read, not a picture without ground
        {
            g_programInterim = true;
            v.gloss = false;
            fast = shaders::GetFastPair((uint32_t)ps, (uint32_t)*vs, v, &fastPs, &fastVs);
        }
        if (fast)
        {
            if (fastPs == shaders::kLateProgram)
                return shaders::kLateProgram;
            shaders::PixelVariant other = v;
            other.headlights = !v.headlights;
            int32_t otherPs, otherVs = fastVs;
            const bool night = counted && shaders::GetFastPair((uint32_t)ps, (uint32_t)*vs, other, &otherPs, &otherVs) &&
                               otherVs != fastVs;
            if (night && otherVs == shaders::kLateProgram)
                return shaders::kLateProgram;
            bool premult = false;
            if (v.premultiplied)
            {
                shaders::PixelVariant plain = v;
                plain.premultiplied = false;
                int32_t plainPs, plainVs;
                premult = shaders::GetFastPair((uint32_t)ps, (uint32_t)*vs, plain, &plainPs, &plainVs) && plainPs != fastPs;
                if (premult && plainPs == shaders::kLateProgram)
                    return shaders::kLateProgram;
            }
            known = {key, fastPs, fastVs, night, premult, waits ? static_cast<uint8_t>(0xFFu) : rest};
        }
        else
        {
            const int32_t variant = shaders::GetPixelVariant((uint32_t)ps, v);
            if (variant == shaders::kLateProgram)
                return variant;
            known = {key, variant, *vs, false, false, rest};
        }
    }
    if (known.night)
    {
        ++gxm::g_beamDraws[0];
        gxm::g_beamDraws[1] += outsideBeam ? 0u : 1u;
    }
    *vs = known.vs;
    if (premultiplied)
        *premultiplied = known.premultiplied;
    return known.ps;
}

constexpr uint32_t kPixSlots = 1024u, kPixCores = 4u;
struct PixEntry
{
    int origPs;
    int ps;
    uint32_t category, flags, variant;
    uint64_t draws, triangles;
};
std::vector<PixEntry> g_pix;
std::map<uint64_t, uint32_t> g_pixIndex;
gxm::GpuBlock g_pixBlock;
std::atomic<bool> g_pixPause{false};

uint32_t PixSlot(int origPs, int ps, uint32_t category, uint32_t flags, uint32_t variant, uint32_t triangles)
{
    const uint32_t cls = (flags & (flag::kBlend | flag::kAlphaTestOff | flag::kColorRGB | flag::kColorAlpha | flag::kDepthWrite));
    const uint64_t key = (uint64_t)(uint32_t)ps << 32 | (uint64_t)category << 24 | cls;
    std::map<uint64_t, uint32_t>::iterator it = g_pixIndex.find(key);
    if (it == g_pixIndex.end())
    {
        if (g_pix.size() >= kPixSlots)
            return kPixSlots - 1u;
        it = g_pixIndex.emplace(key, (uint32_t)g_pix.size()).first;
        g_pix.push_back({origPs, ps, category, flags, variant, 0u, 0u});
    }
    ++g_pix[it->second].draws;
    g_pix[it->second].triangles += triangles;
    return it->second;
}
} // namespace

shaders::PrebuildStats PrebuildShaders(uint32_t maxCompiles, const char* listPath, int lastQuality, shaders::PrebuildMode mode)
{
    static tune::Tunable quality("quality", tune::kQualityPerformance);
    const int before = quality.get();
    std::vector<shaders::PixelVariant> variants(1);
    variants[0].opaque = true; // off-screen draws: GetOpaquePixelProgram
    postfx::Config cfg = postfx::GetConfig();
    cfg.toneMappingEnabled = true; // as in the game
    postfx::SetConfig(cfg);
    postfx::CreatePrograms();
    for (int preset = tune::kQualityPerformance; preset <= lastQuality; ++preset)
    {
        tune::ApplyQualityPreset(preset);
        const size_t first = variants.size();
        // The picture on the display is drawn directly or through the post effects.
        const bool directBb = postfx::DirectBackBufferEnabled();
        for (uint32_t i = 0; i < 32u; ++i) // the upper half: with the headlights
        {
            shaders::PixelVariant v = MainSceneVariant((i & 1u) != 0u, (i & 2u) != 0u, static_cast<uint8_t>((i >> 2) & 3u), directBb);
            v.headlights = v.headPlants = i >= 16u;
            v.haze = v.skinBlend = true; // also with carhaze and skinblend 0, or a console that tries it would compile them on the way
            variants.push_back(v);
            if (v.headlights) // the ground near the lamps
            {
                v.headNear = true;
                variants.push_back(v);
            }
        }
        static tune::Tunable trackCheap("trackcheap", 0);
        for (size_t i = variants.size() - 32u, end = i + 16u; trackCheap.get() > 0 && i < end; ++i)
        {
            shaders::PixelVariant flat = variants[i];
            flat.flatTracks = true;
            variants.push_back(flat);
        }
        // Ground: without groundext, with it, and with groundgloss too. Also with both 0, or a console that tries them would compile
        // the programs on the way.
        for (size_t i = first, end = variants.size(); i < end; ++i)
        {
            variants[i].fullExtinction = false;
            shaders::PixelVariant ground = variants[i];
            ground.fullExtinction = true;
            variants.push_back(ground);
            ground.gloss = true;
            variants.push_back(ground);
        }
        // The cheap lake with foam, without and with the glint; also with lakefoam 0, for the same reason. Original has no cheap lake.
        for (const uint8_t tier : {3u, 1u})
        {
            if (preset == tune::kQualityOriginal)
                break;
            shaders::PixelVariant lake = MainSceneVariant(true, false, static_cast<uint8_t>(tier | kShaderTierFoam), directBb);
            lake.haze = lake.skinBlend = true;
            variants.push_back(lake);
        }
    }
    const shaders::PrebuildStats s =
        shaders::PrebuildVariants(variants.data(), static_cast<uint32_t>(variants.size()), maxCompiles, listPath, mode);
    tune::ApplyQualityPreset(before);
    FUELGX_LOG("shader prebuild: %s, %u wanted, %u present, %u compiled, %u failed, %u missing\n",
               s.complete ? "complete" : "to be continued", (unsigned)s.wanted, (unsigned)s.present, (unsigned)s.compiled,
               (unsigned)s.failed, (unsigned)s.missing);
    return s;
}

void PixelCountBeforeScene(SceGxmContext* context)
{
    if (g_pixcount.get() > 0 && g_pixBlock.base)
    {
        const int rc = sceGxmSetVisibilityBuffer(context, g_pixBlock.base, kPixSlots * 4u);
        if (rc < 0)
            FUELGX_LOG("FAIL sceGxmSetVisibilityBuffer -> 0x%08X\n", (unsigned)rc);
    }
}

void PixelCountBegin()
{
    if (!g_pixBlock.base &&
        !gxm::GpuBlockAlloc(g_pixBlock, FUELGX_MEM_LPDDR, kPixSlots * 4u * kPixCores, 4096, SCE_GXM_MEMORY_ATTRIB_RW))
        return;
    FinishSubmit();
    sceGxmFinish(gxm::g_tt.ctx);
    memset(g_pixBlock.base, 0, kPixSlots * 4u * kPixCores);
    g_pix.clear();
    g_pixIndex.clear();
}

void PixelCountPause(bool pause) { g_pixPause = pause; }

void PixelCountReport(const char* segment, uint32_t frames)
{
    if (!g_pixBlock.base || !frames)
        return;
    FinishSubmit();
    sceGxmFinish(gxm::g_tt.ctx);
    const uint32_t* counts = static_cast<const uint32_t*>(g_pixBlock.base);
    std::vector<std::pair<uint64_t, uint32_t>> order;
    for (uint32_t i = 0; i < g_pix.size(); ++i)
    {
        uint64_t n = 0;
        for (uint32_t c = 0; c < kPixCores; ++c)
            n += counts[c * kPixSlots + i];
        order.push_back({n, i});
    }
    std::sort(order.rbegin(), order.rend());
    static const char* const kClass[3] = {"opaque", "discard", "blended"};
    uint64_t total[3][kGeometryCategoryCount][3] = {}; // pixels, draws, triangles
    uint64_t susAlphaOn[3] = {}, susPartialMask[3] = {}, susNativeClip[3] = {}, susBlendTerrain[3] = {};
    for (size_t r = 0; r < order.size(); ++r)
    {
        const PixEntry& e = g_pix[order[r].second];
        const shaders::ProgramInfo* p = shaders::Program((uint32_t)e.ps);
        const bool discard = p && p->program && sceGxmProgramIsDiscardUsed(p->program);
        const uint8_t mask = ColorMaskFromFlags(e.flags);
        const bool blend = (e.flags & flag::kBlend) != 0u;
        const bool partialMask = (mask != kMaskAll && mask != 0u);
        const int cls = (blend || partialMask) ? 2 : discard ? 1 : 0;
        total[cls][e.category][0] += order[r].first;
        total[cls][e.category][1] += e.draws;
        total[cls][e.category][2] += e.triangles;
        if (!blend && !(e.flags & flag::kAlphaTestOff) && discard)
        {
            susAlphaOn[0] += order[r].first;
            susAlphaOn[1] += e.draws;
            susAlphaOn[2] += e.triangles;
        }
        if (!blend && partialMask)
        {
            susPartialMask[0] += order[r].first;
            susPartialMask[1] += e.draws;
            susPartialMask[2] += e.triangles;
        }
        if ((e.flags & flag::kAlphaTestOff) && discard)
        {
            susNativeClip[0] += order[r].first;
            susNativeClip[1] += e.draws;
            susNativeClip[2] += e.triangles;
        }
        if (blend && e.category == static_cast<uint32_t>(GeometryCategory::Terrain))
        {
            susBlendTerrain[0] += order[r].first;
            susBlendTerrain[1] += e.draws;
            susBlendTerrain[2] += e.triangles;
        }
        if (r >= 120)
            continue;
        const char* key = "?";
        for (uint32_t i = 0; i < shaders::RequestCount(); ++i)
        {
            const shaders::RequestInfo* q = shaders::Request(i);
            if (q && q->program == e.origPs)
            {
                key = q->key;
                break;
            }
        }
        uint32_t nSamp = 0;
        if (p && p->program)
        {
            const uint32_t pc = sceGxmProgramGetParameterCount(p->program);
            for (uint32_t pi = 0; pi < pc; ++pi)
                if (sceGxmProgramParameterGetCategory(sceGxmProgramGetParameter(p->program, pi)) ==
                    SCE_GXM_PARAMETER_CATEGORY_SAMPLER)
                    ++nSamp;
        }
        FUELGX_LOG(
            "PERFPIX %s top %u orig=%d ps=%d %s %s pixels=%u draws=%u tris=%u mask=0x%X blend=%d zwrite=%d disc=%d alphaOff=%d samp=%u gxp=%u %s\n",
            segment, (unsigned)r, e.origPs, e.ps, GeometryCategoryName((GeometryCategory)e.category), kClass[cls],
            (unsigned)(order[r].first / frames), (unsigned)(e.draws / frames), (unsigned)(e.triangles / frames),
            (unsigned)mask, blend ? 1 : 0, ((e.flags & flag::kDepthTest) && (e.flags & flag::kDepthWrite)) ? 1 : 0,
            discard ? 1 : 0, (e.flags & flag::kAlphaTestOff) ? 1 : 0, (unsigned)nSamp,
            p ? (unsigned)p->gxpBytes : 0u, key);
    }
    for (int c = 0; c < 3; ++c)
        for (uint32_t k = 0; k < kGeometryCategoryCount; ++k)
            if (total[c][k][1])
                FUELGX_LOG("PERFPIX %s total %s %s pixels=%u draws=%u tris=%u\n", segment, kClass[c],
                           GeometryCategoryName((GeometryCategory)k), (unsigned)(total[c][k][0] / frames),
                           (unsigned)(total[c][k][1] / frames), (unsigned)(total[c][k][2] / frames));
    FUELGX_LOG(
        "PERFPIX %s suspect alphaTestOn=%u/%u/%u partialMask=%u/%u/%u nativeClip=%u/%u/%u blendTerrain=%u/%u/%u\n",
        segment, (unsigned)(susAlphaOn[0] / frames), (unsigned)(susAlphaOn[1] / frames),
        (unsigned)(susAlphaOn[2] / frames), (unsigned)(susPartialMask[0] / frames),
        (unsigned)(susPartialMask[1] / frames), (unsigned)(susPartialMask[2] / frames),
        (unsigned)(susNativeClip[0] / frames), (unsigned)(susNativeClip[1] / frames),
        (unsigned)(susNativeClip[2] / frames), (unsigned)(susBlendTerrain[0] / frames),
        (unsigned)(susBlendTerrain[1] / frames), (unsigned)(susBlendTerrain[2] / frames));
}

// ---------------------------------------------------------------------------------------------------------
// Draw
// ---------------------------------------------------------------------------------------------------------
DrawOutcome Draw(const DrawRequest& r)
{
    using namespace gxm;
    DrawOutcome o;
    SceGxmContext* ctx = g_tt.ctx;
    if (!ctx || g_tt.active < 0 || !g_tt.t[g_tt.active].sceneOpen)
    {
        o.status = DrawStatus::NoScene;
        return o;
    }
    int vsProg = r.vsProgram;
    int psProg = r.psProgram;
    int fragmentVariant = r.fragmentVariant;
    const bool mainScene = g_tt.active == static_cast<int>(kTargetMain) || g_tt.active == static_cast<int>(kTargetBackBuffer);
    const bool directBb = postfx::DirectBackBufferEnabled() && g_tt.active == static_cast<int>(kTargetBackBuffer);
    int replaced = -1;
    if (mainScene && psProg >= 0)
    {
        if (g_paint.get() > 0)
            replaced = shaders::GetPaintPixelProgram(g_paint.get() == 1 ? 0 : 1);
        else if (g_flat.get() > 0)
        {
            if (g_flat.get() == 3)
            {
                int effPs = psProg;
                if ((r.packedFlags & flag::kAlphaTestOff) != 0)
                {
                    const int opaquePs = shaders::GetOpaquePixelProgram((uint32_t)psProg);
                    if (opaquePs >= 0)
                        effPs = opaquePs;
                }
                const shaders::ProgramInfo* ep = shaders::Program((uint32_t)effPs);
                const bool hasDiscard = ep && ep->program && sceGxmProgramIsDiscardUsed(ep->program);
                replaced = hasDiscard ? shaders::GetFlatDiscardPixelProgram() : shaders::GetFlatPixelProgram();
            }
            else
            {
                replaced = shaders::GetFlatPixelProgram();
                if (replaced >= 0 && g_flat.get() == 1)
                    fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaOne, flag::kDefault);
            }
        }
        else
            replaced = MainSceneProgram(psProg, &vsProg, (r.packedFlags & flag::kAlphaTestOff) != 0, g_drawDry,
                                        g_drawShaderTier, directBb, false, false, g_drawOutsideBeam,
                                        g_drawFarBeam);
    }
    if (replaced == shaders::kLateProgram)
        return o;
    if (replaced >= 0)
        psProg = replaced;
    else if ((r.packedFlags & flag::kAlphaTestOff) != 0 && psProg >= 0)
    {
        const int opaquePs = shaders::GetOpaquePixelProgram((uint32_t)psProg);
        if (opaquePs >= 0)
            psProg = opaquePs;
    }
    const shaders::ProgramInfo* vsI = shaders::Program((uint32_t)vsProg);
    const shaders::ProgramInfo* psI = shaders::Program((uint32_t)psProg);
    if (vsProg < 0 || psProg < 0 || !vsI || !psI || vsI->stage != 0 || psI->stage != 1 || !r.geometry.indices ||
        !r.geometry.indexCount)
    {
        o.status = DrawStatus::BadProgram;
        return o;
    }
    perf::Mark(perf::kSecQueue);
    const VpEntry& ve = GetVertexProgram(vsProg, r.decl);
    if (!ve.vp)
    {
        o.status = ve.status == DrawStatus::Ok ? DrawStatus::BadProgram : ve.status;
        o.gxmCode = ve.code;
        memcpy(o.detail, ve.detail, sizeof(o.detail));
        return o;
    }
    for (int s = 0; s < kMaxStreams; ++s)
        if ((ve.streamMask & (1u << s)) && !r.geometry.stream[s])
        {
            o.status = DrawStatus::MissingStream;
            return o;
        }
    const void* defAttr = nullptr;
    if (ve.defaultStream >= 0)
    {
        defAttr = EnsureDefaultVertexAttr();
        if (!defAttr)
        {
            o.status = DrawStatus::MissingStream;
            return o;
        }
    }
    SceGxmOutputRegisterFormat outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4;
    if (g_tt.t[g_tt.active].color == TargetColorFormat::F32_R)
        outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT;
    else if (g_tt.t[g_tt.active].color == TargetColorFormat::F16x4)
        outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4;
    else if (g_tt.t[g_tt.active].color == TargetColorFormat::U16_R)
        outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_USHORT2;
    else if (g_tt.t[g_tt.active].color == TargetColorFormat::F16_R)
        outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF2;
    SceGxmFragmentProgram* fp =
        shaders::GetFragmentProgramEx((uint32_t)psProg, (uint32_t)vsProg, fragmentVariant, outFmt);
    if (!fp)
    {
        o.status = DrawStatus::FragmentProgramFail;
        return o;
    }

    // Uniform accounting (what the pixel program declares that the name table does not feed).
    const PsUse& use = PixelProgramUse(psProg, *psI);
    o.unmappedUniforms += use.unmappedUniforms;
    o.noDataUniforms += use.noDataUniforms;

    perf::Mark(perf::kSecPrograms);
    // Within a run of queued items the context still has what the previous draw set.
    ContextCache& cc = g_contextCache;
    const uint32_t run = ItemStateRunSerial();
    if (run == 0u || cc.run != run)
    {
        cc = ContextCache();
        cc.run = run;
    }
    ApplyContextRenderFlags(ctx, cc, r.packedFlags, ClipYFlipped());
    if (cc.vp != ve.vp)
        sceGxmSetVertexProgram(ctx, ve.vp);
    if (cc.fp != fp)
        sceGxmSetFragmentProgram(ctx, fp);
    cc.vp = ve.vp;
    cc.fp = fp;

    // Textures per sampler name.
    LodBiasUniform lodBias[kContextUnits];
    uint32_t lodBiasCount = 0;
    for (size_t k = 0; k < use.samplers.size(); ++k)
    {
        const PsSampler& p = use.samplers[k];
        uint16_t slot = kNoTextureSlot;
        gxm::SamplerState state;
        bool given = false;
        for (uint32_t i = 0; i < r.textureCount; ++i)
            if (r.textures[i].sampler && strcmp(r.textures[i].sampler, p.name) == 0)
            {
                slot = r.textures[i].slot;
                state = r.textures[i].state;
                given = true;
                break;
            }
        if (!given)
        {
            slot = p.cube ? r.defaultTextureCube : r.defaultTexture2D;
            if (slot != kNoTextureSlot)
                ++o.defaultedSamplers;
        }
        if (p.lodBias && lodBiasCount < kContextUnits)
            lodBias[lodBiasCount++] = {p.lodBias, state.lodBias + ExtraLodBias()};
        ContextCache::Unit* unit = p.resourceIndex < kContextUnits ? &cc.unit[p.resourceIndex] : nullptr;
        if (unit && slot != kNoTextureSlot && unit->slot == slot && memcmp(&unit->state, &state, sizeof(state)) == 0)
            continue;
        const bool bound = slot != kNoTextureSlot && BindFragmentTexture(ctx, p.resourceIndex, slot, state);
        if (!bound)
            ++o.unboundSamplers;
        if (unit)
        {
            unit->slot = bound ? slot : kNoTextureSlot;
            unit->state = state;
        }
    }

    perf::Mark(perf::kSecState);
    if (!UploadUniformsForDraw(ctx, vsI->program, psI->program, r.packedFlags, lodBias, lodBiasCount, vsI->cBlocks))
    {
        o.status = DrawStatus::UniformFail;
        return o;
    }
    perf::Mark(perf::kSecUniforms);
    for (int s = 0; s < kMaxStreams; ++s)
        if ((ve.streamMask & (1u << s)) && cc.stream[s] != r.geometry.stream[s])
        {
            sceGxmSetVertexStream(ctx, (unsigned)s, r.geometry.stream[s]);
            cc.stream[s] = r.geometry.stream[s];
        }
    if (defAttr && cc.stream[ve.defaultStream] != defAttr)
    {
        sceGxmSetVertexStream(ctx, (unsigned)ve.defaultStream, defAttr);
        cc.stream[ve.defaultStream] = defAttr;
    }
    const bool counting = mainScene && g_pixcount.get() > 0 && !g_pixPause.load(std::memory_order_relaxed) && g_pixBlock.base;
    if (counting)
    {
        const uint32_t slot = PixSlot(r.psProgram, psProg, g_drawCategory, r.packedFlags, (uint32_t)fragmentVariant,
                                      r.geometry.primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? r.geometry.indexCount / 3u
                                                                                          : r.geometry.indexCount - 2u);
        sceGxmSetFrontVisibilityTestIndex(ctx, slot);
        sceGxmSetBackVisibilityTestIndex(ctx, slot);
        sceGxmSetFrontVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
        sceGxmSetBackVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
        sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
        sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
    }
    const int rc = sceGxmDraw(ctx, r.geometry.primitive, SCE_GXM_INDEX_FORMAT_U16, r.geometry.indices, r.geometry.indexCount);
    if (counting)
    {
        sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
        sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
    }
    perf::Mark(perf::kSecDraw);
    const uint32_t triangles = r.geometry.primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? r.geometry.indexCount / 3u
                                                                                   : r.geometry.indexCount - 2u;
    ++g_geometryStats.draws;
    g_geometryStats.triangles += triangles;
    ++g_geometryStats.categoryDraws[g_drawCategory];
    g_geometryStats.categoryTriangles[g_drawCategory] += triangles;
    if (g_drawCategory == static_cast<uint32_t>(GeometryCategory::Shadow))
        perf::Count(g_drawTested ? perf::kCntShadowTested : perf::kCntShadowSolid, triangles);
    if (g_drawShadowRecv)
    {
        ++g_geometryStats.shadowRecvDraws;
        g_geometryStats.shadowRecvTriangles += triangles;
    }
    if (rc < 0)
    {
        o.status = DrawStatus::DrawFail;
        o.gxmCode = rc;
        FUELGX_LOG("FAIL gameshader::Draw: sceGxmDraw(vs %d, ps %d, decl %d) -> 0x%08X\n", r.vsProgram, psProg, r.decl, (unsigned)rc);
    }
    return o;
}

namespace
{

// The technique table draws the ground without its road decal (bNoDecal). Resolves the matching precompiled request with decal,
// for ground that has a diffuse map.
int GroundDecalProgram(int psRequest, int psProgram)
{
    static std::vector<int> known; // psRequest -> program (-2 = uncached)
    if (psRequest >= 0 && static_cast<size_t>(psRequest) < known.size() && known[static_cast<size_t>(psRequest)] != -2)
        return known[static_cast<size_t>(psRequest)];
    int program = psProgram;
    if (const shaders::RequestInfo* plain = shaders::Request(static_cast<uint32_t>(psRequest)))
    {
        std::string key = plain->key;
        const size_t at = key.find("#bNoDecal");
        if (at != std::string::npos)
            key.erase(at, strlen("#bNoDecal"));
        for (uint32_t i = 0; i < shaders::RequestCount(); ++i)
        {
            const shaders::RequestInfo* r = shaders::Request(i);
            if (r && r->stage == plain->stage && r->program >= 0 && key == r->key)
            {
                program = r->program;
                break;
            }
        }
    }
    if (psRequest >= 0)
    {
        if (static_cast<size_t>(psRequest) >= known.size())
            known.resize(static_cast<size_t>(psRequest) + 1u, -2);
        known[static_cast<size_t>(psRequest)] = program;
    }
    return program;
}

} // namespace

namespace
{
// 1: what a draw asks for is looked up among the draws before it (draw_memo.h) instead of being worked out anew. 2: worked out all the
// same and compared, a difference is a line "FAIL drawmemo". 3: as 2, but nothing ends an answer; that has to complain.
tune::Tunable g_drawMemo("drawmemo", 0);
constexpr uint32_t kMemoEntries = 1024u;
drawmemo::Table<kMemoEntries> g_memo;
std::atomic<uint32_t> g_memoDrops{0u};

// These depend on the moment and are looked up for every draw.
bool OfTheMoment(SamplerKind kind)
{
    return (kind >= kSampGlobalCube && kind <= kSampLightBuffer) || (kind >= kSampShadowMap && kind <= kSampShadowSoft);
}

bool KeepTexture(uint32_t sampler, uint16_t slot, const gxm::SamplerState& st, drawmemo::Answer* a)
{
    if (a->textures == drawmemo::kTextures || sampler > 0xFFu)
        return false;
    drawmemo::Texture& t = a->texture[a->textures++];
    t.slot = slot;
    t.serial = gxm::TextureSlotSerials()[slot];
    t.sampler = static_cast<uint8_t>(sampler);
    t.minFilter = static_cast<uint8_t>(st.minFilter);
    t.magFilter = static_cast<uint8_t>(st.magFilter);
    t.mipFilter = static_cast<uint16_t>(st.mipFilter);
    t.addrU = static_cast<uint8_t>(st.addrU);
    t.addrV = static_cast<uint8_t>(st.addrV);
    t.lodBias = st.lodBias;
    return true;
}

void KeepAnswer(int memo, const drawmemo::Question& q, uint32_t hash, const drawmemo::Answer& a, const drawmemo::Answer* before)
{
    if (memo >= 2 && before && !(*before == a))
    {
        static uint32_t wrong = 0u;
        if (LogThis(++wrong))
            FUELGX_LOG("FAIL drawmemo: shader %u, pixel %u for %u, flags %x for %x, textures %u for %u (%u times)\n",
                       (unsigned)(q.w[11] & 0xFFFFu), (unsigned)before->pixel, (unsigned)a.pixel, (unsigned)before->flags, (unsigned)a.flags,
                       (unsigned)before->textures, (unsigned)a.textures, (unsigned)wrong);
    }
    if (memo != 3 || !before)
        g_memo.Store(q, hash, a);
}

// What holds for a whole picture. Something else than before, or a pause: every answer goes.
void DropMemoOnChange(uint32_t run, bool ignore)
{
    static uint32_t lastRun = 0u;
    if (run == lastRun)
        return;
    lastRun = run;
    static uint64_t lastTime = 0u;
    const uint64_t now = sceKernelGetProcessTimeWide();
    const bool pause = now - lastTime > 1000000u; // a place was loaded, or the console slept
    lastTime = now;
    const uint32_t scene[] = {
        tune::Generation().load(), g_memoDrops.load(std::memory_order_acquire), static_cast<uint32_t>(postfx::DirectBackBufferEnabled()),
        static_cast<uint32_t>(g_shadowMapEnabled && IsTargetValid(kTargetShadowAtlas)), static_cast<uint32_t>(gxm::g_fastHeadlights),
        static_cast<uint32_t>(HeadlightCullState().on), static_cast<uint32_t>(HeadlightsOnPlants()),
        static_cast<uint32_t>(postfx::SoftShadowTarget()), static_cast<uint32_t>(shaders::Stats().registered),
        static_cast<uint32_t>(gxm::RenderWidth())};
    static uint32_t before[sizeof(scene) / sizeof(scene[0])] = {};
    if ((pause || memcmp(before, scene, sizeof(scene)) != 0) && !ignore)
        g_memo.Drop();
    memcpy(before, scene, sizeof(scene));
}

// The tunable, or 0 for a draw that is always worked out. The question holds everything DrawQueuedItem reads to choose programs, flags
// and textures, except what DropMemoOnChange watches and the textures of the moment.
int AskMemo(const QueueDrawInfo& info, const EngineMesh& mesh, const uint8_t* mat, uint32_t materialFlags, uint32_t materialBits,
            drawmemo::Question* q, uint32_t* hash)
{
    const int memo = g_drawMemo.get();
    const uint32_t run = memo > 0 ? gxm::ItemStateRunSerial() : 0u;
    const QueueItem& item = *info.item;
    if (run == 0u || !mat || info.passOverride != 0 || item.kind() == 0x15u || gxm::AfterPostFx(item) || g_paint.get() > 0 ||
        g_flat.get() > 0 || g_fastDraw.get() == 0)
        return 0;
    DropMemoOnChange(run, memo == 3);
    float opacity;
    memcpy(&opacity, mat + bitmap::kMatOffFade, 4u);
    uint32_t* w = q->w;
    w[0] = materialFlags;
    w[1] = materialBits | static_cast<uint32_t>(item.variant()) << 16 | static_cast<uint32_t>(item.passKind()) << 24;
    memcpy(&w[2], mat + bitmap::kMatOffTextureHandle0, 32u);
    w[10] = (opacity >= 0.999f ? 1u : 0u) | (g_drawDry ? 2u : 0u) | (info.outsideBeam ? 4u : 0u) | (info.farBeam ? 8u : 0u) |
            (info.haze ? 16u : 0u) | (gxm::GroundGloss() > 0.0f ? 32u : 0u) | static_cast<uint32_t>(info.shaderTier) << 8 |
            static_cast<uint32_t>(mesh.smokeBlend != 0u) << 16 | static_cast<uint32_t>(info.category) << 24;
    w[11] = mesh.shaderId | static_cast<uint32_t>(static_cast<uint8_t>(gxm::g_tt.active)) << 16 |
            static_cast<uint32_t>(static_cast<uint8_t>(info.target)) << 24;
    w[12] = item.featureMaskOr() | static_cast<uint32_t>(item.featureMaskAnd()) << 16;
    w[13] = item.renderFlags() | static_cast<uint32_t>(item.lightCount()) << 16;
    w[14] = item.sortA() | static_cast<uint32_t>(item.sortB()) << 8 | static_cast<uint32_t>(item.sortC()) << 16 |
            (gxm::g_tt.active >= 0 ? static_cast<uint32_t>(gxm::g_tt.t[gxm::g_tt.active].color) << 24 : 0u);
    w[15] = item.specialBitmap(2);
    w[16] = item.specialBitmap(3);
    for (int i = 0; i < 6; ++i)
        w[17 + i] = item.specialBitmap(7 + i);
    *hash = q->Hash();
    return memo;
}
} // namespace

void DropDrawMemo() { g_memoDrops.fetch_add(1u, std::memory_order_release); }

bool DrawQueuedItem(const QueueDrawInfo& info, DrawOutcome* lastOutcome)
{
    using namespace gxm;
    if (lastOutcome)
        *lastOutcome = DrawOutcome();
    // 1. Skip markers, null items and passKind == 2 (0x00854BC0).
    if (info.marker || !info.item || info.item->passKind() == 2)
        return true;

    // 2. Validate EngineMesh record.
    const EngineMesh* mesh = reinterpret_cast<const EngineMesh*>(static_cast<uintptr_t>(info.item->mesh()));
    if (!mesh || !mesh->stream0 || mesh->primCount == 0)
        return true;

    perf::Mark(perf::kSecQueue);
    g_drawCategory = static_cast<uint32_t>(info.target == kTargetShadowAtlas ? GeometryCategory::Shadow
                                           : info.category == static_cast<uint8_t>(kPlayerVehicleCategory)
                                               ? GeometryCategory::Vehicle
                                               : static_cast<GeometryCategory>(info.category));
    g_drawShadowRecv = info.target != kTargetShadowAtlas && (info.item->variant() & 7u) == 7u &&
                       g_shadowMapEnabled && IsTargetValid(kTargetShadowAtlas);

    // 3. Make the item's snapshotted state blocks live (RunQueues ends the run) and read material fields.
    const bool shadowPass = (info.target == kTargetShadowAtlas);
    g_drawTested = (info.item->renderFlags() & flag::kAlphaTestOff) == 0;
    ApplyItemState(*info.item, shadowPass);
    perf::Mark(perf::kSecApply);
    const uint8_t* mat = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(info.item->material()));
    if (!mat)
        mat = reinterpret_cast<const uint8_t*>(DefaultMaterial());
    uint32_t materialFlags = 0;
    uint16_t materialBits = 1u;
    if (mat)
    {
        memcpy(&materialFlags, mat + bitmap::kMatOffFlags, 4);
        uint16_t rawBits = 0;
        memcpy(&rawBits, mat + 0x44, 2);
        materialBits = static_cast<uint16_t>(rawBits & 0x1FFu);
    }

    float wetness = 0.0f;
    if (const uint8_t* b32 = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(info.item->stateBlockPtr(32u))))
        memcpy(&wetness, b32 + 0x60u, 4u);
    g_drawDry = wetness <= 0.01f * static_cast<float>(std::max(g_dryWet.get(), 1));
    g_drawShaderTier = info.shaderTier;
    g_drawOutsideBeam = info.outsideBeam;
    g_drawFarBeam = info.farBeam;
    gxm::UseFarShadowSlice(info.item->variant() == kFarSliceVariant);

    drawmemo::Question question;
    uint32_t questionHash = 0u;
    const int memo = AskMemo(info, *mesh, mat, materialFlags, materialBits, &question, &questionHash);
    const drawmemo::Answer* remembered =
        memo > 0 ? g_memo.Find(question, questionHash, memo == 3 ? nullptr : TextureSlotSerials()) : nullptr;
    const drawmemo::Answer* const known = memo == 1 ? remembered : nullptr; // 2 and 3 work it out all the same and compare

    // 4. Select technique (0x00854FF0).
    PassKey key;
    key.variantSelector = info.item->variant() == kFarSliceVariant ? 7u : info.item->variant();
    key.shaderId = mesh->shaderId;
    key.kind = info.item->passKind();
    key.materialFlags = materialFlags;
    key.materialBits = materialBits;
    key.rendererMaskA = info.item->featureMaskOr();
    key.rendererMaskB = info.item->featureMaskAnd();
    key.lightCount = info.item->lightCount();
    const bool headlightPass = info.passOverride == gxm::kPassHeadlight;
    key.passOverride = headlightPass ? 0 : info.passOverride; // the scene's vertex program
    if (g_shadowMapEnabled && IsTargetValid(kTargetShadowAtlas))
        key.settings.s3C5E0 = 1;
    Selection selFallback;
    const Selection* selPtr = known ? &selFallback : SelectTechniqueFast(key, &selFallback);
    if (!selPtr)
        return true;
    const bool isMainTarget =
        (info.target == kTargetMain) || (info.target == kTargetBackBuffer && !gxm::AfterPostFx(*info.item));
    if (key.settings.s3C5E0 && isMainTarget && selPtr->passCount > 0 && selPtr->pass[0].psRequest >= 0)
    {
        const shaders::RequestInfo* rq = shaders::Request((uint32_t)selPtr->pass[0].psRequest);
        const bool isPart = rq && rq->key && strncmp(rq->key, "scat_part#", 10) == 0;
        const bool isGround = mesh->shaderId == kShaderIdGround;
        const bool isBlended = (info.item->renderFlags() & flag::kBlend) != 0;
        // A draw with the car's occlusion box keeps its shadow: the painted ground under the car needs it.
        // So do the wheel tracks: without it they shine in the shadow of the vehicle that lies over them. The dark patches under the
        // vehicles, drawn alike, have variant 6 there (DrawVehiclePatches).
        const bool tracks = info.item->passKind() == kTrailPass && info.item->sortA() == 2u && info.item->sortB() == 40u &&
                            info.item->variant() == 7u;
        const bool keeps = tracks || (g_blendShadow.get() == 2 && info.category == static_cast<uint8_t>(kPlayerVehicleCategory));
        const bool plainBlend = isBlended && (g_blendShadow.get() == 0 || g_blendShadow.get() == 2) && !keeps &&
                                key.lightCount == 0;
        if ((isPart && g_partShadow.get() == 0) || (!isPart && !isGround && plainBlend))
        {
            key.settings.s3C5E0 = 0;
            selPtr = SelectTechniqueFast(key, &selFallback);
            if (!selPtr)
                return true;
        }
    }
    const Selection& sel = *selPtr;
    const int decl = known ? known->declaration : sel.decl;
    perf::Mark(perf::kSecTechnique);

    const bool fastDraw = g_fastDraw.get() != 0;
    if (fastDraw)
    {
        // Fast path: set up geometry first, then resolve only the samplers each pass's pixel program actually reads.
        EnsureVertexBufferD3dColorSwapped(mesh->stream0, decl, 0);
        NoteVertexBufferUse(mesh->stream0);
        const uint8_t* base0 = static_cast<const uint8_t*>(VertexBufferGpuData(mesh->stream0));
        if (!base0)
            return true;

        Geometry geom;
        const uint32_t stride0 = mesh->stride ? static_cast<uint32_t>(mesh->stride) : DeclStride(decl, 0);
        const intptr_t vertexBias = mesh->indices ? static_cast<intptr_t>(mesh->baseVertexIndex)
                                                  : (static_cast<intptr_t>(mesh->baseVertexIndex) +
                                                     static_cast<intptr_t>(mesh->startVertex));
        geom.stream[0] = base0 + vertexBias * static_cast<intptr_t>(stride0);
        if (mesh->extraStreams)
        {
            const EngineMeshStreams* extra = static_cast<const EngineMeshStreams*>(mesh->extraStreams);
            for (int s = 1; s < kMaxStreams; ++s)
            {
                VertexBuffer* vb = extra->stream[s - 1];
                if (!vb)
                    continue;
                EnsureVertexBufferD3dColorSwapped(vb, decl, s);
                NoteVertexBufferUse(vb);
                if (const uint8_t* baseS = static_cast<const uint8_t*>(VertexBufferGpuData(vb)))
                    geom.stream[s] = baseS + vertexBias * static_cast<intptr_t>(DeclStride(decl, s));
            }
        }
        switch (mesh->primType)
        {
        case PrimitiveTriangleList:
            geom.primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
            geom.indexCount = mesh->primCount * 3u;
            break;
        case PrimitiveTriangleStrip:
            geom.primitive = SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
            geom.indexCount = mesh->primCount + 2u;
            break;
        case PrimitiveQuadsPrivate:
            geom.primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
            geom.indexCount = mesh->primCount * 6u;
            break;
        default:
            return true;
        }
        if (mesh->indices)
        {
            NoteIndexBufferUse(mesh->indices);
            const uint16_t* ib = static_cast<const uint16_t*>(IndexBufferGpuData(mesh->indices));
            if (!ib)
                return true;
            geom.indices = ib + mesh->startIndex;
        }
        else if (mesh->primType == PrimitiveQuadsPrivate)
        {
            if (mesh->primCount > kQuadIndexQuads)
                return true;
            geom.indices = EnsureQuadIndices();
            if (!geom.indices)
                return false;
        }
        else
        {
            if (geom.indexCount > kSeqIndexCount)
                return true;
            geom.indices = EnsureSeqIndices();
            if (!geom.indices)
                return false;
        }
        perf::Mark(perf::kSecGeometry);

        SceGxmContext* ctx = g_tt.ctx;
        if (!ctx || g_tt.active < 0 || !g_tt.t[g_tt.active].sceneOpen)
        {
            if (lastOutcome)
                lastOutcome->status = DrawStatus::NoScene;
            return false;
        }
        SceGxmOutputRegisterFormat outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4;
        if (g_tt.t[g_tt.active].color == TargetColorFormat::F32_R)
            outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT;
        else if (g_tt.t[g_tt.active].color == TargetColorFormat::F16x4)
            outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4;
        else if (g_tt.t[g_tt.active].color == TargetColorFormat::U16_R)
            outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_USHORT2;
        else if (g_tt.t[g_tt.active].color == TargetColorFormat::F16_R)
            outFmt = SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF2;

        const uint32_t addrU = MaterialAddressU(materialFlags);
        const uint32_t addrV = MaterialAddressV(materialFlags);
        bool waiting = false; // a texture that is not there yet: no answer to keep
        bool mat0Resolved = false;
        uint16_t mat0Slot = kNoTextureSlot;
        SamplerState mat0State;
        float mat0Bias = 0.0f;
        auto resolveMatSlot = [&](int slotIdx, uint16_t* outSlot, SamplerState* outState, float* outBias) -> bool {
            if (!mat)
                return false;
            if (slotIdx == 0 && mat0Resolved)
            {
                if (mat0Slot == kNoTextureSlot)
                    return false;
                *outSlot = mat0Slot;
                *outState = mat0State;
                if (outBias)
                    *outBias = mat0Bias;
                return true;
            }
            uint32_t h = 0;
            memcpy(&h, mat + bitmap::kMatOffTextureHandle0 + 4u * static_cast<uint32_t>(slotIdx), 4);
            if (!h)
            {
                if (slotIdx == 0)
                    mat0Resolved = true;
                return false;
            }
            EngineBitmap* bm = static_cast<EngineBitmap*>(const_cast<void*>(ResolveEngineHandleCached(h)));
            if (!bm)
            {
                waiting = true;
                if (slotIdx == 0)
                    mat0Resolved = true;
                return false;
            }
            float bias = 0.0f;
            const uint16_t texSlot = SlotForBitmap(bm, &bias);
            if (texSlot == kNoTextureSlot)
            {
                waiting = true;
                if (slotIdx == 0)
                    mat0Resolved = true;
                return false;
            }
            const uint8_t* br = reinterpret_cast<const uint8_t*>(bm);
            SamplerState st;
            st.minFilter = st.magFilter = (br[bitmap::kOffFilterFlags] & 4) ? kFilterLinear : kFilterPoint;
            st.mipFilter = br[bitmap::kOffMipsMinusOne] > 0 ? kMipFilterEnabled : kMipFilterDisabled;
            st.addrU = addrU;
            st.addrV = addrV;
            st.lodBias = bias;
            if (slotIdx == 0)
            {
                mat0Resolved = true;
                mat0Slot = texSlot;
                mat0State = st;
                mat0Bias = bias;
            }
            *outSlot = texSlot;
            *outState = st;
            if (outBias)
                *outBias = bias;
            return true;
        };

        bool hasDiffuse = false;
        if (!known && mesh->shaderId == kShaderIdGround && mat)
        {
            uint16_t dummySlot = kNoTextureSlot;
            SamplerState dummyState;
            hasDiffuse = resolveMatSlot(0, &dummySlot, &dummyState, nullptr);
        }

        auto resolveSpecialBitmap = [&](int index, uint32_t filter, uint32_t addr, bool allowMips,
                                        uint16_t* outSlot, SamplerState* outState) -> bool {
            EngineBitmap* sbm = reinterpret_cast<EngineBitmap*>(static_cast<uintptr_t>(info.item->specialBitmap(index)));
            if (!sbm)
                return false;
            float bias = 0.0f;
            const uint16_t texSlot = SlotForBitmap(sbm, &bias);
            if (texSlot == kNoTextureSlot)
            {
                waiting = true;
                return false;
            }
            const uint8_t* br = reinterpret_cast<const uint8_t*>(sbm);
            SamplerState st;
            st.minFilter = st.magFilter = filter;
            st.mipFilter = (allowMips && br[bitmap::kOffMipsMinusOne] > 0) ? kMipFilterEnabled : kMipFilterDisabled;
            st.addrU = st.addrV = addr;
            st.lodBias = bias;
            *outSlot = texSlot;
            *outState = st;
            return true;
        };
        auto resolveTarget = [&](TargetHandle th, uint32_t filter, uint32_t au, uint32_t av,
                                 uint16_t* outSlot, SamplerState* outState) -> bool {
            if (th < 0 || th >= static_cast<TargetHandle>(kMaxTargets) || g_tt.active == th)
                return false;
            const Target& t = g_tt.t[th];
            if (!t.used || t.slot == kNoTextureSlot)
                return false;
            SamplerState st;
            st.minFilter = st.magFilter = filter;
            st.mipFilter = kMipFilterDisabled;
            st.addrU = au;
            st.addrV = av;
            *outSlot = t.slot;
            *outState = st;
            return true;
        };

        uint16_t def2D = kNoTextureSlot;
        bool def2DResolved = false;
        uint16_t defCube = kNoTextureSlot;
        bool defCubeResolved = false;
        auto getDefaultSlot = [&](bool cube) -> uint16_t {
            if (cube)
            {
                if (!defCubeResolved)
                {
                    defCube = EnsureFallbackWhite(true);
                    defCubeResolved = true;
                }
                return defCube;
            }
            if (!def2DResolved)
            {
                if (EngineBitmap* defBm = DefaultBitmap())
                    def2D = SlotForBitmap(defBm, nullptr);
                if (def2D == kNoTextureSlot)
                    def2D = EnsureFallbackWhite(false);
                def2DResolved = true;
            }
            return def2D;
        };

        uint32_t packedFlags = info.item->renderFlags();
        const bool blendEnable = (packedFlags & flag::kBlend) != 0;
        if (!known && g_fixAlphaOff.get() > 0 && isMainTarget && !blendEnable && (packedFlags & flag::kAlphaTestOff) == 0)
        {
            float opacity = 1.0f;
            if (mat)
                memcpy(&opacity, mat + bitmap::kMatOffFade, 4u);
            if (opacity >= 0.999f)
            {
                uint8_t minAlpha = 255u;
                uint16_t diffSlot = kNoTextureSlot;
                SamplerState diffSt;
                if (resolveMatSlot(0, &diffSlot, &diffSt, nullptr))
                    minAlpha = TextureSlotMinAlpha(diffSlot);
                const uint8_t alphaRef = (packedFlags & flag::kAlphaRef80) ? 128u : 0u;
                if (minAlpha > alphaRef)
                    packedFlags |= flag::kAlphaTestOff;
            }
        }
        perf::MarkFine(perf::kSecPickTexture);
        const uint32_t triangles = geom.primitive == SCE_GXM_PRIMITIVE_TRIANGLES ? geom.indexCount / 3u
                                                                                 : geom.indexCount - 2u;
        const bool mainScene = (g_tt.active == static_cast<int>(kTargetMain)) ||
                               (g_tt.active == static_cast<int>(kTargetBackBuffer) && !gxm::AfterPostFx(*info.item));
        bool ok = true;
        ContextCache& cc = g_contextCache;
        const uint32_t run = ItemStateRunSerial();
        if (run == 0u || cc.run != run)
        {
            cc = ContextCache();
            cc.run = run;
        }
        struct Pass
        {
            const shaders::ProgramInfo *vsI = nullptr, *psI = nullptr;
            const VpEntry* ve = nullptr;
            const PsUse* use = nullptr;
            SceGxmFragmentProgram* fp = nullptr;
            uint32_t flags = 0u;
            int fragVariant = 0, basePs = -1, psProg = -1;
        };
        g_programInterim = false;
        const uint32_t beamBefore[2] = {gxm::g_beamDraws[0], gxm::g_beamDraws[1]};
        auto workOut = [&](int p, Pass* out) -> bool {
            const BlendMode blendMode = DecodeBlendMode(materialFlags);
            const int baseVariant = FragmentVariantIndex(blendEnable, blendMode, packedFlags);
            const uint8_t effKind = EffectiveKind(key);
            const bool directBb = postfx::DirectBackBufferEnabled() &&
                                  g_tt.active == static_cast<int>(kTargetBackBuffer) && !gxm::AfterPostFx(*info.item) &&
                                  !gxm::SamplesBackBufferCopy(*info.item);
            const PassProgram& pp = sel.pass[p];
            if (pp.vsProgram < 0 || pp.psProgram < 0)
                return false;
            uint32_t passFlags = packedFlags;
            int fragVariant = baseVariant;
            if (p > 0 && effKind == 3)
            {
                passFlags = (packedFlags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
                fragVariant = FragmentVariantIndex(true, BlendMode::SrcAlphaOne, passFlags);
            }
            int rawPs = pp.psProgram;
            if (mesh->shaderId == kShaderIdGround && hasDiffuse)
                rawPs = GroundDecalProgram(pp.psRequest, rawPs);
            const int basePs = rawPs;
            const bool opaqueOff = (passFlags & flag::kAlphaTestOff) != 0;
            int psProg = rawPs, vsProg = pp.vsProgram;
            int replaced = -1;
            if (mainScene && psProg >= 0)
            {
                if (const int paint = g_paint.get(); paint > 0)
                {
                    const int cls = blendEnable ? 2 : opaqueOff ? 0 : 1;
                    const bool wanted = paint == basePs * 4 + cls;
                    if (cls == 2 && !wanted)
                        return false;
                    replaced = shaders::GetPaintPixelProgram(paint == 1 || wanted ? 0 : cls == 1 ? 2 : 1);
                    if (wanted && cls != 0) // every layer counts, holes too
                    {
                        passFlags = (passFlags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
                        fragVariant = FragmentVariantIndex(true, BlendMode::SrcAlphaOne, passFlags);
                    }
                }
                else if (g_flat.get() > 0)
                {
                    if (g_flat.get() == 3)
                    {
                        int effPs = psProg;
                        if (opaqueOff)
                        {
                            const int opaquePs = shaders::GetOpaquePixelProgram((uint32_t)psProg);
                            if (opaquePs >= 0)
                                effPs = opaquePs;
                        }
                        const shaders::ProgramInfo* ep = shaders::Program((uint32_t)effPs);
                        const bool hasDiscard = ep && ep->program && sceGxmProgramIsDiscardUsed(ep->program);
                        replaced = hasDiscard ? shaders::GetFlatDiscardPixelProgram() : shaders::GetFlatPixelProgram();
                    }
                    else
                    {
                        replaced = shaders::GetFlatPixelProgram();
                        if (replaced >= 0 && g_flat.get() == 1)
                            fragVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaOne, flag::kDefault);
                    }
                }
                else
                {
                    const bool flatTracks = info.item->sortA() == 2u && info.item->sortB() == 40u &&
                                            info.item->sortC() == kFlatTrailSortC;
                    const bool sparks = info.item->sortA() == 2u && info.item->sortB() == 0u && info.item->sortC() == kSparkSortC &&
                                        mesh->shaderId == kShaderSpecialEffects;
                    const bool screen = directBb && blendEnable && blendMode == BlendMode::SrcAlphaOne && g_cardScreen.get() > 0 &&
                                        (mesh->shaderId == kShaderRotShapeNormal || mesh->shaderId == kShaderRotShapeFront || sparks);
                    // What bends a copy of the finished picture takes a form of its own (the splash, gxm_shader_build.cpp).
                    const bool bends = postfx::DirectBackBufferEnabled() &&
                                       g_tt.active == static_cast<int>(kTargetBackBuffer) &&
                                       (gxm::SamplesBackBufferCopy(*info.item) || gxm::SamplesLastPicture(*info.item));
                    const bool plants = mesh->shaderId == kShaderIdGrass || mesh->shaderId == kShaderIdPlants;
                    const bool smoke = mesh->smokeBlend != 0u; // the camp smoke and its glows, both with BlendMode::Smoke
                    bool premultiplied = !bends && directBb && blendEnable &&
                                         (smoke || (mesh->shaderId != kShaderIdParticle &&
                                                    blendMode == BlendMode::SrcAlphaInvSrcAlpha && g_premultiply.get() > 0));
                    replaced = MainSceneProgram(psProg, &vsProg, opaqueOff, g_drawDry, info.shaderTier, directBb || bends,
                                                flatTracks, screen || bends, info.outsideBeam, info.farBeam, &premultiplied,
                                                plants ? g_grassSoft.get() > (mesh->shaderId == kShaderIdGrass ? 0 : 1)
                                                : !bends && (blendEnable ? g_softMarks.get() > 0 && info.item->lightCount() != 0u
                                                                       : g_softMarks.get() > (info.item->lightCount() != 0u ? 1 : 2) &&
                                                                             (g_drawCategory == static_cast<uint32_t>(GeometryCategory::World) ||
                                                                              (g_softMarks.get() > 3 && g_drawCategory == static_cast<uint32_t>(GeometryCategory::Vehicle)))),
                                                info.haze != nullptr);
                    gxm::SetObjectHaze(info.haze);
                    if (bends && replaced >= 0 && replaced != rawPs && gxm::MudOnLastPicture(*info.item))
                        fragVariant = FragmentVariantIndex(true, BlendMode::Premultiplied, passFlags);
                    else if (screen && replaced >= 0 && replaced != rawPs)
                        fragVariant = FragmentVariantIndex(true, BlendMode::Screen, passFlags);
                    else if (premultiplied && replaced >= 0)
                        fragVariant = FragmentVariantIndex(true, smoke ? BlendMode::Smoke : BlendMode::Premultiplied, passFlags);
                }
            }
            if (replaced == shaders::kLateProgram)
                return false;
            if (replaced >= 0)
                psProg = replaced;
            else if (opaqueOff && rawPs >= 0)
            {
                if (cc.lastRawPs == rawPs && cc.lastOpaqueOff)
                {
                    psProg = cc.lastResolvedPs;
                }
                else
                {
                    const int opaquePs = shaders::GetOpaquePixelProgram(static_cast<uint32_t>(rawPs));
                    if (opaquePs >= 0)
                        psProg = opaquePs;
                    cc.lastRawPs = rawPs;
                    cc.lastOpaqueOff = true;
                    cc.lastResolvedPs = psProg;
                }
            }

            perf::MarkFine(perf::kSecPickPixel);
            const uint32_t vpKey = (static_cast<uint32_t>(vsProg) << 8) | static_cast<uint32_t>(decl & 0xFF);
            const shaders::ProgramInfo* vsI = nullptr;
            const VpEntry* vePtr = nullptr;
            if (cc.lastVe && cc.lastVpKey == vpKey)
            {
                vePtr = cc.lastVe;
                vsI = cc.lastVsInfo;
            }
            else
            {
                vsI = shaders::Program(static_cast<uint32_t>(vsProg));
                if (!vsI || vsI->stage != 0)
                {
                    if (lastOutcome)
                    {
                        *lastOutcome = DrawOutcome();
                        lastOutcome->status = DrawStatus::BadProgram;
                    }
                    ok = false;
                    return false;
                }
                vePtr = &GetVertexProgram(vsProg, decl);
                if (vePtr->vp)
                {
                    cc.lastVpKey = vpKey;
                    cc.lastVe = vePtr;
                    cc.lastVsInfo = vsI;
                }
            }
            const VpEntry& ve = *vePtr;
            if (!ve.vp)
            {
                if (lastOutcome)
                {
                    *lastOutcome = DrawOutcome();
                    lastOutcome->status = ve.status == DrawStatus::Ok ? DrawStatus::BadProgram : ve.status;
                    lastOutcome->gxmCode = ve.code;
                    memcpy(lastOutcome->detail, ve.detail, sizeof(lastOutcome->detail));
                }
                ok = false;
                return false;
            }
            const uint64_t fpKey = (static_cast<uint64_t>(outFmt) << 56) | (static_cast<uint64_t>(psProg) << 36) |
                                   (static_cast<uint64_t>(vsProg) << 12) | static_cast<uint64_t>(fragVariant);
            SceGxmFragmentProgram* fp = nullptr;
            const shaders::ProgramInfo* psI = nullptr;
            const PsUse* usePtr = nullptr;
            if (cc.lastFpObj && cc.lastFpKey == fpKey)
            {
                fp = cc.lastFpObj;
                psI = cc.lastPsInfo;
                usePtr = cc.lastPsUse;
            }
            else
            {
                psI = shaders::Program(static_cast<uint32_t>(psProg));
                if (!psI || psI->stage != 1)
                {
                    if (lastOutcome)
                    {
                        *lastOutcome = DrawOutcome();
                        lastOutcome->status = DrawStatus::BadProgram;
                    }
                    ok = false;
                    return false;
                }
                fp = shaders::GetFragmentProgramEx(static_cast<uint32_t>(psProg), static_cast<uint32_t>(vsProg),
                                                   fragVariant, outFmt);
                if (!fp)
                {
                    if (lastOutcome)
                    {
                        *lastOutcome = DrawOutcome();
                        lastOutcome->status = DrawStatus::FragmentProgramFail;
                    }
                    ok = false;
                    return false;
                }
                usePtr = &PixelProgramUse(psProg, *psI);
                cc.lastFpKey = fpKey;
                cc.lastFpObj = fp;
                cc.lastPsInfo = psI;
                cc.lastPsUse = usePtr;
            }
            *out = {vsI, psI, vePtr, usePtr, fp, passFlags, fragVariant, basePs, psProg};
            return true;
        };
        for (int p = 0; p < (known ? 1 : sel.passCount); ++p)
        {
            Pass pass;
            if (known)
            {
                pass.vsI = static_cast<const shaders::ProgramInfo*>(known->vertexInfo);
                pass.psI = static_cast<const shaders::ProgramInfo*>(known->pixelInfo);
                pass.ve = static_cast<const VpEntry*>(known->vertexEntry);
                pass.use = &g_psUse[known->pixel];
                pass.fp = static_cast<SceGxmFragmentProgram*>(known->pixelProgram);
                pass.flags = known->flags;
                pass.fragVariant = known->variant;
                pass.basePs = known->basePixel;
                pass.psProg = known->pixel;
                gxm::g_beamDraws[0] += known->beam & 1u;
                gxm::g_beamDraws[1] += known->beam >> 1;
                if (mainScene)
                    gxm::SetObjectHaze(info.haze);
            }
            else if (!workOut(p, &pass))
                continue;
            const shaders::ProgramInfo *const vsI = pass.vsI, *const psI = pass.psI;
            const VpEntry& ve = *pass.ve;
            SceGxmFragmentProgram* const fp = pass.fp;
            const uint32_t passFlags = pass.flags;
            const int fragVariant = pass.fragVariant, basePs = pass.basePs, psProg = pass.psProg;
            if (!geom.indices || !geom.indexCount)
            {
                if (lastOutcome)
                {
                    *lastOutcome = DrawOutcome();
                    lastOutcome->status = DrawStatus::BadProgram;
                }
                ok = false;
                continue;
            }
            bool missingStream = false;
            for (int s = 0; s < kMaxStreams; ++s)
                if ((ve.streamMask & (1u << s)) && !geom.stream[s])
                {
                    missingStream = true;
                    break;
                }
            const void* defAttr = nullptr;
            if (!missingStream && ve.defaultStream >= 0)
            {
                defAttr = EnsureDefaultVertexAttr();
                if (!defAttr)
                    missingStream = true;
            }
            if (missingStream)
            {
                if (lastOutcome)
                {
                    *lastOutcome = DrawOutcome();
                    lastOutcome->status = DrawStatus::MissingStream;
                }
                ok = false;
                continue;
            }
            const PsUse& use = *pass.use;
            drawmemo::Answer made;
            bool keep = memo > 0 && !known && sel.passCount == 1 && psProg <= 0xFFFF && basePs >= 0 && basePs <= 0xFFFF;
            uint32_t given0 = 0u; // of known->texture
            if (lastOutcome)
            {
                *lastOutcome = DrawOutcome();
                lastOutcome->unmappedUniforms = use.unmappedUniforms;
                lastOutcome->noDataUniforms = use.noDataUniforms;
            }
            perf::Mark(perf::kSecPrograms);

            ApplyContextRenderFlags(ctx, cc, passFlags, ClipYFlipped());
            if (cc.vp != ve.vp)
                sceGxmSetVertexProgram(ctx, ve.vp);
            if (cc.fp != fp)
                sceGxmSetFragmentProgram(ctx, fp);
            cc.vp = ve.vp;
            cc.fp = fp;

            perf::MarkFine(perf::kSecBindProgram);
            const bool allShadow = gxm::PrepareSunShare(vsI->program, mainScene);
            LodBiasUniform lodBias[kContextUnits];
            uint32_t lodBiasCount = 0;
            for (size_t k = 0; k < use.samplers.size(); ++k)
            {
                const PsSampler& sp = use.samplers[k];
                uint16_t slot = kNoTextureSlot;
                SamplerState st;
                bool given = false;
                const drawmemo::Texture* stored = nullptr;
                if (known && given0 < known->textures && known->texture[given0].sampler == k)
                    stored = &known->texture[given0++];
                if (stored)
                {
                    slot = stored->slot;
                    st.minFilter = stored->minFilter;
                    st.magFilter = stored->magFilter;
                    st.mipFilter = stored->mipFilter;
                    st.addrU = stored->addrU;
                    st.addrV = stored->addrV;
                    st.lodBias = stored->lodBias;
                    given = true;
                }
                else switch (sp.kind)
                {
                case kSampMat0: case kSampMat1: case kSampMat2: case kSampMat3:
                case kSampMat4: case kSampMat5: case kSampMat6: case kSampMat7:
                    given = resolveMatSlot(static_cast<int>(sp.kind), &slot, &st, nullptr);
                    break;
                case kSampDiffuseShadowMap:
                {
                    float bias = 0.0f;
                    if (resolveMatSlot(0, &slot, &st, &bias))
                    {
                        st.minFilter = st.magFilter = kFilterLinear;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = addrU;
                        st.addrV = addrV;
                        st.lodBias = bias;
                        given = true;
                    }
                    break;
                }
                case kSampProjSpot0: case kSampProjSpot1: case kSampProjSpot2:
                    given = resolveSpecialBitmap(10 + static_cast<int>(sp.kind - kSampProjSpot0), kFilterLinear,
                                                 kAddrClamp, false, &slot, &st);
                    break;
                case kSampRadiosity:
                    given = resolveSpecialBitmap(3, kFilterLinear, kAddrClamp, true, &slot, &st) ||
                            resolveSpecialBitmap(2, kFilterLinear, kAddrClamp, true, &slot, &st);
                    break;
                case kSampGlobalCube:
                    if (IsTextureSlotValid(g_globalCubeSlot) && !TargetSlotInOpenScene(g_globalCubeSlot) &&
                        !gxm::AfterPostFx(*info.item))
                    {
                        slot = g_globalCubeSlot;
                        st.minFilter = st.magFilter = kFilterLinear;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = st.addrV = kAddrClamp;
                        given = true;
                    }
                    else if (!sb::ShaderLodBias())
                    {
                        given = resolveSpecialBitmap(5, kFilterLinear, kAddrClamp, false, &slot, &st);
                    }
                    break;
                case kSampLightBuffer:
                    given = resolveSpecialBitmap(6, kFilterPoint, kAddrClamp, false, &slot, &st);
                    if (!given && gxm::g_lightBufferSlot != kNoTextureSlot &&
                        (g_tt.active == static_cast<int>(kTargetMain) || g_tt.active == static_cast<int>(kTargetBackBuffer)))
                    {
                        slot = gxm::g_lightBufferSlot; // the headlights of this frame
                        st.minFilter = st.magFilter = kFilterLinear;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = st.addrV = kAddrClamp;
                        given = true;
                    }
                    if (!given)
                    {
                        const uint16_t blackSlot = EnsureFallbackBlack2D();
                        if (blackSlot != kNoTextureSlot)
                        {
                            slot = blackSlot;
                            st.minFilter = st.magFilter = kFilterPoint;
                            st.mipFilter = kMipFilterDisabled;
                            st.addrU = st.addrV = kAddrClamp;
                            given = true;
                        }
                    }
                    break;
                case kSampBump0: case kSampBump1: case kSampBump2:
                    given = resolveSpecialBitmap(7 + static_cast<int>(sp.kind - kSampBump0), kFilterLinear,
                                                 kAddrRepeat, true, &slot, &st);
                    break;
                case kSampShadowMap:
                    given = resolveSpecialBitmap(4, kFilterPoint, kAddrClamp, false, &slot, &st) ||
                            resolveTarget(kTargetShadowAtlas, kFilterPoint, kAddrClamp, kAddrClamp, &slot, &st);
                    break;
                case kSampShadowSoft:
                    if (allShadow && (slot = EnsureFallbackWhite(false)) != kNoTextureSlot) // covered everywhere
                    {
                        st.minFilter = st.magFilter = kFilterLinear;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = st.addrV = kAddrClamp;
                        given = true;
                        break;
                    }
                    given = resolveTarget(postfx::SoftShadowTarget(), kFilterLinear, kAddrClamp, kAddrClamp, &slot, &st);
                    break;
                case kSampScreenCopy:
                    given = resolveTarget(kTargetScreenCopy, kFilterLinear, kAddrClamp, kAddrClamp, &slot, &st);
                    break;
                case kSampShrinkedScreenCopy:
                    given = resolveTarget(kTargetShrunkCopy, kFilterLinear, kAddrClamp, kAddrClamp, &slot, &st);
                    break;
                case kSampRenderTarget:
                    if (gxm::SamplesLastPicture(*info.item))
                    {
                        slot = LastPictureTextureSlot();
                        st.minFilter = st.magFilter = kFilterPoint;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = st.addrV = kAddrClamp;
                        given = slot != kNoTextureSlot;
                        break;
                    }
                    if (g_tt.splashSource != kNoTextureSlot && gxm::SamplesBackBufferCopy(*info.item))
                    {
                        // The buffer the picture so far was left in. Linear strided: it can only be clamped.
                        slot = g_tt.splashSource;
                        st.minFilter = st.magFilter = kFilterPoint;
                        st.mipFilter = kMipFilterDisabled;
                        st.addrU = st.addrV = kAddrClamp;
                        given = true;
                        break;
                    }
                    given = resolveTarget(kTargetScreenCopy, kFilterPoint, kAddrMirror, kAddrMirror, &slot, &st);
                    break;
                case kSampZBuffer:
                    if (g_tt.active == kTargetMain || g_tt.active == kTargetBackBuffer)
                    {
                        slot = ReadsFarDepth(*info.item) ? EnsureFallbackWhite(false) : MainDepthTextureSlot();
                        if (slot != kNoTextureSlot)
                        {
                            st.minFilter = st.magFilter = kFilterPoint;
                            st.mipFilter = kMipFilterDisabled;
                            st.addrU = st.addrV = kAddrClamp;
                            given = true;
                        }
                    }
                    break;
                default:
                    break;
                }
                if (!given)
                {
                    slot = getDefaultSlot(sp.cube);
                    if (slot != kNoTextureSlot && lastOutcome)
                        ++lastOutcome->defaultedSamplers;
                }
                if (keep && !OfTheMoment(sp.kind))
                    keep = slot != kNoTextureSlot && KeepTexture(static_cast<uint32_t>(k), slot, st, &made);
                if (sp.lodBias && lodBiasCount < kContextUnits)
                    lodBias[lodBiasCount++] = {sp.lodBias, st.lodBias + ExtraLodBias()};
                ContextCache::Unit* unit = sp.resourceIndex < kContextUnits ? &cc.unit[sp.resourceIndex] : nullptr;
                if (unit && slot != kNoTextureSlot && unit->slot == slot && SameSamplerState(unit->state, st))
                    continue;
                perf::MarkFine(perf::kSecState);
                const bool bound = slot != kNoTextureSlot && BindFragmentTexture(ctx, sp.resourceIndex, slot, st);
                perf::MarkFine(perf::kSecBindTexture);
                if (!bound && lastOutcome)
                    ++lastOutcome->unboundSamplers;
                if (unit)
                {
                    unit->slot = bound ? slot : kNoTextureSlot;
                    unit->state = st;
                }
            }
            if (keep && !waiting && !g_programInterim)
            {
                made.vertexInfo = vsI;
                made.vertexEntry = pass.ve;
                made.pixelInfo = psI;
                made.pixelProgram = fp;
                made.flags = passFlags;
                made.pixel = static_cast<uint16_t>(psProg);
                made.basePixel = static_cast<uint16_t>(basePs);
                made.variant = static_cast<uint16_t>(fragVariant);
                made.declaration = static_cast<uint8_t>(decl);
                made.beam = static_cast<uint8_t>((gxm::g_beamDraws[0] - beamBefore[0]) | (gxm::g_beamDraws[1] - beamBefore[1]) << 1);
                KeepAnswer(memo, question, questionHash, made, remembered);
            }
            perf::Mark(perf::kSecState);
            if (!UploadUniformsForDraw(ctx, vsI->program, psI->program, passFlags, lodBias, lodBiasCount, vsI->cBlocks))
            {
                if (lastOutcome)
                    lastOutcome->status = DrawStatus::UniformFail;
                ok = false;
                continue;
            }
            perf::Mark(perf::kSecUniforms);
            for (int s = 0; s < kMaxStreams; ++s)
                if ((ve.streamMask & (1u << s)) && cc.stream[s] != geom.stream[s])
                {
                    sceGxmSetVertexStream(ctx, static_cast<unsigned>(s), geom.stream[s]);
                    cc.stream[s] = geom.stream[s];
                }
            if (defAttr && cc.stream[ve.defaultStream] != defAttr)
            {
                sceGxmSetVertexStream(ctx, static_cast<unsigned>(ve.defaultStream), defAttr);
                cc.stream[ve.defaultStream] = defAttr;
            }
            const bool counting = mainScene && g_pixcount.get() > 0 && !g_pixPause.load(std::memory_order_relaxed) && g_pixBlock.base;
            if (headlightPass)
                if (SceGxmFragmentProgram* light = gxm::BindHeadlightProgram(ctx, vsI->program))
                    cc.fp = light;
            if (counting)
            {
                const uint32_t slot = PixSlot(basePs, psProg, g_drawCategory, passFlags, (uint32_t)fragVariant, triangles);
                sceGxmSetFrontVisibilityTestIndex(ctx, slot);
                sceGxmSetBackVisibilityTestIndex(ctx, slot);
                sceGxmSetFrontVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
                sceGxmSetBackVisibilityTestOp(ctx, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
                sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
                sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_ENABLED);
            }
            const int rc = sceGxmDraw(ctx, geom.primitive, SCE_GXM_INDEX_FORMAT_U16, geom.indices, geom.indexCount);
            if (counting)
            {
                sceGxmSetFrontVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
                sceGxmSetBackVisibilityTestEnable(ctx, SCE_GXM_VISIBILITY_TEST_DISABLED);
            }
            perf::Mark(perf::kSecDraw);
            ++g_geometryStats.draws;
            g_geometryStats.triangles += triangles;
            ++g_geometryStats.categoryDraws[g_drawCategory];
            g_geometryStats.categoryTriangles[g_drawCategory] += triangles;
            g_geometryStats.categoryVertices[g_drawCategory] +=
                mesh->numVertices ? std::min(mesh->numVertices, geom.indexCount) : geom.indexCount;
            gxm::FlushVertices();
            if (g_drawCategory == static_cast<uint32_t>(GeometryCategory::Shadow))
                perf::Count(g_drawTested ? perf::kCntShadowTested : perf::kCntShadowSolid, triangles);
            if (g_drawShadowRecv)
            {
                ++g_geometryStats.shadowRecvDraws;
                g_geometryStats.shadowRecvTriangles += triangles;
            }
            if (rc < 0)
            {
                if (lastOutcome)
                {
                    lastOutcome->status = DrawStatus::DrawFail;
                    lastOutcome->gxmCode = rc;
                }
                FUELGX_LOG("FAIL gameshader::DrawQueuedItem: sceGxmDraw(ps %d as %d, decl %d) -> 0x%08X\n",
                           static_cast<int>(basePs), psProg, decl, static_cast<unsigned>(rc));
                ok = false;
            }
        }
        return ok;
    }

    // 5. Resolve material, light-cookie, special-bitmap and render-target textures by sampler name.
    TextureBinding bindings[28];
    uint32_t bindCount = 0;
    auto addBind = [&](const char* name, uint16_t slot, const SamplerState& st) {
        if (slot == kNoTextureSlot || bindCount >= sizeof(bindings) / sizeof(bindings[0]))
            return;
        bindings[bindCount++] = {name, slot, st};
    };

    static const char* const kMaterialSamplers[8] = {
        "sDiffuse", "sEnvmap", "sOcclusion", "sNormal",
        "sSpecular", "sNormalLocal", "sDirt", "sAddNormalLocal",
    };
    bool hasDiffuse = false;
    if (mat)
    {
        const uint32_t addrU = MaterialAddressU(materialFlags);
        const uint32_t addrV = MaterialAddressV(materialFlags);
        for (int slot = 0; slot < 8; ++slot)
        {
            uint32_t h = 0;
            memcpy(&h, mat + bitmap::kMatOffTextureHandle0 + 4u * static_cast<uint32_t>(slot), 4);
            if (!h)
                continue;
            EngineBitmap* bm = static_cast<EngineBitmap*>(const_cast<void*>(ResolveEngineHandleCached(h)));
            if (!bm)
                continue;
            float bias = 0.0f;
            const uint16_t texSlot = SlotForBitmap(bm, &bias);
            if (texSlot == kNoTextureSlot)
                continue;
            const uint8_t* br = reinterpret_cast<const uint8_t*>(bm);
            SamplerState st;
            if (!(br[bitmap::kOffFilterFlags] & 4))
                st.minFilter = st.magFilter = kFilterPoint;
            else
                st.minFilter = st.magFilter = kFilterLinear;
            st.mipFilter = br[bitmap::kOffMipsMinusOne] > 0 ? kMipFilterEnabled : kMipFilterDisabled;
            st.addrU = addrU;
            st.addrV = addrV;
            st.lodBias = bias;
            addBind(kMaterialSamplers[slot], texSlot, st);
            if (slot == 0)
            {
                hasDiffuse = true;
                SamplerState shadowSt;
                shadowSt.minFilter = shadowSt.magFilter = kFilterLinear;
                shadowSt.mipFilter = kMipFilterDisabled;
                shadowSt.addrU = addrU;
                shadowSt.addrV = addrV;
                shadowSt.lodBias = bias;
                addBind("sDiffuseShadowMap", texSlot, shadowSt);
            }
        }
    }

    static const char* const kSpotSamplers[3] = {"sProjSpotMap0", "sProjSpotMap1", "sProjSpotMap2"};
    for (int i = 0; i < 3; ++i)
    {
        EngineBitmap* lbm = reinterpret_cast<EngineBitmap*>(static_cast<uintptr_t>(info.item->specialBitmap(10 + i)));
        if (!lbm)
            continue;
        float bias = 0.0f;
        const uint16_t texSlot = SlotForBitmap(lbm, &bias);
        if (texSlot == kNoTextureSlot)
            continue;
        SamplerState st;
        st.minFilter = st.magFilter = kFilterLinear;
        st.mipFilter = kMipFilterDisabled;
        st.addrU = st.addrV = kAddrClamp;
        st.lodBias = bias;
        addBind(kSpotSamplers[i], texSlot, st);
    }

    auto addSpecialBitmap = [&](const char* name, int index, uint32_t filter, uint32_t addr, bool allowMips) -> bool {
        EngineBitmap* sbm = reinterpret_cast<EngineBitmap*>(static_cast<uintptr_t>(info.item->specialBitmap(index)));
        if (!sbm)
            return false;
        float bias = 0.0f;
        const uint16_t texSlot = SlotForBitmap(sbm, &bias);
        if (texSlot == kNoTextureSlot)
            return false;
        const uint8_t* br = reinterpret_cast<const uint8_t*>(sbm);
        SamplerState st;
        st.minFilter = st.magFilter = filter;
        st.mipFilter = (allowMips && br[bitmap::kOffMipsMinusOne] > 0) ? kMipFilterEnabled : kMipFilterDisabled;
        st.addrU = st.addrV = addr;
        st.lodBias = bias;
        addBind(name, texSlot, st);
        return true;
    };
    if (!addSpecialBitmap("sRadiosityMap", 3, kFilterLinear, kAddrClamp, true))
        addSpecialBitmap("sRadiosityMap", 2, kFilterLinear, kAddrClamp, true);
    // Items on the finished picture (the garage) belong to a world without a sky: they reflect the fixed cube.
    if (IsTextureSlotValid(g_globalCubeSlot) && !TargetSlotInOpenScene(g_globalCubeSlot) && !gxm::AfterPostFx(*info.item))
    {
        SamplerState st;
        st.minFilter = st.magFilter = kFilterLinear;
        st.mipFilter = kMipFilterDisabled;
        st.addrU = st.addrV = kAddrClamp;
        addBind("sGlobalCube", g_globalCubeSlot, st);
    }
    else if (!sb::ShaderLodBias()) // a cube, the shaders of that mode expect a strip
        addSpecialBitmap("sGlobalCube", 5, kFilterLinear, kAddrClamp, false);
    if (!addSpecialBitmap("sLightBuffer", 6, kFilterPoint, kAddrClamp, false))
    {
        const uint16_t blackSlot = EnsureFallbackBlack2D();
        if (blackSlot != kNoTextureSlot)
        {
            SamplerState st;
            st.minFilter = st.magFilter = kFilterPoint;
            st.mipFilter = kMipFilterDisabled;
            st.addrU = st.addrV = kAddrClamp;
            addBind("sLightBuffer", blackSlot, st);
        }
    }
    static const char* const kBumpSamplers[3] = {"sBumpMap0", "sBumpMap1", "sBumpMap2"};
    for (int i = 0; i < 3; ++i)
        addSpecialBitmap(kBumpSamplers[i], 7 + i, kFilterLinear, kAddrRepeat, true);
    const bool hasShadowBitmap = addSpecialBitmap("sShadowMap", 4, kFilterPoint, kAddrClamp, false);

    auto addTargetBind = [&](const char* name, TargetHandle th, uint32_t filter, uint32_t addrU, uint32_t addrV) {
        if (th < 0 || th >= static_cast<TargetHandle>(kMaxTargets) || g_tt.active == th)
            return;
        const Target& t = g_tt.t[th];
        if (!t.used || t.slot == kNoTextureSlot)
            return;
        SamplerState st;
        st.minFilter = st.magFilter = filter;
        st.mipFilter = kMipFilterDisabled;
        st.addrU = addrU;
        st.addrV = addrV;
        addBind(name, t.slot, st);
    };
    addTargetBind("sScreenCopy", kTargetScreenCopy, kFilterLinear, kAddrClamp, kAddrClamp);
    addTargetBind("sShrinkedScreenCopy", kTargetShrunkCopy, kFilterLinear, kAddrClamp, kAddrClamp);
    addTargetBind("sRenderTarget", kTargetScreenCopy, kFilterPoint, kAddrMirror, kAddrMirror);
    if (g_tt.active == kTargetMain || g_tt.active == kTargetBackBuffer)
    {
        SamplerState st;
        st.minFilter = st.magFilter = kFilterPoint;
        st.mipFilter = kMipFilterDisabled;
        st.addrU = st.addrV = kAddrClamp;
        addBind("sZBuffer",
                ReadsFarDepth(*info.item) ? EnsureFallbackWhite(false) : MainDepthTextureSlot(),
                st);
    }
    addTargetBind("sShadowSoft", postfx::SoftShadowTarget(), kFilterLinear, kAddrClamp, kAddrClamp);
    if (!hasShadowBitmap)
        addTargetBind("sShadowMap", kTargetShadowAtlas, g_shadowReads.get() == 5 ? kFilterLinear : kFilterPoint,
                      kAddrClamp, kAddrClamp);

    uint16_t def2D = kNoTextureSlot;
    if (EngineBitmap* defBm = DefaultBitmap())
        def2D = SlotForBitmap(defBm, nullptr);
    if (def2D == kNoTextureSlot)
        def2D = EnsureFallbackWhite(false);
    const uint16_t defCube = EnsureFallbackWhite(true);

    perf::Mark(perf::kSecItem);
    // 6. Geometry, D3DCOLOR conversion and buffer use tracking.
    EnsureVertexBufferD3dColorSwapped(mesh->stream0, sel.decl, 0);
    NoteVertexBufferUse(mesh->stream0);
    const uint8_t* base0 = static_cast<const uint8_t*>(VertexBufferGpuData(mesh->stream0));
    if (!base0)
        return true;

    DrawRequest req;
    req.decl = sel.decl;
    req.textures = bindings;
    req.textureCount = bindCount;
    req.defaultTexture2D = def2D;
    req.defaultTextureCube = defCube;

    const uint32_t stride0 = mesh->stride ? static_cast<uint32_t>(mesh->stride) : DeclStride(sel.decl, 0);
    const intptr_t vertexBias = mesh->indices ? static_cast<intptr_t>(mesh->baseVertexIndex)
                                              : (static_cast<intptr_t>(mesh->baseVertexIndex) +
                                                 static_cast<intptr_t>(mesh->startVertex));
    req.geometry.stream[0] = base0 + vertexBias * static_cast<intptr_t>(stride0);

    if (mesh->extraStreams)
    {
        const EngineMeshStreams* extra = static_cast<const EngineMeshStreams*>(mesh->extraStreams);
        for (int s = 1; s < kMaxStreams; ++s)
        {
            VertexBuffer* vb = extra->stream[s - 1];
            if (!vb)
                continue;
            EnsureVertexBufferD3dColorSwapped(vb, sel.decl, s);
            NoteVertexBufferUse(vb);
            if (const uint8_t* baseS = static_cast<const uint8_t*>(VertexBufferGpuData(vb)))
                req.geometry.stream[s] = baseS + vertexBias * static_cast<intptr_t>(DeclStride(sel.decl, s));
        }
    }

    switch (mesh->primType)
    {
    case PrimitiveTriangleList:
        req.geometry.primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
        req.geometry.indexCount = mesh->primCount * 3u;
        break;
    case PrimitiveTriangleStrip:
        req.geometry.primitive = SCE_GXM_PRIMITIVE_TRIANGLE_STRIP;
        req.geometry.indexCount = mesh->primCount + 2u;
        break;
    case PrimitiveQuadsPrivate:
        req.geometry.primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
        req.geometry.indexCount = mesh->primCount * 6u;
        break;
    default:
        return true;
    }

    if (mesh->indices)
    {
        NoteIndexBufferUse(mesh->indices);
        const uint16_t* ib = static_cast<const uint16_t*>(IndexBufferGpuData(mesh->indices));
        if (!ib)
            return true;
        req.geometry.indices = ib + mesh->startIndex;
    }
    else if (mesh->primType == PrimitiveQuadsPrivate)
    {
        if (mesh->primCount > kQuadIndexQuads)
            return true;
        req.geometry.indices = EnsureQuadIndices();
        if (!req.geometry.indices)
            return false;
    }
    else
    {
        if (req.geometry.indexCount > kSeqIndexCount)
            return true;
        req.geometry.indices = EnsureSeqIndices();
        if (!req.geometry.indices)
            return false;
    }

    perf::Mark(perf::kSecGeometry);
    // 7. Render flags, blend mode and pass loop.
    uint32_t packedFlags = info.item->renderFlags();
    const bool blendEnable = (packedFlags & flag::kBlend) != 0;
    if (g_fixAlphaOff.get() > 0 && isMainTarget && !blendEnable && (packedFlags & flag::kAlphaTestOff) == 0)
    {
        float opacity = 1.0f;
        if (mat)
            memcpy(&opacity, mat + bitmap::kMatOffFade, 4u);
        if (opacity >= 0.999f)
        {
            uint8_t minAlpha = 255u;
            for (uint32_t i = 0; i < bindCount; ++i)
                if (strcmp(bindings[i].sampler, "sDiffuse") == 0)
                {
                    minAlpha = TextureSlotMinAlpha(bindings[i].slot);
                    break;
                }
            const uint8_t alphaRef = (packedFlags & flag::kAlphaRef80) ? 128u : 0u;
            if (minAlpha > alphaRef)
                packedFlags |= flag::kAlphaTestOff;
        }
    }
    const BlendMode blendMode = DecodeBlendMode(materialFlags);
    const int baseVariant = FragmentVariantIndex(blendEnable, blendMode, packedFlags);
    const uint8_t effKind = EffectiveKind(key);

    bool ok = true;
    for (int p = 0; p < sel.passCount; ++p)
    {
        const PassProgram& pp = sel.pass[p];
        if (pp.vsProgram < 0 || pp.psProgram < 0)
            continue;
        req.vsProgram = pp.vsProgram;
        req.psProgram = pp.psProgram;
        if (mesh->shaderId == kShaderIdGround && hasDiffuse)
            req.psProgram = GroundDecalProgram(pp.psRequest, pp.psProgram);
        if (p > 0 && effKind == 3)
        {
            const uint32_t passFlags = (packedFlags | flag::kBlend) & ~static_cast<uint32_t>(flag::kDepthWrite);
            req.packedFlags = passFlags;
            req.fragmentVariant = FragmentVariantIndex(true, BlendMode::SrcAlphaOne, passFlags);
        }
        else
        {
            req.packedFlags = packedFlags;
            req.fragmentVariant = baseVariant;
        }
        const DrawOutcome o = Draw(req);
        if (lastOutcome)
            *lastOutcome = o;
        if (o.status != DrawStatus::Ok)
            ok = false;
    }
    return ok;
}

} // namespace gameshader
} // namespace fuelgx
