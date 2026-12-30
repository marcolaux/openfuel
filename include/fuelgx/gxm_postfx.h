// fuelgx/gxm_postfx.h
//
// Post-processing uniform producers (`gSampleOffsetWeight` at ps+0x264), GPU scene-copy blits (`T03 -> T04 / T05 / T01`),
// translated `fx.phl` / `fx_blur.phl` pass runner, and `RunQueues` pass-kind transition configuration (0x008562C0 &
// 0x00878280). Non-virtual public API; single render thread; Vita only.
#pragma once

#include <stdint.h>

#include "fuelgx/picture_exposure.h"
#include "fuelgx/formats.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"

namespace fuelgx
{
namespace gxm
{

// Writes the 16 x float4 post-FX tap table (`renderer + 0x3CAA4` -> ps+0x264 `gSampleOffsetWeight`, packed as float3[16]
// on upload).
void SetSampleOffsetWeight(const float taps16x4[16][4]);
void SetSampleOffsetWeightFlat(const float* floats64);
void GetSampleOffsetWeight(float out16x4[16][4]);

// Convenience kernel builders mirroring 0x00657450, 0x006575F0 and 0x00657690.
void SetPostFxGaussianKernel(float scale, float dirX, float dirY, int tapCount = 11);
void SetPostFxDownsampleKernel(uint32_t srcWidth, uint32_t srcHeight);
void SetPostFxMotionBlurKernel(float decay = 0.95f);

} // namespace gxm

namespace postfx
{

// Built-in GPU fullscreen/sub-rect blits (1.0x colour, no depth test/write, no blend). Work even before game shaders
// are built. If `src` is currently the open scene, its scene is ended before sampling. If `dst` is already the open
// scene, the quad draws inside it and leaves it open; otherwise `dst` is opened, drawn, and closed (unless
// `keepDstSceneOpen` is true).
bool CopyTarget(TargetHandle src, TargetHandle dst, bool linearFilter = true);
bool CopyTargetRect(TargetHandle src, TargetHandle dst, float x0, float y0, float x1, float y1,
                    float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f,
                    bool linearFilter = true, bool keepDstSceneOpen = false);
bool BlitSlotRect(uint16_t srcSlot, TargetHandle dst, float x0, float y0, float x1, float y1,
                  float u0 = 0.0f, float v0 = 0.0f, float u1 = 1.0f, float v1 = 1.0f,
                  bool linearFilter = true, bool keepDstSceneOpen = false);

// Descriptor for one real translated post-FX pass (`shaderId = 0x10`, `Vertex2D_Z` decl 25).
// Original pass kinds (0x008562C0 / 0x00878280):
//   0x00 = base.phl#ph_2d            0x2A = fx.phl#ph_tonemapping      0x2B = fx.phl#ph_lumadaptationinit
//   0x2C = fx.phl#ph_lumlogavg       0x2D = fx.phl#ph_lumavg           0x2E = fx.phl#ph_lumadaptation
//   0x2F = fx.phl#ph_hdrbloominit    0x30 = fx.phl#ph_hdrbloom         0x31 = fx_blur.phl#ph_motionblur
struct FxPassDesc
{
    uint8_t fxKind = 0x2A;
    TargetHandle dst = kTargetBackBuffer;
    // Destination rectangle in pixels of `dst` (dstW <= 0 or dstH <= 0 => full target).
    float dstX = 0.0f, dstY = 0.0f, dstW = 0.0f, dstH = 0.0f;
    // Texture UV rectangle.
    float u0 = 0.0f, v0 = 0.0f, u1 = 1.0f, v1 = 1.0f;
    // Explicit sampler bindings s0..s4 (and sDiffuse <- s0 when fxKind == 0). kNoTextureSlot uses a safe fallback
    // (1x1 white for s1 adapted luminance, 1x1 black for unused bloom levels s2..s4 and s0).
    uint16_t samplerSlot[5] = {kNoTextureSlot, kNoTextureSlot, kNoTextureSlot, kNoTextureSlot, kNoTextureSlot};
    bool samplerLinear[5] = {true, false, true, true, true};
    uint32_t packedFlags = 0x2Cu; // 0x008562C0: depth off, blend off, alpha test off, RGBA write, cull none
    BlendMode blendMode = BlendMode::SrcAlphaInvSrcAlpha;
    Vec4f color = {0.5f, 0.5f, 0.5f, 1.0f};
    bool keepDstSceneOpen = false;
};

bool RunFxPass(const FxPassDesc& desc, gameshader::DrawOutcome* outOutcome = nullptr);

// Constants of the HDR chain (RetailLight and the retail blocks gToneMapping, gHDRSettings, gBloom, gBlueShift, gTintLerp,
// gMotionBlurSettings0).
struct HdrParams
{
    Vec4f toneMapping = {0.9f, 25.0f, 0.15f, 9.0f}; // grey, white (both unused by the shader), lowest and highest exposure
    float screenLum = 0.45f;
    float oldWeight = 0.94f; // weight of the last exposure in the log-space adaptation, 0.94 ^ (30 dt)
    Vec4f bloom = {1.0f, 5.0f, 0.2f, 0.2f};
    Vec4f blueShift = {0.0f, 0.0f, 0.0f, 1000.0f};
    Vec3f nightHue = {};                            // exposure::NightHue
    Vec4f tint = {2.0f, 0.8f, 0.0f, 0.0f};          // w = amount
    Vec4f radialBlur = {1.0f, 0.0f, 6.0f, 0.0f};    // w = length, 0 = no radial blur
    bool menu = false; // the tint is that of a menu
    float averageLum = 1.0f;                        // of the scene, estimated from the light; for DrawDirectGrade
    uint16_t vignetteSlot = kNoTextureSlot;
};

// Configuration of the `RunQueues` pass-kind transition & post-FX chain (0x008562C0 & 0x00878280).
struct Config
{
    // Opt-in scene-copy / post-FX routing: default-target 3D items (before kind 0x17 / sortA < 3) render into
    // kTargetMain (T03, sharing the 960x544 S8D24 depth surface), screen copies (0x10/0x15/0x16) blit T03 -> T04 & T05,
    // kind 0x17 runs active post-FX passes and composites onto kTargetBackBuffer (T01), and subsequent 2D/UI items
    // draw directly onto kTargetBackBuffer.
    bool sceneCopyEnabled = false;
    bool bloomEnabled = false;       // threshold, blur and star passes on 128 x 128 targets
    bool toneMappingEnabled = false; // exposure adaptation, tone curve, tint and vignette
    bool motionBlurEnabled = false;  // radial blur (0x00878280) when hdr.radialBlur.w > 0
    HdrParams hdr;
    // Measuring aid (tools/run_refviews.sh, command `show`): the picture is scale x one buffer of the chain, without curve.
    enum Show : uint8_t { kShowOff, kShowScene, kShowExposure, kShowBloom, kShowShadows };
    uint8_t show = kShowOff;
    float showScale = 1.0f;
    float motionBlurDecay = 0.95f;   // 0x00657690 weight decay (renderer +0x3CBC4)
    bool stencilZFailMode = true;    // 0x00877090 byte +0x3CBE4
    bool stencilTwoSided = true;     // 0x00877090 byte +0x3CBDB
};

void SetConfig(const Config& cfg);
const Config& GetConfig();
bool IsSceneCopyEnabled();
// True when `directbb=1` routes main-scene 3D draws directly to kTargetBackBuffer (T01) with inline shader tone-mapping,
// skipping T03/T05/exposure/bloom/T01 blit while keeping HUD/2D on T01.
bool DirectBackBufferEnabled();
// Vignette, tint and night shift as one blended draw over the open back buffer scene. True when it drew.
bool DrawDirectGrade(uint16_t picture = kNoTextureSlot);
// Behind a menu (tunable "menutint"): DrawDirectGrade wants the picture so far as a texture, in another buffer.
bool DirectGradeNeedsPicture();
bool DirectNightDue(); // it is dark and the night shift of every pixel wants the finished world as a texture (`nightshift`)
// The horizon glow of directbb=1 (tunable "hglow", 0 = off; docs/LIGHTING.md). The game gives the camera of each picture of the
// world; a picture without this call (menus, loading) gets none and the one after it starts anew. `view`, `proj`: row-major
// 4 x 4; `forward`: where the camera looks; `sun`: direction to the sun, y <= 0 at night; `openSun`: glow::OpenSun, asked for only
// with GlowAsksSun.
bool GlowAsksSource(); // hglowleast
void GlowReport(const char* what); // log: in how many pictures since the last report it was drawn
// `source`: glow::SkySources, the brightest of the sky in view.
void SetGlowView(const float* view, const float* proj, const float* eye, const float* forward, const float* sun, float openSun, float skyline,
                 const float* bloom, const float* lobe, float source);
bool GlowAsksLobe(); // hglowdaybloom: `lobe` (gain, radius and share of a glow::SunLobe) is read
float GlowLevel(); // hglowlevel, 0..1
float VignetteLeaves(float u, float v); // of the picture at a place, 0..1
constexpr float kGlowMost = 0.6f; // of the glow's screen blend, so that taking it out stays exact enough
float GlowSkyShare(); // of the glow, that the open sky has got (hglowdaysky) when the bright pass takes all of it out, 0..1; 1 where it takes out what is there
bool GlowAsksBloom(); // hglowbloom: `skyline` (glow::Skyline) and `bloom` (glow::OriginalBloom of the sky in the view) are read
bool GlowAsksGround();
bool GlowAsksSun();
void HandOverGlow(); // the queued picture takes what was given for it; only while nothing is being drawn
// The soft shadow of vehicles and objects (tunable "softwide", src/fast_shaders/soft_fp.inc): the first `rows` rows of the shadow
// atlas, blurred at half size into a target of its own. Only while no scene is open. kNoTarget: off or not available.
TargetHandle SoftShadowTarget();
void SoftenShadow(uint32_t rows);
void SetSoftShadowFloor(const float plane[8]); // RetailShadowFloor of the picture being made
void SetSoftShadowOutline(const float (*corners)[2], uint32_t count); // RetailShadowOutline: only this is written; 0: every row in use
// The small scenes of the glow, from the picture before. Only while no scene is open.
void PrepareGlow();
void NotePictureTime(uint64_t now, uint32_t waitedMicros); // at the end of a picture, on the game thread, with its wait for the display (picture_time.h)
float PictureCpuMs(); // the last picture without that wait, on the game thread (landhide 3)
void RestartGlowNet();       // a race or another place starts: hglowauto lets the glow in and waits before it judges
void FinishGlow(); // behind the display scene, before the picture is queued
void DrawGlow(); // lays it over the open back buffer scene, under what is drawn next
// Pixels of one shape of a 2D draw: they give no light to the next picture's glow. GlowOn: whether anybody asks.
void GlowCover(float x0, float y0, float x1, float y1);
bool GlowOn();
bool GlowNeedsDepth(); // hglownear: the world's depth has to reach the picture
// The same grade as one quad that enlarges a smaller world (`world`) into the open back buffer scene; `depth`: its depth
// surface, when what follows tests against it, else kNoTextureSlot; `where`: only the HUD does, and only in these tiles.
bool DrawUpscale(uint16_t world, uint16_t depth, const UiDepthTiles* where);
void PrepareUpscale(); // its programs now, not at their first use
void CreatePrograms(); // all programs of the chain now, not at their first use

// The next frame starts with its own exposure instead of adapting from the last one (camera cuts).
void ResetExposure();

// directbb=1: gHDRSettings.z for the next picture, measured from the last one that is finished as the original measures its own.
// `estimate` (WeatherPostFxParams::directExposure) holds until there is one, and with directexp=0.
float DirectExposure(const HdrParams& hdr, float estimate);
float ShownExposure(); // the last result of DirectExposure, 0: none yet
// While a menu lies over the picture, the exposure measured before it opened stays. Without such a one (a menu right after a
// jump) the picture is measured with the menu.
void SetMenuOverPicture(bool menu);
bool MenuOverPicture();
void LogExposure(const char* name); // its value and where it came from
void SetVignetteStrength(const exposure::Vignette& vignette);

// Executes the configured post-FX chain from `srcMain` (typically kTargetMain) to `finalDst` (typically
// kTargetBackBuffer), optionally leaving `finalDst`'s scene open for subsequent UI draws.
bool RunPostFxChain(TargetHandle srcMain, TargetHandle finalDst, bool keepDstSceneOpen = false);

// Helper that populates slot 32 (ThreadViewportConstant_Z) with safe non-zero defaults so ph_hdrbloominit and
// ph_tonemapping never divide by zero or zero-out via gBlueShift.w == 0.
void WriteDefaultThreadViewport(Renderer* r);

struct Stats
{
    uint32_t copyCount = 0;       // CopyTarget / CopyTargetRect / BlitSlotRect draws
    uint32_t fxPassCount = 0;     // RunFxPass draws
    uint32_t screenCopyOk10 = 0;  // kind 0x10 copies completed (+0x3C4F0)
    uint32_t screenCopyOk15 = 0;  // kind 0x15 / 0x16 / 0x17 copies completed (+0x3C4F5)
    uint32_t stencilEnters = 0;   // kind 0x0E enters (0x00877090)
    uint32_t stencilLeaves = 0;   // kind 0x0E leaves (0x00877150)
};
const Stats& GetStats();
void ResetStats();

} // namespace postfx
} // namespace fuelgx
