// Internal state shared by gxm_targets.cpp (targets, scenes, viewport) and gxm_queue.cpp (draw queue, frame).
// Not installed. See docs/BACKEND.md.
#pragma once

#include "fuelgx/gxm_targets.h"
#include "gxm_internal.h"
#include "fuelgx/auto_res.h"

namespace fuelgx
{
namespace gxm
{
// Drawn on the finished picture: 2D batches and SetOverlayScene items.
bool AfterPostFx(const QueueItem& item);

// Sort key of the pictures on the screen (screen_effects_gxm.cpp): mud, then water, then dirt.
constexpr uint8_t kScreenFxSortA = 2u, kScreenFxSortB = 249u;
// Screen water bends a copy of the picture. Drawn straight to the back buffer (directbb) there is none, so the queue
// takes one; its pixels have the tone curve already.
bool SamplesBackBufferCopy(const QueueItem& item);
// Drops of a few pixels that bend the last finished picture instead, drawn after the grading (screendrops 1): the scene need
// not end for a copy.
constexpr uint8_t kLastPictureSortB = 0xFFu;
// Sort C of mud and dirt that look at the last finished picture for what is brighter than white (screenmud 1), in their old place.
constexpr uint8_t kMudLastPictureSortC = 1u;
bool MudOnLastPicture(const QueueItem& item);
bool SamplesLastPicture(const QueueItem& item);

constexpr uint32_t kMaxTargets = 24;

struct Target
{
    bool used = false;
    bool lazy = false; // named target created on first use
    const char* name = "";
    uint32_t width = 0, height = 0;
    TargetColorFormat color = TargetColorFormat::None;
    bool hasDepth = false;
    SceGxmRenderTarget* rt = nullptr; // not owned: shared by size (RtCache)
    SceGxmColorSurface cs;
    GpuBlock cmem;
    uint32_t cstridePixels = 0;
    uint32_t cubeSize = 0;      // cube target: side of a face, 0 otherwise
    uint32_t cubeFaceBytes = 0; // cube target: distance of the faces in cmem, 0 when they form a strip
    SceGxmDepthStencilSurface ds;
    GpuBlock dmem;
    uint16_t slot = kNoTextureSlot;
    bool sceneOpen = false;
    uint32_t scenes = 0;
};

struct RtEntry
{
    uint32_t w = 0, h = 0;
    SceGxmRenderTarget* rt = nullptr;
};

// The world's own surfaces, for a picture that is enlarged by us (auto_res.h). One block of memory for every size.
struct WorldSurfaces
{
    bool tried = false, ready = false;
    int steps = 0, copySteps = 0; // surfaces made so far: of the sizes, and over the copy block
    int most = autores::kSteps - 1; // the smallest size still to be had: one that failed is not tried again
    GpuBlock color[2], depth; // the second colour block: only for a splash, which bends a copy of the picture
    SceGxmColorSurface cs[2][autores::kSteps];
    SceGxmDepthStencilSurface ds[autores::kSteps];
    uint16_t colorSlot[2][autores::kSteps];
    uint16_t depthSlot[autores::kSteps];
    SceGxmRenderTarget* rt[autores::kSteps] = {};
};

struct TargetTable
{
    GxmRenderer* owner = nullptr;
    FuelgxDevice* dev = nullptr;
    SceGxmContext* ctx = nullptr;
    Target t[kMaxTargets];
    RtEntry rts[12];
    TargetHandle active = kNoTarget;
    uint16_t depthSlot = kNoTextureSlot; // texture over the display depth surface
    uint16_t fbSlot[FUELGX_DISPLAY_BUFFERS] = {kNoTextureSlot, kNoTextureSlot, kNoTextureSlot};
    uint16_t fbSlotWidth[FUELGX_DISPLAY_BUFFERS] = {}, spareSlotWidth = 0; // of the picture they were made for
    uint16_t spareSlot = kNoTextureSlot; // texture over the spare display buffer
    uint16_t splashSource = kNoTextureSlot; // of this frame: the picture so far, in the buffer that was given up for it
    ViewportRecord vp[kViewportCount];
    bool vpSet[kViewportCount] = {};
    int curViewport = 0; // the original's byte +0xD0D, set by SetupViewport (inference)
    uint32_t ringFrame = 0xFFFFFFFFu;
    bool displayBegunThisFrame = false;
    bool frameClearOn = false;
    Vec4f frameClear = {0, 0, 0, 1};
    bool frameClearDone = false;
    bool uiNeedsSceneDepth = false; // KeepSceneDepthForUi, reset with the frame
    bool mainBegunThisFrame = false;
    UiDepthTiles uiDepthAsked; // as uiNeedsSceneDepth, but of the game thread alone, and where
    WorldSurfaces world;
    int worldStep = -1; // >= 0: the scenes of the back buffer go to the world's own surfaces of this step
    int worldBuffer = 0;
    bool worldDepthStored = false; // for the enlarging quad: the HUD tests against it
};
extern TargetTable g_tt;

// gxm_targets.cpp
bool TargetsInit(GxmRenderer* owner, FuelgxDevice* dev);
void TargetsTerm();
void ClearInternalTargetHandles();
bool EnsureTarget(TargetHandle h); // creates a lazy named target
// Raw scene begin / end on the context for a target (no renderer bookkeeping). Used by GxmRenderer::BeginTargetScene.
// For the next scene that is not the display's: only its first rows are drawn to (tunable "shadowregion"). 0: all.
void SetSceneRows(uint32_t rows);
int SceneBegin(Target& t, uint32_t flags, float bgDepth, uint8_t bgStencil);
int SceneEnd(Target& t);
void FlushVertices(); // after every draw (tunable midflush)
// Applies a viewport record to the open scene of `t` (D3D semantics: NDC +-1 maps to the rectangle, y down).
void ApplyViewportToScene(const Target& t, const ViewportRecord& v);
void ApplyFullViewport(const Target& t);
// True if `slot` is the texture slot of a target whose scene is open now (sampling it would read what the scene writes).
// BindFragmentTexture (gxm_texture.cpp) refuses such a bind.
bool TargetSlotInOpenScene(uint16_t slot);
// True if `slot` belongs to an active render target in `g_tt.t` (guards ReleaseTextureSlot against accidental slot-0 frees).
bool TargetOwnsTextureSlot(uint16_t slot);

// Texture slot over the depth of the main scene (the display S8D24 surface kTargetMain shares), for shaders that read
// sZBuffer. Inside a resumed scene it holds what the scene before the screen copy stored.
uint16_t MainDepthTextureSlot();
uint32_t RenderWidth(); // of this frame's picture
bool RenderScaled();  // this frame's picture is smaller than the screen (renderscale)
float ExtraLodBias(); // added to the mip bias of every texture (renderlod)
uint16_t BackBufferTextureSlot(); // texture over the display buffer of this frame
uint16_t LastPictureTextureSlot(uint32_t age = 1u); // and of the frame before it, with everything that was drawn on top
// With no scene open: the spare display buffer becomes the back buffer of this frame and the old one the spare. Returns
// the texture over the old one, which stays as it is until a later frame's scene draws into it (the GPU runs the fragment
// work of the scenes in their order, so after every read of this frame). kNoTextureSlot: nothing was changed.
uint16_t SwapBackBufferWithSpare();

UiDepthTiles TakeUiDepthAsked(); // what KeepSceneDepthForUi was called for since the last call
// The world of this picture is drawn at `step` into surfaces of its own. False: not available, draw as always.
void WorldPrepare(int lowestStep); // the surfaces down to this step, ahead of their first use
int WorldMostStep();               // the smallest step that can be had
void WorldRetrySteps();            // after a load: a size that could not be made may be tried again
bool WorldPassBegin(int step, bool storeDepth);
void WorldPassEnd();
uint16_t WorldColorSlot(); // of the step and buffer the pass draws into
uint16_t WorldDepthSlot();

// gxm_autores.cpp
void AutoResFrame();                                             // a new picture: its scenes are timed from here
int AutoResDecide(const autores::Load& load, bool menuOverPicture); // the step for its world, -1: as always
// For the glow's safety net: the step of the last world (-1: sizes are fixed), the last GPU time that came back (0: none),
// and whether this is a scripted run.
void AutoResState(int* step, float* gpuMs, bool* scripted);
int AutoResLowestStep(); // of the tunable resmin

// gxm_queue.cpp
bool QueueInit(GxmRenderer* owner, SceGxmShaderPatcher* patcher);
void QueueTerm(SceGxmShaderPatcher* patcher);

} // namespace gxm
} // namespace fuelgx
