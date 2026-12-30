// The name table of the translated game shaders and the vertex declarations of the original (docs/SHADERS.md section 12).
//
// 1. Uniform and sampler names: every uniform and sampler a translated pixel program declares (the compiler names struct
//    members separately: "gMaterial.Diffuse") mapped to the dense fragment block that UploadUniformsForDraw fills from the
//    state blocks (layout.h kFragmentFields in table order) and to the pass-binder texture inputs (0x00855300). Vertex
//    programs declare one uniform, the register array "c", which the upload already handles. Disassembly of 0x00875DB0
//    (PShaderDecl_Z::ShaderDecl_Z_vftable_2 in libfuel.obj) established every HLSL constant and sampler record offset.
// 2. The 32 vertex declarations: element arrays read from the data section of libfuel.obj (FUELDecompilation), in the order
//    of shaderlib/decls.tsv (the order of the technique table's declaration index).
#include <string.h>

#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/layout.h"
#include "gxm_internal.h"
#include "uniform_layout.h"

namespace fuelgx
{
namespace
{

// ---------------------------------------------------------------------------------------------------------
// Dense block positions
// ---------------------------------------------------------------------------------------------------------
constexpr int FieldByOffset(uint16_t recordOffset)
{
    for (int i = 0; i < kFragmentFieldCount; ++i)
        if (kFragmentFields[i].recordOffset == recordOffset) return i;
    return -1;
}
// First vec4 of record field `rec` plus `el` vec4.
constexpr int16_t D(uint16_t rec, int el = 0)
{
    return static_cast<int16_t>(FragmentFieldPackedOffset(FieldByOffset(rec)) + el);
}
static_assert(FieldByOffset(0x200) >= 0 && FieldByOffset(0x204) >= 0 && FieldByOffset(0x208) >= 0 && FieldByOffset(0x20C) >= 0 &&
                  FieldByOffset(0x210) >= 0 && FieldByOffset(0x214) >= 0 && FieldByOffset(0x218) >= 0 && FieldByOffset(0x21C) >= 0 &&
                  FieldByOffset(0x220) >= 0 && FieldByOffset(0x224) >= 0 && FieldByOffset(0x228) >= 0 && FieldByOffset(0x22C) >= 0 &&
                  FieldByOffset(0x230) >= 0 && FieldByOffset(0x234) >= 0 && FieldByOffset(0x238) >= 0 && FieldByOffset(0x23C) >= 0 &&
                  FieldByOffset(0x240) >= 0 && FieldByOffset(0x24C) >= 0 && FieldByOffset(0x250) >= 0 && FieldByOffset(0x254) >= 0 &&
                  FieldByOffset(0x258) >= 0 && FieldByOffset(0x25C) >= 0 && FieldByOffset(0x260) >= 0 && FieldByOffset(0x264) >= 0 &&
                  FieldByOffset(0x268) >= 0 && FieldByOffset(0x26C) >= 0 && FieldByOffset(0x270) >= 0 && FieldByOffset(0x274) >= 0 &&
                  FieldByOffset(0x278) >= 0 && FieldByOffset(0x27C) >= 0 && FieldByOffset(0x280) >= 0 && FieldByOffset(0x284) >= 0 &&
                  FieldByOffset(0x288) >= 0 && FieldByOffset(0x28C) >= 0 && FieldByOffset(0x290) >= 0,
              "layout.h field offsets");

using gxm::GameUniform;
using gxm::GameUniformShape;
using gameshader::UniformStatus;

constexpr uint8_t M = static_cast<uint8_t>(UniformStatus::Mapped);
constexpr uint8_t N = static_cast<uint8_t>(UniformStatus::MappedNoData);
constexpr GameUniformShape C = GameUniformShape::Copy;
constexpr GameUniformShape V3 = GameUniformShape::Vec3PerElement;
constexpr GameUniformShape TR = GameUniformShape::Transpose;

#define MAT_ROW(i, name, src) {name, D(0x224, i), 1, C, M, "Mtl[" #i "]: slot 13 +0x30 + 0x10 * " #i " " src, "PixelMat member order = register c" #i " (hlsl_const.h)"}
#define OMNI(i)                                                                                                      \
    {"gOmni" #i ".Pos", D(0x240, 4 * (i)), 1, C, M, "Omni[" #i "] vec4 0: slot " #i "+23 {+0x10,+0x14,+0x18,+0x3C}", "PixelOmni member order"}, \
    {"gOmni" #i ".Dir", D(0x240, 4 * (i) + 1), 1, C, M, "Omni[" #i "] vec4 1: slot " #i "+23 +0x20", "PixelOmni member order"},               \
    {"gOmni" #i ".Value", D(0x240, 4 * (i) + 2), 1, C, M, "Omni[" #i "] vec4 2: slot " #i "+23 {+0x1C,+0x40,+0x44,+0x48}", "PixelOmni member order"}, \
    {"gOmni" #i ".Color", D(0x240, 4 * (i) + 3), 1, C, M, "Omni[" #i "] vec4 3: slot " #i "+23 light colour x material diffuse", "PixelOmni member order"}
#define OMNI_NONE(i)                                                                                                                                      \
    {"gOmni" #i ".Pos", -1, 0, C, N, "none (0x00875DB0 queries gOmni0..2 only)", "dead in original D3D9 binary (loop bound 3); reads zero"},              \
    {"gOmni" #i ".Dir", -1, 0, C, N, "none (0x00875DB0 queries gOmni0..2 only)", "dead in original D3D9 binary (loop bound 3); reads zero"},              \
    {"gOmni" #i ".Value", -1, 0, C, N, "none (0x00875DB0 queries gOmni0..2 only)", "dead in original D3D9 binary (loop bound 3); reads zero"},            \
    {"gOmni" #i ".Color", -1, 0, C, N, "none (0x00875DB0 queries gOmni0..2 only)", "dead in original D3D9 binary (loop bound 3); reads zero"}
#define SHADOW_MAT(i) \
    {"gShadowMatrices.Slices[" #i "].Mat", D(0x254, 4 * (i)), 4, TR, M, "slot 6 +0x10 + 0x40 * " #i " (4 vec4)", "matrix rows from register columns: inference"}

const GameUniform kTable[] = {
    MAT_ROW(0, "gMaterial.Diffuse", "(MaterialDiffuse.xyz, w = 1 for additive/subtractive)"),
    MAT_ROW(1, "gMaterial.Emissive", "(MaterialEmissive.xyz, w = opacity)"),
    MAT_ROW(2, "gMaterial.Specular", "(MaterialSpecular.xyz, w = glossiness)"),
    MAT_ROW(3, "gMaterial.Params", "(w = envmap factor; element 3 = slot 14 +0x6C)"),
    MAT_ROW(4, "gMaterial.FallOff", "(fresnel perpendicular x, parallel y)"),
    {"gDLight.Dir", D(0x228, 0), 1, C, M, "LightDirs[0]: slot 14 {+0x20,+0x24,+0x28, 0}", "DLight member order = c5, c6, c7; w stays 0 (radiosity switch)"},
    {"gDLight.Color", D(0x228, 1), 1, C, M, "LightDirs[1]: slot 14 {+0x40,+0x44,+0x48, 1}", "DLIGHT_COLOR is vertex register 66 = slot 14 +0x40"},
    {"gDLight.Ambient", D(0x228, 2), 1, C, M, "LightDirs[2]: slot 14 {+0x30..+0x3C}", "DLIGHT_AMBIENT is vertex register 65 = slot 14 +0x30; w = ambient factor"},
    OMNI(0), OMNI(1), OMNI(2), OMNI_NONE(3), OMNI_NONE(4),
    {"gDSkyColor", D(0x234), 1, C, M, "Light60: slot 14 +0x60", "DSKY_COLOR is vertex register 68 = slot 14 +0x60"},
    {"gDSunColor", D(0x23C), 1, C, M, "LightScatter: slot 14 +0x40 x slot 4 +0x18", "0x00875DB0 -> ps+0x23C; directional colour x scattering factor"},
    {"gDSkyAmbient", D(0x238), 1, C, M, "Light70: slot 14 +0x70", "DSKY_AMBIENT is vertex register 69 = slot 14 +0x70"},
    {"gDSkyDir", D(0x230), 1, C, M, "Light50: slot 14 +0x50", "DSKY_DIR is vertex register 67 = slot 14 +0x50"},
    {"gGouraudDefault", D(0x280), 1, C, M, "Light10: slot 14 +0x10", "GOURAUD_DFLT is vertex register 63 = slot 14 +0x10"},
    {"gViewportScaleOffset", D(0x28C), 1, C, M, "ScreenScale: slot 0 {1/w, 1/h, ...} (integer divides)", "0x00875DB0 -> ps+0x28C; vPos * xy + zw (hlsl_math.h)"},
    {"gViewportScaleOffset2", D(0x290), 1, C, M, "ScreenScaleAlt: slot 0 words x {1/w, 1/h}", "0x00875DB0 -> ps+0x290; p * zw + xy (sfx.h)"},
    {"gLocalToWorldNormalMatrix", D(0x214), 3, TR, M, "MatPosB: slot 12 +0x10 (3 vec4)", "0x00875DB0 -> ps+0x214; float4x3"},
    {"gViewRotMatrix", D(0x218), 3, TR, M, "MatPosA: slot 2 +0x10 (3 vec4)", "0x00875DB0 -> ps+0x218; float3x3 view rotation"},
    {"gProjMatrix", D(0x21C), 4, TR, M, "Mat: slot 3 +0x10", "0x00875DB0 -> ps+0x21C"},
    {"gInvProjMatrix", D(0x220), 4, TR, M, "MatInverse: inverse of the slot 3 matrix", "0x00875DB0 -> ps+0x220"},
    {"gDOmniProjMatrix", D(0x210), 4, TR, M, "DeferredOmniMatrix: slot 11 +0x50", "0x00875DB0 -> ps+0x210"},
    {"gDOmniPos", D(0x200), 1, C, M, "DeferredOmni0: slot 11 +0x10", "0x00875DB0 -> ps+0x200"},
    {"gDOmniDir", D(0x204), 1, C, M, "DeferredOmni1: slot 11 +0x20", "0x00875DB0 -> ps+0x204"},
    {"gDOmniValue", D(0x208), 1, C, M, "DeferredOmni2: slot 11 +0x30", "0x00875DB0 -> ps+0x208"},
    {"gDOmniColor", D(0x20C), 1, C, M, "DeferredOmni3: slot 11 +0x40", "0x00875DB0 -> ps+0x20C"},
    SHADOW_MAT(0), SHADOW_MAT(1), SHADOW_MAT(2), SHADOW_MAT(3),
    {"gShadowMatrices.TextureSize", D(0x254, 16), 1, C, M, "slot 6 +0x10 + 0x100 (vec4 16 of the 17 read)", "0x00875DB0 -> ps+0x254 (+16 vec4)"},
    {"gShadowSliceDist", D(0x258), 1, C, M, "ShadowConst: constant {17.5, 77.5, 315, 1600}", "0x00875DB0 -> ps+0x258; constant at 0x00A05240"},
    {"gESMSettings", D(0x25C), 1, C, M, "RendererConstA: renderer +0x3C61C + 0x588 {5000, 1, 0.5, 1}", "0x00875DB0 -> ps+0x25C"},
    {"gRefraction", D(0x24C), 1, C, M, "MtlColor: slot 13 {+0x40+0x30, +0x44+0x34, +0x48+0x38, +0x60}", "0x00875DB0 -> ps+0x24C; emissive + diffuse, refraction in w"},
    {"gWater.Settings0", D(0x260, 0), 1, C, M, "Water: slot 10 +0x50", "0x00875DB0 -> ps+0x260; PixelWater members in order"},
    {"gWater.Settings1", D(0x260, 1), 1, C, M, "Water[1]", "0x00875DB0 -> ps+0x260 (+1 vec4)"},
    {"gWater.Settings2", D(0x260, 2), 1, C, M, "Water[2]", "0x00875DB0 -> ps+0x260 (+2 vec4)"},
    {"gWater.Settings3", D(0x260, 3), 1, C, M, "Water[3]", "0x00875DB0 -> ps+0x260 (+3 vec4)"},
    {"gSampleOffsetWeight", D(0x264), 16, V3, M, "RendererBlock: renderer +0x3C61C + 0x488 (16 vec4)", "0x00875DB0 -> ps+0x264; float3[16], filled by gxm::SetSampleOffsetWeight / post-FX kernel builders"},
    {"gTime", D(0x250), 1, C, M, "GlobalPair {g1 frame step, g2 time}", "0x00875DB0 -> ps+0x250"},
    {"gCamera", D(0x22C), 1, C, M, "ViewportPos: slot 0 +0x30..+0x38, w = 1", "0x00875DB0 -> ps+0x22C"},
    {"gToneMapping", D(0x268), 1, C, M, "ThreadViewport0: slot 32 +0x10", "0x00875DB0 -> ps+0x268"},
    {"gHDRSettings", D(0x26C), 1, C, M, "ThreadViewport3: slot 32 +0x40", "0x00875DB0 -> ps+0x26C"},
    {"gBloom", D(0x270), 1, C, M, "ThreadViewport2: slot 32 +0x30", "0x00875DB0 -> ps+0x270"},
    {"gBlueShift", D(0x274), 1, C, M, "ThreadViewport1: slot 32 +0x20", "0x00875DB0 -> ps+0x274"},
    {"gTintLerp", D(0x278), 1, C, M, "ThreadViewport4: slot 32 +0x50", "0x00875DB0 -> ps+0x278"},
    {"gGlobalWetness", D(0x27C), 1, C, M, "ThreadViewport5: {slot 32 +0x60, 0, 0, 0}", "0x00875DB0 -> ps+0x27C (scalar in .x)"},
    {"gMotionBlurSettings0", D(0x284), 1, C, M, "RendererConstB: renderer +0x3C61C + 0x598 (viewport-derived)", "0x00875DB0 -> ps+0x284"},
    {"gMotionBlurSettings1", D(0x288), 1, C, M, "RendererConstC: renderer +0x3C61C + 0x5A8 (viewport-derived)", "0x00875DB0 -> ps+0x288"},
    {"gAlphaTest", -1, 0, C, M, "extra: MakeAlphaTest(packedFlags)", "uploaded directly by UploadUniformsForDraw (slot kFragmentFieldCount)"},
};

constexpr uint32_t kTableCount = sizeof(kTable) / sizeof(kTable[0]);

// ---------------------------------------------------------------------------------------------------------
// Vertex declarations
// ---------------------------------------------------------------------------------------------------------
using namespace gameshader;
const Decl kDecls[gameshader::kDeclCount] = {
    {"VertexND_Z::GetDecl()", 0x00A2D538, 5, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}}},   // 0
    {"VertexND_Z::GetShadowDecl()", 0x00A2D5A0, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}}},   // 1
    {"VertexND_Z::GetWaterDecl()", 0x00A2D568, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}, {1, 0, T_FLOAT4, U_POSITION, 4}}},   // 2
    {"Vertex1Blend_Z::GetDecl()", 0x00A2D6F8, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT4, U_BLENDINDICES, 0}, {0, 44, T_FLOAT1, U_POSITION, 2}}},   // 3
    {"Vertex1Blend_Z::GetMorphDecl()", 0x00A2D730, 10, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_SHORT2N, U_TEXCOORD, 0}, {0, 24, T_UBYTE4, U_BLENDINDICES, 0}, {0, 28, T_FLOAT1, U_POSITION, 2}, {1, 0, T_FLOAT3, U_POSITION, 3}, {2, 0, T_FLOAT3, U_POSITION, 4}, {3, 0, T_FLOAT3, U_POSITION, 5}, {4, 0, T_FLOAT3, U_POSITION, 6}}},   // 4
    {"Vertex4Blend_Z::GetDecl()", 0x00A2D668, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT4, U_BLENDINDICES, 0}, {0, 44, T_FLOAT4, U_POSITION, 2}}},   // 5
    {"Vertex4Blend_Z::GetMorphDecl()", 0x00A2D6A0, 10, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_SHORT2N, U_TEXCOORD, 0}, {0, 24, T_UBYTE4, U_BLENDINDICES, 0}, {0, 28, T_UBYTE4, U_POSITION, 2}, {1, 0, T_FLOAT3, U_POSITION, 4}, {2, 0, T_FLOAT3, U_POSITION, 5}, {3, 0, T_FLOAT3, U_POSITION, 6}, {4, 0, T_FLOAT3, U_POSITION, 7}}},   // 6
    {"Vertex3D_Z::GetDecl()", 0x00A2D830, 3, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT4, U_COLOR, 0}, {0, 32, T_FLOAT2, U_TEXCOORD, 0}}},   // 7
    {"VertexParticle_Z::GetDecl()", 0x00A2D7E8, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT4, U_COLOR, 0}, {0, 28, T_FLOAT3, U_TEXCOORD, 0}, {0, 40, T_FLOAT1, U_BLENDINDICES, 0}}},   // 8
    {"VertexGouraud_Z::GetDecl()", 0x00A2D5F8, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}, {0, 36, T_D3DCOLOR, U_COLOR, 0}}},   // 9
    {"VertexGouraud_Z::GetWaterDecl()", 0x00A2D630, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}, {1, 0, T_FLOAT4, U_POSITION, 4}}},   // 10
    {"VertexND_Z::GetMorphDecl()", 0x00A2D5C8, 5, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 16, T_D3DCOLOR, U_NORMAL, 0}, {0, 20, T_FLOAT2, U_TEXCOORD, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 1}, {1, 0, T_FLOAT3, U_POSITION, 2}}},   // 11
    {"SkyVertex_Z::GetDecl()", 0x00A2D470, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT16_2, U_TEXCOORD, 0}, {0, 16, T_FLOAT16_2, U_TEXCOORD, 1}, {0, 20, T_FLOAT16_2, U_TEXCOORD, 2}}},   // 12
    {"GroundVertex_Z::GetDecl()", 0x00A2D378, 10, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_FLOAT3, U_POSITION, 2}, {0, 28, T_SHORT4, U_POSITION, 3}, {0, 36, T_D3DCOLOR, U_POSITION, 4}, {0, 40, T_D3DCOLOR, U_POSITION, 5}, {0, 44, T_D3DCOLOR, U_POSITION, 6}, {0, 48, T_SHORT4, U_POSITION, 7}, {0, 56, T_SHORT4, U_POSITION, 8}, {0, 64, T_SHORT4, U_POSITION, 9}}},   // 13
    {"GroundVertex_Z::GetShadowDecl()", 0x00A2D3D0, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_FLOAT3, U_POSITION, 2}, {0, 28, T_SHORT4, U_POSITION, 3}}},   // 14
    {"RotshapeVertex_Z::GetDecl()", 0x00A2D4D8, 6, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_SHORT4, U_POSITION, 1}, {0, 20, T_D3DCOLOR, U_POSITION, 3}, {0, 24, T_UBYTE4, U_POSITION, 2}, {0, 28, T_D3DCOLOR, U_NORMAL, 0}, {0, 32, T_D3DCOLOR, U_COLOR, 0}}},   // 15
    {"RotshapeVertex_Z::GetShadowDecl()", 0x00A2D510, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_SHORT4, U_POSITION, 1}, {0, 20, T_D3DCOLOR, U_POSITION, 3}, {0, 24, T_UBYTE4, U_POSITION, 2}}},   // 16
    {"GroundElementVertex_Z::GetDecl()", 0x00A2D418, 7, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}, {0, 16, T_D3DCOLOR, U_POSITION, 2}, {0, 20, T_D3DCOLOR, U_POSITION, 3}, {0, 24, T_D3DCOLOR, U_POSITION, 4}, {0, 28, T_SHORT2, U_POSITION, 5}, {0, 32, T_SHORT2, U_POSITION, 6}}},   // 17
    {"GroundElementVertex_Z::GetShadowDecl()", 0x00A2D458, 2, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_POSITION, 1}}},   // 18
    {"GlobalMeshVertex_Z::GetDecl()", 0x00A2D498, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_NORMAL, 0}, {0, 24, T_D3DCOLOR, U_COLOR, 0}, {0, 28, T_FLOAT2, U_TEXCOORD, 0}}},   // 19
    {"GlobalMeshVertex_Z::GetShadowDecl()", 0x00A2D4C0, 2, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_NORMAL, 0}}},   // 20
    {"GroundWaterVertex_Z::GetDecl()", 0x00A2D3F8, 3, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_COLOR, 0}, {0, 16, T_FLOAT2, U_TEXCOORD, 0}}},   // 21
    {"SpecialEffectsVertex_Z::GetDecl()", 0x00A2D850, 3, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT16_4, U_TEXCOORD, 0}, {0, 24, T_FLOAT16_4, U_TEXCOORD, 1}}},   // 22
    {"SpecialEffectsVertexStatic_Z::GetDecl()", 0x00A2D8A0, 8, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT16_4, U_TEXCOORD, 0}, {0, 24, T_FLOAT16_4, U_TEXCOORD, 1}, {0, 32, T_FLOAT4, U_TEXCOORD, 2}, {0, 48, T_FLOAT4, U_TEXCOORD, 3}, {0, 64, T_FLOAT4, U_TEXCOORD, 4}, {0, 80, T_FLOAT4, U_TEXCOORD, 5}, {0, 96, T_FLOAT4, U_TEXCOORD, 6}}},   // 23
    {"SpecialEffectsTrailVertex_Z::GetDecl()", 0x00A2D870, 5, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT16_4, U_TEXCOORD, 0}, {0, 24, T_FLOAT16_4, U_TEXCOORD, 1}, {0, 32, T_FLOAT4, U_TEXCOORD, 2}, {0, 48, T_FLOAT2, U_TEXCOORD, 3}}},   // 24
    {"Vertex2D_Z::GetDecl()", 0x00A2D810, 3, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_D3DCOLOR, U_COLOR, 0}, {0, 16, T_FLOAT2, U_TEXCOORD, 0}}},   // 25
    {"VertexVolume_Z::GetDecl()", 0x00A2D788, 2, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_NORMAL, 0}}},   // 26
    {"VertexVolume1Blend_Z::GetDecl()", 0x00A2D7A0, 4, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_POSITION, 1}, {0, 24, T_FLOAT3, U_POSITION, 2}, {0, 36, T_FLOAT3, U_POSITION, 3}}},   // 27
    {"VertexFlare_Z::GetDecl()", 0x00A2D7C8, 3, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT2, U_POSITION, 1}, {0, 24, T_FLOAT3, U_POSITION, 2}}},   // 28
    {"SandStormVertex_Z::GetDecl()", 0x00A2D918, 5, {{0, 0, T_FLOAT4, U_POSITION, 0}, {0, 16, T_FLOAT4, U_TEXCOORD, 0}, {0, 32, T_FLOAT4, U_TEXCOORD, 1}, {0, 48, T_FLOAT4, U_TEXCOORD, 2}, {0, 64, T_FLOAT3, U_TEXCOORD, 3}}},   // 29
    {"TornadoVertex_Z::GetDecl()", 0x00A2D8E8, 5, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_TEXCOORD, 0}, {0, 24, T_FLOAT4, U_TEXCOORD, 1}, {0, 40, T_FLOAT3, U_TEXCOORD, 2}, {0, 52, T_FLOAT3, U_TEXCOORD, 3}}},   // 30
    {"TornadoSmokeVertex_Z::GetDecl()", 0x00A2D948, 5, {{0, 0, T_FLOAT3, U_POSITION, 0}, {0, 12, T_FLOAT3, U_TEXCOORD, 0}, {0, 24, T_FLOAT16_4, U_TEXCOORD, 1}, {0, 32, T_FLOAT3, U_TEXCOORD, 2}, {0, 44, T_FLOAT4, U_TEXCOORD, 3}}},   // 31
};

} // namespace

namespace gxm
{
const GameUniform* FindGameUniform(const char* name)
{
    if (!name) return nullptr;
    for (uint32_t i = 0; i < kTableCount; ++i)
        if (strcmp(kTable[i].name, name) == 0) return &kTable[i];
    return nullptr;
}
uint32_t GameUniformCount() { return kTableCount; }
const GameUniform* GameUniformAt(uint32_t i) { return i < kTableCount ? &kTable[i] : nullptr; }

uint32_t PackGameUniform(const GameUniform& u, const float* dense, uint32_t comps, uint32_t arraySize, float* out, uint32_t outCap)
{
    if (u.vec4 < 0 || !comps || !arraySize) return 0;
    const float* src = dense + 4 * u.vec4;
    uint32_t total = comps * arraySize;
    if (total > outCap) total = outCap;
    uint32_t n = 0;
    switch (u.shape)
    {
    case GameUniformShape::Copy:
        n = total < 4u * u.vec4Count ? total : 4u * u.vec4Count;
        memcpy(out, src, n * sizeof(float));
        break;
    case GameUniformShape::Vec3PerElement:
        n = uniform::PackVec3PerElement(src, u.vec4Count, arraySize, out, total);
        break;
    case GameUniformShape::Transpose:
        for (uint32_t i = 0; i < arraySize && i < 4; ++i)
            for (uint32_t j = 0; j < comps && j < 4 && n < total; ++j) out[n++] = j < u.vec4Count ? src[4 * j + i] : 0.0f;
        break;
    }
    return n;
}
} // namespace gxm

namespace gameshader
{

const Decl* DeclAt(int index) { return index >= 0 && index < kDeclCount ? &kDecls[index] : nullptr; }

uint32_t DeclTypeSize(uint8_t type)
{
    switch (type)
    {
    case T_FLOAT1: return 4;
    case T_FLOAT2: return 8;
    case T_FLOAT3: return 12;
    case T_FLOAT4: return 16;
    case T_D3DCOLOR: case T_UBYTE4: case T_SHORT2: case T_UBYTE4N: case T_SHORT2N: case T_USHORT2N: case T_UDEC3:
    case T_DEC3N: case T_FLOAT16_2: return 4;
    case T_SHORT4: case T_SHORT4N: case T_USHORT4N: case T_FLOAT16_4: return 8;
    default: return 0;
    }
}

uint32_t DeclStride(int index, int stream)
{
    const Decl* d = DeclAt(index);
    if (!d) return 0;
    // X::GetShadowDecl() lists the elements the caster shader reads of the vertices of X::GetDecl(), the entry before it.
    if (index > 0 && strstr(d->name, "::GetShadowDecl"))
        return DeclStride(index - 1, stream);
    uint32_t end = 0;
    for (int i = 0; i < d->elementCount; ++i)
        if (d->element[i].stream == stream)
        {
            const uint32_t e = d->element[i].offset + DeclTypeSize(d->element[i].type);
            if (e > end) end = e;
        }
    return (end + 3u) & ~3u;
}

int DeclStreamCount(int index)
{
    const Decl* d = DeclAt(index);
    int n = 0;
    if (d)
        for (int i = 0; i < d->elementCount; ++i)
            if (d->element[i].stream + 1 > n) n = d->element[i].stream + 1;
    return n;
}

bool DeclTypeToGxm(uint8_t type, SceGxmAttributeFormat* format, uint8_t* components)
{
    switch (type)
    {
    case T_FLOAT1: *format = SCE_GXM_ATTRIBUTE_FORMAT_F32; *components = 1; return true;
    case T_FLOAT2: *format = SCE_GXM_ATTRIBUTE_FORMAT_F32; *components = 2; return true;
    case T_FLOAT3: *format = SCE_GXM_ATTRIBUTE_FORMAT_F32; *components = 3; return true;
    case T_FLOAT4: *format = SCE_GXM_ATTRIBUTE_FORMAT_F32; *components = 4; return true;
    case T_D3DCOLOR: *format = SCE_GXM_ATTRIBUTE_FORMAT_U8N; *components = 4; return true;   // bytes B, G, R, A: SwapD3dColorElements converts the data to R, G, B, A
    case T_UBYTE4: *format = SCE_GXM_ATTRIBUTE_FORMAT_U8; *components = 4; return true;
    case T_UBYTE4N: *format = SCE_GXM_ATTRIBUTE_FORMAT_U8N; *components = 4; return true;
    case T_SHORT2: *format = SCE_GXM_ATTRIBUTE_FORMAT_S16; *components = 2; return true;
    case T_SHORT4: *format = SCE_GXM_ATTRIBUTE_FORMAT_S16; *components = 4; return true;
    case T_SHORT2N: *format = SCE_GXM_ATTRIBUTE_FORMAT_S16N; *components = 2; return true;
    case T_SHORT4N: *format = SCE_GXM_ATTRIBUTE_FORMAT_S16N; *components = 4; return true;
    case T_FLOAT16_2: *format = SCE_GXM_ATTRIBUTE_FORMAT_F16; *components = 2; return true;
    case T_FLOAT16_4: *format = SCE_GXM_ATTRIBUTE_FORMAT_F16; *components = 4; return true;
    default: return false;
    }
}

int SwapD3dColorElements(int decl, int stream, void* vertices, uint32_t vertexCount)
{
    const Decl* d = DeclAt(decl);
    if (!d || !vertices)
        return 0;
    const uint32_t stride = DeclStride(decl, stream);
    int n = 0;
    for (int e = 0; e < d->elementCount; ++e)
    {
        const DeclElement& el = d->element[e];
        if (el.stream != stream || !DeclTypeIsD3dColor(el.type))
            continue;
        ++n;
        uint8_t* p = (uint8_t*)vertices + el.offset;
        for (uint32_t v = 0; v < vertexCount; ++v, p += stride)
        {
            const uint8_t t = p[0];
            p[0] = p[2];
            p[2] = t;
        }
    }
    return n;
}

uint32_t UniformEntryCount() { return kTableCount; }
const UniformEntry* UniformEntryAt(uint32_t i)
{
    static UniformEntry cache[kTableCount];
    static bool built = false;
    if (!built)
    {
        for (uint32_t k = 0; k < kTableCount; ++k)
            cache[k] = {kTable[k].name, static_cast<UniformStatus>(kTable[k].status), kTable[k].source, kTable[k].note};
        built = true;
    }
    return i < kTableCount ? &cache[i] : nullptr;
}
const UniformEntry* FindUniformEntry(const char* name)
{
    for (uint32_t i = 0; i < kTableCount; ++i)
        if (strcmp(kTable[i].name, name) == 0) return UniformEntryAt(i);
    return nullptr;
}

const char* SamplerInput(const char* n)
{
    if (!n) return "";
    struct Row { const char* name; const char* input; };
    static const Row rows[] = {
        // 8 material texture slots (material + 0x9C + 4 * param via ps[0x164+4i] / ps[0x184+4i], 0x00875DB0)
        {"sDiffuse", "Material0 (material +0x9C, param 0, 0x00875DB0)"},
        {"sEnvmap", "Material1 (material +0xA0, param 1, 0x00875DB0)"},
        {"sOcclusion", "Material2 (material +0xA4, param 2, 0x00875DB0)"},
        {"sNormal", "Material3 (material +0xA8, param 3, 0x00875DB0)"},
        {"sSpecular", "Material4 (material +0xAC, param 4, 0x00875DB0)"},
        {"sNormalLocal", "Material5 (material +0xB0, param 5, 0x00875DB0)"},
        {"sDirt", "Material6 (material +0xB4, param 6, 0x00875DB0)"},
        {"sAddNormalLocal", "Material7 (material +0xB8, param 7, 0x00875DB0)"},
        // Named sampler fields (0x00875DB0 -> 0x00855300)
        {"sScreenCopy", "ScreenCopy (ps+0x1B0): +0x3CC04 kTargetScreenCopy"},
        {"sShrinkedScreenCopy", "ShrunkScreenCopy (ps+0x1B4): +0x3CC08 kTargetShrunkCopy"},
        {"sRadiosityMap", "ShadowLike (ps+0x1B8): +0x3C5DC/+0x3C5D8 special bitmap 2/3, clamp"},
        {"sRenderTarget", "ScreenCopyPoint (ps+0x1BC): +0x3CC04 ScreenCopy, point + mirror"},
        {"sShadowMap", "BitmapPoint (ps+0x1C0): +0x3C5E0 special bitmap 4 / kTargetShadowAtlas, point, mip none"},
        {"sDiffuseShadowMap", "Material0Linear (ps+0x1C4): material +0x9C slot 0 rebound linear, mip point"},
        {"sGlobalCube", "LinearClamp (ps+0x1C8): +0x3C5E4 special bitmap 5 cube map, linear, mip none, clamp"},
        {"sZBuffer", "HandleA (ps+0x1D0): handle +0x108C Z-buffer bitmap, point (dropped two-colour path)"},
        {"sGBuffer0", "HandleB (ps+0x1D4): handle +0x107C G-buffer bitmap, point, clamp (dropped two-colour path)"},
        {"sLightBuffer", "PointClamp1E4 (ps+0x1E4): +0x3C5E8 special bitmap 6 / light buffer, point, clamp"},
        {"sProjSpotMap0", "ListA0 (ps+0x1E8): +0x3C5F8[0] light texture 0 (SetLights)"},
        {"sProjSpotMap1", "ListA1 (ps+0x1EC): +0x3C5F8[1] light texture 1 (SetLights)"},
        {"sProjSpotMap2", "ListA2 (ps+0x1F0): +0x3C5F8[2] light texture 2 (SetLights)"},
        {"sBumpMap0", "ListB0 (ps+0x1F4): +0x3C5EC[0] special bitmap 7, wrap"},
        {"sBumpMap1", "ListB1 (ps+0x1F8): +0x3C5EC[1] special bitmap 8, wrap"},
        {"sBumpMap2", "ListB2 (ps+0x1FC): +0x3C5EC[2] special bitmap 9, wrap"},
        // Dead spot-light cookies beyond the 0..2 loop in 0x00875DB0
        {"sProjSpotMap3", "dead in 0x00875DB0 (sProjSpotMap%d loop is 0..2; default texture)"},
        {"sProjSpotMap4", "dead in 0x00875DB0 (sProjSpotMap%d loop is 0..2; default texture)"},
        // Post-fx explicit sampler registers
        {"s0", "post-fx register sN (bound directly by 0x008562C0 / 0x00878280)"},
        {"s1", "post-fx register sN (bound directly by 0x008562C0 / 0x00878280)"},
        {"s2", "post-fx register sN (bound directly by 0x008562C0 / 0x00878280)"},
        {"s3", "post-fx register sN (bound directly by 0x008562C0 / 0x00878280)"},
        {"s4", "post-fx register sN (bound directly by 0x008562C0 / 0x00878280)"},
        // Record fields written in 0x00875DB0 without a bind step in 0x00855300
        {"sBlendScreenMap", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
        {"sViewver", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
        {"sDash", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
        {"sGBuffer1", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
        {"sGBuffer2", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
        {"sGBuffer3", "ps+0x1AC/1A4/1A8/1D8..1E0 (0x00875DB0, unbound in 0x00855300)"},
    };
    for (const Row& r : rows)
        if (strcmp(r.name, n) == 0) return r.input;
    return "";
}

} // namespace gameshader
} // namespace fuelgx
