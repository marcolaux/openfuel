// GxmRenderer: life cycle, frame begin / end, clear, the stub registry, camera viewport application, frustum queries
// (Virtual16 / Virtual17), debug font initialisation (Virtual77), and remaining draw stubs.
#include <assert.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>

#include "camera_scatter.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_postfx.h"
#include "fuelgx/gxm_targets.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"
#include "uniform_layout.h"

namespace fuelgx
{

// Raw symbols compiled in src/gxm_uniforms.cpp (with FUELGX_UNIFORMS_TU=1).
void SetEngineHandleResolverRaw(EngineHandleResolver resolver);
namespace gxm
{
void SetViewportDerivedConstantsRaw(float a, float b, float c, float d, float e);
} // namespace gxm

namespace
{

// ---- Wrapped engine handle resolver & built-in 8x8 ASCII debug font (Virtual77) -------------------------------------
constexpr uint32_t kBuiltinFontBitmapHandle = 0x7F5A4654u;
constexpr uint32_t kBuiltinFontTexW = 128u;
constexpr uint32_t kBuiltinFontTexH = 64u;
constexpr uint32_t kBuiltinBitmapBytes = 0x30u;
constexpr uint32_t kBuiltinMaterialBytes = 0xC0u;

EngineHandleResolver g_userResolver = nullptr;
uint32_t g_debugFontHandle = 0;
bool g_builtinFontBuilt = false;

alignas(16) uint32_t g_builtinFontPixels[kBuiltinFontTexW * kBuiltinFontTexH];
alignas(16) uint8_t g_builtinFontBitmap[kBuiltinBitmapBytes];
alignas(16) uint8_t g_builtinFontMaterial[kBuiltinMaterialBytes];
FontGlyph g_builtinFontGlyphs[256];

// Renderer frustum floats +0x124C..+0x125C (read by Virtual16; 0x00651770 updates [0,1,3,4] from SetupViewport).
float g_frustumParams[5] = {0.0f, 0.0f, 0.0f, 0.0f, 0.0f};

// Stored renderer motion-blur floats +0x1148..+0x1154 (a, b, c, e; SetupViewport(0) supplies rec.field1DC as d).
float g_vpDerivedA = uniform::kDefaultViewportA;
float g_vpDerivedB = uniform::kDefaultViewportB;
float g_vpDerivedC = uniform::kDefaultViewportC;
float g_vpDerivedE = uniform::kDefaultViewportE;

void* ResolveEngineHandleForHooks(uint32_t handle)
{
    return const_cast<void*>(gxm::ResolveEngineHandle(handle));
}

void* DispatchEngineHandleResolver(uint32_t handle)
{
    if (handle == kBuiltinFontBitmapHandle && g_builtinFontBuilt)
        return g_builtinFontBitmap;
    return (g_userResolver && handle) ? g_userResolver(handle) : nullptr;
}

void PutU16(uint8_t* dst, uint32_t off, uint16_t v) { memcpy(dst + off, &v, 2); }
void PutI16(uint8_t* dst, uint32_t off, int16_t v) { memcpy(dst + off, &v, 2); }
void PutU32(uint8_t* dst, uint32_t off, uint32_t v) { memcpy(dst + off, &v, 4); }
void PutI32(uint8_t* dst, uint32_t off, int32_t v) { memcpy(dst + off, &v, 4); }
void PutF32(uint8_t* dst, uint32_t off, float v) { memcpy(dst + off, &v, 4); }

// Clean, self-contained 8x8 monospace bitmap font for printable ASCII 32..126 (bit 7 = leftmost pixel col 0).
const uint8_t kAscii8x8[95][8] = {
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // 32 ' '
    {0x30, 0x30, 0x30, 0x30, 0x30, 0x00, 0x30, 0x00}, // 33 '!'
    {0x6C, 0x6C, 0x48, 0x00, 0x00, 0x00, 0x00, 0x00}, // 34 '"'
    {0x6C, 0x6C, 0xFE, 0x6C, 0xFE, 0x6C, 0x6C, 0x00}, // 35 '#'
    {0x30, 0x7E, 0xC0, 0x7C, 0x06, 0xFC, 0x30, 0x00}, // 36 '$'
    {0xC6, 0xCC, 0x18, 0x30, 0x60, 0xCC, 0x86, 0x00}, // 37 '%'
    {0x38, 0x6C, 0x38, 0x76, 0xDC, 0xCC, 0x76, 0x00}, // 38 '&'
    {0x30, 0x30, 0x60, 0x00, 0x00, 0x00, 0x00, 0x00}, // 39 '\''
    {0x18, 0x30, 0x60, 0x60, 0x60, 0x30, 0x18, 0x00}, // 40 '('
    {0x60, 0x30, 0x18, 0x18, 0x18, 0x30, 0x60, 0x00}, // 41 ')'
    {0x00, 0x66, 0x3C, 0xFF, 0x3C, 0x66, 0x00, 0x00}, // 42 '*'
    {0x00, 0x30, 0x30, 0xFC, 0x30, 0x30, 0x00, 0x00}, // 43 '+'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x60}, // 44 ','
    {0x00, 0x00, 0x00, 0xFC, 0x00, 0x00, 0x00, 0x00}, // 45 '-'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x30, 0x30, 0x00}, // 46 '.'
    {0x06, 0x0C, 0x18, 0x30, 0x60, 0xC0, 0x80, 0x00}, // 47 '/'
    {0x7C, 0xC6, 0xCE, 0xD6, 0xE6, 0xC6, 0x7C, 0x00}, // 48 '0'
    {0x30, 0x70, 0x30, 0x30, 0x30, 0x30, 0xFC, 0x00}, // 49 '1'
    {0x7C, 0xC6, 0x06, 0x3C, 0x60, 0xC0, 0xFE, 0x00}, // 50 '2'
    {0x7C, 0xC6, 0x06, 0x3C, 0x06, 0xC6, 0x7C, 0x00}, // 51 '3'
    {0x1C, 0x3C, 0x6C, 0xCC, 0xFE, 0x0C, 0x1E, 0x00}, // 52 '4'
    {0xFE, 0xC0, 0xFC, 0x06, 0x06, 0xC6, 0x7C, 0x00}, // 53 '5'
    {0x3C, 0x60, 0xC0, 0xFC, 0xC6, 0xC6, 0x7C, 0x00}, // 54 '6'
    {0xFE, 0xC6, 0x0C, 0x18, 0x30, 0x30, 0x30, 0x00}, // 55 '7'
    {0x7C, 0xC6, 0xC6, 0x7C, 0xC6, 0xC6, 0x7C, 0x00}, // 56 '8'
    {0x7C, 0xC6, 0xC6, 0x7E, 0x06, 0x0C, 0x78, 0x00}, // 57 '9'
    {0x00, 0x30, 0x30, 0x00, 0x00, 0x30, 0x30, 0x00}, // 58 ':'
    {0x00, 0x30, 0x30, 0x00, 0x00, 0x30, 0x30, 0x60}, // 59 ';'
    {0x0C, 0x18, 0x30, 0x60, 0x30, 0x18, 0x0C, 0x00}, // 60 '<'
    {0x00, 0x00, 0xFC, 0x00, 0xFC, 0x00, 0x00, 0x00}, // 61 '='
    {0x60, 0x30, 0x18, 0x0C, 0x18, 0x30, 0x60, 0x00}, // 62 '>'
    {0x7C, 0xC6, 0x0C, 0x18, 0x18, 0x00, 0x18, 0x00}, // 63 '?'
    {0x7C, 0xC6, 0xDE, 0xDE, 0xDE, 0xC0, 0x78, 0x00}, // 64 '@'
    {0x38, 0x6C, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0x00}, // 65 'A'
    {0xFC, 0xC6, 0xC6, 0xFC, 0xC6, 0xC6, 0xFC, 0x00}, // 66 'B'
    {0x7C, 0xC6, 0xC0, 0xC0, 0xC0, 0xC6, 0x7C, 0x00}, // 67 'C'
    {0xF8, 0xCC, 0xC6, 0xC6, 0xC6, 0xCC, 0xF8, 0x00}, // 68 'D'
    {0xFE, 0xC0, 0xC0, 0xFC, 0xC0, 0xC0, 0xFE, 0x00}, // 69 'E'
    {0xFE, 0xC0, 0xC0, 0xFC, 0xC0, 0xC0, 0xC0, 0x00}, // 70 'F'
    {0x7C, 0xC6, 0xC0, 0xCE, 0xC6, 0xC6, 0x7E, 0x00}, // 71 'G'
    {0xC6, 0xC6, 0xC6, 0xFE, 0xC6, 0xC6, 0xC6, 0x00}, // 72 'H'
    {0x7E, 0x18, 0x18, 0x18, 0x18, 0x18, 0x7E, 0x00}, // 73 'I'
    {0x1E, 0x06, 0x06, 0x06, 0xC6, 0xC6, 0x7C, 0x00}, // 74 'J'
    {0xC6, 0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0xC6, 0x00}, // 75 'K'
    {0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xC0, 0xFE, 0x00}, // 76 'L'
    {0xC6, 0xEE, 0xFE, 0xD6, 0xC6, 0xC6, 0xC6, 0x00}, // 77 'M'
    {0xC6, 0xE6, 0xF6, 0xDE, 0xCE, 0xC6, 0xC6, 0x00}, // 78 'N'
    {0x7C, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 79 'O'
    {0xFC, 0xC6, 0xC6, 0xFC, 0xC0, 0xC0, 0xC0, 0x00}, // 80 'P'
    {0x7C, 0xC6, 0xC6, 0xC6, 0xD6, 0xDE, 0x7C, 0x06}, // 81 'Q'
    {0xFC, 0xC6, 0xC6, 0xFC, 0xD8, 0xCC, 0xC6, 0x00}, // 82 'R'
    {0x7C, 0xC6, 0xC0, 0x7C, 0x06, 0xC6, 0x7C, 0x00}, // 83 'S'
    {0xFE, 0x18, 0x18, 0x18, 0x18, 0x18, 0x18, 0x00}, // 84 'T'
    {0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 85 'U'
    {0xC6, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x10, 0x00}, // 86 'V'
    {0xC6, 0xC6, 0xC6, 0xD6, 0xFE, 0xEE, 0xC6, 0x00}, // 87 'W'
    {0xC6, 0xC6, 0x6C, 0x38, 0x6C, 0xC6, 0xC6, 0x00}, // 88 'X'
    {0xC6, 0xC6, 0x6C, 0x38, 0x18, 0x18, 0x18, 0x00}, // 89 'Y'
    {0xFE, 0x06, 0x0C, 0x18, 0x30, 0x60, 0xFE, 0x00}, // 90 'Z'
    {0x78, 0x60, 0x60, 0x60, 0x60, 0x60, 0x78, 0x00}, // 91 '['
    {0xC0, 0x60, 0x30, 0x18, 0x0C, 0x06, 0x02, 0x00}, // 92 '\\'
    {0x78, 0x18, 0x18, 0x18, 0x18, 0x18, 0x78, 0x00}, // 93 ']'
    {0x10, 0x38, 0x6C, 0xC6, 0x00, 0x00, 0x00, 0x00}, // 94 '^'
    {0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0xFF}, // 95 '_'
    {0x30, 0x30, 0x18, 0x00, 0x00, 0x00, 0x00, 0x00}, // 96 '`'
    {0x00, 0x00, 0x78, 0x0C, 0x7C, 0xCC, 0x76, 0x00}, // 97 'a'
    {0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xC6, 0xFC, 0x00}, // 98 'b'
    {0x00, 0x00, 0x7C, 0xC6, 0xC0, 0xC6, 0x7C, 0x00}, // 99 'c'
    {0x06, 0x06, 0x7E, 0xC6, 0xC6, 0xC6, 0x7E, 0x00}, // 100 'd'
    {0x00, 0x00, 0x7C, 0xC6, 0xFE, 0xC0, 0x7C, 0x00}, // 101 'e'
    {0x1C, 0x36, 0x30, 0x78, 0x30, 0x30, 0x30, 0x00}, // 102 'f'
    {0x00, 0x00, 0x7E, 0xC6, 0xC6, 0x7E, 0x06, 0x7C}, // 103 'g'
    {0xC0, 0xC0, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0x00}, // 104 'h'
    {0x18, 0x00, 0x38, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 105 'i'
    {0x06, 0x00, 0x0E, 0x06, 0x06, 0xC6, 0xC6, 0x7C}, // 106 'j'
    {0xC0, 0xC0, 0xCC, 0xD8, 0xF0, 0xD8, 0xCC, 0x00}, // 107 'k'
    {0x38, 0x18, 0x18, 0x18, 0x18, 0x18, 0x3C, 0x00}, // 108 'l'
    {0x00, 0x00, 0xEC, 0xFE, 0xD6, 0xC6, 0xC6, 0x00}, // 109 'm'
    {0x00, 0x00, 0xFC, 0xC6, 0xC6, 0xC6, 0xC6, 0x00}, // 110 'n'
    {0x00, 0x00, 0x7C, 0xC6, 0xC6, 0xC6, 0x7C, 0x00}, // 111 'o'
    {0x00, 0x00, 0xFC, 0xC6, 0xC6, 0xFC, 0xC0, 0xC0}, // 112 'p'
    {0x00, 0x00, 0x7E, 0xC6, 0xC6, 0x7E, 0x06, 0x06}, // 113 'q'
    {0x00, 0x00, 0xDC, 0xE6, 0xC0, 0xC0, 0xC0, 0x00}, // 114 'r'
    {0x00, 0x00, 0x7E, 0xC0, 0x7C, 0x06, 0xFC, 0x00}, // 115 's'
    {0x30, 0x30, 0x7C, 0x30, 0x30, 0x36, 0x1C, 0x00}, // 116 't'
    {0x00, 0x00, 0xC6, 0xC6, 0xC6, 0xC6, 0x7E, 0x00}, // 117 'u'
    {0x00, 0x00, 0xC6, 0xC6, 0xC6, 0x6C, 0x38, 0x00}, // 118 'v'
    {0x00, 0x00, 0xC6, 0xC6, 0xD6, 0xFE, 0x6C, 0x00}, // 119 'w'
    {0x00, 0x00, 0xC6, 0x6C, 0x38, 0x6C, 0xC6, 0x00}, // 120 'x'
    {0x00, 0x00, 0xC6, 0xC6, 0xC6, 0x7E, 0x06, 0x7C}, // 121 'y'
    {0x00, 0x00, 0xFE, 0x0C, 0x38, 0x60, 0xFE, 0x00}, // 122 'z'
    {0x1C, 0x30, 0x30, 0xE0, 0x30, 0x30, 0x1C, 0x00}, // 123 '{'
    {0x18, 0x18, 0x18, 0x00, 0x18, 0x18, 0x18, 0x00}, // 124 '|'
    {0xE0, 0x30, 0x30, 0x1C, 0x30, 0x30, 0xE0, 0x00}, // 125 '}'
    {0x76, 0xDC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00}, // 126 '~'
};

void EnsureBuiltinDebugFont()
{
    if (!g_builtinFontBuilt)
    {
        memset(g_builtinFontPixels, 0, sizeof(g_builtinFontPixels));
        memset(g_builtinFontGlyphs, 0, sizeof(g_builtinFontGlyphs));

        for (uint32_t code = 0; code < 95u; ++code)
        {
            const uint32_t ch = 32u + code;
            const uint32_t x0 = (code & 15u) * 8u;
            const uint32_t y0 = (code >> 4u) * 8u;
            for (uint32_t row = 0; row < 8u; ++row)
            {
                const uint8_t bits = kAscii8x8[code][row];
                uint32_t* dstRow = g_builtinFontPixels + (y0 + row) * kBuiltinFontTexW + x0;
                for (uint32_t col = 0; col < 8u; ++col)
                    dstRow[col] = (bits & (0x80u >> col)) ? 0xFFFFFFFFu : 0x00000000u;
            }
            FontGlyph& g = g_builtinFontGlyphs[ch];
            g.u0 = static_cast<float>(x0) / static_cast<float>(kBuiltinFontTexW);
            g.v0 = static_cast<float>(y0) / static_cast<float>(kBuiltinFontTexH);
            g.u1 = static_cast<float>(x0 + 8u) / static_cast<float>(kBuiltinFontTexW);
            g.v1 = static_cast<float>(y0 + 8u) / static_cast<float>(kBuiltinFontTexH);
            g.advance = 8.0f;
            g.height = 8.0f;
            g.visible = (ch == 32u) ? 0 : 1;
        }

        // EngineBitmap record (format 12 = A8R8G8B8, 128 x 64, filterFlags = 0 -> crisp point filtering).
        memset(g_builtinFontBitmap, 0, sizeof(g_builtinFontBitmap));
        PutU32(g_builtinFontBitmap, 0x04, 0x464F4E54u);
        PutU32(g_builtinFontBitmap, 0x0C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(g_builtinFontPixels)));
        PutI16(g_builtinFontBitmap, 0x10, -1);
        PutU16(g_builtinFontBitmap, 0x12, 0u);
        PutI32(g_builtinFontBitmap, 0x14, static_cast<int32_t>(kBuiltinFontTexW));
        PutI32(g_builtinFontBitmap, 0x18, static_cast<int32_t>(kBuiltinFontTexH));
        PutI32(g_builtinFontBitmap, 0x1C, static_cast<int32_t>(sizeof(g_builtinFontPixels)));
        g_builtinFontBitmap[0x20] = 0u;
        PutF32(g_builtinFontBitmap, 0x24, 0.0f);
        g_builtinFontBitmap[0x29] = 0u;
        g_builtinFontBitmap[0x2C] = 12u;

        // EngineMaterial record (ClampU | ClampV | Blend = 0x320 so alpha=0 background texels are transparent).
        memset(g_builtinFontMaterial, 0, sizeof(g_builtinFontMaterial));
        PutF32(g_builtinFontMaterial, 0x0C, 1.0f);
        PutF32(g_builtinFontMaterial, 0x10, 1.0f);
        PutF32(g_builtinFontMaterial, 0x14, 1.0f);
        PutF32(g_builtinFontMaterial, 0x18, 1.0f);
        PutF32(g_builtinFontMaterial, 0x2C, 1.0f);
        PutF32(g_builtinFontMaterial, 0x40, 1.0f);
        PutU16(g_builtinFontMaterial, 0x44, 1u);
        PutU32(g_builtinFontMaterial, 0x48, 0x320u);
        PutU32(g_builtinFontMaterial, 0x9C, kBuiltinFontBitmapHandle);

        g_builtinFontBuilt = true;
    }
    SetEngineHandleResolverRaw(&DispatchEngineHandleResolver);
}

} // namespace

void SetEngineHandleResolver(EngineHandleResolver resolver)
{
    g_userResolver = resolver;
    SetEngineHandleResolverRaw(&DispatchEngineHandleResolver);
}

namespace gxm
{

void SetViewportDerivedConstants(float a, float b, float c, float d, float e)
{
    g_vpDerivedA = a;
    g_vpDerivedB = b;
    g_vpDerivedC = c;
    g_vpDerivedE = e;
    if (g_tt.owner)
    {
        RendererZState& zs = g_tt.owner->ZState();
        zs.motionBlurMinRadius = a;
        zs.motionBlurMaxRadius = b;
        zs.motionBlurFallOff = c;
        zs.motionBlurWeightDecrease = e;
    }
    SetViewportDerivedConstantsRaw(a, b, c, d, e);
}

void SetRendererFrustumParams(float f0, float f1, float f2, float f3, float f4)
{
    g_frustumParams[0] = f0;
    g_frustumParams[1] = f1;
    g_frustumParams[2] = f2;
    g_frustumParams[3] = f3;
    g_frustumParams[4] = f4;
    if (g_tt.owner)
    {
        float* af = g_tt.owner->ZState().activeFrustum;
        af[0] = f0;
        af[1] = f1;
        af[2] = f2;
        af[3] = f3;
        af[4] = f4;
    }
}

void SetDebugFontHandle(uint32_t handle)
{
    g_debugFontHandle = handle;
}

void ApplyEngineViewportState(GxmRenderer& r, int32_t index, float dt, const ViewportRecord& rec, int32_t effX,
                              int32_t effY, int32_t effW, int32_t effH, uint8_t* slot0Block)
{
    // 1. Slot 32 (ThreadViewportConstant_Z): exact W5.cpp:131-155 offsets.
    if (uint8_t* res32 = static_cast<uint8_t*>(r.AcquireStateBlock(32)))
    {
        const void* renderedObj = ResolveEngineHandle(rec.renderedHandle);
        camera::WriteThreadViewportBlock(res32, rec, effX, effY, effW, effH, dt, renderedObj);
    }

    // 2. Camera object -> data block (+0x98): projection, view, slot-0 basis, near-plane global, motion-blur settings.
    const uint8_t* camObj =
        !(rec.flags & kViewportRenderToTarget) ? static_cast<const uint8_t*>(ResolveEngineHandle(rec.targetHandle))
                                               : nullptr;
    const uint8_t* camData = nullptr;
    if (camObj)
        memcpy(&camData, camObj + 0x98, sizeof(camData));

    camera::CameraSetupResult cs;
    camera::EvaluateEngineCamera(camData, rec.projX, rec.projY, &cs);
    r.SetProjectionMatrix(cs.projection);
    if (cs.hasCamera)
    {
        r.SetViewMatrix(cs.cameraWorld);
        if (slot0Block)
            camera::WriteCameraBasisToSlot0(slot0Block, cs);
        if (index == 0)
            SetViewportDerivedConstantsRaw(g_vpDerivedA, g_vpDerivedB, g_vpDerivedC, rec.field1DC, g_vpDerivedE);
    }
    SetNearPlaneGlobal(cs.nearGlobal);

    // 3. Slot 4 (ScatterConstant_Z): 0x007816C0 + 0x0077A0F0 (11 vec4s at +0x10..+0xBF).
    if (uint8_t* res4 = static_cast<uint8_t*>(r.AcquireStateBlock(4)))
        camera::BuildScatterStateBlock(rec.cameraState, cs.position, res4);

    // 4. Base Renderer_Z::Renderer_Z_vftable_7 -> 0x00651770: copy viewport frustumParams[0..3] to +0x124C..+0x125C
    // (leaving +0x1254 / activeFrustum[2] untouched).
    g_frustumParams[0] = rec.frustumParams[0];
    g_frustumParams[1] = rec.frustumParams[1];
    g_frustumParams[3] = rec.frustumParams[2];
    g_frustumParams[4] = rec.frustumParams[3];
    float* af = r.ZState().activeFrustum;
    af[0] = rec.frustumParams[0];
    af[1] = rec.frustumParams[1];
    af[3] = rec.frustumParams[2];
    af[4] = rec.frustumParams[3];
}

} // namespace gxm

// ---------------------------------------------------------------------------------------------------------
// Stub registry
// ---------------------------------------------------------------------------------------------------------
static StubSite* g_stubHead = nullptr;

void StubEnter(StubSite& site)
{
    if (site.calls++ == 0)
    {
        site.next = g_stubHead;
        g_stubHead = &site;
        FUELGX_LOG("STUB first call: %s\n", site.name);
    }
}

void GetStubTotals(unsigned* functionsEntered, unsigned* calls)
{
    unsigned f = 0, c = 0;
    for (const StubSite* s = g_stubHead; s; s = s->next)
    {
        f++;
        c += s->calls;
    }
    if (functionsEntered)
        *functionsEntered = f;
    if (calls)
        *calls = c;
}

void LogStubSummary()
{
    unsigned f, c;
    GetStubTotals(&f, &c);
    FUELGX_LOG("stub summary: %u stub functions entered, %u calls in total\n", f, c);
    for (const StubSite* s = g_stubHead; s; s = s->next)
        FUELGX_LOG("  stub %-32s %u call(s)\n", s->name, s->calls);
}

Renderer* CreateGxmRenderer()
{
    return new GxmRenderer();
}

// ---------------------------------------------------------------------------------------------------------
// Life cycle
// ---------------------------------------------------------------------------------------------------------
GxmRenderer::GxmRenderer()
{
    InitZStateDefaults();
    ZState().lightingType = 2u;
#if UINTPTR_MAX == 0xFFFFFFFFu
    assert(reinterpret_cast<uintptr_t>(static_cast<Renderer*>(this)) == reinterpret_cast<uintptr_t>(&ZState()));
#endif
}

GxmRenderer::~GxmRenderer()
{
    ReleaseAll();
}

bool GxmRenderer::Initialize(int32_t width, int32_t height, int32_t, bool)
{
    if (initialized_)
        return true;

    InitZStateDefaults();
    const uint32_t selfAddr = static_cast<uint32_t>(reinterpret_cast<uintptr_t>(static_cast<Renderer*>(this)));
    const int32_t initW = (width > 0) ? width : FUELGX_SCREEN_W;
    const int32_t initH = (height > 0) ? height : FUELGX_SCREEN_H;
    ZState().BaseInitResolution(initW, initH, nullptr, selfAddr);
    ZState().BaseInitViewports(1, selfAddr);
    ZState().lightingType = 2u;
#if UINTPTR_MAX == 0xFFFFFFFFu
    const uintptr_t baseAddr = reinterpret_cast<uintptr_t>(static_cast<Renderer*>(this));
    const uintptr_t stateAddr = reinterpret_cast<uintptr_t>(&ZState());
    assert(baseAddr == stateAddr);
    if (baseAddr != stateAddr)
    {
        FUELGX_LOG("FAIL Initialize: RendererZBase layout mismatch (Renderer*=0x%08X, ZState=0x%08X)\n",
                   (unsigned)baseAddr, (unsigned)stateAddr);
        return false;
    }
#endif

    FUELGX_LOG("Initialize(%d x %d): the first build is fixed at %d x %d, the arguments are ignored\n", (int)width,
               (int)height, FUELGX_SCREEN_W, FUELGX_SCREEN_H);

    if (fuelgx_device_init(&dev_, 1) < 0)
    {
        FUELGX_LOG("FAIL Initialize: device\n");
        ReleaseAll();
        return false;
    }
    deviceUp_ = true;
    FUELGX_LOG("init: device ok (context, 3 display buffers, S8D24 depth surface)\n");

    if (fuelgx_patcher_create(&patcher_) < 0)
    {
        FUELGX_LOG("FAIL Initialize: shader patcher\n");
        ReleaseAll();
        return false;
    }
    patcherUp_ = true;

    if (fuelgx_cg_init() < 0)
    {
        FUELGX_LOG("FAIL Initialize: Cg compiler module\n");
        ReleaseAll();
        return false;
    }
    cgUp_ = true;

    if (!gxm::BuildClearPipeline(patcher_, clear_))
    {
        FUELGX_LOG("FAIL Initialize: clear pipeline\n");
        ReleaseAll();
        return false;
    }
    FUELGX_LOG("init: clear pipeline ok\n");

    if (!gxm::Draw2DInit(patcher_))
    {
        FUELGX_LOG("FAIL Initialize: draw2d pipeline\n");
        ReleaseAll();
        return false;
    }
    FUELGX_LOG("init: draw2d pipeline ok\n");

    // Static index list for the clear quad (triangle strip of 4 vertices).
    if (!gxm::GpuBlockAlloc(clearIndices_, FUELGX_MEM_LPDDR, 4096, 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !ring_.Init(64 * 1024, FUELGX_DISPLAY_BUFFERS))
    {
        FUELGX_LOG("FAIL Initialize: index / ring memory\n");
        ReleaseAll();
        return false;
    }
    uint16_t* idx = (uint16_t*)clearIndices_.base;
    for (uint16_t i = 0; i < 4; ++i)
        idx[i] = i;

    // Device-level targets, scene handling and the draw queue pipeline (gxm_targets.cpp, gxm_queue.cpp). A failure of a
    // single target is logged there and does not stop start-up; the queue pipeline failing does.
    if (!InitTargets())
    {
        FUELGX_LOG("FAIL Initialize: targets / queue\n");
        ReleaseAll();
        return false;
    }

    initialized_ = true;
    return true;
}

void GxmRenderer::Shutdown()
{
    ReleaseAll();
}

void GxmRenderer::ReleaseAll()
{
    const bool wasUp = initialized_ || deviceUp_ || patcherUp_ || cgUp_;
    if (sceneOpen_)
        EndTargetScene();
    if (deviceUp_)
        sceGxmFinish(dev_.ctx);
    // Subsystems that hold GPU-referenced memory or patcher programs release only after the finish above, in this order:
    // game vertex programs, targets (queue pipeline), vertex ring, then draw2d / quad pool / batch buffers, clear pipeline,
    // patcher, textures, device. gameshader::Release is idempotent (the sample may have called it before Shutdown).
    gameshader::Release();
    TermTargets(); // before the shader patcher: it releases the queue pipeline
    ZState().CleanupBaseResources();
    ring_.Term();
    gxm::GpuBlockFree(clearIndices_);
    if (patcherUp_)
    {
        gxm::Draw2DTerm(patcher_);
        gxm::QuadPoolTerm(patcher_);
        gxm::DestroyClearPipeline(patcher_, clear_);
        fuelgx_patcher_destroy(patcher_);
        patcher_ = nullptr;
        patcherUp_ = false;
    }
    if (cgUp_)
    {
        fuelgx_cg_release();
        cgUp_ = false;
    }
    if (deviceUp_)
    {
        gxm::TextureTableTerm(); // after sceGxmFinish, while the device is still up
        if (g_builtinFontBuilt)
            PutI16(g_builtinFontBitmap, 0x10, -1); // texture table cleared: drop cached slot id
        gxm::EndSpareBlocks();
        fuelgx_device_term(&dev_);
        deviceUp_ = false;
    }
    if (wasUp)
    {
        gxm::GpuMemoryReleasePools();
        FuelgxMemoryStats ms = {};
        fuelgx_get_memory_stats(&ms);
        FUELGX_LOG("memory summary: LPDDR live=%u B (%u blk) peak=%u B (kernel peak=%u B, %u blk) | "
                   "CDRAM live=%u B (%u blk) peak=%u B (kernel peak=%u B, %u blk)\n",
                   ms.lpddrLiveBytes, ms.lpddrLiveBlocks, ms.lpddrPeakBytes, ms.lpddrPeakBlockBytes, ms.lpddrPeakBlocks,
                   ms.cdramLiveBytes, ms.cdramLiveBlocks, ms.cdramPeakBytes, ms.cdramPeakBlockBytes, ms.cdramPeakBlocks);
        const gxm::UniformRingStats& ur = gxm::GetUniformRingStats();
        FUELGX_LOG("uniform ring summary: peak frame %u draws, vertex %u of %u B, fragment %u of %u B%s\n",
                   (unsigned)ur.peakDraws, (unsigned)ur.peakVertexBytes, (unsigned)FUELGX_VERTEX_RING_BYTES,
                   (unsigned)ur.peakFragmentBytes, (unsigned)FUELGX_FRAGMENT_RING_BYTES,
                   ur.overBudget ? " (OVER BUDGET)" : "");
    }
    initialized_ = false;
}

// ---------------------------------------------------------------------------------------------------------
// Frame
// ---------------------------------------------------------------------------------------------------------
void GxmRenderer::EnsureScene()
{
    if (sceneOpen_ || !initialized_)
        return;
    // The display scene: back buffer + depth, default viewport and region clip (or the current viewport record).
    BeginTargetScene(kTargetBackBuffer, 0, 1.0f, 0, true);
}

void GxmRenderer::EndFrame()
{
    if (!sceneOpen_)
        return;
    EndTargetScene();
    postfx::FinishGlow();
    fuelgx_device_queue_picture(&dev_);
    frame_++;
    gxm::UniformRingEndFrame();
    gxm::BuffersSetFrame(frame_); // the buffer renaming rule counts frames from here, once per frame
    gxm::g_tt.displayBegunThisFrame = false;
    gxm::g_tt.frameClearDone = false;
    gxm::g_tt.uiNeedsSceneDepth = false;
    gxm::g_tt.mainBegunThisFrame = false;
}

// RenderAndPresent is in gxm_queue.cpp (the draw queue and the scene order).

// Partial: rectangle clear by drawing one quad. Colour clear is the observed path. Depth and stencil clear are
// issued (depth func ALWAYS + write, stencil REPLACE) but never read back; the z written is the clip-space z of the
// quad taken as the depth value, which is not verified against the GXM depth range (docs/STATE_MAPPING.md 11(e)).
bool GxmRenderer::DrawClearQuad(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth,
                                uint32_t stencil, uint32_t flags)
{
    EnsureScene();
    if (!sceneOpen_)
        return false;
    // Clamp to the screen; an empty rectangle clears nothing.
    int32_t x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > FUELGX_SCREEN_W) x1 = FUELGX_SCREEN_W;
    if (y1 > FUELGX_SCREEN_H) y1 = FUELGX_SCREEN_H;
    if (x >= x1 || y >= y1)
        return true;

    const bool doColor = (flags & ClearTarget) && color;
    const bool doDepth = (flags & ClearDepth) != 0;
    const bool doStencil = (flags & ClearStencil) != 0;
    if ((flags & ClearTarget) && !color)
        FUELGX_LOG("Clear: ClearTarget without a colour, colour clear skipped\n");
    if (!doColor && !doDepth && !doStencil)
        return true;

    const float nx0 = (float)x / FUELGX_SCREEN_W * 2.0f - 1.0f;
    const float nx1 = (float)x1 / FUELGX_SCREEN_W * 2.0f - 1.0f;
    const float ny0 = 1.0f - (float)y / FUELGX_SCREEN_H * 2.0f; // top edge
    const float ny1 = 1.0f - (float)y1 / FUELGX_SCREEN_H * 2.0f;
    float* v = (float*)ring_.Alloc(8 * sizeof(float), 16);
    if (!v)
        return false;
    v[0] = nx0; v[1] = ny1; // strip: bottom-left, bottom-right, top-left, top-right
    v[2] = nx1; v[3] = ny1;
    v[4] = nx0; v[5] = ny0;
    v[6] = nx1; v[7] = ny0;

    SceGxmContext* ctx = dev_.ctx;
    gxm::ApplyClearState(ctx, doDepth, doStencil, (uint8_t)stencil);
    sceGxmSetVertexProgram(ctx, clear_.vp);
    sceGxmSetFragmentProgram(ctx, doColor ? clear_.fpColor : clear_.fpNoColor);

    void* ub = nullptr;
    int r = sceGxmReserveVertexDefaultUniformBuffer(ctx, &ub);
    const float clipZ = gxm::ClipZForDepth(depth); // the D3D depth value 0..1, in the clip space of the projections
    if (r >= 0)
        r = sceGxmSetUniformDataF(ub, clear_.pDepth, 0, 1, &clipZ);
    if (r >= 0)
        r = sceGxmReserveFragmentDefaultUniformBuffer(ctx, &ub);
    if (r >= 0)
    {
        const float zero[4] = {0, 0, 0, 0};
        r = sceGxmSetUniformDataF(ub, clear_.pColor, 0, 4, doColor ? &color->x : zero);
    }
    if (r < 0)
    {
        FUELGX_LOG("FAIL Clear: uniform setup -> 0x%08X\n", (unsigned)r);
        return false;
    }
    sceGxmSetVertexStream(ctx, 0, v);
    r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, clearIndices_.base, 4);
    gxm::ApplyRenderFlags(ctx, flag::kDefault, false); // leave the context in the default state
    if (r < 0)
    {
        FUELGX_LOG("FAIL Clear: sceGxmDraw -> 0x%08X\n", (unsigned)r);
        return false;
    }
    return true;
}

void GxmRenderer::Clear(int32_t x, int32_t y, int32_t w, int32_t h, const Vec4f* color, float depth,
                        uint32_t stencil, uint32_t clearFlags)
{
    if (!initialized_)
        return;
    // The original's Clear is a device call that lands before everything RenderAndPresent draws from the queue. With no
    // scene open it is kept and run at the start of the back buffer scene (gxm_queue.cpp), in call order; inside an open
    // scene (explicit BeginTargetScene, a queued item's draw routine) it draws at once.
    if (!sceneOpen_ && gxm::DeferClear(x, y, w, h, color, depth, stencil, clearFlags))
        return;
    DrawClearQuad(x, y, w, h, color, depth, stencil, clearFlags);
}

// ---------------------------------------------------------------------------------------------------------
// Frustum queries (Virtual16 / Virtual17), debug font (Virtual77), and remaining draw stubs
// ---------------------------------------------------------------------------------------------------------

// Slot 16, 0x00843840 (D3DTnL_Renderer_S3.cpp:7): outputs the 5 frustum floats at +0x124C..+0x125C (second negated).
void GxmRenderer::Virtual16(float* out0, float* out1, float* out2, float* out3, float* out4)
{
    ZState().GetActiveProjectionParamsD3D(out0, out1, out2, out3, out4);
}

// Slot 17, 0x00843890 (D3DTnL_Renderer_S1.cpp:206): per-viewport frustum query. Succeeds only when the viewport index
// is valid, its record was provided (via SetViewportRecord or directly on ZState().viewports), and its camera handle
// (+0x20) resolves to a live object; otherwise returns false leaving all outputs untouched.
bool GxmRenderer::Virtual17(int32_t viewportIndex, float* out0, float* out1, float* out2, float* out3, float* out4)
{
    if (viewportIndex < 0 || viewportIndex >= kViewportCount)
        return false;
    ViewportRecord rec;
    if (GetViewportRecord(viewportIndex, &rec))
    {
        if (gxm::ResolveEngineHandle(rec.targetHandle) == nullptr)
            return false;
        if (out0) *out0 = rec.frustumParams[0];
        if (out1) *out1 = -rec.frustumParams[1];
        if (out2) *out2 = 1.0f;
        if (out3) *out3 = rec.frustumParams[2];
        if (out4) *out4 = rec.frustumParams[3];
        return true;
    }
    const ViewportZState& zvp = ZState().viewports[viewportIndex];
    if (gxm::ResolveEngineHandle(zvp.cameraNodeHandle) == nullptr)
        return false;
    if (out0) *out0 = zvp.invProjX;
    if (out1) *out1 = -zvp.invProjY;
    if (out2) *out2 = 1.0f;
    if (out3) *out3 = zvp.centerX;
    if (out4) *out4 = zvp.centerY;
    return true;
}

// Slot 77, 0x00836F80 (S1.cpp:151) + _0x00851ED0 (M4.cpp:450): chains to base Renderer_Z::BaseMarkHandles (+0x002C
// viewport target handles and +0x0FF0..+0x108C render-target handles), then resolves an engine Fonts_Z / M4Font
// record (+0x00 material handle, +0x04 256 FontGlyph entries) when gxm::SetDebugFontHandle was set; otherwise, when
// no font is installed yet, synthesizes a built-in 128x64 8x8 ASCII debug bitmap font and installs it via SetFont.
void GxmRenderer::Virtual77()
{
    RendererZHooks hooks;
    hooks.backend = this;
    hooks.sharedQueueItem = &CurrentQueueItem();
    hooks.resolveHandle = &ResolveEngineHandleForHooks;
    (void)ZState().BaseMarkHandles(&hooks);

    if (g_debugFontHandle != 0)
    {
        if (const uint8_t* fontObj = static_cast<const uint8_t*>(gxm::ResolveEngineHandle(g_debugFontHandle)))
        {
            uint32_t matHandle = 0;
            memcpy(&matHandle, fontObj, 4);
            if (const EngineMaterial* mat = static_cast<const EngineMaterial*>(gxm::ResolveEngineHandle(matHandle)))
            {
                const FontGlyph* glyphs = reinterpret_cast<const FontGlyph*>(fontObj + 4);
                SetFont(mat, glyphs);
                return;
            }
        }
    }
    if (gxm::FontMaterial() == nullptr || gxm::FontGlyphs() == nullptr)
    {
        EnsureBuiltinDebugFont();
        SetFont(reinterpret_cast<const EngineMaterial*>(g_builtinFontMaterial), g_builtinFontGlyphs);
    }
}

// Slot 102, 0x00843B80: sets kEngineFlagCaptureShot (0x800) in engineFlags (+0x110C).
void GxmRenderer::Virtual102(int32_t)
{
    ZState().engineFlags |= kEngineFlagCaptureShot;
}
// DrawLineProjected and DrawString are in gxm_draw2d.cpp.
bool GxmRenderer::CaptureFrame(uint8_t** pixels, int32_t* width, int32_t* height, int32_t* bitsPerPixel,
                               bool flipVertical)
{
    if (!initialized_ || !deviceUp_ || !pixels || !width || !height || dev_.fb[dev_.front] == nullptr)
        return false;

    if (sceneOpen_)
        EndTargetScene();
    sceGxmDisplayQueueFinish();
    sceGxmFinish(dev_.ctx);

    const int32_t w = dev_.cbd[dev_.front].width;
    const int32_t h = dev_.cbd[dev_.front].height;
    *width = w;
    *height = h;
    if (bitsPerPixel)
        *bitsPerPixel = 32;

    uint8_t* dst = *pixels;
    if (!dst)
    {
        dst = static_cast<uint8_t*>(malloc(static_cast<size_t>(w) * static_cast<size_t>(h) * 4u));
        if (!dst)
            return false;
        *pixels = dst;
    }

    const uint32_t* srcBase = static_cast<const uint32_t*>(dev_.fb[dev_.front]);
    uint32_t* dstPx = reinterpret_cast<uint32_t*>(dst);
    for (int32_t y = 0; y < h; ++y)
    {
        const int32_t srcY = flipVertical ? (h - 1 - y) : y;
        const uint32_t* srcRow = srcBase + static_cast<size_t>(srcY) * FUELGX_SCREEN_STRIDE;
        uint32_t* dstRow = dstPx + static_cast<size_t>(y) * w;
        for (int32_t x = 0; x < w; ++x)
        {
            const uint32_t v = srcRow[x];
            /* GXM A8B8G8R8 (0xAABBGGRR) -> D3D9 A8R8G8B8 (0xAARRGGBB). */
            dstRow[x] = (v & 0xFF00FF00u) | ((v & 0x000000FFu) << 16) | ((v >> 16) & 0x000000FFu);
        }
    }
    return true;
}

} // namespace fuelgx
