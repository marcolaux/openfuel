# Render graph and memory budget for the GXM back end

Status: design document. Nothing in this project has ever been linked or run (the only GXM code is the build-only
smoke test in `samples/gxm_smoke`, never run), so nothing below is a measurement of the game or of the Vita; every figure is read from the notes, the decompiled
code or the vitasdk headers, or it is computed from those.

Conventions used throughout:

- **(note)** = `fuel-tools/docs/RENDERER_NOTES.md`, section named in brackets; **(code)** = decompiled function,
  address given (files in `FUELDecompilation/LIBPC_TNL/D3DTnL_Renderer_*.cpp`).
- **(proposal)** = a choice made in this document, not a fact about the original. **(inference)** = a reading of
  the code that was not confirmed by running anything.
- **(outside headers)** = a figure that is not in the vitasdk headers (the 512 MB / 128 MB memory sizes, display
  size and format, memory block types); the owner gave 960x544, 512 MB main memory and 128 MB video memory (CDRAM).
- W x H = the original's back-buffer size (+0xD10 / +0xD14). On the Vita it is 960 x 544, so W = 960, H = 544,
  aW = 960 - 960 % 8 = 960, aH = 544 - 544 % 8 = 544 (0x00837010). 1 MiB = 1,048,576 bytes.
- Byte counts are exact products of the shown factors. They are raw pixel data only: allocator granularity
  (page size, alignment, stride padding) and the GXM driver memory of each render target are not included
  (see section 4).

## 1. Render targets the original creates

### 1.1 Created at device initialisation and reset (0x00837010, device formats from 0x00836600)

Capability flags (0x00836600): HDR (+0x3CBE5) is set only when the setting `VideoHDRI` (default 1, read in
0x00836840) is on and the device renders to A16B16G16R16F and G16R16F textures. When HDR is set the multisample type
+0x37D4 is forced to 0 (0x00836600). Back-buffer format A8R8G8B8, adapter format X8R8G8B8 (0x00836600). Depth format:
D16 by default; D32 if usable; D24S8 if usable, the last success wins, so D24S8 is preferred and gives the stencil
flag +0x3CBDC (0x00836600). Back-buffer count 1, swap effect discard, multisample type from +0x37D4 (0x00836840).
Every texture below is created by 0x0084D100: `CreateTexture(w, h, 1 level, D3DUSAGE_RENDERTARGET, fmt,
D3DPOOL_DEFAULT)`; it creates **no** depth surface (0x0084D100). All of them are created whether or not a frame
uses them (0x00837010), except the HDR ones, which only exist when +0x3CBE5 is set.

Columns: "Original size/format" is the rule in the code. "Orig. bytes" is the original's size at 960 x 544.
"Vita proposal" is size, GXM colour or depth-stencil format, and bytes, with the formula. The non-HDR and HDR columns
differ where the original's rule differs.

| ID | Name in the game (field) | Original size rule | Original format | Use (source) | Orig. bytes at 960x544 | Vita proposal (size, GXM format) | Vita bytes (formula) |
|---|---|---|---|---|---|---|---|
| T01 | back buffer (swap chain) | W x H, 1 buffer | A8R8G8B8 (+0x37CC) | scene target in non-HDR; final output in both (0x00836840, 0x008562C0 kind 0x17 `GetBackBuffer`) | 960*544*4 = 2,088,960 | 960 x 544, `SCE_GXM_COLOR_FORMAT_U8U8U8U8_ABGR`, **2 buffers** (proposal: display double buffering; the only display pixel format in the SDK is A8B8G8R8, `psp2common/display.h`; the other 8-bit targets use ARGB in `formats.h`, open question 15) | 2 * 960*544*4 = 4,177,920 |
| T02 | auto depth-stencil (+0x37D8) | W x H | D24S8 if usable (stencil flag), else D32, else D16 (0x00836600) | depth for the scene; stencil for kind 0xE volumes | 960*544*4 = 2,088,960 (D24S8) | 960 x 544, `SCE_GXM_DEPTH_STENCIL_FORMAT_S8D24` | 960*544*4 = 2,088,960 |
| T03 | "RenderTarget texture" (+0x3CC10) | W x H | HDR: A16B16G16R16F; else back-buffer format | HDR: the scene target; non-HDR: copy of the back buffer made at kind 0x17 and read by the item effects (0x008562C0, `X2CopyScreen`) | non-HDR 960*544*4 = 2,088,960; HDR 960*544*8 = 4,177,920 | non-HDR 960 x 544 U8U8U8U8; HDR 960 x 544 `F16F16F16F16` | non-HDR 2,088,960; HDR 960*544*8 = 4,177,920 |
| T04 | "ScreenCopy texture" (+0x3CC04) | W x H | same as T03 | copy source for kinds 0x10, 0x15, 0x16; sampled by material shaders (ps +0x1B0, +0x1BC) (0x008562C0; note "Pass binding") | non-HDR 2,088,960; HDR 4,177,920 | same format as T03, 960 x 544 | non-HDR 2,088,960; HDR 4,177,920 |
| T05 | "ShrinkedScreenCopy texture" (+0x3CC08) | sW x sH = aW/2 x aH/2 (non-HDR), aW/4 x aH/4 (HDR) | same as T03 | sampled by material shaders (ps +0x1B4); no decompiled function writes it (the writer is engine side, inference) (0x00855300 in `T1`) | non-HDR 480*272*4 = 522,240; HDR 240*136*8 = 261,120 | non-HDR 480 x 272 U8U8U8U8; HDR 240 x 136 F16x4 | non-HDR 522,240; HDR 261,120 |
| T06 | "PostFXRenderTarget texture" (+0x3CBFC) | W x H | X8R8G8B8 | composite target when item flag 0x8000 is set, then read by the motion blur (kind 0x31) (0x008562C0, 0x00878280); not touched by any non-HDR path in the decompiled code | 960*544*4 = 2,088,960 | HDR only: 960 x 544 U8U8U8U8 (no X8 format used; alpha unused) | HDR 2,088,960; non-HDR 0 |
| T07 | second post-effect target (+0x3CC00) | W x H | X8R8G8B8 | ping-pong partner of T06 (index +0x3CBF8) | 2,088,960 | **not allocated** (proposal): after the composite flips the index, 0x00878280 reads the slot just written and draws to the default target; no decompiled code reads the other one. If undecompiled engine code uses +0x3CC00 this changes (open question 6.7) | 0 |
| T08 | "Adapted luminance texture" (+0x3CC0C) | 128 x 128 fixed | HDR fmt A16B16G16R16F | despite the name: first step of the chain, a copy of the item rectangle of T03, then the input of bloom init (0x008562C0 steps 2 and 6) | HDR 128*128*8 = 131,072 | HDR only: 128 x 128 F16x4 | 131,072 |
| T09 | "Adapted luminance texture" x6 (+0x3CC1C..+0x3CC30) | 1 x 1 fixed, 6 targets | R32F | the persistent adapted luminance, one per item index 0..5 (item +0xD8) (0x00837010, 0x008562C0) | HDR 6 * 1*1*4 = 24 | HDR only: 1 x 1 `SCE_GXM_COLOR_FORMAT_F32_R`, **two copies of each** (double buffer, section 3) | 2 * 6 * 1*1*4 = 48 |
| T10 | "Measure Luminance texture" x8 (+0x3CC34..+0x3CC50) | 128, 64, 32, 16, 8, 4, 2, 1 square | R32F | log-luminance measure and 7 down-samples (0x008562C0 steps 3, 4); filled with 1.0 at creation | HDR (128^2+64^2+32^2+16^2+8^2+4^2+2^2+1^2) * 4 = 21,845 * 4 = 87,380 | HDR only: same sizes, F32_R | 87,380 |
| T11 | "Bloom texture" x4 (+0x3CC54..+0x3CC60) | HDR: 128 x 128; non-HDR: sW x sH | HDR: back-buffer format (A8R8G8B8); non-HDR: T03 format | HDR bloom chain; non-HDR work targets of the fan passes (0x00877A50, 0x00878390) and the ghost/glow blur (0x008562C0). Initial fill (0,0,0,1) | HDR 4 * 128*128*4 = 262,144; non-HDR 4 * 480*272*4 = 2,088,960 | HDR 4 x 128 x 128 U8U8U8U8; non-HDR **2** x 480 x 272 U8U8U8U8 (only +0x3CC54 and +0x3CC58 are used outside the HDR chain in decompiled code) | HDR 262,144; non-HDR 2 * 480*272*4 = 1,044,480 |

### 1.2 Created on demand by engine-side virtuals (S2 and S4 files)

Their callers are engine code that is not decompiled, so **whether and how often a frame uses any of T12 to T18 is
unknown**. They are bitmap resources created through 0x0084CBD0 with usage 1 (render target) or, for depth, 0x0084D2D0
(a D24X8 depth surface, only for a bitmap whose format byte +0x2C is 0x19). The format code table is in note "Textures".
The mip-count field of these bitmaps is not set in the getters; one level is assumed.

| ID | Name (getter, address, field) | Original size rule | Original format | Use | Orig. bytes at 960x544 | Vita proposal | Vita bytes |
|---|---|---|---|---|---|---|---|
| T12 | gGBufferBitmap (vftable 54, 0x00837CE0, +0x107C) | W x H (+0xD10/+0xD14) | code 0x0C = A8R8G8B8 | sampled as a named input (ps +0x1D4, point, clamp) (0x00855300, `T1`) | 960*544*4 = 2,088,960 | not in the first build; if needed 960 x 544 U8U8U8U8 | 2,088,960 |
| T13 | gLightBufferBitmap (vftable 58, 0x00837E60, +0x1084) | W x H | code 0x17 = A16B16G16R16F | light accumulation (name; inference) | 960*544*8 = 4,177,920 | not in the first build; 960 x 544 F16x4 | 4,177,920 |
| T14 | gZBufferBitmap (vftable 56, 0x00837FE0, +0x108C) | W x H | code 0x14 = R32F | sampled as a named input (ps +0x1D0, point) (0x00855300, `T1`); a colour target holding depth, not a depth surface | 960*544*4 = 2,088,960 | not in the first build; 960 x 544 F32_R | 2,088,960 |
| T15 | "GetShadowSliceTarget" bitmap (vftable 46, 0x00837660, +0x1000) | 1024 x 4096 (width = size, height = 4 * size); 2048 x 8192 with option `-HS` | code 0x14 = R32F | shadow atlas, 4 slices of 1024 x 1024 stacked vertically (the 4 comes from `height = size * 4`; the slice count is inference, supported by `ShadowMatricesConstant_Z` having 16 vec4 = 4 matrices, note "state slots" row 6) | 1024*4096*4 = 16,777,216; with `-HS` 2048*8192*4 = 67,108,864 | **512 x 2048** F32_R (proposal, section 5); a 1024 x 4096 target is 16,777,216 | 512*2048*4 = 4,194,304 |
| - | none, the port's own (2026-12-27) | - | - | the near slice blurred for the soft shadow ([LIGHTING.md](LIGHTING.md)); one scene after the shadow atlas, Performance and Quality | - | 256 x 512 F16x4 | 256*512*8 = 1,048,576 |
| T16 | "GetShadowSliceZBuffer" bitmap (vftable 47, 0x00837830, +0x1010) | 1024 x 4096 (2048 x 8192 with `-HS`) | depth surface D24X8, created by 0x0084D2D0 | depth of the shadow pass | 1024*4096*4 = 16,777,216; `-HS` 67,108,864 | 512 x 2048 S8D24 | 512*2048*4 = 4,194,304 |
| T17 | gCubeMapBitmap (vftable 53, 0x00837AC0, +0x1024) | 128 edge, 6 faces (kind 2 = cube, `CreateCubeTexture`, 0x0084CBD0) | code 0x17 = A16B16G16R16F | environment cube map, rendered per face through 0x00842FA0 (face index in the descriptor +0x18, note "Draw submission") | 6*128*128*8 = 786,432 | 128 cube F16x4 (U8U8U8U8 would be 6*128*128*4 = 393,216) | 786,432 |
| T18 | "gCubeMapZ" bitmap (vftable 50, 0x00837950, +0x1058) | 128 x 128 | depth surface D24X8 (0x0084D2D0) | depth for the cube faces | 128*128*4 = 65,536 | 128 x 128 S8D24 (one surface reused by the 6 faces) | 65,536 |

Other facts about targets that matter for the graph:

- A render-target descriptor (+0xFBC) chooses colour target 0 (a texture slot, a cube face, or the default
  `+0x3CC14` target, which falls back to the back buffer), an optional colour target 1 (descriptor +0x20), the depth surface
  (descriptor +0x2C, or +0x37D8) and a pass-kind override (descriptor +0x30, stored at +0x3C618) (0x00854FF0 in `P2`).
  The default colour target indices are +0x3CC14 (read by 0x00842F20) and +0x3CC18 (read by 0x00843010); a
  negative value means the back buffer. Nothing decompiled writes them, so the engine chooses them (inference: in HDR
  mode +0x3CC14 holds T03 and +0x3CC18 the back buffer).
- Frame start clear: colour 0xFF800000, depth 1.0, stencil 0, issued at the end of 0x00837010; whether the per-frame
  clear is the same call is not in the decompiled code.
- Every target is created without multisampling (0x0084D100, 0x0084D2D0); only the back buffer and its depth can be
  multisampled (0x00836840), and the setting is switched off when HDR is available (0x00836600).

## 2. The frame as GXM scenes

### 2.1 What a scene is here, and what GXM gives

From `gxm.h`:

- One `sceGxmBeginScene` takes exactly one `SceGxmColorSurface` and one `SceGxmDepthStencilSurface`; there is no
  multiple-render-target argument. A render-target descriptor with a second colour target (descriptor +0x20) cannot be
  one scene.
- `SceGxmRenderTargetParams` carries width, height, `scenesPerFrame` (range [1, `SCE_GXM_MAX_SCENES_PER_RENDERTARGET`],
  which the header names but does not define) and the multisample mode. Inference: one `SceGxmRenderTarget` per
  distinct size, so the sizes 960x544, 512x2048, 480x272, 128x128, 64x64 ... 1x1 each need one; the driver memory per
  target (`sceGxmGetRenderTargetMemSize`) is not known from headers.
- Tile size 32 x 32 (`SCE_GXM_TILE_SIZEX/Y`): 960 x 544 is 30 x 17 = 510 tiles; 480 x 272 is 15 x 9 = 135; 128 x 128
  is 16; 512 x 2048 is 16 x 64 = 1,024; 1024 x 4096 is 32 x 128 = 4,096; 1 x 1 is one tile.
- Depth-stencil: surface background depth and stencil values (`sceGxmDepthStencilSurfaceSetBackground*`) and
  `SetForceLoadMode` / `SetForceStoreMode` exist. The header has **no colour load/store mode** and no colour clear
  call; the scene flags are only synchronisation flags (`SceGxmSceneFlags`). So (a) a colour "clear" is a drawn quad,
  or nothing if every pixel is overwritten, and (b) whether a scene starts with the old colour of its surface was not
  established from the header; this document therefore never relies on it and resumes a split scene by drawing the
  previous colour as a textured quad (proposal; if a colour load turns out to be the default, that quad can be dropped).
- Colour formats exist in the header for everything used here (`U8U8U8U8_ABGR/ARGB`, `F16F16F16F16_ABGR`, `F32_R`).
  Whether the hardware renders to F16x4 and F32_R at usable speed was not tested.
- Fragment programs are created for one output format and one multisample mode
  (`sceGxmShaderPatcherCreateFragmentProgram(outputFormat, multisampleMode, blendInfo, ...)`), so the set of fragment
  programs multiplies by the number of distinct target formats (U8x4, F16x4, F32) on top of the four blend combinations
  in `VITA_PORT.md`. Not yet counted.
- MSAA: `SCE_GXM_MULTISAMPLE_NONE/2X/4X` and the colour-surface scale mode `SCE_GXM_COLOR_SURFACE_SCALE_MSAA_DOWNSCALE`.
  The memory size of a multisampled depth surface is not stated in the header (section 5 states the assumption).
- Scenes are submitted in order on one context; a scene cannot be interleaved with another. The original switches target
  at any draw (0x00854FF0 compares descriptor +0xFBC with +0xF00 per item), so the back end has to see the whole item
  list and group by target before recording (see 2.4).
- Pass kinds are bytes of the technique key; shader id 0x10 is `Vertex2D_Z` / `vh_2d` (24-byte vertices) used by all
  post-processing quads, other shader ids are the mesh's vertex-format id (note "Draw submission", "Pass-kind
  transition"). The kind change callback is 0x008562C0; it only acts on the kinds 0xE, 0x10, 0x15, 0x16, 0x17.
  Kinds appear to arrive in increasing order in the sorted list (radix sort, 0x008596F0; the key order is inference).

### 2.2 Non-HDR frame (build first)

Superseded for the game: `fuel_ingame` now runs the HDR chain, see `LIGHTING.md`.

Original behaviour: the scene is drawn straight into the back buffer. At kind 0x17 the back buffer is copied into T03
(`StretchRect`, unconditionally), then item flags select effects that read T03 and draw into the back buffer again.
With no flag set, kind 0x17 does nothing else (0x008562C0, "kind 0x17, non HDR"). So the proposal is to skip the copy
at kind 0x17 unless an effect flag (0x80, 0x8000, 0x10, 0x800) is set. Sizes below are the Vita proposal of section 1.

Scene counts: **minimum 1**; shadows, cube faces and one screen copy add up to 1 + 1 + 6 + 1 = 9 (shadow atlas 1, cube
faces 6, one extra main segment 1); **worst case 21** per post-processing item (derivation in the notes after the table).

| # | Scene | Target (colour / depth) | Inputs sampled | Pass kind, shader id | Clear / load / store | Depth-stencil use | What is expensive, and how to avoid it |
|---|---|---|---|---|---|---|---|
| S0 | shadow atlas (optional) | T15 R32F 512x2048 / T16 S8D24 | none (geometry only) | override from descriptor +0x30 (kind 7 is the one value the code special-cases: material flag 0x1000 items are skipped; 0x00854FF0), mesh shader ids; depth compare greater-or-equal (flag bit 13, note "Packed render flags"); values of the pass kind are inference | colour: drawn clear to the far value (unknown, open question 6.5); depth: background value, no load; store colour; depth not stored | depth test and write | 1,024 tiles. Draw all 4 slices as 4 viewports inside this one scene, not 4 scenes. Switching to the shadow target in the middle of the item list would split the main scene: group these items first. The shadow map is read by the main scene (a later scene), which is the cheap direction (write, end, then sample). |
| S1..S6 | cube faces (optional) | T17 face k F16x4 128x128 / T18 S8D24 | none | descriptor kind (unknown), mesh shader ids; flag bit 14 "Cube-map" is a debug event only | clear: depth background, colour quad; store colour | depth test and write | 6 tiny scenes (16 tiles each) but each a scene. Skip faces that did not change; how often the engine renders them is unknown. |
| S7 | main scene, segment 1 | T01 display buffer (current of 2) U8x4 960x544 / T02 S8D24 | material textures (8 per pass), T04 and T05 from an earlier frame or earlier segment, shadow atlas, cube map, T12/T14 if used | per item kind (0 default, 3 lit, others); shader id = mesh vertex-format id | colour: first full-screen draw or nothing if overwritten (original clear 0xFF800000, note "Render targets"); depth: background 1.0; stencil: background 0; store colour (display); depth store only if a later segment follows (force store) | depth test and write; stencil for kind 0xE volumes (kind 0xE entry clears stencil only, 0x00877090; leaving runs the full-rectangle quad 0x00877150) | The stencil-only clear in the middle of the scene (`Clear` flag stencil) has no GXM counterpart: draw a quad with stencil replace 0, colour mask off, depth write off, inside the same scene; this stays in the tile and costs no scene split. Two-sided stencil exists (`sceGxmSetTwoSidedEnable`), so volumes need one draw. Never read the depth buffer back: nothing in the post chain does (the one depth-as-texture input, T14, is a colour target). |
| S8 | **split**: screen copy for kinds 0x10, 0x15, 0x16 (0 to 3 times) | end S7; copy display buffer to T04 | - | - | S7 must store colour (2,088,960 B) and force-store depth/stencil (2,088,960 B); next segment force-loads depth and re-draws the stored colour as a quad (2,088,960 + 2,088,960 B read) | - | This is the main tile-renderer hazard: **reading a target that was just written** (the screen copy is read by later materials). Per split the traffic is 2 * 2,088,960 (colour write + read-back) + 2 * 2,088,960 (depth/stencil write + read-back) = 8,355,840 bytes. Avoid: order items so that every consumer of the screen copy comes after the last producer, and make the copy once for 0x10, 0x15 and 0x16 together if no item between them changes the colour (the original copies at each kind change; whether the contents differ is not known). The copy itself is `sceGxmTransferCopy` or a textured quad; which is cheaper is not measured. Alternative: sample the display buffer memory directly as a texture in the following segment and write into a second buffer; needs a colour load and so is not recommended until the colour load behaviour is known. |
| S9 | main scene, later segments | T01 / T02 | as S7 | as S7 | as S8 resume | as S7 | - |
| S10 | kind 0x17 copy (only if an effect flag is set) | end main; copy display buffer to T03 | - | - | as S8 | - | Same cost as S8; skipped when no effect is active (proposal). In the original the copy has an "ok" flag +0x3C4F5; set to false when `StretchRect` fails, and the HDR chain refuses to run while it is false (0x008562C0). |
| S11 | work scene for flag 0x80 (fan effect, 0x00877A50) | T11 work A 480x272 U8x4 / none | T03 (item rectangle stretched over the target) | kind 0, shader id 0x10 (program 0), render flags 0x2C (no depth, no blend) | colour fully overwritten by one quad: no clear, no load; store | none (depth surface unbound in the original) | 135 tiles; small. Needs a render target object of 480x272. |
| S12 | resume main: draw 4 fans of the flag-0x80 effect | T01 / T02 (no depth needed in this draw: the original rebinds depth, test state unknown) | T11 work A | kind 0, shader id 0x10; 4 fans of 30 triangles, jittered radius, blend | colour: replay of the stored frame as quad, then fans (blend) | none proposed | The replay quad is a full-screen read of 2,088,960 B per resume; alternative: apply the fans in the work scene instead and composite once. |
| S13, S14 | same pair for flag 0x8000 (0x00878390) | work A, then main | T03, then work A | kind 0 / shader id 0x10; 1 fan of 10 triangles drawn 4 times | as S11 / S12 | none | as S11 / S12 |
| (in S14) | flag 0x10 (0x008778C0) | main | T03 bound as texture | kind 0, colour (0,0,0,0.1), 2 quads shifted by 1 pixel | - | none | no extra scene; reads T03, writes the display buffer, so there is no read/write hazard |
| S15..S19 | ghost / glow blur for flag 0x800 when +0x3CBD9 is set (non-HDR only, 0x008562C0) | work A (init + material quad), then work B, A, B, A (4 blur passes: 2 iterations of A to B, B to A) | T03, then the previous work target | kind 0 (program 0), render flags 0x24 / 0x34, blend flag from `0x00856160(0x2000)` | each pass overwrites its whole target | none | 5 scenes of 135 tiles each. Each scene reads the previous scene's target: a dependency chain. These are the offsets from tables at 0x00A2D368 / 0x00A2D370; the pass count is fixed by the code (2 iterations of 2). Merge the two shifted copies (alpha 0.5 and 0.33) of each pass into one scene as the original already does (3 quads per target). |
| S20 | resume main: final composite of work A over the item rectangle | T01 / T02 | work A | kind 0, blend alpha from the material (+0x18) | replay + one quad | none | last segment of the frame; later kinds, if any, draw here (the scene stays open until the next target switch). |

Notes on the counts.

- Main segments: S7 + (resumes after the copies at 0x10, 0x15, 0x16) + (resume after S12) + (resume after S14) +
  (resume S20) = 1 + 3 + 3 = 7 at the worst. Work scenes: S11, S13, S15..S19 = 1 + 1 + 5 = 7. Plus S0 and S1..S6:
  7 + 7 + 1 + 6 = **21**.
- Typical case, not measured: shadows and cube faces off or cached, one or two copies, no effect flag: 2 to 4 scenes.
  Which flags the game sets per frame is not known (the item flag meanings are an open question).
- The 0x17 sequence runs once per post-processing item that reaches kind 0x17 (the item index +0xD8 ranges over 0..5, so
  up to 6 per frame; inference), and the targets T11 are shared by all of them, so items are strictly sequential.

Non-HDR with MSAA (the original allows it, setting `VideoMultisample`): the back buffer is multisampled and the copy to
T03 resolves it. On GXM: render target with `SCE_GXM_MULTISAMPLE_4X`, colour surface with
`SCALE_MSAA_DOWNSCALE`, and the fragment programs of the main scene created for that mode; T03 and T04 stay single
sample. Memory in section 5.

### 2.3 HDR frame

Original behaviour (0x008562C0, note "Pass-kind transition"): the scene is drawn into T03 (inference from the kind 0x10 copy reading T03 in HDR mode and from
0x00842F20 / 0x00843010 selecting the default targets through +0x3CC14 / +0x3CC18), kinds 0x10, 0x15, 0x16 copy T03 to T04,
and kind 0x17 runs the chain below. The chain only runs if the flag +0x3C4F5 is set, and in HDR mode only the copy kinds
0x15 / 0x16 set it, so the chain depends on a screen copy having succeeded earlier (0x008562C0, "kind 0x17").
HDR and MSAA are exclusive in the original (0x00836600). Every chain quad draws with shader id 0x10, render flags 0x2C
(depth test off, depth write off, blend off, alpha test off, RGBA write; note "Packed render flags"), all samplers point
and clamp at the start, and with the depth surface unbound.

| # | Scene | Target (colour / depth) | Inputs sampled | Pass kind, shader id | Clear / load / store | Depth-stencil | What is expensive, and how to avoid it |
|---|---|---|---|---|---|---|---|
| H0 | shadow atlas (optional) | as S0 | - | as S0 | as S0 | as S0 | as S0 |
| H1..H6 | cube faces (optional) | as S1..S6 | - | as S1..S6 | as S1..S6 | as S1..S6 | as S1..S6 |
| H7 | main scene segment 1 | T03 F16x4 960x544 / T02 S8D24 (no MSAA) | as S7 | as S7 | colour: clear quad or overwrite; depth background; store colour (4,177,920 B) | as S7 | The scene target is F16: every store and every replay is 4,177,920 B instead of 2,088,960. Splits cost 2 * 4,177,920 + 2 * 2,088,960 = 12,533,760 B each. |
| H8 | **split** for kinds 0x10 / 0x15 / 0x16 (0 to 3 times) | copy T03 to T04 (F16x4) | - | - | as S8 | - | as S8, at F16 cost; the chain needs at least one (flag). |
| H9 | chain 1: item rectangle of T03 to T08 | T08 128x128 F16x4 / none | T03 (uv = item rectangle / W,H) | kind 0 (program 0), shader id 0x10 | full overwrite, no clear, store | none | 16 tiles. Cheap in fill (128 x 128 output); the cost is the scene. |
| H10 | chain 2: log-luminance, kind 0x2C `ph_lumlogavg` | T10[0] 128x128 R32F / none | T08 (sampler 0), T03 (sampler 1), constants from 0x006575F0 (four half-texel offsets) | kind 0x2C, shader id 0x10 | full overwrite; store | none | reads T03 a second time at full resolution |
| H11..H17 | chain 3..9: 7 down-samples, kind 0x2D `ph_lumavg` | T10[1..7]: 64, 32, 16, 8, 4, 2, 1 square R32F | T10[i] (point, no mip) | kind 0x2D, shader id 0x10 | full overwrite; store | none | 7 scenes of 1 to 4 tiles each: the fixed per-scene cost dominates. Reduce: see section 5. |
| H18 | chain 10: adaptation, kind 0x2E (or init 0x2B when item flag 0x10000 is set) | T09[item][next] 1x1 F32_R | T10[7] (sampler 0), T09[item][current] (sampler 1) | kind 0x2E / 0x2B, shader id 0x10 | full overwrite; store | none | The original reads and writes the same texture in this pass (0x008562C0 step 5); on GXM that needs two textures. See section 3. |
| H19 | chain 11: bloom init, kind 0x2F `ph_hdrbloominit` | T11[0] 128x128 U8x4 / none | T08, T09[item][next] (point) | kind 0x2F, shader id 0x10 | full overwrite | none | - |
| H20..H25 | chain 12..17: six blurs, kind 0x30 `ph_hdrbloom` | (1) T11[0] to T11[1], (2) T11[1] to T11[0], (3) T11[0] to T11[1], (4) T11[1] to T11[2], (5) T11[0] to T11[1], (6) T11[1] to T11[3] | the previous target (linear) | kind 0x30, shader id 0x10; taps h 15 (11 weights), v 11, diagonals (3,3), (6,6), (-3,3), (-6,6) | full overwrite each | none | 6 scenes of 16 tiles, each reading the target the scene before wrote: a strict dependency chain. Pass 1 on T11[0] and pass 2 on T11[1] means T11[0] is overwritten in pass 2; the composite reads T11[0], T11[2], T11[3] (section 1, 0x008562C0 step 8). |
| H26 | chain 18: composite, kind 0x2A `ph_tonemapping` | **T01 display buffer** (default target), or T06 when item flag 0x8000 is set / none (depth unbound at the composite? the original restores the depth surface and sets the viewport to the item rectangle; the quad uses flags 0x2C so it does not test) | T03 (sampler 0), T09[item][next] (point), T11[0], T11[2], T11[3] (samplers 2..4), noise texture (sampler 5, bitmap named by the string at 0x009D8CF4) | kind 0x2A, shader id 0x10 | full overwrite of the item rectangle; if the item rectangle is smaller than the screen the rest of the display buffer needs the previous colour (open question 6.8); store | none (S8D24 is not needed here) | Reads T03 at full resolution (F16, 4,177,920 B) plus three small textures. The one pass that touches the display buffer. Keep the scene open for later kinds (UI) and finish the frame in it. |
| H27 | optional: motion blur, kind 0x31 `ph_motionblur`, when item flag 0x8000 and the item is at least screen wide | T01 display buffer / none | T06 (the target the composite just wrote), eight-tap weights from 0x00657690 | kind 0x31 (49), shader id 0x10 | full overwrite | none | One more scene reading a full-size U8 target. Alternative (proposal): fold the motion blur into the composite shader, one scene less, at the price of a new combined shader. |

Scene counts for HDR, per post-processing item: chain 18 scenes (H9 to H26) plus 1 for the motion blur; main
scene segments 1 to 4. Minimum with the chain: 1 + 18 = **19**; with motion blur 20; worst case with shadows,
cube faces, 4 main segments and motion blur: 1 + 6 + 4 + 18 + 1 = **30**. This agrees with the "19 scenes" of
`VITA_PORT.md`, which counted the `StretchRect` as pass 1 and did not count the main scene. The chain count of 18 is the
code's 18 draws (1 + 1 + 7 + 1 + 1 + 6 + 1); consecutive draws differ in target, so no two can share a scene.

HDR item flags 0x80, 0x10 and 0x800 are not handled in the HDR branch (0x008562C0): the HDR path has none of the
non-HDR fan or glow scenes.

### 2.4 Things the tile-based design must handle, in one place

1. **Reading a target just written**: every post pass, the screen copies. Each is a scene boundary; traffic figures per
   split are in S8 / H8. Order items so the number of boundaries is small, and prefer tiny targets (128 x 128) for the
   chain.
2. **Switching targets mid-frame**: the original selects the target per item (descriptor +0xFBC, 0x00854FF0). GXM needs
   all items of one target to be recorded between one Begin and End. Whether the engine's sort key keeps items of the
   same descriptor together is unknown (open question 6.9); if it does not, the back end must bucket items by descriptor
   before recording, keeping the sorted order inside each bucket.
3. **Depth read-back**: nothing in the decompiled renderer reads the depth surface. The only depth-as-texture inputs are
   the colour targets T14 (R32F) and the shadow atlas T15 (R32F colour). Because a scene has one colour surface (2.1),
   writing a second value next to the main colour (the descriptor's second target, open question 6.1) needs either a
   second geometry pass into another scene or a packed encoding in one output.
4. **Copies** (`StretchRect` in 0x008562C0, `X2StretchToSlot`): either `sceGxmTransferCopy` (needs the source scene to have
   ended; format and alignment rules not read) or a textured quad scene.
5. **Same texture read and written**: the adapted luminance (H18), fixed by a double buffer; the work targets of the glow
   blur (S15 to S19) alternate between two targets already.
6. **Mid-scene clear of stencil** (kind 0xE): replace by a drawn quad (S7).
7. **Occlusion queries with a blocking wait** (note "Draw submission"): the result of a scene is available only after the
   scene has been executed, so a wait inside the draw list would force the GPU to flush; use the previous frame's result
   or drop (open question).
8. **Display buffer replays**: each resume of the display scene costs a full-screen read (2,088,960 B) unless the colour
   load behaviour is known to be free; this is the main reason to keep the number of splits low.

## 3. State that persists across frames

| State | Where | Persistence and Vita handling |
|---|---|---|
| Adapted luminance, one 1 x 1 R32F per item index 0..5 (T09) | +0x3CC1C + 4 * item +0xD8 (0x00837010, 0x008562C0) | Written every frame by kind 0x2E from its own previous value and the new average (0x2B writes the first value when item flag 0x10000 is set). **Double buffer** (proposal): for item k keep textures A_k and B_k; frame n reads A_k and writes B_k, frame n+1 swaps. The composite and the bloom init in the same frame read the one just written (the next), as the original does since it reads the single texture after the write. 2 * 6 * 4 = 48 bytes. The time step of the adaptation is not visible in 0x008562C0 (the shader constants come through the pixel-shader constant record), so where the delta time enters is not established. The first frame must run the init variant (0x2B); the 1x1 textures are not filled at creation in the original (only the measure textures are, with 1.0, and the bloom textures with (0,0,0,1)), so initialise them to a known value. |
| Post-effect index +0x3CBF8 | flips at each composite with item flag 0x8000 | 0 or 1; with one T06 (proposal) the index disappears. |
| Screen copies T04 / T05 | contents persist until the next copy | Consumers are material shaders (ps +0x1B0, +0x1B4, +0x1BC). T05 (shrunk copy) has no decompiled writer, so what keeps it up to date is unknown. A frame that samples T04 before its first copy reads last frame's content; the GXM back end must keep T04 alive across frames, not alias it with a temporary. |
| ok flags +0x3C4F0 (kind 0x10) and +0x3C4F5 (kinds 0x15, 0x16, and the non-HDR 0x17 copy) | renderer fields | Persist until the next copy; in HDR the +0x3C4F5 flag gates the whole chain (0x008562C0). |
| Current pass kind +0xE30 | renderer field | `0x008562C0` returns immediately if the new kind equals it, so the kind carries over frames. |
| Shadow atlas T15, cube map T17 | resources | Content persists until re-rendered; whether the engine renders them every frame is unknown. If it re-renders only part of the atlas, T15 must be loaded, not cleared. |
| Default target indices +0x3CC14, +0x3CC18; sampler caches +0x3CC68; render-flag cache +0xE36 | renderer fields | Caches; the back end owns its own equivalents. |
| Display buffers | 2 (proposal) | Swapped by the display queue each frame. `samples/gxm_smoke` uses 3 (`DISPLAY_BUFFERS`); a third buffer adds 2,088,960 B to 4.1. |

Device loss and reset (0x00858DE0) recreate all targets in the original; the Vita equivalent (application
suspend) was not examined.

## 4. Memory budget

Decided 2026-12-20 for the first build: non-HDR, native 960 x 544, shadow atlas 512 x 2048, no MSAA (reason: scene count and memory on a tile renderer; nothing here was measured). Section 5 step 1 (lower internal resolution) is therefore not used in the first build.

The figures **512 MB main memory** and **128 MB video memory (CDRAM)** come from outside the headers; the headers do not
state them. They are used as 536,870,912 and 134,217,728 bytes. The share of the 512 MB that an application may actually use
is not stated and was not checked; the numbers below are an upper bound for main memory.

### 4.1 Totals of the render targets (Vita proposal; all from the tables above)

| Group | Non-HDR (build first) | Formula | HDR | Formula |
|---|---|---|---|---|
| T01 display buffers | 4,177,920 | 2 * 960*544*4 | 4,177,920 | same |
| T02 depth-stencil | 2,088,960 | 960*544*4 | 2,088,960 | same |
| T03 main target | 2,088,960 | 960*544*4 | 4,177,920 | 960*544*8 |
| T04 screen copy | 2,088,960 | 960*544*4 | 4,177,920 | 960*544*8 |
| T05 shrunk copy | 522,240 | 480*272*4 | 261,120 | 240*136*8 |
| T06 post-effect target (T07 dropped) | 0 | not used | 2,088,960 | 960*544*4 |
| T08 128 x 128 F16 | 0 | - | 131,072 | 128*128*8 |
| T09 adapted luminance (double) | 0 | - | 48 | 2*6*4 |
| T10 measure chain | 0 | - | 87,380 | 21,845 * 4 |
| T11 bloom | 1,044,480 | 2 * 480*272*4 | 262,144 | 4 * 128*128*4 |
| **Subtotal: device-level targets** | **12,011,520** | | **17,453,444** | |
| T15 + T16 shadow atlas (512 x 2048, colour + depth) | 8,388,608 | 2 * 512*2048*4 | 8,388,608 | same |
| T17 + T18 cube map and its depth | 851,968 | 786,432 + 65,536 | 851,968 | same |
| **Total, without T12 to T14** | **21,252,096** (20.27 MiB) | 12,011,520 + 8,388,608 + 851,968 | **26,694,020** (25.46 MiB) | 17,453,444 + 8,388,608 + 851,968 |
| T12 + T13 + T14 (G-buffer, light buffer, Z buffer; use unknown) | 8,355,840 | 2,088,960 + 4,177,920 + 2,088,960 | 8,355,840 | same |
| **Total, with T12 to T14** | **29,607,936** (28.24 MiB) | | **35,049,860** (33.43 MiB) | |

For comparison, the original's own rules at 960 x 544 (the formulas are in the tables):

- Non-HDR, device-level targets (T01, T02, T03, T04, T05, T06, T07, T11 with all four bloom targets): 7 * 2,088,960 + 522,240 =
  15,144,960. Add the engine-side targets with the default shadow size: T15 + T16 = 2 * 16,777,216 = 33,554,432, T17 +
  T18 = 851,968 (the sum 34,406,400); total 49,551,360, and with T12 to T14 57,907,200.
- HDR: 17,453,420 + 34,406,400 = 51,859,820, and with T12 to T14 60,215,660.
- With option `-HS` the shadow pair alone is 2 * 67,108,864 = 134,217,728 bytes, exactly 128 MiB, so the original's
  high-quality shadow size does not fit CDRAM before anything else is allocated; the Vita build cannot use it.

### 4.2 What is left, and what is not counted

Video memory (CDRAM) if every target above sits in it (proposal; the memory type of colour and depth surfaces is outside
the headers):

| Variant | Targets | Left of 134,217,728 | Left (MiB) |
|---|---|---|---|
| Non-HDR, without T12 to T14 | 21,252,096 | 112,965,632 | 107.73 |
| Non-HDR, with T12 to T14 | 29,607,936 | 104,609,792 | 99.76 |
| HDR, without T12 to T14 | 26,694,020 | 107,523,708 | 102.54 |
| HDR, with T12 to T14 | 35,049,860 | 99,167,868 | 94.57 |

This remainder is what is left for textures and any GPU-resident vertex data if CDRAM is used for them. It is only an
upper bound, because the following are not in the sums:

- Render-target driver memory per `SceGxmRenderTarget` (one per distinct size, see 2.1): from `sceGxmGetRenderTargetMemSize`,
  not known without running; the render targets needed are 960x544, 512x2048, 480x272, 128x128, 128 edge cube faces,
  and 64x64 down to 1x1 for HDR.
- Allocator granularity and alignment (colour surface alignment 4, depth-stencil 16, texture 16, palette 64 from
  `gxm.h`; page and block sizes outside headers). The 1 x 1 and 2 x 2 targets round up to whatever the allocator gives.
- Shader programs (USSE memory, `SceGxmShaderPatcherParams`), uniform buffers and the GXM context buffers.

Main memory (512 MiB): the SDK header defaults for the GXM buffers are 16 MiB parameter buffer
(`SCE_GXM_DEFAULT_PARAMETER_BUFFER_SIZE`), 128 KiB VDM ring, 2 MiB vertex ring, 512 KiB fragment ring and 16 KiB
fragment USSE ring (`gxm.h`): 16,777,216 + 131,072 + 2,097,152 + 524,288 + 16,384 = 19,546,112. (Since Stage E9 the
backend uses a 12 MiB vertex ring, `FUELGX_VERTEX_RING_BYTES`, so add 10,485,760 to this sum and take it off the
upper bound below.) Which memory type they
come from is outside the headers (inference: main memory). The renderer's dynamic buffers in the original are 0xC0000
(786,432) for the batch and 0x50000 (327,680) for the quad pool plus an index buffer of 0x3000 indices (24,576 bytes
with 16-bit indices, the index size is an assumption) (note "Geometry"); with 3 frames in flight (proposal) that is
3 * (786,432 + 327,680) + 24,576 = 3,366,912. Subtracting both from 536,870,912 leaves 513,957,888 as an **upper bound**,
before the executable, engine heap, streaming world, audio, operating-system reservation and all CPU-side copies of data
are counted. None of those were measured.

### 4.3 What is not known

- The size of the game's textures and geometry (not measured; no asset was read for this document). Without it the
  numbers above cannot say whether the streaming world fits.
- Whether textures should stay in CDRAM or in main memory, and the Vita's texture formats for the game's mip chains
  (`VITA_PORT.md`, "Textures").
- How many items reach kind 0x17 per frame, which item flags are set per frame, how often the engine renders the shadow
  atlas and the cube map, and whether T12 to T14 are ever created (all engine side).
- The GXM driver memory per render target, the cost per scene, and whether F16x4 and F32_R colour surfaces render at a
  usable speed.
- The size of an MSAA depth surface (section 5 gives the two bounds that follow from the header's mode names).

## 5. Reduced configurations, in order of preference

First build (decided 2026-12-20): non-HDR (step 3), no MSAA (step 4), atlas 512 x 2048, native 960 x 544 (step 1 not applied). Later steps stay available if a run shows the budget is too tight.

All figures are bytes of target memory relative to the proposed totals of 4.1 (non-HDR 12,011,520 device-level;
HDR 17,453,444 device-level; the shadow and cube rows are unchanged unless stated). Every row is a proposal.

| Step | Change | Non-HDR saves | HDR saves | Formula and remarks |
|---|---|---|---|---|
| 1 | **Lower internal resolution**: internal 720 x 408 (aligned to 8: 720 % 8 = 0, 408 % 8 = 0), display stays 960 x 544, plus one upscale scene per frame | 2,252,160 (12,011,520 to 9,759,360) | 5,597,760 (17,453,444 to 11,855,684) | Non-HDR must add an internal colour target 720*408*4 = 1,175,040 (the scene no longer draws into the display buffer), depth 1,175,040, T03 1,175,040, T04 1,175,040, T05 360*204*4 = 293,760, T11 2 * 293,760 = 587,520. HDR: T03 720*408*8 = 2,350,080, T04 2,350,080, depth 1,175,040, T05 180*102*8 = 146,880, T06 1,175,040. At 480 x 272 (half): non-HDR 6,658,560 (saves 5,352,960), HDR 7,857,284 (saves 9,596,160). Display buffers (4,177,920) cannot shrink. |
| 2 | **Half-size bloom chain** | 783,360 | 360,448 | Non-HDR: work targets from 480 x 272 to 240 x 136: 2 * 480*272*4 - 2 * 240*136*4 = 1,044,480 - 261,120. HDR: bloom 128 to 64 (4 * 128*128*4 - 4 * 64*64*4 = 196,608), measure start 64 (21,845*4 - 5,461*4 = 65,536) and T08 to 64 x 64 (131,072 - 64*64*8 = 98,304), total 360,448. In HDR this also removes one down-sample scene (7 to 6). A 4x4 reduction per step (new shader, not in the original) would cut the 7 down-sample scenes to 4. |
| 3 | **No HDR** (drop T06, T08, T09, T10, T11 HDR set, F16 main and copy targets) | 5,441,924 saved by going from the HDR total 26,694,020 to the non-HDR total 21,252,096; also removes the 19 chain scenes, and re-enables MSAA, which the original forbids with HDR | - | The original's own fallback: `VideoHDRI = 0`, or no render-target format support (0x00836600). |
| 4 | **No MSAA** (the baseline already has none) | 0 against the baseline | 0 (HDR has none in the original) | MSAA is an add-on, not in the totals: with 4x and `SCALE_MSAA_DOWNSCALE` the colour stays at display size if the downscale is the store path, and the depth-stencil surface is assumed to be allocated at 4 times the samples: 1920*1088*4 = 8,355,840 instead of 2,088,960, so +6,266,880 (lower bound); if a separate multisampled colour surface is also needed, +8,355,840 more, so +14,622,720 (upper bound). 2x: depth 1920*544*4 = 4,177,920, +2,088,960. The assumption about the multisampled surface size is not in the header; check before use. Fragment programs of the main scene must be built for the MSAA mode. |
| 5 | Shadow atlas smaller | 6,291,456 | 6,291,456 | 256 x 1024: 2 * 256*1024*4 = 2,097,152 against 8,388,608. Back from the proposal to the original size (1024 x 4096) costs +25,165,824 (2 * 16,777,216 - 8,388,608), which the budget could absorb in the non-HDR case (21,252,096 + 25,165,824 = 46,417,920) but not at `-HS`. |
| 6 | Drop the shadow colour surface, use depth only | 4,194,304 | 4,194,304 | Requires sampling the depth-stencil surface as a texture (`SCE_GXM_TEXTURE_FORMAT_X8U24_SD` / `U24X8_DS` exist in the header); whether that works on a surface was not checked. |
| 7 | Alias T04 with T03 in non-HDR | 2,088,960 | - | Only if no item reads T04 after kind 0x17 in the same frame; the ordering is unknown (open question 6.10). |

## 6. Open questions

From reading the original program and from this work.

1. **Second colour target in the per-draw path**. The code binds descriptor +0x20 as render target 1
   (0x00854FF0, via 0x00842FA0 with face -1), and capability +0x3CBE6 (`NumSimultaneousRTs > 1`) is probed at start
   (0x00836600), so the engine can use it. Nothing decompiled sets a descriptor with +0x20, and the post chain binds
   target 0 only (0x00843010, 0x00842F20 unbind target 1). Inference only: the G-buffer (T12, A8R8G8B8) with the Z buffer
   (T14, R32F) would be a natural pair. If any descriptor uses it, that pass has no one-scene form in GXM (2.1) and becomes
   two scenes drawing the geometry twice, or a packed single output. **This blocked the decision on T12 to T14; decided 2026-12-20: option (a), the deferred path is dropped for now (reason: one colour surface per scene, no sign the game reaches it), so T12 to T14 are not created in the first build and the translator keeps flagging the 652 requests.** The shader side is the same question: 652 of the 2,184 pixel requests write COLOR0 and COLOR1 (`SHADERS.md` section 2, `STATE_MAPPING.md` 9), and nothing in the decompiled code shows that those programs or the targets T12 to T14 are ever used. One decision covers both: (a) the deferred path is not used (no T12 to T14, the 652 requests are dropped), (b) two scenes / two single-output programs draw the geometry twice, or (c) one packed output.
2. **Which named input is the shadow map, depth copy, cube map**. Partly answered here from the code:
   the named input at ps +0x1D0 is the texture of the handle at renderer +0x108C, which is the field the getter
   0x00837FE0 fills with `gZBufferBitmap` (T14, R32F, W x H), so +0x1D0 is the depth copy (the offsets match in both
   functions; "depth copy" is the name's meaning, inference). ps +0x1D4 is the handle at +0x107C, which is
   `gGBufferBitmap` (T12). The shadow atlas (+0x1000), cube bitmap (+0x1024) and light buffer (+0x1084) are not referenced
   by any named input in 0x00855300; they sit behind materials (the getters store the bitmap handle in a material at +0x9C of
   `GetShadowSliceMaterial`, `gCubeMapMaterial`, `gLightBufferMaterial`), so they reach the shaders as ordinary material
   textures (8 samplers). The remaining named inputs (+0x1C0, +0x1C8, +0x1CC, +0x1E4, +0x1E8[3], +0x1F4[3], +0x1B8) come
   from fields +0x3C5D4..+0x3C5F8 set by engine code; which of them is the shadow atlas or cube map is not established.
   Also: 8 material samplers + 11 single named inputs (including +0x1C4) + 2 lists of 3 = 25 sampler entries in the record
   (`kTextureInputCount`), more than `SCE_GXM_MAX_TEXTURE_UNITS` (16); a given pixel shader uses only some. Checked against the
   shader library: the survey finds at most 8 samplers in any translated request (`SHADERS.md` section 3).
3. **Are T12 to T14 ever created** (the callers of vftables 54, 56, 58 are engine code). Without an answer the build-first
   variant excludes them (4.1).
4. **Colour load/store behaviour of a GXM scene** is not stated in `gxm.h` (only depth-stencil force load/store). This
   decides whether splits cost one or two full-screen colour passes (2.2 S8, 2.4 item 8).
5. **Shadow pass**: clear values, pass kind of the descriptor override (+0x30; 7 is special-cased), whether the atlas is
   updated every frame, the slice count (4 is inference), and the precision needed (R32F in the original).
6. How many post-processing items per frame reach kind 0x17 (index +0xD8 is 0 to 5), which item flags occur per frame
   (the meanings of +0xD8, +0x100..+0x110, 0x10000, 0x8000, 0x800, 0x80, 0x10 are an open question), and
   whether the draw-list order is ascending in kind so that the kinds 0x10, 0x15, 0x16 and 0x17 arrive once each.
7. Whether undecompiled engine code uses the second post-effect target +0x3CC00 or reads the first one across frames (the
   decompiled code only reads the one just written, 0x00878280); this decides whether T07 can be dropped.
8. For a post-processing item that does not cover the screen, what must the rest of the display buffer contain
   (original: it is already there because the composite draws over the back buffer). Needs the colour-load answer (4).
9. Whether the draw-list sort key keeps items of one render-target descriptor together; if not, a bucket step is needed
   (2.4 item 2).
10. Whether any material samples T04 or T05 after kind 0x17 in a frame (decides the alias in step 7 of section 5), and who
    writes T05 (no decompiled writer).
11. Technique lookup for the post quads: pass kind 0 becomes kind 3 when the light count +0xFD0 is non-zero
    (0x00854FF0); the quads are drawn with `programId` 0 in several places, so if lights are still set the quad would
    pick the lit technique. Not established whether the light count is cleared before kind 0x17 (inference: it is).
12. Occlusion queries with a blocking wait (note "Draw submission") do not fit a scene-based submission; use of the
    result (visibility scaling) was not traced.
13. The fragment-program count: target formats (U8x4, F16x4, F32), MSAA mode and blend (four combinations) all multiply,
    see `SHADER_LIBRARY.md`; not counted here.
14. Sampling `SCE_GXM_COLOR_FORMAT_F32_R` and F16x4 render targets as textures, and their render speed, are untested
    (`VITA_PORT.md`).
15. Channel order of the 8-bit targets other than the display buffers (ARGB as in `formats.h`, or ABGR everywhere so that a copy
    from the display buffer is a plain copy); also whether `sceGxmTransferCopy` converts between the two.

## 7. What was not checked

- Nothing was run, linked or measured; no GXM call was made.
- The decompiled code was read for the targets, the creation rules and the 0x008562C0 flow only; the engine-side
  callers that choose targets per frame are not decompiled, so the shadow, cube map and deferred rows are the least certain.
- The effect functions 0x00877A50, 0x00878390, 0x008778C0 and 0x00878280 were read only for the targets and textures they
  bind, not for their full state.
- The GXM semantics (scene load and store, multisampled surface sizes, depth-as-texture, `sceGxmTransferCopy` rules,
  render-target driver memory, maximum scenes per target) come from names in `gxm.h`; no SDK documentation beyond the
  header comments was read, and the 4096 texture limit of `VITA_PORT.md` was not found in the header text.
