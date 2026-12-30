// fuelgx/gxm_engine.h
//
// Hooks through which the integrating game side hands the GXM back end the engine data its draws read, and the
// setters for renderer-object values the original keeps in globals or fields written elsewhere. Non-virtual on purpose:
// renderer.h is untouched. Every function is a plain setter; none needs a device. Single render thread assumed.
// What each one stands for in the original is in docs/CONVENTIONS_CHECK.md (row ids in the comments).
// Run state: nothing here is called by a game yet; the samples call the setters named in docs/BACKEND.md.
#pragma once

#include <stdint.h>

#include "fuelgx/renderer.h"

namespace fuelgx
{

// Engine handle table lookup (the original resolves a 32-bit handle through the table at 0x00A7C088: entry = handle >> 8,
// valid when the entry's tag byte equals the handle's low byte; W4.cpp:152-162, M3.cpp:181). The back end cannot see that
// table; the owner supplies the lookup. Returns the object pointer or nullptr for a stale handle.
typedef void* (*EngineHandleResolver)(uint32_t handle);
#ifdef FUELGX_UNIFORMS_TU
#define SetEngineHandleResolver SetEngineHandleResolverRaw
#define SetViewportDerivedConstants SetViewportDerivedConstantsRaw
#endif
void SetEngineHandleResolver(EngineHandleResolver resolver);

// The engine's default material and default bitmap (global 0x00A7C0BC, record +0x44 and +0x50, both handles in the
// original). SetMaterial(nullptr) installs the default material (S16); a 2D draw whose material gives no usable bitmap
// samples the default bitmap (T1, D13). Either may stay unset: the back end then draws untextured (white texture assumed).
void SetDefaultMaterial(const EngineMaterial* material);
void SetDefaultBitmap(EngineBitmap* bitmap);

// One glyph of the font table at renderer +0x3CEA0 (28 bytes, indexed by the character; W4.cpp:166-172).
struct FontGlyph
{
    float u0, v0, u1, v1; // texture rectangle (the original stores them as ints holding float bit patterns)
    float advance;        // pixels
    float height;         // pixels
    char visible;         // 0: only the advance is applied
    union
    {
        char pad[3]; // preserves legacy {0, 0, 0} aggregate initialization in samples/backend_engine
        struct
        {
            int8_t yOffset;     // top Y-bearing in pixels from line top (Fonts_Z descentOffset normalized to cap top)
            uint8_t lineHeight; // baseline-to-baseline line height in pixels (0 -> 11 px default for 8x8 debug font)
            uint8_t pad0;
        };
    };
};
static_assert(sizeof(FontGlyph) == 28, "FontGlyph must stay 28 bytes (original entry size)");

// Font used by DrawString (L3): the material object the original takes from handle +0x3CE9C, and its 256-entry glyph table
// (filled by the font loader 0x00851ED0 in the original). Both pointers stay owned by the caller.
void SetFont(const EngineMaterial* fontMaterial, const FontGlyph* glyphs256);

struct FarShade;
namespace gxm
{

// Lower clamp of the 2D z (global 0x00A021D0: 0.05 at start, then `near` of the last SetupViewport; D11).
// Camera-driven SetupViewport updates this automatically; callers without an engine camera may set it directly.
void SetNearPlaneGlobal(float nearPlane);

// Globals 0x00A7D368 (g1, frame step in seconds, 0.02 at start) and 0x00A7D364 (g2, elapsed time, 0 at start, plus the
// step every main-loop iteration). Field 0x250 of the fragment block (S8). Slot 7 vec4 0 keeps the values of the start-up
// (written once when the defaults are built in the original).
void SetUniformGlobals(float g1, float g2);

// gShadowSliceDist (field 0x258): the view depths where slices 1 - 3 begin and where the shadows end.
void SetShadowSliceDistances(const float distances[4]);
// "fuelShadow" of the fast shader pairs (src/fast_shaders): three rows of the first slice as in gShadowMatrices, then the scale and
// offset of the fade by view depth and the spacing of the soft shadow reads in the atlas (u, v).
void SetVertexShadow(const float rows[5][4]);
void SetVertexFarShadow(const float rows[4][4]); // the same for slice 1
void UseFarShadowSlice(bool on);                 // the following draws take those
// "fuelHead" of the fast shader pairs at night: MakeHeadlightVertexConstants (headlights.h).
void SetVertexHeadlights(const float rows[8][4]);
// "fuelGloss": how much of the sun the ground mirrors in this picture (ground_gloss.h). 0: the plain programs.
bool SceneHasGroundGloss(); // tunable groundgloss, with the fast ground shader
void SetGroundGloss(float shown);
float GroundGloss();
// The shade of hills and large buildings (far_shade.h) for the main view, until the end of the frame. `texels`: the map's texture where
// the GPU reads it; `vertex`: its VertexConstants. Null: everything lit.
void SetFarShade(const FarShade* shade, const void* texels, const float (*vertex)[4]);
const FarShade* CurrentFarShade(); // null: everything lit

// Renderer floats behind fields 0x284 / 0x288 (S9b, S9c): a = +0x1148, b = +0x114C, c = +0x1150, e = +0x1154 and the
// viewport camera field +0x1DC as d. Defaults a 0, b 1, c 6, d 0, e 0.95.
void SetViewportDerivedConstants(float a, float b, float c, float d, float e);

// Renderer +0xD3C (S6): when set the two light switches come from bits 0x2000000 / 0x4000000 of the light data +0x60, else
// both are 1 (default). No writer of +0xD3C was found in the renderer's address range.
void SetLightFlagMode(bool useLightFlags);

// Renderer frustum floats +0x124C..+0x125C read by Virtual16 (0x00843840: returns f0, -f1, f2, f3, f4).
// Camera-driven SetupViewport also updates (f0, f1, f3, f4) from ViewportRecord::frustumParams[0..3] (as 0x00651770).
void SetRendererFrustumParams(float f0, float f1, float f2, float f3, float f4);

// Optional engine Fonts_Z / M4Font handle (+0x3CE9C in 0x00836F80 / 0x00851ED0: +0x00 material handle, +0x04 256 FontGlyph
// entries) resolved by Virtual77 into SetFont. When 0 and no font is installed, Virtual77 installs a built-in 8x8 ASCII font.
void SetDebugFontHandle(uint32_t handle);

} // namespace gxm
} // namespace fuelgx
