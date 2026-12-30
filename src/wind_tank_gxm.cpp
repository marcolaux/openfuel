// Draws what wind_tank.cpp computes: leaves (wind.vhl:vh_wind, sfx.phl:ph_sfxBase, pass 25) and debris (vh_debris, ph_sfxScattering, pass 26)
// from a buffer that is filled once, and the dust in pieces that thin out
// towards the ground (pass 12; the depth its program ph_soft_large asks for is always far, see kSampZBuffer in gxm_drawgame.cpp).
#include "fuelgx/wind_tank.h"

#ifdef __vita__

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/tunable.h"
#include "vehicle_effects_gxm.h"

namespace fuelgx
{
namespace
{

// 1: the puffs of the original; N: one for each N, as thick as they together; 0: none
tune::Tunable gWindDust("winddust", 1);
constexpr uint32_t kLeafPass = 25u, kDebrisPass = 26u, kDustPass = 12u;

bool Build(Renderer* r, GxmWindTank* pack)
{
    constexpr uint32_t kStatic = BufferPoolManaged | BufferWriteOnly, kDynamic = kStatic | BufferDynamic;
    pack->pieces = r->CreateVertexBuffer((kWindLeaves + kWindDebris) * 4u * sizeof(SpecialEffectsVertex), kStatic);
    pack->indices = r->CreateIndexBuffer((kWindLeaves + kWindDebris) * 6u, kStatic);
    bool ok = pack->pieces && pack->indices && FillQuadIndices(pack->indices, kWindLeaves + kWindDebris);
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        pack->dust[b] = r->CreateVertexBuffer(kMaxWindDustQuads * 4u * sizeof(SpecialEffectsVertex), kDynamic);
        ok = ok && pack->dust[b];
        SetMesh(&pack->dustMesh[b], pack->dust[b], pack->indices, sizeof(SpecialEffectsVertex));
    }
    void* const out = ok ? gxm::LockVertexBuffer(pack->pieces, 0u, 0u, 0u) : nullptr;
    if (!out)
        return false;
    SpecialEffectsVertex* const v = static_cast<SpecialEffectsVertex*>(out);
    FillWindPieces(v, kWindLeaves, 0x4C454146u);
    FillWindPieces(v + kWindLeaves * 4u, kWindDebris, 0x44454252u);
    gxm::UnlockVertexBuffer(pack->pieces);
    SetMesh(&pack->leafMesh, pack->pieces, pack->indices, sizeof(SpecialEffectsVertex));
    SetMesh(&pack->debrisMesh, pack->pieces, pack->indices, sizeof(SpecialEffectsVertex));
    return true;
}

} // namespace

uint32_t WindDustOne() { return static_cast<uint32_t>(std::max(gWindDust.get(), 0)); }

uint32_t DrawWindTank(Renderer* r, GxmWindTank* pack, const GxmVehicleEffects& effects, const WindTank& tank, const WindDust& dust,
                      const Vec3f& wind, WindGroundFn ground, void* user, const Vec3f& eye, const Vec3f& forward, bool receiveShadows)
{
    if (!r || !pack || !effects.built || pack->failed)
        return 0u;
    const WindShares shares = WindSharesAt(std::sqrt(wind.x * wind.x + wind.y * wind.y + wind.z * wind.z));
    const float metresAboveGround = shares.leaves > 0.0f ? eye.y - ground(eye.x, eye.z, user) : 0.0f;
    const uint32_t leaves = effects.leaves.pixels.empty() ? 0u : WindLeafCount(shares.leaves, metresAboveGround, kWindLeaves);
    const uint32_t debris = effects.branches.pixels.empty() ? 0u : static_cast<uint32_t>(shares.debris * static_cast<float>(kWindDebris));
    const bool dusty = dust.count != 0u && !effects.atlas.pixels.empty();
    if (leaves + debris == 0u && !dusty)
        return 0u;
    if (!pack->pieces && !Build(r, pack))
    {
        ReleaseGxmWindTank(r, pack);
        pack->failed = true;
        return 0u;
    }
    uint8_t* const block9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u));
    if (!block9)
        return 0u;
    uint32_t drawn = 0u;
    float constants[kWindConstantVectors][4];
    const auto draw = [&](EngineMesh* m, const uint8_t* material, uint32_t first, uint32_t quads, float depth, uint32_t pass) {
        m->numVertices = (first + quads) * 4u;
        m->startIndex = first * 6u;
        m->primCount = quads * 2u;
        if (EnqueueBlended(r, m, material, 0u, 2u, depth, pass, receiveShadows))
            drawn += quads;
    };
    if (dusty)
    {
        const uint32_t b = gxm::FrameSet();
        SpecialEffectsVertex* const out =
            static_cast<SpecialEffectsVertex*>(gxm::LockVertexBuffer(pack->dust[b], 0u, 0u, gxm::kLockDiscard));
        const uint32_t quads = out ? FillWindDust(dust, eye, forward, std::max(WindDustOne(), 1u), ground, user, out, kMaxWindDustQuads) : 0u;
        if (out)
            gxm::UnlockVertexBuffer(pack->dust[b]);
        static constexpr float kUser1[4] = {2.0f, 1.25f, 0.01f, 0.0f}; // as in DrawEffectParticles
        std::memcpy(block9 + 0x20u, kUser1, sizeof(kUser1));
        if (quads != 0u)
            draw(&pack->dustMesh[b], effects.billboardMaterial, 0u, quads, 3.0f, kDustPass);
    }
    if (leaves != 0u)
    {
        WindLeafConstants(tank, eye, forward, constants);
        std::memcpy(static_cast<uint8_t*>(r->AcquireStateBlock(9u)) + 0x10u, constants, sizeof(constants));
        draw(&pack->leafMesh, effects.leafMaterial, 0u, leaves, 2.0f, kLeafPass);
    }
    if (debris != 0u)
    {
        WindDebrisConstants(tank, eye, forward, constants);
        std::memcpy(static_cast<uint8_t*>(r->AcquireStateBlock(9u)) + 0x10u, constants, sizeof(constants));
        draw(&pack->debrisMesh, effects.branchMaterial, kWindLeaves, debris, 2.0f, kDebrisPass);
    }
    return drawn;
}

void ReleaseGxmWindTank(Renderer* r, GxmWindTank* pack)
{
    if (!pack)
        return;
    if (r)
    {
        if (pack->pieces)
            r->DestroyVertexBuffer(pack->pieces);
        for (VertexBuffer* b : pack->dust)
            if (b)
                r->DestroyVertexBuffer(b);
        if (pack->indices)
            r->DestroyIndexBuffer(pack->indices);
    }
    *pack = GxmWindTank();
}

} // namespace fuelgx

#endif // __vita__
