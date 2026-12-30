// retail_decals.cpp - see fuelgx/retail_decals.h.
#include "fuelgx/retail_decals.h"
#include "fuelgx/retail_light.h"

#include <math.h>
#include <string.h>

#include "fuelgx/world_scene.h"
#ifdef __vita__
#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/layout.h"
#include "fuelgx/tunable.h"
#endif

namespace fuelgx
{

bool BuildRotShapeQuadVertices(const WorldRotShape& rs, size_t quad, float out[4][10])
{
    if (quad >= rs.localPositions.size() || quad * 2u + 1u >= rs.sizeParams.size() || quad * 4u + 3u >= rs.uvs.size())
        return false;
    // Retail vertex k: corner selector and the index of the archive uv it carries (mesh of the captured draw).
    static const float kCorner[4][2] = {{1.0f, 1.0f}, {0.0f, 1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}};
    static const size_t kUvIndex[4] = {1u, 0u, 2u, 3u};
    for (size_t v = 0u; v < 4u; ++v)
    {
        const Vec2f uv = rs.uvs[quad * 4u + kUvIndex[v]];
        const float vertex[10] = {kCorner[v][0], kCorner[v][1], 0.0f, 0.0f, // position
                                  0.0f, 0.0f, 0.0f, 0.0f,                   // colour (unused by the shader)
                                  uv.x, uv.y};
        memcpy(out[v], vertex, sizeof(vertex));
    }
    return true;
}

#ifdef __vita__

static_assert(sizeof(float[10]) == kRotShapeVertexStride, "Vertex3D_Z stride");

namespace
{
tune::Tunable gMistOff("mistoff", 0); // 0 = retail RotShape mist/effect cards, 1 = 1 card per set, 2 = off
// 1: all cards, with the program without the alpha-test discard and without the shadow lookup (Performance).
tune::Tunable gMistFull("mistfull", 0);
// Percent of the opacity of the upright mist cards (not of the flares); 0 or 100 = as in the archive.
tune::Tunable gMistGain("mistgain", 0);
} // namespace

bool BuildRetailRotShapeSet(Renderer* r, const WorldRotShape& rs, const std::vector<const EngineMaterial*>& materials,
                            RetailRotShapeSet* out)
{
    if (!r || !out || rs.localPositions.empty() || rs.localPositions.size() > 4096u)
        return false;

    std::vector<float> vertices;
    std::vector<uint16_t> indices;
    RetailRotShapeSet set;
    Vec3f lo = rs.localPositions[0];
    Vec3f hi = lo;
    float extent = 0.0f;

    for (size_t q = 0u; q < rs.localPositions.size(); ++q)
    {
        const uint32_t matIndex = (q < rs.materialIndices.size()) ? rs.materialIndices[q] : 0u;
        const EngineMaterial* material = (matIndex < materials.size()) ? materials[matIndex] : nullptr;
        float v[4][10];
        if (!material || !BuildRotShapeQuadVertices(rs, q, v))
            continue;

        RetailRotShapeQuad quad;
        const Vec3f p = rs.localPositions[q];
        const Vec3f upLeft = rs.sizeParams[q * 2u + 0u];
        const Vec3f downRight = rs.sizeParams[q * 2u + 1u];
        const float constants[3][4] = {{p.x, p.y, p.z, 1.0f},
                                       {upLeft.x, upLeft.y, upLeft.z, 1.0f},
                                       {downRight.x, downRight.y, downRight.z, 0.0f}};
        memcpy(quad.constants, constants, sizeof(constants));
        quad.material = material;

        const uint16_t base = static_cast<uint16_t>(set.quads.size() * 4u);
        vertices.insert(vertices.end(), &v[0][0], &v[0][0] + 40);
        const uint16_t tri[6] = {base, static_cast<uint16_t>(base + 1u), static_cast<uint16_t>(base + 2u),
                                 static_cast<uint16_t>(base + 2u), static_cast<uint16_t>(base + 1u),
                                 static_cast<uint16_t>(base + 3u)};
        indices.insert(indices.end(), tri, tri + 6);
        set.quads.push_back(quad);

        lo = {fminf(lo.x, p.x), fminf(lo.y, p.y), fminf(lo.z, p.z)};
        hi = {fmaxf(hi.x, p.x), fmaxf(hi.y, p.y), fmaxf(hi.z, p.z)};
        const float ex = fmaxf(fabsf(upLeft.x), fabsf(downRight.x));
        const float ey = fmaxf(fabsf(upLeft.y), fabsf(downRight.y));
        extent = fmaxf(extent, sqrtf(ex * ex + ey * ey));
    }
    if (set.quads.empty())
        return false;

    const uint32_t vbBytes = static_cast<uint32_t>(vertices.size() * sizeof(float));
    const uint32_t ibBytes = static_cast<uint32_t>(indices.size() * sizeof(uint16_t));
    set.vb = r->CreateVertexBuffer(vbBytes, BufferPoolManaged | BufferWriteOnly);
    set.ib = r->CreateIndexBuffer(static_cast<uint32_t>(indices.size()), BufferPoolManaged | BufferWriteOnly);
    void* vdst = set.vb ? gxm::LockVertexBuffer(set.vb, 0u, 0u, 0u) : nullptr;
    void* idst = set.ib ? gxm::LockIndexBuffer(set.ib, 0u, 0u, 0u) : nullptr;
    if (vdst)
        memcpy(vdst, vertices.data(), vbBytes);
    if (idst)
        memcpy(idst, indices.data(), ibBytes);
    if (vdst)
        gxm::UnlockVertexBuffer(set.vb);
    if (idst)
        gxm::UnlockIndexBuffer(set.ib);
    if (!vdst || !idst)
    {
        DestroyRetailRotShapeSet(r, &set);
        return false;
    }

    for (size_t q = 0u; q < set.quads.size(); ++q)
    {
        EngineMesh& m = set.quads[q].mesh;
        m.stream0 = set.vb;
        m.indices = set.ib;
        m.primType = PrimitiveTriangleList;
        m.shaderId = (rs.billboardType == 0u) ? kShaderRotShapeNormal : kShaderRotShapeFront;
        m.minVertexIndex = static_cast<uint16_t>(q * 4u);
        m.numVertices = 4u;
        m.startIndex = static_cast<uint32_t>(q * 6u);
        m.primCount = 2u;
        m.stride = static_cast<uint16_t>(kRotShapeVertexStride);
    }
    set.localCenter = {0.5f * (lo.x + hi.x), 0.5f * (lo.y + hi.y), 0.5f * (lo.z + hi.z)};
    const float dx = 0.5f * (hi.x - lo.x), dy = 0.5f * (hi.y - lo.y), dz = 0.5f * (hi.z - lo.z);
    set.localRadius = sqrtf(dx * dx + dy * dy + dz * dz) + extent;
    set.fadeDistance = rs.header.fadeDistance;
    set.nearFade = rs.nearFade;
    *out = static_cast<RetailRotShapeSet&&>(set);
    return true;
}

void DestroyRetailRotShapeSet(Renderer* r, RetailRotShapeSet* set)
{
    if (!set)
        return;
    if (r && set->vb)
        r->DestroyVertexBuffer(set->vb);
    if (r && set->ib)
        r->DestroyIndexBuffer(set->ib);
    *set = RetailRotShapeSet();
}

uint32_t EnqueueRetailRotShape(Renderer* r, const RetailRotShapeSet& set, const Mat4& worldMatrix, float worldScale,
                               float fade, float depthKey, float nearestDepth)
{
    const bool full = gMistFull.get() > 0 && gMistOff.get() < 2;
    const uint32_t limit = RotShapeQuadLimit(static_cast<uint32_t>(set.quads.size()), full ? 0 : gMistOff.get());
    if (!r || limit == 0u)
        return 0u;
    r->SetObjectMatrix(worldMatrix);

    QueueItem& cur = CurrentQueueItem();
    cur.setKind(1u);
    // 7: bShadowMap technique, falls back to 6 while no shadow map is bound.
    cur.setVariant(full || nearestDepth > ShadowPlainDepth() ? 6u : 7u);
    cur.setSort(2u, 0u, 0u);
    cur.setDepthKey(depthKey);
    cur.setFeatureMaskOr(0u);
    cur.setFeatureMaskAnd(0xFFFFu);
    // A pixel of no alpha adds nothing to these, so the discard of the alpha test only costs time on the SGX.
    cur.setRenderFlags(static_cast<uint16_t>(flag::kDepthTest | flag::kColorRGB | flag::kColorAlpha | flag::kBlend |
                                             (full ? flag::kAlphaTestOff : 0u)));

    uint32_t queued = 0u;
    for (size_t q = 0u; q < limit; ++q)
    {
        const RetailRotShapeQuad& quad = set.quads[q];
        // A streamed texture that has not arrived yet would draw as an additive white rectangle.
        uint32_t texture = 0u;
        memcpy(&texture, reinterpret_cast<const uint8_t*>(quad.material) + bitmap::kMatOffTextureHandle0, 4u);
        // The bone palette of a skinned draw before this one covers the same registers and would win.
        r->ReleaseOverlappingStateBlocks(kStateSlotRotShape);
        uint8_t* block = static_cast<uint8_t*>(r->AcquireStateBlock(kStateSlotRotShape));
        if (texture == 0u || !block)
            continue;
        float constants[3][4];
        memcpy(constants, quad.constants, sizeof(constants));
        constants[1][3] = worldScale;
        memcpy(block + 0x10, constants, sizeof(constants));
        r->SetMaterial(quad.material);
        // Fade band of the retail draw distance: scales the material opacity (slot 13 +0x4C) of this draw only.
        // The card program does not read that: its alpha is the texture's times gGouraudDefault.w (slot 14 +0x1C), so
        // with mistfull the fade and mistgain go there.
        const float gain = gMistGain.get() > 0 && quad.mesh.shaderId == kShaderRotShapeNormal
                               ? 0.01f * static_cast<float>(gMistGain.get())
                               : 1.0f;
        const uint32_t slot = full ? 14u : 13u, offset = full ? 0x1Cu : 0x4Cu;
        const float strength = fade * (full ? gain : 1.0f);
        uint8_t* fadedMat =
            (strength < 0.999f || strength > 1.001f) ? static_cast<uint8_t*>(r->AcquireStateBlock(slot)) : nullptr;
        float opacity = 1.0f;
        if (fadedMat)
        {
            memcpy(&opacity, fadedMat + offset, 4u);
            const float fadedOpacity = opacity * strength;
            memcpy(fadedMat + offset, &fadedOpacity, 4u);
        }
        if (r->EnqueueDrawItem(&quad.mesh, 0u) >= 0)
        {
            uint64_t validSlots = 0u;
            for (int s = 0; s < kStateSlotCount; ++s)
                validSlots |= static_cast<uint64_t>(cur.stateBlockPtr(s) != 0u) << s;
            queued += SlotReachesShader(static_cast<int>(kStateSlotRotShape), validSlots) ? 1u : 0u;
        }
        if (fadedMat)
        {
            fadedMat = static_cast<uint8_t*>(r->AcquireStateBlock(slot));
            if (fadedMat)
                memcpy(fadedMat + offset, &opacity, 4u);
        }
    }
    return queued;
}

#endif // __vita__

} // namespace fuelgx
