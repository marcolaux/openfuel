// fuelgx/retail_decals.h
//
// Blended draws of the retail free-ride frame that are not terrain: RotShape_Z billboard sets (the mist cards over
// the lake, POI / camp glows), drawn with the retail technique scat_rotshape.vhl | scat_rotshape.phl.
//
// Evidence (D3D9 trace of the first camp): one draw per quad, D3DPT_TRIANGLESTRIP of 4 Vertex3D_Z, the quad itself in
// state block 18 (RSHAPE_PIVOT, RSHAPE_UPLEFT.xyz + node world scale in .w, RSHAPE_DWRIGHT), WORLD_MAT = the node's
// world matrix. RotShape_Z billboardType 0 is the upright card (vh_normal, shader id 0x0B), 1 the camera facing quad
// (vh_front, shader id 0x0C). Blend mode and address modes come from the Material_Z flags (mist 0x1320: SRCALPHA/ONE,
// clamp; flares 0x1020).
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <vector>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/formats.h"

namespace fuelgx
{

struct WorldRotShape;
class Renderer;

constexpr uint16_t kShaderRotShapeNormal = 0x0Bu;
constexpr uint16_t kShaderRotShapeFront = 0x0Cu;
constexpr uint32_t kRotShapeVertexStride = 40u; // Vertex3D_Z: FLOAT4 position, FLOAT4 color, FLOAT2 uv
constexpr uint32_t kStateSlotRotShape = 18u;    // RotShapeConstant_Z, c125..c127

// The 4 vertices of billboard `quad` in the retail strip order: position.xy selects the corner
// (x: 1 = RSHAPE_UPLEFT / 0 = RSHAPE_DWRIGHT, same for y), uv = the archive's 4 uvs of that billboard.
// False when the archive arrays do not cover `quad`.
bool BuildRotShapeQuadVertices(const WorldRotShape& rs, size_t quad, float out[4][10]);

// Quads of a RotShape_Z mist/billboard set to draw for `mistoff` (0 = all, 1 = 1 per set, >= 2 = none).
constexpr uint32_t RotShapeQuadLimit(uint32_t quadCount, int mistOff)
{
    if (mistOff >= 2 || quadCount == 0u)
        return 0u;
    if (mistOff == 1)
        return 1u;
    return quadCount;
}

#ifdef __vita__

struct RetailRotShapeQuad
{
    float constants[3][4] = {}; // c125..c127, .w of c126 is filled per instance with the node scale
    const EngineMaterial* material = nullptr;
    EngineMesh mesh = {};
};

struct RetailRotShapeSet
{
    VertexBuffer* vb = nullptr;
    IndexBuffer* ib = nullptr;
    std::vector<RetailRotShapeQuad> quads;
    Vec3f localCenter = {0.0f, 0.0f, 0.0f};
    float localRadius = 0.0f;
    float fadeDistance = 0.0f; // RotShape_Z header
    float nearFade = 0.0f;     // WorldRotShape::nearFade
};

// `materials[i]` is the uploaded material of `rs.materialLinkIds[i]` (nullptr: quads using it are dropped).
bool BuildRetailRotShapeSet(Renderer* r, const WorldRotShape& rs, const std::vector<const EngineMaterial*>& materials,
                            RetailRotShapeSet* out);
void DestroyRetailRotShapeSet(Renderer* r, RetailRotShapeSet* set);

// Queues the quads of one node (blended, depth tested, no depth write, after water). The caller has not set the object
// matrix; the queue item's state is left modified (the callers restore it). Returns the number of quads
// queued whose own constants reach the shader.
uint32_t EnqueueRetailRotShape(Renderer* r, const RetailRotShapeSet& set, const Mat4& worldMatrix, float worldScale,
                               float fade, float depthKey, float nearestDepth);

#endif // __vita__

} // namespace fuelgx
