#pragma once
// src/vehicle_effects_gxm.h: shared by vehicle_effects_gxm.cpp and screen_effects_gxm.cpp
#include <cstring>

#include "bitmap_adapt.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/vehicle_effects.h"
#include "gxm_internal.h"

namespace fuelgx
{

inline Mat4 Identity()
{
    Mat4 m = {};
    m.m[0] = m.m[5] = m.m[10] = m.m[15] = 1.0f;
    return m;
}

inline void SetBitmap(EffectBitmap* out, const DpcBitmap* source)
{
    const int16_t none = -1;
    std::memcpy(out->record + bitmap::kOffSlot, &none, 2u);
    if (!source || source->pixels.empty())
        return;
    out->pixels = source->pixels;
    const uint32_t address = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(out->pixels.data()));
    std::memcpy(out->record + bitmap::kOffNameHash, &source->nameCrc, 4u);
    std::memcpy(out->record + bitmap::kOffData, &address, 4u);
    std::memcpy(out->record + 0x12u, source->rawHeader28, sizeof(source->rawHeader28));
}

inline void ReleaseBitmap(Renderer* r, EffectBitmap* b)
{
    int16_t slot = -1;
    std::memcpy(&slot, b->record + bitmap::kOffSlot, 2u);
    if (slot >= 0)
        r->ReleaseTextureSlot(static_cast<uint32_t>(static_cast<uint16_t>(slot)));
}

inline void SetMaterialRecord(uint8_t rec[0xC4], uint32_t diffuse, uint32_t normal, bool adds = false)
{
    std::memset(rec, 0, 0xC4u);
    const float white[3] = {1.0f, 1.0f, 1.0f}, one = 1.0f;
    const uint16_t technique = 1u;
    const uint32_t flags = bitmap::kMatFlagBlend | (adds ? 0x1000u : 0u); // BlendMode::SrcAlphaOne
    std::memcpy(rec + 0x0Cu, white, sizeof(white));
    std::memcpy(rec + 0x18u, &one, 4u);
    std::memcpy(rec + 0x2Cu, &one, 4u);
    std::memcpy(rec + 0x40u, &one, 4u);
    std::memcpy(rec + 0x44u, &technique, 2u);
    std::memcpy(rec + bitmap::kMatOffFlags, &flags, 4u);
    std::memcpy(rec + bitmap::kMatOffTextureHandle0, &diffuse, 4u);
    if (normal != 0u)
        std::memcpy(rec + bitmap::kMatOffTextureHandle0 + 12u, &normal, 4u);
}

constexpr uint16_t kShaderSpecialEffects = 0x0Fu; // the mesh format of all of them
constexpr uint8_t kSparkSortC = 2u;     // with sort A 2 and B 0: sparks, whose opacity counts before the tone curve
constexpr uint32_t kTrailPass = 27u;     // wheel tracks and the dark patches under the vehicles
constexpr uint8_t kFlatTrailSortC = 1u; // with sort A 2 and B 40: wheel tracks to be lit as flat ground

inline void SetMesh(EngineMesh* m, VertexBuffer* vertices, IndexBuffer* indices, size_t stride)
{
    *m = EngineMesh();
    m->stream0 = vertices;
    m->indices = indices;
    m->primType = PrimitiveTriangleList;
    m->shaderId = kShaderSpecialEffects;
    m->stride = static_cast<uint16_t>(stride);
}

// Blended over the finished scene, lit by the sun, the sky and the shadow map
inline bool EnqueueBlended(Renderer* r, const EngineMesh* mesh, const uint8_t* material, uint8_t sortB, uint8_t sortC,
                    float depth, uint32_t pass, bool receiveShadows)
{
    r->SetObjectMatrix(Identity());
    r->SetMaterial(reinterpret_cast<const EngineMaterial*>(material));
    QueueItem& q = CurrentQueueItem();
    const uint8_t kind = q.kind(), sortA0 = q.sortA(), sortB0 = q.sortB(), sortC0 = q.sortC(), variant = q.variant();
    const uint16_t flags = q.renderFlags(), maskOr = q.featureMaskOr(), maskAnd = q.featureMaskAnd();
    const float depth0 = q.depthKey();
    const uint32_t target = q.targetDescriptor();
    q.setKind(1u);
    q.setVariant((receiveShadows && gameshader::IsShadowMapEnabled()) ? 7u : 6u);
    q.setSort(2u, sortB, sortC);
    q.setFeatureMaskOr(1u);
    q.setFeatureMaskAnd(1u);
    q.setDepthKey(depth);
    q.setTargetDescriptor(0u);
    q.setRenderFlags(static_cast<uint16_t>(flag::kColorRGB | flag::kColorAlpha | flag::kDepthTest | flag::kBlend |
                                           flag::kAlphaTestOff));
    const bool drawn = r->EnqueueDrawItem(mesh, pass) >= 0;
    q.setKind(kind);
    q.setSort(sortA0, sortB0, sortC0);
    q.setVariant(variant);
    q.setRenderFlags(flags);
    q.setFeatureMaskOr(maskOr);
    q.setFeatureMaskAnd(maskAnd);
    q.setDepthKey(depth0);
    q.setTargetDescriptor(target);
    return drawn;
}

// Corners of each quad: (-, -), (-, +), (+, -), (+, +)
inline bool FillQuadIndices(IndexBuffer* buffer, uint32_t quads)
{
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(buffer, 0u, 0u, 0u));
    if (!out)
        return false;
    for (uint32_t q = 0u; q < quads; ++q)
    {
        static constexpr uint32_t kQuad[6] = {0u, 1u, 2u, 2u, 1u, 3u};
        for (uint32_t k = 0u; k < 6u; ++k)
            *out++ = static_cast<uint16_t>(q * 4u + kQuad[k]);
    }
    gxm::UnlockIndexBuffer(buffer);
    return true;
}

// The same for quads of 8 vertices that go around clockwise: 6 triangles each.
inline bool FillOctagonIndices(IndexBuffer* buffer, uint32_t octagons)
{
    uint16_t* out = static_cast<uint16_t*>(gxm::LockIndexBuffer(buffer, 0u, 0u, 0u));
    if (!out)
        return false;
    for (uint32_t q = 0u; q < octagons; ++q)
    {
        for (uint32_t k = 1u; k < 7u; ++k)
        {
            *out++ = static_cast<uint16_t>(q * 8u);
            *out++ = static_cast<uint16_t>(q * 8u + k);
            *out++ = static_cast<uint16_t>(q * 8u + k + 1u);
        }
    }
    gxm::UnlockIndexBuffer(buffer);
    return true;
}

} // namespace fuelgx
