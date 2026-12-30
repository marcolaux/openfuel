// GPU scene-copy blits, translated fx.phl / fx_blur.phl post-FX pass runner, and 0x008562C0 / 0x00878280
// pass-kind transition helpers (Stage E1.1).
#include "gxm_postfx.h"

#include <math.h>
#include <atomic>
#include <cmath>
#include <stdio.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>

#include "fuelgx/horizon_glow.h"
#include "fuelgx/picture_time.h"
#include "fuelgx/menu_blur.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/retail_shadow.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"
#include "gxm_targets_internal.h"

namespace fuelgx
{
namespace
{

struct BlitVertex
{
    float x, y;
    float u, v;
};

// Output register format of a colour target; the shader patcher needs one fragment program per format.
constexpr int kOutputFormats = 3;
int OutputIndex(TargetColorFormat f)
{
    return f == TargetColorFormat::F32_R ? 1 : f == TargetColorFormat::F16x4 ? 2 : 0;
}
constexpr SceGxmOutputRegisterFormat kOutputFormat[kOutputFormats] = {
    SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4, SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT, SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4};

// The passes of the HDR chain. They compute what fx.phl / fx_blur.phl compute, with the retail reduction steps merged where
// the result is the same (docs/LIGHTING.md).
enum HdrPass
{
    kHdrShrink,    // 4 x 4 box of the scene
    kHdrLogLum,    // log luminance, 4 taps
    kHdrAverage,   // 8 x 8 box
    kHdrExposure,  // average of all log luminances, clamp, adaptation (ph_lumadaptation)
    kHdrBloomInit, // ph_hdrbloominit
    kHdrBlur11,    // ph_hdrbloom
    kHdrBloomSum,  // bloom 0 + star weight x (bloom 1 + bloom 2)
    kHdrTone,      // ph_tonemapping + vignette
    kHdrToneGrade, // the same with blue shift and tint
    kHdrRadial,    // ph_motionblur + vignette
    kHdrShow,      // Config::show
    kHdrGrade,     // over the finished picture of directbb=1: 2 x picture x result
    kHdrUpscale,      // a smaller world of directbb=1 enlarged, with the grade
    kHdrUpscaleDepth, // the same, and its depth for what the HUD tests against the world
    kHdrMenuGrade, // the same behind a menu, with the tint of the original: draws the picture anew from a copy
    kHdrGlowBright,  // what is bright in the picture before, without what the glow itself added to it
    kHdrGlowBlur,    // 3 x 3 gauss, taps k[0].xy apart
    kHdrGlowCompose, // both widths, in the band round the horizon: what is added to the picture
    kHdrGlowAdd,     // screened over the picture
    kHdrGlowCopy,    // the same where no spill lies: one texture read
    kHdrGlowCorner,  // the same where the vignette leaves less room than white
    kHdrGlowRest,    // below the horizon: all but the spill
    kHdrGlowSky,     // where the open sky gets only a share: a share of it, of the rest or of the spill
    kHdrGlowSpill,   // and the spill, depth-tested
    kHdrGlowBright4, // kHdrGlowBright with 4 taps of the picture instead of 16
    kHdrShadowSoft,  // SoftenShadow
    kHdrUpscaleNight, // kHdrUpscale, kHdrUpscaleDepth and kHdrMenuGrade with the night shift of every pixel
    kHdrUpscaleDepthNight,
    kHdrMenuGradeNight,
    kHdrMenuGradeBlur, // kHdrMenuGrade with the radial blur of the original's menus (menublur)
    kHdrGradeNight,    // the vignette of kHdrGrade and NightLess, for picture x v - less x v x (1 - picture)
    kHdrPassCount
};

struct HdrProgram
{
    SceGxmShaderPatcherId fid = nullptr;
    const SceGxmProgram* prog = nullptr;
    const SceGxmProgramParameter* k = nullptr;
    SceGxmFragmentProgram* fp[kOutputFormats] = {};
    bool failed = false;
};

struct PostFxState
{
    GxmRenderer* owner = nullptr;
    SceGxmShaderPatcher* patcher = nullptr;

    // Built-in 1.0x textured blit pipeline (created lazily on first CopyTarget/BlitSlotRect so backend_shaders
    // cached boots never load SceShaccCg).
    bool blitAttempted = false;
    bool blitReady = false;
    SceGxmShaderPatcherId vid = nullptr;
    SceGxmShaderPatcherId fid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    SceGxmFragmentProgram* fpOpaque[kOutputFormats] = {}; // by output register format, OutputIndex
    const SceGxmProgram* vsProg = nullptr;
    gxm::GpuBlock stripIndices;
    HdrProgram hdr[kHdrPassCount][2]; // [0] = -O2, [1] = -O3 (postopt=1)
    // Exposure (R32F, 8 x 8, all texels equal) of this and the last frame, log luminance, bloom work targets.
    TargetHandle exposure[2] = {kNoTarget, kNoTarget};
    TargetHandle logLum = kNoTarget, logLumSmall = kNoTarget;
    TargetHandle star[2] = {kNoTarget, kNoTarget};
    TargetHandle bloomSum = kNoTarget;
    TargetHandle ldr = kNoTarget; // tone mapped picture before the radial blur, made on first use
    uint32_t exposureIndex = 0;
    uint32_t exposureFrame = 0;
    bool exposureValid = false;
    // Exposure of directbb=1
    exposure::Vignette vignetteStrength;
    float vignetteUndone[4] = {}; // exposure::UndoVignette
    exposure::Shown shown[FUELGX_DISPLAY_BUFFERS]; // how the picture in each buffer was made
    float directExposure = 0.0f;                   // the last one, 0: none measured yet
    uint32_t directSkip = 0;                       // pictures from before the last reset
    bool directMenu = false;                       // a menu lies over the picture
    float directShown = 0.0f;                      // ShownExposure
    bool directClear = false;                      // directExposure was measured without a menu
    float directBase = 0.0f;                       // the estimate at that time
    uint32_t directPlace = 0;
    float directEstimate = 0.0f;
    float directLum = 0.0f; // gHDRSettings.y of it
    bool hdrTargetsTried = false;

    // Quad indices and ring memory for both blits and Vertex2D_Z fx.phl passes.
    bool ringInit = false;
    gxm::FrameRing ring;
    uint32_t ringFrame = 0xFFFFFFFFu;
    gxm::GpuBlock quadIndices;

    // Lazy 1x1 fallback textures for fx.phl passes: white (1.0 adapted luminance) and black (0.0 bloom).
    uint16_t whiteSlot = kNoTextureSlot;
    uint16_t blackSlot = kNoTextureSlot;
    uint16_t clearSlot = kNoTextureSlot; // black with alpha 0

    postfx::Config cfg;
    postfx::Stats stats;
};

PostFxState g_pf;

tune::Tunable gRadialBlur("radialblur", 1); // 1 = speed radial blur on, 0 = off (skips LDR target + back-buffer radial pass)
tune::Tunable gBloomMode("bloom", 2);       // 2 = full 7-pass bloom + star, 1 = 3-pass bloom (no star), 0 = bloom off
tune::Tunable gExpEvery("expevery", 8);     // run auto-exposure every nth frame (reuse last adapted exposure on skipped frames)
tune::Tunable gPostOpt("postopt", 1);       // 1 = compile post-FX HDR shaders with -O3
tune::Tunable gBeamRect("beamrect", 1);    // 1 = the enlarging quad writes the depth for the light beams only in their tiles, 2 = and logs them
tune::Tunable gDirectBb("directbb", 0);     // 1 = render main 3D directly to T01 back buffer with inline tone-mapping
tune::Tunable gDirectGrade("directgrade", 1); // 1 = vignette, tint and night shift over the picture of directbb=1
tune::Tunable gMenuTint("menutint", 0);       // 1 = behind a menu directbb=1 tints by luminance, as the passes do
tune::Tunable gMenuBlur("menublur", 0);       // 1 = and with menutint blurs it towards the edges, as the original does
tune::Tunable gDirectExposure("directexp", 1); // 1 = the exposure of directbb=1 is measured, 0 = estimated from the light
tune::Tunable gExposurePartly("exppartly", 1); // 1 = the meter counts a white channel beside one that is not as 1.5 instead of 6
// > 0: this exposure times 10000 instead of the measured or estimated one, to compare pictures in Vita3K.
tune::Tunable gDirectExposureFix("directexpfix", 0);
tune::Tunable gDirectShift("directshift", 0); // percent of one night shift for the whole picture; replaced by nightshift and nightless, off in every preset
tune::Tunable gNightLess("nightless", 0);     // percent of exposure::NightLess: the night shift as far as blending can do it, where nightshift is 0
tune::Tunable gNightShift("nightshift", 1);   // 1 = the night shift of every pixel by its own luminance, as ph_tonemapping
tune::Tunable gGlow("hglow", 0);           // horizon glow of directbb=1: strength in percent, 0 = off
tune::Tunable gGlowLevel("hglowlevel", 55); // percent of white (luminance of the picture) from which a pixel glows
tune::Tunable gGlowBand("hglowband", 22);   // half height of the band round the horizon, percent of the screen's height
tune::Tunable gGlowSpill("hglowspill", 12); // percent of the screen's height that the light spills down below the horizon
tune::Tunable gGlowSpillMost("hglowspillmost", 30); // percent: the most that the spill adds to what lies on or under the horizon
tune::Tunable gGlowDay("hglowday", 100);     // percent of the strength with the sun high (a low sun has all of it)
tune::Tunable gGlowSky("hglowsky", 100);     // percent of that above the horizon with the sun high: the edge counts, not the sky
// "Thick" air round a low sun, both 0 = the plain glow. The picture is cut at white, so what lies near the sun is weighed up by
// its place: hglowhdr times what is near white there, hglowsun a warm veil as bright as the sky at the sun.
tune::Tunable gGlowHdr("hglowhdr", 0);     // tenths: 50 = a white texel at the sun counts six times
tune::Tunable gGlowSun("hglowsun", 0);     // strength of the veil in percent
// Screen distance below the horizon says nothing about depth: a crest close by got as much spill as far ground. The glow is
// added in the scene of the world, so its depth is still there: metres from the camera where the spill on the ground begins.
// The veil and the sky's glow stay on near things, unless hglowthings keeps all of it off them.
tune::Tunable gGlowNear("hglownear", 0);          // metres, 0 = everywhere
// Metres from the camera within which nothing gets any of the glow while the sun stands in open sky (glow::OpenSun): there the
// PC's lorries, flags and cranes are dark. 0 = near things get the veil and the sky's glow as well.
tune::Tunable gGlowThings("hglowthings", 0);
// Percent of the glow and the veil that is left with the sun in open sky (glow::OpenSun): the PC's sky at Sand Dunes has little of it.
tune::Tunable gGlowOpen("hglowopen", 100);
// 1: whether ground covers the sun is asked of the ground as it is, 0: of the bare height map, as before
tune::Tunable gGlowGround("hglowground", 1);
// > 0: with the sun in open sky the glow follows the bloom the original has at this light and exposure (glow::OriginalBloom): share,
// near limit and colour, and from a hilltop it begins at the skyline. The value is the most that the spill then adds, in percent.
tune::Tunable gGlowBloom("hglowbloom", 0);
// > 0: by day (glow::LowSun 0) the glow is the bloom of the original in strength, colour and reach (glow::SunLobe), in percent of it,
// however high the sun stands (hglowhigh no longer ends it). No pass where the original has next to no bloom. 0 = as before.
tune::Tunable gGlowDaySky("hglowdaysky", 0); // percent of what the original's formulas take away from it on the open sky; 0: all of it stays there
// 1: the draws of the glow mark in the picture's alpha where only the sky's share was laid, and the bright pass takes out just that. 0: it takes out
// all of it everywhere; then the more glow there is the less the next one gets from the sky, and it can swing from one result to the next.
tune::Tunable gGlowSkyMark("hglowskymark", 1);
// 1: the bright pass takes the glow of the picture before out as kHdrGlowCorner laid it on, 0: as if there were no vignette; in dark corners
// the glow then jumped between two states
tune::Tunable gGlowUndo("hglowundo", 1);
// Percent: a strong glow is cut by its brightest channel and keeps its hue. Cut channel by channel its orange turned yellow, and red things
// before the sky green. 0: as before
tune::Tunable gGlowHue("hglowhue", 100);
tune::Tunable gGlowDayBloom("hglowdaybloom", 0);
// The day glow: a white sky gives no light with more green than this percent of its red (glow::NoGreener), unless the original's own bloom is that
// green. 0 = no limit, as before.
tune::Tunable gGlowGreen("hglowgreen", 0);
// The most that the day glow adds to the ground, in percent (hglowbloom is that of a low sun). 0 = that one by day too, as before.
tune::Tunable gGlowDayMost("hglowdaymost", 0);
// A sun in open sky makes several times the air of one behind a hill: a cap, so that the strength for the hill does not wash
// an open sky (percent, 0 = none).
tune::Tunable gGlowVeilMost("hglowveilmost", 0);
// The veil below the horizon, percent of that above it: a wide veil lies on the near ground too.
tune::Tunable gGlowVeilGround("hglowveilground", 100);
tune::Tunable gGlowVeilSize("hglowveilsize", 75); // radius of the veil round the sun, percent of the screen's height
tune::Tunable gGlowVeilFlat("hglowveilflat", 0);  // percent: 0 = the veil falls off steeply from the sun, 100 = evenly

// What the glow costs on the console can be had cheaper; each of these can be switched while driving.
tune::Tunable gGlowHigh("hglowhigh", 52);  // percent of the sun's height (y of its direction): nothing above, 0 = no limit
tune::Tunable gGlowMeter("hglowmeter", 1); // 1 = the meter allows for the HUD and for the spill that near pixels do not get
tune::Tunable gGlowAdd("hglowadd", 1);     // 1 = two draws only below the horizon, programs of a few operations
tune::Tunable gGlowEvery("hglowevery", 1); // 2 = bright and blur in one picture, compose in the next; 3 = one of them per picture
tune::Tunable gGlowTaps("hglowtaps", 16);  // 4 = the bright pass reads a quarter as much of the picture

// To tell what the bright pass costs apart on the console: waiting for the picture, reading it, or neither.
tune::Tunable gGlowSrc("hglowsrc", 0);       // 1 = the picture two back instead of the last one; 2 = none is read (no glow)
tune::Tunable gGlowRows("hglowrows", 1); // the compose pass only over the rows that the glow can reach, the rest is black either way
// Tenths of a level of 255: where the glow would add less than this everywhere, its passes are left out (glow::Worth). 0: never
tune::Tunable gGlowLeast("hglowleast", 0);
tune::Tunable gGlowSrcRows("hglowsrcrows", 1); // the bright pass only over the rows above the horizon, the rest stays black
tune::Tunable gGlowOrder("hgloworder", 0);     // 1 = the small scenes behind the display scene, from the picture just drawn

tune::Tunable gGlowAuto("hglowauto", 1); // 1 = the glow leaves when 30 pictures a second cannot be held (glow::Relief)

// For the emulator only: the safety net sees this many late pictures from the 30th moving one on, then roomy ones, instead of
// the real times. Pictures of a camera that stands (the waits for a screenshot) do not count.
tune::Tunable gGlowAutoTest("hglowautotest", 0);

// Small pictures of the glow. One result for each display buffer: the next picture and the exposure meter take it out again.
constexpr uint32_t kGlowWidth = 128u, kGlowHeight = 72u;
constexpr uint32_t kGlowColumns = glow::kCoverColumns, kGlowRows = glow::kCoverRows; // cells of the screen that a 2D draw lies on
struct GlowView
{
    bool set = false;
    float view[16] = {}, proj[16] = {}, eye[3] = {}, forward[3] = {}, sun[3] = {}; // sun: towards it, y <= 0 at night
    float openSun = 0.0f, skyline = 0.0f, bloom[3] = {}, lobe[6] = {};
    float source = 1.0f;
};
struct GlowState
{
    GlowView next, frame;                   // given by the game, taken by the picture being drawn
    glow::Cover coverNext;                  // 2D draws of the queued picture
    uint32_t coverFrame[kGlowRows] = {};    // of the picture being drawn
    uint32_t coverBefore[kGlowRows] = {};   // of the picture before
    uint32_t coverOlder[kGlowRows] = {};    // and of the one before that
    float eye[3] = {}, forward[3] = {};     // of the picture before
    bool before = false;                    // the picture before is one of the world, seen nearly as this one
    bool tried = false;
    bool ready = false; // this picture has a result to lay over it
    TargetHandle bright = kNoTarget, wide = kNoTarget;
    TargetHandle result[FUELGX_DISPLAY_BUFFERS] = {};
    bool shown[FUELGX_DISPLAY_BUFFERS] = {}; // the result of this buffer lies in its picture
    float rows[2] = {0.0f, 1.0f};
    float behind = -1.0f; // depth behind which the spill is added; -1: everywhere, in one draw
    float things = -1.0f; // depth behind which the rest is added; -1: everywhere
    float sky = 1.0f;     // the share of all that the open sky gets
    float skyline = 0.0f, bloom[3] = {}, lobe[6] = {}; // evened out like openSun
    float strength = 0.0f;                              // of the last picture, for the log
    float openSun = 0.0f; // of the last pictures: ground that goes by before the sun does not make it jump
    float split = 0.0f;   // the row from which there may be spill
    // The result that is laid over the picture: with hglowevery=2 it may be that of the picture before, moved with the view.
    bool have = false;
    uint32_t phase = 0u, latest = 0u;
    float latestView[16] = {};
    float shift[2] = {0.0f, 0.0f};
    // For each display buffer, to take the glow out again: which result, moved by how much, where the horizon lay and how far
    // below it a level ground is nearer than hglownear (0: everywhere the same).
    uint32_t used[FUELGX_DISPLAY_BUFFERS] = {};
    float usedShift[FUELGX_DISPLAY_BUFFERS][2] = {};
    glow::Band usedHorizon[FUELGX_DISPLAY_BUFFERS];
    float nearBelow[FUELGX_DISPLAY_BUFFERS] = {};
    float usedSky[FUELGX_DISPLAY_BUFFERS] = {};
    bool usedCorner[FUELGX_DISPLAY_BUFFERS] = {}; // kHdrGlowCorner laid it on
    uint32_t usedCover[FUELGX_DISPLAY_BUFFERS][kGlowRows] = {}; // and the cells with 2D draws, which lie over the glow
    glow::Relief relief;
    glow::Worth worth;
    uint64_t lastAt = 0u;
    float cpuMs = 0.0f; // of the picture before the one that is drawn (HandOverGlow)
    uint32_t lateSeen = 0u; // fuelgx_device_late_pictures() at the last picture
    float testEye[3] = {}; // hglowautotest
    bool restart = true;   // of the net, at the next picture
    float netEye[3] = {}, netForward[3] = {}; // to tell a jump of the camera
    int testPictures = 0;
    // The small scenes of this picture.
    struct Job
    {
        bool waiting = false; // for the display scene to end
        bool fresh = false, blurs = false, composes = false;
        int brightPass = 0;
        uint32_t next = 0u;
        float above = 1.0f; // the height down to which the picture can hold a source
        float reach[2] = {0.0f, 1.0f}; // the rows of the result that can hold light, whole texels
        float bright[5][4] = {}, wide[1][4] = {}, compose[10][4] = {};
        float view[16] = {};
    } job;
};
GlowState g_glow;
std::atomic<uint32_t> g_glowPictures[4] = {}; // since the last GlowReport: of the world, with the glow, without because it would add nothing, taken out by the net

bool EnsureRing()
{
    if (!g_pf.ringInit)
    {
        if (!g_pf.ring.Init(32u * 1024u, FUELGX_DISPLAY_BUFFERS))
            return false;
        g_pf.ringInit = true;
        g_pf.ringFrame = 0xFFFFFFFFu;
    }
    const uint32_t f = gxm::BuffersFrame();
    if (g_pf.ringFrame != f)
    {
        g_pf.ring.BeginFrame();
        g_pf.ringFrame = f;
    }
    return true;
}

const uint16_t* EnsureQuadIndices()
{
    if (!g_pf.quadIndices.base)
    {
        if (!gxm::GpuBlockAlloc(g_pf.quadIndices, FUELGX_MEM_LPDDR, 64, 16, SCE_GXM_MEMORY_ATTRIB_READ))
            return nullptr;
        uint16_t* ix = static_cast<uint16_t*>(g_pf.quadIndices.base);
        ix[0] = 0; ix[1] = 1; ix[2] = 2;
        ix[3] = 2; ix[4] = 1; ix[5] = 3;
    }
    return static_cast<const uint16_t*>(g_pf.quadIndices.base);
}

uint16_t EnsureFallbackTex(bool white)
{
    uint16_t& slot = white ? g_pf.whiteSlot : g_pf.blackSlot;
    if (slot != kNoTextureSlot && IsTextureSlotValid(slot))
        return slot;
    // A8R8G8B8 in GXM memory order: bytes B, G, R, A.
    const uint8_t px[4] = {white ? (uint8_t)0xFF : (uint8_t)0x00,
                           white ? (uint8_t)0xFF : (uint8_t)0x00,
                           white ? (uint8_t)0xFF : (uint8_t)0x00,
                           0xFF};
    TextureCreateDesc td;
    td.engineFormat = 12;
    td.width = 1;
    td.height = 1;
    td.mipCount = 1;
    td.pixels = px;
    slot = CreateTextureSlot(td);
    return slot;
}

uint16_t EnsureClearTex()
{
    if (g_pf.clearSlot != kNoTextureSlot && IsTextureSlotValid(g_pf.clearSlot))
        return g_pf.clearSlot;
    const uint32_t px = 0;
    TextureCreateDesc td;
    td.engineFormat = 12;
    td.width = td.height = 1;
    td.pixels = &px;
    g_pf.clearSlot = CreateTextureSlot(td);
    return g_pf.clearSlot;
}

bool EnsureBlitPipeline()
{
    if (g_pf.blitReady)
        return true;
    if (g_pf.blitAttempted || !g_pf.patcher)
        return false;
    g_pf.blitAttempted = true;

    static const char* kBlitVs =
        "void main(float2 aPosition, float2 aUv, float4 out vPosition : POSITION, float2 out vUv : TEXCOORD0)\n"
        "{\n"
        "  vPosition = float4(aPosition, 0.0f, 1.0f);\n"
        "  vUv = aUv;\n"
        "}\n";
    static const char* kBlitFs =
        "float4 main(float2 vUv : TEXCOORD0, uniform sampler2D uTex)\n"
        "{\n"
        "  return tex2D(uTex, vUv);\n"
        "}\n";

    const SceGxmProgram* vs = gxm::CompileOrLoad("fuelgx_postfx_blit_vs.cg", kBlitVs, SCE_SHACCCG_PROFILE_VP);
    const SceGxmProgram* fs = gxm::CompileOrLoad("fuelgx_postfx_blit_fs.cg", kBlitFs, SCE_SHACCCG_PROFILE_FP);
    if (!vs || !fs)
    {
        FUELGX_LOG("postfx: blit shader compile failed\n");
        return false;
    }
    int r = sceGxmShaderPatcherRegisterProgram(g_pf.patcher, vs, &g_pf.vid);
    if (r >= 0)
        r = sceGxmShaderPatcherRegisterProgram(g_pf.patcher, fs, &g_pf.fid);
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(vs, "aPosition");
    const SceGxmProgramParameter* aUv = sceGxmProgramFindParameterByName(vs, "aUv");
    if (r < 0 || !aPos || !aUv)
    {
        FUELGX_LOG("postfx: blit register/params failed (0x%08X)\n", (unsigned)r);
        return false;
    }
    SceGxmVertexAttribute at[2];
    memset(at, 0, sizeof(at));
    at[0].streamIndex = 0; at[0].offset = 0; at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[0].componentCount = 2; at[0].regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    at[1].streamIndex = 0; at[1].offset = 8; at[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[1].componentCount = 2; at[1].regIndex = sceGxmProgramParameterGetResourceIndex(aUv);
    SceGxmVertexStream st;
    st.stride = sizeof(BlitVertex);
    st.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(g_pf.patcher, g_pf.vid, at, 2, &st, 1, &g_pf.vp);
    const SceGxmBlendInfo blend = gxm::MakeBlendInfo(static_cast<uint8_t>(SCE_GXM_COLOR_MASK_ALL));
    for (int i = 0; r >= 0 && i < kOutputFormats; ++i)
        r = sceGxmShaderPatcherCreateFragmentProgram(g_pf.patcher, g_pf.fid, kOutputFormat[i], SCE_GXM_MULTISAMPLE_NONE,
                                                     &blend, vs, &g_pf.fpOpaque[i]);
    g_pf.vsProg = vs;
    if (r < 0)
    {
        FUELGX_LOG("postfx: blit program create failed (0x%08X)\n", (unsigned)r);
        return false;
    }
    if (!gxm::GpuBlockAlloc(g_pf.stripIndices, FUELGX_MEM_LPDDR, 64, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return false;
    uint16_t* idx = static_cast<uint16_t*>(g_pf.stripIndices.base);
    static_assert(kMaxShadowOutline <= 32u, "64 bytes");
    for (uint16_t i = 0; i < 32; ++i)
        idx[i] = i;
    g_pf.blitReady = true;
    return true;
}

uint32_t PackRgbaU8(const Vec4f& c)
{
    auto q8 = [](float v) -> uint32_t {
        if (!(v > 0.0f)) v = 0.0f;
        if (v > 1.0f) v = 1.0f;
        return static_cast<uint32_t>(v * 255.0f + 0.5f);
    };
    // Memory order R, G, B, A (already swapped for GXM decl 25 T_D3DCOLOR).
    return q8(c.x) | (q8(c.y) << 8) | (q8(c.z) << 16) | (q8(c.w) << 24);
}

void PutBlockVec(uint8_t* blk, uint32_t off, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    memcpy(blk + off, v, sizeof(v));
}

} // namespace

namespace gxm
{

void PostFxInit(GxmRenderer* owner, SceGxmShaderPatcher* patcher)
{
    g_pf = PostFxState();
    g_glow = GlowState();
    g_pf.owner = owner;
    g_pf.patcher = patcher;
}

void PostFxTerm(SceGxmShaderPatcher* patcher)
{
    if (patcher)
    {
        for (SceGxmFragmentProgram* fp : g_pf.fpOpaque)
            if (fp) sceGxmShaderPatcherReleaseFragmentProgram(patcher, fp);
        for (int pass = 0; pass < kHdrPassCount; ++pass)
            for (int opt = 0; opt < 2; ++opt)
            {
                HdrProgram& h = g_pf.hdr[pass][opt];
                for (SceGxmFragmentProgram* fp : h.fp)
                    if (fp) sceGxmShaderPatcherReleaseFragmentProgram(patcher, fp);
                if (h.fid) sceGxmShaderPatcherUnregisterProgram(patcher, h.fid);
            }
        if (g_pf.vp) sceGxmShaderPatcherReleaseVertexProgram(patcher, g_pf.vp);
        if (g_pf.fid) sceGxmShaderPatcherUnregisterProgram(patcher, g_pf.fid);
        if (g_pf.vid) sceGxmShaderPatcherUnregisterProgram(patcher, g_pf.vid);
    }
    if (g_tt.owner)
    {
        if (g_pf.whiteSlot != kNoTextureSlot)
            g_tt.owner->ReleaseTextureSlot(g_pf.whiteSlot);
        if (g_pf.blackSlot != kNoTextureSlot)
            g_tt.owner->ReleaseTextureSlot(g_pf.blackSlot);
        if (g_pf.clearSlot != kNoTextureSlot)
            g_tt.owner->ReleaseTextureSlot(g_pf.clearSlot);
    }
    GpuBlockFree(g_pf.stripIndices);
    GpuBlockFree(g_pf.quadIndices);
    if (g_pf.ringInit)
        g_pf.ring.Term();
    g_pf = PostFxState();
}

void PostFxOnKindChange(GxmRenderer& r, uint8_t newKind, uint8_t oldKind, bool sceneOpen)
{
    if (newKind == oldKind)
        return;
    // Leaving kind 0x0E (0x00877150): reset two-sided stencil, STENCILFUNC LESSEQUAL, STENCILPASS KEEP, ZFUNC LESSEQUAL.
    if (oldKind == 0x0Eu)
    {
        SetStencilState(StencilShadowVolumeLeave());
        if (sceneOpen && g_tt.ctx)
            ApplyRenderFlags(g_tt.ctx, flag::kDefault, ClipYFlipped());
        g_pf.stats.stencilLeaves++;
    }
    // Entering kind 0x0E (0x00877090): clear stencil to 0, configure shadow-volume two-sided stencil + ZFUNC LESS.
    if (newKind == 0x0Eu)
    {
        SetStencilState(StencilShadowVolumeEnter(g_pf.cfg.stencilZFailMode, g_pf.cfg.stencilTwoSided));
        if (sceneOpen && g_tt.ctx && g_tt.active >= 0)
        {
            r.Clear(0, 0, FUELGX_SCREEN_W, FUELGX_SCREEN_H, nullptr, 1.0f, 0, ClearStencil);
            ApplyStencilState(g_tt.ctx, GetStencilState(), ClipYFlipped());
        }
        g_pf.stats.stencilEnters++;
    }
}

void PostFxNoteScreenCopy(uint8_t triggerKind)
{
    if (triggerKind == 0x10u)
        g_pf.stats.screenCopyOk10++;
    else
        g_pf.stats.screenCopyOk15++;
}

} // namespace gxm

namespace postfx
{

bool BlitSlotRect(uint16_t srcSlot, TargetHandle dst, float x0, float y0, float x1, float y1,
                  float u0, float v0, float u1, float v1, bool linearFilter, bool keepDstSceneOpen)
{
    using namespace gxm;
    if (!g_tt.owner || !g_tt.ctx || srcSlot == kNoTextureSlot || !IsTextureSlotValid(srcSlot))
        return false;
    if (!EnsureTarget(dst) || !EnsureBlitPipeline() || !EnsureRing())
        return false;
    EndItemStateRun();

    // Never sample a target whose scene is currently open.
    if (TargetSlotInOpenScene(srcSlot))
        g_tt.owner->EndTargetScene();

    bool openedHere = false;
    if (g_tt.active != dst)
    {
        if (g_tt.active != kNoTarget)
            g_tt.owner->EndTargetScene();
        if (!g_tt.owner->BeginTargetScene(dst, 0, 1.0f, 0, false))
            return false;
        openedHere = true;
    }

    const Target& t = g_tt.t[dst];
    const float tw = static_cast<float>(t.width);
    const float th = static_cast<float>(t.height);
    if (x1 <= x0 || y1 <= y0)
    {
        x0 = 0.0f; y0 = 0.0f;
        x1 = tw;   y1 = th;
    }

    BlitVertex* v = static_cast<BlitVertex*>(g_pf.ring.Alloc(4u * sizeof(BlitVertex), 16));
    if (!v)
    {
        if (openedHere && !keepDstSceneOpen)
            g_tt.owner->EndTargetScene();
        return false;
    }
    const float nx0 = x0 / tw * 2.0f - 1.0f;
    const float nx1 = x1 / tw * 2.0f - 1.0f;
    const float ny0 = 1.0f - y0 / th * 2.0f;
    const float ny1 = 1.0f - y1 / th * 2.0f;
    v[0] = {nx0, ny0, u0, v0}; // TL
    v[1] = {nx1, ny0, u1, v0}; // TR
    v[2] = {nx0, ny1, u0, v1}; // BL
    v[3] = {nx1, ny1, u1, v1}; // BR

    SceGxmContext* ctx = g_tt.ctx;
    EndItemStateRun();
    ApplyFullViewport(t);
    ApplyRenderFlags(ctx, 0x2Cu, false); // depth off, depth write off, blend off, alpha test off, cull none, RGBA
    sceGxmSetVertexProgram(ctx, g_pf.vp);
    sceGxmSetFragmentProgram(ctx, g_pf.fpOpaque[OutputIndex(t.color)]);

    SamplerState ss;
    ss.minFilter = ss.magFilter = linearFilter ? kFilterLinear : kFilterPoint;
    ss.mipFilter = kMipFilterDisabled;
    ss.addrU = ss.addrV = kAddrClamp;
    const bool bound = BindFragmentTexture(ctx, 0, srcSlot, ss);
    int r = -1;
    if (bound)
    {
        sceGxmSetVertexStream(ctx, 0, v);
        r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, g_pf.stripIndices.base, 4);
    }
    ApplyRenderFlags(ctx, flag::kDefault, ClipYFlipped());

    if (openedHere && !keepDstSceneOpen)
        g_tt.owner->EndTargetScene();

    if (!bound || r < 0)
    {
        FUELGX_LOG("FAIL postfx::BlitSlotRect(slot %u -> target %d) bound=%d r=0x%08X\n",
                   (unsigned)srcSlot, (int)dst, (int)bound, (unsigned)r);
        return false;
    }
    g_pf.stats.copyCount++;
    return true;
}

bool CopyTargetRect(TargetHandle src, TargetHandle dst, float x0, float y0, float x1, float y1,
                    float u0, float v0, float u1, float v1, bool linearFilter, bool keepDstSceneOpen)
{
    if (src == dst || !IsTargetValid(src))
        return false;
    const uint16_t slot = TargetTextureSlot(src);
    if (slot == kNoTextureSlot)
    {
        FUELGX_LOG("postfx::CopyTargetRect: source target %d has no texture slot\n", (int)src);
        return false;
    }
    return BlitSlotRect(slot, dst, x0, y0, x1, y1, u0, v0, u1, v1, linearFilter, keepDstSceneOpen);
}

bool CopyTarget(TargetHandle src, TargetHandle dst, bool linearFilter)
{
    if (!IsTargetValid(dst))
        return false;
    TargetInfo info;
    if (!GetTargetInfo(dst, &info))
        return false;
    return CopyTargetRect(src, dst, 0.0f, 0.0f, static_cast<float>(info.width), static_cast<float>(info.height),
                          0.0f, 0.0f, 1.0f, 1.0f, linearFilter, false);
}

bool RunFxPass(const FxPassDesc& desc, gameshader::DrawOutcome* outOutcome)
{
    using namespace gxm;
    if (outOutcome)
        *outOutcome = gameshader::DrawOutcome();
    if (!g_tt.owner || !g_tt.ctx || !EnsureTarget(desc.dst) || !EnsureRing())
        return false;
    const uint16_t* qidx = EnsureQuadIndices();
    if (!qidx)
        return false;

    gameshader::PassKey key;
    key.variantSelector = 0;
    key.shaderId = 0x10; // Vertex2D_Z (decl 25)
    key.kind = desc.fxKind;
    key.materialFlags = 0;
    key.materialBits = 1;
    key.rendererMaskA = 0;
    key.rendererMaskB = 0xFFFF;
    gameshader::Selection sel;
    if (!gameshader::SelectTechnique(key, &sel) || sel.passCount <= 0 ||
        sel.pass[0].vsProgram < 0 || sel.pass[0].psProgram < 0)
    {
        return false;
    }

    // End the open scene if any bound sampler belongs to it.
    for (int i = 0; i < 5; ++i)
        if (desc.samplerSlot[i] != kNoTextureSlot && TargetSlotInOpenScene(desc.samplerSlot[i]))
            g_tt.owner->EndTargetScene();

    bool openedHere = false;
    if (g_tt.active != desc.dst)
    {
        if (g_tt.active != kNoTarget)
            g_tt.owner->EndTargetScene();
        if (!g_tt.owner->BeginTargetScene(desc.dst, 0, 1.0f, 0, false))
            return false;
        openedHere = true;
    }

    const Target& t = g_tt.t[desc.dst];
    const float tw = static_cast<float>(t.width);
    const float th = static_cast<float>(t.height);
    const float x0 = desc.dstX;
    const float y0 = desc.dstY;
    const float x1 = x0 + (desc.dstW > 0.0f ? desc.dstW : tw);
    const float y1 = y0 + (desc.dstH > 0.0f ? desc.dstH : th);

    Vertex2D* v = static_cast<Vertex2D*>(g_pf.ring.Alloc(4u * sizeof(Vertex2D), 16));
    if (!v)
    {
        if (openedHere && !desc.keepDstSceneOpen)
            g_tt.owner->EndTargetScene();
        return false;
    }
    const uint32_t col = PackRgbaU8(desc.color);
    const float z = 1.0f;
    v[0] = {x0, y0, z, col, desc.u0, desc.v0};
    v[1] = {x1, y0, z, col, desc.u1, desc.v0};
    v[2] = {x0, y1, z, col, desc.u0, desc.v1};
    v[3] = {x1, y1, z, col, desc.u1, desc.v1};

    const uint16_t white = EnsureFallbackTex(true);
    const uint16_t black = EnsureFallbackTex(false);
    static const char* const kSamplerNames[5] = {"s0", "s1", "s2", "s3", "s4"};
    gameshader::TextureBinding bindings[6];
    for (int i = 0; i < 5; ++i)
    {
        uint16_t s = desc.samplerSlot[i];
        if (s == kNoTextureSlot)
            s = (i == 1) ? white : black;
        SamplerState st;
        st.minFilter = st.magFilter = desc.samplerLinear[i] ? kFilterLinear : kFilterPoint;
        st.mipFilter = kMipFilterDisabled;
        st.addrU = st.addrV = kAddrClamp;
        bindings[i] = {kSamplerNames[i], s, st};
    }
    // Also alias sDiffuse -> s0 for fxKind == 0 (base.phl#ph_2d).
    bindings[5] = {"sDiffuse", bindings[0].slot, bindings[0].state};

    gameshader::DrawRequest req;
    req.vsProgram = sel.pass[0].vsProgram;
    req.psProgram = sel.pass[0].psProgram;
    req.decl = sel.decl;
    const bool blendEnable = (desc.packedFlags & flag::kBlend) != 0;
    req.fragmentVariant = FragmentVariantIndex(blendEnable, desc.blendMode, desc.packedFlags);
    req.packedFlags = desc.packedFlags;
    req.geometry.stream[0] = v;
    req.geometry.indices = qidx;
    req.geometry.indexCount = 6;
    req.geometry.primitive = SCE_GXM_PRIMITIVE_TRIANGLES;
    req.textures = bindings;
    req.textureCount = 6;
    req.defaultTexture2D = black;
    req.defaultTextureCube = kNoTextureSlot;

    gameshader::DrawOutcome outcome;
    {
        ScopedPostFxView viewScope(t.width, t.height);
        ApplyFullViewport(t);
        outcome = gameshader::Draw(req);
    }
    if (outOutcome)
        *outOutcome = outcome;

    if (openedHere && !desc.keepDstSceneOpen)
        g_tt.owner->EndTargetScene();

    if (outcome.status == gameshader::DrawStatus::Ok)
    {
        g_pf.stats.fxPassCount++;
        return true;
    }
    return false;
}

void SetConfig(const Config& cfg) { g_pf.cfg = cfg; }
const Config& GetConfig() { return g_pf.cfg; }
bool IsSceneCopyEnabled() { return g_pf.cfg.sceneCopyEnabled; }
bool DirectBackBufferEnabled() { return gDirectBb.get() > 0 && g_pf.cfg.toneMappingEnabled; }

void WriteDefaultThreadViewport(Renderer* r)
{
    if (!r)
        return;
    uint8_t* blk = static_cast<uint8_t*>(r->AcquireStateBlock(32));
    if (!blk)
        return;
    memset(blk + 0x10, 0, 0x60);
    // gToneMapping (+0x10): grayLevel, whiteLevel, minExposure, maxExposure
    PutBlockVec(blk, 0x10, 0.18f, 1.0f, 0.25f, 4.0f);
    // gBlueShift (+0x20): large .w disables dark blue-shift by default
    PutBlockVec(blk, 0x20, 0.2f, 0.35f, 1.0f, 1000.0f);
    // gBloom (+0x30): lumScale, bias, scale, starAmount
    PutBlockVec(blk, 0x30, 1.0f, 0.5f, 0.5f, 0.0f);
    // gHDRSettings (+0x40): dtime, screenLuminance (must be > 0), directExposure*0.60 (directbb=1), hdrScale
    PutBlockVec(blk, 0x40, 0.02f, 0.3f, 0.10f, 1.0f);
    // gTintLerp (+0x50): tintRgb, alpha = 0 (identity)
    PutBlockVec(blk, 0x50, 1.0f, 1.0f, 1.0f, 0.0f);
    // gGlobalWetness (+0x60)
    PutBlockVec(blk, 0x60, 0.0f, 0.0f, 0.0f, 0.0f);
}

namespace
{

// One fragment source per HdrPass. k[] is filled by RunPostFxChain.
const char* HdrSource(int pass)
{
#define HDR_HEAD "float4 main(float2 uv : TEXCOORD0, uniform sampler2D s0 : TEXUNIT0"
#define HDR_K ", uniform float4 k[12])\n{\n"
// k[2] = gBlueShift, .w over the exposure (exposure::NightWeight): dark pixels are at the foot of the curve, which is straight there.
#define HDR_NIGHT \
    "  half l = dot(p, half3(0.2125h, 0.7154h, 0.0721h));\n" \
    "  half b = 1.0h - saturate(half(k[2].w) * l);\n" \
    "  p = lerp(p, half3(k[2].xyz) * l, b * b);\n"
    switch (pass)
    {
    case kHdrShrink: // One source pixel, as in the original: an average would push small highlights under the bloom threshold
        return HDR_HEAD ") {\n  return float4(tex2D(s0, uv).rgb, 1.0f);\n}\n";
    case kHdrLogLum: // k[0].xy = quarter of a destination texel
        return HDR_HEAD HDR_K
               "  float3 w = float3(0.3f, 0.59f, 0.11f);\n"
               "  float4 l;\n"
               "  l.x = dot(tex2D(s0, uv - k[0].xy).rgb, w);\n"
               "  l.y = dot(tex2D(s0, uv + k[0].xy).rgb, w);\n"
               "  l.z = dot(tex2D(s0, uv + float2(k[0].x, -k[0].y)).rgb, w);\n"
               "  l.w = dot(tex2D(s0, uv + float2(-k[0].x, k[0].y)).rgb, w);\n"
               "  l = log(max(l, 0.001f));\n"
               "  float a = dot(l, 0.25f);\n"
               "  return float4(a, a, a, 1.0f);\n}\n";
    case kHdrAverage: // k[0].xy = 2 source texels
        return HDR_HEAD HDR_K
               "  float a = 0.0f;\n"
               "  for (int y = 0; y < 4; y++)\n"
               "    for (int x = 0; x < 4; x++)\n"
               "      a += tex2D(s0, uv + (float2(x, y) - 1.5f) * k[0].xy).r;\n"
               "  a *= 0.0625f;\n"
               "  return float4(a, a, a, 1.0f);\n}\n";
    case kHdrExposure: // k[0] = {1 / SCREENLUM, lowest, highest exposure, weight of the old value}; s0 is 8 x 8
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float a = 0.0f;\n"
               "  for (int y = 0; y < 4; y++)\n"
               "    for (int x = 0; x < 4; x++)\n"
               "      a += tex2D(s0, float2(x, y) * 0.25f + 0.125f).r;\n"
               "  float target = clamp(1.0f / (1.5f * exp(a * 0.0625f) * k[0].x), k[0].y, k[0].z);\n"
               "  float old = tex2D(s1, float2(0.5f, 0.5f)).r;\n"
               "  float e = exp(lerp(log(target), log(max(old, 0.0001f)), k[0].w));\n"
               "  e = (e > 0.01f && e < 100.0f) ? e : target;\n"
               "  return float4(e, e, e, 1.0f);\n}\n";
    case kHdrBloomInit: // k[0] = {4 x gBloom.x x 0.3 / SCREENLUM, gBloom.y, gBloom.z}
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float3 c = tex2D(s0, uv).rgb * (k[0].x * tex2D(s1, float2(0.5f, 0.5f)).r);\n"
               "  return float4(saturate((c - k[0].y) * k[0].z), 1.0f);\n}\n";
    case kHdrBlur11: // k[0].xy = first tap, k[0].zw = step, k[1..3] = weights
        return HDR_HEAD HDR_K
               "  float2 t = uv + k[0].xy;\n"
               "  half3 c = tex2D(s0, t).rgb * k[1].x;\n"
               "  c += tex2D(s0, t + k[0].zw).rgb * k[1].y;\n"
               "  c += tex2D(s0, t + k[0].zw * 2.0f).rgb * k[1].z;\n"
               "  c += tex2D(s0, t + k[0].zw * 3.0f).rgb * k[1].w;\n"
               "  c += tex2D(s0, t + k[0].zw * 4.0f).rgb * k[2].x;\n"
               "  c += tex2D(s0, t + k[0].zw * 5.0f).rgb * k[2].y;\n"
               "  c += tex2D(s0, t + k[0].zw * 6.0f).rgb * k[2].z;\n"
               "  c += tex2D(s0, t + k[0].zw * 7.0f).rgb * k[2].w;\n"
               "  c += tex2D(s0, t + k[0].zw * 8.0f).rgb * k[3].x;\n"
               "  c += tex2D(s0, t + k[0].zw * 9.0f).rgb * k[3].y;\n"
               "  c += tex2D(s0, t + k[0].zw * 10.0f).rgb * k[3].z;\n"
               "  return half4(c, 1.0h);\n}\n";
    case kHdrBloomSum: // k[0].x = star weight
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1, uniform sampler2D s2 : TEXUNIT2" HDR_K
               "  half3 c = tex2D(s0, uv).rgb + k[0].x * (tex2D(s1, uv).rgb + tex2D(s2, uv).rgb);\n"
               "  return half4(c, 1.0h);\n}\n";
#define HDR_TONE_HEAD                                                                                                    \
    ", uniform sampler2D s1 : TEXUNIT1, uniform sampler2D s2 : TEXUNIT2, uniform sampler2D s3 : TEXUNIT3" HDR_K            \
    "  float3 c = tex2D(s0, uv).rgb;\n"
// x + x^2 + x^3 + x^4 = (x + x^2)(1 + x^2); beyond x = 15 the result is 1 in 8 bits and x^4 would leave the half range.
#define HDR_TONE_CURVE                                                                                                   \
    "  half3 x = min(c * tex2D(s1, float2(0.5f, 0.5f)).r + tex2D(s2, uv + k[0].x).rgb, 15.0f);\n"                          \
    "  half3 x2 = x * x;\n"                                                                                              \
    "  half3 v = (x + x2) * (1.0h + x2);\n"                                                                              \
    "  v = v / (1.0h + v);\n"
#define HDR_VIGNETTE "  half4 g = tex2D(s3, uv);\n  return half4(lerp(v, g.rgb, g.a), 1.0h);\n}\n"
    case kHdrTone: // k[0].x = offset of the bloom taps
        return HDR_HEAD HDR_TONE_HEAD HDR_TONE_CURVE HDR_VIGNETTE;
    case kHdrToneGrade: // k[1] = gBlueShift, k[2] = gTintLerp
        return HDR_HEAD HDR_TONE_HEAD
               "  float3 bw = float3(0.2125f, 0.7154f, 0.0721f);\n"
               "  float l = dot(c, bw);\n"
               "  float b = 1.0f - min(1.0f, k[1].w * l);\n"
               "  c = lerp(c, k[1].xyz * l, b * b);\n" HDR_TONE_CURVE
               "  v = half3(lerp(float3(v), dot(float3(v), bw) * k[2].xyz, k[2].w));\n" HDR_VIGNETTE;
    case kHdrRadial: // k[0] = gMotionBlurSettings0, k[1..2] = weights
        return HDR_HEAD ", uniform sampler2D s3 : TEXUNIT3" HDR_K
               "  float2 d = uv * 2.0f - 1.0f;\n"
               "  float len = length(d);\n"
               "  float a = saturate(k[0].x * len + k[0].y);\n"
               "  a *= a;\n"
               "  a *= a;\n"
               "  d *= -a * k[0].w * uv.y / max(len, 0.0001f);\n"
               "  half3 v = tex2D(s0, uv).rgb * k[1].x;\n"
               "  v += tex2D(s0, uv + d).rgb * k[1].y;\n"
               "  v += tex2D(s0, uv + d * 2.0f).rgb * k[1].z;\n"
               "  v += tex2D(s0, uv + d * 3.0f).rgb * k[1].w;\n"
               "  v += tex2D(s0, uv + d * 4.0f).rgb * k[2].x;\n"
               "  v += tex2D(s0, uv + d * 5.0f).rgb * k[2].y;\n"
               "  v += tex2D(s0, uv + d * 6.0f).rgb * k[2].z;\n"
               "  v += tex2D(s0, uv + d * 7.0f).rgb * k[2].w;\n" HDR_VIGNETTE;
    case kHdrShow: // k[0].x = scale
        return HDR_HEAD HDR_K "  return float4(tex2D(s0, uv).rgb * k[0].x, 1.0f);\n}\n";
    case kHdrGrade: // k[0].rgb = half the factor of the picture; the retail vignette is black, its alpha the strength
        return HDR_HEAD HDR_K "  return half4(half3(k[0].xyz) * (1.0h - half(tex2D(s0, uv).a)), 1.0h);\n}\n";
    case kHdrGradeNight: // k[0].rgb = NightLess
        return HDR_HEAD HDR_K "  half v = 1.0h - half(tex2D(s0, uv).a);\n  return half4(half3(k[0].xyz) * v, v);\n}\n";
    case kHdrUpscale: // s1 the smaller world; k[0].rgb the factor of the picture, k[1].rgb what is taken away then (NightLess, 0 by day)
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  return half4(saturate((half3(tex2D(s1, uv).rgb) * half3(k[0].xyz) - half3(k[1].xyz)) * (1.0h - half(tex2D(s0, uv).a))), 1.0h);\n}\n";
    case kHdrUpscaleDepth: // s2 its depth
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1, uniform sampler2D s2 : TEXUNIT2, out float d : DEPTH" HDR_K
               "  d = f4tex2D(s2, uv).x;\n"
               "  return half4(saturate((half3(tex2D(s1, uv).rgb) * half3(k[0].xyz) - half3(k[1].xyz)) * (1.0h - half(tex2D(s0, uv).a))), 1.0h);\n}\n";
    case kHdrUpscaleNight:
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K "  half3 p = half3(tex2D(s1, uv).rgb);\n" HDR_NIGHT
               "  return half4(saturate(p * half3(k[0].xyz) * (1.0h - half(tex2D(s0, uv).a))), 1.0h);\n}\n";
    case kHdrUpscaleDepthNight:
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1, uniform sampler2D s2 : TEXUNIT2, out float d : DEPTH" HDR_K
               "  d = f4tex2D(s2, uv).x;\n  half3 p = half3(tex2D(s1, uv).rgb);\n" HDR_NIGHT
               "  return half4(saturate(p * half3(k[0].xyz) * (1.0h - half(tex2D(s0, uv).a))), 1.0h);\n}\n";
    case kHdrMenuGradeNight:
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K "  half3 p = half3(tex2D(s0, uv).rgb);\n" HDR_NIGHT
               "  float3 bw = float3(0.2125f, 0.7154f, 0.0721f);\n"
               "  float3 v = float3(p) * k[0].xyz;\n"
               "  v = lerp(v, dot(v, bw) * k[1].xyz, k[0].w);\n"
               "  return float4(v * (1.0f - tex2D(s1, uv).a), 1.0f);\n}\n";
    case kHdrMenuGrade: // k[0] = {night shift rgb, tint amount}, k[1].rgb = tint colour; as in kHdrToneGrade. k[2].rgb: as k[1] of kHdrUpscale. s0 is the picture
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float3 bw = float3(0.2125f, 0.7154f, 0.0721f);\n"
               "  float3 v = max(tex2D(s0, uv).rgb * k[0].xyz - k[2].xyz, 0.0f);\n"
               "  v = lerp(v, dot(v, bw) * k[1].xyz, k[0].w);\n"
               "  return float4(v * (1.0f - tex2D(s1, uv).a), 1.0f);\n}\n";
    case kHdrMenuGradeBlur: // as kHdrMenuGrade, k[1].w = length; the way of kHdrRadial, each pair of its eight reads in one between them
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float3 bw = float3(0.2125f, 0.7154f, 0.0721f);\n"
               "  float2 d = uv * 2.0f - 1.0f;\n"
               "  float len = length(d);\n"
               "  float a = saturate(len);\n"
               "  a *= a;\n"
               "  a *= a;\n"
               "  d *= -a * k[1].w * uv.y / max(len, 0.0001f);\n"
               "  float3 v = tex2D(s0, uv + d * k[2].x).rgb * k[3].x;\n"
               "  v += tex2D(s0, uv + d * k[2].y).rgb * k[3].y;\n"
               "  v += tex2D(s0, uv + d * k[2].z).rgb * k[3].z;\n"
               "  v += tex2D(s0, uv + d * k[2].w).rgb * k[3].w;\n"
               "  v = max(v * k[0].xyz - k[4].xyz, 0.0f);\n"
               "  v = lerp(v, dot(v, bw) * k[1].xyz, k[0].w);\n"
               "  return float4(v * (1.0f - tex2D(s1, uv).a), 1.0f);\n}\n";
    case kHdrGlowBright: // k[0] = {level, 1 / (1 - level), a quarter of a destination texel}, k[1] = {s1 lies in s0, boost,
                         // place of the sun}, k[2] = {1 / radius round it, horizon a, b, c}: signed distance below it over 30 pixels;
                         // k[3]: exposure::UndoVignette; k[4] = {how much less of the glow a pixel marked by its alpha got, 1: the others got it by kHdrGlowCorner}
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float3 g = tex2D(s1, uv).rgb * k[1].x;\n"
               "  float2 e = uv * 2.0f - 1.0f;\n"
               "  e *= e;\n"
               "  float both = e.x * e.y;\n"
               "  e *= e;\n"
               "  e.x *= e.x;\n"
               "  float keep = 1.0f + dot(float4(e, e.x * e.y, both), k[3]);\n"
               // Only what is above the horizon (sky and haze) is a source: a painted line or a lit sign is not.
               "  float h = dot(float3(uv, 1.0f), k[2].yzw);\n"
               // What lies before the sky got the glow with the vignette's room (kHdrGlowCorner): p = got + picture (1 - got / v).
               "  float room = 1.0f / (1.0f - (1.0f - 1.0f / keep) * saturate(-1.0f - h) * k[4].y) - 1.0f;\n"
               "  float3 c = 0.0f, top = 0.0f;\n"
               "  for (int y = 0; y < " "4" "; y++)\n"
               "    for (int x = 0; x < " "4" "; x++) {\n"
               "      float4 p = tex2D(s0, uv + (float2(x, y) - " "1.5f" ") * " "1.0f" " * k[0].zw);\n"
               "      float3 got = g * (1.0f - p.a * k[4].x);\n"
               "      float3 t = saturate((p.rgb - got) / max(1.0f - got * (1.0f + room * (1.0f - p.a)), 0.05f) * keep);\n"
               "      c += t;\n"
               "      t *= t; t *= t;\n"
               "      top += t * t;\n" // the eighth power: near 0 below white, and per channel, so warm light stays warm
               "    }\n"
               "  c *= " "0.0625f" ";\n"
               "  top *= " "1.0f" ";\n" // as the sum of 16
               // By luminance and not by channel: the orange sky keeps its colour.
               "  float l = dot(c, float3(0.3f, 0.59f, 0.11f));\n"
               "  float2 d = (uv - k[1].zw) * float2(1.765f, 1.0f) * k[2].x;\n"
               "  float near = saturate(1.0f - dot(d, d));\n"
               "  float up = saturate(0.5f - 2.0f * h);\n"
               "  float3 lit = c + top * float3(1.0f, 0.7f, 0.35f) * (0.0625f * k[1].y * near * near * saturate(-h));\n"
               // Alpha: a texel of the source. The blur divides by it, so the sky's light spills over the edge of the ground.
               // What the HUD covers is drawn over with 0 afterwards.
               "  return float4(lit * (up * saturate((l - k[0].x) * k[0].y) / (1.0f + k[1].y)), up);\n}\n";
    case kHdrGlowBright4: // k[0] = {level, 1 / (1 - level), a quarter of a destination texel}, k[1] = {s1 lies in s0, boost,
                         // place of the sun}, k[2] = {1 / radius round it, horizon a, b, c}: signed distance below it over 30 pixels;
                         // k[3]: exposure::UndoVignette; k[4] = {how much less of the glow a pixel marked by its alpha got, 1: the others got it by kHdrGlowCorner}
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K
               "  float3 g = tex2D(s1, uv).rgb * k[1].x;\n"
               "  float2 e = uv * 2.0f - 1.0f;\n"
               "  e *= e;\n"
               "  float both = e.x * e.y;\n"
               "  e *= e;\n"
               "  e.x *= e.x;\n"
               "  float keep = 1.0f + dot(float4(e, e.x * e.y, both), k[3]);\n"
               // Only what is above the horizon (sky and haze) is a source: a painted line or a lit sign is not.
               "  float h = dot(float3(uv, 1.0f), k[2].yzw);\n"
               // What lies before the sky got the glow with the vignette's room (kHdrGlowCorner): p = got + picture (1 - got / v).
               "  float room = 1.0f / (1.0f - (1.0f - 1.0f / keep) * saturate(-1.0f - h) * k[4].y) - 1.0f;\n"
               "  float3 c = 0.0f, top = 0.0f;\n"
               "  for (int y = 0; y < " "2" "; y++)\n"
               "    for (int x = 0; x < " "2" "; x++) {\n"
               "      float4 p = tex2D(s0, uv + (float2(x, y) - " "0.5f" ") * " "2.0f" " * k[0].zw);\n"
               "      float3 got = g * (1.0f - p.a * k[4].x);\n"
               "      float3 t = saturate((p.rgb - got) / max(1.0f - got * (1.0f + room * (1.0f - p.a)), 0.05f) * keep);\n"
               "      c += t;\n"
               "      t *= t; t *= t;\n"
               "      top += t * t;\n" // the eighth power: near 0 below white, and per channel, so warm light stays warm
               "    }\n"
               "  c *= " "0.25f" ";\n"
               "  top *= " "4.0f" ";\n" // as the sum of 16
               // By luminance and not by channel: the orange sky keeps its colour.
               "  float l = dot(c, float3(0.3f, 0.59f, 0.11f));\n"
               "  float2 d = (uv - k[1].zw) * float2(1.765f, 1.0f) * k[2].x;\n"
               "  float near = saturate(1.0f - dot(d, d));\n"
               "  float up = saturate(0.5f - 2.0f * h);\n"
               "  float3 lit = c + top * float3(1.0f, 0.7f, 0.35f) * (0.0625f * k[1].y * near * near * saturate(-h));\n"
               // Alpha: a texel of the source. The blur divides by it, so the sky's light spills over the edge of the ground.
               // What the HUD covers is drawn over with 0 afterwards.
               "  return float4(lit * (up * saturate((l - k[0].x) * k[0].y) / (1.0f + k[1].y)), up);\n}\n";
#define HDR_GAUSS(name, s, step)                                                                                        \
    "  half4 " name " = tex2D(" s ", uv) * 0.25h;\n"                                                                  \
    "  " name " += (tex2D(" s ", uv + float2(" step ".x, 0.0f)) + tex2D(" s ", uv - float2(" step ".x, 0.0f))\n"    \
    "      + tex2D(" s ", uv + float2(0.0f, " step ".y)) + tex2D(" s ", uv - float2(0.0f, " step ".y))) * 0.125h;\n" \
    "  " name " += (tex2D(" s ", uv + " step ") + tex2D(" s ", uv - " step ")\n"                                    \
    "      + tex2D(" s ", uv + float2(" step ".x, -" step ".y)) + tex2D(" s ", uv + float2(-" step ".x, " step ".y))) * 0.0625h;\n"
    case kHdrGlowBlur:
        return HDR_HEAD HDR_K HDR_GAUSS("c", "s0", "k[0].xy") "  return c;\n}\n";
    case kHdrGlowCompose: // k[0] = {taps of s0, taps of s1}, k[1] = {horizon a, b, c, strength}, k[2] = {most, place of the sun,
                          // strength of the veil}, k[3] = {colour of the veil, 1 / its radius}, k[4] = tint of the bloom, k[5] = {30 / pixels of the spill below, 30 / pixels above, share above, most of the spill}, k[6] = {colour of the spill, its share}, k[7] = {how even the veil is, most of its brightness, its share on the ground, what the safety net leaves of all}, k[8]: exposure::UndoVignette, k[9] = {how far kHdrGlowCorner counts, 1: cut by the brightest channel, so that the light keeps its hue, 0: each channel by itself}
        return HDR_HEAD ", uniform sampler2D s1 : TEXUNIT1" HDR_K HDR_GAUSS("n", "s0", "k[0].xy") HDR_GAUSS("w", "s1", "k[0].zw")
               // Full in the inner half of the reach above and below the horizon (glow::SpillWeight).
               "  float h = dot(float3(uv, 1.0f), k[1].xyz);\n"
               "  half f = half(saturate(2.0f - 2.0f * max(h * k[5].x, -h * k[5].y)) * lerp(k[5].z, 1.0f, saturate(0.5f + 0.75f * h)));\n"
               // What is no source (below the horizon, under the HUD) is filled from round it, up to four fifths missing: the
               // colour never gets brighter than its sources, since rgb and alpha shrink together.
               "  half4 both = n * 0.4h + w * 0.6h;\n"
               "  half3 bloom = saturate(both.rgb * (half(k[1].w) / max(both.a, 0.2h))) * half3(k[4].xyz);\n"
               // The veil: as bright as what is bright where the sun stands, so a hill in front of it takes it away.
               "  half3 air = tex2D(s1, saturate(k[2].yz)).rgb;\n"
               "  float2 d = (uv - k[2].yz) * float2(1.765f, 1.6f) * k[3].w;\n"
               "  float near = saturate(1.0f - dot(d, d));\n"
               "  half3 veil = half3(k[3].xyz) * half(min(saturate(dot(float3(air), float3(0.6f, 1.0f, 0.2f))) * k[2].w, k[7].y) * lerp(near * near, near, k[7].x));\n"
               "  half onGround = half(saturate(1.0f + h));\n" // from 30 pixels above the horizon
               "  veil *= half(lerp(1.0f, k[7].z, float(onGround)));\n"
               "  half3 add = (bloom + veil - bloom * veil) * f;\n"
               // On the ground the sky's colour is cut by its brightest channel and keeps one hue: cut per channel it turned
               // olive in the middle with a red rim (glow::SpillLimit). The sky itself stays as it was.
               "  half m = max(add.r, max(add.g, add.b));\n"
               "  half most = half(k[5].w);\n"
               "  half soft = m < 0.5h * most ? m : most - 0.25h * most * most / max(m, 0.001h);\n"
               "  half3 ground = lerp(add / max(m, 0.001h), half3(k[6].xyz), half(k[6].w)) * soft;\n"
               // Alpha: how much of this is spill on the ground, the one part that hglownear keeps off near things. The veil
               // and the sky's glow stay on them.
               "  half lb = dot(bloom, half3(0.333h, 0.333h, 0.333h)), lv = dot(veil, half3(0.333h, 0.333h, 0.333h));\n"
               "  half spill = onGround * lb / max(lb + lv, 0.004h);\n"
               // The fade scales the whole result: scaling the strength alone left the veil, which then went in one step.
               // The original darkens its bloom with the vignette, like the rest of the picture.
               "  float2 e = uv * 2.0f - 1.0f;\n"
               "  e *= e;\n"
               "  float corner = e.x * e.y;\n"
               "  e *= e;\n"
               "  e.x *= e.x;\n"
               "  half dark = half(dot(float4(e, e.x * e.y, corner), k[8]));\n"
               "  half3 all = lerp(lerp(min(add, half(k[2].x)), add * min(half(k[2].x) / max(m, 0.001h), 1.0h), half(k[9].y)), ground, onGround) * (half(k[7].w) / (1.0h + dark));\n"
               // Alpha where no spill lies, for kHdrGlowCorner: what the vignette takes, 1 - v, from 30 pixels above the horizon on.
               "  half room = dark / (1.0h + dark) * half(k[9].x * saturate(-1.0f - h));\n"
               "  return half4(all, spill + room);\n}\n";
    case kHdrGlowAdd:
        // k[0] = {1: the spill is a second draw, 1 in that draw}. Screened, all but the spill and then `y / (1 - x)` of it give
        // exactly the whole.
        return HDR_HEAD HDR_K "  float4 t = tex2D(s0, uv);\n  float a = t.a * k[0].x;\n  float3 x = t.rgb * (1.0f - a);\n"
               "  float3 y = t.rgb * a / max(1.0f - x, 0.004f);\n  return float4(lerp(x, y, k[0].y), 0.0f);\n}\n";
    case kHdrGlowCopy:
        return HDR_HEAD ") {\n  return tex2D(s0, uv);\n}\n";
    case kHdrGlowCorner: // the glow before the vignette, and what the vignette leaves of the picture
        return HDR_HEAD ") {\n  half4 t = tex2D(s0, uv);\n  half v = 1.0h - t.a;\n  return float4(t.rgb / max(v, 0.1h), v);\n}\n";
    case kHdrGlowRest:
        return HDR_HEAD ") {\n  half4 t = tex2D(s0, uv);\n  return float4(t.rgb * (1.0h - t.a), 0.0f);\n}\n";
    case kHdrGlowSky: // k[0]: factors of the whole, of the spill, of the second term of kHdrGlowSpill and of the square of the whole; k[1].x: the mark
        return HDR_HEAD HDR_K "  half4 t = tex2D(s0, uv);\n  half3 y = t.rgb * t.a;\n  half4 f = half4(k[0]);\n"
               "  return float4(t.rgb * (f.x + f.w * t.rgb) + y * (f.y + f.z * (t.rgb - y)), k[1].x);\n}\n";
    case kHdrGlowSpill: // y / (1 - x) as y (1 + x): at most two levels of 255 off, and no division
        return HDR_HEAD ") {\n  half4 t = tex2D(s0, uv);\n  half3 y = t.rgb * t.a;\n  return float4(y + y * (t.rgb - y), 0.0f);\n}\n";
    case kHdrShadowSoft:
        // Four texels of the atlas for each of the half size. x: the share of them that something covers, y: that times the
        // height of the highest above the ground in metres (1e-4 per metre in the atlas, 0 where nothing is). Not the mean of the
        // four: the casters' bias pushes a face that stands edge-on to the light many metres down, and such a texel put a bright
        // hole into the shadow.
        // Where all four are such ones nothing counts: within 2.5 m of the car what is not 8 cm above the ground, 3 m below it from
        // 15 m away on (k: RetailShadowFloor). Counted, what lies on or below the ground beside a low part of the car made a
        // hard bright patch in the shadow.
        return HDR_HEAD HDR_K "\n  float2 p = uv * float2(1.0f, 0.5f);\n"
               "  const float2 a = float2(0.5f / 512.0f, 0.5f / 2048.0f), b = float2(0.5f / 512.0f, -0.5f / 2048.0f);\n"
               "  float4 m = float4(((float4)tex2D(s0, p - a)).x, ((float4)tex2D(s0, p + a)).x,\n"
               "                    ((float4)tex2D(s0, p - b)).x, ((float4)tex2D(s0, p + b)).x);\n"
               "  float top = max(max(m.x, m.y), max(m.z, m.w));\n"
               "  top -= dot(float3(uv, 1.0f), k[0].xyz);\n"
               "  float deep = clamp(0.083f * length((uv - k[1].xy) * k[1].zw) - 0.235f, -0.027f, 1.0f);\n"
               "  float x = dot(saturate(m * 1000000.0f), 0.25f) * step(k[0].w * (1.0f - deep), top);\n"
               "  return float4(x, x * 10000.0f * (top - k[0].w), 0.0f, 1.0f);\n}\n";
    default: return nullptr;
    }
#undef HDR_GAUSS
#undef HDR_HEAD
#undef HDR_K
#undef HDR_NIGHT
#undef HDR_TONE_HEAD
#undef HDR_TONE_CURVE
#undef HDR_VIGNETTE
}

SceGxmFragmentProgram* HdrFragmentProgram(int pass, TargetColorFormat color, int opt)
{
    HdrProgram& h = g_pf.hdr[pass][opt];
    if (h.failed)
        return nullptr;
    if (!h.prog)
    {
        char name[48];
        snprintf(name, sizeof(name), opt ? "fuelgx_hdr_%d_o3_fs.cg" : "fuelgx_hdr_%d_fs.cg", pass);
        const SceGxmProgram* p = gxm::CompileOrLoad(name, HdrSource(pass), SCE_SHACCCG_PROFILE_FP, opt ? 1 : 0);
        if (!p || sceGxmShaderPatcherRegisterProgram(g_pf.patcher, p, &h.fid) < 0)
        {
            FUELGX_LOG("FAIL postfx: HDR pass %d not available\n", pass);
            h.failed = true;
            return nullptr;
        }
        h.prog = p;
        h.k = sceGxmProgramFindParameterByName(p, "k");
    }
    const int f = OutputIndex(color);
    if (!h.fp[f])
    {
        SceGxmBlendInfo blend = gxm::MakeBlendInfo(static_cast<uint8_t>(SCE_GXM_COLOR_MASK_ALL));
        if (pass == kHdrGrade)
        {
            blend.colorFunc = blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
            blend.colorSrc = SCE_GXM_BLEND_FACTOR_DST_COLOR;
            blend.colorDst = SCE_GXM_BLEND_FACTOR_SRC_COLOR;
            blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
            blend.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
        }
        if (pass == kHdrGradeNight)
        {
            blend.colorFunc = SCE_GXM_BLEND_FUNC_REVERSE_SUBTRACT;
            blend.colorSrc = SCE_GXM_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
            blend.colorDst = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
            blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
            blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
            blend.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
        }
        if (pass >= kHdrGlowAdd && pass <= kHdrGlowSpill) // screen
        {
            blend.colorFunc = blend.alphaFunc = SCE_GXM_BLEND_FUNC_ADD;
            blend.colorSrc = SCE_GXM_BLEND_FACTOR_ONE;
            blend.colorDst = SCE_GXM_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
            blend.alphaSrc = SCE_GXM_BLEND_FACTOR_ZERO;
            blend.alphaDst = SCE_GXM_BLEND_FACTOR_ONE;
        }
        if (pass == kHdrGlowSky || pass == kHdrGlowCorner || pass == kHdrGlowCopy) // the mark (hglowskymark): that of kHdrGlowSky, else 0
        {
            blend.alphaSrc = pass == kHdrGlowSky ? SCE_GXM_BLEND_FACTOR_ONE : SCE_GXM_BLEND_FACTOR_ZERO;
            blend.alphaDst = SCE_GXM_BLEND_FACTOR_ZERO;
        }
        if (pass == kHdrGlowCorner) // to a picture c under a vignette that leaves v: g v + c (1 - g) = c + g (v - c)
        {
            blend.colorSrc = SCE_GXM_BLEND_FACTOR_SRC_ALPHA;
        }
        const int r = sceGxmShaderPatcherCreateFragmentProgram(g_pf.patcher, h.fid, kOutputFormat[f], SCE_GXM_MULTISAMPLE_NONE,
                                                               &blend, g_pf.vsProg, &h.fp[f]);
        if (r < 0)
        {
            FUELGX_LOG("FAIL postfx: HDR pass %d program -> 0x%08X\n", pass, (unsigned)r);
            h.fp[f] = nullptr;
        }
    }
    return h.fp[f];
}

struct HdrInput
{
    uint16_t slot;
    bool linear;
};

// `behind` of RunHdrPass: the depth of the open sky, which writes none, and all that stands before it.
constexpr float kOnlySky = 1.0f, kNotSky = 2.0f;

// Full-target draw of one pass. Opens and closes the scene of `dst` (left open with keepOpen); with inScene it is open already.
bool RunHdrPass(int pass, TargetHandle dst, const HdrInput* in, uint32_t inputs, const float (*k)[4], uint32_t constants,
                bool keepOpen = false, bool inScene = false, bool writeDepth = false, const float* rows = nullptr, float behind = -1.0f,
                const float* shift = nullptr, const UiDepthTiles::Rect* tiles = nullptr, const float (*outline)[2] = nullptr,
                uint32_t corners = 4u)
{
    using namespace gxm;
    if (!EnsureTarget(dst))
        return false;
    const Target& t = g_tt.t[dst];
    const int opt = gPostOpt.get() > 0 ? 1 : 0;
    SceGxmFragmentProgram* fp = HdrFragmentProgram(pass, t.color, opt);
    BlitVertex* v = static_cast<BlitVertex*>(g_pf.ring.Alloc(corners * sizeof(BlitVertex), 16)); // more than 4 only with `outline`
    if (!fp || !v)
        return false;
    if (inScene && g_tt.active != static_cast<int>(dst))
        return false;
    if (!inScene && g_tt.active != kNoTarget)
        g_tt.owner->EndTargetScene();
    if (!inScene && !g_tt.owner->BeginTargetScene(dst, 0, 1.0f, 0, false))
        return false;
    const float top = rows ? rows[0] : 0.0f, bottom = rows ? rows[1] : 1.0f; // `rows`: only this part of the height
    const float du = shift ? shift[0] : 0.0f, dv = shift ? shift[1] : 0.0f;
    if (outline) // a convex polygon as a strip: its corners in turn from both ends
        for (uint32_t i = 0; i < corners; ++i)
        {
            const float* c = outline[(i & 1u) ? corners - 1u - i / 2u : i / 2u];
            v[i] = {2.0f * c[0] - 1.0f, 1.0f - 2.0f * c[1], c[0], c[1]};
        }
    else
    {
        v[0] = {-1.0f, 1.0f - 2.0f * top, du, top + dv};
        v[1] = {1.0f, 1.0f - 2.0f * top, 1.0f + du, top + dv};
        v[2] = {-1.0f, 1.0f - 2.0f * bottom, du, bottom + dv};
        v[3] = {1.0f, 1.0f - 2.0f * bottom, 1.0f + du, bottom + dv};
    }
    SceGxmContext* ctx = g_tt.ctx;
    EndItemStateRun();
    ApplyFullViewport(t);
    ApplyRenderFlags(ctx, 0x2Cu, false);
    if (behind >= 0.0f) // only where the scene lies at this depth or farther
    {
        ViewportRecord flat;
        flat.w = static_cast<int32_t>(t.width);
        flat.h = static_cast<int32_t>(t.height);
        flat.minZ = flat.maxZ = std::min(behind, 1.0f);
        ApplyViewportToScene(t, flat);
        const SceGxmDepthFunc func = behind == kNotSky ? SCE_GXM_DEPTH_FUNC_GREATER : SCE_GXM_DEPTH_FUNC_LESS_EQUAL;
        sceGxmSetFrontDepthFunc(ctx, func);
        sceGxmSetBackDepthFunc(ctx, func);
    }
    if (tiles) // only in these tiles, but still the quad of the whole target: every pixel keeps its exact uv
        sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, static_cast<unsigned>(tiles->x0 * UiDepthTiles::kTile),
                            static_cast<unsigned>(tiles->y0 * UiDepthTiles::kTile),
                            static_cast<unsigned>((tiles->x1 + 1) * UiDepthTiles::kTile - 1),
                            static_cast<unsigned>((tiles->y1 + 1) * UiDepthTiles::kTile - 1));
    if (writeDepth)
    {
        sceGxmSetFrontDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetBackDepthFunc(ctx, SCE_GXM_DEPTH_FUNC_ALWAYS);
        sceGxmSetFrontDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
        sceGxmSetBackDepthWriteEnable(ctx, SCE_GXM_DEPTH_WRITE_ENABLED);
    }
    sceGxmSetVertexProgram(ctx, g_pf.vp);
    sceGxmSetFragmentProgram(ctx, fp);
    bool ok = true;
    for (uint32_t i = 0; i < inputs; ++i)
    {
        SamplerState ss;
        ss.minFilter = ss.magFilter = in[i].linear ? kFilterLinear : kFilterPoint;
        ss.mipFilter = kMipFilterDisabled;
        ss.addrU = ss.addrV = kAddrClamp;
        // The vignette is input 3 of the radial pass too, which has no inputs 1 and 2.
        const uint32_t unit = pass == kHdrRadial && i == 1 ? 3u : i;
        ok = BindFragmentTexture(ctx, unit, in[i].slot, ss) && ok;
    }
    const HdrProgram& h = g_pf.hdr[pass][opt];
    if (h.k && constants)
    {
        void* buf = nullptr;
        ok = sceGxmReserveFragmentDefaultUniformBuffer(ctx, &buf) >= 0 && buf && ok;
        if (buf)
        {
            uint32_t n = sceGxmProgramParameterGetArraySize(h.k);
            if (n > constants)
                n = constants;
            sceGxmSetUniformDataF(buf, h.k, 0, n * 4u, &k[0][0]);
        }
    }
    if (ok)
    {
        sceGxmSetVertexStream(ctx, 0, v);
        ok = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, g_pf.stripIndices.base, corners) >= 0;
    }
    ApplyRenderFlags(ctx, flag::kDefault, ClipYFlipped());
    if (behind >= 0.0f || tiles)
        ApplyFullViewport(t);
    if (!keepOpen && !inScene)
        g_tt.owner->EndTargetScene();
    if (ok)
        g_pf.stats.fxPassCount++;
    return ok;
}

bool EnsureHdrTargets()
{
    if (!g_pf.hdrTargetsTried)
    {
        g_pf.hdrTargetsTried = true;
        auto make = [](uint16_t size, TargetColorFormat f, const char* name) {
            TargetCreateDesc d;
            d.width = d.height = size;
            d.color = f;
            d.name = name;
            return CreateTarget(d);
        };
        g_pf.logLum = make(64, TargetColorFormat::F16x4, "log luminance");
        g_pf.logLumSmall = make(8, TargetColorFormat::F16x4, "log luminance 8");
        g_pf.exposure[0] = make(8, TargetColorFormat::F32_R, "exposure 0");
        g_pf.exposure[1] = make(8, TargetColorFormat::F32_R, "exposure 1");
        g_pf.star[0] = make(kBloomSize, TargetColorFormat::U8U8U8U8, "bloom star 0");
        g_pf.star[1] = make(kBloomSize, TargetColorFormat::U8U8U8U8, "bloom star 1");
        g_pf.bloomSum = make(kBloomSize, TargetColorFormat::F16x4, "bloom sum");
    }
    return g_pf.logLum != kNoTarget && g_pf.logLumSmall != kNoTarget && g_pf.exposure[0] != kNoTarget &&
           g_pf.exposure[1] != kNoTarget && g_pf.star[0] != kNoTarget && g_pf.star[1] != kNoTarget &&
           g_pf.bloomSum != kNoTarget && IsTargetValid(kTargetBloomA) && IsTargetValid(kTargetBloomB) &&
           IsTargetValid(kTargetShrunkCopy);
}

// 11 taps with weights exp(-i^2 / 18), first tap 6.5 steps before the pixel (0x00657450): the picture moves by 1.5 steps per
// pass. ph_tonemapping moves it back by one texel of 1/128 for the two straight passes.
bool Blur11(TargetHandle src, TargetHandle dst, float dx, float dy)
{
    static const float w[3][4] = {{.0355f, .0585f, .0863f, .1139f}, {.1346f, .1423f, .1346f, .1139f}, {.0863f, .0585f, .0355f, 0.0f}};
    const float step = 1.0f / (float)kBloomSize;
    float k[4][4] = {{-6.5f * dx * step, -6.5f * dy * step, dx * step, dy * step}};
    memcpy(k[1], w, sizeof(w));
    const HdrInput in = {TargetTextureSlot(src), true};
    return RunHdrPass(kHdrBlur11, dst, &in, 1, k, 4);
}

} // namespace

bool GlowAsksGround() { return gGlowGround.get() > 0; }
bool GlowAsksSun() { return gGlow.get() > 0 && (gGlowThings.get() > 0 || gGlowOpen.get() < 100) && DirectBackBufferEnabled(); }
void SetGlowView(const float* view, const float* proj, const float* eye, const float* forward, const float* sun, float openSun, float skyline,
                 const float* bloom, const float* lobe, float source)
{
    GlowView& g = g_glow.next;
    g.set = true;
    memcpy(g.view, view, sizeof(g.view));
    memcpy(g.proj, proj, sizeof(g.proj));
    memcpy(g.eye, eye, sizeof(g.eye));
    memcpy(g.forward, forward, sizeof(g.forward));
    memcpy(g.sun, sun, sizeof(g.sun));
    g.openSun = openSun;
    g.skyline = skyline;
    memcpy(g.bloom, bloom, sizeof(g.bloom));
    memcpy(g.lobe, lobe, sizeof(g.lobe));
    if (gGlowGreen.get() > 0)
        glow::NoGreener(bloom, 0.01f * static_cast<float>(std::min(gGlowGreen.get(), 200)), g.lobe);
    g.source = source;
}
bool GlowAsksSource() { return gGlow.get() > 0 && gGlowLeast.get() > 0 && DirectBackBufferEnabled(); }
bool GlowAsksLobe() { return gGlow.get() > 0 && gGlowDayBloom.get() > 0 && DirectBackBufferEnabled(); }
float VignetteLeaves(float u, float v) { return gDirectGrade.get() > 0 ? 1.0f - g_pf.vignetteStrength.At(u, v) : 1.0f; }
float GlowLevel() { return 0.01f * static_cast<float>(std::min(std::max(gGlowLevel.get(), 0), 95)); }
float GlowSkyShare() { return gGlowSkyMark.get() > 0 ? 1.0f : g_glow.sky; }
bool GlowAsksBloom() { return GlowAsksSun() && gGlowBloom.get() > 0; }

bool GlowOn() { return gGlow.get() > 0; }
bool GlowNeedsDepth() { return g_glow.ready && (g_glow.behind >= 0.0f || g_glow.sky < 1.0f); }

void GlowCover(float x0, float y0, float x1, float y1)
{
    if (gGlow.get() <= 0)
        return;
    if (x1 < x0)
        std::swap(x0, x1);
    if (y1 < y0)
        std::swap(y0, y1);
    // Fades and tints over the whole picture are no thing of the HUD.
    if ((x1 - x0) * (y1 - y0) > 0.35f * FUELGX_SCREEN_W * FUELGX_SCREEN_H || x1 <= 0.0f || y1 <= 0.0f || x0 >= FUELGX_SCREEN_W ||
        y0 >= FUELGX_SCREEN_H)
        return;
    constexpr float kColumn = static_cast<float>(kGlowColumns) / FUELGX_SCREEN_W, kRow = static_cast<float>(kGlowRows) / FUELGX_SCREEN_H;
    g_glow.coverNext.Add(x0 * kColumn, y0 * kRow, x1 * kColumn, y1 * kRow);
}

static PictureTime g_pictureTime; // of the game thread alone
float PictureCpuMs() { return g_pictureTime.cpuMs(); }
void NotePictureTime(uint64_t now, uint32_t waitedMicros) { g_pictureTime.End(now, waitedMicros); }

void HandOverGlow()
{
    g_glow.cpuMs = g_pictureTime.cpuMs();
    g_glow.frame = g_glow.next;
    g_glow.next.set = false;
    memcpy(g_glow.coverOlder, g_glow.coverBefore, sizeof(g_glow.coverOlder));
    memcpy(g_glow.coverBefore, g_glow.coverFrame, sizeof(g_glow.coverBefore));
    for (uint32_t row = 0u; row < kGlowRows; ++row)
        g_glow.coverFrame[row] = g_glow.coverNext.Row(row);
    g_glow.coverNext.Clear();
}

// Black, alpha 0, over these rectangles (in the target's pixels) of the open scene of `dst`: all of them in one draw.
constexpr uint32_t kGlowRects = 160u;
static bool DrawBlackRects(TargetHandle dst, const float (*rects)[4], uint32_t count)
{
    using namespace gxm;
    const uint16_t black = EnsureClearTex();
    if (g_tt.active != static_cast<int>(dst) || black == kNoTextureSlot || !EnsureRing())
        return false;
    const Target& t = g_tt.t[dst];
    BlitVertex* v = static_cast<BlitVertex*>(g_pf.ring.Alloc(4u * count * sizeof(BlitVertex), 16));
    uint16_t* ix = static_cast<uint16_t*>(g_pf.ring.Alloc(6u * count * sizeof(uint16_t), 16));
    if (!v || !ix)
        return false;
    for (uint32_t i = 0u; i < count; ++i)
    {
        const float x0 = rects[i][0] / t.width * 2.0f - 1.0f, x1 = rects[i][2] / t.width * 2.0f - 1.0f;
        const float y0 = 1.0f - rects[i][1] / t.height * 2.0f, y1 = 1.0f - rects[i][3] / t.height * 2.0f;
        v[4u * i] = {x0, y0, 0.0f, 0.0f};
        v[4u * i + 1u] = {x1, y0, 0.0f, 0.0f};
        v[4u * i + 2u] = {x0, y1, 0.0f, 0.0f};
        v[4u * i + 3u] = {x1, y1, 0.0f, 0.0f};
        const uint16_t corner[6] = {0u, 1u, 2u, 2u, 1u, 3u};
        for (uint32_t k = 0u; k < 6u; ++k)
            ix[6u * i + k] = static_cast<uint16_t>(4u * i + corner[k]);
    }
    SceGxmContext* ctx = g_tt.ctx;
    EndItemStateRun();
    ApplyFullViewport(t);
    ApplyRenderFlags(ctx, 0x2Cu, false);
    sceGxmSetVertexProgram(ctx, g_pf.vp);
    sceGxmSetFragmentProgram(ctx, g_pf.fpOpaque[OutputIndex(t.color)]);
    SamplerState ss;
    ss.minFilter = ss.magFilter = kFilterPoint;
    ss.mipFilter = kMipFilterDisabled;
    ss.addrU = ss.addrV = kAddrClamp;
    bool ok = BindFragmentTexture(ctx, 0, black, ss);
    if (ok)
    {
        sceGxmSetVertexStream(ctx, 0, v);
        ok = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16, ix, 6u * count) >= 0;
    }
    ApplyRenderFlags(ctx, flag::kDefault, ClipYFlipped());
    return ok;
}

// The small scenes of this picture, from the picture `age` pictures back (0: the one just drawn).
TargetHandle SoftShadowTarget()
{
    static tune::Tunable use("softwide", 0);
    static bool tried = false;
    static TargetHandle target = kNoTarget;
    if (use.get() <= 0)
        return kNoTarget;
    if (!tried)
    {
        tried = true;
        TargetCreateDesc d;
        d.width = gxm::kShadowAtlasWidth / 2u;
        d.height = gxm::kShadowAtlasHeight / 4u; // half the atlas: what the near slice can take
        d.color = TargetColorFormat::F16x4;
        d.name = "soft shadow";
        target = CreateTarget(d);
    }
    return target;
}

static float g_softShadowFloor[2][4] = {};
void SetSoftShadowFloor(const float plane[8]) { memcpy(g_softShadowFloor, plane, sizeof(g_softShadowFloor)); }

static float g_softOutline[kMaxShadowOutline][2] = {};
static uint32_t g_softCorners = 0u;
void SetSoftShadowOutline(const float (*corners)[2], uint32_t count)
{
    g_softCorners = count >= 3u && count <= kMaxShadowOutline ? count : 0u;
    memcpy(g_softOutline, corners, g_softCorners * sizeof(g_softOutline[0]));
}

void SoftenShadow(uint32_t rows)
{
    const TargetHandle target = SoftShadowTarget();
    if (target == kNoTarget || !EnsureBlitPipeline() || !EnsureRing())
        return;
    const uint32_t height = gxm::kShadowAtlasHeight / 4u, used = std::min((rows + 1u) / 2u, height);
    const HdrInput atlas = {TargetTextureSlot(kTargetShadowAtlas), false};
    const float part[2] = {0.0f, static_cast<float>(used) / static_cast<float>(height)};
    gxm::SetSceneRows(used);
    const bool some = g_softCorners > 0u;
    RunHdrPass(kHdrShadowSoft, target, &atlas, 1, g_softShadowFloor, 2, false, false, false, part, -1.0f, nullptr, nullptr,
               some ? g_softOutline : nullptr, some ? g_softCorners : 4u);
}

static void RunGlowScenes(uint32_t age)
{
    using namespace gxm;
    GlowState::Job& job = g_glow.job;
    job.waiting = false;
    const uint32_t at = (g_tt.dev->back + FUELGX_DISPLAY_BUFFERS - age) % FUELGX_DISPLAY_BUFFERS;
    const bool reads = gGlowSrc.get() != 2;
    const uint16_t picture = reads ? LastPictureTextureSlot(age) : EnsureClearTex();
    const uint32_t* cover = age == 0u ? g_glow.coverFrame : age == 1u ? g_glow.coverBefore : g_glow.coverOlder;
    const bool carries = reads && g_glow.shown[at];
    const HdrInput source[2] = {{picture, true},
                                {carries ? TargetTextureSlot(g_glow.result[g_glow.used[at]]) : EnsureClearTex(), true}};
    job.bright[1][0] = carries ? 1.0f : 0.0f;
    job.bright[4][0] = carries && gGlowSkyMark.get() > 0 ? 1.0f - g_glow.usedSky[at] : 0.0f; // else see glow::LessGlow
    job.bright[4][1] = carries && gGlowSkyMark.get() > 0 && gGlowUndo.get() > 0 && g_glow.usedCorner[at] ? 1.0f : 0.0f;
    const float rows[2] = {0.0f, job.above};
    bool ok = picture != kNoTextureSlot;
    if (job.fresh && ok)
        ok = RunHdrPass(job.brightPass, g_glow.bright, source, 2, job.bright, 5, true, false, false, rows);
    // What lay under the HUD in that picture stays dark, and so does what was left out.
    float rects[kGlowRects][4];
    uint32_t count = 0u;
    if (job.fresh && ok && job.above < 1.0f)
    {
        const float r[4] = {0.0f, job.above * kGlowHeight, static_cast<float>(kGlowWidth), static_cast<float>(kGlowHeight)};
        memcpy(rects[count++], r, sizeof(r));
    }
    for (uint32_t row = 0u; job.fresh && ok && row < kGlowRows; ++row)
        for (uint32_t bits = cover[row], x = 0u; bits != 0u && count < kGlowRects;)
        {
            while (!(bits & (1u << x)))
                ++x;
            uint32_t end = x;
            while (end < kGlowColumns && (bits & (1u << end)))
                bits &= ~(1u << end++);
            const float w = static_cast<float>(kGlowWidth) / kGlowColumns, h = static_cast<float>(kGlowHeight) / kGlowRows;
            const float r[4] = {w * x, h * row, w * end, h * (row + 1u)};
            memcpy(rects[count++], r, sizeof(r));
            x = end;
        }
    if (count > 0u)
        ok = DrawBlackRects(g_glow.bright, rects, count) && ok;
    const HdrInput small = {TargetTextureSlot(g_glow.bright), true};
    ok = ok && (!job.blurs || RunHdrPass(kHdrGlowBlur, g_glow.wide, &small, 1, job.wide, 1));
    const HdrInput both[2] = {small, {TargetTextureSlot(g_glow.wide), true}};
    const float* const reach = job.reach;
    const bool part = reach[0] > 0.0f || reach[1] < 1.0f;
    ok = ok && (!job.composes || RunHdrPass(kHdrGlowCompose, g_glow.result[job.next], both, 2, job.compose, 10, part, false, false, reach));
    if (job.composes && ok && part)
    {
        const float outside[2][4] = {{0.0f, 0.0f, static_cast<float>(kGlowWidth), reach[0] * kGlowHeight},
                                     {0.0f, reach[1] * kGlowHeight, static_cast<float>(kGlowWidth), static_cast<float>(kGlowHeight)}};
        const uint32_t first = reach[0] > 0.0f ? 0u : 1u, end = reach[1] < 1.0f ? 2u : 1u;
        ok = DrawBlackRects(g_glow.result[job.next], outside + first, end - first);
    }
    if (g_tt.active != kNoTarget)
        g_tt.owner->EndTargetScene();
    if (ok && job.composes)
    {
        g_glow.have = true;
        g_glow.latest = job.next;
        memcpy(g_glow.latestView, job.view, sizeof(g_glow.latestView));
    }
    g_glow.have = g_glow.have && ok;
}

void RestartGlowNet() { g_glow.restart = true; }

void FinishGlow()
{
    if (g_glow.job.waiting)
        RunGlowScenes(0u);
}

// The targets and programs of the glow. Made in the first picture after it is switched on, while the game still loads: in the first
// picture that shows the glow, which may be in the middle of a race, they held up race 57 on the console for 160 ms.
static void MakeGlowAhead()
{
    using namespace gxm;
    if (g_glow.tried || (gGlow.get() <= 0 && gGlowDayBloom.get() <= 0) || !DirectBackBufferEnabled() || !EnsureBlitPipeline())
        return;
    g_glow.tried = true;
    const uint64_t begin = sceKernelGetProcessTimeWide();
    const auto make = [](uint32_t width, uint32_t height, const char* name) {
        TargetCreateDesc d;
        d.width = static_cast<uint16_t>(width);
        d.height = static_cast<uint16_t>(height);
        d.name = name;
        return CreateTarget(d);
    };
    g_glow.bright = make(kGlowWidth, kGlowHeight, "glow bright");
    g_glow.wide = make(kGlowWidth / 4u, kGlowHeight / 4u, "glow wide");
    for (TargetHandle& t : g_glow.result)
        t = make(kGlowWidth, kGlowHeight, "glow");
    const uint64_t targets = sceKernelGetProcessTimeWide();
    const int opt = gPostOpt.get() > 0 ? 1 : 0;
    const auto program = [opt](int pass) { HdrFragmentProgram(pass, TargetColorFormat::U8U8U8U8, opt); };
    program(gGlowTaps.get() == 4 ? kHdrGlowBright4 : kHdrGlowBright);
    program(kHdrGlowBlur);
    program(kHdrGlowCompose);
    if (gGlowAdd.get() == 0)
        program(kHdrGlowAdd);
    else // the one for the sky also with hglowdaysky 0, or a console that tries it would compile it on the way
        for (const int pass : {static_cast<int>(kHdrGlowCopy), static_cast<int>(kHdrGlowRest), static_cast<int>(kHdrGlowSpill), static_cast<int>(kHdrGlowSky),
                               static_cast<int>(kHdrGlowCorner)})
            program(pass);
    FUELGX_LOG("glow made ahead: targets %u us, programs %u us\n", static_cast<unsigned>(targets - begin),
               static_cast<unsigned>(sceKernelGetProcessTimeWide() - targets));
}

void PrepareGlow()
{
    using namespace gxm;
    g_glow.ready = false;
    g_glow.job.waiting = false;
    FuelgxDevice* dev = g_tt.dev;
    if (!dev)
        return;
    MakeGlowAhead();
    const uint32_t now = dev->back;
    g_glow.shown[now] = false;
    const GlowView& view = g_glow.frame;
    const float daylight = glow::Daylight(view.sun[1]);
    // A scripted run keeps its glow whatever the time, unless it asks for the net: its pictures are compared.
    float kept = 1.0f;
    {
        int step = -1;
        float gpuMs = 0.0f;
        bool scripted = false;
        AutoResState(&step, &gpuMs, &scripted);
        const uint64_t at = sceKernelGetProcessTimeWide();
        const float interval = g_glow.lastAt ? static_cast<float>(at - g_glow.lastAt) * 0.001f : 0.0f;
        g_glow.lastAt = at;
        if (gGlow.get() > 0 && gGlowAuto.get() > 0 &&
            (!scripted || tune::HasOverride("hglowauto", tune::Layer::Config) || tune::HasOverride("hglowauto", tune::Layer::Segment)))
        {
            if (gGlowAutoTest.get() <= 0)
            {
                if (g_glow.restart || glow::Cut(g_glow.netEye, view.eye, g_glow.netForward, view.forward))
                    g_glow.relief.Restart();
                g_glow.restart = false;
                memcpy(g_glow.netEye, view.eye, sizeof(g_glow.netEye));
                memcpy(g_glow.netForward, view.forward, sizeof(g_glow.netForward));
                const float load = gpuMs > 0.0f ? std::max(gpuMs, g_glow.cpuMs) : 0.0f;
                const uint32_t lateSoFar = fuelgx_device_late_pictures();
                const int shownLate = perf::NoVsync() ? -1 : lateSoFar != g_glow.lateSeen ? 1 : 0;
                g_glow.lateSeen = lateSoFar;
                const bool wasOut = g_glow.relief.out;
                kept = g_glow.relief.Step(interval, load,
                                          step < 0 || step >= AutoResLowestStep() || (gpuMs > 0.0f && gpuMs < 33.0f), shownLate, !g_glow.worth.away);
                if (g_glow.relief.out != wasOut)
                    FUELGX_LOG("glow %s: late share %.2f, resolution step %d, GPU %.1f ms, %u late pictures so far\n",
                               wasOut ? "back" : "leaves", static_cast<double>(g_glow.relief.share), step, static_cast<double>(gpuMs),
                               static_cast<unsigned>(lateSoFar));
            }
            else if (std::fabs(view.eye[0] - g_glow.testEye[0]) + std::fabs(view.eye[2] - g_glow.testEye[2]) > 0.001f)
            {
                memcpy(g_glow.testEye, view.eye, sizeof(g_glow.testEye));
                const int n = g_glow.testPictures++;
                const bool late = n >= 30 && n < 30 + gGlowAutoTest.get();
                kept = g_glow.relief.Step(late ? 36.0f : 33.4f, late ? 33.0f : 20.0f, late);
            }
            else
                kept = g_glow.relief.fade;
        }
        else
        {
            g_glow.relief = glow::Relief();
            g_glow.testPictures = 0;
        }
    }
    const float strength = 0.01f * static_cast<float>(gGlow.get()) * daylight *
                           glow::BelowHigh(view.sun[1], 0.01f * static_cast<float>(gGlowHigh.get()));
    // By day, with hglowdaybloom: how much of the glow follows the original's bloom.
    const float byDay = gGlowDayBloom.get() > 0 ? daylight * (1.0f - glow::LowSun(view.sun[1])) : 0.0f;
    const bool blooms = byDay * std::max(view.lobe[4], g_glow.before ? g_glow.lobe[4] : 0.0f) > 0.05f;
    if (view.set && !g_pf.directMenu && (strength > 0.0f || blooms))
    {
        ++g_glowPictures[0];
        g_glowPictures[3] += kept <= 0.0f;
    }
    if (!view.set || (strength <= 0.0f && !blooms) || kept <= 0.0f || g_pf.directMenu || !DirectBackBufferEnabled())
    {
        g_glow.worth.Restart();
        g_glow.before = g_glow.have = false;
        return;
    }
    const bool usable = g_glow.before && !glow::Cut(g_glow.eye, view.eye, g_glow.forward, view.forward);
    g_glow.openSun = usable ? g_glow.openSun + (view.openSun - g_glow.openSun) * 0.05f : view.openSun; // about .7 s
    const float follow = usable ? 0.05f : 1.0f;
    g_glow.skyline += (view.skyline - g_glow.skyline) * follow;
    for (int i = 0; i < 3; ++i)
        g_glow.bloom[i] += (view.bloom[i] - g_glow.bloom[i]) * follow;
    for (int i = 0; i < 6; ++i)
        g_glow.lobe[i] += (view.lobe[i] - g_glow.lobe[i]) * follow;
    g_glow.before = true;
    g_glow.have = g_glow.have && usable;
    memcpy(g_glow.eye, view.eye, sizeof(g_glow.eye));
    memcpy(g_glow.forward, view.forward, sizeof(g_glow.forward));
    if (!usable)
        g_glow.worth.Restart();
    if (!usable || !EnsureBlitPipeline() || !EnsureRing())
        return;
    bool made = g_glow.bright != kNoTarget && g_glow.wide != kNoTarget;
    for (const TargetHandle t : g_glow.result)
        made = made && t != kNoTarget;
    // The thick air is for a low sun in front of the camera: it takes a taller band and wider blurs.
    float sunU = 0.0f, sunV = 0.0f;
    const bool ahead = glow::OnScreen(view.view, view.proj, view.sun, &sunU, &sunV);
    const float low = (gGlowHdr.get() > 0 || gGlowSun.get() > 0) && ahead
                          ? glow::LowSun(view.sun[1]) * daylight
                          : 0.0f;
    const float boost = 0.1f * static_cast<float>(std::min(std::max(gGlowHdr.get(), 0), 150)) * low;
    // With the sun high the strength may be lower, and lower again above the horizon.
    const float sunLow = glow::LowSun(view.sun[1]);
    const float day = 0.01f * static_cast<float>(std::min(std::max(gGlowDay.get(), 0), 100));
    const float sky = 0.01f * static_cast<float>(std::min(std::max(gGlowSky.get(), 0), 100));
    // What the original's bloom would be here. It comes from the bright sky, so a sun behind a ridge does not lessen it.
    const float share = glow::BloomShare(g_glow.bloom[0], g_glow.bloom[1], g_glow.bloom[2]);
    const float open = std::max(0.01f * static_cast<float>(std::min(std::max(gGlowOpen.get(), 0), 100)), share);
    const float left = 1.0f + (open - 1.0f) * g_glow.openSun;
    const float level = GlowLevel();
    // By day all of it is the original's bloom, on everything in reach, the sky and near things too. The part of the bright pass that goes
    // by the place of the sun gives its lobe, so that part is weighted kLobe times the rest. The original adds
    // the blurred bloom once and a fifth of it for each of two star passes.
    constexpr float kLobe = 30.0f;
    const float retail = ahead ? byDay * g_glow.lobe[4] : 0.0f;
    const float peak = std::max(std::max(g_glow.lobe[0], g_glow.lobe[1]), std::max(g_glow.lobe[2], 0.01f));
    const float retailStrength = 0.01f * static_cast<float>(std::min(std::max(gGlowDayBloom.get(), 0), 200)) * 1.4f * peak * (1.0f + kLobe) / kLobe;
    const float usualStrength = strength * (day + (1.0f - day) * sunLow) * left * (1.0f + boost);
    const float fullStrength = usualStrength + (retailStrength - usualStrength) * retail;
    // The eased values above go on, so it comes back as if it had been there; its result is made anew then, never an old one.
    if (!g_glow.worth.Step(low > 0.0f ? 1.0f : fullStrength, view.source, 0.1f * static_cast<float>(gGlowLeast.get())))
    {
        g_glow.have = false;
        ++g_glowPictures[2];
        return;
    }
    const float weight = boost + (kLobe - boost) * retail;
    const float usualAbove = sky + (1.0f - sky) * sunLow, above = usualAbove + (1.0f - usualAbove) * retail;
    const float wider = std::max(low, retail);
    // Pixels that the glow reaches above the horizon and spills below it; a low sun takes a taller reach and wider blurs.
    const float up = 0.01f * static_cast<float>(std::min(std::max(gGlowBand.get(), 5), 60)) * (0.75f + 2.0f * wider) * FUELGX_SCREEN_H;
    const float spill = 0.01f * static_cast<float>(std::min(std::max(gGlowSpill.get(), 2), 30)) * FUELGX_SCREEN_H;
    float spillMost = 0.01f * static_cast<float>(std::min(std::max(gGlowSpillMost.get(), 1), 60));
    spillMost += (0.01f * static_cast<float>(std::min(std::max(gGlowBloom.get(), 1), 60)) - spillMost) * share;
    if (gGlowDayMost.get() > 0)
        spillMost += (0.01f * static_cast<float>(std::min(gGlowDayMost.get(), 60)) - spillMost) * retail;
    const float strongest = std::max(std::max(g_glow.bloom[0], g_glow.bloom[1]), std::max(g_glow.bloom[2], 0.01f));
    const auto tint = [&](float usual, int channel) { return usual + (g_glow.lobe[channel] / peak - usual) * retail; };
    const auto hue = [&](float usual, int channel) { return usual + (g_glow.bloom[channel] / strongest - usual) * share; };
    const float veilRadius = 0.01f * static_cast<float>(std::min(std::max(gGlowVeilSize.get(), 20), 200));
    const float veilFlat = 0.01f * static_cast<float>(std::min(std::max(gGlowVeilFlat.get(), 0), 100));
    const int capPercent = std::min(std::max(gGlowVeilMost.get(), 0), 1000);
    const float veilMost = capPercent > 0 ? 0.01f * static_cast<float>(capPercent) : 100.0f;
    glow::Band horizon, band; // signed distance below the horizon over 30 pixels; the rows that are drawn
    if (!made ||
        !glow::HorizonBand(view.view, view.proj, view.forward[0], view.forward[2], FUELGX_SCREEN_W, FUELGX_SCREEN_H, 30.0f, 0.0f,
                           &horizon, g_glow.skyline) ||
        !glow::HorizonBand(view.view, view.proj, view.forward[0], view.forward[2], FUELGX_SCREEN_W, FUELGX_SCREEN_H,
                           0.5f * (up + spill), 0.5f * (spill - up), &band, g_glow.skyline) ||
        !glow::BandRows(band, &g_glow.rows[0], &g_glow.rows[1]))
        return;
    // The depth buffer holds z / w of this projection.
    const auto depthAt = [&](float metres) {
        const float z = view.proj[11] * metres;
        return metres > 0.0f ? std::min(std::max((z * view.proj[10] + view.proj[14]) / metres, 0.0f), 1.0f) : -1.0f;
    };
    // With the sun at the edge of a hill the PC has the golden air on near things too, so the limit then draws near to nothing.
    const float things = static_cast<float>(std::min(std::max(gGlowThings.get(), 0), 1000)) * g_glow.openSun * (1.0f - share);
    const float nearest = std::max(static_cast<float>(std::min(std::max(gGlowNear.get(), 0), 1000)) * (1.0f - retail), things);
    g_glow.sky = 1.0f - 0.01f * static_cast<float>(std::min(std::max(gGlowDaySky.get(), 0), 100)) * (1.0f - g_glow.lobe[5]) * retail;
    if (g_glow.sky > 0.99f)
        g_glow.sky = 1.0f;
    g_glow.behind = depthAt(nearest);
    g_glow.things = depthAt(things);
    if (g_glow.sky < 1.0f) // nothing is drawn nearer than the near plane: no limit, and the two draws of DrawGlow are enough
    {
        g_glow.behind = g_glow.behind > 0.0f ? g_glow.behind : -1.0f;
        g_glow.things = g_glow.things > 0.0f ? g_glow.things : -1.0f;
    }
    // With hglowevery=2 the small scenes are spread over two pictures; in between the last result is laid over again.
    const uint32_t every = static_cast<uint32_t>(std::min(std::max(gGlowEvery.get(), 1), 3));
    const bool all = every == 1u || !g_glow.have;
    g_glow.phase = all ? every - 1u : (g_glow.phase + 1u) % every;
    GlowState::Job& job = g_glow.job;
    job.fresh = all || g_glow.phase == 0u;
    job.blurs = all || g_glow.phase == every - 2u;
    job.composes = all || g_glow.phase == every - 1u;
    job.next = (g_glow.latest + 1u) % FUELGX_DISPLAY_BUFFERS; // the one that has not been read the longest
    job.brightPass = gGlowTaps.get() == 4 ? kHdrGlowBright4 : kHdrGlowBright;
    memcpy(job.view, view.view, sizeof(job.view));
    const float sunRadius = 0.75f + (g_glow.lobe[3] - 0.75f) * retail; // of the screen's height
    // The original takes its bloom from the light before the vignette, so the dark corners of a bright sky count in full.
    const float undo = gDirectGrade.get() > 0 ? retail : 0.0f;
    const float* const corners = g_pf.vignetteUndone;
    const float bright[5][4] = {{level, 1.0f / (1.0f - level), 0.25f / kGlowWidth, 0.25f / kGlowHeight},
                                {0.0f, weight, sunU, sunV},
                                {1.0f / std::max(sunRadius, 0.1f), horizon.a, horizon.b, horizon.c},
                                {corners[0] * undo, corners[1] * undo, corners[2] * undo, corners[3] * undo}};
    memcpy(job.bright, bright, sizeof(job.bright));
    // Nothing is a source further below the horizon than a quarter of 30 pixels; one texel spare.
    job.above = 1.0f;
    if (gGlowSrcRows.get() > 0 && horizon.b > 0.1f)
        job.above = std::min(std::max(std::max((0.25f - horizon.c) / horizon.b, (0.25f - horizon.c - horizon.a) / horizon.b) +
                                          1.0f / kGlowHeight,
                                      0.0f),
                             1.0f);
    // The star passes of the original reach 39 of 128 texels to each side. Three blurs one after the other, each about twice as wide as
    // the one before, come to 30 sideways without steps. Upright they stay closer: further, the car below the sky turns yellow,
    // which it does not in the original.
    job.reach[0] = 0.0f;
    job.reach[1] = 1.0f;
    if (gGlowRows.get() > 0) // two texels spare for the smooth reading
    {
        job.reach[0] = std::max(std::floor(g_glow.rows[0] * kGlowHeight) - 2.0f, 0.0f) / kGlowHeight;
        job.reach[1] = std::min(std::ceil(g_glow.rows[1] * kGlowHeight) + 2.0f, static_cast<float>(kGlowHeight)) / kGlowHeight;
    }
    const float wide[1][4] = {{(2.0f + wider + 7.0f * retail) / kGlowWidth, (2.0f + wider) / kGlowHeight}};
    memcpy(job.wide, wide, sizeof(job.wide));
    g_glow.strength = fullStrength;
    const float veil = 0.01f * static_cast<float>(std::min(std::max(gGlowSun.get(), 0), 1000)) * low * left;
    const float reach = 5.0f + 3.0f * wider;
    const float keepsHue = 0.01f * static_cast<float>(std::min(std::max(gGlowHue.get(), 0), 100));
    const float compose[10][4] = {{(1.5f + 4.5f * retail) / kGlowWidth, 1.5f / kGlowHeight, (reach + 12.0f * retail) / kGlowWidth, (reach + 3.0f * retail) / kGlowHeight},
                                 {horizon.a, horizon.b, horizon.c, fullStrength},
                                 {kGlowMost, sunU, sunV, veil},
                                 {1.0f, 0.55f, 0.1f, 1.0f / veilRadius}, // the golden of the PC's dusk
                                 {tint(hue(1.0f, 0), 0), tint(hue(1.0f - 0.4f * low, 1), 1), tint(hue(1.0f - 0.6f * low, 2), 2)},
                                 {30.0f / spill, 30.0f / up, above, spillMost},
                                 {hue(1.0f, 0), hue(0.7f, 1), hue(0.34f, 2), sunLow}, // golden with a low sun, the sky's own colour by day
                                 {veilFlat, veilMost, 0.01f * static_cast<float>(std::min(std::max(gGlowVeilGround.get(), 0), 100)), kept},
                                 {bright[3][0], bright[3][1], bright[3][2], bright[3][3]},
                                 {g_glow.sky < 1.0f ? 1.0f : 0.0f, keepsHue, 0.0f, 0.0f}};
    memcpy(job.compose, compose, sizeof(job.compose));
    job.waiting = gGlowOrder.get() > 0;
    bool composed = false;
    if (!job.waiting)
    {
        composed = job.composes;
        RunGlowScenes(gGlowSrc.get() == 1 ? 2 : 1);
    }
    g_glow.ready = g_glow.have;
    g_glowPictures[1] += g_glow.ready;
    // An older result moves with the view: where the middle of this picture lay in its own.
    float u = 0.5f, v = 0.5f;
    if (composed || !glow::OnScreen(g_glow.latestView, view.proj, view.forward, &u, &v))
        u = v = 0.5f;
    g_glow.shift[0] = u - 0.5f;
    g_glow.shift[1] = v - 0.5f;
    // No spill more than 30 pixels above the horizon; one texel of the result spare.
    g_glow.split = g_glow.rows[0];
    if (std::fabs(horizon.b) > 0.1f)
        g_glow.split = std::min(std::max(std::min((-1.0f - horizon.c) / horizon.b, (-1.0f - horizon.c - horizon.a) / horizon.b) -
                                             1.0f / kGlowHeight,
                                         g_glow.rows[0]),
                                g_glow.rows[1]);
    g_glow.usedHorizon[now] = horizon;
    // A level ground seen from 2.5 m above lies nearer than N metres further below the horizon than focal x 2.5 / N pixels.
    g_glow.nearBelow[now] = nearest > 0.0f ? std::fabs(view.proj[5]) * 0.5f * FUELGX_SCREEN_H * 2.5f / nearest : 0.0f;
}

void DrawGlow()
{
    if (!g_glow.ready)
        return;
    g_glow.ready = false;
    const uint32_t now = gxm::g_tt.dev->back;
    const HdrInput in = {TargetTextureSlot(g_glow.result[g_glow.latest]), true};
    const bool apart = g_glow.behind >= 0.0f;
    const auto draw = [&](int pass, const float (*k)[4], const float* rows, float behind) {
        return RunHdrPass(pass, kTargetBackBuffer, &in, 1, k, k ? pass == kHdrGlowSky ? 2u : 1u : 0u, false, true, false, rows, behind, g_glow.shift);
    };
    bool ok = true;
    if (gGlowAdd.get() == 0)
    {
        const float rest[1][4] = {{apart ? 1.0f : 0.0f, 0.0f}};
        ok = draw(kHdrGlowAdd, rest, g_glow.rows, g_glow.things);
        if (apart)
        {
            const float spill[1][4] = {{1.0f, 1.0f}};
            ok = draw(kHdrGlowAdd, spill, g_glow.rows, g_glow.behind) && ok;
        }
    }
    else
    {
        const float s = g_glow.sky;
        const bool held = s < 1.0f;
        // One draw down to where spill may lie, two from there on: the second half of the picture's share of the band.
        const float above[2] = {g_glow.rows[0], apart ? g_glow.split : g_glow.rows[1]};
        const float below[2] = {above[1], g_glow.rows[1]};
        if (held)
        {
            // Held back on the open sky (hglowdaysky). Without a near limit two draws share the pixels out between them; the things before
            // the sky take the room into account that the vignette leaves (kHdrGlowCorner). With a limit all get the sky's share first and
            // then the things the rest, on top: x + (1 - x) y of a screen, so y has a square in it. Where no spill lies its limit is none.
            const float all[2][4] = {{s, 0.0f, 0.0f, 0.0f}, {1.0f}}, rest[2][4] = {{s, -s, 0.0f, 0.0f}, {1.0f}}, spill[2][4] = {{0.0f, s, s * s, 0.0f}, {1.0f}};
            const float before[2][4] = {{1.0f - s, 0.0f, 0.0f, s * (1.0f - s)}};
            const float over[2] = {g_glow.rows[0], g_glow.split}, under[2] = {g_glow.split, g_glow.rows[1]};
            const bool free = g_glow.things < 0.0f;
            if (over[0] < over[1])
            {
                ok = draw(kHdrGlowSky, all, over, free ? kOnlySky : g_glow.things);
                ok = (free ? draw(kHdrGlowCorner, nullptr, over, kNotSky) : draw(kHdrGlowSky, before, over, kNotSky)) && ok;
            }
            if (under[0] < under[1] && free && !apart)
            {
                ok = draw(kHdrGlowSky, all, under, kOnlySky) && ok;
                ok = draw(kHdrGlowCopy, nullptr, under, kNotSky) && ok;
            }
            else if (under[0] < under[1])
            {
                ok = draw(kHdrGlowSky, rest, under, g_glow.things) && ok;
                ok = draw(kHdrGlowSky, spill, under, g_glow.behind) && ok;
                ok = draw(kHdrGlowSky, before, under, kNotSky) && ok;
            }
        }
        else if (above[0] < above[1])
            ok = draw(kHdrGlowCopy, nullptr, above, g_glow.things);
        if (!held && below[0] < below[1])
        {
            ok = draw(kHdrGlowRest, nullptr, below, g_glow.things) && ok;
            ok = draw(kHdrGlowSpill, nullptr, below, g_glow.behind) && ok;
        }
    }
    g_glow.shown[now] = ok;
    g_glow.used[now] = g_glow.latest;
    memcpy(g_glow.usedCover[now], g_glow.coverFrame, sizeof(g_glow.usedCover[now]));
    g_glow.usedSky[now] = gGlowAdd.get() == 0 ? 1.0f : g_glow.sky;
    g_glow.usedCorner[now] = g_glow.usedSky[now] < 1.0f && g_glow.things < 0.0f;
    g_glow.usedShift[now][0] = g_glow.shift[0];
    g_glow.usedShift[now][1] = g_glow.shift[1];
}

void GlowReport(const char* what)
{
    const uint32_t all = g_glowPictures[0].exchange(0u), with = g_glowPictures[1].exchange(0u), nothing = g_glowPictures[2].exchange(0u),
                   out = g_glowPictures[3].exchange(0u);
    if (all > 0u)
        FUELGX_LOG("GLOW %s: %u pictures of the world, drawn in %.1f %%, left out in %.1f %% because it would add nothing, taken out by the net in %.1f %%\n", what,
                   static_cast<unsigned>(all), 100.0 * with / all, 100.0 * nothing / all, 100.0 * out / all);
}

void CreatePrograms()
{
    if (!EnsureBlitPipeline())
        return;
    for (int pass = 0; pass < kHdrPassCount; ++pass)
        HdrFragmentProgram(pass, TargetColorFormat::U8U8U8U8, gPostOpt.get() > 0 ? 1 : 0);
}

void SetVignetteStrength(const exposure::Vignette& vignette)
{
    g_pf.vignetteStrength = vignette;
    exposure::UndoVignette(vignette, g_pf.vignetteUndone);
    char row[2u * exposure::Vignette::kColumns + 1u];
    for (uint32_t y = 0u; y < exposure::Vignette::kRows; ++y)
    {
        for (uint32_t x = 0u; x < exposure::Vignette::kColumns; ++x)
            snprintf(row + 2u * x, 3u, "%02x", static_cast<unsigned>(vignette.alpha[y][x]));
        FUELGX_LOG("VIGNETTE %u %s\n", static_cast<unsigned>(y), row); // read by tools/emulator_exposure.py
    }
}

float DirectExposure(const HdrParams& h, float estimate)
{
    FuelgxDevice* dev = gxm::g_tt.dev;
    if (!dev || !DirectBackBufferEnabled())
        return estimate;
    exposure::Shown& last = g_pf.shown[dev->back]; // the oldest picture, on the screen or already replaced: the GPU is done with it
    float result = estimate;
    if (gDirectExposure.get() > 0)
    {
        if (g_pf.directSkip > 0u)
            --g_pf.directSkip;
        else if (last.exposure > 0.0f && !(g_pf.directMenu && g_pf.directClear)) // white text of a menu is no light of the world
        {
            // A few pixels of every picture are enough: the adaptation takes half a second. The first value has only one picture.
            const uint32_t count = g_pf.directExposure > 0.0f ? 64u : 1024u;
            const uint32_t* pixels = static_cast<const uint32_t*>(dev->fb[dev->back]);
            const float partly = gExposurePartly.get() > 0 ? exposure::kPartlyClippedLight : exposure::kClippedLight;
            float sum = 0.0f;
            uint32_t first = 0u;
            bool picture = false;
            for (uint32_t i = 0u; i < count; ++i)
            {
                float u = 0.0f, v = 0.0f;
                exposure::Place(g_pf.directPlace++, &u, &v);
                uint32_t pixel = pixels[static_cast<uint32_t>(v * dev->cbd[dev->back].height) * FUELGX_SCREEN_STRIDE +
                                        static_cast<uint32_t>(u * dev->cbd[dev->back].width)];
                // The glow is no light of the world: take the screen blend out again. The HUD lies over it and never got it; its
                // dark parts, taken for glow, would count as black and drive the exposure up (hglowmeter 0 does that).
                const uint32_t column = static_cast<uint32_t>(u * kGlowColumns), row = static_cast<uint32_t>(v * kGlowRows);
                if (g_glow.shown[dev->back] && !(gGlowMeter.get() > 0 && (g_glow.usedCover[dev->back][row] >> column & 1u)))
                {
                    const uint32_t b = dev->back;
                    const gxm::Target& t = gxm::g_tt.t[g_glow.result[g_glow.used[b]]];
                    const float gu = std::min(std::max(u + g_glow.usedShift[b][0], 0.0f), 0.9999f);
                    const float gv = std::min(std::max(v + g_glow.usedShift[b][1], 0.0f), 0.9999f);
                    uint32_t added = static_cast<const uint32_t*>(t.cmem.base)[static_cast<uint32_t>(gv * kGlowHeight) * t.cstridePixels +
                                                                                     static_cast<uint32_t>(gu * kGlowWidth)];
                    const glow::Band& h = g_glow.usedHorizon[b];
                    if (g_glow.usedSky[b] < 1.0f && h.a * u + h.b * v + h.c < 0.0f && glow::LooksLikeSky(pixel, VignetteLeaves(u, v)))
                        added = glow::ShareOf(added, g_glow.usedSky[b]);
                    pixel = gGlowMeter.get() > 0 && g_glow.nearBelow[b] > 0.0f
                                ? glow::WithoutSpillApart(pixel, added, 30.0f * (h.a * u + h.b * v + h.c) > g_glow.nearBelow[b])
                                : glow::Without(pixel, added);
                }
                first = i == 0u ? pixel : first;
                picture |= pixel != first;
                sum += exposure::LogLuminance(pixel, last, last.vignette ? g_pf.vignetteStrength.At(u, v) : 0.0f, partly);
            }
            if (picture) // one colour: a blank screen, or Vita3K, where the CPU does not see what was drawn
            {
                g_pf.directClear = !g_pf.directMenu;
                g_pf.directBase = estimate;
                g_pf.directExposure = exposure::Adapt(sum / static_cast<float>(count), h.screenLum, h.toneMapping.z, h.toneMapping.w,
                                                      g_pf.directExposure, h.oldWeight);
            }
        }
        // Vita3K has no picture to measure: the mean of the console's measurements keeps its pictures comparable.
        result = g_pf.directExposure > 0.0f ? g_pf.directExposure * exposure::kDirectScale : estimate * exposure::kMeanToEstimate;
        // Held behind a menu, it still follows what is set there: brightness, weather and time of day.
        if (g_pf.directExposure > 0.0f && g_pf.directMenu && g_pf.directClear && g_pf.directBase > 0.0f)
            result *= estimate / g_pf.directBase;
    }
    if (gDirectExposureFix.get() > 0)
        result = 0.0001f * static_cast<float>(gDirectExposureFix.get());
    g_pf.directEstimate = estimate;
    g_pf.directLum = h.screenLum;
    last = exposure::Shown();
    last.exposure = result;
    g_pf.directShown = result;
    return result;
}

float ShownExposure() { return g_pf.directShown; }

bool DirectNightDue()
{
    return gNightShift.get() > 0 && gDirectGrade.get() > 0 && DirectBackBufferEnabled() &&
           g_pf.cfg.hdr.blueShift.w < exposure::kNightShiftFrom;
}

void LogExposure(const char* name)
{
    if (gGlow.get() > 0 && DirectBackBufferEnabled() && gxm::g_tt.dev)
        FUELGX_LOG("GLOW %s %s, rows %.2f to %.2f, skyline %.3f, open sun %.2f, bloom of the original %.2f %.2f %.2f, strength %.2f, lobe of the day %.2f %.2f %.2f radius %.2f share %.2f, sky keeps %.2f, near limit %.4f %.4f, HUD rows %08x %08x %08x %08x\n", name,
                   g_glow.shown[(gxm::g_tt.dev->back + FUELGX_DISPLAY_BUFFERS - 1u) % FUELGX_DISPLAY_BUFFERS] ? "drawn" : "not drawn", static_cast<double>(g_glow.rows[0]), static_cast<double>(g_glow.rows[1]),
                   static_cast<double>(g_glow.skyline), static_cast<double>(g_glow.openSun), static_cast<double>(g_glow.bloom[0]),
                   static_cast<double>(g_glow.bloom[1]), static_cast<double>(g_glow.bloom[2]), static_cast<double>(g_glow.strength), static_cast<double>(g_glow.lobe[0]), static_cast<double>(g_glow.lobe[1]),
                   static_cast<double>(g_glow.lobe[2]), static_cast<double>(g_glow.lobe[3]), static_cast<double>(g_glow.lobe[4]), static_cast<double>(g_glow.sky),
                   static_cast<double>(g_glow.things), static_cast<double>(g_glow.behind), static_cast<unsigned>(g_glow.coverFrame[0]),
                   static_cast<unsigned>(g_glow.coverFrame[1]), static_cast<unsigned>(g_glow.coverFrame[2]), static_cast<unsigned>(g_glow.coverFrame[3]));
    if (!DirectBackBufferEnabled())
        FUELGX_LOG("EXPOSURE %s by the passes of the original\n", name);
    else if (gDirectExposureFix.get() > 0)
        FUELGX_LOG("EXPOSURE %s %.4f fixed by directexpfix (estimate %.4f), screen %.4f\n", name, 0.0001 * gDirectExposureFix.get(),
                   static_cast<double>(g_pf.directEstimate), static_cast<double>(g_pf.directLum)); // read by tools/emulator_exposure.py
    else if (gDirectExposure.get() > 0 && g_pf.directExposure > 0.0f)
        FUELGX_LOG("EXPOSURE %s %.4f from the picture (estimate %.4f)\n", name,
                   static_cast<double>(g_pf.directShown), static_cast<double>(g_pf.directEstimate));
    else if (gDirectExposure.get() > 0)
        FUELGX_LOG("EXPOSURE %s %.4f from the light x the mean of the console, no picture can be read (estimate %.4f)\n", name,
                   static_cast<double>(g_pf.directShown), static_cast<double>(g_pf.directEstimate));
    else
        FUELGX_LOG("EXPOSURE %s %.4f estimated from the light\n", name, static_cast<double>(g_pf.directEstimate));
}

namespace
{
float NightShift(const HdrParams& h)
{
    const float rest = 1.0f - std::fmin(1.0f, h.blueShift.w * h.averageLum);
    return 0.01f * static_cast<float>(std::min(std::max(gDirectShift.get(), 0), 100)) * rest * rest;
}

// The night shift of every pixel (k[2] of the night passes). False: none at this hour.
bool PixelNight(const HdrParams& h, float k[4])
{
    const float exposure = g_pf.shown[gxm::g_tt.dev->back].exposure;
    if (!DirectNightDue() || !(exposure > 0.0f))
        return false;
    k[0] = h.blueShift.x;
    k[1] = h.blueShift.y;
    k[2] = h.blueShift.z;
    k[3] = exposure::NightWeight(h.blueShift.w, exposure);
    return true;
}

// exposure::NightLess for this picture; false: none, `less` is 0.
bool PictureNightLess(const HdrParams& h, float less[3])
{
    less[0] = less[1] = less[2] = 0.0f;
    const float exposure = g_pf.shown[gxm::g_tt.dev->back].exposure;
    if (gNightLess.get() <= 0 || gNightShift.get() > 0 || gDirectGrade.get() <= 0 || !DirectBackBufferEnabled() ||
        !(h.blueShift.w < exposure::kNightShiftFrom) || !(exposure > 0.0f))
        return false;
    const float k[4] = {h.blueShift.x, h.blueShift.y, h.blueShift.z, exposure::NightWeight(h.blueShift.w, exposure)};
    exposure::NightLess(k, &h.nightHue.x, less);
    for (int c = 0; c < 3; ++c)
        less[c] *= 0.01f * static_cast<float>(std::min(gNightLess.get(), 200));
    return less[0] + less[1] + less[2] > 0.0f;
}

// The grade of directbb=1: factor[c] of the picture and the vignette over it. False: the picture stays as it is.
bool DirectGrade(const HdrParams& h, float factor[3], bool& vignette)
{
    vignette = false;
    factor[0] = factor[1] = factor[2] = 1.0f;
    if (gDirectGrade.get() <= 0 || !DirectBackBufferEnabled())
        return false;
    vignette = h.vignetteSlot != kNoTextureSlot && IsTextureSlotValid(h.vignetteSlot);
    // Tint: retail mixes with luminance x colour. Night shift: retail turns dark pixels blue by their own luminance, here all by
    // the average of the picture. Both are exact for grey of that luminance.
    // The shift is off: it also takes the colour of what is lit at night (flags, headlights), which retail spares.
    const float shift = NightShift(h);
    const float tint = std::fmin(std::fmax(h.tint.w, 0.0f), 1.0f);
    const auto of = [&](float blue, float colour) {
        return std::fmin((1.0f + shift * (blue - 1.0f)) * (1.0f + tint * (colour - 1.0f)), 2.0f);
    };
    factor[0] = of(h.blueShift.x, h.tint.x);
    factor[1] = of(h.blueShift.y, h.tint.y);
    factor[2] = of(h.blueShift.z, h.tint.z);
    return vignette || tint > 0.0f || shift >= 0.004f;
}

// The exposure has to undo it in the picture of this buffer.
void NoteNight(const float k[4])
{
    exposure::Shown& shown = g_pf.shown[gxm::g_tt.dev->back];
    std::copy(k, k + 4, shown.night);
}

void NoteNightLess(const float less[3])
{
    std::copy(less, less + 3, g_pf.shown[gxm::g_tt.dev->back].less);
}

// The middle as without the blur, its rim with four more reads: no pixel is drawn twice. `k`: the constants of kHdrMenuGrade.
bool DrawMenuBlur(const HdrParams& h, const HdrInput& picture, const HdrInput& vignette, const float (*k)[4])
{
    if (gMenuBlur.get() <= 0 || !h.menu || !(h.radialBlur.w > 0.0f) ||
        !HdrFragmentProgram(kHdrMenuGradeBlur, TargetColorFormat::U8U8U8U8, gPostOpt.get() > 0 ? 1 : 0))
        return false;
    float taps[16][4] = {}, eight[8], blur[5][4];
    gxm::SetPostFxMotionBlurKernel(g_pf.cfg.motionBlurDecay);
    gxm::GetSampleOffsetWeight(taps);
    for (int i = 0; i < 8; ++i)
        eight[i] = taps[i][2];
    memcpy(blur, k, 2u * sizeof(blur[0]));
    blur[1][3] = h.radialBlur.w;
    menublur::PairTaps(eight, blur[2], blur[3]);
    memcpy(blur[4], k[2], sizeof(blur[4]));
    const auto part = [&](const menublur::Tiles& t, int pass, bool linear, uint32_t constants)
    {
        const HdrInput in[2] = {{picture.slot, linear}, vignette};
        const UiDepthTiles::Rect rect = {t.x0, t.y0, t.x1, t.y1};
        return RunHdrPass(pass, kTargetBackBuffer, in, 2, pass == kHdrMenuGrade ? k : blur, constants, false, true, false, nullptr, -1.0f, nullptr, &rect);
    };
    bool ok = part(menublur::kSharp, kHdrMenuGrade, picture.linear, 3u);
    for (const menublur::Tiles& t : menublur::kBlurred)
        ok = part(t, kHdrMenuGradeBlur, true, 5u) && ok;
    return ok;
}

// The multiply of the grade turns orange red: the mix towards luminance x colour needs the picture's own luminance. So
// behind a menu, where nothing moves, the picture is a texture and it is drawn anew. The tint keeps the luminance, so
// the measured exposure has only the night shift to undo, which `factor` returns.
bool DrawMenuGrade(const HdrParams& h, const HdrInput& picture, const HdrInput& vignette, float factor[3])
{
    const float shift = NightShift(h);
    const auto night = [&](float blue) { return 1.0f + shift * (blue - 1.0f); };
    float k[3][4] = {{night(h.blueShift.x), night(h.blueShift.y), night(h.blueShift.z), std::fmin(std::fmax(h.tint.w, 0.0f), 1.0f)},
                     {h.tint.x, h.tint.y, h.tint.z, 0.0f}};
    const HdrInput both[2] = {picture, vignette};
    if (PixelNight(h, k[2]) && RunHdrPass(kHdrMenuGradeNight, kTargetBackBuffer, both, 2, k, 3, false, true))
        NoteNight(k[2]);
    else
    {
        PictureNightLess(h, k[2]);
        for (int c = 0; c < 3; ++c)
            k[0][c] *= 1.0f + k[2][c];
        if (!DrawMenuBlur(h, picture, vignette, k) && !RunHdrPass(kHdrMenuGrade, kTargetBackBuffer, both, 2, k, 3, false, true))
            return false;
        NoteNightLess(k[2]);
        for (int c = 0; c < 3; ++c)
            k[0][c] /= 1.0f + k[2][c];
    }
    for (int c = 0; c < 3; ++c)
        factor[c] = k[0][c];
    return true;
}

// What the exposure has to undo in the picture of this buffer.
void NoteShownGrade(const float factor[3], bool vignette)
{
    exposure::Shown& shown = g_pf.shown[gxm::g_tt.dev->back];
    shown.vignette = vignette;
    for (int c = 0; c < 3; ++c)
        shown.factor[c] = factor[c];
}
} // namespace

bool DirectGradeNeedsPicture()
{
    const HdrParams& h = g_pf.cfg.hdr;
    return gMenuTint.get() > 0 && h.menu && h.tint.w > 0.0f && gDirectGrade.get() > 0 && DirectBackBufferEnabled();
}

bool DrawDirectGrade(uint16_t picture)
{
    const HdrParams& h = g_pf.cfg.hdr;
    if (gDirectGrade.get() <= 0 || !DirectBackBufferEnabled() || !EnsureBlitPipeline() || !EnsureRing())
        return false;
    float factor[3];
    bool vignette = false;
    if (!DirectGrade(h, factor, vignette) && picture == kNoTextureSlot)
        return false;
    const HdrInput in = {vignette ? h.vignetteSlot : EnsureClearTex(), true};
    if (picture != kNoTextureSlot)
    {
        float shown[3];
        if (DrawMenuGrade(h, {picture, false}, in, shown))
        {
            NoteShownGrade(shown, vignette);
            return true;
        }
        BlitSlotRect(picture, kTargetBackBuffer, 0.0f, 0.0f, static_cast<float>(FUELGX_SCREEN_W),
                     static_cast<float>(FUELGX_SCREEN_H), 0.0f, 0.0f, 1.0f, 1.0f, false, true);
    }
    // With a tint or directshift the quad has a factor for each channel, and blending has no room for both.
    float night[1][4] = {};
    const bool plain = factor[0] == 1.0f && factor[1] == 1.0f && factor[2] == 1.0f;
    if (plain && PictureNightLess(h, night[0]) && RunHdrPass(kHdrGradeNight, kTargetBackBuffer, &in, 1, night, 1, false, true))
    {
        NoteNightLess(night[0]);
        NoteShownGrade(factor, vignette);
        return true;
    }
    const float k[1][4] = {{0.5f * factor[0], 0.5f * factor[1], 0.5f * factor[2], 1.0f}};
    if (!RunHdrPass(kHdrGrade, kTargetBackBuffer, &in, 1, k, 1, false, true))
        return false;
    NoteShownGrade(factor, vignette);
    return true;
}

void PrepareUpscale()
{
    for (const int pass : {static_cast<int>(kHdrUpscale), static_cast<int>(kHdrUpscaleDepth), static_cast<int>(kHdrUpscaleNight),
                           static_cast<int>(kHdrUpscaleDepthNight), static_cast<int>(kHdrGradeNight)})
        HdrFragmentProgram(pass, TargetColorFormat::U8U8U8U8, gPostOpt.get() > 0 ? 1 : 0);
}

bool DrawUpscale(uint16_t world, uint16_t depth, const UiDepthTiles* where)
{
    const HdrParams& h = g_pf.cfg.hdr;
    float factor[3];
    bool vignette = false;
    const bool graded = DirectGrade(h, factor, vignette);
    if (!EnsureBlitPipeline() || !EnsureRing())
        return false;
    float k[3][4] = {{factor[0], factor[1], factor[2], 1.0f}};
    const int opt = gPostOpt.get() > 0 ? 1 : 0;
    const bool night = PixelNight(h, k[2]) && HdrFragmentProgram(kHdrUpscaleNight, TargetColorFormat::U8U8U8U8, opt) &&
                       HdrFragmentProgram(kHdrUpscaleDepthNight, TargetColorFormat::U8U8U8U8, opt);
    const int plain = night ? kHdrUpscaleNight : kHdrUpscale, deep = night ? kHdrUpscaleDepthNight : kHdrUpscaleDepth;
    const HdrInput in[3] = {{vignette ? h.vignetteSlot : EnsureClearTex(), true}, {world, true}, {depth, false}};
    // Behind a menu the smaller world is the texture the tint wants: one quad enlarges and tints, no copy and no second
    // end of the scene. The menu covers what would test against the depth.
    float shown[3];
    if (DirectGradeNeedsPicture() && DrawMenuGrade(h, in[1], in[0], shown))
    {
        NoteShownGrade(shown, vignette);
        return true;
    }
    // Without its program the depth is left out: the picture matters more than what the HUD hides behind it.
    const bool withDepth = depth != kNoTextureSlot && HdrFragmentProgram(kHdrUpscaleDepth, TargetColorFormat::U8U8U8U8,
                                                                         gPostOpt.get() > 0 ? 1 : 0);
    // For the light beams alone the depth goes only where they are: a third read and a depth write for every pixel of the
    // screen cost about 2 ms on the console. Outside those tiles the depth stays at its far background, as without beams.
    const bool parts = withDepth && gBeamRect.get() > 0 && where && where->asked && !where->whole && !GlowNeedsDepth();
    if (gBeamRect.get() > 1 && withDepth)
    {
        FUELGX_LOG("BEAMRECT %s rects=%u tiles=%d\n", parts ? "parts" : "whole", where ? (unsigned)where->count : 0u,
                   where ? where->tiles() : 0);
        for (uint32_t i = 0u; parts && i < where->count; ++i)
            FUELGX_LOG("BEAMRECT tiles %d %d to %d %d\n", where->rects[i].x0, where->rects[i].y0, where->rects[i].x1,
                       where->rects[i].y1);
    }
    const bool everywhere = withDepth && !parts;
    float less[3] = {};
    if (!night && PictureNightLess(h, less))
        for (int c = 0; c < 3; ++c)
        {
            k[0][c] *= 1.0f + less[c];
            k[1][c] = less[c];
        }
    if (!RunHdrPass(everywhere ? deep : plain, kTargetBackBuffer, in, everywhere ? 3u : 2u, k, 3, false, true,
                    everywhere))
        return false;
    for (uint32_t i = 0u; parts && i < where->count; ++i)
        RunHdrPass(deep, kTargetBackBuffer, in, 3u, k, 3, false, true, true, nullptr, -1.0f, nullptr, &where->rects[i]);
    if (night)
        NoteNight(k[2]);
    NoteNightLess(less);
    if (graded)
        NoteShownGrade(factor, vignette);
    return true;
}

void ResetExposure()
{
    g_pf.exposureValid = false;
    g_pf.exposureFrame = 0u;
    g_pf.directExposure = 0.0f;
    g_pf.directClear = false;
    g_pf.directSkip = FUELGX_DISPLAY_BUFFERS;
    g_glow.before = false;
}

void SetMenuOverPicture(bool menu) { g_pf.directMenu = menu; }
bool MenuOverPicture() { return g_pf.directMenu; }

bool RunPostFxChain(TargetHandle srcMain, TargetHandle finalDst, bool keepDstSceneOpen)
{
    const Config& cfg = g_pf.cfg;
    const HdrParams& h = cfg.hdr;
    TargetInfo src;
    bool ok = cfg.toneMappingEnabled && GetTargetInfo(srcMain, &src) && EnsureBlitPipeline() && EnsureRing() && EnsureHdrTargets();
    const HdrInput scene = {TargetTextureSlot(srcMain), false};
    const HdrInput shrunk = {TargetTextureSlot(kTargetShrunkCopy), true};
    HdrInput exposure = {kNoTextureSlot, false};
    const int bloomMode = gBloomMode.get();
    const bool wantBloom = ok && cfg.bloomEnabled && bloomMode > 0;
    const uint32_t expEvery = gExpEvery.get() > 1 ? static_cast<uint32_t>(gExpEvery.get()) : 1u;
    const bool runExposure = !g_pf.exposureValid || (g_pf.exposureFrame % expEvery) == 0u;
    if (ok)
        ++g_pf.exposureFrame;
    if (ok && (wantBloom || runExposure))
        ok = RunHdrPass(kHdrShrink, kTargetShrunkCopy, &scene, 1, nullptr, 0);
    if (ok && runExposure)
    {
        const float quarter[1][4] = {{0.25f / 64.0f, 0.25f / 64.0f, 0.0f, 0.0f}};
        ok = RunHdrPass(kHdrLogLum, g_pf.logLum, &shrunk, 1, quarter, 1);
        const float two[1][4] = {{2.0f / 64.0f, 2.0f / 64.0f, 0.0f, 0.0f}};
        const HdrInput log64 = {TargetTextureSlot(g_pf.logLum), true};
        ok = ok && RunHdrPass(kHdrAverage, g_pf.logLumSmall, &log64, 1, two, 1);
        const uint32_t next = g_pf.exposureIndex ^ 1u;
        const HdrInput adapt[2] = {{TargetTextureSlot(g_pf.logLumSmall), true},
                                   {TargetTextureSlot(g_pf.exposure[g_pf.exposureIndex]), false}};
        const float oldW = !g_pf.exposureValid ? 0.0f
                           : expEvery > 1u     ? powf(h.oldWeight, static_cast<float>(expEvery))
                                               : h.oldWeight;
        const float ke[1][4] = {{1.0f / h.screenLum, h.toneMapping.z, h.toneMapping.w, oldW}};
        ok = ok && RunHdrPass(kHdrExposure, g_pf.exposure[next], adapt, 2, ke, 1);
        if (ok)
        {
            g_pf.exposureIndex = next;
            g_pf.exposureValid = true;
        }
    }
    if (ok)
        exposure.slot = TargetTextureSlot(g_pf.exposure[g_pf.exposureIndex]);

    HdrInput bloom = {EnsureClearTex(), true};
    if (ok && wantBloom)
    {
        const HdrInput in[2] = {shrunk, exposure};
        const float kb[1][4] = {{4.0f * h.bloom.x * 0.3f / h.screenLum, h.bloom.y, h.bloom.z, 0.0f}};
        bool b = RunHdrPass(kHdrBloomInit, kTargetBloomA, in, 2, kb, 1);
        b = b && Blur11(kTargetBloomA, kTargetBloomB, 1.0f, 0.0f) && Blur11(kTargetBloomB, kTargetBloomA, 0.0f, 1.0f);
        if (bloomMode == 1)
        {
            if (b)
                bloom.slot = TargetTextureSlot(kTargetBloomA);
        }
        else
        {
            // The star: two diagonal blurs, 3 and then 6 texels per tap.
            b = b && Blur11(kTargetBloomA, kTargetBloomB, 3.0f, 3.0f) && Blur11(kTargetBloomB, g_pf.star[0], 6.0f, 6.0f);
            b = b && Blur11(kTargetBloomA, kTargetBloomB, -3.0f, 3.0f) && Blur11(kTargetBloomB, g_pf.star[1], -6.0f, 6.0f);
            const HdrInput sum[3] = {{TargetTextureSlot(kTargetBloomA), false},
                                     {TargetTextureSlot(g_pf.star[0]), false},
                                     {TargetTextureSlot(g_pf.star[1]), false}};
            const float ks[1][4] = {{h.bloom.w, 0.0f, 0.0f, 0.0f}};
            if (b && RunHdrPass(kHdrBloomSum, g_pf.bloomSum, sum, 3, ks, 1))
                bloom.slot = TargetTextureSlot(g_pf.bloomSum);
        }
    }

    if (ok && cfg.show != Config::kShowOff)
    {
        const HdrInput in = cfg.show == Config::kShowScene ? scene : cfg.show == Config::kShowExposure ? exposure
                              : cfg.show == Config::kShowShadows ? HdrInput{TargetTextureSlot(kTargetShadowAtlas), false} : bloom;
        const float ks[1][4] = {{cfg.showScale, 0.0f, 0.0f, 0.0f}};
        return RunHdrPass(kHdrShow, finalDst, &in, 1, ks, 1, keepDstSceneOpen);
    }

    const uint16_t vignette = h.vignetteSlot != kNoTextureSlot && IsTextureSlotValid(h.vignetteSlot) ? h.vignetteSlot : EnsureClearTex();
    bool radial = ok && cfg.motionBlurEnabled && gRadialBlur.get() != 0 && h.radialBlur.w > 0.0f;
    if (radial && g_pf.ldr == kNoTarget)
    {
        TargetCreateDesc d;
        d.width = FUELGX_SCREEN_W;
        d.height = FUELGX_SCREEN_H;
        d.name = "tone mapped";
        g_pf.ldr = CreateTarget(d);
        radial = g_pf.ldr != kNoTarget;
    }
    if (ok)
    {
        const HdrInput in[4] = {scene, exposure, bloom, {radial ? EnsureClearTex() : vignette, true}};
        const bool grade = h.tint.w > 0.0f || h.blueShift.w < 100.0f;
        const float kt[3][4] = {{1.0f / 128.0f, 0.0f, 0.0f, 0.0f},
                                {h.blueShift.x, h.blueShift.y, h.blueShift.z, h.blueShift.w},
                                {h.tint.x, h.tint.y, h.tint.z, h.tint.w}};
        ok = RunHdrPass(grade ? kHdrToneGrade : kHdrTone, radial ? g_pf.ldr : finalDst, in, 4, kt, 3, !radial && keepDstSceneOpen);
    }
    if (ok && radial)
    {
        float taps[16][4] = {};
        gxm::SetPostFxMotionBlurKernel(cfg.motionBlurDecay);
        gxm::GetSampleOffsetWeight(taps);
        float kr[3][4] = {{h.radialBlur.x, h.radialBlur.y, h.radialBlur.z, h.radialBlur.w}};
        for (int i = 0; i < 8; ++i)
            kr[1 + i / 4][i % 4] = taps[i][2];
        const HdrInput in[2] = {{TargetTextureSlot(g_pf.ldr), true}, {vignette, true}};
        ok = RunHdrPass(kHdrRadial, finalDst, in, 2, kr, 3, keepDstSceneOpen);
    }
    if (ok)
        return true;
    TargetInfo dst;
    return GetTargetInfo(finalDst, &dst) &&
           CopyTargetRect(srcMain, finalDst, 0.0f, 0.0f, static_cast<float>(dst.width), static_cast<float>(dst.height), 0.0f, 0.0f,
                          1.0f, 1.0f, false, keepDstSceneOpen);
}

const Stats& GetStats() { return g_pf.stats; }
void ResetStats() { g_pf.stats = Stats(); }

} // namespace postfx
} // namespace fuelgx
