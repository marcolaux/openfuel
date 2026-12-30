// Portable 6-byte radix sort key builder for the frame draw queue (src/gxm_queue.cpp).
// Host-tested by tests/queue_sort_test.cpp.
#pragma once

#include <stdint.h>

#include "fuelgx/formats.h"

namespace fuelgx
{
namespace gxm
{

struct QueueSortInput
{
    uint8_t sortA = 0;
    uint8_t sortB = 0;
    uint8_t sortC = 0;
    uint8_t kind = 0;
    uint8_t variant = 0;
    uint16_t renderFlags = 0;
    uint16_t shaderId = 0;
    uint32_t material = 0;
    uint32_t passBlocks = 0;  // hash of per-pass blocks (slot 0 camera + slot 5 shadow bias)
    uint32_t objectBlock = 0; // snapshotted slot 12 pointer (world matrix)
    uint32_t skinBlock = 0;   // snapshotted slot 19 pointer (skin palette, 0 when unskinned)
    float depthKey = 0.0f;
    bool is3dMesh = false;
    bool isShadowCaster = false;
};

// Builds the 6-byte LSD radix key (key[5] most significant, key[0] least significant).
// sortByProgMode:
//   0: retail depth order (0x00858E60).
//   1: group shadow casters (per slice via sortB, solid before alpha-tested) and non-discard opaque main-scene draws
//      (sortA == 1, sortC == 0, !kBlend, kAlphaTestOff) by (shaderId, material); alpha-tested and blended order intact.
//   2: as 1, also grouping non-blended sortA == 1, sortC == 0 draws that use flag::kDefault (still keeping sortC >= 1
//      vegetation and blended draws in depth order).
inline void BuildQueueSortKey(const QueueSortInput& in, int sortByProgMode, uint8_t key[6])
{
    key[3] = in.kind;
    key[4] = in.sortB;
    key[5] = in.sortA;

    if (sortByProgMode > 0 && in.kind == 1u && in.is3dMesh)
    {
        const uint16_t matKey = static_cast<uint16_t>(
            ((in.material ^ (static_cast<uint32_t>(in.variant) * 0x9E3779B1u)) * 0x9E3779B1u) >> 16);
        const uint32_t objMix = in.objectBlock ^ (in.skinBlock * 0x9E3779B1u) ^ (in.passBlocks * 0x85EBCA6Bu);
        const uint16_t objKey = static_cast<uint16_t>((objMix * 0x9E3779B1u) >> 16);
        if (in.isShadowCaster)
        {
            if (in.skinBlock != 0u)
            {
                // Keep all submeshes sharing a 2 KB skinning palette contiguous, grouped by shader within.
                key[2] = 0xC0u;
                key[1] = static_cast<uint8_t>((objKey ^ (objKey >> 8)) & 0xFFu);
                key[0] = static_cast<uint8_t>(in.shaderId & 0xFFu);
                return;
            }
            const bool solid = (in.renderFlags & flag::kAlphaTestOff) != 0u;
            key[2] = static_cast<uint8_t>((solid ? 0u : 0x40u) | (in.shaderId & 0x3Fu));
            if (solid)
            {
                // Solid casters ignore material textures; keep identical pass/object blocks contiguous.
                key[1] = static_cast<uint8_t>(objKey >> 8);
                key[0] = static_cast<uint8_t>(objKey);
            }
            else if (in.sortC != 0u) // RankShadowCasters
            {
                key[1] = in.sortC;
                key[0] = 0u;
            }
            else
            {
                const uint16_t pmKey = static_cast<uint16_t>(((in.material ^ (in.passBlocks * 0x85EBCA6Bu)) * 0x9E3779B1u) >> 16);
                key[1] = static_cast<uint8_t>(pmKey >> 8);
                key[0] = static_cast<uint8_t>(pmKey);
            }
            return;
        }
        if (in.sortA == 1u)
        {
            const bool blended = (in.renderFlags & flag::kBlend) != 0u;
            const bool alphaTestOff = (in.renderFlags & flag::kAlphaTestOff) != 0u;
            const bool groupByProg = !blended && in.sortC == 0u && (alphaTestOff || sortByProgMode >= 2);
            if (groupByProg)
            {
                key[2] = static_cast<uint8_t>(in.shaderId & 0x3Fu);
                if (in.skinBlock != 0u)
                {
                    // Keep submeshes sharing a 2 KB skinning palette contiguous, ordered by material within.
                    key[1] = static_cast<uint8_t>((objKey ^ (objKey >> 8)) & 0xFFu);
                    key[0] = static_cast<uint8_t>((matKey ^ (matKey >> 8)) & 0xFFu);
                }
                else
                {
                    key[1] = static_cast<uint8_t>(matKey >> 8);
                    key[0] = static_cast<uint8_t>(matKey);
                }
                return;
            }
            const uint16_t k = static_cast<uint16_t>(static_cast<int64_t>(65535.0 / (static_cast<double>(in.depthKey) + 1.0)));
            key[2] = static_cast<uint8_t>(64u + (in.sortC < 191u ? in.sortC : 191u));
            key[1] = static_cast<uint8_t>(k >> 8);
            key[0] = static_cast<uint8_t>(k);
            return;
        }
    }

    uint16_t k = 0u;
    if (in.kind != 2u)
        k = static_cast<uint16_t>(static_cast<int64_t>(65535.0 / (static_cast<double>(in.depthKey) + 1.0)));
    key[0] = static_cast<uint8_t>(k);
    key[1] = static_cast<uint8_t>(k >> 8);
    key[2] = in.sortC;
}

} // namespace gxm
} // namespace fuelgx
