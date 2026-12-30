// Draws the tornado of tornado.cpp: tornado.vhl/.phl passes 35 (funnel), 38 (discs of cloud) and 37 (dust at the foot).
#include "fuelgx/tornado.h"

#ifdef __vita__

#include <algorithm>
#include <cmath>
#include <cstring>

#include "vehicle_effects_gxm.h"

namespace fuelgx
{
namespace
{

constexpr uint32_t kTornadoBmpHandle = 0x0F700141u; // five from here on
constexpr uint32_t kFunnelPass = 35u, kSmokePass = 37u, kDiscPass = 38u;
constexpr float kCloudDepth = 20000.0f; // behind everything else that is blended
GxmTornado* g_pack = nullptr;

template <class T, class Fill>
bool FillVertices(VertexBuffer* buffer, Fill fill)
{
    void* const out = buffer ? gxm::LockVertexBuffer(buffer, 0u, 0u, 0u) : nullptr;
    if (!out)
        return false;
    fill(static_cast<T*>(out));
    gxm::UnlockVertexBuffer(buffer);
    return true;
}

template <class Fill>
IndexBuffer* MakeIndices(Renderer* r, uint32_t count, Fill fill)
{
    IndexBuffer* const buffer = r->CreateIndexBuffer(count, BufferPoolManaged | BufferWriteOnly);
    void* const out = buffer ? gxm::LockIndexBuffer(buffer, 0u, 0u, 0u) : nullptr;
    if (out)
    {
        fill(static_cast<uint16_t*>(out));
        gxm::UnlockIndexBuffer(buffer);
    }
    return buffer;
}

void Block(uint8_t* block, uint32_t offset, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    std::memcpy(block + offset, v, sizeof(v));
}

} // namespace

void* ResolveTornadoBitmap(uint32_t handle)
{
    return g_pack && handle >= kTornadoBmpHandle && handle < kTornadoBmpHandle + kTornadoBitmaps
               ? g_pack->bitmapRec[handle - kTornadoBmpHandle] : nullptr;
}

bool BuildGxmTornado(Renderer* r, GxmTornado* out, const DpcBitmap bitmaps[kTornadoBitmaps])
{
    if (!r || !out)
        return false;
    ReleaseGxmTornado(r, out);
    for (uint32_t i = 0u; i < kTornadoBitmaps; ++i)
        if (bitmaps[i].pixels.empty())
            return false;
    bool ok = true;
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        out->funnel[b] = r->CreateVertexBuffer(tornado::kFunnelVertices * sizeof(tornado::Vertex),
                                               BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        out->smoke[b] = r->CreateVertexBuffer(tornado::kMaxSmoke * tornado::kSmokeVertices * sizeof(tornado::SmokeVertex),
                                              BufferPoolManaged | BufferDynamic | BufferWriteOnly);
        ok = ok && out->funnel[b] && out->smoke[b];
    }
    out->discs = r->CreateVertexBuffer(tornado::kDiscs * tornado::kDiscVertices * sizeof(tornado::Vertex),
                                       BufferPoolManaged | BufferWriteOnly);
    ok = FillVertices<tornado::Vertex>(out->discs, [](tornado::Vertex* v) {
        for (uint32_t d = 0u; d < tornado::kDiscs; ++d)
            tornado::BuildDisc(tornado::kDiscHalfSize[d], tornado::kDiscAlpha[d], v + d * tornado::kDiscVertices);
    }) && ok;
    out->funnelIndices = MakeIndices(r, tornado::kFunnelIndices, tornado::BuildFunnelIndices);
    out->discIndices = MakeIndices(r, tornado::kDiscIndices, tornado::BuildDiscIndices);
    out->smokeIndices = MakeIndices(r, tornado::kMaxSmoke * tornado::kSmokeIndices, tornado::BuildSmokeIndices);
    ok = ok && out->funnelIndices && out->discIndices && out->smokeIndices;
    for (uint32_t b = 0u; b < kFrameSets; ++b)
    {
        SetMesh(&out->funnelMesh[b], out->funnel[b], out->funnelIndices, sizeof(tornado::Vertex));
        out->funnelMesh[b].numVertices = tornado::kFunnelVertices;
        out->funnelMesh[b].primCount = tornado::kFunnelIndices / 3u;
        SetMesh(&out->smokeMesh[b], out->smoke[b], out->smokeIndices, sizeof(tornado::SmokeVertex));
    }
    for (uint32_t d = 0u; d < tornado::kDiscs; ++d)
    {
        SetMesh(&out->discMesh[d], out->discs, out->discIndices, sizeof(tornado::Vertex));
        out->discMesh[d].baseVertexIndex = static_cast<int32_t>(d * tornado::kDiscVertices);
        out->discMesh[d].numVertices = tornado::kDiscVertices;
        out->discMesh[d].primCount = tornado::kDiscIndices / 3u;
    }
    for (uint32_t i = 0u; i < kTornadoBitmaps; ++i)
    {
        uint8_t* const rec = out->bitmapRec[i];
        const uint32_t data = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bitmaps[i].pixels.data())), gone = 0u;
        const int16_t noSlot = -1;
        std::memcpy(rec + bitmap::kOffNameHash, &bitmaps[i].nameCrc, 4u);
        std::memcpy(rec + bitmap::kOffData, &data, 4u);
        std::memcpy(rec + bitmap::kOffSlot, &noSlot, 2u);
        std::memcpy(rec + 0x12u, bitmaps[i].rawHeader28, sizeof(bitmaps[i].rawHeader28));
        // Now, not at the first draw; the caller's pixels are not needed after it
        ok = gxm::SlotForBitmap(reinterpret_cast<EngineBitmap*>(rec), nullptr) != kNoTextureSlot && ok;
        std::memcpy(rec + bitmap::kOffData, &gone, 4u);
    }
    SetMaterialRecord(out->materialRec[0], kTornadoBmpHandle, kTornadoBmpHandle + 1u);
    SetMaterialRecord(out->materialRec[1], kTornadoBmpHandle + 2u, kTornadoBmpHandle + 3u);
    SetMaterialRecord(out->materialRec[2], kTornadoBmpHandle + 4u, 0u);
    for (uint32_t m = 1u; m < 3u; ++m)
    {
        const uint32_t flags = bitmap::kMatFlagBlend | bitmap::kMatFlagClampU | bitmap::kMatFlagClampV;
        std::memcpy(out->materialRec[m] + bitmap::kMatOffFlags, &flags, 4u);
    }
    g_pack = out;
    out->built = ok;
    if (!ok)
        ReleaseGxmTornado(r, out);
    return ok;
}

uint32_t DrawTornado(Renderer* r, GxmTornado* pack, const tornado::State& t, const Vec3f& eye, uint32_t discs, uint32_t smokeQuads,
                     float edge)
{
    if (!r || !pack || !pack->built || t.seed == 0u || tornado::Alpha(t) <= 0.0f)
        return 0u;
    const float x = t.foot.x - eye.x, z = t.foot.z - eye.z, distance = std::hypot(x, z);
    if (distance > tornado::kDrawRange)
        return 0u;
    const uint32_t b = gxm::FrameSet();
    smokeQuads = std::min(smokeQuads, tornado::kMaxSmoke);

    QueueItem& cur = CurrentQueueItem();
    const QueueItem saved = cur;
    cur.setKind(1u);
    cur.setVariant(1u);
    cur.setFeatureMaskOr(1u);
    cur.setFeatureMaskAnd(1u);
    cur.setTargetDescriptor(0u);
    constexpr uint16_t kFlags = static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kDepthTest | flag::kBlend |
                                                      flag::kAlphaTestOff);
    if (uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(9u)))
    {
        constexpr float kScroll = 0.03f; // Param 5254
        Block(block, 0x10u, 1.0f, -std::fmod(2.0f * kScroll * t.time, 1.0f), std::fmod(kScroll * t.time, 1.0f), 0.0f);
        Block(block, 0x80u, eye.x, eye.y, eye.z, 1.0f);
    }
    uint32_t draws = 0u;
    cur.setRenderFlags(kFlags);
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->materialRec[1]));
    for (uint32_t d = 0u; d < std::min(discs, tornado::kDiscs); ++d)
    {
        const tornado::DiscPlace place = tornado::DiscAt(t, d);
        const float c = std::cos(place.yaw), s = std::sin(place.yaw);
        Mat4 world = Identity();
        world.m[0] = c;
        world.m[2] = -s;
        world.m[8] = s;
        world.m[10] = c;
        world.m[12] = place.middle.x;
        world.m[13] = place.middle.y;
        world.m[14] = place.middle.z;
        r->SetObjectMatrix(world);
        cur.setSort(2u, 0u, 0u);
        cur.setDepthKey(kCloudDepth - static_cast<float>(d));
        draws += r->EnqueueDrawItem(&pack->discMesh[d], kDiscPass) >= 0 ? 1u : 0u;
    }
    Mat4 world = Identity();
    world.m[12] = t.foot.x;
    world.m[13] = t.foot.y;
    world.m[14] = t.foot.z;
    r->SetObjectMatrix(world);
    if (FillVertices<tornado::Vertex>(pack->funnel[b], [&](tornado::Vertex* v) { tornado::BuildFunnel(t, edge, v); }))
    {
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->materialRec[0]));
        cur.setRenderFlags(static_cast<uint16_t>(kFlags | flag::kCullCCW)); // only the side towards the camera
        cur.setSort(2u, 0u, 0u);
        cur.setDepthKey(distance);
        draws += r->EnqueueDrawItem(&pack->funnelMesh[b], kFunnelPass) >= 0 ? 1u : 0u;
    }
    if (smokeQuads != 0u && FillVertices<tornado::SmokeVertex>(
                                pack->smoke[b], [&](tornado::SmokeVertex* v) { tornado::BuildSmoke(t, smokeQuads, eye, edge, v); }))
    {
        EngineMesh& mesh = pack->smokeMesh[b];
        mesh.numVertices = smokeQuads * tornado::kSmokeVertices;
        mesh.primCount = smokeQuads * tornado::kSmokeIndices / 3u;
        r->SetMaterial(reinterpret_cast<const EngineMaterial*>(pack->materialRec[2]));
        cur.setRenderFlags(kFlags);
        cur.setDepthKey(distance - 1.0f);
        draws += r->EnqueueDrawItem(&mesh, kSmokePass) >= 0 ? 1u : 0u;
    }
    cur = saved;
    return draws;
}

void ReleaseGxmTornado(Renderer* r, GxmTornado* pack)
{
    if (!pack)
        return;
    if (g_pack == pack)
        g_pack = nullptr;
    if (r)
    {
        for (uint8_t* rec : pack->bitmapRec)
            if (gxm::BitmapHasTexture(rec))
            {
                int16_t slot = -1;
                std::memcpy(&slot, rec + bitmap::kOffSlot, 2u);
                r->ReleaseTextureSlot(static_cast<uint32_t>(slot));
            }
        for (uint32_t b = 0u; b < kFrameSets; ++b)
            for (VertexBuffer* vertices : {pack->funnel[b], pack->smoke[b]})
                if (vertices)
                    r->DestroyVertexBuffer(vertices);
        if (pack->discs)
            r->DestroyVertexBuffer(pack->discs);
        for (IndexBuffer* indices : {pack->funnelIndices, pack->discIndices, pack->smokeIndices})
            if (indices)
                r->DestroyIndexBuffer(indices);
    }
    *pack = GxmTornado();
}

} // namespace fuelgx

#endif // __vita__
