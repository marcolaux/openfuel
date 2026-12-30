// The darkening of the ground under the player's car, see car_occlusion.h.
#include "fuelgx/car_occlusion.h"

#include <math.h>
#include <string.h>

#ifdef __vita__
#include "fuelgx/gxm_targets.h"
#include "gxm_internal.h"
#endif

namespace fuelgx
{

CarOcclusionBox MakeCarOcclusionBox(const Mat4& chassisWorld, const Vec3f& half)
{
    CarOcclusionBox box;
    box.half = half;
    const float* m = chassisWorld.m;
    const float size[3] = {half.x, half.y, half.z};
    for (int k = 0; k < 3; ++k)
    {
        const float* axis = m + 4 * k;
        for (int c = 0; c < 3; ++c)
            box.rows[k][c] = axis[c] / size[k];
        box.rows[k][3] = -(axis[0] * m[12] + axis[1] * m[13] + axis[2] * m[14]) / size[k];
    }
    return box;
}

bool CarOcclusionBox::Touches(const Vec3f& boundsMin, const Vec3f& boundsMax) const
{
    if (half.x <= 0.0f)
        return false;
    const float center[3] = {0.5f * (boundsMin.x + boundsMax.x), 0.5f * (boundsMin.y + boundsMax.y),
                             0.5f * (boundsMin.z + boundsMax.z)};
    const float extent[3] = {boundsMax.x - center[0], boundsMax.y - center[1], boundsMax.z - center[2]};
    for (const auto& row : rows)
    {
        float at = row[3], reach = 1.0f;
        for (int c = 0; c < 3; ++c)
        {
            at += row[c] * center[c];
            reach += fabsf(row[c]) * extent[c];
        }
        if (fabsf(at) > reach)
            return false;
    }
    return true;
}

#ifdef __vita__
namespace
{
constexpr uint32_t kLightBlock = 23u;        // OmniConstant of light 0
constexpr uint32_t kWorldToLocalBytes = 0x90u;
constexpr int kLightTexture = 10;            // sProjSpotMap0

CarOcclusionBox g_box;
uint32_t g_bitmap = 0u;
} // namespace

void SetCarOcclusion(const CarOcclusionBox& box, uint32_t bitmap)
{
    g_box = box;
    g_bitmap = bitmap;
    if (bitmap == 0u)
        g_box.half = {0.0f, 0.0f, 0.0f};
}

bool CarOcclusionTouches(const Vec3f& boundsMin, const Vec3f& boundsMax)
{
    return g_box.Touches(boundsMin, boundsMax);
}

void UseCarOcclusion(Renderer* r, bool on)
{
    if (!on)
    {
        r->SetLights(nullptr);
        return;
    }
    r->ReleaseOverlappingStateBlocks(kLightBlock);
    uint8_t* light = static_cast<uint8_t*>(r->AcquireStateBlock(kLightBlock));
    const void* bitmap = gxm::ResolveEngineHandle(g_bitmap); // the queue item keeps the record's address, not the handle
    if (!light || !bitmap)
        return;
    const float lastRow[4] = {0.0f, 0.0f, 0.0f, 1.0f};
    memcpy(light + kWorldToLocalBytes, g_box.rows, sizeof(g_box.rows));
    memcpy(light + kWorldToLocalBytes + sizeof(g_box.rows), lastRow, sizeof(lastRow));
    // One light selects the techniques of kind 3, the ones with bOmni.
    QueueItem& cur = CurrentQueueItem();
    cur.setLightCount(1u);
    cur.setSpecialBitmap(kLightTexture, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bitmap)));
}
#endif

} // namespace fuelgx
