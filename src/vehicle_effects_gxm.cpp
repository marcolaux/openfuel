// src/vehicle_effects_gxm.cpp
//
// Draws what vehicle_effects.cpp computes: all particles and flames as one draw (sfx.vhl:vh_billboard_soft, pass 11), a second
// one for exhaust smoke, which has a picture of its own; all trails as one draw (decal.vhl:vh_decal, pass 27).
#include "fuelgx/vehicle_effects.h"

#ifdef __vita__

#include <cstring>

#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/tunable.h"
#include "fuelgx/vehicle_patches.h"
#include "fuelgx/vehicle_sparks.h"
#include "gxm_internal.h"
#include "vehicle_effects_gxm.h"

namespace fuelgx
{

namespace
{

GxmVehicleEffects* g_pack = nullptr; // There is one session

// 1: the other vehicles' wheel tracks are lit as flat ground (src/fast_shaders/tracks_fp.inc), which costs less a pixel
tune::Tunable gTrackCheap("trackcheap", 0);

// The dust puffs as octagons, for fewer pixels. 1: 12.5 % of the area less, only alpha up to 5 of 255 of their picture
// lies there; 2: the regular octagon, 17 % less, alpha up to 23 of 255
tune::Tunable gDustOct("dustoct", 0);

} // namespace

void* ResolveVehicleEffectBitmap(uint32_t handle)
{
    if (!g_pack)
        return nullptr;
    switch (handle)
    {
    case kVehicleFxAtlasBmpHandle: return g_pack->atlas.record;
    case kExhaustSmokeBmpHandle: return g_pack->exhaust.record;
    case kWheelSkidDiffuseBmpHandle: return g_pack->trailDiffuse.record;
    case kWheelSkidNormalBmpHandle: return g_pack->trailNormal.record;
    case kSparkBmpHandle: return g_pack->spark.record;
    case kVehiclePatchBmpHandle: return g_pack->patch.record;
    case kRainSplashBmpHandle: return g_pack->splash.record;
    case kWindLeavesBmpHandle: return g_pack->leaves.record;
    case kWindBranchesBmpHandle: return g_pack->branches.record;
    default: return nullptr;
    }
}

bool BuildGxmVehicleEffects(Renderer* r, GxmVehicleEffects* out, const DpcBitmap* atlas, const DpcBitmap* exhaust,
                            const DpcBitmap* trailDiffuse, const DpcBitmap* trailNormal, const DpcBitmap* splash,
                            const DpcBitmap* spark, const DpcBitmap* patch, const DpcBitmap* leaves, const DpcBitmap* branches,
                            SkidTrails* skids)
{
    if (!r || !out)
        return false;
    ReleaseGxmVehicleEffects(r, out, skids);
    SetBitmap(&out->atlas, atlas);
    SetBitmap(&out->exhaust, exhaust);
    SetBitmap(&out->trailDiffuse, trailDiffuse);
    SetBitmap(&out->trailNormal, trailNormal);
    SetBitmap(&out->splash, splash);
    SetBitmap(&out->spark, spark);
    SetBitmap(&out->patch, patch);
    SetBitmap(&out->leaves, leaves);
    SetBitmap(&out->branches, branches);
    SetMaterialRecord(out->billboardMaterial, kVehicleFxAtlasBmpHandle, 0u);
    SetMaterialRecord(out->exhaustMaterial, kExhaustSmokeBmpHandle, 0u);
    SetMaterialRecord(out->sparkMaterial, kSparkBmpHandle, 0u, true);
    SetMaterialRecord(out->splashMaterial, kRainSplashBmpHandle, 0u);
    SetMaterialRecord(out->leafMaterial, kWindLeavesBmpHandle, 0u);
    SetMaterialRecord(out->branchMaterial, kWindBranchesBmpHandle, 0u);
    SetMaterialRecord(out->patchMaterial, kVehiclePatchBmpHandle, kWheelSkidNormalBmpHandle);
    SetMaterialRecord(out->trailMaterial, kWheelSkidDiffuseBmpHandle, kWheelSkidNormalBmpHandle);

    constexpr uint32_t kDynamic = BufferPoolManaged | BufferDynamic | BufferWriteOnly;
    const uint32_t trailBytes = kMaxSkidTrails * kSkidTrailVertices * sizeof(SkidTrailVertex);
    out->quads = r->CreateIndexBuffer((kMaxEffectQuads + kMaxSparks) * 6u, BufferPoolManaged | BufferWriteOnly);
    out->octagons = r->CreateIndexBuffer((kMaxEffectQuads + kMaxSparks) * 18u, BufferPoolManaged | BufferWriteOnly);
    out->trails = r->CreateVertexBuffer(trailBytes, kDynamic);
    bool ok = out->quads && out->octagons && out->trails;
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        out->billboards[b] = r->CreateVertexBuffer((kMaxEffectQuads + kMaxSparks) * 8u * sizeof(SpecialEffectsVertex), kDynamic);
        out->trailIndices[b] = r->CreateIndexBuffer(kMaxSkidIndices, kDynamic);
        out->patches[b] = r->CreateVertexBuffer(kMaxPatchQuads * 4u * sizeof(SkidTrailVertex), kDynamic);
        ok = ok && out->billboards[b] && out->trailIndices[b] && out->patches[b];
        SetMesh(&out->patchMesh[b], out->patches[b], out->quads, sizeof(SkidTrailVertex));
        SetMesh(&out->billboardMesh[b], out->billboards[b], out->quads, sizeof(SpecialEffectsVertex));
        out->exhaustMesh[b] = out->sparkMesh[b] = out->billboardMesh[b];
        SetMesh(&out->trailMesh[b], out->trails, out->trailIndices[b], sizeof(SkidTrailVertex));
        SetMesh(&out->trailFlatMesh[b], out->trails, out->trailIndices[b], sizeof(SkidTrailVertex));
    }
    if (!ok || !FillQuadIndices(out->quads, kMaxEffectQuads + kMaxSparks) || !FillOctagonIndices(out->octagons, kMaxEffectQuads + kMaxSparks))
    {
        ReleaseGxmVehicleEffects(r, out, skids);
        return false;
    }

    // Points are written once where they stay. Only the end below a wheel changes while the GPU may read it: it moves
    // by a few centimetres, so the buffer needs no second copy.
    void* trails = gxm::LockVertexBuffer(out->trails, 0u, 0u, 0u);
    if (trails)
    {
        std::memset(trails, 0, trailBytes);
        gxm::UnlockVertexBuffer(out->trails);
        if (skids && !out->trailDiffuse.pixels.empty() && !out->trailNormal.pixels.empty())
            skids->vertices = static_cast<SkidTrailVertex*>(trails);
    }
    out->built = true;
    g_pack = out;
    return true;
}

uint32_t DrawSkidTrails(Renderer* r, GxmVehicleEffects* pack, const SkidTrails& skids, const Vec3f& eye,
                        const Vec3f& view, bool receiveShadows)
{
    if (!r || !pack || !pack->built || !skids.vertices || skids.liveCount == 0u)
        return 0u;
    const uint32_t b = gxm::FrameSet();
    uint16_t* indices = static_cast<uint16_t*>(gxm::LockIndexBuffer(pack->trailIndices[b], 0u, 0u, gxm::kLockDiscard));
    if (!indices)
        return 0u;
    // With trackcheap the marks of the other vehicles come second in the buffer, as a draw of their own: their sort C tells
    // gxm_drawgame.cpp to light them as flat ground.
    const bool cheap = gTrackCheap.get() > 0;
    const uint32_t count =
        PackSkidTrailIndices(skids, eye, view, indices, cheap ? SkidTrailSet::Full : SkidTrailSet::All);
    const uint32_t flat = cheap ? PackSkidTrailIndices(skids, eye, view, indices + count, SkidTrailSet::Flat) : 0u;
    gxm::UnlockIndexBuffer(pack->trailIndices[b]);
    uint32_t drawn = 0u;
    const auto draw = [&](EngineMesh* m, uint32_t first, uint32_t indexCount, uint8_t sortC) {
        m->numVertices = kMaxSkidTrails * kSkidTrailVertices;
        m->startIndex = first;
        m->primCount = indexCount / 3u;
        if (indexCount != 0u && EnqueueBlended(r, m, pack->trailMaterial, 40u, sortC, 8.0f, kTrailPass, receiveShadows))
            drawn += m->primCount;
    };
    draw(&pack->trailFlatMesh[b], count, flat, kFlatTrailSortC);
    draw(&pack->trailMesh[b], 0u, count, 0u);
    return drawn;
}

uint32_t DrawVehiclePatches(Renderer* r, GxmVehicleEffects* pack, VehiclePatches* patches, const PatchVehicle* vehicles, uint32_t count,
                            const PatchFrame& frame, bool receiveShadows)
{
    if (!r || !pack || !pack->built || pack->patch.pixels.empty() || pack->trailNormal.pixels.empty())
        return 0u;
    const uint32_t b = gxm::FrameSet();
    SkidTrailVertex* vertices =
        static_cast<SkidTrailVertex*>(gxm::LockVertexBuffer(pack->patches[b], 0u, 0u, gxm::kLockDiscard));
    if (!vertices)
        return 0u;
    const uint32_t quads = PackVehiclePatches(patches, vehicles, count, frame, vertices);
    gxm::UnlockVertexBuffer(pack->patches[b]);
    EngineMesh* const m = &pack->patchMesh[b];
    m->numVertices = quads * 4u;
    m->startIndex = 0u;
    m->primCount = quads * 2u;
    // Below the trails. They are black, so the light of flat ground is enough where the trails have it too, and no shadow shows on them.
    const bool cheap = gTrackCheap.get() > 0;
    return quads != 0u && EnqueueBlended(r, m, pack->patchMaterial, 40u, cheap ? kFlatTrailSortC : 0u, 8.0f, kTrailPass, receiveShadows && !cheap)
               ? quads
               : 0u;
}

uint32_t DrawEffectParticles(Renderer* r, GxmVehicleEffects* pack, const VehicleEffects& fx, const Vec3f& eye,
                             const Vec3f& view, bool receiveShadows, const EffectDrawLimits& limits,
                             const VehicleSparks* sparks)
{
    if (!r || !pack || !pack->built || pack->atlas.pixels.empty() ||
        fx.particleCount + fx.flameCount + (sparks ? sparks->count : 0u) == 0u)
        return 0u;
    const uint32_t b = gxm::FrameSet();
    SpecialEffectsVertex* vertices =
        static_cast<SpecialEffectsVertex*>(gxm::LockVertexBuffer(pack->billboards[b], 0u, 0u, gxm::kLockDiscard));
    if (!vertices)
        return 0u;
    uint32_t exhaust = 0u;
    EffectDrawLimits shaped = limits;
    shaped.corner = gDustOct.get() <= 0 ? 0.0f : gDustOct.get() == 1 ? 0.5f : 0.41421356f;
    const uint32_t corners = shaped.corner > 0.0f ? 8u : 4u, indices = shaped.corner > 0.0f ? 18u : 6u;
    const uint32_t count = PackEffectParticles(fx, eye, view, vertices, &exhaust, shaped);
    const uint32_t glowing = sparks && !pack->spark.pixels.empty()
                                 ? PackVehicleSparks(*sparks, eye, view, vertices + count * corners, corners == 8u)
                                 : 0u;
    gxm::UnlockVertexBuffer(pack->billboards[b]);
    if (count + glowing == 0u)
        return 0u;
    if (uint8_t* block9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u)))
    {
        // C_USER1: billboards fade out between 2 m and 1.25 m from the camera; smallest alpha that is drawn.
        static constexpr float kUser1[4] = {2.0f, 1.25f, 0.01f, 0.0f};
        std::memcpy(block9 + 0x20u, kUser1, sizeof(kUser1));
    }
    uint32_t drawn = 0u;
    const auto draw = [&](EngineMesh* m, const uint8_t* material, uint32_t first, uint32_t quads, uint8_t sortC = 1u) {
        m->indices = shaped.corner > 0.0f ? pack->octagons : pack->quads;
        m->numVertices = (count + glowing) * corners;
        m->startIndex = first * indices;
        m->primCount = quads * indices / 3u;
        if (quads != 0u && EnqueueBlended(r, m, material, 0u, sortC, 4.0f, 11u, receiveShadows))
            drawn += m->primCount;
    };
    if (!pack->exhaust.pixels.empty())
        draw(&pack->exhaustMesh[b], pack->exhaustMaterial, 0u, exhaust);
    draw(&pack->billboardMesh[b], pack->billboardMaterial, exhaust, count - exhaust);
    draw(&pack->sparkMesh[b], pack->sparkMaterial, count, glowing, kSparkSortC);
    return drawn;
}

void ReleaseGxmVehicleEffects(Renderer* r, GxmVehicleEffects* pack, SkidTrails* skids)
{
    if (!pack)
        return;
    if (g_pack == pack)
        g_pack = nullptr;
    if (skids)
        skids->vertices = nullptr;
    if (r)
    {
        if (pack->built)
        {
            ReleaseBitmap(r, &pack->atlas);
            ReleaseBitmap(r, &pack->exhaust);
            ReleaseBitmap(r, &pack->trailDiffuse);
            ReleaseBitmap(r, &pack->trailNormal);
            ReleaseBitmap(r, &pack->splash);
            ReleaseBitmap(r, &pack->spark);
            ReleaseBitmap(r, &pack->patch);
            ReleaseBitmap(r, &pack->leaves);
            ReleaseBitmap(r, &pack->branches);
        }
        for (uint32_t b = 0u; b < kFrameSets; ++b)
        {
            if (pack->billboards[b])
                r->DestroyVertexBuffer(pack->billboards[b]);
            if (pack->patches[b])
                r->DestroyVertexBuffer(pack->patches[b]);
            if (pack->trailIndices[b])
                r->DestroyIndexBuffer(pack->trailIndices[b]);
        }
        if (pack->trails)
            r->DestroyVertexBuffer(pack->trails);
        if (pack->quads)
            r->DestroyIndexBuffer(pack->quads);
        if (pack->octagons)
            r->DestroyIndexBuffer(pack->octagons);
    }
    *pack = GxmVehicleEffects();
}

} // namespace fuelgx

#endif // __vita__
