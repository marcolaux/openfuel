// Draws the falling snow of snow_tank.cpp: one draw of snow.vhl:vh_snow and sfx.phl:ph_sfxBase (pass 18) from a buffer that is filled once.
#include "fuelgx/snow_tank.h"

#ifdef __vita__

#include <algorithm>
#include <cstring>

#include "fuelgx/tunable.h"
#include "vehicle_effects_gxm.h"

namespace fuelgx
{
namespace
{

// Flakes at full snow; 12000 as in the original, less for the console. Taken when it first snows.
tune::Tunable gSnowFlakes("snowflakes", static_cast<int>(kSnowFlakes));
constexpr uint32_t kFlakesAPicture = 2048u; // all at once took 6 ms on the console
constexpr uint32_t kSnowPass = 18u;

} // namespace

uint32_t DrawSnowTank(Renderer* r, GxmSnowTank* pack, const GxmVehicleEffects& effects, const SnowTank& tank, float amount,
                      const Vec3f& wind, const Vec3f& eye, const Vec3f& forward, bool receiveShadows)
{
    if (!r || !pack || !effects.built || effects.atlas.pixels.empty() || !(amount > 0.0f) || pack->failed)
        return 0u;
    if (!pack->vertices) // 1.5 MB that a player who never comes to snow does not need
    {
        const uint32_t flakes = static_cast<uint32_t>(std::clamp(gSnowFlakes.get(), 0, static_cast<int>(kSnowFlakes)));
        if (flakes == 0u)
            return 0u;
        constexpr uint32_t kStatic = BufferPoolManaged | BufferWriteOnly;
        pack->vertices = r->CreateVertexBuffer(flakes * 4u * sizeof(SpecialEffectsVertex), kStatic | BufferVideoMemory); // as the rain
        pack->indices = r->CreateIndexBuffer(flakes * 6u, kStatic);
        if (!pack->vertices || !pack->indices || !FillQuadIndices(pack->indices, flakes))
        {
            pack->failed = true;
            return 0u;
        }
        SetMesh(&pack->mesh, pack->vertices, pack->indices, sizeof(SpecialEffectsVertex));
        pack->flakes = flakes;
    }
    if (const uint32_t more = std::min(pack->flakes - pack->ready, kFlakesAPicture))
        if (void* const out = gxm::LockVertexBuffer(pack->vertices, 0u, 0u, gxm::kLockNoOverwrite)) // the GPU may read those in front
        {
            pack->seed = FillSnowFlakes(static_cast<SpecialEffectsVertex*>(out) + pack->ready * 4u, more, pack->seed);
            gxm::UnlockVertexBuffer(pack->vertices);
            pack->ready += more;
        }
    const uint32_t count = std::min(SnowFlakeCount(amount, pack->flakes), pack->ready);
    if (count == 0u)
        return 0u;
    uint8_t* const block9 = static_cast<uint8_t*>(r->AcquireStateBlock(9u));
    if (!block9)
        return 0u;
    float user[kSnowConstantVectors][4];
    SnowConstants(tank, wind, eye, forward, user);
    std::memcpy(block9 + 0x10u, user, sizeof(user));
    pack->mesh.numVertices = count * 4u;
    pack->mesh.startIndex = 0u;
    pack->mesh.primCount = count * 2u;
    return EnqueueBlended(r, &pack->mesh, effects.billboardMaterial, 0u, 2u, 2.0f, kSnowPass, receiveShadows) ? count : 0u;
}

void ReleaseGxmSnowTank(Renderer* r, GxmSnowTank* pack)
{
    if (r && pack && pack->vertices)
        r->DestroyVertexBuffer(pack->vertices);
    if (r && pack && pack->indices)
        r->DestroyIndexBuffer(pack->indices);
    if (pack)
        *pack = GxmSnowTank();
}

} // namespace fuelgx

#endif // __vita__
