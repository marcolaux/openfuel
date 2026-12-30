# State mapping: Direct3D 9 renderer to GXM

Companion of `include/fuelgx/layout.h` and `include/fuelgx/formats.h`; the tables below are the
same data in readable form. Nothing here has been linked or run on a Vita or on the PC; every
statement about GXM comes from the SDK header `psp2/gxm.h`, which says nothing about run-time behaviour.

Sources: **[N]** = `fuel-tools/docs/RENDERER_NOTES.md` (section named), **[D addr]** = decompiled
function in `FUELDecompilation/LIBPC_TNL`, **[SDK]** = `vitasdk/arm-vita-eabi/include/psp2/gxm.h`,
**[S]** = shader sources in `fuel-game/shaders` (read only, nothing copied). **inference** = a judgement
not read from one of those.

## 1. Vertex uniform block `float4 c[256]`

`256` is the vs_3_0 register file and the bound used below; the game's sources (and so the translated programs, `SHADERS.md`) declare `c[253]`, which covers the highest register end of 251.

Registers are fixed per slot [N "Vertex-shader constants and the state slots"; start[] 0x00A44C78, count[]
0x00A44D08, filled by 0x00826700]. Counts in vec4; the data of a slot is the object at `+0x10`.
Highest register end is 125 + 126 = 251 (slot 19), checked by `static_assert` in `layout.h`.
Cross-check with [S] `VS_Const.h`: `C_VP_CONTEXT` = 1 (5 regs), the scattering block follows at 6 (11),
ground at 17 (3), view/matpos at 20 (5), projection at 25 (4), world at 29 (5), shadow map at 34: all agree with the table.

| Slot | Class | First | Count | Slot | Class | First | Count |
|---|---|---|---|---|---|---|---|
| 0 | ViewportConstant_Z | 1 | 5 | 18 | RotShapeConstant_Z | 125 | 3 |
| 1 | ClearConstant_Z | - | 0 | 19 | BlendMatPacket_Z (skinning) | 125 | 126 |
| 2 | MatPosConstant_Z | 20 | 5 | 20 | shared default object | 125 | 28 |
| 3 | MatConstant_Z | 25 | 4 | 21 | VizQueryConstant_Z | 122 | 2 |
| 4 | ScatterConstant_Z | 6 | 11 | 22 | ClipPlaneConstant_Z | - | 0 |
| 5 | ShadowMapConstant_Z | 34 | 6 | 23 | OmniConstant_Z | 72 | 12 |
| 6 | ShadowMatricesConstant_Z | 40 | 16 | 24 | OmniConstant_Z | 84 | 12 |
| 7 | DefaultConstant_Z | 108 | 6 | 25 | OmniConstant_Z | 96 | 12 |
| 8 | GroundConstant_Z | 17 | 3 | 26 | WaterHeightMapConstant_Z | - | 0 |
| 9 | UserConstant_Z | 114 | 8 | 27 | VolumeConstant_Z | 122 | 3 |
| 10 | WaterConstant_Z | 122 | 8 | 28 | MorphConstant_Z | 122 | 1 |
| 11 | DeferredOmniConstant_Z | - | 0 | 29 | FlareConstant_Z | 125 | 1 |
| 12 | MatPosConstant_Z | 29 | 5 | 30 | unknown (pool of slot 3) | - | 0 |
| 13 | MtlConstant_Z | 56 | 7 | 31 | RenderTargetConstant_Z | - | 0 |
| 14 | LightConstant_Z | 63 | 7 | 32 | ThreadViewportConstant_Z | - | 0 |
| 15 | FogConstant_Z | 70 | 2 | 33-35 | unknown, no pool | - | 0 |
| 16 | TargetMorphConstant_Z | 125 | 9 | | | | |
| 17 | ParticleConstant_Z | 125 | 5 | | | | |

Overlaps (`SlotsOverlap` in `layout.h`): registers 122.. are shared by slots 10, 21, 27, 28 (and slot 10 reaches
130, into the 125.. group); registers 125.. by slots 16-20 and 29. [N] says these are not used together in one
draw; that is **inference**. Without slot 19 and the default-object slot 20, the highest register end is 134 (slot 16).

The slot virtuals also do device work (viewport set, stream bindings 1-4, clear, two clip planes); see section 12.
Default contents before game code writes a slot (slots 7, 13, 14, 15) are in [N "What the engine-side helpers add"]
and are not repeated in the header: the back end has to initialise the buffer with them.

## 2. Fragment-side uniforms (pixel-shader record +0x200..+0x290)

Source [N "Pixel-shader constants (0x00825960)"]. Each field holds the register of one constant, negative = unused.
Field names in `kFragmentFields` and the "source" column are condensed from [N] and the names are **inference**.
`slot` is the state slot (the notes' `slot[x]` offset is 4 + 4 x slot index). Total: 35 fields, **99 vec4**
(1,584 bytes) if every field is packed densely in table order (`FragmentUniformVec4Total()`; the dense packing is **inference**).

| Field | vec4 | Source | When |
|---|---|---|---|
| +0x200, 204, 208, 20C | 1 each | slot 11 +0x10/20/30/40 | bit 11 or changed |
| +0x210 | 4 | slot 11 +0x50 | same |
| +0x214 | 3 | slot 12 +0x10 | bit 12 or changed |
| +0x218 | 3 | slot 2 +0x10 | bit 2 or changed |
| +0x21C | 4 | slot 3 +0x10 (matrix) | bit 3 or changed |
| +0x220 | 4 | inverse of that matrix (replace `D3DXMatrixInverse`) | same |
| +0x224 | 5 | slot 13 +0x30..+0x7C, el. 3 from slot 14, el. 7 = product | always |
| +0x228 | 3 | slot 14 | bit 14 or changed |
| +0x22C | 1 | slot 0 {+0x30,+0x34,+0x38}, w=1 | bit 0 or changed |
| +0x230, 234, 238, 280 | 1 each | slot 14 +0x50/+0x60/+0x70/+0x10 | bit 14 or changed |
| +0x23C | 1 | slot 14 {+0x40..} x slot 4 +0x18 | bit 14 or changed |
| +0x240[3] | 4 per light | slots 23-25, list ends at -2 | bit 23 or changed |
| +0x24C | 1 | slot 13 sums | always |
| +0x250 | 1 | globals 0x00A7D368 / 0x00A7D364 | changed only |
| +0x254 | 17 | slot 6 +0x10 | bit 5 or changed |
| +0x258 | 1 | constant {17.5, 77.5, 315, 1600} | bit 5 or changed |
| +0x25C, 284, 288 | 1 each | renderer +0x3C61C + 0x588 / 0x598 / 0x5A8 | changed only |
| +0x260 | 4 | slot 10 +0x50 | changed only |
| +0x264 | 16 | renderer +0x3C61C + 0x488 | always |
| +0x268, 274, 270, 26C, 278 | 1 each | slot 32 +0x10/20/30/40/50 | changed only |
| +0x27C | 1 | {slot 32 +0x60, 0, 0, 0} | changed only |
| +0x28C | 1 | slot 0 screen scale | bit 0 or changed |
| +0x290 | 1 | slot 0, only if +0x28C unused | same |

Plus one vec4 for the alpha test (section 8), which is not in the original record.

## 3. Texture inputs of a pixel shader

Source [N "Pass binding (0x00855300)"] steps 4-6 and the field comments of `D3DTnL_Renderer_T1.cpp`; sampler names
from [S] `hlsl_const.h` where the register is declared (s0 `sDiffuse`, s1 `sRadiosityMap`, s2 `sEnvmap`); the other
sampler names are **inference** (matched by the decompiled field comments, not established).

| Entry | Record field | Texture source | Filter / mip / address set |
|---|---|---|---|
| Material 0-7 | `ps+0x184+4i`, texture index `ps+0x164+4i` | material handle +0x9C | by quality +0x10F4 (min linear, linear, aniso; mag linear; mip point, linear, linear), all point if material texture 0 lacks flag 4; address from flags +0x48; set on every bind |
| ScreenCopy | +0x1B0 | +0x3CC04 | none |
| ShrunkScreenCopy | +0x1B4 | +0x3CC08 | none |
| ShadowLike | +0x1B8 | +0x3C5DC if byte +0x3C5C4 bit 8, else +0x3C5D8 | U/V clamp |
| ScreenCopyPoint | +0x1BC | +0x3CC04 | point, U/V mirror |
| BitmapPoint | +0x1C0 | bitmap +0x3C5E0 | point, mip none |
| Material0Linear | +0x1C4 | first material texture again | mip point, linear (rebind if `ps+0x1C4 >= 0`) |
| LinearClamp | +0x1C8 | +0x3C5E4 | linear, mip none, clamp |
| Plain1CC | +0x1CC | +0x3C5D4 (if set) | none |
| HandleA | +0x1D0 | handle +0x108C | point |
| HandleB | +0x1D4 | handle +0x107C | point, mip none, clamp |
| PointClamp1E4 | +0x1E4 | +0x3C5E8 | point, mip none, clamp |
| ListA[3] | +0x1E8, -2 ends | +0x3C5F8[i] | linear, mip none, clamp, always set |
| ListB[3] | +0x1F4, -2 ends | +0x3C5EC[i] | mip point, mag linear, min by quality, wrap |

Count: 8 material + 12 named inputs (10 single fields + 2 lists of 3) = 20 inputs; as sampler entries 8 + 10 + 1 (+0x1C4) + 6 = **25**
(`kTextureInputCount`). Unit assignment: see section 11(a).

### Sampler state on GXM

State lives on the `SceGxmTexture` (`sceGxmTextureSet{Min,Mag,Mip}Filter`, `SetU/VAddrMode`, `SetLodBias`), not on a sampler [SDK, N].

| D3D9 | GXM | Note |
|---|---|---|
| POINT / LINEAR | `SCE_GXM_TEXTURE_FILTER_POINT` 0 / `_LINEAR` 1 | [SDK] |
| ANISOTROPIC (min, quality 2) | linear | no anisotropy setter in `gxm.h` |
| mip point / linear | mip filter ENABLED 0x200; none = DISABLED 0 | `SceGxmTextureMipFilter` has only two values; point-vs-linear mip not expressible there (`MIPMAP_POINT` / `MIPMAP_LINEAR` exist in `SceGxmTextureFilter`; use unverified, inference) |
| WRAP / CLAMP / MIRROR | REPEAT 0 / CLAMP 2 / MIRROR 1 | [SDK] |
| BORDER (flags 0x400 / 0x800, wins over clamp) | `CLAMP_FULL_BORDER` 5 | colour is 0 in D3D (no BORDERCOLOR call [D]); GXM border colour semantics not in header: inference |
| mip LOD bias | `sceGxmTextureSetLodBias(unsigned)` | D3D bias is a float, GXM takes six bits: 31 + 8 * bias (`LodBiasToGxm`); not in the header, console check pending |

## 4. Texture formats

Source [N "Textures (0x0084CBD0)"] for engine code and D3D format. GXM names read from the most significant
component, like the legacy colour-format names (`A8R8G8B8 = U8U8U8U8_ARGB`) [SDK].

| Code | D3D format | GXM texture format | Value | Basis |
|---|---|---|---|---|
| 7 | A1R5G5B5 | `U1U5U5U5_ARGB` | 0x04001000 | legacy name in [SDK] |
| 8 | R5G6B5 | `U5U6U5_RGB` | 0x05001000 | same |
| 10 | A4R4G4B4 | `U4U4U4U4_ARGB` | 0x02001000 | same |
| 12 | A8R8G8B8 | `U8U8U8U8_ARGB` | 0x0C001000 | same |
| 13 | X8R8G8B8 | `X8U8U8U8_1RGB` | 0x0C005000 | **inference** (source is 24-bit, expanded on upload; 24-bit `U8U8U8_RGB` also exists) |
| 14 | DXT1 | `UBC1_ABGR` | 0x85000000 | [SDK] comment "DXT1" |
| 15 | DXT3 | `UBC2_ABGR` | 0x86000000 | [SDK] "DXT2/DXT3" |
| 16, 17 | DXT5 | `UBC3_ABGR` | 0x87000000 | [SDK] "DXT4/DXT5" |
| 20 | R32F | `F32_111R` | 0x12002000 | **inference** (D3D samples (r,1,1,1)) |
| 23 | A16B16G16R16F | `F16F16F16F16_ABGR` | 0x1B000000 | name match |
| 24 | A32B32G32R32F | none | - | no 4 x F32 texture format in [SDK] (largest `F32F32`) |
| 26 | L8 | `U8_1RRR` | 0x00005000 | **inference** (D3D samples (l,l,l,1)) |
| 30 | whole DDS file | depends on header | - | `D3DXCreateTextureFromFileInMemory`; read the DDS header, then use a row above |

Cube maps: `sceGxmTextureInitCube`. Cube uploads in the original assume block-compressed data [N].

### Render-target and depth formats (`kRenderTargetFormats`, `kDepthFormats`)

| Use | D3D | GXM colour format | Basis |
|---|---|---|---|
| back buffer = display buffers | A8R8G8B8 | `U8U8U8U8_ABGR` 0x00000000 (texture `U8U8U8U8_ABGR` 0x0C000000) | [N]; the only display pixel format in [SDK] `psp2common/display.h` is A8B8G8R8, so ARGB would swap red and blue on screen; same as `RENDER_GRAPH.md` T01 and `samples/gxm_smoke` |
| main / copies / shrunk copy (non-HDR), bloom | A8R8G8B8 | `U8U8U8U8_ARGB` 0x00100000 | [N], [SDK]; the channel order of non-display targets is a choice (**inference**): using ABGR for all of them would make a copy from the display buffer a plain copy. Open (`RENDER_GRAPH.md` 6.15) |
| post-effect pair | X8R8G8B8 | `U8U8U8U8_ARGB` | **inference**: no X8 colour format in [SDK] |
| main / copies / adapted luminance (HDR) | A16B16G16R16F | `F16F16F16F16_ABGR` 0x01000000 | [N], [SDK]; render speed not tested |
| luminance 1x1 and measure chain (HDR) | R32F | `F32_R` 0x10800000 | **inference** |
| capability probe only | G16R16F | `F16F16_GR` exists in [SDK] | not used as a target by the code read |

| Depth | D3D | GXM | Basis |
|---|---|---|---|
| default, preferred | D24S8 | `S8D24` 0x01266000 | [N], [SDK] |
| fallback | D16 | `D16` 0x02444000 | [N], [SDK] |
| render-target bitmaps (0x0084D2D0) | D24X8 | `S8D24` | **inference**: no 24-bit depth-only format in [SDK] |

## 5. Blend modes (0x00856160) and colour mask

Priority as in the function: flag 0x1000, then 0x4000, then 0x2000, else default [D 0x00856160]. Alpha repeats colour:
`D3DRS_SEPARATEALPHABLENDENABLE` / `SRCBLENDALPHA` are not set anywhere in the decompiled renderer (grep).

| Material flag | D3D | GXM function | src | dst |
|---|---|---|---|---|
| none | ADD, SRCALPHA, INVSRCALPHA | `ADD` 1 | `SRC_ALPHA` 4 | `ONE_MINUS_SRC_ALPHA` 5 |
| 0x1000 | ADD, SRCALPHA, ONE | `ADD` | `SRC_ALPHA` | `ONE` 1 |
| 0x4000 | ADD, DESTALPHA, ONE | `ADD` | `DST_ALPHA` 8 | `ONE` |
| 0x2000 | REVSUBTRACT, SRCALPHA, ONE | `REVERSE_SUBTRACT` 3 | `SRC_ALPHA` | `ONE` |

Blend on/off is packed bit 4. Passes after the first force blending on with the 0x1000 mode [N]. Colour mask bits 2 (RGB) and
3 (alpha) map to `COLOR_MASK_R|G|B` (2, 4, 8) and `_A` (1) and live in `SceGxmBlendInfo.colorMask`, so they are part of the fragment program.
Blending off with a mask: use a blend info with `BLEND_FUNC_NONE` (**inference** that this keeps the mask). Variants per fragment shader:
4 modes + off = 5, times 4 mask values = 20 worst case (`kFragmentVariantsPerShader`); [N] counts "up to four" (blend modes only).
Which masks the game uses is not known.

## 6. Packed render flags (0x00858810, 16 bit, default 0x8F)

| Bit | Mask | D3D | GXM |
|---|---|---|---|
| 0 | 0x0001 | ZENABLE | depth func (off = `DEPTH_FUNC_ALWAYS`) |
| 1 | 0x0002 | ZWRITEENABLE | `DEPTH_WRITE_ENABLED` / `_DISABLED`; ANDed with bit 0 (**inference**: D3D9 does not write depth when ZENABLE is off) |
| 2, 3 | 0x0004, 0x0008 | COLORWRITEENABLE | `SceGxmBlendInfo.colorMask` |
| 4 | 0x0010 | ALPHABLENDENABLE | blend info or none |
| 5 | 0x0020 | ALPHATESTENABLE (inverted: on when clear) | uniform `enable` |
| 6 | 0x0040 | ALPHAREF 0x80 else 0 (`(flags & 0x40) * 2`) | uniform `refByte` |
| 7 / 8 | 0x0080 / 0x0100 | CULLMODE CCW / CW / none (7 wins) | `CULL_CCW` 2 / `CULL_CW` 1 / `CULL_NONE` 0, swapped if the projection is y-flipped (section 11(e)) |
| 11 | 0x0800 | STENCILENABLE; clearing also clears two-sided | stencil on |
| 13 | 0x2000 | ZFUNC GREATEREQUAL else LESSEQUAL | `DEPTH_FUNC_GREATER_EQUAL` 0x01800000 / `LESS_EQUAL` 0x00C00000 |
| 14 | 0x4000 | profiler marker only | none |

Source [N "Packed render flags"], [D 0x00858810]. Other depth functions set by pass kinds: LESS (0x00877090, entering kind 0xE) and LESSEQUAL (0x00877150).

## 7. Alpha test

D3D alpha test is not GXM state. The renderer sets `ALPHAFUNC = GREATER` once (0x00838160), then only ALPHATESTENABLE
and ALPHAREF (0 or 0x80) per draw [D 0x00858810]. `AlphaTestUniform` (one float4) carries `refByte`, `func` (D3D9 `D3DCMP_*`
number, always GREATER = 5 here) and `enable`. The fragment program does `if (enable != 0 && !(floor(a * 255 + 0.5) > refByte)) discard;`
(the 8-bit compare is **inference**). A fragment program that writes alpha with `discard` also changes early-Z behaviour on tile hardware; not examined.

## 8. Stencil

D3D9 `D3DSTENCILOP_INCR` and `DECR` (values 7, 8) wrap; the saturating forms are `INCRSAT` / `DECRSAT` (4, 5) (D3D9 headers, not in this repo).
The renderer only uses INCR and DECR, so GXM needs `INCR_WRAP` / `DECR_WRAP` (6, 7), not `INCR` / `DECR`. The two-sided states D3D calls
CW (base `STENCIL*`) and CCW (`CCW_STENCIL*`) map to GXM front and back; which GXM side corresponds to which winding is **not stated in the header**.

| State | Value | Source |
|---|---|---|
| Default: ref 1, masks 0xFFFFFFFF (GXM: 8 bit, 0xFF), fail KEEP | | [N default state], [D 0x00838160] |
| Default z-fail / pass | byte +0x3CBE4 set: DECR / KEEP; clear: KEEP / INCR | same |
| Default function | ALWAYS | **inference** (D3D9 default; not stated) |
| Default CCW set (two-sided) | mirror image, compare ALWAYS | [N]; the operation pairing is **inference** |
| Enter kind 0xE (0x00877090) | clear stencil to 0; func ALWAYS; z-fail/pass as default; two-sided = byte +0x3CBDB; Z func LESS | [N "Pass-kind transition"] |
| Leave kind 0xE (0x00877150) | two-sided off; func LESSEQUAL; pass KEEP; Z func LESSEQUAL; depth bias and slope bias 0 | same |

Shadow volumes on hardware without two-sided stencil are drawn twice with swapped operations [N]; GXM has two-sided state (`sceGxmSetTwoSidedEnable`,
`sceGxmSetBackStencilFunc`), so one pass is enough (VITA_PORT.md).

## 9. Render-target descriptors

Sizes and formats are in [N "Render targets (0x00837010)"] and are not repeated here (see `kRenderTargetFormats`). Each distinct target is a separate
GXM scene (VITA_PORT.md). A second colour target bound by 0x00854FF0 is not supported by the header (no MRT option); not known whether any descriptor uses it. The shader side of the same question is the 652 pixel requests that write COLOR0 and COLOR1 (`SHADERS.md` section 2): one decision (do not use the deferred path, draw twice, or pack into one output), named in `RENDER_GRAPH.md` 6.1 as well. Decided 2026-12-20: the deferred path is dropped for now (reason: one colour surface per scene, no sign the game reaches it); the translator keeps flagging the 652 requests so it can come back.

## 10. States the renderer sets that GXM has no state for

Only states that appear in the decompiled renderer (grep over `LIBPC_TNL/*.cpp`):

| D3D9 state | Set by the renderer? | GXM |
|---|---|---|
| ALPHATESTENABLE / ALPHAREF / ALPHAFUNC | yes | `discard` (section 7) |
| CLIPPLANEENABLE (bit 0 and bit 1) and user clip planes | yes, `ClipPlaneConstant_Z` sets two planes (+0x50, +0x60) transformed by the inverse of the matrix at +0x10 | no user clip plane state in `gxm.h` (only `sceGxmSetRegionClip`, a rectangle); do the plane test in the shader |
| FOGVERTEXMODE | set to NONE only | nothing; fog is in the shaders (slot 15, c70..c71) |
| point sprites | no | not needed |
| sRGB write / sRGB sampling | no (`SRGBWRITEENABLE`, `SRGBTEXTURE` not found) | `sceGxmTextureSetGammaMode` exists, not needed |
| FILLMODE 2 / 3 | yes, debug switch (0x00A7D340 & 2) in the frame start | `sceGxmSetFrontPolygonMode(LINE)` |
| DEPTHBIAS / SLOPESCALEDEPTHBIAS | only reset to 0 | `sceGxmSetFrontDepthBias` if needed |
| MULTISAMPLEANTIALIAS TRUE | at start-up | the back buffer is not multisampled (**inference**) |
| NORMALIZENORMALS, LIGHTING, DITHER, SHADEMODE, material sources, AMBIENT, COLORVERTEX, texture-stage states | start-up only; the shader path ignores them | nothing |

## 11. Limits that do not fit

### (a) 8 + 12 = 20 texture inputs against 16 texture units

- GXM: `SCE_GXM_MAX_TEXTURE_UNITS` = **16** [SDK]. Original: 8 material + 12 named inputs = 20 inputs, **25** sampler entries (lists of 3, and +0x1C4 rebinding material texture 0 with other sampler state), against 16.
- All 25 can never be bound at once: a program compiled for `ps_3_0` has 16 sampler registers (D3D9 shader model 3), and the record stores one sampler number per used input.
  A scan of [S] gives an upper bound per source file: `pixel.phl` declares 15 sampler identifiers (14 globals plus the `sProjMap` function parameter), `scat_mesh.phl` 10, `water.phl` 8, `ground.phl` 7, `refractive.phl` 7, `ground_water.phl` 6; all others use at most 5 (counts include `sShadowMap`, which every `.phl` pulls in through `hlsl_shadow.h`). So no source needs more than 15, and defines only reduce that.
  The notes do not say which named inputs are bound together; the record fields would answer it per program and were not enumerated (the 17,093 technique records were not walked).
- The per-file counts above are upper bounds over every program of a file; the survey of the translated programs (`SHADERS.md` section 3) finds **at most 8 samplers in any one request**, so 16 units are enough in practice.
- Proposal (same as `layout.h`, "Unit assignment"): bind by sampler **name** through the translator's manifest and read the real unit from the compiled program with `sceGxmProgramFindParameterByName` and `sceGxmProgramParameterGetResourceIndex` (the smoke test does this). Do not reuse the sampler number stored in the original record as the GXM unit: it is the D3DX register of the original program, while the translator emits its own `TEXUNITn` (explicit `sN` kept, the rest lowest free in declaration order); the two agree only if D3DX numbered the same way (not verified). `kTextureInputs` gives the state to set per entry. A second `SceGxmTexture` is needed for the +0x1C4 entry (same data, other filter), plus one per ListA/ListB state variant, because GXM state sits on the texture. Names are known for s0-s2 only, so the map from input kind to sampler name is open.
  If a program ever needs more than 16 (not found), the first candidates to merge are the screen-copy / shrunk-copy pair (+0x1B0, +0x1B4).

### (b) Default uniform buffer against skinning and 256 vec4 per draw

- The header contains **no byte limit for the default uniform buffer**: `SceGxmContextParams` has no uniform parameter; it has only the ring buffers (defaults in `formats.h`: parameter buffer 16 MiB, VDM ring 128 KiB, vertex ring 2 MiB, fragment ring 512 KiB, fragment USSE ring 16 KiB). The only size query is `sceGxmProgramGetDefaultUniformBufferSize(program)`. Which ring the default uniform buffers are cut from is not stated in the header. In Vita3K they come from the vertex and fragment ring buffers, and overrunning the vertex ring corrupts earlier draws without an error (observed in Stage E9; not checked on hardware).
- `float4 c[256]` = 256 x 16 = **4,096 bytes** per draw (the translated programs declare `c[253]` = 4,048 bytes). Skinning (slot 19) = 126 x 16 = **2,016 bytes**. Fragment block, dense = 99 vec4 = **1,584 bytes**. At a 2 MiB vertex ring, full-size vertex blocks give 2,097,152 / 4,096 = 512 draws before the ring wraps, shared by all frames in flight. Stage E9 bisect in Vita3K: 439 draws per frame rendered correctly, 536 did not. The backend therefore uses a 12 MiB vertex ring (`FUELGX_VERTEX_RING_BYTES`).
- Because slots 16-20 and 29 all start at register 125, a draw never needs both c0..c124 data and a second large block; without slot 19 the highest register end is 134 (slot 16), i.e. 2,144 bytes.
- Proposal (**not implemented**; first build: the translator as it is, one whole `c[253]` per program, registers written at float offset 4*r): (1) declare in each translated vertex program only the registers it reads (a dynamically indexed array makes the compiler reserve all of it, **unverified**; the skinning views `cache_mat0` / `cache_rot0` are indexed by a vertex attribute). (2) Put slot 19 into an application-owned uniform buffer set with `sceGxmSetVertexUniformBuffer(context, index, data)`: up to `SCE_GXM_MAX_UNIFORM_BUFFERS` = **14** buffers exist [SDK], and the blend-matrix block can be filled once per skinned object instead of copied into the default buffer for every draw. Both need a translator change (register-use analysis; a second array for the skinning views in place of the rewrite into `c[125 + i]`). (3) Measure `sceGxmProgramGetDefaultUniformBufferSize` of the real programs before deciding. Until then the two designs are compatible only as "translator as is" now, "split" later; also `SHADERS.md` section 9, item 10.

### (c) Direct3D 9 formats without GXM equivalent

- `A32B32G32R32F` (code 24): no 4 x 32-bit float texture format in [SDK] (largest `F32F32`). Fallback: convert to `F16F16F16F16` on load (lossy), or `F32F32` if only two channels are read (**inference**).
- Depth: D24S8, D24X8 both become `S8D24`; there is no X8 variant. `DF32` / `DF32_S8` and `D16` exist but are different precisions. Reading depth as a texture: only `U24X8_DS` / `X8U24_SD` formats exist (`U24X8_DS` 0x15001000); the game's depth/shadow-map sampling (`sZBuffer`, `sShadowMap`, `tex2Dproj`) and its comparison semantics were not mapped; `gxm.h` states nothing about hardware depth comparison.
- `X8R8G8B8` render target (post-effect pair): no colour format with an X channel in [SDK]; use `U8U8U8U8_ARGB`.
- Float targets (`A16B16G16R16F`, `R32F`): the formats exist as colour formats; whether they render at usable speed or support blending was not tested.
- DXT1/3/5 map directly. Block-compressed textures need a layout that `sceGxmTextureInit*` accepts for the size (power-of-two, swizzled, or linear); not checked.
- Maximum texture size is not in the header. VITA_PORT.md quotes 4096; that number is not verified here.

### (d) Direct3D 9 states without GXM equivalent

See section 10: alpha test (`discard`, 1 uniform), two user clip planes (shader test), wireframe debug fill (polygon mode), anisotropic filtering (linear), mip point filter (not expressible), border colour (unverified). Fog, sRGB, point sprites are not set by the renderer.

### (e) Half-pixel offset, depth range, clip space

- Half-pixel (D3D9): the quad helper 0x00859520 subtracts `0.5 * (back-buffer size / render-target size)` from each position, and the viewport record adds `1 / back-buffer size` to the centre fields [N]. Drop both on GXM (**inference**: the headers do not state the GXM pixel-centre convention; the assumption is that integer positions are pixel corners, as in GL and D3D10). Then check that the 1x1 and 128x128 chain textures sample texel centres (VITA_PORT.md). The translator makes the same assumption for `VPOS`: D3D9 `VPOS` is integer pixel coordinates, the translated program reads `WPOS` and subtracts 0.5 (`--wpos-bias`), which holds only if GXM fragment coordinates are pixel centres; the y origin of `WPOS` is unverified too (`SHADERS.md` section 9, item 5).
- Depth range: the viewport is set with `MinZ = 0`, `MaxZ = 1` [D 0x00836840 `O1` line 344, `ViewportConstant_Z` in `V1`]. D3D9 clip space is z in [0, w]. `sceGxmSetViewport(xOffset, xScale, yOffset, yScale, zOffset, zScale)` takes the depth scale and offset explicitly, so `zOffset = 0`, `zScale = 1` is the matching call; the header does not say what clip volume the hardware applies (z in [0, w] or [-w, w]) (**unverified**: test with a triangle at known depths). If it is [-w, w], remap z in the vertex shaders (z = 2z - w) instead.
- y direction: D3D9 NDC has y up with the target origin top left; the header does not state GXM's convention. If the viewport needs a negative `yScale`, triangle winding flips: swap CW/CCW culling (`CullForGxm`) and the front/back stencil sets. Render-to-texture and screen use the same convention in D3D9; keep them the same on GXM so `v = 0` stays at the top row. `samples/gxm_smoke` draws with NDC y up and no flip and samples its off-screen target with the checker's own uv layout; it does not test the depth range (no depth surface, depth function ALWAYS). The middle and right quads are the only evidence it gives about the v direction of a render target: with 8 checker rows a vertical flip inverts the two colours (see `BUILD.md`).
- W buffer / W clamp: `sceGxmSetWBufferEnable`, `sceGxmSetWClampEnable` exist; the original does not use them.

## 12. What the slot virtuals do besides constants

From [N]: `ViewportConstant_Z` also sets the viewport when width and height are non-zero; `MorphConstant_Z` binds vertex buffers at +0x20..+0x2C to streams 1-4 (stride 12); `TargetMorphConstant_Z` binds +0x10 to stream 1 (stride 12) and uploads from +0x14;
`WaterHeightMapConstant_Z` binds +0x10 to stream 1 (stride 16); `ClearConstant_Z` clears; `ClipPlaneConstant_Z` sets planes. GXM: 16 streams, 16 attributes [SDK], so streams 0-4 fit.

## Rows that are inference (all in this document and the headers)

`kTextureFormats` codes 13, 20, 26; render-target rows X8R8G8B8 and R32F and the channel order of non-display 8-bit targets; depth row D24X8; border address mode; mip point vs linear; unit assignment proposal; dense fragment packing and all `kFragmentFields` names; sampler names other than s0-s2; stencil default function and CCW pairing; depth write ANDed with depth test; alpha rounding; blend info with `NONE` keeping the mask; non-multisampled back buffer; half-pixel drop; clip-space and y-direction assumptions; uniform-buffer ring figures.

## Not checked

Nothing was linked or run. The record fields were not enumerated over the 17,093 technique records. No GXM behaviour (clip volume, pixel centre, front-face winding, border colour, mip modes, early-Z with `discard`) could be read from the headers. The legacy-name equivalence (`A8R8G8B8 = U8U8U8U8_ARGB`) was used to infer component order for the texture formats without testing a real upload.
