// Strikes of lightning, see lightning.h.
#include "fuelgx/lightning.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "fuelgx/vehicle_effects.h"
#include "vehicle_effects_math.h"

namespace fuelgx
{
namespace
{

constexpr float kNearest = 600.0f, kFarthest = 3000.0f;   // Param 5234, 5235
constexpr float kShortestLife = 0.5f, kLongestLife = 1.2f; // 5241, 5242
constexpr float kWidthOfHeight = 0.9f;                    // 5243
constexpr float kAboveCamera = 200.0f;                    // 5245
constexpr float kLowClouds = 400.0f, kHighClouds = 800.0f; // 5202 at full cloud, 5203 at none
constexpr float kBrightness = 3.5f;                       // 5240
constexpr float kFlash = 0.45f;
constexpr uint32_t kBoltsPerStrike = 2u;                  // 5246: always the second one

void Strike(Lightning* l, float cloud, const Vec3f& eye, const Vec3f& forward, LightningGround ground, void* user)
{
    bool seen = false;
    for (uint32_t i = 0u; i < kBoltsPerStrike; ++i)
    {
        const float r = Lerp(kNearest, kFarthest, Random01(&l->seed)), angle = Random01(&l->seed) * 6.2831853f;
        const float x = eye.x + (std::sin(angle) - std::cos(angle)) * r, z = eye.z + (std::sin(angle) + std::cos(angle)) * r;
        seen = static_cast<uint32_t>(Random01(&l->seed) * 4.0f) != 2u; // one kind of four stays in the clouds
        l->thunder = {x, eye.y, z};
        const uint32_t picture = std::min(static_cast<uint32_t>(Random01(&l->seed) * kLightningPictures), kLightningPictures - 1u);
        const float life = Lerp(kShortestLife, kLongestLife, Random01(&l->seed));
        if (!seen)
            continue;
        LightningBolt* const bolt = std::min_element(std::begin(l->bolts), std::end(l->bolts),
                                                     [](const LightningBolt& a, const LightningBolt& b) { return a.life < b.life; });
        const float foot = ground ? ground(x, z, user) : 0.0f;
        bolt->foot = {x, foot, z};
        bolt->height = std::max(0.0f, eye.y + kAboveCamera + Lerp(kHighClouds, kLowClouds, cloud) - foot);
        bolt->picture = picture;
        bolt->life = life;
    }
    ++l->strikes;
    const float dx = l->thunder.x - eye.x, dz = l->thunder.z - eye.z, distance = std::sqrt(dx * dx + dz * dz);
    if (seen && dx * forward.x + dz * forward.z > 0.5f * distance)
    {
        l->flash = std::max(0.0f, kFlash * (1.0f - distance / kFarthest));
        l->flashAge = 0.0f;
    }
}

} // namespace

void StepLightning(Lightning* l, float cloud, const Vec3f& eye, const Vec3f& forward, LightningGround ground, void* user, float dt)
{
    if (!l)
        return;
    if (l->seed == 0u)
        l->seed = 0x2F6E2B1u;
    for (LightningBolt& bolt : l->bolts)
        bolt.life = std::max(0.0f, bolt.life - dt);
    l->flashAge += dt;
    if (l->flashAge > 0.1f) // no picture took it
        l->flash = 0.0f;
    if (cloud < kLightningCloud)
        return;
    l->wait -= dt;
    if (l->wait > 0.0f)
        return;
    l->wait = Random01(&l->seed) * kLightningEverySeconds;
    Strike(l, std::min(cloud, 1.0f), eye, forward, ground, user);
}

float LightningAlpha(const LightningBolt& bolt) { return Clamp(bolt.life / kLightningFadeSeconds, 0.0f, 1.0f); }

bool ReadLightningShape(const uint8_t* pixels, size_t bytes, LightningShape* out)
{
    constexpr uint32_t kBlocksX = 256u, kBlocksY = 64u, kPictureBlocks = kBlocksX / 4u, kBandBlocks = kBlocksY / kLightningBands;
    if (!pixels || !out || bytes < kBlocksX * kBlocksY * 16u)
        return false;
    constexpr uint32_t kDark = 4u; // of 255, not seen even at this brightness
    for (uint32_t p = 0u; p < kLightningPictures; ++p)
        for (uint32_t band = 0u; band < kLightningBands; ++band)
        {
            uint32_t first[2] = {kPictureBlocks, kPictureBlocks}, last[2] = {0u, 0u};
            for (uint32_t y = band * kBandBlocks; y < (band + 1u) * kBandBlocks; ++y)
                for (uint32_t x = 0u; x < kPictureBlocks; ++x)
                {
                    // The two ends of a block hold its brightest value, except the 255 of the short form of alpha
                    const uint8_t* const block = pixels + (y * kBlocksX + p * kPictureBlocks + x) * 16u;
                    uint32_t alpha = std::max(block[0], block[1]);
                    if (block[0] <= block[1])
                    {
                        uint64_t bits = 0u;
                        std::memcpy(&bits, block + 2, 6u);
                        for (uint32_t i = 0u; i < 16u; ++i)
                            if (((bits >> (i * 3u)) & 7u) == 7u)
                                alpha = 255u;
                    }
                    const uint32_t red = static_cast<uint32_t>(std::max(block[9] >> 3, block[11] >> 3)) * 255u / 31u;
                    const uint32_t value[2] = {alpha, red};
                    for (uint32_t k = 0u; k < 2u; ++k)
                        if (value[k] > kDark)
                        {
                            first[k] = std::min(first[k], x);
                            last[k] = std::max(last[k], x + 1u);
                        }
                }
            for (uint32_t k = 0u; k < 2u; ++k)
            {
                const bool lit = first[k] < last[k];
                out->from[k][p][band] = lit ? static_cast<float>(first[k]) / kPictureBlocks : 0.0f;
                out->to[k][p][band] = lit ? static_cast<float>(last[k]) / kPictureBlocks : 0.0f;
            }
        }
    return true;
}

uint32_t FillLightning(const Lightning& l, const LightningShape& shape, float fog, const Vec3f& eye, const Vec3f& forward,
                       SpecialEffectsVertex* out)
{
    fog = Clamp(fog, 0.0f, 1.0f);
    uint32_t quads = 0u;
    for (const LightningBolt& bolt : l.bolts)
    {
        const float alpha = LightningAlpha(bolt);
        if (alpha <= 0.0f || bolt.height <= 0.0f)
            continue;
        const float dx = bolt.foot.x - eye.x, dz = bolt.foot.z - eye.z, width = bolt.height * kWidthOfHeight;
        if (dx * forward.x + dz * forward.z < -width)
            continue;
        const uint16_t bright = Half(kBrightness), fade = Half(alpha);
        for (uint32_t band = 0u; band < kLightningBands; ++band)
        {
            float from = 1.0f, to = 0.0f;
            for (uint32_t k = 0u; k < 2u; ++k)
            {
                const float a = shape.from[k][bolt.picture][band], b = shape.to[k][bolt.picture][band];
                if (b <= a || (k == 0u ? fog >= 1.0f : fog <= 0.0f)) // what the fog leaves of either
                    continue;
                from = std::min(from, a);
                to = std::max(to, b);
            }
            if (to <= from)
                continue;
            for (uint32_t corner = 0u; corner < 4u; ++corner)
            {
                const float u = corner < 2u ? from : to;
                const float v = static_cast<float>(band + ((corner & 1u) ? 0u : 1u)) / kLightningBands; // 0 is the top
                SpecialEffectsVertex& vertex = *out++;
                vertex.positionRotation[0] = bolt.foot.x;
                vertex.positionRotation[1] = bolt.foot.y + bolt.height * 0.5f;
                vertex.positionRotation[2] = bolt.foot.z;
                vertex.positionRotation[3] = fog;
                vertex.uvscale[0] = Half((static_cast<float>(bolt.picture) + u) * 0.25f);
                vertex.uvscale[1] = Half(v);
                vertex.uvscale[2] = Half((u - 0.5f) * width);
                vertex.uvscale[3] = Half((0.5f - v) * bolt.height);
                vertex.rgba[0] = vertex.rgba[1] = vertex.rgba[2] = bright;
                vertex.rgba[3] = fade;
            }
            ++quads;
        }
    }
    return quads;
}

} // namespace fuelgx
