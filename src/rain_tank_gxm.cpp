// Draws the rain of rain_tank.cpp: one draw of rain.vhl:vh_rain (pass 16) from a buffer that is filled once, and one of vh_splash
// (pass 17), both with sfx.phl:ph_sfxBase; the mist is sfx.vhl:vh_billboard with ph_billboard (pass 30).
#include "fuelgx/rain_tank.h"

#ifdef __vita__

#include <algorithm>
#include <cstring>

#include "fuelgx/ingame_vehicle.h"
#include "fuelgx/tunable.h"
#include "vehicle_effects_gxm.h"

namespace fuelgx
{
namespace
{

// At full rain; 12288 and 1024 as in the original, less for the console. Taken when it first rains.
tune::Tunable gRainDrops("raindrops", static_cast<int>(kRainDrops));
tune::Tunable gRainSplashes("rainsplashes", static_cast<int>(kRainSplashes));
// Puffs of mist at once in the heaviest rain; 4 as in the original, 0 none. Each lies over a large part of the picture.
tune::Tunable gRainMist("rainmist", 4);
constexpr uint32_t kDropsAPicture = 2048u; // all at once took 11 ms on the console
constexpr uint32_t kRainPass = 16u, kSplashPass = 17u, kMistPass = 30u;

bool Build(Renderer* r, GxmRain* pack)
{
    constexpr uint32_t kStatic = BufferPoolManaged | BufferWriteOnly;
    const uint32_t drops = static_cast<uint32_t>(std::clamp(gRainDrops.get(), 0, static_cast<int>(kRainDrops)));
    const uint32_t splashes = static_cast<uint32_t>(std::clamp(gRainSplashes.get(), 0, static_cast<int>(kRainSplashes)));
    const uint32_t quads = std::max({drops, splashes, kMaxRainMist});
    pack->indices = r->CreateIndexBuffer(quads * 6u, kStatic);
    if (!pack->indices || !FillQuadIndices(pack->indices, quads))
        return false;
    // The system takes about 20 ms for 1.5 MiB of main memory, 1 to 2 for video memory
    pack->drops = r->CreateVertexBuffer(std::max(drops, 1u) * 4u * sizeof(SpecialEffectsVertex), kStatic | BufferVideoMemory);
    if (!pack->drops)
        return false;
    SetMesh(&pack->dropMesh, pack->drops, pack->indices, sizeof(SpecialEffectsVertex));
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        const uint32_t bytes = std::max(splashes, 1u) * 4u * sizeof(SpecialEffectsVertex);
        pack->splashes[b] = r->CreateVertexBuffer(bytes, BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        void* const quad = pack->splashes[b] ? gxm::LockVertexBuffer(pack->splashes[b], 0u, 0u, 0u) : nullptr;
        if (!quad)
            return false;
        std::memset(quad, 0, bytes); // a splash without a place has no area
        gxm::UnlockVertexBuffer(pack->splashes[b]);
        SetMesh(&pack->splashMesh[b], pack->splashes[b], pack->indices, sizeof(SpecialEffectsVertex));
        pack->filled[b] = 0u;
        pack->mist[b] = r->CreateVertexBuffer(kMaxRainMist * 4u * sizeof(SpecialEffectsVertex), BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        if (!pack->mist[b])
            return false;
        SetMesh(&pack->mistMesh[b], pack->mist[b], pack->indices, sizeof(SpecialEffectsVertex));
    }
    pack->dropCount = drops;
    pack->splashCount = splashes;
    return true;
}

// The GPU may read the drops in front of these.
void FillMoreDrops(GxmRain* pack)
{
    const uint32_t count = std::min(pack->dropCount - pack->dropsReady, kDropsAPicture);
    void* const out = count != 0u ? gxm::LockVertexBuffer(pack->drops, 0u, 0u, gxm::kLockNoOverwrite) : nullptr;
    if (!out)
        return;
    pack->dropSeed = FillRainDrops(static_cast<SpecialEffectsVertex*>(out) + pack->dropsReady * 4u, count, pack->dropSeed);
    gxm::UnlockVertexBuffer(pack->drops);
    pack->dropsReady += count;
}

uint32_t Draw(Renderer* r, EngineMesh* mesh, const uint8_t* material, uint32_t pass, const float (*user)[4], uint32_t vectors,
              uint32_t quads, bool receiveShadows)
{
    uint8_t* const block9 = quads != 0u ? static_cast<uint8_t*>(r->AcquireStateBlock(9u)) : nullptr;
    if (!block9)
        return 0u;
    if (vectors != 0u)
        std::memcpy(block9 + 0x10u, user, vectors * sizeof(user[0]));
    mesh->numVertices = quads * 4u;
    mesh->startIndex = 0u;
    mesh->primCount = quads * 2u;
    return EnqueueBlended(r, mesh, material, 0u, 2u, 2.0f, pass, receiveShadows) ? quads : 0u;
}

} // namespace

uint32_t DrawRain(Renderer* r, GxmRain* pack, const GxmVehicleEffects& effects, const RainTank& tank, const RainSplashes& splashes,
                  const RainMist& mist, float amount, const ChaseCameraState& camera, bool receiveShadows)
{
    if (!r || !pack || !effects.built || !(amount > 0.0f) || pack->failed)
        return 0u;
    if (!pack->indices && !Build(r, pack)) // 2.1 MB that are not needed before it rains
    {
        ReleaseGxmRain(r, pack);
        pack->failed = true;
        return 0u;
    }
    FillMoreDrops(pack);
    uint32_t drawn = 0u;
    if (!effects.splash.pixels.empty())
    {
        // The GPU may still read the buffers of the pictures before; each of the sets gets what has changed since its own last turn
        const uint32_t b = gxm::FrameSet(), count = RainCount(amount, pack->splashCount);
        if (pack->filled[b] != splashes.steps)
            if (void* const out = gxm::LockVertexBuffer(pack->splashes[b], 0u, 0u, 0u))
            {
                FillRainSplashes(splashes, pack->filled[b], static_cast<SpecialEffectsVertex*>(out), pack->splashCount);
                gxm::UnlockVertexBuffer(pack->splashes[b]);
                pack->filled[b] = splashes.steps;
            }
        float user[kSplashConstantVectors][4];
        SplashConstants(splashes, user);
        drawn += Draw(r, &pack->splashMesh[b], effects.splashMaterial, kSplashPass, user, kSplashConstantVectors, count, receiveShadows);
    }
    if (!effects.atlas.pixels.empty() && mist.count != 0u)
    {
        const uint32_t b = gxm::FrameSet();
        uint32_t puffs = 0u;
        if (void* const out = gxm::LockVertexBuffer(pack->mist[b], 0u, 0u, gxm::kLockDiscard))
        {
            puffs = FillRainMist(mist, camera.eye, camera.forward, static_cast<SpecialEffectsVertex*>(out));
            gxm::UnlockVertexBuffer(pack->mist[b]);
        }
        drawn += Draw(r, &pack->mistMesh[b], effects.billboardMaterial, kMistPass, nullptr, 0u, puffs, false);
    }
    if (!effects.atlas.pixels.empty())
    {
        float user[kRainConstantVectors][4];
        RainConstants(tank, camera.eye, camera.right, camera.up, camera.forward, user);
        drawn += Draw(r, &pack->dropMesh, effects.billboardMaterial, kRainPass, user, kRainConstantVectors,
                      std::min(RainCount(amount, pack->dropCount), pack->dropsReady), receiveShadows);
    }
    return drawn;
}

uint32_t RainMistPuffs() { return static_cast<uint32_t>(std::clamp(gRainMist.get(), 0, 8)); }

void ReleaseGxmRain(Renderer* r, GxmRain* pack)
{
    if (r && pack)
    {
        for (VertexBuffer* splashes : pack->splashes)
            if (splashes)
                r->DestroyVertexBuffer(splashes);
        for (VertexBuffer* mist : pack->mist)
            if (mist)
                r->DestroyVertexBuffer(mist);
        if (pack->drops)
            r->DestroyVertexBuffer(pack->drops);
        if (pack->indices)
            r->DestroyIndexBuffer(pack->indices);
    }
    if (pack)
        *pack = GxmRain();
}

} // namespace fuelgx

#endif // __vita__
