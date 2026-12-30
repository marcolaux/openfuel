// fuelgx/layout.h -- data layouts for the GXM back end of the FUEL port.
//
// Sources are given per table:
//   [N]  RENDERER_NOTES.md, notes on the original renderer outside this repository (section in brackets)
//   [D]  decompiled code in FUELDecompilation/LIBPC_TNL (function address)
//   [SDK] vitasdk psp2/gxm.h
// Rows or fields that are a judgement and not read from one of those are marked "inference".
//
// Plain C++17, host-parsable; no GXM header needed here.
#pragma once

#include <cstddef>
#include <cstdint>

namespace fuelgx {

// ---------------------------------------------------------------------------------------------
// 1. Vertex uniform block: float4 c[256], registers fixed per state slot
// ---------------------------------------------------------------------------------------------

constexpr int kStateSlotCount = 36;          // [N "Vertex-shader constants and the state slots"]
// float4 c[256] is the vs_3_0 register file and the upper bound used in docs/STATE_MAPPING.md. The game's own
// sources declare `c[253]` (tools/hlsl2cg.py emits that, docs/SHADERS.md); the highest register used is 250 (slot 19).
constexpr int kVertexRegisterCount = 256;
constexpr int kVertexUniformBytes = kVertexRegisterCount * 16;
constexpr int16_t kNoRegister = -1;          // slot has no vertex constants (count 0)

struct VertexSlotRange {
    uint8_t slot;        // index 0..35 of the state slot
    int16_t first;       // first register (vec4), kNoRegister when count is 0
    uint8_t count;       // number of vec4 uploaded from slot object + 0x10
    const char* name;    // class name from the pool page helpers, "unknown" when not established
};

// Source: [N] table "Slot | Class | Pool | VS start register | VS vec4 count"; start[] 0x00A44C78,
// count[] 0x00A44D08, filled by 0x00826700 [D V2]. Slot 20 has table entries but no pool class.
// Slots 33-35 have no pool class: name "unknown", no constants.
constexpr VertexSlotRange kVertexSlots[kStateSlotCount] = {
    { 0, 1, 5, "ViewportConstant_Z"},
    { 1, kNoRegister, 0, "ClearConstant_Z"},
    { 2, 20, 5, "MatPosConstant_Z"},
    { 3, 25, 4, "MatConstant_Z"},
    { 4, 6, 11, "ScatterConstant_Z"},
    { 5, 34, 6, "ShadowMapConstant_Z"},
    { 6, 40, 16, "ShadowMatricesConstant_Z"},
    { 7, 108, 6, "DefaultConstant_Z"},
    { 8, 17, 3, "GroundConstant_Z"},
    { 9, 114, 8, "UserConstant_Z"},
    {10, 122, 8, "WaterConstant_Z"},
    {11, kNoRegister, 0, "DeferredOmniConstant_Z"},
    {12, 29, 5, "MatPosConstant_Z"},
    {13, 56, 7, "MtlConstant_Z"},
    {14, 63, 7, "LightConstant_Z"},
    {15, 70, 2, "FogConstant_Z"},
    {16, 125, 9, "TargetMorphConstant_Z"},
    {17, 125, 5, "ParticleConstant_Z"},
    {18, 125, 3, "RotShapeConstant_Z"},
    {19, 125, 126, "BlendMatPacket_Z"},
    {20, 125, 28, "(shared default object)"},
    {21, 122, 2, "VizQueryConstant_Z"},
    {22, kNoRegister, 0, "ClipPlaneConstant_Z"},
    {23, 72, 12, "OmniConstant_Z"},
    {24, 84, 12, "OmniConstant_Z"},
    {25, 96, 12, "OmniConstant_Z"},
    {26, kNoRegister, 0, "WaterHeightMapConstant_Z"},
    {27, 122, 3, "VolumeConstant_Z"},
    {28, 122, 1, "MorphConstant_Z"},
    {29, 125, 1, "FlareConstant_Z"},
    {30, kNoRegister, 0, "unknown"},          // uses the pool of slot 3; class not established [N]
    {31, kNoRegister, 0, "RenderTargetConstant_Z"},
    {32, kNoRegister, 0, "ThreadViewportConstant_Z"},
    {33, kNoRegister, 0, "unknown"},
    {34, kNoRegister, 0, "unknown"},
    {35, kNoRegister, 0, "unknown"},
};

constexpr int kSkinningSlot = 19;            // BlendMatPacket_Z, 126 vec4 at c125..c250
constexpr int kSkinningFirstRegister = 125;
constexpr int kSkinningRegisterCount = 126;

constexpr bool SlotHasRegisters(int slot) { return kVertexSlots[slot].count != 0; }
constexpr int SlotEndRegister(int slot) { return kVertexSlots[slot].first + kVertexSlots[slot].count; } // one past

// True when two slots write overlapping registers; such slots cannot be active in one draw
// (inference, from [N]: "so those slots are not used together in one draw").
constexpr bool SlotsOverlap(int a, int b)
{
    return SlotHasRegisters(a) && SlotHasRegisters(b) && a != b &&
           kVertexSlots[a].first < SlotEndRegister(b) && kVertexSlots[b].first < SlotEndRegister(a);
}

// The slots are written to the registers in slot order: do the constants of `slot` reach the shader when the slots of
// `validSlots` (bit = slot) are valid?
constexpr bool SlotReachesShader(int slot, uint64_t validSlots)
{
    if (!((validSlots >> slot) & 1u))
        return false;
    for (int s = slot + 1; s < kStateSlotCount; ++s)
        if (((validSlots >> s) & 1u) && SlotsOverlap(slot, s))
            return false;
    return true;
}

constexpr int HighestRegisterEnd()
{
    int e = 0;
    for (int i = 0; i < kStateSlotCount; ++i)
        if (SlotHasRegisters(i) && SlotEndRegister(i) > e) e = SlotEndRegister(i);
    return e;
}

constexpr bool TableIsIndexedBySlot()
{
    for (int i = 0; i < kStateSlotCount; ++i)
        if (kVertexSlots[i].slot != i) return false;
    return true;
}

static_assert(TableIsIndexedBySlot(), "kVertexSlots must be indexed by slot");
static_assert(HighestRegisterEnd() == 251, "highest register used is 125 + 126 - 1 = 250 [N]");
static_assert(HighestRegisterEnd() <= kVertexRegisterCount, "register file is c0..c255");
static_assert(SlotsOverlap(10, 21) && SlotsOverlap(16, 19) && !SlotsOverlap(2, 3), "overlap helper sanity");

// ---------------------------------------------------------------------------------------------
// 2. Fragment-side uniforms: the pixel-shader record fields +0x200..+0x290 [N "Pixel-shader constants"]
// ---------------------------------------------------------------------------------------------

// Each record field holds the register index of one constant (negative = unused by the shader);
// -2 ends the light list at +0x240. Disassembly of 0x00875DB0 (PShaderDecl_Z::ShaderDecl_Z_vftable_2 in libfuel.obj)
// established the exact HLSL constant name for every field below (given at the start of `source` and mapped in
// src/gxm_gamenames.cpp); `name` keeps the slot-derived internal identifier used by the uniform layout tests and
// non-translated test programs.

enum class UploadPolicy : uint8_t {
    Always,          // uploaded on every bind
    DirtyOrChanged,  // slot dirty bit (dirtyBit) set, or the pixel-shader record changed
    ChangedOnly      // only when the pixel-shader record differs from the cached one
};

struct FragmentUniformField {
    uint16_t recordOffset;   // offset in the pixel-shader record
    uint8_t elements;        // array length (1 for scalars, 3 for the light list)
    uint8_t vec4PerElement;  // vec4 uploaded per element
    int8_t sourceSlot;       // state slot the data comes from, -1 when not a slot
    int8_t dirtyBit;         // dirty bit of that slot in the 64-bit mask, -1 when not applicable
    UploadPolicy policy;
    const char* name;        // internal field identifier (kept stable for host tests and non-game programs)
    const char* source;      // 0x00875DB0 HLSL constant name and data source from [N]
};

constexpr FragmentUniformField kFragmentFields[] = {
    {0x200, 1, 1, 11, 11, UploadPolicy::DirtyOrChanged, "DeferredOmni0", "gDOmniPos: slot 11 +0x10 (group only if +0x200 used)"},
    {0x204, 1, 1, 11, 11, UploadPolicy::DirtyOrChanged, "DeferredOmni1", "gDOmniDir: slot 11 +0x20"},
    {0x208, 1, 1, 11, 11, UploadPolicy::DirtyOrChanged, "DeferredOmni2", "gDOmniValue: slot 11 +0x30"},
    {0x20C, 1, 1, 11, 11, UploadPolicy::DirtyOrChanged, "DeferredOmni3", "gDOmniColor: slot 11 +0x40"},
    {0x210, 1, 4, 11, 11, UploadPolicy::DirtyOrChanged, "DeferredOmniMatrix", "gDOmniProjMatrix: slot 11 +0x50"},
    {0x214, 1, 3, 12, 12, UploadPolicy::DirtyOrChanged, "MatPosB", "gLocalToWorldNormalMatrix: slot 12 +0x10"},
    {0x218, 1, 3, 2, 2, UploadPolicy::DirtyOrChanged, "MatPosA", "gViewRotMatrix: slot 2 +0x10 (float3x3 view rotation)"},
    {0x21C, 1, 4, 3, 3, UploadPolicy::DirtyOrChanged, "Mat", "gProjMatrix: slot 3 +0x10 (4x4 matrix)"},
    {0x220, 1, 4, 3, 3, UploadPolicy::DirtyOrChanged, "MatInverse", "gInvProjMatrix: inverse of the slot 3 matrix"},
    {0x224, 1, 5, 13, -1, UploadPolicy::Always, "Mtl", "gMaterial: slot 13 +0x30..+0x7C; element 3 = slot 14 +0x6C, element 7 = slot 13 +0x4C x slot 14 +0x1C"},
    {0x228, 1, 3, 14, 14, UploadPolicy::DirtyOrChanged, "LightDirs", "gDLight: slot 14: {+0x20..+0x28,0}, {+0x40..+0x48,1}, {+0x30..+0x3C}"},
    {0x22C, 1, 1, 0, 0, UploadPolicy::DirtyOrChanged, "ViewportPos", "gCamera: slot 0 {+0x30,+0x34,+0x38}, w = 1"},
    {0x230, 1, 1, 14, 14, UploadPolicy::DirtyOrChanged, "Light50", "gDSkyDir: slot 14 +0x50"},
    {0x234, 1, 1, 14, 14, UploadPolicy::DirtyOrChanged, "Light60", "gDSkyColor: slot 14 +0x60"},
    {0x238, 1, 1, 14, 14, UploadPolicy::DirtyOrChanged, "Light70", "gDSkyAmbient: slot 14 +0x70"},
    {0x23C, 1, 1, 14, 14, UploadPolicy::DirtyOrChanged, "LightScatter", "gDSunColor: slot 14 {+0x40..+0x48} x slot 4 +0x18, w = 1"},
    {0x240, 3, 4, 23, 23, UploadPolicy::DirtyOrChanged, "Omni", "gOmni0..2: 3 lights from slots 23-25 (4 vec4 each); element -2 in record ends the list"},
    {0x24C, 1, 1, 13, -1, UploadPolicy::Always, "MtlColor", "gRefraction: slot 13 {+0x40+0x30, +0x44+0x34, +0x48+0x38, +0x60}"},
    {0x250, 1, 1, -1, -1, UploadPolicy::ChangedOnly, "GlobalPair", "gTime: globals 0x00A7D368, 0x00A7D364 (g1 frame step, g2 elapsed time)"},
    {0x254, 1, 17, 6, 5, UploadPolicy::DirtyOrChanged, "ShadowMatrices", "gShadowMatrices: slot 6 +0x10 (bit 5 belongs to slot 5; kept as in the original)"},
    {0x258, 1, 1, -1, 5, UploadPolicy::DirtyOrChanged, "ShadowConst", "gShadowSliceDist: constant {17.5, 77.5, 315, 1600} at 0x00A05240"},
    {0x25C, 1, 1, -1, -1, UploadPolicy::ChangedOnly, "RendererConstA", "gESMSettings: renderer +0x3C61C + 0x588 {5000, 1, 0.5, 1}"},
    {0x260, 1, 4, 10, -1, UploadPolicy::ChangedOnly, "Water", "gWater: slot 10 +0x50"},
    {0x264, 1, 16, -1, -1, UploadPolicy::Always, "RendererBlock", "gSampleOffsetWeight: renderer +0x3C61C + 0x488 (16 vec4)"},
    {0x268, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport0", "gToneMapping: slot 32 +0x10"},
    {0x26C, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport3", "gHDRSettings: slot 32 +0x40"},
    {0x270, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport2", "gBloom: slot 32 +0x30"},
    {0x274, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport1", "gBlueShift: slot 32 +0x20"},
    {0x278, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport4", "gTintLerp: slot 32 +0x50"},
    {0x27C, 1, 1, 32, -1, UploadPolicy::ChangedOnly, "ThreadViewport5", "gGlobalWetness: {slot 32 +0x60, 0, 0, 0}"},
    {0x280, 1, 1, 14, 14, UploadPolicy::DirtyOrChanged, "Light10", "gGouraudDefault: slot 14 +0x10"},
    {0x284, 1, 1, -1, -1, UploadPolicy::ChangedOnly, "RendererConstB", "gMotionBlurSettings0: renderer +0x3C61C + 0x598 (viewport-derived)"},
    {0x288, 1, 1, -1, -1, UploadPolicy::ChangedOnly, "RendererConstC", "gMotionBlurSettings1: renderer +0x3C61C + 0x5A8 (viewport-derived)"},
    {0x28C, 1, 1, 0, 0, UploadPolicy::DirtyOrChanged, "ScreenScale", "gViewportScaleOffset: slot 0 {+0x18, +0x1C, w+0x28 / w+0x2C, w+0x2A / w+0x2E} (integer divides)"},
    {0x290, 1, 1, 0, 0, UploadPolicy::DirtyOrChanged, "ScreenScaleAlt", "gViewportScaleOffset2: only if +0x28C unused: words +0x28,+0x2A,+0x2C,+0x2E x {+0x18,+0x1C,+0x18,+0x1C}"},
};

constexpr int kFragmentFieldCount = static_cast<int>(sizeof(kFragmentFields) / sizeof(kFragmentFields[0]));

// Dense packing proposal (inference): the fragment default uniform block holds every field above
// back to back, in table order, as float4. A fragment program declares only the fields it uses;
// the back end finds each by parameter name (see texture inputs below for the same reason).
constexpr int FragmentFieldVec4(int index)
{
    return kFragmentFields[index].elements * kFragmentFields[index].vec4PerElement;
}

constexpr int FragmentFieldPackedOffset(int index)
{
    int o = 0;
    for (int i = 0; i < index; ++i) o += FragmentFieldVec4(i);
    return o;
}

// The same as a table: FragmentFieldPackedOffset adds up all fields before `index`, too slow to repeat on every draw.
struct FragmentFieldOffsetTable
{
    int at[kFragmentFieldCount + 1] = {};
    constexpr FragmentFieldOffsetTable()
    {
        for (int i = 0; i <= kFragmentFieldCount; ++i) at[i] = FragmentFieldPackedOffset(i);
    }
};
inline constexpr FragmentFieldOffsetTable kFragmentFieldOffsets;

constexpr int FragmentUniformVec4Total() { return FragmentFieldPackedOffset(kFragmentFieldCount); }

// Alpha-test pair: alpha test cannot be GXM state, so it is two extra uniforms of the fragment
// program (see formats.h, AlphaTestUniform). Not part of the original record; inference.
constexpr int kAlphaTestVec4 = 1;

// ---------------------------------------------------------------------------------------------
// 3. Texture inputs of a pixel shader [N "Pass binding (0x00855300)"], [D T1]
// ---------------------------------------------------------------------------------------------

constexpr int kMaterialSamplerCount = 8;       // texture = material handle +0x9C + 4*ps[0x164+4i]; sampler = ps[0x184+4i]
constexpr int kGxmTextureUnits = 16;           // SCE_GXM_MAX_TEXTURE_UNITS [SDK]
constexpr int kD3dPixelSamplers = 16;          // ps_3_0 sampler registers s0..s15 (D3D9 shader model 3)

enum class TextureInputKind : uint8_t {
    Material0, Material1, Material2, Material3, Material4, Material5, Material6, Material7,
    ScreenCopy,         // ps +0x1B0, sScreenCopy (+0x3CC04, kTargetScreenCopy)
    ShrunkScreenCopy,   // ps +0x1B4, sShrinkedScreenCopy (+0x3CC08, kTargetShrunkCopy)
    ShadowLike,         // ps +0x1B8, sRadiosityMap (+0x3C5DC / +0x3C5D8 special bitmap 2/3, clamp)
    ScreenCopyPoint,    // ps +0x1BC, sRenderTarget (+0x3CC04 ScreenCopy, point + mirror)
    BitmapPoint,        // ps +0x1C0, sShadowMap (+0x3C5E0 special bitmap 4 / kTargetShadowAtlas, point, mip none)
    Material0Linear,    // ps +0x1C4, sDiffuseShadowMap (material +0x9C slot 0 rebound linear, mip point)
    LinearClamp,        // ps +0x1C8, sGlobalCube (+0x3C5E4 special bitmap 5 cube map, linear, mip none, clamp)
    Plain1CC,           // ps +0x1CC, +0x3C5D4 (0x00875DB0 initialises ps+0x1CC = -1, no HLSL sampler bound)
    HandleA,            // ps +0x1D0, sZBuffer (handle +0x108C Z-buffer bitmap, point)
    HandleB,            // ps +0x1D4, sGBuffer0 (handle +0x107C G-buffer bitmap, point, clamp)
    PointClamp1E4,      // ps +0x1E4, sLightBuffer (+0x3C5E8 special bitmap 6 / light buffer, point, clamp)
    ListA0, ListA1, ListA2,   // ps +0x1E8[3], sProjSpotMap0..2 (+0x3C5F8[0..2] light textures from SetLights)
    ListB0, ListB1, ListB2,   // ps +0x1F4[3], sBumpMap0..2 (+0x3C5EC[0..2] special bitmaps 7..9, wrap)
    Count
};

constexpr int kTextureInputCount = static_cast<int>(TextureInputKind::Count);   // 25 sampler entries

enum class FilterMode : uint8_t { Unchanged, Point, Linear, ByQuality };
enum class MipMode : uint8_t { Unchanged, None, Point, Linear, ByQuality };
enum class AddressMode : uint8_t { Unchanged, Wrap, Clamp, Mirror, FromMaterialFlags };

struct TextureInputInfo {
    uint16_t recordOffset;   // field in the pixel-shader record, 0x184 + 4i for material samplers
    TextureInputKind kind;
    FilterMode minFilter;
    FilterMode magFilter;
    MipMode mip;
    AddressMode addrU;
    AddressMode addrV;
    bool setOnEveryBind;     // states set even if the bind reports no change
    const char* name;        // HLSL sampler name proven from 0x00875DB0, "" when none (ps+0x1CC)
};

// Rows from [N pass binding steps 4-6], D3DTnL_Renderer_T1.cpp (0x00855300) and PShaderDecl_Z (0x00875DB0).
// Material samplers: material + 0x9C + 4 * param via ps[0x164+4i] / ps[0x184+4i]; filters by quality +0x10F4
// (min linear/linear/aniso, mag linear, mip point/linear/linear), forced to point when material texture 0 lacks
// flag 4 at +0x20; address from material flags +0x48.
constexpr TextureInputInfo kTextureInputs[kTextureInputCount] = {
    {0x184, TextureInputKind::Material0, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sDiffuse"},
    {0x188, TextureInputKind::Material1, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sEnvmap"},
    {0x18C, TextureInputKind::Material2, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sOcclusion"},
    {0x190, TextureInputKind::Material3, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sNormal"},
    {0x194, TextureInputKind::Material4, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sSpecular"},
    {0x198, TextureInputKind::Material5, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sNormalLocal"},
    {0x19C, TextureInputKind::Material6, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sDirt"},
    {0x1A0, TextureInputKind::Material7, FilterMode::ByQuality, FilterMode::ByQuality, MipMode::ByQuality, AddressMode::FromMaterialFlags, AddressMode::FromMaterialFlags, true, "sAddNormalLocal"},
    {0x1B0, TextureInputKind::ScreenCopy, FilterMode::Unchanged, FilterMode::Unchanged, MipMode::Unchanged, AddressMode::Unchanged, AddressMode::Unchanged, false, "sScreenCopy"},
    {0x1B4, TextureInputKind::ShrunkScreenCopy, FilterMode::Unchanged, FilterMode::Unchanged, MipMode::Unchanged, AddressMode::Unchanged, AddressMode::Unchanged, false, "sShrinkedScreenCopy"},
    {0x1B8, TextureInputKind::ShadowLike, FilterMode::Unchanged, FilterMode::Unchanged, MipMode::Unchanged, AddressMode::Clamp, AddressMode::Clamp, false, "sRadiosityMap"},
    {0x1BC, TextureInputKind::ScreenCopyPoint, FilterMode::Point, FilterMode::Point, MipMode::Unchanged, AddressMode::Mirror, AddressMode::Mirror, false, "sRenderTarget"},
    {0x1C0, TextureInputKind::BitmapPoint, FilterMode::Point, FilterMode::Point, MipMode::None, AddressMode::Unchanged, AddressMode::Unchanged, false, "sShadowMap"},
    {0x1C4, TextureInputKind::Material0Linear, FilterMode::Linear, FilterMode::Linear, MipMode::Point, AddressMode::Unchanged, AddressMode::Unchanged, false, "sDiffuseShadowMap"},
    {0x1C8, TextureInputKind::LinearClamp, FilterMode::Linear, FilterMode::Linear, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, false, "sGlobalCube"},
    {0x1CC, TextureInputKind::Plain1CC, FilterMode::Unchanged, FilterMode::Unchanged, MipMode::Unchanged, AddressMode::Unchanged, AddressMode::Unchanged, false, ""},
    {0x1D0, TextureInputKind::HandleA, FilterMode::Point, FilterMode::Point, MipMode::Unchanged, AddressMode::Unchanged, AddressMode::Unchanged, false, "sZBuffer"},
    {0x1D4, TextureInputKind::HandleB, FilterMode::Point, FilterMode::Point, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, false, "sGBuffer0"},
    {0x1E4, TextureInputKind::PointClamp1E4, FilterMode::Point, FilterMode::Point, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, false, "sLightBuffer"},
    {0x1E8, TextureInputKind::ListA0, FilterMode::Linear, FilterMode::Linear, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, true, "sProjSpotMap0"},
    {0x1EC, TextureInputKind::ListA1, FilterMode::Linear, FilterMode::Linear, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, true, "sProjSpotMap1"},
    {0x1F0, TextureInputKind::ListA2, FilterMode::Linear, FilterMode::Linear, MipMode::None, AddressMode::Clamp, AddressMode::Clamp, true, "sProjSpotMap2"},
    {0x1F4, TextureInputKind::ListB0, FilterMode::ByQuality, FilterMode::Linear, MipMode::Point, AddressMode::Wrap, AddressMode::Wrap, false, "sBumpMap0"},
    {0x1F8, TextureInputKind::ListB1, FilterMode::ByQuality, FilterMode::Linear, MipMode::Point, AddressMode::Wrap, AddressMode::Wrap, false, "sBumpMap1"},
    {0x1FC, TextureInputKind::ListB2, FilterMode::ByQuality, FilterMode::Linear, MipMode::Point, AddressMode::Wrap, AddressMode::Wrap, false, "sBumpMap2"},
};

// Counting (see docs/STATE_MAPPING.md, "Limits that do not fit"):
//   8 material + 12 named inputs (10 single fields + 2 lists of 3) = 20 inputs, 25 sampler entries
//   because the lists have 3 entries each and +0x1C4 re-binds material texture 0.
constexpr int kNamedSingleFieldCount = 11;   // +0x1B0 .. +0x1E4 (includes +0x1C4)
constexpr int kNamedListCount = 2;           // +0x1E8[3], +0x1F4[3]
static_assert(kMaterialSamplerCount + kNamedSingleFieldCount + kNamedListCount * 3 == kTextureInputCount,
              "sampler entry count");
constexpr bool kAllEntriesFitGxmUnits = kTextureInputCount <= kGxmTextureUnits;   // false: 25 > 16
static_assert(!kAllEntriesFitGxmUnits, "documented: not every entry can have its own unit at once");

// Unit assignment. Two numberings exist and they are not the same thing:
//  - the sampler number stored in the pixel-shader record (ps[0x184+4i], the named fields): the register D3DX
//    gave the sampler in the original compiled program (negative = unused);
//  - the texture unit of the translated program: tools/hlsl2cg.py emits `TEXUNITn` (explicit `sN` keeps N, every
//    other sampler gets the lowest free unit in declaration order) and lists name -> unit in the manifest
//    (docs/SHADERS.md section 2); the real unit is read back with sceGxmProgramFindParameterByName +
//    sceGxmProgramParameterGetResourceIndex.
// So the back end binds by sampler NAME; every sampler name in kTextureInputs is established from 0x00875DB0
// (ps+0x1CC is initialised to -1 with no constant name bound).
// Fit: ps_3_0 has 16 sampler registers and GXM has 16 units, and the survey finds at most 8 samplers in any
// translated program (docs/SHADERS.md section 3), so one program never needs more than 16 and the 25 entries are
// never all bound at once.
constexpr int kUnitUnused = -1;

constexpr bool IsMaterialSampler(TextureInputKind k) { return static_cast<int>(k) < kMaterialSamplerCount; }

// Sampler numbers in a record: negative means unused ([N]: "stop at a negative index"; -2 ends lists).
constexpr bool SamplerNumberUsed(int samplerNumber) { return samplerNumber >= 0 && samplerNumber < kGxmTextureUnits; }

}  // namespace fuelgx
