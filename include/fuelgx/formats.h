// fuelgx/formats.h -- Direct3D 9 to GXM state and format mapping for the FUEL port.
//
// Sources per table:
//   [N]  RENDERER_NOTES.md, notes on the original renderer outside this repository (section in brackets)
//   [D]  decompiled code in FUELDecompilation/LIBPC_TNL (function address)
//   [SDK] vitasdk psp2/gxm.h
// "inference" marks a row that is a judgement and not read from one of those.
//
// Host-parsable: all values are plain integers. Under __vita__ the SDK header is included and every
// literal is checked against the SDK enumerator with a static_assert (kGxmChecks below), so a wrong
// number is a compile error on the Vita toolchain. The numbers were read from psp2/gxm.h.
#pragma once

#include <cstddef>
#include <cstdint>

#ifdef __vita__
#include <psp2/gxm.h>
#endif

namespace fuelgx {

// ---------------------------------------------------------------------------------------------
// 0. GXM constants as integers, with a compile-time check against the SDK on the Vita
// ---------------------------------------------------------------------------------------------

// X(local name, value, SDK enumerator)
#define FUELGX_GXM_CONSTANTS(X)                                                                           \
    /* texture formats */                                                                                 \
    X(kTexU1U5U5U5_ARGB, 0x04001000u, SCE_GXM_TEXTURE_FORMAT_U1U5U5U5_ARGB)                               \
    X(kTexU5U6U5_RGB, 0x05001000u, SCE_GXM_TEXTURE_FORMAT_U5U6U5_RGB)                                     \
    X(kTexU4U4U4U4_ARGB, 0x02001000u, SCE_GXM_TEXTURE_FORMAT_U4U4U4U4_ARGB)                               \
    X(kTexU8U8U8U8_ARGB, 0x0C001000u, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ARGB)                               \
    X(kTexU8U8U8U8_ABGR, 0x0C000000u, SCE_GXM_TEXTURE_FORMAT_U8U8U8U8_ABGR)                               \
    X(kTexX8U8U8U8_1RGB, 0x0C005000u, SCE_GXM_TEXTURE_FORMAT_X8U8U8U8_1RGB)                               \
    X(kTexUBC1_ABGR, 0x85000000u, SCE_GXM_TEXTURE_FORMAT_UBC1_ABGR)                                       \
    X(kTexUBC2_ABGR, 0x86000000u, SCE_GXM_TEXTURE_FORMAT_UBC2_ABGR)                                       \
    X(kTexUBC3_ABGR, 0x87000000u, SCE_GXM_TEXTURE_FORMAT_UBC3_ABGR)                                       \
    X(kTexF32_111R, 0x12002000u, SCE_GXM_TEXTURE_FORMAT_F32_111R)                                         \
    X(kTexF16F16F16F16_ABGR, 0x1B000000u, SCE_GXM_TEXTURE_FORMAT_F16F16F16F16_ABGR)                       \
    X(kTexU8_1RRR, 0x00005000u, SCE_GXM_TEXTURE_FORMAT_U8_1RRR)                                           \
    X(kTexU24X8_DS, 0x15001000u, SCE_GXM_TEXTURE_FORMAT_U24X8_DS)                                         \
    X(kTexF32F32_GR, 0x1E000000u, SCE_GXM_TEXTURE_FORMAT_F32F32_GR)                                       \
    /* colour surface formats */                                                                          \
    X(kColU8U8U8U8_ABGR, 0x00000000u, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR)                                 \
    X(kColU8U8U8U8_ARGB, 0x00100000u, SCE_GXM_COLOR_FORMAT_U8U8U8U8_ARGB)                                 \
    X(kColF16F16F16F16_ABGR, 0x01000000u, SCE_GXM_COLOR_FORMAT_F16F16F16F16_ABGR)                         \
    X(kColF32_R, 0x10800000u, SCE_GXM_COLOR_FORMAT_F32_R)                                                 \
    X(kColU5U6U5_RGB, 0x30100000u, SCE_GXM_COLOR_FORMAT_U5U6U5_RGB)                                       \
    /* depth-stencil formats */                                                                           \
    X(kDsS8D24, 0x01266000u, SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24)                                          \
    X(kDsD16, 0x02444000u, SCE_GXM_DEPTH_STENCIL_FORMAT_D16)                                              \
    /* blend */                                                                                           \
    X(kBlendFuncNone, 0u, SCE_GXM_BLEND_FUNC_NONE)                                                        \
    X(kBlendFuncAdd, 1u, SCE_GXM_BLEND_FUNC_ADD)                                                          \
    X(kBlendFuncReverseSubtract, 3u, SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT)                                 \
    X(kBlendFactorOne, 1u, SCE_GXM_BLEND_FACTOR_ONE)                                                      \
    X(kBlendFactorSrcAlpha, 4u, SCE_GXM_BLEND_FACTOR_SRC_ALPHA)                                           \
    X(kBlendFactorOneMinusSrcAlpha, 5u, SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA)                         \
    X(kBlendFactorOneMinusDstColor, 7u, SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR)                         \
    X(kBlendFactorDstAlpha, 8u, SCE_GXM_BLEND_FACTOR_DST_ALPHA)                                           \
    /* colour mask */                                                                                     \
    X(kMaskNone, 0u, SCE_GXM_COLOR_MASK_NONE)                                                             \
    X(kMaskA, 1u, SCE_GXM_COLOR_MASK_A)                                                                   \
    X(kMaskR, 2u, SCE_GXM_COLOR_MASK_R)                                                                   \
    X(kMaskG, 4u, SCE_GXM_COLOR_MASK_G)                                                                   \
    X(kMaskB, 8u, SCE_GXM_COLOR_MASK_B)                                                                   \
    /* depth */                                                                                           \
    X(kDepthNever, 0x00000000u, SCE_GXM_DEPTH_FUNC_NEVER)                                                 \
    X(kDepthLess, 0x00400000u, SCE_GXM_DEPTH_FUNC_LESS)                                                   \
    X(kDepthEqual, 0x00800000u, SCE_GXM_DEPTH_FUNC_EQUAL)                                                 \
    X(kDepthLessEqual, 0x00C00000u, SCE_GXM_DEPTH_FUNC_LESS_EQUAL)                                        \
    X(kDepthGreater, 0x01000000u, SCE_GXM_DEPTH_FUNC_GREATER)                                             \
    X(kDepthNotEqual, 0x01400000u, SCE_GXM_DEPTH_FUNC_NOT_EQUAL)                                          \
    X(kDepthGreaterEqual, 0x01800000u, SCE_GXM_DEPTH_FUNC_GREATER_EQUAL)                                  \
    X(kDepthAlways, 0x01C00000u, SCE_GXM_DEPTH_FUNC_ALWAYS)                                               \
    X(kDepthWriteEnabled, 0x00000000u, SCE_GXM_DEPTH_WRITE_ENABLED)                                       \
    X(kDepthWriteDisabled, 0x00100000u, SCE_GXM_DEPTH_WRITE_DISABLED)                                     \
    /* stencil */                                                                                         \
    X(kStencilNever, 0x00000000u, SCE_GXM_STENCIL_FUNC_NEVER)                                             \
    X(kStencilLess, 0x02000000u, SCE_GXM_STENCIL_FUNC_LESS)                                               \
    X(kStencilEqual, 0x04000000u, SCE_GXM_STENCIL_FUNC_EQUAL)                                             \
    X(kStencilLessEqual, 0x06000000u, SCE_GXM_STENCIL_FUNC_LESS_EQUAL)                                    \
    X(kStencilGreater, 0x08000000u, SCE_GXM_STENCIL_FUNC_GREATER)                                         \
    X(kStencilNotEqual, 0x0A000000u, SCE_GXM_STENCIL_FUNC_NOT_EQUAL)                                      \
    X(kStencilGreaterEqual, 0x0C000000u, SCE_GXM_STENCIL_FUNC_GREATER_EQUAL)                              \
    X(kStencilAlways, 0x0E000000u, SCE_GXM_STENCIL_FUNC_ALWAYS)                                           \
    X(kStencilOpKeep, 0u, SCE_GXM_STENCIL_OP_KEEP)                                                        \
    X(kStencilOpZero, 1u, SCE_GXM_STENCIL_OP_ZERO)                                                        \
    X(kStencilOpReplace, 2u, SCE_GXM_STENCIL_OP_REPLACE)                                                  \
    X(kStencilOpIncr, 3u, SCE_GXM_STENCIL_OP_INCR)                                                        \
    X(kStencilOpDecr, 4u, SCE_GXM_STENCIL_OP_DECR)                                                        \
    X(kStencilOpInvert, 5u, SCE_GXM_STENCIL_OP_INVERT)                                                    \
    X(kStencilOpIncrWrap, 6u, SCE_GXM_STENCIL_OP_INCR_WRAP)                                               \
    X(kStencilOpDecrWrap, 7u, SCE_GXM_STENCIL_OP_DECR_WRAP)                                               \
    X(kTwoSidedDisabled, 0x00000000u, SCE_GXM_TWO_SIDED_DISABLED)                                         \
    X(kTwoSidedEnabled, 0x00000800u, SCE_GXM_TWO_SIDED_ENABLED)                                           \
    /* cull */                                                                                            \
    X(kCullNone, 0u, SCE_GXM_CULL_NONE)                                                                   \
    X(kCullCW, 1u, SCE_GXM_CULL_CW)                                                                       \
    X(kCullCCW, 2u, SCE_GXM_CULL_CCW)                                                                     \
    /* sampler state */                                                                                   \
    X(kFilterPoint, 0u, SCE_GXM_TEXTURE_FILTER_POINT)                                                     \
    X(kFilterLinear, 1u, SCE_GXM_TEXTURE_FILTER_LINEAR)                                                   \
    X(kMipFilterDisabled, 0u, SCE_GXM_TEXTURE_MIP_FILTER_DISABLED)                                        \
    X(kMipFilterEnabled, 0x200u, SCE_GXM_TEXTURE_MIP_FILTER_ENABLED)                                      \
    X(kAddrRepeat, 0u, SCE_GXM_TEXTURE_ADDR_REPEAT)                                                       \
    X(kAddrMirror, 1u, SCE_GXM_TEXTURE_ADDR_MIRROR)                                                       \
    X(kAddrClamp, 2u, SCE_GXM_TEXTURE_ADDR_CLAMP)                                                         \
    X(kAddrClampFullBorder, 5u, SCE_GXM_TEXTURE_ADDR_CLAMP_FULL_BORDER)                                   \
    /* limits */                                                                                          \
    X(kMaxTextureUnits, 16u, SCE_GXM_MAX_TEXTURE_UNITS)                                                   \
    X(kMaxUniformBuffers, 14u, SCE_GXM_MAX_UNIFORM_BUFFERS)                                               \
    X(kMaxVertexAttributes, 16u, SCE_GXM_MAX_VERTEX_ATTRIBUTES)                                           \
    X(kMaxVertexStreams, 16u, SCE_GXM_MAX_VERTEX_STREAMS)

#define FUELGX_DEFINE_CONSTANT(name, value, sdk) constexpr uint32_t name = value;
FUELGX_GXM_CONSTANTS(FUELGX_DEFINE_CONSTANT)
#undef FUELGX_DEFINE_CONSTANT

#ifdef __vita__
#define FUELGX_CHECK_CONSTANT(name, value, sdk) \
    static_assert(static_cast<uint32_t>(sdk) == (value), "fuelgx constant differs from SDK: " #name);
FUELGX_GXM_CONSTANTS(FUELGX_CHECK_CONSTANT)
#undef FUELGX_CHECK_CONSTANT
#endif

// Default ring-buffer sizes from SceGxmContextParams users [SDK], in bytes. There is no uniform
// buffer size parameter in the header (see docs/STATE_MAPPING.md).
constexpr uint32_t kDefaultParameterBufferSize = 16u * 1024u * 1024u;
constexpr uint32_t kDefaultVdmRingBufferSize = 128u * 1024u;
constexpr uint32_t kDefaultVertexRingBufferSize = 2u * 1024u * 1024u;
constexpr uint32_t kDefaultFragmentRingBufferSize = 512u * 1024u;
constexpr uint32_t kDefaultFragmentUsseRingBufferSize = 16u * 1024u;

// ---------------------------------------------------------------------------------------------
// 1. Textures: engine format code to Direct3D format to GXM [N "Textures (0x0084CBD0)"]
// ---------------------------------------------------------------------------------------------

constexpr uint32_t kNoGxmFormat = 0xFFFFFFFFu;   // no direct GXM equivalent (0 is a valid format value)

struct TextureFormatRow {
    uint8_t engineCode;      // bitmap +0x2C
    const char* d3d;         // Direct3D 9 format the original creates
    uint8_t bitsPerPixel;    // 0 for block-compressed
    uint8_t blockBytes;      // bytes per 4x4 block, 0 for non-block formats
    uint32_t gxmFormat;      // SceGxmTextureFormat, or kNoGxmFormat
    bool inference;          // mapping is a judgement
    const char* note;
};

// Value naming: SceGxmTextureFormat reads from the most significant component, like the legacy
// colour-format names in gxm.h (A8R8G8B8 = U8U8U8U8_ARGB), so a D3D format maps to the same letters [SDK].
constexpr TextureFormatRow kTextureFormats[] = {
    {7, "A1R5G5B5", 16, 0, kTexU1U5U5U5_ARGB, false, "legacy name A1R5G5B5 in gxm.h colour formats"},
    {8, "R5G6B5", 16, 0, kTexU5U6U5_RGB, false, ""},
    {10, "A4R4G4B4", 16, 0, kTexU4U4U4U4_ARGB, false, ""},
    {12, "A8R8G8B8", 32, 0, kTexU8U8U8U8_ARGB, false, ""},
    {13, "X8R8G8B8", 32, 0, kTexX8U8U8U8_1RGB, true, "source is 24-bit expanded on upload; alpha forced to 1 by the swizzle"},
    {14, "DXT1", 0, 8, kTexUBC1_ABGR, false, "UBC1; block data is not component-ordered, ABGR is the default swizzle"},
    {15, "DXT3", 0, 16, kTexUBC2_ABGR, false, "UBC2"},
    {16, "DXT5", 0, 16, kTexUBC3_ABGR, false, "UBC3"},
    {17, "DXT5", 0, 16, kTexUBC3_ABGR, false, "UBC3"},
    {20, "R32F", 32, 0, kTexF32_111R, true, "D3D samples (r,1,1,1); swizzle 111R"},
    {23, "A16B16G16R16F", 64, 0, kTexF16F16F16F16_ABGR, false, ""},
    {24, "A32B32G32R32F", 128, 0, kNoGxmFormat, false, "SDK has no 4 x F32 texture format (largest is F32F32)"},
    {26, "L8", 8, 0, kTexU8_1RRR, true, "D3D samples (l,l,l,1); swizzle 1RRR"},
    {30, "DDS file", 0, 0, kNoGxmFormat, false, "whole DDS handed to D3DXCreateTextureFromFileInMemory; pick a row after reading the DDS header"},
};

constexpr size_t kTextureFormatCount = sizeof(kTextureFormats) / sizeof(kTextureFormats[0]);

constexpr const TextureFormatRow* FindTextureFormat(uint8_t engineCode)
{
    for (size_t i = 0; i < kTextureFormatCount; ++i)
        if (kTextureFormats[i].engineCode == engineCode) return &kTextureFormats[i];
    return nullptr;
}

static_assert(FindTextureFormat(14)->gxmFormat == kTexUBC1_ABGR && FindTextureFormat(99) == nullptr, "table lookup");

// Surface formats of the render targets [N "Render targets (0x00837010)"].
struct RenderTargetFormatRow {
    const char* use;          // which target
    const char* d3d;          // original format
    uint32_t gxmColorFormat;  // SceGxmColorFormat, or kNoGxmFormat
    uint32_t gxmTextureFormat;  // format to sample it with
    bool inference;
    const char* note;
};

constexpr RenderTargetFormatRow kRenderTargetFormats[] = {
    // Display buffers: the only display pixel format in the SDK is A8B8G8R8 (psp2common/display.h), so the
    // buffer that is scanned out must be ABGR; ARGB there would swap red and blue.
    {"back buffer = display buffers", "A8R8G8B8", kColU8U8U8U8_ABGR, kTexU8U8U8U8_ABGR, false, "SDK display.h has only A8B8G8R8; docs/RENDER_GRAPH.md T01"},
    // Other 8-bit targets: ARGB keeps the D3D letters (inference). Open: use ABGR for all of them so a
    // copy from the display buffer needs no channel swap (docs/RENDER_GRAPH.md open question 15).
    {"main / screen copy / shrunk copy (non-HDR), bloom (HDR and non-HDR)", "A8R8G8B8", kColU8U8U8U8_ARGB, kTexU8U8U8U8_ARGB, true, "channel order of non-display targets is a choice"},
    {"post-effect pair", "X8R8G8B8", kColU8U8U8U8_ARGB, kTexX8U8U8U8_1RGB, true, "SDK has no X8 colour format; alpha written but ignored when sampled"},
    {"main / screen copy / shrunk copy / adapted luminance (HDR)", "A16B16G16R16F", kColF16F16F16F16_ABGR, kTexF16F16F16F16_ABGR, false, "render speed not tested"},
    {"adapted luminance 1x1, measure luminance (HDR)", "R32F", kColF32_R, kTexF32_111R, true, ""},
};

// Depth-stencil surfaces [N "Device initialisation" and "Render targets"].
struct DepthFormatRow {
    const char* d3d;
    uint32_t gxmFormat;
    bool inference;
    const char* note;
};

constexpr DepthFormatRow kDepthFormats[] = {
    {"D24S8", kDsS8D24, false, "preferred depth format at device creation"},
    {"D16", kDsD16, false, "default / fallback"},
    {"D24X8", kDsS8D24, true, "render-target bitmaps; the SDK has no depth-only 24-bit format, so the stencil bits go unused"},
};

// ---------------------------------------------------------------------------------------------
// 2. Sampler state (set on the SceGxmTexture, not on a sampler object) [N pass binding]
// ---------------------------------------------------------------------------------------------

enum class D3dTexFilter : uint8_t { Point = 1, Linear = 2, Anisotropic = 3 };   // D3DTEXF_* (D3D9 headers)

struct GxmSamplerFilter {
    uint32_t minFilter;   // SceGxmTextureFilter
    uint32_t magFilter;
    uint32_t mipFilter;   // SceGxmTextureMipFilter
};

// D3D9 min/mag/mip to GXM. Anisotropic has no GXM equivalent in gxm.h (no anisotropy setter), so it
// becomes linear. A point mip filter and a linear mip filter both become "mip enabled": the header
// has only DISABLED / ENABLED for the mip filter and gives no way to pick the nearest mip level
// (SceGxmTextureFilter has MIPMAP_POINT / MIPMAP_LINEAR; their use for that is inference).
constexpr uint32_t FilterToGxm(D3dTexFilter f)
{
    return f == D3dTexFilter::Point ? kFilterPoint : kFilterLinear;
}

constexpr GxmSamplerFilter SamplerFilterToGxm(D3dTexFilter minF, D3dTexFilter magF, bool mipEnabled)
{
    return {FilterToGxm(minF), FilterToGxm(magF), mipEnabled ? kMipFilterEnabled : kMipFilterDisabled};
}

// Added to the mip bias of every texture, in levels.
constexpr float kExtraLodBias = 0.0f;
// D3D mip bias in levels -> sceGxmTextureSetLodBias: six bits, 31 = none, eight steps per level. Not verifiable in
// Vita3K, which ignores the value; console check pending (docs/CONVENTIONS_CHECK.md C5).
constexpr uint32_t LodBiasToGxm(float bias)
{
    const float raw = 31.5f + 8.0f * bias;
    return raw <= 0.0f ? 0u : (raw >= 63.0f ? 63u : static_cast<uint32_t>(raw));
}
static_assert(LodBiasToGxm(0.0f) == 31u && LodBiasToGxm(-1.0f) == 23u && LodBiasToGxm(-2.0f) == 15u &&
              LodBiasToGxm(-9.0f) == 0u && LodBiasToGxm(9.0f) == 63u, "mip bias");

// Material address mode from material flags +0x48 [D 0x00855300]: border (0x400 / 0x800) wins over
// clamp (0x100 / 0x200), else wrap. D3DTADDRESS_BORDER uses the default border colour 0 (no
// D3DSAMP_BORDERCOLOR call exists in the decompiled renderer). gxm.h has no border-colour setter:
// CLAMP_FULL_BORDER is the closest mode (inference; its border colour is unverified).
constexpr uint32_t MaterialAddressU(uint32_t materialFlags)
{
    return (materialFlags & 0x400u) ? kAddrClampFullBorder : (materialFlags & 0x100u) ? kAddrClamp : kAddrRepeat;
}

constexpr uint32_t MaterialAddressV(uint32_t materialFlags)
{
    return (materialFlags & 0x800u) ? kAddrClampFullBorder : (materialFlags & 0x200u) ? kAddrClamp : kAddrRepeat;
}

// ---------------------------------------------------------------------------------------------
// 3. Blend modes [N "Blend modes (0x00856160)"], [D 0x00856160]
// ---------------------------------------------------------------------------------------------

enum class BlendMode : uint8_t {
    SrcAlphaInvSrcAlpha = 0,   // no flag: ADD, SRCALPHA, INVSRCALPHA
    SrcAlphaOne = 1,           // flag 0x1000: ADD, SRCALPHA, ONE
    DstAlphaOne = 2,           // flag 0x4000: ADD, DESTALPHA, ONE
    SrcAlphaOneRevSub = 3,     // flag 0x2000: REVSUBTRACT, SRCALPHA, ONE
    Screen = 4,                // no flag of the game: ADD, INVDESTCOLOR, ONE (additive cards of directbb=1)
    Premultiplied = 5,         // no flag of the game: ADD, ONE, INVSRCALPHA (blended meshes of directbb=1)
    Smoke = 6                  // no flag of the game: ADD, INVDESTCOLOR, INVSRCALPHA (camp smoke of directbb=1, smoke_tone.h)
};

constexpr int kBlendModeCount = 7;

// Priority exactly as in 0x00856160: 0x1000, then 0x4000, then 0x2000, else the default.
constexpr BlendMode DecodeBlendMode(uint32_t materialFlags)
{
    return (materialFlags & 0x1000u) ? BlendMode::SrcAlphaOne
         : (materialFlags & 0x4000u) ? BlendMode::DstAlphaOne
         : (materialFlags & 0x2000u) ? BlendMode::SrcAlphaOneRevSub
                                     : BlendMode::SrcAlphaInvSrcAlpha;
}

// Plain mirror of SceGxmBlendInfo (4 bytes). Direct3D 9 applies the same function and factors to
// alpha (the renderer never sets SEPARATEALPHABLENDENABLE; D3DRS_SRCBLENDALPHA does not appear in the
// decompiled code), so alpha repeats colour.
struct BlendInfoValues {
    uint8_t colorMask;
    uint8_t colorFunc, alphaFunc;
    uint8_t colorSrc, colorDst;
    uint8_t alphaSrc, alphaDst;
};

constexpr BlendInfoValues MakeBlend(uint8_t mask, uint32_t func, uint32_t src, uint32_t dst)
{
    return {mask, static_cast<uint8_t>(func), static_cast<uint8_t>(func), static_cast<uint8_t>(src),
            static_cast<uint8_t>(dst), static_cast<uint8_t>(src), static_cast<uint8_t>(dst)};
}

constexpr uint8_t kMaskAll = kMaskR | kMaskG | kMaskB | kMaskA;

// Blend factors and function for the four modes (colour mask filled in by the caller).
constexpr BlendInfoValues BlendValues(BlendMode m, uint8_t colorMask)
{
    return m == BlendMode::SrcAlphaInvSrcAlpha ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorSrcAlpha, kBlendFactorOneMinusSrcAlpha)
         : m == BlendMode::SrcAlphaOne         ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorSrcAlpha, kBlendFactorOne)
         : m == BlendMode::DstAlphaOne         ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorDstAlpha, kBlendFactorOne)
         : m == BlendMode::Screen              ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorOneMinusDstColor, kBlendFactorOne)
         : m == BlendMode::Premultiplied       ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorOne, kBlendFactorOneMinusSrcAlpha)
         : m == BlendMode::Smoke               ? MakeBlend(colorMask, kBlendFuncAdd, kBlendFactorOneMinusDstColor, kBlendFactorOneMinusSrcAlpha)
                                               : MakeBlend(colorMask, kBlendFuncReverseSubtract, kBlendFactorSrcAlpha, kBlendFactorOne);
}

// Blending off (flag 0x10 clear) with a colour mask: function NONE, factors ZERO is not required by
// the header; pass a blend info with colorFunc/alphaFunc = NONE so the mask still applies
// (inference: SceGxmBlendInfo with NONE functions disables blending but keeps colorMask).
constexpr BlendInfoValues NoBlend(uint8_t colorMask)
{
    return {colorMask, static_cast<uint8_t>(kBlendFuncNone), static_cast<uint8_t>(kBlendFuncNone), 0, 0, 0, 0};
}

// Fragment-program variants per shader: blend (4 modes + off) x colour mask (RGB bit, A bit) = 20
// worst case; the notes' "up to four" counts blend modes only. Which masks the game really uses is not known.
constexpr int kFragmentBlendVariants = kBlendModeCount + 1;
constexpr int kFragmentMaskVariants = 4;
constexpr int kFragmentVariantsPerShader = kFragmentBlendVariants * kFragmentMaskVariants;

constexpr int FragmentVariantIndex(bool blendEnabled, BlendMode m, uint32_t packedFlags)
{
    return (blendEnabled ? 1 + static_cast<int>(m) : 0) * kFragmentMaskVariants + static_cast<int>((packedFlags >> 2) & 3u);
}

// ---------------------------------------------------------------------------------------------
// 4. Packed render flags (0x00858810, 16 bit, default 0x8F) [N "Packed render flags"], [D 0x00858810]
// ---------------------------------------------------------------------------------------------

namespace flag {
constexpr uint16_t kDepthTest = 0x0001;
constexpr uint16_t kDepthWrite = 0x0002;
constexpr uint16_t kColorRGB = 0x0004;
constexpr uint16_t kColorAlpha = 0x0008;
constexpr uint16_t kBlend = 0x0010;
constexpr uint16_t kAlphaTestOff = 0x0020;     // inverted: alpha test is ON when clear
constexpr uint16_t kAlphaRef80 = 0x0040;       // reference 0x80 instead of 0
constexpr uint16_t kCullCCW = 0x0080;
constexpr uint16_t kCullCW = 0x0100;           // only when kCullCCW is clear
constexpr uint16_t kStencil = 0x0800;
constexpr uint16_t kDepthGreaterEqual = 0x2000; // shadow-map pass: GREATEREQUAL instead of LESSEQUAL
constexpr uint16_t kCubeMapMarker = 0x4000;    // profiler event only, no state
constexpr uint16_t kDefault = 0x008F;
}  // namespace flag

// Cull state of a mesh draw from material flags +0x48 [D 0x00848880, 0x00844ED0]: opaque materials draw with
// 0x8F (CULL_CCW), or 0x0F when bit 0x8000 marks them two-sided; blended materials (bit 0x20) draw with
// 0x1D / 0x1F, i.e. without culling.
constexpr uint32_t kMaterialTwoSided = 0x8000u;
constexpr uint32_t kMaterialBlended = 0x0020u;

// Groups with this material bit are never drawn: both mesh draw loops skip them (0x00835BCE, 0x00873005). They are the
// plain coloured stand-ins (roof planes, boxes) inside the building meshes.
constexpr uint32_t kMaterialNotDrawn = 0x0080u;

constexpr bool MaterialIsDrawn(uint32_t materialFlags)
{
    return (materialFlags & kMaterialNotDrawn) == 0u;
}

constexpr bool MaterialDrawsTwoSided(uint32_t materialFlags)
{
    return (materialFlags & (kMaterialTwoSided | kMaterialBlended)) != 0u;
}

constexpr uint16_t WithMaterialCull(uint16_t renderFlags, uint32_t materialFlags)
{
    return MaterialDrawsTwoSided(materialFlags)
               ? static_cast<uint16_t>(renderFlags & ~static_cast<uint32_t>(flag::kCullCCW | flag::kCullCW))
               : renderFlags;
}

static_assert(flag::kDefault == (flag::kDepthTest | flag::kDepthWrite | flag::kColorRGB | flag::kColorAlpha | flag::kCullCCW),
              "default packed flags [N]");

struct RenderFlagsDecoded {
    uint32_t depthFunc;        // SceGxmDepthFunc; ALWAYS when the depth test is off
    uint32_t depthWrite;       // SceGxmDepthWriteMode; disabled when the test is off
    uint32_t cullMode;         // SceGxmCullMode before any y-flip correction
    uint8_t colorMask;         // SceGxmColorMask bits
    bool blendEnable;
    bool alphaTestEnable;
    uint8_t alphaRef;          // 0 or 0x80
    bool stencilEnable;
};

constexpr uint8_t ColorMaskFromFlags(uint32_t f)
{
    return static_cast<uint8_t>(((f & flag::kColorRGB) ? (kMaskR | kMaskG | kMaskB) : 0u) | ((f & flag::kColorAlpha) ? kMaskA : 0u));
}

// Depth write is ANDed with depth test: Direct3D 9 does not write depth while ZENABLE is off, GXM's
// ALWAYS function with write enabled would (inference from D3D9 semantics, not from the code).
constexpr RenderFlagsDecoded DecodeRenderFlags(uint32_t f)
{
    return {
        (f & flag::kDepthTest) ? ((f & flag::kDepthGreaterEqual) ? kDepthGreaterEqual : kDepthLessEqual) : kDepthAlways,
        ((f & flag::kDepthTest) && (f & flag::kDepthWrite)) ? kDepthWriteEnabled : kDepthWriteDisabled,
        (f & flag::kCullCCW) ? kCullCCW : (f & flag::kCullCW) ? kCullCW : kCullNone,
        ColorMaskFromFlags(f),
        (f & flag::kBlend) != 0,
        (f & flag::kAlphaTestOff) == 0,
        static_cast<uint8_t>((f & flag::kAlphaRef80) ? 0x80 : 0),
        (f & flag::kStencil) != 0,
    };
}

// Culling: the draw's winding is reversed when the projection is y-flipped (docs/STATE_MAPPING.md,
// section "Half-pixel offset, depth range, clip space"); swap CW and CCW in that case.
constexpr uint32_t CullForGxm(uint32_t cullMode, bool yFlipped)
{
    return !yFlipped ? cullMode : cullMode == kCullCCW ? kCullCW : cullMode == kCullCW ? kCullCCW : cullMode;
}

static_assert(DecodeRenderFlags(flag::kDefault).depthFunc == kDepthLessEqual, "default flags");
static_assert(DecodeRenderFlags(flag::kDefault).cullMode == kCullCCW, "default flags");
static_assert(DecodeRenderFlags(flag::kDefault).alphaTestEnable && DecodeRenderFlags(flag::kDefault).alphaRef == 0, "default flags");
static_assert(DecodeRenderFlags(flag::kDefault).colorMask == kMaskAll, "default flags");

// ---------------------------------------------------------------------------------------------
// 5. Alpha test: not GXM state, a `discard` in the fragment program (fuel-tools/docs/VITA_PORT.md)
// ---------------------------------------------------------------------------------------------

// D3DCMP_* values (D3D9 headers). The renderer sets ALPHAFUNC once, to GREATER (0x00838160),
// and only ALPHAREF 0 / 0x80 and ALPHATESTENABLE afterwards [D 0x00858810], so func is always GREATER.
enum class D3dCmp : uint8_t { Never = 1, Less = 2, Equal = 3, LessEqual = 4, Greater = 5, NotEqual = 6, GreaterEqual = 7, Always = 8 };

// One float4 uniform of every fragment program that can alpha-test: x = reference as byte 0..255,
// y = D3dCmp function, z = 1 when the test is enabled, w unused. The shader compares
// floor(alpha * 255 + 0.5) with x using function y (inference: reproduces the 8-bit compare of D3D9;
// the exact rounding of the original hardware is not known).
struct AlphaTestUniform {
    float refByte;
    float func;
    float enable;
    float unused;
};

constexpr AlphaTestUniform MakeAlphaTest(uint32_t packedFlags)
{
    return {(packedFlags & flag::kAlphaRef80) ? 128.0f : 0.0f, static_cast<float>(D3dCmp::Greater),
            (packedFlags & flag::kAlphaTestOff) ? 0.0f : 1.0f, 0.0f};
}

// ---------------------------------------------------------------------------------------------
// 6. Stencil [N "Default state after device creation", "Pass-kind transition"], [D 0x00838160,
//    0x00877090, 0x00877150]
// ---------------------------------------------------------------------------------------------

// Direct3D 9 enumerations (D3D9 headers; the decompiled code uses the symbolic names).
enum class D3dStencilOp : uint8_t { Keep = 1, Zero = 2, Replace = 3, IncrSat = 4, DecrSat = 5, Invert = 6, Incr = 7, Decr = 8 };

// D3DSTENCILOP_INCR / DECR (7 / 8) wrap; the saturating forms are INCRSAT / DECRSAT. The renderer
// uses INCR and DECR, so the GXM operation is the _WRAP one.
constexpr uint32_t StencilOpToGxm(D3dStencilOp op)
{
    return op == D3dStencilOp::Keep ? kStencilOpKeep : op == D3dStencilOp::Zero ? kStencilOpZero
         : op == D3dStencilOp::Replace ? kStencilOpReplace : op == D3dStencilOp::IncrSat ? kStencilOpIncr
         : op == D3dStencilOp::DecrSat ? kStencilOpDecr : op == D3dStencilOp::Invert ? kStencilOpInvert
         : op == D3dStencilOp::Incr ? kStencilOpIncrWrap : kStencilOpDecrWrap;
}

constexpr uint32_t CmpToStencilFunc(D3dCmp c)
{
    return c == D3dCmp::Never ? kStencilNever : c == D3dCmp::Less ? kStencilLess : c == D3dCmp::Equal ? kStencilEqual
         : c == D3dCmp::LessEqual ? kStencilLessEqual : c == D3dCmp::Greater ? kStencilGreater
         : c == D3dCmp::NotEqual ? kStencilNotEqual : c == D3dCmp::GreaterEqual ? kStencilGreaterEqual : kStencilAlways;
}

constexpr uint32_t CmpToDepthFunc(D3dCmp c)
{
    return c == D3dCmp::Never ? kDepthNever : c == D3dCmp::Less ? kDepthLess : c == D3dCmp::Equal ? kDepthEqual
         : c == D3dCmp::LessEqual ? kDepthLessEqual : c == D3dCmp::Greater ? kDepthGreater
         : c == D3dCmp::NotEqual ? kDepthNotEqual : c == D3dCmp::GreaterEqual ? kDepthGreaterEqual : kDepthAlways;
}

struct StencilFace {
    uint32_t func;     // SceGxmStencilFunc
    uint32_t failOp;   // SceGxmStencilOp
    uint32_t zfailOp;
    uint32_t passOp;
};

struct StencilState {
    bool twoSided;
    uint8_t ref;
    uint8_t compareMask;
    uint8_t writeMask;
    StencilFace front;   // Direct3D clockwise set (the base STENCIL* states)
    StencilFace back;    // Direct3D counter-clockwise set (CCW_STENCIL* states)
    uint32_t depthFunc;  // SceGxmDepthFunc set together with the stencil state (0 when unchanged)
};

constexpr StencilFace MirrorFaceOps(const StencilFace& f)
{
    // DECR <-> INCR on z-fail / pass; keep stays keep. "mirror image" per [N default state] (inference
    // for the exact operation pairing).
    auto flip = [](uint32_t op) {
        return op == kStencilOpIncrWrap ? kStencilOpDecrWrap : op == kStencilOpDecrWrap ? kStencilOpIncrWrap : op;
    };
    return {kStencilAlways, f.failOp, flip(f.zfailOp), flip(f.passOp)};
}

// Shadow-volume stencil set-up on entering pass kind 0xE (0x00877090): func ALWAYS; z-fail DECR and
// pass KEEP when the capability byte +0x3CBE4 is set, else z-fail KEEP and pass INCR; two-sided =
// byte +0x3CBDB; Z func LESS. Reference 1 and masks 0xFF from the default state (0x00838160).
constexpr StencilState StencilShadowVolumeEnter(bool zfailMode, bool twoSided)
{
    const StencilFace front = {kStencilAlways, kStencilOpKeep,
                               zfailMode ? kStencilOpDecrWrap : kStencilOpKeep,
                               zfailMode ? kStencilOpKeep : kStencilOpIncrWrap};
    return {twoSided, 1, 0xFF, 0xFF, front, MirrorFaceOps(front), kDepthLess};
}

// Leaving kind 0xE (0x00877150): two-sided off, func LESSEQUAL, pass KEEP, Z func LESSEQUAL; z-fail
// left as the entry set it (not repeated here: zfailOp KEEP is a placeholder, callers keep the old value).
constexpr StencilState StencilShadowVolumeLeave()
{
    const StencilFace front = {kStencilLessEqual, kStencilOpKeep, kStencilOpKeep, kStencilOpKeep};
    return {false, 1, 0xFF, 0xFF, front, front, kDepthLessEqual};
}

// Default state after device creation (0x00838160): ref 1, masks 0xFF, fail KEEP, z-fail / pass as in
// the shadow-volume entry. The stencil function is not stated in [N]; ALWAYS is the Direct3D 9 default
// (inference).
constexpr StencilState StencilDefault(bool zfailMode, bool twoSided)
{
    StencilState s = StencilShadowVolumeEnter(zfailMode, twoSided);
    s.depthFunc = 0;
    return s;
}

// Colour-write mask with the blend state is in SceGxmBlendInfo.colorMask; stencil write mask,
// reference and compare mask are 8-bit in GXM (D3D passes 0xFFFFFFFF: truncated to 0xFF).

// ---------------------------------------------------------------------------------------------
// 7. States with no GXM equivalent that the renderer sets (details in docs/STATE_MAPPING.md)
// ---------------------------------------------------------------------------------------------

enum class UnmappedState : uint8_t {
    AlphaTest,          // discard in fragment program (section 5)
    ClipPlanes,         // ClipPlaneConstant_Z sets two user planes: CLIPPLANEENABLE bit0|bit1
    FixedFunctionFog,   // only FOGVERTEXMODE = NONE is ever set; nothing to map
    PointSprites,       // not set anywhere in the decompiled renderer
    SrgbWrite,          // not set anywhere in the decompiled renderer
    FillModeWireframe,  // FILLMODE 2 (wireframe) debug switch (0x00A7D340 & 2); sceGxmSetFrontPolygonMode exists
    SlopeDepthBias,     // DEPTHBIAS / SLOPESCALEDEPTHBIAS set to 0 only (0x00877150)
    MultisampleAA       // MULTISAMPLEANTIALIAS = TRUE at start-up; the back buffer is not multisampled (inference)
};

}  // namespace fuelgx
