// src/screen_effects_gxm.cpp
//
// Draws what screen_effects.cpp computes, in the order of the original: mud, water, dirt (sfx.vhl:vh_screendirt with pass 33 and
// 32, vh_screenwater with pass 34, which bends a copy of the finished picture).
#include "fuelgx/screen_effects.h"

#ifdef __vita__

#include "fuelgx/gxm_postfx.h"
#include "fuelgx/tunable.h"
#include "gxm_targets_internal.h"
#include "vehicle_effects_gxm.h"

namespace fuelgx
{

namespace
{

GxmScreenEffects* g_pack = nullptr; // There is one session

// 1: while only drops are on the screen they bend the last finished picture (directbb 1), 0: a copy of this one as in the original
tune::Tunable gScreenDrops("screendrops", 0);
// 1: with directbb 1, mud and dirt leave white paint and the sky white as in the original, 0: they make it grey, -1: none (for comparison)
tune::Tunable gScreenMud("screenmud", 1);

struct ScreenDraw
{
    ScreenSplatKind kind;
    uint8_t picture, pass;
};
constexpr ScreenDraw kDraws[kScreenDraws] = {
    {ScreenSplatKind::Mud, 0u, 33u},    {ScreenSplatKind::Mud, 1u, 33u},  {ScreenSplatKind::Mud, 2u, 33u},
    {ScreenSplatKind::Splash, 0u, 34u}, {ScreenSplatKind::Drop, 0u, 34u}, {ScreenSplatKind::Dirt, 0u, 32u},
};

bool EnqueueOnScreen(Renderer* r, const EngineMesh* mesh, const uint8_t* material, uint8_t sortKey, uint32_t pass, bool overLast)
{
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(material));
    QueueItem& q = CurrentQueueItem();
    const uint8_t kind = q.kind(), sortA = q.sortA(), sortB = q.sortB(), sortC = q.sortC(), variant = q.variant();
    const uint16_t flags = q.renderFlags(), maskOr = q.featureMaskOr(), maskAnd = q.featureMaskAnd();
    const float depth = q.depthKey();
    const uint32_t target = q.targetDescriptor();
    q.setKind(pass == 34u || overLast ? 0x15u : 1u); // 0x15 copies the picture first
    q.setSort(gxm::kScreenFxSortA, sortKey, overLast ? gxm::kMudLastPictureSortC : 0u);
    q.setVariant(1u);
    q.setFeatureMaskOr(1u);
    q.setFeatureMaskAnd(1u);
    q.setDepthKey(0.05f);
    q.setTargetDescriptor(0u);
    q.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kBlend | flag::kAlphaTestOff));
    const bool drawn = r->EnqueueDrawItem(mesh, pass) >= 0;
    q.setKind(kind);
    q.setSort(sortA, sortB, sortC);
    q.setVariant(variant);
    q.setRenderFlags(flags);
    q.setFeatureMaskOr(maskOr);
    q.setFeatureMaskAnd(maskAnd);
    q.setDepthKey(depth);
    q.setTargetDescriptor(target);
    return drawn;
}

} // namespace

void* ResolveScreenEffectBitmap(uint32_t handle)
{
    const uint32_t i = handle - kScreenPictureHandleBase;
    return g_pack && i < kScreenPictureCount ? g_pack->pictures[i].record : nullptr;
}

bool BuildGxmScreenEffects(Renderer* r, GxmScreenEffects* out, const DpcBitmap* const (&pictures)[kScreenPictureCount])
{
    if (!r || !out)
        return false;
    ReleaseGxmScreenEffects(r, out);
    for (uint32_t i = 0u; i < kScreenPictureCount; ++i)
        SetBitmap(&out->pictures[i], pictures[i]);
    out->quads = r->CreateIndexBuffer(kMaxScreenSplats * 6u, BufferPoolManaged | BufferWriteOnly);
    bool ok = out->quads != nullptr;
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        out->vertices[b] = r->CreateVertexBuffer(kMaxScreenSplats * 4u * sizeof(SpecialEffectsVertex),
                                                 BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        ok = ok && out->vertices[b];
        for (EngineMesh& m : out->mesh[b])
            SetMesh(&m, out->vertices[b], out->quads, sizeof(SpecialEffectsVertex));
    }
    if (!ok || !FillQuadIndices(out->quads, kMaxScreenSplats))
    {
        ReleaseGxmScreenEffects(r, out);
        return false;
    }
    for (uint32_t i = 0u; i < kScreenDraws; ++i)
    {
        const bool water = kDraws[i].pass == 34u;
        SetMaterialRecord(out->materials[i], kScreenPictureHandleBase + (water ? kScreenWaterDiffuse : i),
                          water ? kScreenPictureHandleBase + i : 0u);
    }
    out->built = true;
    g_pack = out;
    return true;
}

uint32_t DrawScreenEffects(Renderer* r, GxmScreenEffects* pack, const ScreenEffects& fx)
{
    if (!r || !pack || !pack->built || fx.count == 0u)
        return 0u;
    const uint32_t b = gxm::FrameSet();
    SpecialEffectsVertex* vertices =
        static_cast<SpecialEffectsVertex*>(gxm::LockVertexBuffer(pack->vertices[b], 0u, 0u, gxm::kLockDiscard));
    if (!vertices)
        return 0u;
    const bool overLast = gScreenMud.get() > 0 && postfx::DirectBackBufferEnabled();
    uint32_t first[kScreenDraws + 1u] = {};
    for (uint32_t i = 0u; i < kScreenDraws; ++i)
        first[i + 1u] = first[i] + (pack->pictures[i].pixels.empty() || (gScreenMud.get() < 0 && kDraws[i].pass != 34u)
                                        ? 0u
                                        : PackScreenSplats(fx, kDraws[i].kind, kDraws[i].picture, vertices + first[i] * 4u, overLast));
    gxm::UnlockVertexBuffer(pack->vertices[b]);
    // A splash is as large as the distance it bends the picture by: in the last picture it would see itself.
    bool splash = false;
    for (uint32_t i = 0u; i < kScreenDraws; ++i)
        splash |= kDraws[i].kind == ScreenSplatKind::Splash && first[i + 1u] != first[i];
    const bool lastPicture = gScreenDrops.get() > 0 && !splash && postfx::DirectBackBufferEnabled();
    uint32_t drawn = 0u;
    for (uint32_t i = 0u; i < kScreenDraws; ++i)
    {
        const uint8_t sortKey = lastPicture && kDraws[i].kind == ScreenSplatKind::Drop ? gxm::kLastPictureSortB
                                                                                       : static_cast<uint8_t>(gxm::kScreenFxSortB + i);
        EngineMesh& m = pack->mesh[b][i];
        const uint32_t quads = first[i + 1u] - first[i];
        m.numVertices = first[kScreenDraws] * 4u;
        m.startIndex = first[i] * 6u;
        m.primCount = quads * 2u;
        if (quads != 0u && EnqueueOnScreen(r, &m, pack->materials[i], sortKey, kDraws[i].pass, overLast && kDraws[i].pass != 34u))
            drawn += quads;
    }
    return drawn;
}

void ReleaseGxmScreenEffects(Renderer* r, GxmScreenEffects* pack)
{
    if (!pack)
        return;
    if (g_pack == pack)
        g_pack = nullptr;
    if (r)
    {
        if (pack->built)
            for (EffectBitmap& picture : pack->pictures)
                ReleaseBitmap(r, &picture);
        for (VertexBuffer* v : pack->vertices)
            if (v)
                r->DestroyVertexBuffer(v);
        if (pack->quads)
            r->DestroyIndexBuffer(pack->quads);
    }
    *pack = GxmScreenEffects();
}

} // namespace fuelgx

#endif // __vita__
