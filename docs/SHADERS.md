# Shader pipeline: FUEL HLSL to Cg to GXM programs

Status: design plus a prototype translator; section 10 reports compiles with the real SceShaccCg in Vita3K, section 11 the build on the
device (translate, compile, cache, register) as run in Vita3K, section 12 drawing with the translated programs (name table, vertex
declarations, program selection, coverage) as run in Vita3K. Nothing here has run on a Vita console. The survey in section 3 checks one thing
only: that every construct found in the reachable code of every requested shader has a translation rule
(or is passed through under a name Cg also has). It does not show that the output compiles.

Files: `tools/hlsl2cg.py` (translator), `tools/survey_shaders.py` (survey). Inputs: the game's
`shaders/*.vhl|*.phl|*.h` (read at run time, never copied into a repository) and the request list in
`fuel-tools/shaderlib` (`programs.tsv`, pruned by `effective.py` / `effective.json`). Background:
`fuel-tools/docs/SHADER_LIBRARY.md`, `fuel-tools/docs/VITA_PORT.md`.

Owner decision (fixed): programs are compiled on the console at run time, not with an offline compiler.
This document therefore covers a source translation plus on-device compilation and a cache.

Owner decision (2026-12-20): SceShaccCg is called directly through the SDK stub (the same call sequence as vitaShaRK's
`shark_init_simple`, as in `samples/gxm_smoke`); vitaShaRK is not vendored (`third_party/README.md`), because its
`shark_init` needs `shacccg_ext.h` / `sceShaccCgExtEnableExtensions`, which the SDK snapshot lacks. `libshacccg.suprx` in
`ur0:/data/` is a stated requirement for users. Revisit only if a run shows the compiler needs vitaShaRK's extension
library. Earlier "vitaShaRK" wording below means this route; everything below needs only "source text in, program bytes out".

Statements marked **(unverified)** come from memory of the Cg language, the vitaShaRK sources or the Vita
toolchain and were not checked against anything in this repository. Statements marked **(inference)** are
reasoning from the numbers below.

## 1. What the sources are

The retail sources are not plain D3D9 HLSL. They are written for three targets (`_PC`, `_X360`, `_PS3`) in
a Cg-flavoured dialect (`tex2D`, `half`, `h4tex2D` macros, `uniform` where PS3 needs it). The compiler wrapper
(0x00852EB0) always defines `_PC` and passes each request's defines as `{name, "true"}`; `_PS3` and `_X360`
are never defined, so the PC branch is the one to translate. Consequences:

- No `technique`, `cbuffer`, `Texture2D`/`SamplerState`, `asm`, `sampler_state` is reachable from any request
  (the one `asm` block uses Xbox 360 `tfetch` syntax and is not reached).
- Constants are mostly **named** (`gMaterial`, `gViewportScaleOffset`, ...); D3DX assigned their registers.
  Only three things have explicit registers: the vertex constant array `c[253] : register(vs, c0)`, the skinning
  views `cache_mat0[3] : register(vs, c125)` and `cache_rot0[3] : register(vs, c128)` (they alias part of `c`), and
  the pixel structs `PixelMat` (c0..c4) and `DLight` (c5..c7). Samplers: `sDiffuse : s0`, `sRadiosityMap : s1`,
  `sEnvmap : s2` and the `s0..s6` of `fx.*` have registers; all others are bound by name.
- The engine uploads vertex constants **by register number** (slot objects, `VITA_PORT.md`), so `c` must stay one
  float4 array indexed by D3D register. Everything else the engine finds by name from the D3DX constant table, so on
  GXM it is found by name from the compiled program.

## 2. Translation rules

The translator (`hlsl2cg.py`) works on the whole request, not on a file:

1. Own preprocessor: `#include` (case-insensitive file lookup, as Windows did), object and function-like
   `#define`, `#undef`, `#if/#ifdef/#ifndef/#elif/#else/#endif` with `defined()`. The request's defines plus `_PC`
   are predefined. No stringising or pasting is used by the sources (checked by grep: no `##`).
2. Tokenise, split into top-level items (struct, typedef, function, variable), keep only items reachable from the
   entry point (so unused uniforms, samplers and helpers disappear, as they do in the D3DX constant table).
3. Rewrite tokens according to the table, generate a wrapper `main` (name configurable, `--cg-entry`), emit one
   self-contained Cg file (no include callback needed) and a manifest (JSON).

Rule table (counts are requests that hit the rule, out of 2,960; from the survey):

| HLSL construct | Cg form | Note |
|---|---|---|
| `const float4 c[N] : register(vs, c0);` (1,005 requests) | `uniform float4 c[253];` | Register removed from the text, recorded in the manifest (`d3dRegister: 0`, array 253). The back end writes D3D register `r` at float offset `4*r` of parameter `c`. Whether SceShaccCg honours `: register(...)` is **unverified**; not relying on it. The translator keeps the whole array `c[253]` in every vertex program that has it. `STATE_MAPPING.md` 11(b) proposes declaring only the registers a program reads and putting the skinning block (slot 19, c125..c250) in its own uniform buffer; the translator does not do that (it would need a register-use analysis and a second array for the `cache_mat0` / `cache_rot0` views), so that proposal is open and not implemented. |
| `cache_mat0[i] : register(vs, c125)`, `cache_rot0[i] : register(vs, c128)` (321) | `c[125 + (i)]`, `(c[128 + (i)].xyz)` | Cg has no register aliasing; the views are rewritten into indexing of `c`. `float3` array elements take a whole register in D3D9, so the stride is 1. |
| struct member `float4 Diffuse : register(c0);` (PixelMat, DLight) | annotation removed; member/register pairs in manifest | Pixel constants are located by name in the compiled program; how SceShaccCg names struct members (`gMaterial.Diffuse`? flattened?) is **unverified**. |
| global `const T x;` without initialiser (2,852) | `uniform T x;` | Explicit. Cg globals are uniform by default; the `const` is dropped. |
| `sampler2D s : register(sN)`, `sampler2D s;` (2,159) | `uniform sampler2D s : TEXUNITn;` | Explicit `sN` keeps N; others take the lowest free unit in declaration order. The engine binds by **name** through the manifest and reads the real unit back from the compiled program; these numbers are not the sampler numbers D3DX stored in the original pixel-shader record (`layout.h`, "Unit assignment"). Max 8 per request in this set; GXM has 16 (`SCE_GXM_MAX_TEXTURE_UNITS`, `gxm.h`). The 15 / 25 of `STATE_MAPPING.md` 11(a) are upper bounds per source file / per pass-binding entry, not per program. `TEXUNITn` spelling **unverified**. |
| `samplerCube` / `samplerCUBE`, `texCube` (504) | `samplerCUBE`, `texCUBE` | The sources use both spellings (D3DX accepted it). |
| untyped `sampler s;` (water, hfield) | `sampler1D/2D/3D/CUBE` chosen from the `texXD(s, ...)` that uses it, else `sampler2D` | Cg needs typed samplers. |
| `in float2 vPos : VPOS` (991) | wrapper parameter `float4 vPos_wpos : WPOS`, local `float2 vPos = vPos_wpos.xy - 0.5` | D3D9 VPOS is integer pixel coordinates; GXM fragment coordinates are assumed to be pixel centres (**inference**), hence the bias (`--wpos-bias`). Y origin and exact semantic spelling **unverified**. The source then adds 0.1 (`VPOS_TEXEL_CORRECT`). |
| vertex input semantics `POSITION`, `POSITION1..9`, `NORMAL`, `TEXCOORDn`, `COLOR0`, `BLENDINDICES` | `ATTR0..ATTRn` in order of appearance (no program needed more than 16) | D3D9 allows `POSITION1..9` as inputs; Cg has no such names. The manifest records (usage, index, type) to ATTRn so the back end builds `SceGxmVertexAttribute` from the engine's 32 vertex declarations. `ATTRn` acceptance **unverified**. |
| `int`, `int4` vertex inputs (`BLENDINDICES`) (320) | `float`, `float4`; the HLSL `int x = i.matid` conversion stays implicit | D3D9 delivers UBYTE4 as float; the back end uploads the attribute as a non-normalised float-converted format. |
| vertex output `POSITION0` | `POSITION` | |
| varyings `TEXCOORD0..9`, `COLOR0/1` | unchanged, except `emissive : COLOR0` of `VS_ScatOutput` (`scat_part`) `skylight : COLOR0` of `VS_SfxSoftOut` (`sfx`, wheel dust) and `vcolor : COLOR0` of `VS_GroundRotShapeOutput` (`ground_rotshape`, plants and grass), which become `TEXCOORD9` | At most TEXCOORD9 plus two colours; the real GXM limit on varyings was not checked. The `COLOR` interpolants are clamped to 0..1 on the Vita (observed in Vita3K with probe colours), D3D9 SM3 does not clamp them: the emissive light of the camp smoke is up to 4.2, the sky light on the dust 4.15 (blue, night), twice the colour of a tuft on red desert soil about 1.4 in the red. |
| entry `void vh_x(in VS_Input i, inout VS_Output o)`, `void ph_x(..., out PS_GBuffer o)` | wrapper `VS_Output main(VS_Input i) { VS_Output o; vh_x(i, o); return o; }` | Entry points with `out/inout` struct parameters become return values. The original entry stays as an ordinary function (renamed `fuel_entry_main` if it was called `main`, which two `omni` requests do). |
| function default arguments `uniform bool b = true` (569) | overload without the parameter that forwards the default | Cg has no default arguments (**unverified**; the overload is safe either way). |
| `typedef struct { ... } N;` (1) | `struct N { ... };` | |
| `clip(x)` (26) | `{ if (any((x) < 0)) discard; }` | Statement position only (checked; otherwise reported). The first version emitted one `)` too many (13 programs failed to parse; fixed). |
| single-argument vector constructor `half3(v)`, `float2(0.5)` (446) | cast `((half3)(v))` | Replicate-a-scalar semantics is the same in both; a cast is the form that is certain. |
| `[unroll]` & constant `for (int v = 0; v < N; ++v / v++)` (`0 < N <= 32`, 3 requests: `ph_lumlogavg` `N=4`, `ph_hdrbloom` `N=11`, `ph_motionblur` `N=8`) | `[unroll]` removed; constant-bound `for` unrolled to `{ { int v = 0; body } ... }` | **Observed in Vita3K** (Stage E1.1): SceShaccCg auto-unrolls `N = 4` (`sa0..sa12`) but compiles `N = 8` and `N = 11` into USSE `SMBO` + dynamic secondary-attribute indexing `sa[idx1 * 2 + K]`, which Vita3K's USSE->SPIR-V translator evaluates to zero (black bloom output). Unrolling in both translators turns all taps into direct `sa` constant reads. |
| literals `1.f`, `0.5h` | `1.f` unchanged; the `h` suffix is dropped (`0.5h` becomes `0.5`) | A half literal makes `lerp(float3, float3, 0.5h)`-style calls ambiguous in the real compiler; the value is the same. |
| types `half`, `half2..4`, `half3x3`, `fixed` | `float`, `float2..4`, `float3x3` (every word, whole output) | SceShaccCg reported about 600 ambiguous `lerp`/`mul`/`tex2D` calls when `half` and `float` arguments are mixed. Mapping all to `float` removes the mix at the root and is one regex; on the D3D9 PC path `half` was already a 32-bit float, so the HLSL meaning is kept. Open point, not a fact: on a real console `half` may be cheaper and 16-bit; this choice gives that up and its cost was not measured. |
| `float4x3`, `float2x2`, `bool`, `int` | unchanged | Non-square matrices and `mul(float4, float4x3)` are used by skinning (321 requests). |
| `tex1D/2D/3D/CUBE` and their `proj`, `bias`, `lod`, `grad` forms | `fuel_tex2D(...)` etc., wrapper functions in a generated prelude (`fuel_tex2Dproj(s, t)` emits `(float4)tex2D(s, t.xy / t.w)`) | Cg's `tex*` return `half4` (the compiler lists `half4 tex2D(sampler2D, float2)`), which brings `half` back into every expression. The wrapper returns `(float4)` and makes HLSL's implicit coordinate truncation explicit (`.xy` / `.xyz`). **Observed in Vita3K** (Stage E1.4 `pixel_omni`, USSE disassembly of `ps 732`): in Cg, `tex2Dproj(sampler2D, float4)` resolves to the 1-component hardware PCF depth-shadow comparison overload (`SMP2d.gather4` + `CMPMSK.gt` + `VF16DP`), which produces `NaN` (white) in Vita3K when sampling 4-channel RGB spotlight cookies (`sProjMap`, 90 distinct PS programs). Lowering `fuel_tex2Dproj` to `tex2D(s, t.xy / t.w)` compiles to 4-component RGBA fetch and fixes per-pixel omni spotlighting. |
| `dot(float4, float3)` and other mixed sizes (63 programs) | prelude overloads `dot(a, b)` returning `dot(a.xyz, b)` (shorter size, leading components) | HLSL truncates the longer vector; **behaviour point**: direction is leading components, as in HLSL, not checked against the original compiler on a real input. |
| `mul(float3, float4x3)` (16 programs) | prelude overload `mul(float3 v, float4x3 m)` = `mul(v, (float3x3)m)` | The compiler's own candidates are the `float3x3`, `float3x2`, `float3x1` truncations; the overload picks the square one. **Unverified** that the original HLSL compiler dropped the fourth row too; it is the only reading that yields a `float3`. |
| bare integer literal argument of a standard-library function, `min(1, v)` | `min(1.0, v)` | HLSL converts; Cg finds three candidates. |
| scalar-first intrinsics: `min`, `max`, `pow`, `step`, `fmod`, `atan2` with (scalar, vector); `smoothstep`, `lerp` with (scalar, scalar, vector); `clamp` with (scalar, vector, vector) | prelude overloads `floatN min(float a, floatN x) { return min(floatN(a, ..), x); }` for N = 2, 3, 4, for each of these words the program uses | HLSL promotes the scalars. **Observed in Vita3K** (`backend_uniprobe`, BACKEND.md "Operator probe"): SceShaccCg picks the scalar overload, cuts the vector to its x component and copies the result to all channels, so `min(1.0, float3(0.3, 0.6, 0.9))` is (0.3, 0.3, 0.3). The exact-match overload wins and gives the per-channel result. Cause of the wrong material colour of wave B3 (the program's last line `o.light.xyz = min(c[..].z, o.light.xyz)`). Both translators emit it (identical output, `tools/compare_hlsl2cg.py`); changed the text of every program that uses one of these words, so the cache key changed with it (`kTranslatorTag` `hlsl2cg-cpp-2`). Forms with the scalar last (`pow(v, 2)`, `clamp(v, s, s)`, `lerp(v, v, s)`, `min(v, s)`) were correct and are unchanged. |
| struct used as vertex input and output | the input is a copy `NAME_fuel_in` with `ATTRn`; the wrapper copies its members into the original struct, which keeps the output semantics | Flat structs only. |
| `out float4 oPosition : POSITION` entry parameter | the semantic moves to the wrapper's return value | Without it the vertex profile rejects the unbound varying. |
| single-colour pixel output (`colorTargets == 1`, 1,532 of 2,184 PS requests / all 1,085 compiled PS programs) | wrapper parameter `uniform float4 gAlphaTest`; before returning `<ret>`: `float _fuel_a = floor(saturate(<ret>.w) * 255.0f + 0.5f); if (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;` | D3D9 `ALPHAFUNC` is fixed to `GREATER` (`0x00838160`) and `0x00858810` toggles `ALPHATESTENABLE` (`~flags & 0x20`) and `ALPHAREF` (`0` or `0x80`). `UploadUniformsForDraw` feeds `gAlphaTest` from `MakeAlphaTest(packedFlags)`. Added in wave B4 (`kTranslatorTag` `hlsl2cg-cpp-3`); cache rebuilt in Vita3K (716.2 s, 1,584 OK, 0 failed); verified in `backend_gameshader` phase `alpha_test` (9/9 probes). Console early-Z impact open (`CONSOLE_TESTING.md`). |
| `texDepth2D` (sampled depth) | the fetch is `f4tex2D(s, uv)` and the returned value becomes `2 * sample - 1` | SceShaccCg rejects the template form `tex2D<float4>` ("function calls using template syntax are not permitted"), which failed 14 programs, the water among them. The port's clip space has z = 2 d - 1. `kTranslatorTag` `hlsl2cg-cpp-5`: the output changed, and the shared cache kept the failure verdicts under the old tag. |
| `sqrt`, `rsqrt` | `fuel_sqrt(x)` = `sqrt(abs(x))`, the same for `rsqrt` | The original compiles them to `rsq`, which takes the absolute value in D3D9 (`PS_77637341` of the trace: `rsq` / `rcp` of 1 - x² - y²). DXT5 rounding makes that term negative in compressed normal maps; without `abs` the normal is NaN and the pixel loses its sunlight. `kTranslatorTag` `hlsl2cg-cpp-6`. `pow` and `log` stay: in the traced shaders their argument is a constant or limited by `max` first, except `GetParameterValue` of `sfx.h`; and fxc expands `pow(x, 5)` into products that keep the sign. |
| `mul`, `lerp`, `saturate`, `frac`, `step`, `smoothstep`, `reflect`, `transpose`, `tex2D`, `tex2Dproj`, `texCUBE`, ... | unchanged | 27 intrinsics are used (list in section 3). All are Cg standard library names; their presence on the Vita profile is **unverified**. |
| `?:` (47 uses) | unchanged | HLSL and Cg differ for non-scalar conditions; only scalar conditions seen by eye, not checked. |
| identifiers that are Cg reserved words | prefixed `r_` | Rule exists; no hit in this source set. |

Constructs with **no clean Cg equivalent**:

- **Two render targets** (`struct PS_GBuffer { float4 Normal : COLOR0; float4 Depth : COLOR1; }`, `_PC` branch).
  652 of the 2,184 pixel requests (all `*gbuffer*` entries) write two colour outputs. A GXM scene has one colour
  surface (`VITA_PORT.md`). The translator emits both outputs and flags the program; it has no mode that splits them.
  Options: (a) do not use the deferred path (`ENABLE_DEFERRED_RENDERING` is a source switch; whether the shipped
  game relies on it is open), (b) generate two single-output programs and draw twice, (c) pack depth into the
  alpha of one target. Decided 2026-12-20: (a), the deferred path is dropped for now; the translator keeps flagging the
  652 requests so the path can come back if a run shows it is reached.
  This is the shader-side face of the same open decision as the second colour target of the render-target
  descriptor (`RENDER_GRAPH.md` 6.1, `STATE_MAPPING.md` 9) and the on-demand targets T12 to T14 (G-buffer, light
  buffer, Z buffer): the requests exist in the request list, but nothing shows that the shipped game ever creates
  those targets, so whether the 652 are used at all is unknown. One decision, one answer: (a) (2026-12-20).
- **User clip planes**: `CLP0/CLP1` outputs exist only in `_PS3` branches, so no request uses them. `SetClipPlanes`
  is empty on `_PC`. (`gxm.h`'s semantic enum has no clip semantic.)
- Register aliasing (rewritten, see table) and D3D register assignment by constant-table name (needs the manifest).

## 3. What the survey found

Command: `python3 tools/survey_shaders.py -j 8` (about 5 s on an 8-core Mac; output goes to
`$TMPDIR/fuel-shader-survey`, outside all repositories). Numbers below are from one actual run.

- Requests: **2,960** (776 VS + 2,184 PS) in `effective.json`. **Translated 2,960, failed 0.**
- The same translator over all 11,620 rows of `programs.tsv` (one-off run): 0 failures.
- Distinct translated programs (hash of the Cg text, header excluded): **499 VS + 1,104 PS = 1,603**. The raw
  11,620 rows give the same 499 / 1,104, so the textual pruning of `effective.py` removed nothing that changes the
  translated code (same count; the sets were not compared element by element). 2,960 requests share 1,603 texts.
- Size of the Cg text: VS min/median/max 657 / 5,384 / 10,516 bytes; PS 242 / 3,166 / 9,668; all 1,603 distinct
  texts together 8.7 MB. Reachability pruning is what keeps them small (the preprocessed sources are far larger).
- Samplers per request (not distinct programs): 0: 801, 1: 273, 2: 521, 3: 154, 4: 317, 5: 403, 6: 312, 7: 149, 8: 30 programs.
- Pixel requests with more than one colour output: 652.
- Not handled by any rule (the whole list): **the two-render-target output**, 652 requests. Nothing else was
  recorded (no unknown intrinsic, no unknown semantic, no unsupported keyword, no `asm`, no `technique`, no
  vertex input beyond 16 attributes, no sampler beyond unit 15).
- Intrinsics met (occurrences / requests): `tex2D` 13,459 / 2,159; `lerp` 9,623 / 1,614; `dot` 9,534 / 2,109;
  `mul` 6,160 / 2,333; `saturate` 6,036 / 1,402; `step` 5,050 / 506; `normalize` 4,563 / 2,525; `pow` 2,304 / 1,380;
  `max` 2,280 / 1,262; `sqrt` 1,710 / 1,378; `cross` 1,426 / 580; `min` 1,025 / 230; `clamp` 876 / 782;
  `smoothstep` 820 / 660; `frac` 533 / 531; `reflect` 512 / 504; `texCUBE` 504 / 504; `rsqrt` 484 / 420;
  `length` 345 / 168; `tex2Dproj` 228 / 228; `transpose` 187 / 187; `abs` 59; `clip` 26; `exp` 11; `sign` 7;
  `fmod` 7; `log` 4; `floor` 1. Not met in reachable code: `tex1D`, `tex3D`, `tex2Dlod`, `ddx/ddy`, `sincos`, `isnan`
  (these live in unreachable or `_PS3` code).
- Types (occurrences / requests): `float4` 46,662; `float3` 41,834; `float` 26,874; `half3` 15,322 (2,842 requests);
  `float2` 15,088; `half4` 12,248; `half` 8,404; `half2` 6,174; `float3x3` 5,004; `float4x4` 2,926; `float4x3` 1,762;
  `half3x3` 334; `int` 2,863; `int4` 155; `bool` 569; `float2x2` 2; samplers `sampler2D` 7,953, `samplerCUBE` 992.
- Semantics: `TEXCOORD0..9`, `POSITION`, `POSITION0..9`, `NORMAL`, `COLOR`, `COLOR0`, `COLOR1`, `VPOS` (991),
  `BLENDINDICES` (323); the full table with counts is the survey output.
- Register bindings: vertex `c` array `register(vs,cN)` 1,005 requests; pixel `cN` 1,362 requests; `sN` 2,116.
- Statements: `return`, `if` (892 requests), `else`, `for` (3 requests, constant bounds). No `while`, `switch`.
- Preprocessor use over all requests: object-like `#define`, `#ifdef`, `#ifndef`, `#include` (the sources include
  `hlsl_math.h`, `hlsl_shadow.h`, `hlsl_lighting.h`, `hlsl_const.h`, `VS_Const.h`, `VS_Config.h` transitively),
  function-like `#define` (28 definitions in the sources), `#if` with `defined()`, `&&`, `||`, `!`, comparison of integer
  macros (`MAX_OMNI==3`), `#elif` (3 in the sources), `#undef` (2).

What is checked: the preprocessor ran to the end on every request, the entry was found, every kept item parsed,
every semantic, type, intrinsic and call name met is in a table or defined in the source, and structural limits (16
attributes, 16 texture units) hold. What is **not** checked: that any output is valid Cg; that SceShaccCg accepts
`ATTRn`, `TEXUNITn`, `WPOS`, `half` literals, `uniform` structs, the `main` entry; that any program fits the
hardware (register counts, varying count, instruction count); numerical behaviour; compile time.

## 4. Run-time flow

```
request (stage, file, entry, define set)         from the ported builder 0x0085A020 / 0x008529F0 / 0x008523D0
  |  key = "stem#entry#" + canonical define string (sorted case-insensitively, '#'-joined)   [as the original]
  v
in-memory table: key -> (SceGxmShaderPatcherId, manifest)                       hit: done
  |  miss
  v
disk cache: cache/<name>  (section 5)                                           hit: load, go to REGISTER
  |  miss
  v
translate (section 6): source files from the game's shader directory -> Cg text + manifest
  |  text hash -> cache/blob/<hash>.gxp                                         hit: reuse the program (dedupe)
  v
compile:  shark_compile_shader(text, &size, vertex|fragment)   (vitaShaRK, from memory)
  |        or sceShaccCgCompileProgram(options, callbacks, 0) directly
  |  copy programData to own aligned memory, sceShaccCgDestroyCompileOutput / shark_clear_output,
  |  sceGxmProgramCheck(program); write blob + entry to the cache
  v
REGISTER: sceGxmShaderPatcherRegisterProgram(patcher, program, &id)
  |  VS:  sceGxmShaderPatcherCreateVertexProgram(patcher, id, attrs, n, streams, m, &vp)  per vertex declaration
  |        attrs built from manifest.vsInputs: regIndex from
  |        sceGxmProgramParameterGetResourceIndex(sceGxmProgramFindParameterBySemantic(prog, ATTR, n))
  |  PS:  sceGxmShaderPatcherCreateFragmentProgram(patcher, id, outputFormat, msaa, blendInfo, vsProgram, &fp)
  |        per blend state / output format AND per vertex program it is linked with
  v
bind: sceGxmSetVertexProgram / FragmentProgram; uniforms: parameter by name (sceGxmProgramFindParameterByName),
      sceGxmSetUniformDataF(buffer, parameter, floatOffset, count, data); samplers/textures by manifest unit.
```

Points from the SDK headers (checked): the compile call takes options with a `mainSourceFile`, `entryFunctionName`,
`macroDefinitions`, `includeFiles` and a callback list for opening files, so SceShaccCg could resolve the original
`#include`s and `-D` defines itself; the translator flattens everything instead (the output is one string, the cache key
is the text hash). `sceGxmShaderPatcherCreateFragmentProgram` takes the vertex `SceGxmProgram`, so a fragment *program
object* exists per (fragment, vertex, blend, format), but those are cheap patcher objects; the expensive Cg compile
is per distinct text. The semantic enum in `gxm.h` has `ATTR`, `TEXCOORD`, `COLOR`, `POSITION`, ... and no clip
distance. From memory (**unverified**): vitaShaRK compiles with entry `main` and a trivial file callback, so the
wrapper is named `main` by default.

The program binary must outlive registration; `programData` belongs to the compile output, so copy it first.
`sceShaccCgSetDefaultAllocator` must be called before the first compile.
SceShaccCg thread-safety is unknown: serialise all compiles on one thread.

## 5. Cache layout on the memory card

Root `ux0:data/FUEL/shadercache/` (path is a placeholder; **unverified** that `#` is legal in file names on the
Vita file system, the original used it on Windows; if not, replace by `_`).

```
cache.ver                         translator version, SceShaccCg version string, option set (wpos bias, half on/off, entry name)
blob/<hash16>.gxp                 one per distinct translated text: header + SceGxmProgram bytes
req/<stem>#<entry>#<crc8>.sc      one per request: full define string, hash16 of the Cg text, manifest
```

- `req/` names follow the original (`stem#entry#` + CRC of the canonical define set; original suffixes `.vsc`/`.psc`,
  ours `.vsc`/`.psc` too for symmetry). The original CRC algorithm is not known to this tool (the survey uses zlib
  CRC32 as a placeholder), and it never compared the full string; our entry stores the full define string and
  compares it, so CRC collisions cannot select a wrong program.
- `blob/` dedupes 2,960 requests to 1,603 programs (section 3). The blob header: magic, version, stage, size,
  SHA/CRC of the Cg text, then the program bytes. The manifest (uniform names, register numbers, sampler units,
  vertex input table) lives in the `req/` file, so a hit costs two small reads and no translation.
- Invalidation: `cache.ver` mismatch (new translator, new SceShaccCg version, new options) clears `req/` and
  `blob/`. Retail shader files changing (the user patches the game) is covered by recording a CRC of the included
  source files in each `req/` entry (the original did the same dependency check, 0x0086E330).
- Writing: write to a temporary name, then rename, so a power cut leaves no truncated blob. Size: ~1,603 programs;
  the Cg texts total 8.7 MB, a binary is typically smaller than its text (**inference**), so the cache is a few
  MB, small against a memory card. File count (about 4,600 files) is more of a concern on slow storage; if first
  access to many small files is slow, pack `req/` into one index file (open question).

## 6. Where translation runs: recommendation

Decided 2026-12-20: translation runs on the console from the user's own game files; nothing derived from the retail shaders
is distributed. The Python translator stays the reference until its output has been accepted by the real compiler, then it
is ported to C++. Compiled programs are cached on the memory card and compiled in a first-boot pass, not on demand mid-game
(this supersedes levers 3, 4 and 6 of section 7 where they say on demand). The recommendation below is kept as the reason.

**On the console, with the translator ported to C++, and the Python tool kept as reference and test oracle.**

Why:

1. The only thing the owner's decision leaves unsaid is the translator. VITA_PORT.md phrases the decision as "no offline
   build step"; a host-side Python step before first launch would be one. Translating on the console keeps the
   decision literally true.
2. The game already reads these sources at run time on PC (`D3DXCompileShaderFromFileA`), so the port reading the same
   files from the user's data folder adds no new dependency. Nothing derived from them is stored anywhere except the
   user's own cache (compiled programs, which cannot be turned back into source in practice; the cache is per install).
   Shipping pre-translated Cg text would put a derivative of the retail shader source into anything distributed.
3. The translation is cheap next to the compile. Host Python took about 14 ms CPU per request (42 s CPU for 2,960 requests in an
   early full run, including process start-up and file reads); a C++ version on the Vita should be a small multiple of that
   (**inference**, not measured), and it only runs on a cache miss. The compile is the cost to manage.

Costs of this choice: the translator must be written twice (about 1,000 lines of Python today); the survey becomes the
regression test (translate all 2,960 requests in both implementations, compare texts byte for byte); parse errors
appear on the device. If the C++ port turns out to be a poor use of time early on, the fallback is host-side
generation into `cg/` from the user's own install and an on-device compile from those files, which gives up the
"no offline step" wording but nothing else.

## 7. Compile cost and how to bound it

Not measured. There is no SceShaccCg on this machine and none of this has run on a console. Compile time per program
is unknown; arithmetic only: 1,603 programs at 50 / 200 / 500 ms each would be 80 s / 5.3 min / 13 min (illustrative
numbers, not estimates of the real figure). Measuring it with a handful of the translated files is the first task
once a console and the module are available.

Levers, in order of effect:

1. **Persistent cache**: the cost is paid once per install and per translator/compiler version.
2. **Dedupe by text hash**: 2,960 requests to 1,603 programs (-46%), measured.
3. **Compile on demand** on first use of a request, never the whole set. The retail game also compiled on demand (the
   builder only creates records; `0x00855300` creates shaders when a pass first binds them; only `bCompil` records
   compile eagerly). The set a play session really touches is likely much smaller than 1,603 (inference). SHADER_LIBRARY.md
   section 9 notes that a retail shader-cache directory would show exactly the used set; if the owner has one, its names
   tell us the eager set.
4. **Eager set** = what the first frames need without a hitch: the 2D/UI (`base`), `fx`/post-processing, the common
   lit mesh and sky entries. Compile those behind a loading screen on first run; everything else lazily. The eager list
   is a data file, generated from the retail cache listing or from play logs of a used-key set the back end records.
5. **Drop what the port does not use**: the 652 g-buffer pixel requests (and their vertex partners) if deferred
   rendering is not used (open), the HDR chain's heavier entries, shadow variants if shadows are off on the Vita.
6. **Hitch hiding**: compile on a worker thread and draw the object with a cheaper fallback program (or skip it) until
   ready. Needs SceShaccCg to be usable off the render thread (unknown).
7. **Fragment-program objects** (blend state variants) cost patcher time, not Cg time; create them lazily too.

## 8. Risks

- Vita Cg may reject spellings the table assumes: `ATTRn` inputs, `TEXUNITn`, `WPOS`, `half` literals, uniform struct
  members, 2-colour output, `discard`. Each is a one-line change in the translator, but all are guesses until a
  compile is attempted. First step: compile 10 translated files (one VS, one PS, one skinned, one gbuffer) and read the
  diagnostics.
- `half` (16-bit on GXM) in lighting and shadow maths may produce banding or precision loss that D3D (which ran it as
  full float unless partial precision) did not show; the `bNoPartialPrecision` define of the original is a related hint.
  The translator now maps `half` to `float` (section 2); the performance and precision trade is untested.
- Vertex uniform size: `c` is 253 float4 = 4,048 bytes; the default uniform buffer limit was not found in `gxm.h`.
- GXM varying capacity (not checked); one VS output uses TEXCOORD8/9. `COLOR` interpolants clamp to 0..1, see the table above; other values above 1 passed in them are not checked.
- Uniform naming for struct members, and whether unused uniforms are stripped (the manifest lists all that are
  declared in kept code, which may be more than the compiled program contains: look up by name and tolerate a miss).
- Instruction and register limits of the Vita hardware against the largest programs (`scat_mesh` families): unknown
  until compiled.
- The translator is a prototype: token-level, no type checker. A wrong rewrite shows up as a compile error, never as a
  survey failure.
- The 652 two-target pixel programs have no direct mapping.

## 9. Open questions

1. Does SceShaccCg accept each assumed spelling (section 8)? What are the real semantic names for vertex inputs?
2. How long does one compile take, for a small and for the largest program? Is it safe to compile off the render thread?
3. Which requests does the real game use in play (retail shader-cache listing)? That sets the eager set and may drop
   the deferred path entirely.
4. The 652 g-buffer programs: used by the shipped game? Option (a) chosen 2026-12-20 (dropped for now); a run that reaches them reopens it.
5. Fragment coordinate origin and offset of `WPOS` on GXM versus D3D9 `VPOS`; the 0.5 bias is an inference.
6. Does vitaShaRK take a file name, an entry name and defines, or only one source string with entry `main`? (From
   memory the latter; `third_party/README.md` read the sources: the text comes through an in-memory `openFile` callback; the entry name is not recorded there.) Settled 2026-12-20:
   direct SceShaccCg call, vitaShaRK not vendored; this design needs only "source in, program bytes out".
7. Default uniform buffer size and how struct members appear in `SceGxmProgram` parameter names.
8. The original cache CRC (0x00876CA0 computes it); only needed if cache names must match the retail ones, which has no
   use on the Vita, so this document uses its own CRC32 and a stored define string.
9. How a field of the original pixel-shader constant record (`layout.h`, `kFragmentFields`, identified by D3D
   register) maps to a named uniform of a translated pixel program. The manifest has D3D registers only for the
   explicit `PixelMat` / `DLight` members; the other constants were named by D3DX and are found by name.
10. Whether the translated `c[253]` can be cut to the registers a program reads, and whether skinning can move to a
    separate uniform buffer (`STATE_MAPPING.md` 11(b)); needs `sceGxmProgramGetDefaultUniformBufferSize` of real programs.

## 10. Compiling the translated Cg with the real SceShaccCg (emulator only)

Tool: `tools/cg_batch.py` plus the VPK `samples/cg_batch` (title `FCGB00001`). Vita3K only; nothing here says anything
about a console. The owner's `libshacccg.suprx` must already be in the emulator's `fs/ur0/data/` (never fetched).

```sh
python3 tools/cg_batch.py --sample 50      # about 50 programs spread over vertex/fragment and shader files
python3 tools/cg_batch.py --all            # all 1,603 distinct texts, about 7 minutes in Vita3K (397 s)
python3 tools/cg_batch.py --regroup        # re-summarise the last run
```

It runs `survey_shaders.py` into `~/projects/vita3k/runs/cgbatch/cg` (outside every repository), keeps one file per
distinct text, copies the chosen ones and a manifest to the emulator's `fs/ux0/data/fuel_cgbatch/in/`, runs the VPK
(restarted every `--chunk` programs, or when no result appears for `--stall` seconds; the program in flight then
counts as CRASH), waits for `out/DONE`, copies `out/` to `.../cgbatch/results/` and prints pass/fail counts, compile times
and the failures grouped by first error (identifiers and numbers normalised; overload errors keep function and argument
types). The full grouped list is `results/groups.txt`; per program: `results.tsv` (status, GXP bytes, microseconds,
diagnostic count) and `diag.log` (every diagnostic with code, line, column). None of it is written into a repository.
Compile is `warningLevel 2`, `optimizationLevel 2`, `useFx 1`, entry `main`, as in `gxm_smoke`.

First result (2026-12-20, Vita3K v0.2.1 build 4709, counts only): 1,603 distinct programs, 982 compile, 621 did not;
eleven groups of first error (overload ambiguities with `half`/`float` 602, stray `)` from `clip` 13, `COLOR1` 3,
`ATTRn` on a varying 2, entry parameter without semantic 1).

After the translator fixes of section 2 (**emulator only; says nothing about a console, and "compiles" does not
mean "renders correctly"**): 1,603 distinct programs (unchanged by the fixes), **1,584 compile; the 1,554
single-output programs all compile (499 vertex, 1,055 fragment); of the 49 two-colour-output fragment programs 30
compile and 19 fail**, all with the same first error, `resource index 1 out of bounds for 'main.Depth'` (`COLOR1`, profile
maximum 0). That path is dropped (above), so those are not worked on. The fixes took one sample run (150 programs) and one full run (the first
pass fixed all 11 groups; no new first-error group surfaced besides the two-colour one). 949 compiled programs carry
warnings: 2,285 `implicit cast` (2,144 `float4` to `float3`, 135 `float3` to `float`, 4 `float3` to `float2`, 2 `float4` to
`float2`: HLSL's implicit truncation, which Cg also does with leading components), 207 "shadows previous declaration"
(a local variable named `reflect`), 8 about scalar texture coordinates written to the p-buffer. Compile time in the emulator
is not a measure of a console.

## 11. The shader build on the device (wave B2, Vita3K only)

Implemented in `src/gxm_shader_build.cpp`, `src/gxm_shader_cache.cpp`, `src/gxm_shader_build.h` (private), the public
`include/fuelgx/shader_build.h`, and the two virtuals in `src/gxm_shader.cpp`; sample `samples/backend_shaders` (title id `FBSH00001`),
check `tools/check_backend_shaders.py` (`tools/run_vita3k.sh -a backend_shaders -- --lock --cold-boot`), data staging
`tools/stage_shader_data.py`. **Run in Vita3K only, never on a console.** All numbers are from the emulator on a Mac (the compiler
runs there under a JIT on a desktop core) and are indications, not Vita figures. "Never run" here: any draw that uses a built
program, and any console run. Earlier sections of this document are the design; where they say "not built", this section is what exists.
The reference to the 49 two-colour programs in section 10 is corrected in 11.1.

### 11.1 Result of the full run

`python3 tools/check_backend_shaders.py --lock --cold-boot` (2,960 requests, one launch, no chunking needed):

| Check | Result |
|---|---|
| (a) device translation vs host | 2,960 of 2,960 requests identical to the Python reference **and** to the host build of the C++ translator (full text and text after the header); 0 different, 0 failed. The first run of the translator on ARM shows no finding. |
| (b) compile | 2,308 requests ok (1,584 distinct programs), 652 requests skipped (19 distinct), translate failures 0, compile failures 0. Against the earlier `cg_batch` run: all 2,308 same status and same GXP size. The 1,554 texts without `COLOR1` all compile. |
| (c) second boot | in the same process (new renderer): 0 translations, 0 compiles, compiler module never loaded, all 2,960 verdicts and body hashes equal; in a new process (cold boot): same. |
| fragment variants | 40 (vertex, pixel) pairs from the technique table x 20 variants: 800 fragment programs created, 0 failed |
| compile after release | works (see 11.5) |

Timings (emulator): translate per request median 38 ms, max 368 ms (sum 116 s); compile vertex median 495 ms, max 1,403 ms (499
programs, sum 253 s); compile pixel median 220 ms, max 940 ms (1,085 programs, sum 320 s); first boot 692 s wall (11.5 min:
116 s translating, 573 s compiling); cached build in the same process 0.94 s (0.34 s of it loading 1,584 blobs); cold process
2.9 s (1.2 s loading). Heap (newlib arena): peak 13,436 KiB (13.1 MiB) during the first boot, 12,100 KiB (11.8 MiB) cached (the program table itself).
Cache on the memory card: 1,590 files, 4.27 MB.

Repeated on the merged tree (all second-wave branches, `--lock --cold-boot`, 2026-12-20, Vita3K): same counts (1,584 distinct compiled,
0 failed, 19 skipped, all 2,960 translations identical to the Python reference and the host build, cached boot and cold boot 0
translations and 0 compiles, compiler never loaded, 800 of 800 fragment variants); first boot 670.8 s wall in two launches (111.3 s
translating, 555.5 s compiling), cached boot 0.80 s in the same process, 1.06 s in a new process, heap arena peak 13,392 KiB.

#### The "49 two-colour programs"

`cg_batch.py` counted every pixel text containing `: COLOR1` as two-colour: 49 distinct texts. Only **19 distinct texts (652
requests)** have two colour *outputs* (translator manifest `colorTargets` = 2); those are the ones the compiler rejects
(`resource index 1 out of bounds for 'main.Depth'`) and they are skipped with a counted log line and a `mrt` verdict. The other
**30** carry `COLOR1` as an input varying, are single-output programs, compile, and are kept. The skip rule is the manifest, not
the text test. The check script verifies both numbers (49 = 19 skipped + 30 compiled).

### 11.2 Data folder

On a console the user puts the following on the memory card; in the emulator `tools/stage_shader_data.py` writes it under
`<Vita3K data>/fs/ux0/data/fuel/` from `~/projects/fuel-game/shaders` and `fuel-tools/shaderlib` (it refuses to write inside any
repository; nothing derived from the game is in this repository).

```
ux0:/data/fuel/
  shaders/*                 the game's HLSL sources, flat, byte for byte (95 files, ~550 KB). Names are matched case-insensitively.
  shaderlib/requests.tsv    VS|PS TAB file TAB entry TAB defines ('#'-joined, sorted case-insensitively); 2,960 lines (776 VS, then 2,184 PS)
  shaderlib/techniques.tsv  variant TAB shaderId TAB kind TAB flags TAB mask TAB declIndex TAB vsReq:psReq[;vsReq:psReq]   17,093 lines
```

* `requests.tsv` is `effective.json` (the pruned request set, `survey_shaders.py` order). The request key is the original's
  `stem#entry#defines`. The request id is the line number (0-based).
* `techniques.tsv` is `leaves.tsv` with every (vertex, pixel) pair mapped to request ids, so a technique record resolves to two
  programs without any string handling. `declIndex` is the first-use index of the vertex declaration (`decls.tsv`). The
  library loads it (`TechniqueAt`, `FindTechnique(variant, shaderId, kind, flags, mask)`, binary search) but nothing else uses it
  yet; the sample uses it to pick vertex/pixel pairs for the fragment-variant probe.
* The library does not know the folder name: `Config::dataDir` (default `ux0:/data/fuel/`) and `Config::cacheDir` (default
  `ux0:/data/fuelgx/shadercache/`).

### 11.3 Build flow

`GxmRenderer::BuildShaderPrograms(mask)` and `StartShaderCompileThread(a1)` call into `gxm_shader_build.cpp`.

**Phase 1** (no patcher, no GPU; may run on the worker thread): read the sources (all 95 files into memory, ~0.5 MB), the request
table and the technique table; compute the *stamp*; load the request index; then for each request:

1. index hit (`index.txt` has a verdict for the request and the stamp matches): `m` (two colour) or `t`/`c` (failed earlier) are
   taken as they are; `o` loads the blob named in the index, **without translating**;
2. otherwise translate (`hlsl2cg::translate`, resolver = in-memory file map), SHA-1 the full text and the body (text after the
   2 header lines);
3. pixel program with `colorTargets >= 2`: skipped (`FUELGX` log line with the counts at the end of the pass, journal verdict `mrt`);
4. blob name from the body hash; same body already in the table: reuse the program (dedupe, 2,308 requests to 1,584 programs);
   blob on the card: load it; else compile (`sb::CgCompileEx`, quiet), `sceGxmProgramCheck`, store the blob (temp + rename);
5. build the parameter map (11.7), update the index entry.

The index is written at the end of the pass and every 200 compiles. **Phase 2** (the calling thread): `sceGxmShaderPatcherRegisterProgram`
for every program (1.1 ms for 1,584), keeps the patcher for the lazy fragment programs, releases the compiler (11.5).
`BuildShaderPrograms` returns progress 0..1 (1.0 = built and registered, -1.0 = no inputs / failure, as the original's failure
value). The 16-bit `mask` is not understood (`INTERFACE.md` open question 9): 0 only reports progress, any other value builds
everything.

Per-request outcome and timings: `shaders::Request(i)`; per program: `shaders::Program(i)`; counters: `shaders::Stats()`.
`Config::journalPath` makes the library append one line per request the moment it is done (the sample uses it, so a crash loses
at most the request in flight): `id, VS|PS, verdict, origin (compiled|cache|index), body sha1, full sha1, text length, translate
us, compile us, load us, gxp bytes, warnings, newlib arena KiB, program index, key, error`.

#### StartShaderCompileThread

`INTERFACE.md` (established) says the original starts a worker thread; what it runs is an inference ("`BuildShaderPrograms`-style
loading"); the argument's meaning is unknown. Choice made: a **one-shot worker running phase 1** (translate / cache / compile)
at a priority 8 below the caller, 1 MiB stack (`Config::workerStackKiB`), argument ignored, returns true when the thread is
running or already done. Phase 2 stays on the caller: while the worker runs, `BuildShaderPrograms` returns `0.98 x processed /
selected` without blocking; after it the call registers and returns 1.0. Without a worker, `BuildShaderPrograms` runs phase 1
itself (blocking). Reasons: the patcher and the GXM context are not to be touched from two threads, and the compiler's thread
safety is unknown, so the worker is the only thread that compiles during the pass. In Vita3K the worker compiled the whole set
without a problem; **on a console this is unverified**, and a caller must not compile on another thread while the worker runs
(`Initialize` compiles only the five built-in programs, and these come from the cache after the first boot).

### 11.4 Cache (`ux0:/data/fuelgx/shadercache/`)

* `v_<16 hex>_<vtag>.gxp` / `f_...`: one blob per distinct translated body and stage. 16 hex = first 8 bytes of SHA-1 of the
  body, `vtag` = CRC-32 of `fuelgx-shader|blob1|hlsl2cg-cpp-1|entry=main;O2;fx;warn2;perf;wpos=0.5` (cache format, translator tag,
  compile options). A change of any of these gives other names; old files are not removed (a later clean-up).
* Blob: 64-byte header (`FXGP`, format, stage, program size, meta size, body length, vtag, CRC-32 of the program, full SHA-1 of the
  body, CRC-32 of the meta, compiler tag), the GXP bytes (the file is read into one 16-byte aligned block, the program points
  into it), padding to 4, then the *meta*: the translator manifest as tab-separated text (samplers with units, uniforms with D3D
  registers and struct members, vertex inputs with `ATTRn`, outputs, colour targets). A cached boot therefore has everything the
  translator knew without translating.
* Load checks: size arithmetic, magic, format, stage, vtag, both CRCs, `sceGxmProgramCheck`, the full body hash against the
  request's. A damaged file is logged, **removed**, counted (`cacheBlobsCorrupt`) and rebuilt; a blob made with another
  `libshacccg.suprx` (compiler tag = CRC of path and size of the module file, found without loading it) is a miss and replaced.
  Tested by truncating, bit-flipping, emptying and deleting blobs: all rebuilt, the run passed.
* Writes: `<name>.tmp` then remove and `sceIoRename`, so a power cut leaves the old file or the new one. Stray `.tmp` files are
  ignored (not cleaned yet).
* `index.txt`: text, written the same way. Header (`fuelgx-shader-index 1`, `stamp`, `compiler`, `requests`) and one line per
  request: id, verdict (`o`k, `m` two colour, `c`ompile failed, `t`ranslate failed), blob name, body SHA-1, full SHA-1. The
  *stamp* is SHA-1 over `requests.tsv`, every shader file (name, size, bytes) and the version tags (`fuelgx-stamp-4`, raised for each of these rules, so an old index is not used): if the user changes a source,
  the request table, or the options, the index is ignored and every request is translated again (blobs are still found by body
  hash). A failure verdict is kept until then ("delete the folder to retry").
* Built-in programs (clear, draw2d: 5) use the same blobs through `CompileOrLoad` / `ShaderCacheLoad` / `ShaderCacheStore`
  (key = SHA-1 of the Cg text), no longer stubs.

#### Mip LOD bias in the pixel shader (emulator only)

Vita3K ignores `sceGxmTextureSetLodBias`, also with `MVK_CONFIG_USE_METAL_PRIVATE_API=1`, so every texture that retail samples with
a bias of -1 to -3 is blurred there. When `ux0:/data/fuelgx/shader_lod_bias.flag` exists (`sb::ShaderLodBias()`, read once, one log
line "mip LOD bias: ..."), the translator turns `tex2D(S, uv)` of the material samplers, `sRadiosityMap` and `sBumpMap0..2` into a
`tex2Dbias` with the uniform `fuelLodBias_<S>`; `Draw` fills it from the `SamplerState::lodBias` that the control words use otherwise,
and `BindFragmentTexture` sets no bias. Shadow maps, light buffer, cube maps and post effects are not touched. The version tag gets
the suffix `|lodbias|cubestrip`, the index is `index_lodbias.txt` and the pack `shadercache_lodbias.pack`, so both variants stay in the cache.
`tools/run_refviews.sh` and `tools/run_vita3k.sh -a fuel_ingame` create the flag and remove it at the end
(`FUEL_SHADER_LOD_BIAS=0` leaves it out). Not for the console: such a fetch cannot be prefetched.
The programs of `src/fast_shaders` have the bias too since 28 December (`BiasInProgram`), so ground, plants and objects of Performance and Quality
are as sharp in Vita3K as on the console. Only the pixel halves in this mode change; their files are called `s....._b_...`. The console
keeps its names and texts. Contrast from pixel to pixel over the brightness at 22:00, Quality:

| place | before | now | console |
|---|---|---|---|
| Crater Lake, way in the beam | .068 | .129 | .137 |
| Crater Lake, ground right of the car | .047 | .132 | .130 |
| Crater Lake, grass in the beam | .183 | .248 | .251 |
| first camp west, ground ahead | .089 | .132 | .138 |
| first camp west, ground right of the car | .104 | .164 | .154 |

Pictures of Performance and Quality from before that day are too soft on the ground and show tufts of grass as lumps.

**Far lattices drawn solid** (the mast at the Salt Lake camp, 200 m away, looked into on 2026-12-28; nothing changed). The port follows
the original: its trace draws every object with `ALPHAREF` 0 (only plants with 128, 0x00858810), mip bias -1 and the nearest level, and the part
drawn at that distance is the right one. In the picture `06532496` (128 x 128) alpha above 0 covers 25 to 39 % of the levels 0 to 3, but 66 %
of level 4: with threshold 0 the holes close there. The PC pictures have about twice the resolution and so take the level before it.
With a bias of -2 as a trial the port shows the lattice as the PC does. A repair would be a deliberate difference: one level finer for the
diffuse picture of alpha tested objects. No pass and no program more, but more texture reads for these objects and more flicker in motion.

The same mode turns `sGlobalCube` into a `sampler2D` with the six faces one below the other
(`hlsl2cg::Options::cube_strip_samplers`), see `LIGHTING.md`, reflections.

### 11.5 The compiler: stay loaded or not

Measured in the emulator (full run):

| | |
|---|---|
| module memory (segments of `libshacccg.suprx`) | 3,067 KiB |
| heap during compiles | arena peak 13,436 KiB against 12,100 KiB for the cached boot that holds the same tables: about 1.3 MiB transient. No growth per compile beyond the retained tables was visible (arena in KiB by compile number: 3,668 at the 1st, 6,620 at the 159th, 9,524 at the 397th and 793rd, 13,208 at the 1,584th, tracking the number of programs kept; in-use peak 12,050 KiB at first boot against an arena of 12,100 KiB cached) |
| chunking | not needed: 1,584 compiles in one process, 160 MiB heap (`_newlib_heap_size_user`), `cg_batch`'s restarts were not required here. `Config::maxCompiles` exists (the sample relaunches on `out/CHUNK`) in case a console shows growth |
| after `fuelgx_cg_release` | a later compile works (module not unloaded; allocator and callbacks are set up again): 138 ms for a small pixel program after the release |

Decisions made:

1. **Load lazily**, at the first compile (`fuelgx_cg_init` only logs that there is no `libshacccg.suprx`; without one the game runs
   on the shipped packs, 11.11). A boot whose programs are all cached never loads the module (measured: pass 2 and the
   cold boot: `compiler loaded 0`; `backend_boot` after the first run: no load line).
2. **Release after a pass that compiled something** (`Config::releaseCompilerAfterBuild`, default true), and reload on demand
   (a variant added by an update, `RecompileRequest`). Whether `sceShaccCgReleaseCompiler` returns memory to the process cannot
   be seen through `mallinfo` (newlib does not shrink the arena); it does not unload the module. Not verifiable here.
3. The compiler is therefore not "stay loaded": it costs ~3 MiB plus ~1.3 MiB transient and is needed only on the first boot or
   after a cache invalidation.

### 11.6 Fragment-program variants

`shaders::GetFragmentProgram(pixelProgram, vertexProgram, variant)` with `variant` = `FragmentVariantIndex(...)` (20 values: 5
blend states x 4 colour masks): created on first use with `sceGxmShaderPatcherCreateFragmentProgram` (output format UCHAR4, no
multisample, blend info from `MakeBlendInfo`), linked to the given vertex program, cached by (pixel, vertex, variant) until the
renderer is shut down. Vertex programs (`SceGxmVertexProgram`) are **not** created: they need the vertex declarations, which are
not decoded (`decls.tsv` has only addresses); the manifest's vertex inputs (`ATTRn` names and usages) are kept per program for
that step. The patcher blocks were raised from 64 KiB to 512 KiB (buffer, vertex USSE, fragment USSE); 800 variant programs
were created without error. Whether that is enough for the game's real variant set is open.

### 11.7 Uniform mapping (`ProgramInfo::params`)

For every program: each `sceGxmProgram` parameter (name, category, components, array size, resource index) joined with the
translator manifest (D3D register and vec4 count where the name matches, `struct.member` names resolved) and with
`layout.h` (`layoutField` = index into `kFragmentFields`, `kFragmentFieldCount` = `gAlphaTest`, +1 = `gColorCorrection`;
`layoutFieldMask` per program). Also per program: `usesVertexC` / `cVec4` (the register array `c`), sampler names and units,
colour targets. Sample output: `programs.tsv`; the check script prints a histogram of the uniform names.

Findings (full run):

* **No pixel program names a `layout.h` field**: the translated programs use the HLSL names (`gMaterial.*`, `gDLight.*`,
  `gOmni0..4.*`, `gShadowMatrices.Slices.Mat`, `gViewportScaleOffset`, `gDSky*`, ...; 58 distinct names in the 1,085 pixel
  programs); `layout.h` has the original record field names (`Mtl`, `LightDirs`, `Omni`, ...) that are guesses. A table from HLSL
  name to field is the missing piece (built in wave B3, section 12.1); `SetFragmentUniformName(slot, name)` takes one name per field, whereas the compiler names
  struct members separately (`gMaterial.Emissive`), so one field can need several parameters. That table is not guessed here.
* The compiler **drops unused uniforms and struct members** (e.g. only `gMaterial.Emissive` and `.Specular` of the five members
  survive in most programs): lookups must tolerate a miss (as `UploadUniformsForDraw` already does).
* All 499 vertex programs declare `c` with 253 vec4 (`d3dRegister` 0, `d3dVec4` 253): the register use of a vertex program is
  not narrowed (that needs the translator change of `STATE_MAPPING.md` 11(b)). Register ranges per layout slot can therefore only
  be stated as "all of `c`".
* Samplers: manifest order and units are stored; the compiled sampler parameters carry the unit as resource index.

### 11.8 Sample and checks

`samples/backend_shaders` (VPK `FBSH00001`, 160 MiB heap): launch = pass 1 (Initialize, `StartShaderCompileThread`, poll
`BuildShaderPrograms`, fragment-variant probe, compile-after-release probe, parameter dump) then pass 2 (shutdown, new renderer,
build from the cache). `ux0:data/fuelgx_shaders/config.txt` options: `stride`, `thread`, `chunk`, `fragtest`, `pass2`, `release`.
Results in `ux0:data/fuelgx_shaders/out/`: `pass1.tsv`, `pass2.tsv`, `programs.tsv`, `summaries.txt`, markers `DONE`/`CHUNK`/`ERROR`.

`tools/check_backend_shaders.py` (also `tools/run_vita3k.sh -a backend_shaders -- <options>`) stages the data, runs and relaunches the emulator
(stall / crash / chunk handling as `cg_batch.py`, optional `--lock` for the shared lock directory), and checks (a) to (d) as listed
in 11.1. Options: `--stride N` (development subset), `--chunk N`, `--no-thread`, `--cold-boot`, `--keep-cache`, `--regroup`.
Full run: about 12 minutes.

### 11.9 Status per virtual

| Virtual | State |
|---|---|
| `BuildShaderPrograms` (68) | implemented (progress / -1.0); `mask` ignored beyond zero / nonzero; Vita3K only |
| `StartShaderCompileThread` (70) | implemented as a one-shot phase-1 worker; argument ignored; Vita3K only |
| cache hooks `ShaderCacheLoad/Store`, `CompileOrLoad` | implemented (blob format above) |
| `fuelgx_cg_init` / `fuelgx_cg_release` | changed meaning: lazy load, release is a no-op if never loaded |

`UploadUniformsForDraw` is called by the quad pool and the 3D self-test with their own built-in programs, and by `gameshader::Draw` with the programs built here (section 12).

### 11.10 Unsure points

1. Compile time on a Vita is unmeasured. The emulator runs the real compiler under a JIT on a fast desktop core; a 444 MHz
   Cortex-A9 may be one to two orders of magnitude slower, which would make the first boot hours, not minutes. If so: compile
   an eager subset first (technique table gives the 2D / UI set), the rest in the background; the worker and `maxCompiles` are
   the hooks.
2. Compiler and patcher thread safety on a console (11.3).
3. What `mask` and the argument of `StartShaderCompileThread` mean; what the original's float result is (progress is a guess).
4. Patcher memory for the real variant count; the 512 KiB blocks are a guess backed by 800 test programs.
5. Memory of the program table: about 7.6 KiB per program (whole blob image kept alive because the program points into it, plus
   manifest strings and parameter lists): about 11.8 MiB for 1,584 programs. Could be trimmed (drop manifest strings after the mapping
   is built; load programs lazily by technique); a decision for when the Vita memory budget is known.
6. The compiler identity used for cache invalidation is the size of `libshacccg.suprx` (and its path), not its version string
   (reading that needs the module loaded).
7. Cached failure verdicts and stray `.tmp` files are not cleaned up automatically.
8. The 49 versus 19 two-colour count (11.1). If the 30 `COLOR1`-input programs should be dropped as well, that is a different rule.

### 11.11 Shipped packs

A release carries every program ready-made (decided 2026-12-25), in `data/shaders/`: `shadercache.pack` (1,584 programs),
`shadervariants.pack` (8,028: the variants of Performance and Quality and the built-in ones), `index.txt`, `usedshaders.txt` (optional) and
`shaders.txt` (program version, counts, checksums, compiler). 25.0 MiB on 28 December. They are never committed to this repository.

**In the VPK** (decided 2026-12-27: copying the game and installing the VPK is all a player does). `samples/fuel_ingame/CMakeLists.txt` packs them as `app0:shaders/` when
`FUEL_SHADERS_DIR` (default `data/shaders`) has them, and `data/shaderlib/` as `app0:shaderlib/` always. Every file is looked up in the
package first and then on the card (`src/shader_places.h`): after an update the programs of the new VPK count, whatever an older version left
in `ux0:data/fuelgx/shadercache/`. The card's pack and single files hold what the console compiled itself: for another edition of the
game, or for a VPK without programs. Both variant packs stay open during the game and are opened again when a suspend closed them. Files
a computer adds to a folder (`._base.vhl`, `.DS_Store`, `Thumbs.db`) are not read as shader sources.

**Before a change of the shaders is merged**: `tools/prebuild_shaders.sh` has to end with exit code 0. It ends with 1 and "some programs cannot
be built" when one program of the list does not compile, and with 4 when it stopped at the limit of `-p` before the end. Pictures and smoke runs in the emulator do not show that: they use the emulator
mode, compiled at level 2, while the console's programs are compiled at level 3, which needs more registers. A program that has too few
registers at level 3 is made at level 2 (log: `made at level 2`); on 28 December these were 24 (night, four bones, shadow map).

**To renew the whole set after a change**, one command: `tools/renew_shader_set.sh OUTDIR [USEDSHADERS.TXT ...]`, then build the VPK with
`-DFUEL_SHADERS_DIR=OUTDIR`. With few new programs that takes 4 to 5 minutes (27 December: 97 to compile, 267 s, half of
it the build); each new program costs about half a second, so a set from nothing (10,051 variants, 1,584 programs) takes about an hour and a
half. What is compiled stays in the emulator's cache, also when the run is stopped. The names carry the options of the console (`so800082_...`): a list from the
emulator mode (`so800080_...`, without the compiler's optimisation) names other files for the same programs. It is these two steps: `tools/prebuild_shaders.sh` to the end (console mode, no `-l`), which also writes
`shadervariants_release.txt`, then `tools/make_release_shaders.py` (output in `~/Projects/vita3k/runs/release-prep/shaders/`,
or `--out`; `--compiler FILE` names the compiler in `shaders.txt`).

- **Not bound to a machine.** The program version (`VersionTag`) depends only on the blob format, the translator and the
  compile options. The compiler identity (`CgIdentityTag`, path and size of the module) does depend on the console, so
  the release tool sets it to 0 in both packs, in every blob and in the index, which every console accepts.
- **Original is left out** (2,058 programs, about 5.5 MiB). The menu does not offer it; only `perf.cfg` and automated runs
  select it, and those need the compiler.
- **Which ones to read early.** The variants are read one by one when a draw first asks for them, 5.5 to 9 ms each on the console. The game
  notes them in `ux0:data/fuelgx/usedshaders.txt` (`include/fuelgx/used_shaders.h`): quality setting, key, name of the
  program, no program text. The next launch reads the ones of its setting at the end of loading (`LoadUsedVariants`), and
  after a change of the setting behind the next black screen. At most 1,000 for a setting; unknown names and broken lines
  are passed over; more than 256 KiB is not ours and starts again. A list `usedshaders.txt` beside the packs is read as well, so a
  release can bring one for the first launch: `tools/make_release_shaders.py --used FILE...` makes it from the lists of a
  tour **on the console**, because Vita3K asks for other variants (`VariantMask`). The tool leaves out names that no program has any more.
  `tools/check_used_shaders.py PACKDIR LIST...` compares the list with those of tours; `renew_shader_set.sh` (exit 3) and the configuration of a VPK with
  packs (a CMake warning) do it with every list under `FUEL_USED_LISTS`. On 28 December the list lacked 83 programs of Performance and 61 of Quality.
- **One that is not on the list** used to stop the picture. On the console (28 December) that was 6 ms from a pack, but 428 to 445 ms for a program in a
  file of its own, up to six in one picture (2.6 s): a console with the compiler and an older pack keeps new programs as files in
  `shadercache/`, and with thousands of files there the card is searched through for each name. The program itself is a few KiB. Now a thread
  of its own reads it (`include/fuelgx/late_reads.h`, `SetLateReads`), and the draws that need it are left out of the pictures until it is there. The original
  program cannot stand in: it writes no finished colours for the display. Behind a black screen, in a camp and in the poses of the
  tests the pictures still wait. Programs in files of their own come one after the other, so many at once take seconds to appear; the packs of a release
  hold every program, there it is one or two pictures. `SHADERS LATE` in the log after a drive names the longest read; `lateshaders 0` waits as before.
- **Without the compiler**, the start checks that both packs are whole and of this program version, and once that every
  program the two presets can ask for is there (the pass is remembered in `shadercheck.txt` until the program, the packs or
  the game's shader files change). If not, a system message says what to copy, and the game ends. The check looks up names
  and reads no program. It took 12 to 14 s because it asked for each of 3,661 pairs of programs under each of some 150 settings;
  now it asks once for each of 172 kinds of pairs, 0.4 s in Vita3K and 2.2 s on the console, with the same answer. Should it take longer than 3 s,
  a message with a bar stands on the screen. It does not find a program that is there but damaged: that one's checksum is
  compared when a draw first asks for it.
- **With the compiler** nothing is checked: what is missing is compiled when a draw asks for it.
- **With the compiler and other shader files than the packs were made from**, the start makes everything that check would miss,
  behind a message with a bar that counts: step 1 the programs of the requests, step 2 the variants of Performance and Quality.
  Nothing has to be confirmed. Each program is kept at once; the note `ux0:data/fuelgx/shaderbuild.txt` stays until the end is
  reached, so a start after a stop goes on (`ShowWhile` in `src/vita_notice.cpp`: the work on its own thread, the message on the
  renderer's display buffer). Done once from start to end in Vita3K with one changed number in
  `decal.phl`: 14 files to compile, stopped in step 2, finished by the next start, which went on into the film.
- **Names and the game's own files.** A program is named after the SHA-1 of the Cg text translated from the player's
  `shaders/` folder, plus the program version; a variant adds its key. A retail version with other shader files gets other
  names for the files that differ: those are missing in the pack (compiled when the compiler is there, the message
  otherwise). Whether the game's files are the ones the packs were made from is known at once from the stamp in
  `index.txt` (`RequestIndexFits`), so without the compiler the game says it
  and ends before anything is translated.

**Trying the packs on a console that has the compiler**, without touching its shader cache or the module: create the file
`ux0:data/fuelgx/packtest.flag`. The program then acts as if there were no `libshacccg.suprx` and uses the folder `ux0:data/fuelgx/packtest/` instead of
`shadercache/`; with the packs in the VPK it may be missing. `usedshaders.txt` and `shadercheck.txt` are kept in that folder too, and the music pack is
the one of the VPK. In `ux0:data/fuelgx/log.txt`: `shader check: 0 programs missing` on the first start, `pack hit`, no `shader MISS`. Afterwards remove the
flag and the folder. The steps: [CONSOLE_TESTING](CONSOLE_TESTING.md), "A first start of the whole VPK".

### 11.12 Reading a compiled program

`tools/gxptool.py` shows on a computer what Sony's compiler made of a shader, without the emulator. It takes a `.gxp` of the shader cache or a
program of a pack (a part of the name is enough) and fetches and builds gxptool of [VitaGX](https://github.com/Code-Grub/VitaGX) on the first call:

```sh
tools/gxptool.py disasm data/shaders/shadervariants.pack:sg00082_dde505a7   # the instructions
tools/gxptool.py dump   data/shaders/shadervariants.pack:sg00082_dde505a7   # header and tables, with the two instruction counts
```

- **Two programs are in every file.** `.secondary` comes first in the listing and runs once per draw (it prepares constants);
  `.primary` runs for every pixel or vertex. Only `primary_instr_count` says what a pixel costs, and it counts instructions, not time:
  the console has the last word.
- It disassembled 3,619 of 3,644 programs of the release packs (every third one, 29 December). `eval` and `evalcmp`, which run a program on
  the computer, refuse most of ours.

Found with it on 29 December, so that nobody has to try again:

- **`half` inputs are read at 16 bits already.** The semantics `TEXCOORDn_HALF` are rejected by the compiler (36 of 36 fast pixel programs) and
  not needed. Of the 70 instructions per pixel of a fast mesh program (median) 0.8 on average convert to 16 bits, of the ground's 47 0.9.
- **VitaGX's own compiler, vcg, is no replacement for Sony's here.** It compiles 45 of the 1,603 translated texts (structs inside
  structs are missing) and 4,560 of 4,656 fast pixel programs, all of them longer, by 38 % in the median: it computes `half` as `float`.

## 12. Drawing with the translated programs (wave B3, Vita3K only)

Status: implemented and run in Vita3K only (no console). "Observed" below means seen in a window capture or a log of `backend_gameshader`;
INFERENCE and UNSURE were not seen. Nothing of the game's data (shader text, translated text, compiled programs) is in the repository;
the sample reads the user's `ux0:data/fuel/` and the cache of `backend_shaders` (`ux0:data/fuelgx/shadercache/`). Code:
`include/fuelgx/gxm_gameshader.h` (API), `src/gxm_gamenames.cpp` (name table, the 32 vertex declarations), `src/gxm_drawgame.cpp`
(selection, vertex-program cache, `gameshader::Draw`), `samples/backend_gameshader/`, `tools/check_backend_gameshader.py`.

### 12.1 Name table

`UploadUniformsForDraw` serves built-in and translated programs. For a translated pixel program every uniform parameter whose name is
in the table (`FindGameUniform`) is packed from the dense fragment block that `GatherFragmentUniforms` builds (`kFragmentFields` order,
99 vec4 + alpha test + colour correction) with the shape the Cg type needs (copy, one float3 per element, or transpose of a D3D column
matrix). Vertex programs have one uniform, `c` (the register array). Counts over all 1,584 cached programs (499 vertex, 1,085 pixel; the
19 distinct two-colour pixel programs are not built):

| category | distinct names | mapped | mapped, no data | unmapped |
|---|---:|---:|---:|---:|
| uniform (incl. `c` and `gAlphaTest`) | 62 | 53 | 9 | 0 |
| sampler | 30 | 30 | 0 | 0 |
| vertex attribute | 57 | 57 | 0 | 0 |

In wave B4, disassembly of `0x00875DB0` (`PShaderDecl_Z::ShaderDecl_Z_vftable_2` in `libfuel.obj`) established the exact binary
constant-table and sampler-table mapping for every pixel-shader record offset (`+0x164..+0x290`), replacing earlier inference and leaving
**0 unmapped uniforms and 0 unmapped samplers**:
* Slot-32 and post-process uniforms: `gToneMapping` (`+0x268`), `gHDRSettings` (`+0x26C`), `gBloom` (`+0x270`), `gBlueShift` (`+0x274`),
  `gTintLerp` (`+0x278`), `gGlobalWetness` (`+0x27C`, scalar in `.x`), `gMotionBlurSettings0` (`+0x284`), `gMotionBlurSettings1`
  (`+0x288`), `gESMSettings` (`+0x25C`), and `gViewRotMatrix` (`+0x218`, slot 2 transpose 3 vec4) are all `Mapped`.
* Mapped without data (9): `gSampleOffsetWeight` (`+0x264`, filled only by `0x008562C0` blur passes, reads 0) and the 8 `gOmni3.*` /
  `gOmni4.*` members (`0x00875DB0` loops `gOmni%d` for `0..2` only, so `gOmni3` and `gOmni4` were never uploaded in D3D9 either).
* `gAlphaTest` is emitted in every single-colour pixel wrapper (1,085 compiled pixel programs) and uploaded directly by
  `UploadUniformsForDraw` from `MakeAlphaTest(packedFlags)`.
* Material samplers (`material + 0x9C + 4 * param` in `0x00875DB0`): `0` `sDiffuse` (plus `+0x1C4` `sDiffuseShadowMap`), `1` `sEnvmap`
  (correcting the earlier slot-2 guess), `2` `sOcclusion`, `3` `sNormal`, `4` `sSpecular`, `5` `sNormalLocal`, `6` `sDirt`, `7`
  `sAddNormalLocal`. Named samplers: `+0x1B0` `sScreenCopy`, `+0x1B4` `sShrinkedScreenCopy`, `+0x1B8` `sRadiosityMap` (`+0x3C5DC/D8`),
  `+0x1BC` `sRenderTarget` (`ScreenCopy` point+mirror), `+0x1C0` `sShadowMap` (`+0x3C5E0` / shadow atlas), `+0x1C8` `sGlobalCube`,
  `+0x1D0` `sZBuffer`, `+0x1D4` `sGBuffer0`, `+0x1E4` `sLightBuffer`, `+0x1E8[0..2]` `sProjSpotMap0..2` (loop bound 3; `3..4` are dead
  in `0x00875DB0`), `+0x1F4[0..2]` `sBumpMap0..2`, plus fixed `s0..s4` bound directly by `0x008562C0` / `0x00878280`.
The vertex material is not a named uniform: the vertex programs read registers of `c` (diffuse `c58`, emissive `c59`, light block
`c63..c66`), filled from state slots 13 and 14.

### 12.2 Vertex attribute mapping

Each compiled vertex attribute (`i.position`, `i_in.color`, `morph_d0`, ...) is matched by suffix to a manifest `I` line (HLSL semantic and
index, type, `ATTRn`); the semantic is matched to the element of the technique's declaration with the same usage and usage index; the
element's D3D type becomes the GXM format, offset and stream. All 57 distinct attribute names have a manifest entry. The 32 declarations
are the `D3DVERTEXELEMENT9` arrays read from the data section of the original binary (`libfuel.obj`) in `shaderlib/decls.tsv` order, which
is the order of the technique table's declaration index. Stride of a stream = end of its last element rounded up to 4 (INFERENCE: the
original takes it from the mesh's vertex buffer; matches the two sizes the notes give, Vertex2D 24 and quad pool 40). Type mapping:
FLOAT1..4 to F32, D3DCOLOR and UBYTE4N to U8N x4, UBYTE4 to U8 x4, SHORT2/4 to S16, SHORT2N/4N to S16N, FLOAT16_2/4 to F16; UDEC3, DEC3N
and USHORT*N have no mapping (no declaration uses them: 0 `UnsupportedFormat` in the coverage pass). Coverage over the technique table is
in 12.4: 3,664 of 3,922 triples map completely; 258 do not, because the technique's declaration lacks an input of its vertex program
(POSITION1 = the tangent, 256 times in the shadow and morph declarations 1 and 11 with `scat_mesh` normal / dirt programs; COLOR0 twice in
declaration 10). Direct3D 9 feeds zero for such an input; GXM cannot read an attribute without a stream, so these are skipped, not drawn.
A missing w of a float3 position fed to a float4 input is assumed to be 1 (the sample's lit pair and the 2D pair draw correctly with it).

**D3DCOLOR.** D3D9 delivers a `D3DDECLTYPE_D3DCOLOR` attribute (dword 0xAARRGGBB, memory bytes B, G, R, A; `0x004ADA20` in
`D3DTnL_Renderer_E3.cpp` packs byte0 = B, byte2 = R) to the shader as (r, g, b, a). GXM delivers the memory bytes as (x, y, z, w) =
(B, G, R, A) and has no attribute swizzle. Declarations 0, 1, 2, 3 ... use D3DCOLOR for the tangent (POSITION1), the normal and the
vertex colour; the programs are shared between declarations (declaration 25 has COLOR0 as D3DCOLOR, declaration 7 as float4), so the
translated programs cannot swizzle. Decision: the data is converted. `gameshader::SwapD3dColorElements(decl, stream, data, count)` swaps
bytes 0 and 2 of every D3DCOLOR element in place; it must run once over each vertex buffer written in the engine's layout before the
buffer is drawn; the sample writes true D3DCOLOR vertices and calls it. The 2D path of the library does it in its vertex program
(`.bgra`, `gxm_draw2d.cpp`). Where the engine adaptor calls it is open. Host / Vita3K: the lit sphere (declaration 0, D3DCOLOR normal)
lights correctly after the conversion in the same positions as before (the sample used to write the bytes in GXM read order).

### 12.3 Program selection as the original does it

Sources: `D3DTnL_Renderer_P2.cpp` 0x00854FF0 (the pass builder), `D3DTnL_Renderer_Q1.cpp` 0x008560C0 and 0x008598D0 (variant remap and
technique lookup), `SHADER_LIBRARY.md` (technique table). Implemented in `gameshader::SelectTechnique`.

* key = (variant, shaderId, kind, flags & 0x1F, mask).
* mask = ((u16 +0xE38 | material bits (+0x44 & 0x1FF, or 1 when there is no material)) & u16 +0xE3A) & ~global 0x00A65884. The two renderer
  words are not produced anywhere in this library; the sample takes +0xE38 = 0 and +0xE3A = 0xFFFF, which gives mask 1 for a material
  without bits. With the defaults 0xFFFF / 0xFFFF the mask is 0xFFFF and no technique is found (seen).
* variant = `RemapVariant(item byte +8)`: with zero renderer settings 0 -> 1, 2 -> 3, 4 -> 1, 5 -> 1, 7 -> 6 (selectors 0..7 give v1 v1 v3 v3
  v1 v1 v6 v6, printed by the sample). The three settings (+0x3C5D8/DC/E0) are not understood and are 0.
* kind: 0 becomes 3 when lights are present; the override +0x3C618 replaces it; override 7 with material flag 0x1000 draws nothing; shader
  id 0x2E never has a technique. A technique has up to 3 passes; for kind 3 the count is capped by the light count (2-3 lights: at most 2,
  4-5: at most 3, else 1).
* fragment variant = `FragmentVariantIndex(blend, mode, packedFlags)` (5 blend states x 4 colour masks).

Pairs the sample uses (checked in the log): 2D: selector 0, shader 16, kind 0 -> `base#vh_2d#` + `base#ph_2d#`, declaration 25 (Vertex2D). Lit
mesh: selector 2, shader 0, kind 0 -> `mesh#vh_base#bVLight` + `base#ph_base#bGouraud#bOmni#bVLight`, declaration 0 (VertexND).

### 12.4 Coverage pass

One draw per distinct (vertex program, pixel program, declaration) triple of the technique table, default state, a 4-vertex quad whose
POSITION0 is set and everything else zero, default white 2D texture and cube map for unbound samplers (`GAMESHADER COVERAGE`,
`out/coverage.tsv`). "Without a GXM error" says nothing about the picture.

| | count |
|---|---:|
| techniques / passes | 17,093 / 20,293 |
| passes without a program (two-colour pixel programs) | 3,240 (skipped) |
| distinct (vs, ps, decl) triples / distinct (vs, ps) pairs | 3,922 / 3,793 |
| triples drawn without a GXM or library error | 3,664 |
| triples with an error | 0 |
| triples skipped, declaration lacks a vertex input | 258 (POSITION1 in decl 1: 32, decl 11: 224; COLOR0 in decl 10: 2) |
| vertex programs / fragment programs created | 468 / 3,567 |
| drawn triples whose pixel program has uniforms the table does not feed | 0 (wave B3 before `0x00875DB0`: 59) |
| drawn triples with mapped-but-no-data uniforms | 44 (`gSampleOffsetWeight` and dead `gOmni3..4`) |
| drawn triples with a sampler left unbound | 0 (unbound samplers get the default texture) |

The patcher did not run out of memory with 3,567 fragment and 468 vertex programs alive; Vita3K finished the pass (nothing about a console's
memory). These numbers were taken before the scalar-first overloads of section 2; the rerun after the cache rebuild (same numbers) is in 12.7.

### 12.5 Pictures (window capture, Vita3K)

Scene: camera world translation (0, 0, -4), yScale 2 (focal length 544 px), one unit sphere (48 x 32) at the origin, 2D quad at (40..240)^2
px, clear grey 0.35, back buffer scene opened by the sample. Only matrices, light, material and fog are set through the interface. Probes
and relative checks are in `tools/check_backend_gameshader.py`. Phases: `lit_a`, `lit_b`, `lit_c`, `mat_dim`, `mat_dr` / `mat_dg` / `mat_db`
(diffuse per channel), `mat_er` / `mat_eg` / `mat_eb` (emissive per channel), `fog_on`.

* position and silhouette: radius predicted as 140.5 px (544 * 1 / sqrt(15)); probes at 130 px inside and 153 px outside, four directions;
  the 2D quad lands on the requested pixels.
* texture orientation: 2x2 texture red / green over blue / white appears in that order on the quad; sphere texture white over yellow with
  v = 0 at the +Y pole shows white above, yellow below.
* light direction (the vector is "toward the light"): toward the camera lights the front, away gives ambient only, +x lights the right side.
* diffuse scale 0.4 -> 0.2 darkens the front; fog (blue, switch on) shifts the sphere to blue.
* material colour per channel: see 12.7 (the bug of the first run and its cause, section 2 scalar-first intrinsics).
* alpha test (`alpha_test`, wave B4, 9/9 probes): 3x3 matrix of texel alphas (0, 64, 255) against `kAlphaTestOff` (all 3 draw), default
  `ALPHAREF = 0` (0 discarded, 64 and 255 draw), and `kAlphaRef80` (`ALPHAREF = 128`: 0 and 64 discarded, 255 draws).
* queued 3D mixed frame (`queued_3d`, wave B4, 4/4 probes): 100% queued frame (`RenderAndPresent` + `Virtual5`, 0 `BeginTargetScene` calls
  by the caller, 0 `RunQueues: ending the open scene` warnings) combining a 128x128 off-screen target on viewport 1, deferred back-buffer
  `Clear`, two `0x38`-byte `EngineMesh` spheres queued via `EnqueueDrawItem` with distinct `SetObjectMatrix` and `SetMaterial` (sorted out
  of call order by `RadixSort`, verifying per-item state-block snapshotting at `QueueItem` `+0x58 + 4*slot`), material textures resolved
  through `SetEngineHandleResolver` -> `SlotForBitmap`, raw un-swapped D3DCOLOR normals converted once automatically via
  `EnsureVertexBufferD3dColorSwapped`, and a queued 2D quad sampling the off-screen target.
* bone skinning + vertex morphing (`skinned_mesh`, Stage E1.4, 4/4 probes + relative check): single `Vertex1Blend_Z::GetMorphDecl()` (decl 4) draw displacing 3 spheres via slot-19 `BlendMatPacket_Z` (`c[125..142]`) and slot-28 `MorphConstant_Z` + stream-1 `morph_d0`.
* per-pixel omni spotlighting (`pixel_omni`, Stage E1.4, 4/4 probes + relative check): 2-pass `SetLights` draw (`ph_base:bOmni` red `gOmni0` on left + additive `ph_base_omni:bOmni,bOmni12` blue `gOmni1` on right, dark centre outside both radii).
* post-processing & GXM scene-copy graph (`postfx`, Stage E1.1, 13/13 probes + 2/2 relative checks): 100% queued `0x008562C0` frame rendering 3 spheres into `kTargetMain` (`T03` with shared S8D24 depth), `0x0E` stencil setup/reset, `0x10` GPU blits to `T04` (`ScreenCopy`) and `T05` (`ShrunkCopy`), `0x17` separable `fx.phl` Gaussian bloom (`ph_hdrbloominit` + H/V `ph_hdrbloom` via `gSampleOffsetWeight` on `T11` A/B) and `ph_tonemapping` composite with slot-32 `gTintLerp`, plus smoke verification of `ph_lumlogavg`, `ph_lumavg` and `fx_blur.phl#ph_motionblur` (`0` unmapped/no-data uniforms, `0` scene-split warnings). Total across all 16 phases: **82 / 82 required checks PASS**, plus **3,922 / 3,922** single-colour triples drawn (`0` skipped, `0` errors) via the zero-stride `{0, 0, 0, 1}` default vertex-attribute stream.

### 12.6 Unsure points

* D3DCOLOR byte order is from the source, the conversion is `SwapD3dColorElements` (12.2); the missing-w default.
* Whether GXM pads `float3` array elements in the default uniform buffer, and the transpose of matrices (D3D registers hold columns; Cg
  `float4x3` compiles to 4 rows of float3): INFERENCE, implemented as one float3 per element / transpose; `gLocalToWorldNormalMatrix` (384
  programs) was drawn without error, no picture depends on it. (The probe of BACKEND.md showed that `c` and its layout are not the cause of
  the material fault.)
* Renderer words +0xE38, +0xE3A and the settings +0x3C5D8/DC/E0 (12.3); slot-32 post-process names and `gOmni3/4` (12.1).
* Alpha test: add a `gAlphaTest` uniform to the translator output or emulate with a discard variant; today `flag::kAlphaTestOff` has no
  effect for translated programs.
* Integration with the original draw queue: `gameshader::Draw` is a direct entry (it uses the open scene of the target table); the queue
  callback gives no context. A queue item would call `SelectTechnique`, then `Draw` per pass.
* The two-colour pixel programs (19 distinct) are not built, so 3,240 technique passes have no program. The vertex input of a declaration
  that does not provide it (258 triples): feed zero through a dummy stream if the engine really draws these.
* `gameshader::Release()` must run after `sceGxmFinish` and before the patcher is destroyed (`Renderer::Shutdown` does it); without the
  finish Vita3K crashed in `PipelineCache::retrieve_pipeline` (seen once, fixed).
* Proposed header changes (not made): `renderer.h` could expose the draw entry through the queue item; `layout.h` has no names for the six
  slot-32 fields.

### 12.7 Material colour per channel: the first run, the cause, the fix

First run (before the fix, Vita3K): diffuse (0.4, 0.05, 0.05) on the lit sphere gave the grey of (0.4, 0.4, 0.4) and emissive (0.5, 0, 0)
turned it white, while fog colour (also a register read) worked per channel. The state block held the right values.

Cause (observed in Vita3K with `backend_uniprobe`, BACKEND.md "Operator probe"): the vertex program ends in
`o.light.xyz = min(c[109].z, o.light.xyz)` (scalar, float3). SceShaccCg compiles a call with a scalar first argument and a float3 later
argument as the scalar overload with the vector cut to its x component and splats the result: all three channels get channel x of the
lit colour, so (0.4, 0.05, 0.05) becomes grey 0.4 x light and emissive 0.5 in x alone gives white after the pixel program's `* 2`.
Evidence: the probe draws tiny vertex programs against reference quads (same fragment path). A plain copy of c58 / c59, a float4 madd
assigned to `.xyz`, and the whole translated lighting expression give per-channel colours (so the register values, the `c` array layout
and the upload are correct); `min(1.0, float3(0.3, 0.6, 0.9))` with no uniform at all gives (77, 77, 77); the same with the scalar spelled as a
float3, or with `min(v, s)`, `clamp(v, s, s)`, `lerp(v, v, s)`, `pow(v, s)`, `scalar - v`, `scalar * v`, or after an exact-match user
overload, is per channel. `max`, `pow`, `step`, `fmod`, `lerp(s, s, v)`, `smoothstep(s, s, v)` and `clamp(s, v, v)` with leading scalars show
the same fault (11 "unfixed" probes differ; 24 required probes match). The picture cannot tell the compiler's front end from Vita3K's
recompilation of its output.

What else it touches: any translated program that calls one of these intrinsics with a leading scalar and a vector. In the vertex
programs that is the omni lighting (`facing.xyz = max(c.x, facing.xyz)`, `cutoff.xyz = max(c.x, c.z - cutoff.xyz)`) and the final light
clamp of every vertex-lit program; fog (`clamp(dot, c.x, c.z)`, scalars) and the matrices are not affected. 2,127 of the 2,960
requests' texts use at least one of the nine words (an upper bound: the translator has no types, so the number of actual scalar-first
call sites with a vector was not counted). The built-in test programs of the library do not use the form (`max(0.0, dot())` is scalar).

Fix: section 2 (scalar-first intrinsics): both translators emit exact-match overloads. Because the translated text changed, the shader
cache was rebuilt in full once (`backend_shaders`, 1 launch, 705 s in Vita3K: translation 114.6 s, compile 581.3 s; 1,584 programs
compiled, 0 translate or compile failures, 2,960 of 2,960 translations identical to the Python and the host C++ build, a cached
second boot in 0.75 s). `backend_gameshader` after the rebuild: diffuse per channel (`mat_dr`, `mat_dg`, `mat_db`) and emissive per
channel (`mat_er`, `mat_eg`, `mat_eb`) give red, green and blue on the sphere (e.g. diffuse (0.5, 0.05, 0.05) reads (218, 24, 25)); all 44
required probes and relative checks pass; the coverage pass gives the same numbers as in 12.4.

### 12.8 The complete name table

#### Uniforms

| name | vs programs | ps programs | status | source / note |
|---|---:|---:|---|---|
| `gAlphaTest` | 0 | 1085 | mapped | extra: `MakeAlphaTest(packedFlags)`, uploaded directly by `UploadUniformsForDraw` |
| `gMaterial.Emissive` | 0 | 970 | mapped | Mtl[1]: slot 13 +0x30 + 0x10 * 1 (`0x00875DB0` -> ps+0x224, register c1) |
| `gDLight.Dir` | 0 | 947 | mapped | LightDirs[0]: slot 14 {+0x20,+0x24,+0x28, 0} (`0x00875DB0` -> ps+0x228, register c5) |
| `gDLight.Ambient` | 0 | 936 | mapped | LightDirs[2]: slot 14 {+0x30..+0x3C} |
| `gMaterial.Specular` | 0 | 866 | mapped | Mtl[2]: slot 13 +0x30 + 0x10 * 2 (MaterialSpecular.xyz, w = glossiness, register c2) |
| `gDSkyAmbient` | 0 | 804 | mapped | Light70: slot 14 +0x70 (`0x00875DB0` -> ps+0x238) |
| `gDSkyColor` | 0 | 800 | mapped | Light60: slot 14 +0x60 (`0x00875DB0` -> ps+0x234) |
| `gDSunColor` | 0 | 800 | mapped | LightScatter: slot 14 +0x40 x slot 4 +0x18 (`0x00875DB0` -> ps+0x23C) |
| `gViewportScaleOffset` | 0 | 793 | mapped | ScreenScale: slot 0 {1/w, 1/h, ...} (`0x00875DB0` -> ps+0x28C) |
| `gDSkyDir` | 0 | 780 | mapped | Light50: slot 14 +0x50 (`0x00875DB0` -> ps+0x230) |
| `gGouraudDefault` | 0 | 552 | mapped | Light10: slot 14 +0x10 (`0x00875DB0` -> ps+0x280) |
| `gMaterial.Diffuse` | 0 | 552 | mapped | Mtl[0]: slot 13 +0x30 + 0x10 * 0 (MaterialDiffuse.xyz, w = 1 for additive/subtractive) |
| `c` | 499 | 0 | mapped | vertex register array c[]: state slots (`layout.h` kVertexSlots) |
| `gShadowMatrices.TextureSize` | 0 | 410 | mapped | slot 6 +0x10 + 0x100 (`0x00875DB0` -> ps+0x254, vec4 16 of 17) |
| `gShadowSliceDist` | 0 | 410 | mapped | ShadowConst: constant {17.5, 77.5, 315, 1600} (`0x00875DB0` -> ps+0x258) |
| `gShadowMatrices.Slices[0].Mat` | 0 | 404 | mapped | slot 6 +0x10 + 0x40 * 0 (4 vec4, transpose) |
| `gShadowMatrices.Slices[1].Mat` | 0 | 404 | mapped | slot 6 +0x10 + 0x40 * 1 (4 vec4, transpose) |
| `gShadowMatrices.Slices[2].Mat` | 0 | 404 | mapped | slot 6 +0x10 + 0x40 * 2 (4 vec4, transpose) |
| `gShadowMatrices.Slices[3].Mat` | 0 | 404 | mapped | slot 6 +0x10 + 0x40 * 3 (4 vec4, transpose) |
| `gLocalToWorldNormalMatrix` | 0 | 384 | mapped | MatPosB: slot 12 +0x10 (3 vec4, `0x00875DB0` -> ps+0x214) |
| `gMaterial.FallOff` | 0 | 384 | mapped | Mtl[4]: slot 13 +0x30 + 0x10 * 4 (fresnel perpendicular x, parallel y, register c4) |
| `gDLight.Color` | 0 | 177 | mapped | LightDirs[1]: slot 14 {+0x40,+0x44,+0x48, 1} |
| `gMaterial.Params` | 0 | 120 | mapped | Mtl[3]: slot 13 +0x30 + 0x10 * 3 (w = envmap factor; element 3 = slot 14 +0x6C) |
| `gOmni0.Color` | 0 | 78 | mapped | Omni[0] vec4 3: slot 23 light colour x material diffuse (`0x00875DB0` -> ps+0x240) |
| `gOmni0.Dir` | 0 | 78 | mapped | Omni[0] vec4 1: slot 23 +0x20 |
| `gOmni0.Pos` | 0 | 78 | mapped | Omni[0] vec4 0: slot 23 {+0x10,+0x14,+0x18,+0x3C} |
| `gOmni0.Value` | 0 | 78 | mapped | Omni[0] vec4 2: slot 23 {+0x1C,+0x40,+0x44,+0x48} |
| `gRefraction` | 0 | 16 | mapped | MtlColor: slot 13 {+0x40+0x30, +0x44+0x34, +0x48+0x38, +0x60} (`0x00875DB0` -> ps+0x24C) |
| `gInvProjMatrix` | 0 | 14 | mapped | MatInverse: inverse of slot 3 matrix (`0x00875DB0` -> ps+0x220) |
| `gViewportScaleOffset2` | 0 | 13 | mapped | ScreenScaleAlt: slot 0 words x {1/w, 1/h} (`0x00875DB0` -> ps+0x290) |
| `gGlobalWetness` | 0 | 12 | mapped | ThreadViewport5: {slot 32 +0x60, 0, 0, 0} (`0x00875DB0` -> ps+0x27C, scalar in `.x`) |
| `gWater.Settings0` | 0 | 8 | mapped | Water[0]: slot 10 +0x50 (`0x00875DB0` -> ps+0x260) |
| `gWater.Settings1` | 0 | 8 | mapped | Water[1] |
| `gWater.Settings2` | 0 | 8 | mapped | Water[2] |
| `gWater.Settings3` | 0 | 8 | mapped | Water[3] |
| `gOmni1.Color` | 0 | 6 | mapped | Omni[1] vec4 3: slot 24 light colour x material diffuse |
| `gOmni1.Dir` | 0 | 6 | mapped | Omni[1] vec4 1: slot 24 +0x20 |
| `gOmni1.Pos` | 0 | 6 | mapped | Omni[1] vec4 0: slot 24 {+0x10,+0x14,+0x18,+0x3C} |
| `gOmni1.Value` | 0 | 6 | mapped | Omni[1] vec4 2: slot 24 {+0x1C,+0x40,+0x44,+0x48} |
| `gOmni2.Color` | 0 | 6 | mapped | Omni[2] vec4 3: slot 25 light colour x material diffuse |
| `gOmni2.Dir` | 0 | 6 | mapped | Omni[2] vec4 1: slot 25 +0x20 |
| `gOmni2.Pos` | 0 | 6 | mapped | Omni[2] vec4 0: slot 25 {+0x10,+0x14,+0x18,+0x3C} |
| `gOmni2.Value` | 0 | 6 | mapped | Omni[2] vec4 2: slot 25 {+0x1C,+0x40,+0x44,+0x48} |
| `gOmni3.Color` | 0 | 6 | mapped_no_data | dead in `0x00875DB0` (`gOmni%d` loop is `0..2` only; reads zero in D3D9 too) |
| `gOmni3.Dir` | 0 | 6 | mapped_no_data | same |
| `gOmni3.Pos` | 0 | 6 | mapped_no_data | same |
| `gOmni3.Value` | 0 | 6 | mapped_no_data | same |
| `gOmni4.Color` | 0 | 6 | mapped_no_data | same |
| `gOmni4.Dir` | 0 | 6 | mapped_no_data | same |
| `gOmni4.Pos` | 0 | 6 | mapped_no_data | same |
| `gOmni4.Value` | 0 | 6 | mapped_no_data | same |
| `gSampleOffsetWeight` | 0 | 4 | mapped | RendererBlock: renderer +0x3C61C + 0x488 (16 vec4 -> `float3[16]`, `0x00875DB0` -> ps+0x264; `SetSampleOffsetWeight` / post-FX kernel builders) |
| `gHDRSettings` | 0 | 3 | mapped | ThreadViewport3: slot 32 +0x40 (`0x00875DB0` -> ps+0x26C) |
| `gBloom` | 0 | 2 | mapped | ThreadViewport2: slot 32 +0x30 (`0x00875DB0` -> ps+0x270) |
| `gBlueShift` | 0 | 2 | mapped | ThreadViewport1: slot 32 +0x20 (`0x00875DB0` -> ps+0x274) |
| `gDOmniColor` | 0 | 1 | mapped | DeferredOmni3: slot 11 +0x40 (`0x00875DB0` -> ps+0x20C) |
| `gDOmniDir` | 0 | 1 | mapped | DeferredOmni1: slot 11 +0x20 (`0x00875DB0` -> ps+0x204) |
| `gDOmniPos` | 0 | 1 | mapped | DeferredOmni0: slot 11 +0x10 (`0x00875DB0` -> ps+0x200) |
| `gDOmniValue` | 0 | 1 | mapped | DeferredOmni2: slot 11 +0x30 (`0x00875DB0` -> ps+0x208) |
| `gMotionBlurSettings0` | 0 | 1 | mapped | RendererConstB: renderer +0x3C61C + 0x598 (`0x00875DB0` -> ps+0x284) |
| `gTintLerp` | 0 | 1 | mapped | ThreadViewport4: slot 32 +0x50 (`0x00875DB0` -> ps+0x278) |
| `gToneMapping` | 0 | 1 | mapped | ThreadViewport0: slot 32 +0x10 (`0x00875DB0` -> ps+0x268) |

(Also mapped in `gxm_gamenames.cpp` from `0x00875DB0` though unused by the 1,085 active single-colour pixel programs: `gProjMatrix` -> ps+0x21C, `gDOmniProjMatrix` -> ps+0x210, `gViewRotMatrix` -> ps+0x218, `gESMSettings` -> ps+0x25C, `gMotionBlurSettings1` -> ps+0x288, `gTime` -> ps+0x250, `gCamera` -> ps+0x22C.)

#### Samplers

| name | vs programs | ps programs | status | source / note |
|---|---:|---:|---|---|
| `sDiffuse` | 0 | 1049 | mapped | Material0 (`material +0x9C`, param 0, `0x00875DB0`) |
| `sLightBuffer` | 0 | 792 | mapped | PointClamp1E4 (`ps+0x1E4`: `+0x3C5E8` special bitmap 6 / light buffer, point, clamp) |
| `sSpecular` | 0 | 489 | mapped | Material4 (`material +0xAC`, param 4, `0x00875DB0`) |
| `sOcclusion` | 0 | 468 | mapped | Material2 (`material +0xA4`, param 2, `0x00875DB0`) |
| `sShadowMap` | 0 | 410 | mapped | BitmapPoint (`ps+0x1C0`: `+0x3C5E0` special bitmap 4 / `kTargetShadowAtlas`, point, mip none) |
| `sGlobalCube` | 0 | 404 | mapped | LinearClamp (`ps+0x1C8`: `+0x3C5E4` special bitmap 5 cube map, linear, mip none, clamp) |
| `sProjSpotMap0` | 0 | 344 | mapped | ListA0 (`ps+0x1E8`: `+0x3C5F8[0]` light texture 0 from `SetLights`) |
| `sNormal` | 0 | 272 | mapped | Material3 (`material +0xA8`, param 3, `0x00875DB0`) |
| `sNormalLocal` | 0 | 264 | mapped | Material5 (`material +0xB0`, param 5, `0x00875DB0`) |
| `sDirt` | 0 | 256 | mapped | Material6 (`material +0xB4`, param 6, `0x00875DB0`) |
| `sEnvmap` | 0 | 138 | mapped | Material1 (`material +0xA0`, param 1, `0x00875DB0`) |
| `sRadiosityMap` | 0 | 100 | mapped | ShadowLike (`ps+0x1B8`: `+0x3C5DC/+0x3C5D8` special bitmap 2/3, clamp) |
| `sAddNormalLocal` | 0 | 96 | mapped | Material7 (`material +0xB8`, param 7, `0x00875DB0`) |
| `sBumpMap0` | 0 | 20 | mapped | ListB0 (`ps+0x1F4`: `+0x3C5EC[0]` special bitmap 7, wrap) |
| `sBumpMap1` | 0 | 20 | mapped | ListB1 (`ps+0x1F8`: `+0x3C5EC[1]` special bitmap 8, wrap) |
| `sBumpMap2` | 0 | 20 | mapped | ListB2 (`ps+0x1FC`: `+0x3C5EC[2]` special bitmap 9, wrap) |
| `sScreenCopy` | 0 | 16 | mapped | ScreenCopy (`ps+0x1B0`: `+0x3CC04` `kTargetScreenCopy`) |
| `sZBuffer` | 0 | 14 | mapped | HandleA (`ps+0x1D0`: handle `+0x108C` Z-buffer bitmap, point; dropped two-colour path) |
| `sRenderTarget` | 0 | 9 | mapped | ScreenCopyPoint (`ps+0x1BC`: `+0x3CC04` `ScreenCopy`, point + mirror) |
| `s0` | 0 | 7 | mapped | post-fx register `s0` (bound directly by `0x008562C0` / `0x00878280`) |
| `sProjSpotMap1` | 0 | 6 | mapped | ListA1 (`ps+0x1EC`: `+0x3C5F8[1]` light texture 1 from `SetLights`) |
| `sProjSpotMap2` | 0 | 6 | mapped | ListA2 (`ps+0x1F0`: `+0x3C5F8[2]` light texture 2 from `SetLights`) |
| `sProjSpotMap3` | 0 | 6 | mapped | dead in `0x00875DB0` (`sProjSpotMap%d` loop is `0..2`; default texture) |
| `sProjSpotMap4` | 0 | 6 | mapped | dead in `0x00875DB0` (`sProjSpotMap%d` loop is `0..2`; default texture) |
| `s1` | 0 | 4 | mapped | post-fx register `s1` (bound directly by `0x008562C0` / `0x00878280`) |
| `sDiffuseShadowMap` | 0 | 2 | mapped | Material0Linear (`ps+0x1C4`: `material +0x9C` slot 0 rebound linear, mip point) |
| `s2` | 0 | 1 | mapped | post-fx register `s2` (bound directly by `0x008562C0`) |
| `s3` | 0 | 1 | mapped | post-fx register `s3` (bound directly by `0x008562C0`) |
| `s4` | 0 | 1 | mapped | post-fx register `s4` (bound directly by `0x008562C0`) |
| `sGBuffer0` | 0 | 1 | mapped | HandleB (`ps+0x1D4`: handle `+0x107C` G-buffer bitmap, point, clamp; dropped two-colour path) |

#### Vertex attributes (compiled parameter name -> manifest semantic)

| name | vs programs | ps programs | status | source / note |
|---|---:|---:|---|---|
| `i.position` | 462 | 0 | mapped | POSITION0 (float4) |
| `i.uv` | 440 | 0 | mapped | POSITION1 (float2) |
| `i.normal` | 343 | 0 | mapped | TEXCOORD2 (float4) |
| `i.tangent` | 120 | 0 | mapped | POSITION1 (float4) |
| `i.luv` | 101 | 0 | mapped | TEXCOORD1 (float2) |
| `morph_d0` | 97 | 0 | mapped | POSITION2 (float3) |
| `i.blend` | 92 | 0 | mapped | POSITION2 (float) |
| `i.blends` | 91 | 0 | mapped | POSITION2 (float4) |
| `i.matid` | 91 | 0 | mapped | BLENDINDICES0 (int) |
| `i.matids` | 91 | 0 | mapped | BLENDINDICES0 (int4) |
| `morph_d1` | 72 | 0 | mapped | POSITION4 (float3) |
| `morph_d2` | 72 | 0 | mapped | POSITION5 (float3) |
| `morph_d3` | 72 | 0 | mapped | POSITION6 (float3) |
| `i.color` | 43 | 0 | mapped | COLOR0 (float4) |
| `i.positionRotation` | 22 | 0 | mapped | POSITION0 (float4) |
| `i.uvscale` | 22 | 0 | mapped | TEXCOORD0 (half4) |
| `i.rgba` | 17 | 0 | mapped | TEXCOORD1 (half4) |
| `i.position0` | 10 | 0 | mapped | POSITION0 (float4) |
| `i.normal0` | 8 | 0 | mapped | POSITION1 (float4) |
| `i.position1` | 8 | 0 | mapped | POSITION2 (float4) |
| `i.normal1` | 7 | 0 | mapped | POSITION5 (float4) |
| `i.diffuse` | 6 | 0 | mapped | TEXCOORD0 (float2) |
| `i.t0001` | 6 | 0 | mapped | POSITION3 (float4) |
| `i.color0` | 5 | 0 | mapped | POSITION4 (float4) |
| `i.color1` | 5 | 0 | mapped | POSITION6 (float4) |
| `i.t0313` | 5 | 0 | mapped | POSITION9 (float4) |
| `i.normal2` | 4 | 0 | mapped | POSITION3 (float4) |
| `i.t02` | 4 | 0 | mapped | POSITION1 (float4) |
| `i.t0212` | 4 | 0 | mapped | POSITION8 (float4) |
| `i.t1011` | 4 | 0 | mapped | POSITION7 (float4) |
| `i.t13` | 4 | 0 | mapped | POSITION2 (float4) |
| `i.id` | 3 | 0 | mapped | BLENDINDICES0 (float) |
| `i.scalexyrot` | 3 | 0 | mapped | TEXCOORD0 (half3) |
| `hmap` | 2 | 0 | mapped | POSITION4 (float4) |
| `i.Acceleration` | 2 | 0 | mapped | TEXCOORD6 (float4) |
| `i.AlphaParameters` | 2 | 0 | mapped | TEXCOORD2 (float4) |
| `i.DeepnessTarmac` | 2 | 0 | mapped | TEXCOORD3 (float2) |
| `i.Life` | 2 | 0 | mapped | TEXCOORD4 (float4) |
| `i.ScaleParameters` | 2 | 0 | mapped | TEXCOORD3 (float4) |
| `i.Speed` | 2 | 0 | mapped | TEXCOORD5 (float4) |
| `i.UVAlphaAdd` | 2 | 0 | mapped | TEXCOORD1 (float4) |
| `i.axis` | 2 | 0 | mapped | TEXCOORD2 (float3) |
| `i.binormal` | 2 | 0 | mapped | TEXCOORD3 (float3) |
| `i.rotationDiameterAngleScale` | 2 | 0 | mapped | TEXCOORD3 (float4) |
| `i.t0` | 2 | 0 | mapped | POSITION5 (float2) |
| `i.uvbrightnessalpha` | 2 | 0 | mapped | TEXCOORD1 (half4) |
| `i_in.color` | 2 | 0 | mapped | COLOR0 (float4) |
| `i_in.diffuse` | 2 | 0 | mapped | TEXCOORD0 (float2) |
| `i_in.position` | 2 | 0 | mapped | POSITION0 (float4) |
| `i.normalU` | 1 | 0 | mapped | TEXCOORD0 (float4) |
| `i.pt0` | 1 | 0 | mapped | POSITION0 (float4) |
| `i.pt1` | 1 | 0 | mapped | POSITION1 (float4) |
| `i.pt2` | 1 | 0 | mapped | POSITION2 (float4) |
| `i.scaleandpos` | 1 | 0 | mapped | POSITION2 (float3) |
| `i.tangentV` | 1 | 0 | mapped | TEXCOORD1 (float4) |
| `i.texcoord` | 1 | 0 | mapped | TEXCOORD0 (half2) |
| `iPosition` | 1 | 0 | mapped | POSITION0 (float4) |
