// Engine bitmap -> texture slot. The original has no texture-creation call: the pass binder creates the Direct3D texture at
// the first bind of a bitmap and writes the slot to the record (docs/CONVENTIONS_CHECK.md T1). This is that step for the
// back end. The bitmap record layout used is the partial one of bitmap_adapt.h. Run state: host test of the plan and the DDS
// reader (tests/bitmap_adapt_test.cpp); the Vita-side creation is called by nothing yet (the 2D path reaches it only when a
// current material, a handle resolver and a bitmap record exist), never run.
#include <psp2/kernel/processmgr.h>
#include <stdlib.h>
#include <string.h>

#include "bitmap_adapt.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/log_seldom.h"
#include "fuelgx/perf_probe.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace gxm
{
namespace
{
constexpr uint32_t kSlots = 4096;
const void* g_owner[kSlots];       // bitmap record that created the slot
// Bitmaps that could not be turned into a texture (logged once): by address, so an entry ends with its record.
struct Failed
{
    const void* bitmap = nullptr;
    uint64_t retryAt = 0; // 0: the pixels cannot be used, never again; else there was no memory, try once more from then on
};
constexpr uint64_t kRetryMicros = 500000;
Failed g_failed[64]; // with 8, nine that fail pushed each other out and were all tried again in every picture
uint32_t g_failedNext = 0;
} // namespace

void BitmapSlotForget(uint16_t slot)
{
    if (slot < kSlots)
        g_owner[slot] = nullptr;
}

void ReleaseBitmapTexture(Renderer* r, void* bitmapRec)
{
    int16_t slot = -1;
    memcpy(&slot, static_cast<const uint8_t*>(bitmapRec) + bitmap::kOffSlot, 2);
    for (Failed& f : g_failed)
        if (f.bitmap == bitmapRec)
            f = Failed();
    if (BitmapHasTexture(bitmapRec))
        r->ReleaseTextureSlot(static_cast<uint32_t>(static_cast<uint16_t>(slot)));
}

void BitmapSlotAdopt(void* bitmapRec, uint16_t slot)
{
    if (!bitmapRec || slot >= kSlots)
        return;
    g_owner[slot] = bitmapRec;
    const int16_t s16 = static_cast<int16_t>(slot);
    memcpy(static_cast<uint8_t*>(bitmapRec) + bitmap::kOffSlot, &s16, 2);
}

bool BitmapHasTexture(const void* bitmapRec)
{
    int16_t slot = -1;
    memcpy(&slot, static_cast<const uint8_t*>(bitmapRec) + bitmap::kOffSlot, 2);
    return slot >= 0 && static_cast<uint32_t>(slot) < kSlots && g_owner[slot] == bitmapRec &&
           IsTextureSlotValid(static_cast<uint16_t>(slot));
}

void BitmapSlotForgetAll()
{
    memset(g_owner, 0, sizeof(g_owner));
    for (Failed& f : g_failed)
        f = Failed();
    g_failedNext = 0;
}

uint16_t SlotForBitmap(EngineBitmap* bitmap, float* lodBias)
{
    static_assert(sizeof(void*) == 4, "bitmap records hold 32-bit pointers");
    if (!bitmap)
        return kNoTextureSlot;
    const load_turn::Hold turn("new texture");
    perf::Count(perf::kCntBitmaps);
    uint8_t* rec = reinterpret_cast<uint8_t*>(bitmap);
    // Fast path: already created and still owned by this bitmap record.
    int16_t existing = -1;
    memcpy(&existing, rec + bitmap::kOffSlot, 2);
    if (BitmapHasTexture(rec))
    {
        if (lodBias)
        {
            float lb = 0.0f;
            memcpy(&lb, rec + bitmap::kOffLodBias, 4);
            *lodBias = bitmap::kD3dMipLodBias + lb;
        }
        return static_cast<uint16_t>(existing);
    }
    bitmap::BitmapView v;
    bitmap::ReadBitmapView(rec, &v);
    if (lodBias)
        *lodBias = bitmap::kD3dMipLodBias + v.lodBias;
    Failed* failed = nullptr;
    for (Failed& f : g_failed)
        if (f.bitmap == bitmap)
        {
            if (f.retryAt == 0 || sceKernelGetProcessTimeWide() < f.retryAt)
                return kNoTextureSlot;
            failed = &f;
        }

    const uint8_t* data = reinterpret_cast<const uint8_t*>(static_cast<uintptr_t>(v.dataAddr));
    bitmap::TexturePlan plan;
    const char* why = "";
    uint16_t slot = kNoTextureSlot;
    uint8_t* expanded = nullptr;
    const bool usable = bitmap::PlanTexture(v, data, v.dataSize > 0 ? (uint32_t)v.dataSize : 0, &plan, &why);
    if (usable)
    {
        const uint8_t* src = data ? data + plan.pixelOffset : nullptr;
        if (src && plan.expand24)
        {
            // T8: the record holds 3 bytes per texel, the texture 4 (X = 0), level by level.
            uint32_t total = 0;
            for (uint32_t l = 0; l < plan.desc.mipCount; ++l)
            {
                const uint32_t lw = (plan.desc.width >> l) ? (plan.desc.width >> l) : 1;
                const uint32_t lh = (plan.desc.height >> l) ? (plan.desc.height >> l) : 1;
                total += lw * lh * 4;
            }
            expanded = static_cast<uint8_t*>(malloc(total));
            if (expanded)
            {
                uint8_t* o = expanded;
                for (uint32_t l = 0; l < plan.desc.mipCount; ++l)
                {
                    const uint32_t lw = (plan.desc.width >> l) ? (plan.desc.width >> l) : 1;
                    const uint32_t lh = (plan.desc.height >> l) ? (plan.desc.height >> l) : 1;
                    bitmap::Expand24To32(src, lw * lh, o);
                    src += lw * lh * 3;
                    o += lw * lh * 4;
                }
                src = expanded;
            }
            else
                src = nullptr;
        }
        plan.desc.pixels = src;
        slot = CreateTextureSlot(plan.desc);
        if (!expanded || !KeepFillPixels(expanded))
            free(expanded);
    }
    else
    {
        FUELGX_LOG("bitmap %p (name hash 0x%08X): no texture: %s\n", (void*)bitmap, (unsigned)v.nameHash, why);
    }
    if (slot == kNoTextureSlot)
    {
        static uint32_t waiting = 0;
        if (usable && !failed && LogThis(++waiting))
            FUELGX_LOG("bitmap %p (name hash 0x%08X): %u x %u, no texture yet, tried again (%u of them so far)\n", (void*)bitmap,
                       (unsigned)v.nameHash, (unsigned)plan.desc.width, (unsigned)plan.desc.height, (unsigned)waiting);
        if (!failed)
            failed = &g_failed[g_failedNext++ % 64];
        failed->bitmap = bitmap;
        failed->retryAt = usable ? sceKernelGetProcessTimeWide() + kRetryMicros : 0;
        return kNoTextureSlot;
    }
    if (failed)
        *failed = Failed();
    g_owner[slot] = bitmap;
    const int16_t s16 = (int16_t)slot;
    memcpy(rec + bitmap::kOffSlot, &s16, 2);
    return slot;
}

} // namespace gxm
} // namespace fuelgx
