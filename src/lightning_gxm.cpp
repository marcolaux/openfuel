// Draws the bolts of lightning.cpp: one additive draw of sfx.vhl:vh_lightning and sfx.phl:ph_lightning (pass 23).
#include "fuelgx/lightning.h"

#ifdef __vita__

#include <cstring>

#include "vehicle_effects_gxm.h"

namespace fuelgx
{
namespace
{

constexpr uint32_t kLightningBmpHandle = 0x0F700140u;
constexpr uint32_t kLightningPass = 23u;
GxmLightning* g_pack = nullptr;

} // namespace

void* ResolveLightningBitmap(uint32_t handle) { return g_pack && handle == kLightningBmpHandle ? g_pack->bitmapRec : nullptr; }

bool BuildGxmLightning(Renderer* r, GxmLightning* out, const DpcBitmap& picture)
{
    if (!r || !out)
        return false;
    ReleaseGxmLightning(r, out);
    if (!ReadLightningShape(picture.pixels.data(), picture.pixels.size(), &out->shape))
        return false;
    out->indices = r->CreateIndexBuffer(kMaxLightningQuads * 6u, BufferPoolManaged | BufferWriteOnly);
    bool ok = out->indices && FillQuadIndices(out->indices, kMaxLightningQuads);
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        out->vertices[b] = r->CreateVertexBuffer(kMaxLightningQuads * 4u * sizeof(SpecialEffectsVertex),
                                                 BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        ok = ok && out->vertices[b];
        SetMesh(&out->mesh[b], out->vertices[b], out->indices, sizeof(SpecialEffectsVertex));
    }
    const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(picture.pixels.data())), gone = 0u;
    const int16_t noSlot = -1;
    std::memcpy(out->bitmapRec + bitmap::kOffNameHash, &picture.nameCrc, 4u);
    std::memcpy(out->bitmapRec + bitmap::kOffData, &data, 4u);
    std::memcpy(out->bitmapRec + bitmap::kOffSlot, &noSlot, 2u);
    std::memcpy(out->bitmapRec + 0x12u, picture.rawHeader28, sizeof(picture.rawHeader28));
    // Now, not in the picture of the first strike; the caller's pixels are not needed after it
    ok = ok && gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(out->bitmapRec), nullptr) != kNoTextureSlot;
    std::memcpy(out->bitmapRec + bitmap::kOffData, &gone, 4u);
    SetMaterialRecord(out->materialRec, kLightningBmpHandle, 0u);
    const uint32_t flags = bitmap::kMatFlagBlend | bitmap::kMatFlagClampV | 0x1000u; // additive
    std::memcpy(out->materialRec + bitmap::kMatOffFlags, &flags, 4u);
    g_pack = out;
    out->built = ok;
    if (!ok)
        ReleaseGxmLightning(r, out);
    return ok;
}

uint32_t DrawLightning(Renderer* r, GxmLightning* pack, const Lightning& l, float fog, const Vec3f& eye, const Vec3f& forward)
{
    if (!r || !pack || !pack->built)
        return 0u;
    bool alive = false;
    for (const LightningBolt& bolt : l.bolts)
        alive = alive || bolt.life > 0.0f;
    if (!alive)
        return 0u;
    const uint32_t b = gxm::FrameSet();
    void* const out = gxm::LockVertexBuffer(pack->vertices[b], 0u, 0u, 0u);
    if (!out)
        return 0u;
    const uint32_t quads = FillLightning(l, pack->shape, fog, eye, forward, static_cast<SpecialEffectsVertex*>(out));
    gxm::UnlockVertexBuffer(pack->vertices[b]);
    if (quads == 0u)
        return 0u;
    EngineMesh& mesh = pack->mesh[b];
    mesh.numVertices = quads * 4u;
    mesh.startIndex = 0u;
    mesh.primCount = quads * 2u;
    return EnqueueBlended(r, &mesh, pack->materialRec, 0u, 1u, 4000.0f, kLightningPass, false) ? quads : 0u;
}

void ReleaseGxmLightning(Renderer* r, GxmLightning* pack)
{
    if (!pack)
        return;
    if (g_pack == pack)
        g_pack = nullptr;
    if (r)
    {
        if (gxm::BitmapHasTexture(pack->bitmapRec))
        {
            int16_t slot = -1;
            std::memcpy(&slot, pack->bitmapRec + bitmap::kOffSlot, 2u);
            r->ReleaseTextureSlot(static_cast<uint32_t>(slot));
        }
        for (VertexBuffer* vertices : pack->vertices)
            if (vertices)
                r->DestroyVertexBuffer(vertices);
        if (pack->indices)
            r->DestroyIndexBuffer(pack->indices);
    }
    *pack = GxmLightning();
}

} // namespace fuelgx

#endif // __vita__
