# Testing and debugging on the real console

How the port is measured on a PS Vita, and what came out. The newest whole races are in the table under "Several switches in one drive"; what is still
unmeasured is listed in [PROGRESS.md](PROGRESS.md#not-measured-on-the-console). Written from 2026-12-20 on; the oldest parts say how the first samples were
brought up. **Waves H1, H2 & H3 (all 15 samples) executed and passing on physical PS Vita
hardware on 2026-12-21** (`PCH-2000`, 3.65 Ensō, 128 GB SD2Vita, stock 333 MHz ARM / 111 MHz SGX543MP4+ / 3-core
defaults, 0 core dumps): 9/9 Wave H1 standalone renderer samples at locked 60 fps (`16.68 ms` mean), 2/2 Wave H2
shader-build & translated game-shader samples (`1,584` programs, `82/82` picture checks, `3,922/3,922` coverage),
and 4/4 Wave H3 retail `.DPC` / `.tsc` / `USA1.DPC` SD2Vita streaming / `sceAudioOut` samples (`backend_dpc` 37/37,
`backend_dpc3d` 22/22 + 2/2 3D views, `fuel_boot` 18/18, and `fuel_ingame` 24/24 at locked **~59–60 fps** /
`16.82–16.99 ms` mean with `shadercache.pack` and non-`discard` opaque `fo_*.gxp` variants).

## Console hardware & active harness (verified 2026-12-21)

| Item | State |
|---|---|
| Hardware | `PCH-2000` (Slim) |
| Firmware | **3.65 Ensō** (spoofing 3.74) |
| VitaShell | installed |
| `libshacccg.suprx` | `ur0:/data/libshacccg.suprx` (`3,407,920` B, `"SDK 3.0.0, graphics/release"`) |
| Storage | SD2Vita adapter, mounted as `ux0:` |
| IP address | fixed; `$VITA_HOST` (`tools/local.env.example`) |
| `vitacompanion 1.12` | active: FTP `:1337` + command port `:1338` (`screen`, `nosleep`, `quit`, headless `promote`, `launch`) |
| `PrincessLog` | active: `net_logging_mgr.skprx` (`ur0:/data/NetLoggingMgrConfig.bin`) streaming `sceClibPrintf` to Mac TCP `:9999` |
| Other plugins | `QuickMenuReborn` + `Caffeine` |
| Deploy harness | `tools/run_vita.sh` (headless `promote` first install + `eboot.bin` hot-update, TCP `:9999` + `ux0:/data/fuelgx/log.txt` + exact CDRAM `.bmp` -> `.png` captures + `.psp2dmp` check) |
| Diagnostics | `src/gxm_console_diag.cpp` (`-Wl,--wrap=sceClibPrintf` gated on `ux0:/data/fuelgx/console_run.flag` + 1 Hz `perf:` mean/worst frame-time stats) |
| Frame capture | `GxmRenderer::CaptureFrame` (slot 101, `0x00854600`; renderer virtual counts now **44 implemented, 26 partial, 9 stubs**, stubs = slots `30, 50, 53..59`) |

**Synthetic keys** (`press <key>` / `release <key>` on `:1338`): `press start` works and needs about 0.3 s between press and release, or
the program does not see it. **Never send `press ps` or a power key.** A held PS key opens the quick menu; every later `launch`
answers "Launched." but the program does not come to the front (no log, no `boot.txt`), and nothing on the network shows why
(2026-12-24, found on a photo of the screen). Nobody can close the menu from here.

## Paths on the console

| Path | Content |
|---|---|
| `ux0:/app/<titleid>/` | installed samples (the deploy script promotes on demand or replaces `eboot.bin` here) |
| `ux0:/data/fuel/` | game data, staged once (`tools/stage_game_data.py --vita`) |
| `ux0:/data/fuelgx/` | our log file, frame captures, compiled-shader cache (`shadercache/`) |
| `ux0:/data/*.psp2dmp` | core dumps written by the system after a crash |

### Mandatory Console Hygiene & Post-Run Cleanup

Do **not** leave debug/test sample bubbles or temporary debug artifacts sitting on a PS Vita once a hardware run or debugging pass is finished:

- **Uninstall unneeded app bubbles** (`FSMK00001`, `FCGB00001`, `FB*`, `FUEL00001`, `FUELIG001`, etc.) via `vitacompanion` command port `:1338` using `uninstall <TITLEID>` (`scePromoterUtilityDeletePkg` removes `ux0:/app/<TITLEID>`, `ux0:/appmeta/<TITLEID>`, and the LiveArea bubble cleanly; `tools/run_vita.sh` re-promotes any sample automatically on future runs).
- **Delete temporary debug outputs** over FTP `:1337` after fetching them to `~/Projects/vita3k/runs/console/`: `ux0:/data/fuelgx/{screenshot*.bmp,log.txt,console_run.flag}`, `ux0:/data/fuelgx_shaders/`, `ux0:/data/fuelgx_gameshader/`, `ux0:/data/fuel_smoke_*.gxp`, and any `ux0:/data/psp2core-*.psp2dmp*` crash dumps.
- Preserve `ux0:/data/fuel/` and `ux0:/data/fuelgx/shadercache/` only while further hardware waves are still planned; remove them too once no longer needed. Never touch non-`fuel` apps, saves, or utilities on the console.

## Step 1: one-time setup

1. **vitacompanion:** copy `vitacompanion.suprx` to `ur0:/tai/`, add it under `*main` in `ur0:/tai/config.txt`,
   reboot. Gives FTP on port 1337 and a command port on 1338 (`destroy`, `launch <titleid>`, `reboot`).
2. **PrincessLog:** copy `net_logging_mgr.skprx` to `ur0:/tai/`, add it under `*KERNEL` in the same file, install
   its configuration app and enter the Mac's IP address and a port. Sends `sceClibPrintf` output to the Mac.
3. **Compiler module:** confirm in VitaShell that `ur0:/data/libshacccg.suprx` exists.
4. **Addresses:** the console's IP reserved in the router, and the Mac's too, because PrincessLog sends to a fixed
   target.
5. **First install of each sample:** each VPK is installed once by hand through VitaShell.

## Step 2: scripted deploy from the Mac

A new `tools/run_vita.sh -a <sample>` that mirrors `tools/run_vita3k.sh`:

1. build, keeping the unstripped ELF beside the VPK;
2. send `destroy` to port 1338, upload `eboot.bin` by FTP to `ux0:/app/<titleid>/`, send `launch <titleid>`;
3. listen for the PrincessLog output until the sample prints its end line or a time limit passes;
4. fetch the log file, frame captures and any new core dump by FTP into `~/projects/vita3k/runs/console/<run>/`
   (outside every repo, like the emulator runs);
5. run the sample's check script on the fetched capture.

## Step 3: what the library needs first

- **Log file fallback:** besides `sceClibPrintf`, write each line to `ux0:/data/fuelgx/log.txt`, flushed per line,
  so a freeze or a lost Wi-Fi link still leaves a log.
- **Frame capture to a file:** copy the display buffer to `ux0:/data/fuelgx/` (the `CaptureFrame` virtual is the
  natural place). Colours are exact, unlike the macOS window capture, so the check scripts get an exact-value mode.
- **Return codes:** every sceGxm call logs a failed return code with the call name. The console reports errors
  that Vita3K often does not.
- **Frame time:** one log line per second with the mean and worst frame time.

## Step 4: crashes

- A crash leaves a `.psp2dmp` in `ux0:/data/`; the script fetches the newest one after every run that did not end
  cleanly.
- `vita-parse-core` with the unstripped ELF gives the crashing thread, registers and a named stack.
- There is no practical source-level debugger for a retail console. Logs, core dumps and small samples are the
  method.

## Step 5: order of console runs

| # | Sample | Question only the console answers |
|---|---|---|
| 1 | `gxm_smoke` | GXM set-up works; the real compiler loads and compiles the built-in programs |
| 2 | `cg_batch --sample 50`, then `--all` | the console compiler accepts the 1,554 programs; compile time (decides the design of the first-boot pass) |
| 3 | `backend_boot` | depth and stencil clear, depth range |
| 4 | `backend_draw2d` | pixel-centre offset and line placement (emulator drew a line at y=500 on row 499) |
| 5 | `backend_texture` | each format, swizzle order, mirror and border address modes, LOD bias, and the cube-map face layout, which was fitted to the emulator |
| 6 | later samples | uniforms and matrix conventions, render targets, shadow atlas |

The list "Things only a console run can answer" in `README.md` becomes a checklist: one line per item, with the
sample that answers it and the observed result.

## Step 6: where console and emulator are likely to differ

- **Memory:** hard limits on the console (about 128 MB video memory; less main memory than the emulator grants).
  One kernel block per texture will not scale; a sub-allocator is needed before real scenes.
- **Strictness:** wrong alignment, wrong texture layout and uninitialised memory often pass in Vita3K and fail or
  show garbage on hardware.
- **Speed:** compile time, draw-call cost and fill rate can only be measured on the console.
- **`half` spelled `float`:** the translator choice may cost speed; one measured comparison once real scenes draw.

## Who does what

- **Owner, once:** step 1.
- **Scripted from the Mac:** build, upload, launch, log capture, capture fetch, core-dump fetch and decoding,
  checks.

## Added by the merge of the second back-end wave: console-only questions

Added 2026-12-20; the sections above were not changed. Everything below was only seen in Vita3K or on the host (observed in Vita3K /
host test), or is built only or never run; nothing here says what a console does.

- **Near-plane clip range, `[0, w]` or `[-w, w]`.** The library default is `z' = 2z - w` with viewport z 0.5 / 0.5
  (`BACKEND.md`, "Unconfirmed conventions" 1). Vita3K does not clip at the near plane at all, so it cannot decide. A console run
  of `backend_draw3d` phases `shipped` and `zero_to_w` shows it: if the near half of the scene (probes at z 1.05 to 20) vanishes under
  the default, the hardware clips to `[0, w]` and the default is wrong.
- **Compile time and the first-boot duration.** The full shader first boot (2,960 requests, 1,584 distinct programs compiled, 19
  skipped) took 692 s in the emulator (116 s translating, 573 s compiling), on a desktop core under a JIT. On a 444 MHz Cortex-A9 it may be
  one to two orders of magnitude longer (never run on a console). Measure with `backend_shaders` (small `stride` first); if too slow the
  eager subset / background build described in `SHADERS.md` 11.10 is the lever.
- **Cube texture layout.** Face stride and mip layout of cube textures were derived in Vita3K (a smaller block crashed the emulator);
  a cube render target face layout is unverified. Check `backend_texture` cube probes on the console.
- **Thread safety of the compiler and the shader patcher.** `StartShaderCompileThread` compiles on a worker thread while the caller may
  use the patcher; Vita3K accepted it, a console is unverified. If a console fails, set the worker off (`thread` option of the sample;
  `BuildShaderPrograms` then compiles on the calling thread).
- Also only a console can show: the memory use of the program table (11.8 MiB measured in the emulator), whether a render target
  region clip is tile granular as in Vita3K, and whether colour survives re-opening the display scene (`BACKEND.md` "Known issues" 1).

## Added by the merge of wave B3: console-only questions

Added 2026-12-20; additions only. Observed in Vita3K or on the host, never on a console.

- **Order of queued content.** The 2D draws, the quad pool and the dynamic batch are now queued and sorted as the original sorts them
  (pool before batch, opaque pool before blended, by the stable radix key). Run `backend_quadpool` and `backend_targets` and compare the
  screenshots with Vita3K; the quad-pool and batch ordering and the deferred `Clear` replay at the start of the back buffer scene are the
  points that depend on the GPU (`BACKEND.md` "Queue rules").
- **Colour surviving a scene re-open.** `backend_targets` draws a mixed frame (off-screen scenes, then the back buffer) and the colours survive in
  Vita3K; whether GXM keeps the colour when the display scene is ended and begun again in one frame (the `RunQueues: ending the open
  scene` case) is only a console question.
- **`float3` in the default uniform buffer and matrix layout.** The library writes `float3` array elements one per element and D3D column
  matrices transposed (`SHADERS.md` 12.6); whether the console pads `float3` array elements differently shows in `backend_gameshader`
  (normal matrix, shadow matrices) and in the parameter lines of `backend_uniprobe`.
- **Scalar-first intrinsics.** `backend_uniprobe` documents what SceShaccCg does with `min(scalar, float3)` and the other scalar-first
  intrinsics (eleven "unfixed" probes differ, 24 required probes match in Vita3K). Run it on the console: if the "unfixed" probes
  match there, the Vita3K result is a property of the emulator's recompilation, not of the compiler; if they differ the translator's
  overloads are needed on the console as well.
- **D3DCOLOR in game vertex data.** The vertex colour, tangent and normal of the game's declarations are D3DCOLOR; the library converts
  the bytes (`gameshader::SwapD3dColorElements`) because GXM has no attribute swizzle. Check the lit sphere of `backend_gameshader` (the normal
  is a D3DCOLOR in declaration 0): wrongly swapped colours or lighting from the wrong side would show there.
- **Memory of the game programs.** 3,567 fragment and 468 vertex programs were alive at once in the coverage pass without a patcher error in
  Vita3K; the patcher blocks (512 KiB each) and the memory use on a console are unknown.
- **Shutdown with live game programs.** Without a `sceGxmFinish` before releasing the programs Vita3K crashed once
  (`PipelineCache::retrieve_pipeline`); `Shutdown` now finishes first; the same order on a console is untested.
- **Pixel check of lit game programs.** `backend_gameshader` reads colours from window captures; a console needs its own capture path (the
  checks use channel dominance because the macOS capture converts colours).

## Added by the merge of wave B4: console-only questions

Added 2026-12-20; additions only. Observed in Vita3K or on the host, never on a console.

- **Early-Z / HSR cost of `discard` in every single-colour pixel program.** Every compiled pixel program (1,085) now contains the
  `gAlphaTest` conditional `discard` (`SHADERS.md` section 2). On PowerVR SGX543MP4+ (TBDR), compiling `discard` into a fragment program
  forces ISP pass-type feedback even when the branch is not taken at run time (`gAlphaTest.z == 0`). Measure fill rate on real scenes; if
  costly, compile a second non-discard GXP only for draws with `flag::kAlphaTestOff` set, or narrow `discard` to requests used with alpha
  test on.
- **Engine-bitmap and embedded DDS uploads on hardware.** `backend_engine` verifies `SlotForBitmap` (format 12, 24-bit format 13
  `Expand24To32`, and format 30 embedded `A8R8G8B8` and swizzled `DXT1` DDS), `SetDefaultMaterial`, `SetDefaultBitmap`, `SetFont` +
  `DrawString` and `SetLights` cookie lookup in Vita3K (31/31 probes); run `backend_engine` on the console to confirm hardware swizzle and
  alignment strictness on embedded DDS textures.
- **Deferred physical PS Vita console findings (Wave H1, 2026-12-21, `PCH-2000`, 3.65 Ensō).**
  The sections above record the original plan and pre-hardware questions; the table below records what is **observed on
  PS Vita hardware** vs **not yet run on console**.

## Wave H1 Results — Observed on PS Vita Hardware (2026-12-21)

All 9 standalone samples passed on physical `PCH-2000` hardware at locked **60 fps (`16.68 ms` mean)**:

| Sample | Title ID | Observed on PS Vita hardware | Notes & hardware fixes applied |
|---|---|---|---|
| `gxm_smoke` | `FSMK00001` | **5/5 PASS** | `ur0:/data/libshacccg.suprx` compile + **7/7 real CPU display-buffer readback probes** (`frame 2` & `frame 60`: 0 mismatches) + 7/7 exact RGB capture check (`(255,64,32)`, `(64,192,255)`, `(85,85,85)`). Confirms off-screen render-target -> display-scene synchronisation on SGX543MP4+. |
| `backend_boot` | `FBBT00001` | **PASS** (10/10 clear probes) | `0` stubs, `0` leaked blocks. |
| `backend_draw3d` | `FBD300001` | **PASS** (`shipped` **86/86**, `vp_half` **86/86**, `zero_to_w` 83/86) | **Settles near-plane clip space:** PowerVR SGX543MP4+ clips GXM NDC to **`[-w, w]`** (even the 7 near-plane probes Vita3K failed to clip were clipped cleanly under `z' = 2z - w` + `0.5/0.5` viewport; `zero_to_w` leaves 3 near-plane probes unclipped). |
| `backend_draw2d` | `FBD200001` | **57/57 PASS** | Hardware rasterized 0 line pixels under `TRIANGLE_FILL`; fixed by setting `SCE_GXM_POLYGON_MODE_LINE` + 1-px line width for `SCE_GXM_PRIMITIVE_LINES` (`src/gxm_draw2d.cpp`). **Settles pixel-centre & `+0.5` line placement:** `y = 500` draws on exact row `500` (`499` and `501` clear), whereas Vita3K was off by 1 row. |
| `backend_texture` | `FBTX00001` | **134/134 PASS** | All 12 formats, alpha channels, Morton swizzle (y-even, x-odd confirmed exact), NPOT linear `20x12`, 6-level `A8R8G8B8` & `DXT1` mip chains, and 6-face cube maps (`cubeprobe` face offsets match hardware). Three hardware fixes in `src/gxm_texture.cpp` / `src/gxm_renderer.cpp`: (1) SGX543MP4+ rejects `REPEAT`/`MIRROR` on `LINEAR_STRIDED` (clamping instead), so `TextureLayout::Auto` now swizzles all POT textures (making `MIRROR` work on both hardware and Vita3K) and uses `sceGxmTextureInitLinear` for NPOT 1-mip textures; (2) all `*_BORDER` modes (`4..7`, incl. `CLAMP_FULL_BORDER` / `CLAMP_HALF_BORDER`) on swizzled SGX543MP4+ textures expect a prepended GXT border table before mip 0 (shifting `[0, 1]` UV reads when absent), so borderless slots sanitize `*_BORDER` to `SCE_GXM_TEXTURE_ADDR_CLAMP`; (3) hardware `sceGxmTextureSetLodBias` (no-op in Vita3K) works on SGX543MP4+ (`0..31` = level 0, `31` neutral `0.0` bias, `32..63` positive mip bias stepping smoothly across mip levels); (4) guarded `GxmRenderer::ReleaseAll()` so uninitialised instances do not release global GPU slab pools. |
| `backend_quadpool` | `FBQP00001` | **46/46 PASS** | 3-set pool & buffer renaming clean at 60 fps. |
| `backend_targets` | `FBTG00001` | **27/27 + `F32_R` `512x2048` shadow atlas PASS** | `near 128, overlap 128, far 255`, tile scissor, radix queue order, off-screen -> back-buffer sync; hardware driver memory `966,656` B for `960x544`, `409,600` B for `480x272`. |
| `backend_uniprobe` | `FBD300008` | **24/24 required PASS; 0/11 unfixed** | Proves on hardware that scalar-first `min(scalar, float3)` / `max` / `pow` / `step` / `lerp` / `clamp` / `smoothstep` / `fmod` replicating channel `.x` is a real Sony `SceShaccCg` (`SDK 3.0.0`) compiler bug; prelude overloads fix all 24 probes on hardware. |
| `backend_engine` | `FBEN00001` | **STEP 1..11 + STEP 10b PASS, 43/43 probes** | `CaptureFrame` read real clear pixels `(51,51,51,255)`, embedded `A8R8G8B8` & `DXT1` DDS alignment verified on hardware, `0/0` stubs, `0` leaked blocks (`peak LPDDR 9.2 MiB`, `peak CDRAM 16.5 MiB`). |

## Wave H2 Results — Observed on PS Vita Hardware (2026-12-21)

Staged the 97 shader inputs (`95` HLSL files in `ux0:/data/fuel/shaders/` = `321,459` B + `ux0:/data/fuel/shaderlib/{requests,techniques}.tsv` = `206,304` + `423,830` B; `951,593` B total) over FTP (`5.47 s` to the **128 GB SD2Vita** `ux0:`). Measured at **stock PS Vita default clocks (`333 MHz` ARM / `111 MHz` SGX543MP4+ / 3 user cores)** — keeping `scePowerSetArmClockFrequency(444)` and `CapUnlocker.skprx` (4th core) strictly as fallback options only if the final game needs extra headroom for a stable 30 fps:

| Sample | Title ID | Observed on PS Vita hardware | Notes, timings & hardware fixes applied |
|---|---|---|---|
| `backend_shaders` | `FBSH00001` | **ALL CHECKS PASSED** (`STEP 1..2 PASS`, `0` core dumps, `0` stubs, `0` leaks) | **Translation & compile parity:** `2,960 / 2,960` ARMv7-A C++ `hlsl2cg` outputs SHA-1 identical to Python (`tools/hlsl2cg.py`) and host C++ (`tests/hlsl2cg_host.cpp`); **`1,584 / 1,584` distinct programs compiled** (`499` VS, `1,085` PS; `2,308` `ok` requests, `652` two-colour `mrt` requests / `19` distinct skipped, `0` translate or compile failures; `335 / 335` exact GXP byte-size match vs `cg_batch`). **Worker-thread & patcher safety:** `StartShaderCompileThread(0)` (1 MiB stack worker) + main-thread `SceGxmShaderPatcher` registration (**`3.31 ms`** for all `1,584` programs), **`800 / 800`** (`40 x 20`) fragment variants created, and `RecompileRequest` after `fuelgx_cg_release()` (`792` B, `231.5 ms`) all passed cleanly. **Stock 333 MHz Cortex-A9 timings:** translate (`n = 2,960`) min `48.5 ms`, median **`182.4 ms`**, max `364.9 ms` (`528.7 s` sum); `SceShaccCg -O2` compile VS (`n = 499`) median **`2,003.7 ms`** (max `7,877.2 ms`, `1,028.0 s` sum), PS (`n = 1,085`) median **`873.6 ms`** (max `3,566.7 ms`, `1,381.6 s` sum), overall (`n = 1,584`) median **`1,097.5 ms`** (`2,409.6 s` sum). **Heap & cache findings:** real Vita OS newlib heap arena peaked at only **`14,844 KiB` (`~14.5 MiB`, in-use `12,460 KiB`)** across 996 unbroken compiles (Vita3K's 160 MiB exhaustion does not occur on hardware). Cache (`1,584` `*_a7327598.gxp` blobs + `337,591` B `index.txt` = **`4.33 MiB`**, byte-compatible with Vita3K pre-baking): cold-process cached boot took **`230.94 s`** wall (`compiled = 0`, `translated = 0`, `compiler_loaded = 0`, registration `3.31 ms`), dominated by **`167.52 s` of SD2Vita exFAT `sceIoOpen`/`sceIoRead`** across 1,584 small files (`~105 ms/file`); packing into one contiguous `shadercache.pack` file will drop cold load below `0.5 s`. |
| `backend_gameshader` | `FBGS00001` | **STEP 1..5 PASS, 82/82 picture checks, 3,922/3,922 coverage** | **Pictures (`82 / 82` required probes + relative checks, `0` fail, `0` findings):** all 16 phases pass on SGX543MP4+ (`lit_a..c`, `mat_dim`, `mat_dr/dg/db/er/eg/eb` with exact symmetric CDRAM green `(26, 252, 26)` / `(50, 255, 50)` vs Vita3K's window-converted `(146, 255, 57)`, `fog_on`, `alpha_test`, `queued_3d`, `skinned_mesh` slot-19/28 bone+morph, `pixel_omni` `float3` / `OmniLight` uniform padding, and `postfx` `T03 -> T04/T05 -> T11 -> T01` bloom + `ph_tonemapping` + stencil `150/150`). **Name table:** `57/57` attributes, `54/62` uniforms (`8` dead `gOmni3..4` `mapped_no_data`, `0` unmapped), `30/30` samplers mapped. **Hardware USSE patcher fix (`src/gxm_shader.cpp`):** `512 KiB` `SceGxmShaderPatcher` pools exhausted real SGX543MP4+ Vertex USSE (`0x805B0023`) after `343` VS and Fragment USSE (`0x805B0024`) after `1,532` PS (hidden in Vita3K); raising pools to **`2 MiB` buffer / `2 MiB` Vertex USSE / `4 MiB` Fragment USSE** brought hardware coverage from `1,660 / 3,922` to **`3,922 / 3,922` `drawn_ok` (`0` errors, `0` skipped; `479` VS + `3,794` PS alive)** with `0` stubs, `0` core dumps, and `0` leaked blocks (`peak LPDDR 19.6 MiB` / kernel `21.0 MiB`, `peak CDRAM 14.6 MiB` / kernel `16.5 MiB`). |

### SGX543MP4+ TBDR `discard` HSR Fill-Rate Profile (`backend_gameshader` Step 5, Stock 111 MHz GPU)

Off-screen `960x544` (`kTargetMain` + `S8D24` depth) `sceGxmFinish` benchmark (`samples/backend_gameshader/phase_tbdr_discard.h`) comparing the shipped `base#ph_base#bVLight` GXP (`596` B, containing `if (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;`) against the identical shader compiled without `discard` (`352` B, `opaque_no_discard`) across `1..32` full-screen layers (`0.522..16.712 MPix/scene`, mean over 16 scenes):

| Depth Order | Shader / Alpha-Test Mode | `L = 1` (`0.52 MPix`) | `L = 8` (`4.18 MPix`) | `L = 16` (`8.36 MPix`) | `L = 32` (`16.71 MPix`) | `L32 / L1` | Effective Fill @ `L32` |
|---|---|---:|---:|---:|---:|---:|---:|
| Front-to-Back (`FTB`) | `opaque_no_discard` (`352` B GXP) | **`3,225 us`** | **`3,218 us`** | **`3,346 us`** | **`3,971 us`** | **`1.23x`** | **`4,208.4 MPix/s`** |
| Front-to-Back (`FTB`) | `discard_branch_off` (`gAlphaTest.z = 0`) | `9,997 us` | `30,189 us` | `30,233 us` | `30,321 us` | `3.03x` | `551.2 MPix/s` |
| Front-to-Back (`FTB`) | `discard_active_keep` (`alpha = 255 > 128`) | `9,653 us` | `28,824 us` | `28,865 us` | `29,044 us` | `3.01x` | `575.4 MPix/s` |
| Front-to-Back (`FTB`) | `discard_active_50pct` (`50%` checkerboard) | `8,415 us` | `36,168 us` | `58,311 us` | `93,839 us` | `11.15x` | `178.1 MPix/s` |
| Back-to-Front (`BTF`) | `opaque_no_discard` (`352` B GXP) | **`3,221 us`** | **`3,207 us`** | **`3,349 us`** | **`3,966 us`** | **`1.23x`** | **`4,213.7 MPix/s`** |
| Back-to-Front (`BTF`) | `discard_branch_off` (`gAlphaTest.z = 0`) | `9,989 us` | `66,916 us` | `131,985 us` | **`262,048 us`** | **`26.23x`** | **`63.8 MPix/s`** |
| Back-to-Front (`BTF`) | `discard_active_keep` (`alpha = 255 > 128`) | `9,730 us` | `64,588 us` | `127,125 us` | `252,760 us` | `25.98x` | `66.1 MPix/s` |
| Back-to-Front (`BTF`) | `discard_active_50pct` (`50%` checkerboard) | `8,400 us` | `54,312 us` | `107,289 us` | `214,617 us` | `25.55x` | `77.9 MPix/s` |

- **Hardware verdict:** On PowerVR SGX543MP4+, an opaque GXP (`opaque_no_discard`) benefits from full ISP deferred Hidden Surface Removal in **both** front-to-back and back-to-front order (`32` layers cost `3.97 ms`, only `1.23x` a single `3.22 ms` layer). Compiling `discard` into the GXP forces ISP punch-through pass-type feedback **even when `gAlphaTest.z == 0` (`flag::kAlphaTestOff`)**: **3.10x slower on a single `960x544` pass** (`10.00 ms` vs `3.22 ms`), **7.6x slower under FTB overdraw** (`30.32 ms`), and **66.1x slower under BTF overdraw** (`262.05 ms`, shading every occluded layer). This directly explains why single-pass phases (`lit_a..fog_on`, `alpha_test`, `queued_3d`, `skinned_mesh`) hold **60 fps (`16.39–16.68 ms` steady)** while multi-pass full-screen `pixel_omni` and `postfx` run at **`~21–22 fps` (`45.35–47.66 ms`)**: compiling/selecting a non-`discard` opaque GXP variant for `flag::kAlphaTestOff` draws is the primary stock-clock GPU optimisation lever for Wave H3 (`fuel_ingame`).

## Wave H3 Results — Observed on PS Vita Hardware (2026-12-21)

Staged the full Stage E4b retail set (`19` `.DPC` archives = `843.02 MB` including `WORLD/USA1.DPC` `685.72 MiB`, `DATAS/SHARED.DPC` `75.34 MiB`, `WORLD/CHALGE1.DPC` `53.30 MiB`, `DATAS/VEH.DPC` `19.82 MiB`, and `RTC/*.DPC`; `231` `.tsc` scripts = `9.17 MiB`; `4` `.wav`/`.sdx` audio files = `54.38 MiB`; `906.57 MiB` total) over `vitacompanion` FTP (`tools/stage_game_data.py --e4b --vita "$VITA_HOST"`, `~2.04–2.72 MiB/s` with `256 KiB` blocks) to `ux0:/data/fuel/` on the **128 GB SD2Vita**. All 4 samples ran and passed at **stock PS Vita default clocks (`333 MHz` ARM / `111 MHz` SGX543MP4+ / 3 user cores)** with `0` core dumps, `0` GXM errors, `0/0` stubs, and `0` leaked LPDDR/CDRAM blocks:

| Sample | Title ID | Observed on PS Vita hardware | Notes, timings & hardware optimisations applied |
|---|---|---|---|
| `backend_dpc` | `FBDP00001` | **STEP 1..7 PASS, 37/37 probes** | Loaded `4` retail `.DPC` archives (`LMENU.DPC`, `FONTES.DPC`, `LWYOMING.DPC`, `RTCSYS.DPC`: `121` objs, `14` `Bitmap_Z`, `18` `Material_Z`, `2` `MaterialAnim_Z`, `2` `MaterialObj_Z`, `3` multi-page `Fonts_Z`); `SlotForBitmap` lazily uploaded `8` retail textures (`DXT5` `64x64`, `DXT1` `1024x512`, `A1R5G5B5`, multi-page `Fonts_Z` atlases with `^rgb` inline colours + `\xB5` 1-px black outlines). Locked **60 fps (`16.68 ms` mean, `16.72 ms` worst)**; `0/0` stubs, `0` leaks (`peak LPDDR 13.8 MiB` / kernel `15.1 MiB`, `peak CDRAM 14.5 MiB`). |
| `backend_dpc3d` | `FBDM00001` | **STEP 1..3 PASS, 22/22 probes + 2/2 3D views** | Cold launch + `1,584`-program load via `shadercache.pack` (`0.538 s` pack read, `4.63 s` total `Phase1`, `3.13 ms` registration) + retail 3D `.DPC` load (`DATAS/P_MOTO.DPC` `46,366` px `luma_std=43.4` + `DATAS/FONTES.DPC` `22,103` px `luma_std=12.0`) + `150` queued 3D frames (`600` submesh draws, `0` GXM errors) completed in `15.6 s` wall. Locked **60 fps (`16.44–16.48 ms` mean)**; `0` leaks (`peak LPDDR 11.1 MiB` / kernel `12.5 MiB`, `peak CDRAM 14.5 MiB`). |
| `fuel_boot` | `FUEL00001` | **STEP 1..3 PASS, 18/18 probes** | `LIBVITA_Common` case-insensitive SD2Vita exFAT VFS (`ux0:/data/fuel`, save dir `ux0:/data/fuel/saves`, `sceCtrl` analog pad, offline XLive/SecuROM/Bink/DirectSound stubs) + `Console_Z` `"BSource User.tsc"` executed all **`14` retail `.tsc` scripts / `59,608` commands** (`59,604` known, `0` fatal errors, `PlayMovie` Bink intro skip) and ran a `150`-frame `_CoreMainLoop` at locked **60 fps (`16.77–16.86 ms` mean)**; `0/0` stubs, `0` leaks (`peak LPDDR 13.1 MiB` / kernel `14.8 MiB`, `peak CDRAM 14.5 MiB`). |
| `fuel_ingame` | `FUELIG001` | **STEP 1, 2, 2b, 3 PASS, 24/24 checks @ ~59–60 fps** | Booted `GxmRenderer : RendererZBase` (`0x3200` B) + `1,584` cached shaders (`shadercache.pack` `0.545 s` read, `4.39 s` `Phase1`) + `Console_Z` (`15` `LevelDef`s, `83` `VehicleDef`s) + `WORLD/MENU.DPC` 3D menu + `DATAS/VEH.DPC` (`5` articulated vehicles) + `WORLD/CHALGE1.DPC` (`155` `Node_Z`, `120` instances, `49,152` `Binary_Z` 140 km terrain tris, `22,712` carved `GwRoad_Z` highway tris) + `DATAS/SHARED.DPC` (`1,887` materials) + `WORLD/USA1.DPC` SD2Vita `+0x720` `StreamIndex_Z` sector streaming (`26` mesh/bitmap loads, `15` `MISSION_COURSE`s) + `60` `EMD` courses + `RTC/THE_INTRO.DPC` `Rtc_Z` camera + **live hardware `sceAudioOut` (`port=1`, 48 kHz stereo)** mixing **`498,688–819,712` frames (`peak=23,545`)** across `MENU.wav`/`TrackLoading.wav` streamed BGM, `28` `VEH.DPC` `Sound_Z` RPM-modulated engine/SFX clips & `DIALOG/04.sdx`. Drove uphill to **`93.3 km/h` (`116.7 m`, gear 3)** clearing **`4/4` 3D checkpoint gates** (`29,691` draws, `0` GXM errors, `0/0` stubs, `85,333 / 113,224 KiB` newlib heap, `peak LPDDR 21.2 MiB` / kernel `22.5 MiB`, `peak CDRAM 22.5 MiB`, `0` leaked blocks). |

`user_music_probe` (`FBUM00001`) has not run on hardware yet. It loads the decoders of MY MUSIC three times and measures
memory and processor time in every format; log: `ux0:/data/fuelgx/mymusic_probe.txt` ([USER_MUSIC](USER_MUSIC.md)).

### Wave H3 Hardware Optimisations & Stock-Clock Before/After Telemetry

1. **Single-file packed shader cache (`shadercache.pack`, `FXPK` v1, `4.08 MiB`):**
   - `src/gxm_shader_cache.cpp`, `src/gxm_shader_build.cpp`, and `tools/pack_shadercache.py` pack all `1,584` validated `FXGP` blobs + manifests into one 16-byte-aligned archive (`shadercache.pack`) with a 32-byte header, sorted 64-byte O(log N) directory, and payload CRC-32 (automatically generated/refreshed on device at the end of `Phase1` when loose blobs are loaded or compiled).
   - **SD2Vita exFAT cold-boot speedup:** shader-blob I/O dropped from **`167.52 s`** (`1,584` individual `sceIoOpen`/`sceIoRead` calls in Wave H2) to **`0.538–0.545 s` (`311x` faster)**, reducing full cold `BuildShaderPrograms(0xFFFF)` wall time from **`230.94 s` -> `4.31–4.63 s` (`50x` faster)** with `0` compiler loads.
2. **Non-`discard` opaque GXP selection for `flag::kAlphaTestOff` draws (`shaders::GetOpaquePixelProgram` + `gameshader::Draw`):**
   - Whenever `gameshader::Draw` (`src/gxm_drawgame.cpp`, including `EnqueueWorldDraws` skybox, `EnqueueTerrainDraws`, `EnqueueVehicleDraws`, and `postfx::RunFxPass`) runs with `flag::kAlphaTestOff`, `shaders::GetOpaquePixelProgram` (`src/gxm_shader_build.cpp`) binds a cached `fo_<sha1>_<vtag>.gxp` counterpart compiled without the synthetic `gAlphaTest` `discard` statement (preserving `discard` whenever native HLSL `clip()` is present), unlocking PowerVR SGX543MP4+ ISP deferred Hidden Surface Removal:

| Workload (`PCH-2000`, stock `333 MHz` ARM / `111 MHz` GPU) | With `discard` in GXP (`gAlphaTest.z == 0`) | With non-`discard` `fo_*.gxp` (`kAlphaTestOff`) | Hardware Speedup |
|---|---|---|---|
| `fuel_ingame` `menu_3d` (`MENU.DPC` + turntable vehicle + UI) | `17.38–18.19 ms` (`55.0–57.5 fps`, worst `33.41 ms`) | **`16.82–16.85 ms` (`59.3–59.5 fps`, worst `22.12 ms`)** | Locked 60 Hz vblank |
| `fuel_ingame` `drive_start` (`CHALGE1` sky + 49k terrain + 22k road + car + gates) | `36.34–36.94 ms` (**`27.1–27.5 fps`**, worst `50.09 ms`) | **`16.91–16.92 ms` (`59.1 fps`, worst `22.01 ms`)** | **`2.16x` faster (`27.5 -> 59.1 fps`)** |
| `fuel_ingame` `drive_active` (`93.3 km/h` drive + `USA1.DPC` SD2Vita stream + `sceAudioOut`) | `32.82–35.09 ms` (**`28.5–30.5 fps`**, worst `50.09 ms`) | **`16.86–16.99 ms` (`58.9–59.3 fps`, worst `25.17 ms`)** | **`2.02x` faster (`29.5 -> 59.2 fps`)** |
| `backend_gameshader` `postfx` (`T03 -> T04/T05 -> T11` bloom + `ph_tonemapping`) | `45.35–47.66 ms` (`21.0–22.1 fps`, worst `50.09 ms`) | **`25.98–26.34 ms` (`38.0–38.5 fps`, worst `33.53 ms`)** | **`1.77x` faster (`21.5 -> 38.5 fps`)** |

3. **PS Vita user-RAM heap sizing & vblank frame-pacing fixes:**
   - Right-sized `_newlib_heap_size_user` to `160 MiB` in `samples/fuel_ingame/main.cpp` (was `256 MiB`, exceeding PS Vita's `~244 MiB` standard user main-RAM budget) and `samples/backend_dpc3d/main.cpp` (was `192 MiB`); measured `fuel_ingame` newlib heap is `85.3 MiB` in-use / `110.6 MiB` arena alongside `22.5 MiB` kernel LPDDR GPU blocks and `22.5 MiB` CDRAM blocks.
   - Replaced unconditional `16 ms` post-present sleeps in `samples/fuel_ingame/main.cpp` Phases 1–3 with `elapsedUs < 16667` remaining-budget pacing (matching `fuel_boot`) so hardware vblank synchronisation in `RenderAndPresent` is never double-slept, and gated interactive free-ride hold off when `fuelgx_console_diag_active()` is set.
   - **Clock & core verdict:** `fuel_ingame` achieves locked **`~59–60 fps`** (nearly **2x** the 30 fps target) at **stock `333 MHz` ARM / `111 MHz` SGX543MP4+ / 3-core defaults**; neither `scePowerSetArmClockFrequency(444)` nor `CapUnlocker.skprx` is needed.

## Next hardware wave: open checks

- **Helipad marking at the spawn (checked on the console 2026-12-23).** The white painted marking around the vehicle (node
  `AE12FCB9`) is whole in the reference views `east` and `south`, with the Performance and the Original preset. Its absence
  there in Vita3K is an emulator fault (`BACKEND.md`, "Unconfirmed conventions").
- **Drawn reflection cube (added 2026-12-22, not run yet).** The console draws into the faces of a real cube (swizzled F16x4
  colour surfaces at the face stride of `CubeFaceStride`), a path Vita3K cannot show. `fuel_ingame` at the first camp: the
  log has no "FAIL cube target", the exhaust can of the car shows brushed lines and the chrome pipes sky above and ground
  below. Scrambled blocks on them mean a wrong surface layout, a wrong side a wrong face order or stride.
- **Mip LOD bias (added 2026-12-22, not run yet).** 1. `backend_texture`, bias row: raw 31 / 40 / 48 / 56 must show about level
  0 / 1 / 2 / 3 (`CONVENTIONS_CHECK.md` C5); the encoding is not proven, and retail needs the negative side (raw 23, 15, 7).
  2. `fuel_ingame`: the log must say "mip LOD bias: in the texture control words" (no `shader_lod_bias.flag` on the console), and the
  near ground must be about as sharp as in Vita3K. 3. Frame time of the reference views with the bias and without it (`kExtraLodBias`
  = +1 cancels the usual -1): finer levels cost texture bandwidth, which the emulator cannot show.
- **Cost of the sound (added 2026-12-22, not run yet).** `fuel_ingame`, end of the log. `SOUND COST`: mixing time per buffer
  of 512 frames (10.7 ms of sound) with 1, 4 and 8 vehicles, measured after the run without the audio thread. `SOUND: mix=`: the
  same during the run; `sound in the frame=`: what the game thread spends per frame; `longest wait`: for the mixer's lock;
  `underruns` must be 0; each `MUSIC GAP` line says when, how long and during what. Vita3K's times say nothing about the console. Worth a second look from about 2 ms per buffer or 1 ms per
  frame on.

- **Worst frames while driving (added 2026-12-22, not run yet).** `refviews.txt` with `via` points and `run <name> ... 40` (format:
  `samples/fuel_ingame/main.cpp`) writes the times of every frame to `ux0:/data/fuelgx/refview_run_<name>.csv`. Look for single frames
  above the rest and their column (terrain, sector, physic, ground, veg, submit). In Vita3K, take the least value of several runs per
  frame: a busy Mac stretches frames at random. Known there: about 7 ms for `BuildPhysicWorldIndex` when the resident sectors change.
  `tour <name> ... 40` takes the same way with everything the game does (vehicle physics, contacts, traffic, particles, sound) and
  repeats itself frame by frame in Vita3K. `jump <name> <event>` changes to an event as the menu does and logs what is made behind
  the black screen: `behind=` must be 1.00 in every frame with a large `veg` or `ground`.
- **Frame rate as the player gets it.** Without more, `tour`, `drive` and `race` advance the game by 1/60 s per frame, so that two builds
  draw the same pictures; at 30 frames a second the game then does half its work per frame. The line `realtime 1` of a pose list makes
  `tour` and `race` advance by the time that really passed; `realtime 1 30` draws no more than 30 pictures a second, to try two steps
  a picture on a fast machine. Leave `novsync` out of `perf.cfg` for this. The log line `PERFSHOWN` counts
  the pictures by the blanks (1/60 s) they stayed on the screen, with the longest one and the longest row of 50 ms and more. The goal:
  99 % at two blanks, none over 100 ms. `pace` 2 (Performance, Balanced) keeps every picture on the screen for two blanks at least, so
  pictures that are ready early wait and hide a single slow one; `pace` 1 shows each as soon as it is ready. The `gpu` times of a run
  with vsync hold waiting for the screen; take them from a run with `novsync 1`. The line has no `set`: `set novsync 1` changes nothing
  and is a FAIL line in the log since 2026-12-28 (six runs of e3 and e6 were measured with the wait that way).
- **Several switches in one drive.** The lines `flip 90 carhaze 0 4 skinblend 0 1 nothing 0 1` and `flipphase 0` before a `race` line set the next
  combination of these values every 90 pictures (180 steps of the game, so that it happens at the same places in every drive), each switch
  on half of the time and independent of the others. The same race again with `flipphase 1` drives the opposite everywhere.
  `tools/flip_report.py DRIVE0 DRIVE1` compares equal places and prints for each switch what the second value costs or saves in `gpu`, `cpu`, `submit`, `join`,
  `p:jobwait` and `plantjob`, with the range that holds 19 times in 20; what is smaller than its range stands in brackets. Always
  name `nothing 0 1` too: it changes nothing and shows the error of the method. With `novsync 1`, `set autores 0` and a fixed `resstep`; the switches must not stand
  in the `set` line as well. Up to 15 switches; with 7 or fewer all combinations have been after 24 s, with more after 48.
  Only what is read anew for each picture is taken (the list is in `include/fuelgx/flip.h`), all else is refused with a FAIL line. Two that work only together
  are written `groundext+groundgloss 0 1`. `landhide` is flipped `2 1`: with 2 the walls are loaded as with 1 and not used (3: by need, so nothing without `autores`). That needs `set landhide 2` in `perf.cfg`,
  where `wallquick`, `wallsize`, `wallrest` stand too; without it the line is refused. `flip off` ends it. The pictures on time cannot be read from such a drive; that takes a pair, or `tools/on_time.py --cpu --gpu` with the numbers found.
  Tried in Vita3K, CR57, 2,700 pictures a drive: `shadowmask` -2.59 +-0.09 ms of `plantjob` and -1.21 +-0.18 of `p:jobwait`, `nothing` +0.04 +-0.12 and -0.02 +-0.14; pairs of
  whole runs gave -2.54, and -1.87 when the Mac had other work during the second.

  **On the console, 29 December** (wave e11, two drives a race, about 10,000 to 12,000 pictures at the same places, milliseconds a picture, second value less first; "-": smaller than its range):

  | | CR57 Performance | CR20 Performance | CR3 Performance | CR20 Quality |
  |---|---|---|---|---|
  | `regmask` 0/1, submit | -1.79 +-0.17 | -1.67 +-0.17 | -1.07 +-0.17 | -1.63 +-0.29 |
  | cpu / gpu | -1.73 / -0.83 | -1.68 / - | -0.92 / -0.49 | -1.65 / -0.38 |
  | `carhaze` 0/4, gpu | -0.57 +-0.37 | -1.16 +-0.30 | -0.64 +-0.28 | -1.28 +-0.39 |
  | cpu | - | +0.41 +-0.37 | +0.42 +-0.23 | - |
  | `skinblend` 0/1, gpu | - | - | -0.43 +-0.23 | - |
  | `groundext` 0/1 | - | - | - | on already |
  | `landhide` 2/1, gpu | -0.56 +-0.34 | -1.05 +-0.60 | - | -1.40 +-0.74 |
  | cpu | +0.46 +-0.32 | - | - | - |
  | `skysectors` 0/1, gpu | - | -0.36 +-0.25 | - | - |
  | `casterorder` 0/1, `nothing` 0/1 | - | - | - | - |

  So `regmask 1` and `carhaze 4` are on in Performance and Quality, `groundext 1` in Performance too; `skinblend` and `casterorder` stay off, `skysectors` is on in Performance only, `landhide` by need (`landhide 2/1` does not
  hold what loading and keeping the walls costs; `skinblend` is shown in CR3 only, and its picture is not quite the same: of 84 moments of CR3 and CR20 in Vita3K 28 are equal, 55 differ in up to 104 pixels by 1 of 255, one has a pixel off by 5). By `tools/on_time.py` on the drives of wave e10, `regmask` and `carhaze` together bring the pictures on time from 94.3 and 95.0 % to 97.4 and 97.7 in
  CR20 Performance, from 94.0 to 95.3 in CR3 (there `carhaze` alone gives nothing: the processor is late) and from 90.0 and 86.9 to 95.5 and 93.3 in CR20 Quality. Driven with the new presets (wave e12, build `c050a5ad`, two runs):
  CR20 Performance 96.6 and 96.8, Quality 92.8 and 91.4; CR3 Performance 96.8 (one run); CR57 Performance 97.9 and 97.9, Quality 92.1 and 92.4 %.
- **Whole races as shipped, 29 December, the later builds.** Average / slowest second, pictures on time; two numbers are two runs, no shader program missing or late, no memory refused:

  | Build | CR20 | CR57 | CR3 |
  |---|---|---|---|
  | `5d03efe3` (e13c), Quality | 29.4 / 25.0, 96.0 %; 29.5 / 25.0, 96.9 % | 29.9 / 28.7, 99.4 %; 29.9 / 28.4, 99.4 % | 29.5 / 24.4, 97.1 % |
  | the same, Performance | 29.8 / 26.5, 98.9 % | 29.9 / 28.8, 99.6 % | - |
  | `49fd670f` (e13d), Quality | 29.6 / 25.5, 97.4 %; 29.7 / 26.0, 98.2 % | 29.9 / 28.5, 99.3 % | 29.6 / 24.5, 97.6 %; 29.5 / 24.2, 96.9 % |
  | `eb80b39f` (e14), Quality | 29.5 / 25.0, 96.8 %; 29.6 / 25.1, 97.2 % | 29.9 / 28.5, 99.4 % | 29.5 / 24.0, 97.2 % |

  Flipped in the same waves (ms a picture in Quality, new less old): `worldsearch` CR57 `cpu` -1.08 +-0.18; `lakebed` CR20 `gpu` -1.48 +-0.53; `hglowleast` `gpu` -0.73 +-0.33 in CR20 and -0.62 +-0.28 in CR3;
  `thinghide` CR20 `gpu` -1.0 +-0.7; `fastmin` CR3 `cpu` -0.46 +-0.31; `partsave` CR3 `cpu` -0.36 +-0.32. Nothing shown: `hglowrows`, `ringstep`, `groundfind`, `objheavypx` 6, `batchvideo`, `hglowground`.
  `lakefoam` costs 0.9 ms of the chip along the shore of the first camp, 1.2 at the pond of CR3 and 2.8 with the whole lake in view (at 75 % size).
- **All 72 career races, night to 30 December** (build `eb80b39f`, Quality as shipped, PCH-2000). Each race in a start of its own, driven by the test driver from its beginning; 2,699 pictures of each count, about 90 s.
  "On time" is a picture at most 33 ms after the one before, "slowest second" the fewest pictures in one second. Average 29.8 pictures a second (middle race 29.9, lowest 29.3), 99.1 % on time (middle 99.4). No race is below 95 %
  on time, three are below 97 (CR60, CR3, CR20), eight below 98. The slowest second is 28.7 in the middle race, 27 or more in 59 races. No crash, no request for memory refused; least free: 8 MiB of main memory
  (CR2) and 18 of video memory (CR2, CR4, CR5). No program missing; ten races read one or two that were not on the list (CR5, 6, 18, 25, 30, 33, 35, 36, 58, 63; seven programs in all).

  | Race | Average | Slowest second | On time, % | Race | Average | Slowest second | On time, % | Race | Average | Slowest second | On time, % |
  |---|---|---|---|---|---|---|---|---|---|---|---|
  | CR1 | 29.9 | 29.1 | 99.6 | CR25 | 29.9 | 29.4 | 99.7 | CR49 | 30.0 | 29.4 | 100.0 |
  | CR2 | 29.6 | 27.0 | 97.4 | CR26 | 29.9 | 27.5 | 99.3 | CR50 | 29.9 | 29.1 | 99.4 |
  | CR3 | 29.3 | 24.2 | 95.7 | CR27 | 29.7 | 27.1 | 98.2 | CR51 | 29.9 | 29.4 | 99.7 |
  | CR4 | 29.9 | 29.5 | 99.7 | CR28 | 29.9 | 28.4 | 99.5 | CR52 | 29.9 | 29.4 | 99.7 |
  | CR5 | 29.8 | 25.8 | 99.4 | CR29 | 29.6 | 24.6 | 97.4 | CR53 | 29.8 | 27.9 | 99.1 |
  | CR6 | 30.0 | 29.6 | 99.9 | CR30 | 29.6 | 25.5 | 97.4 | CR54 | 29.8 | 29.0 | 99.0 |
  | CR7 | 29.9 | 28.0 | 99.2 | CR31 | 29.9 | 29.2 | 99.6 | CR55 | 29.8 | 28.0 | 99.1 |
  | CR8 | 29.7 | 26.5 | 98.4 | CR32 | 29.8 | 29.3 | 99.1 | CR56 | 29.9 | 28.9 | 99.3 |
  | CR9 | 29.7 | 27.1 | 98.0 | CR33 | 29.9 | 29.4 | 99.7 | CR57 | 29.8 | 28.7 | 99.1 |
  | CR10 | 29.9 | 29.0 | 99.5 | CR34 | 29.9 | 29.3 | 99.6 | CR58 | 29.8 | 27.7 | 99.0 |
  | CR11 | 29.9 | 29.3 | 99.7 | CR35 | 29.8 | 28.0 | 99.0 | CR59 | 29.9 | 28.5 | 99.7 |
  | CR12 | 29.9 | 29.3 | 99.7 | CR36 | 29.7 | 17.7 | 98.8 | CR60 | 29.3 | 24.6 | 95.3 |
  | CR13 | 29.8 | 26.5 | 99.3 | CR37 | 29.9 | 28.8 | 99.6 | CR61 | 29.8 | 23.6 | 99.5 |
  | CR14 | 29.9 | 28.9 | 99.8 | CR38 | 29.9 | 28.4 | 99.5 | CR62 | 29.9 | 29.4 | 99.6 |
  | CR15 | 29.6 | 26.5 | 97.4 | CR39 | 29.7 | 27.7 | 98.2 | CR63 | 29.9 | 29.5 | 99.7 |
  | CR16 | 29.9 | 28.9 | 99.6 | CR40 | 29.9 | 29.5 | 99.7 | CR64 | 29.9 | 29.4 | 99.8 |
  | CR17 | 29.9 | 29.6 | 99.7 | CR41 | 29.9 | 29.3 | 99.8 | CR65 | 29.8 | 27.5 | 99.2 |
  | CR18 | 29.9 | 29.5 | 99.5 | CR42 | 29.8 | 27.0 | 99.1 | CR66 | 29.9 | 29.3 | 99.5 |
  | CR19 | 29.7 | 26.0 | 97.9 | CR43 | 29.9 | 28.9 | 99.4 | CR67 | 29.9 | 29.5 | 99.8 |
  | CR20 | 29.5 | 26.0 | 96.8 | CR44 | 29.9 | 28.5 | 99.4 | CR68 | 29.7 | 15.5 | 99.0 |
  | CR21 | 29.8 | 27.0 | 98.9 | CR45 | 29.9 | 28.5 | 99.2 | CR69 | 29.9 | 29.4 | 99.7 |
  | CR22 | 29.7 | 27.5 | 98.0 | CR46 | 29.9 | 27.8 | 99.4 | CR70 | 29.9 | 29.6 | 99.8 |
  | CR23 | 29.8 | 27.9 | 99.0 | CR47 | 29.9 | 28.7 | 99.6 | CR71 | 29.9 | 29.4 | 99.5 |
  | CR24 | 29.9 | 29.2 | 99.7 | CR48 | 29.8 | 27.5 | 99.1 | CR72 | 29.9 | 29.3 | 99.7 |

  The six below 25: CR68, CR36 and CR61 by the film over the way back onto the track (chip up to 146, 142 and 122 ms a picture; the pictures after it wait for them), CR3, CR29 and CR60 by the chip at its limit.
  The longest pictures: CR5 162 ms and CR13 151 (upload of a camp), CR68 and CR36 150, CR61 117, CR38 85, CR59 and CR28 78, CR22 71; all others 63 or less. The causes of the last four are not settled.
  "FAIL submit thread: LockVertexBuffer without FinishSubmit" came eight times in six races (CR31, 33, 39, 42, 50, 51); the game waited there as it should.
  Repaired after this build and not in these numbers: the film (`putbackflat`), the upload of a camp ("An archive in pieces"), the lock of the first grass (seen in CR50).
- **After the repairs, 30 December** (build `9a7463e5`, Quality, PCH-2000, the same drives as in the survey, each in a start of its own): 16 races, and three short drives to the place of the film. Survey / now:

  | Race | Average | Slowest second | On time, % | Longest picture, ms |
  |---|---|---|---|---|
  | CR2 | 29.6 / 29.5 | 27.0 / 26.0 | 97.4 / 97.1 | 50 / 50 |
  | CR5 | 29.8 / 29.9 | 25.8 / 29.3 | 99.4 / 99.7 | 162 / 59 |
  | CR6 | 30.0 / 29.9 | 29.6 / 29.5 | 99.9 / 99.7 | 43 / 43 |
  | CR13 | 29.8 / 29.8 | 26.5 / 28.0 | 99.3 / 99.1 | 151 / 53 |
  | CR18 | 29.9 / 29.9 | 29.5 / 29.4 | 99.5 / 99.6 | 50 / 49 |
  | CR31 | 29.9 / 29.9 | 29.2 / 29.4 | 99.6 / 99.7 | 56 / 47 |
  | CR33 | 29.9 / 29.9 | 29.4 / 29.3 | 99.7 / 99.6 | 50 / 50 |
  | CR35 | 29.8 / 29.8 | 28.0 / 28.5 | 99.0 / 99.2 | 50 / 51 |
  | CR36 | 29.7 / 29.8 | 17.7 / 26.3 | 98.8 / 99.3 | 150 / 144 (the log, see below) |
  | CR39 | 29.7 / 29.7 | 27.7 / 27.1 | 98.2 / 98.0 | 52 / 55 |
  | CR42 | 29.8 / 29.8 | 27.0 / 27.1 | 99.1 / 99.2 | 50 / 67 |
  | CR50 | 29.9 / 29.9 | 29.1 / 28.9 | 99.4 / 99.4 | 50 / 50 |
  | CR51 | 29.9 / 29.9 | 29.4 / 29.3 | 99.7 / 99.9 | 50 / 50 |
  | CR58 | 29.8 / 29.8 | 27.7 / 27.2 | 99.0 / 98.9 | 50 / 53 |
  | CR61 | 29.8 / 29.9 | 23.6 / 29.3 | 99.5 / 99.4 | 117 / 50 |
  | CR68 | 29.7 / 29.9 | 15.5 / 29.0 | 99.0 / 99.5 | 150 / 50 |

  No line with FAIL, no program missing or late, no request for memory refused.
  **The film over the way back:** in CR36 the chip takes at most 49.5 ms a picture while it plays (142 before) and the longest picture is 48 ms (150); in CR61 44.0 (122) and 42 ms (117).
  CR68 had no put-back in this drive, so the film was not seen there. The 144 ms in CR36 is one picture 1.8 s before the film, in which the game thread worked 26 ms and waited for the rest: the test run writes its log to the card at once,
  and closing it took 104 ms in that run. Without it the longest picture of CR36 is 58 ms, at the start of the race. Players do not have this.
  **A large camp that comes near:** longest call in CR5 20.4 ms (the lists) and in CR13 5.0 (the scene); the archives were handed over in 236 and 239 pictures.
  **The first grass:** "FAIL submit thread" is gone in CR31, 33, 39, 42, 50 and 51.
  Not driven again: CR3, CR29 and CR60, whose slowest seconds (24.2 to 24.6) come from the chip at its limit.
- **What would a saving bring?** `tools/on_time.py RUN...` replays the csv of a run through a model of the display queue and prints the pictures on
  time (at most two blanks) beside the game's own count; `--cpu MS`, `--gpu MS`, `--submit US_PER_DRAW` say what they would be if that were cheaper. Judge a
  pair by this, not by ms alone: a chip a little over 33.3 ms delays no single picture, but the delay adds up until one stays for a third blank.
  Against 63 whole races of the waves d25 to e8 the model is off by 0.3 points in the middle, 2.7 at worst, and reads 0.4 low on average. In e8 CR57 hangs
  on the processor alone and CR20 on the chip alone. Not in the model: the automatic resolution, which can spend a saving on more pixels.
- **A second opinion on the frame rate.** `counter 1` in `perf.cfg` reads the number that PSVshell (mode FPS) draws into every
  picture; the log lines `PERFCOUNTER` hold its pixels (15 rows of two digits of 10 pixels, five hex digits a row) and the count
  of pictures. PSVshell averages six pictures, so in a screenshot it is low when the test wrote its log just before.
- **Delay from the pad to the screen.** The log line `PERFDELAY` gives the time from reading the pad to the blank that shows the picture
  made with it: about 100 ms with `pace` 2, 68 to 85 ms with `pace` 1. A fixed limit on the pictures under way was tried and dropped:
  with 1 the delay is 67 to 71 ms, but game and GPU hardly overlap and 15 % of the pictures of a race take 50 ms; with 2 nothing
  changes. `spare` N (0 = off, Performance 8) instead begins each frame so late that its picture is ready about N ms before its blank
  (`src/gxm_device.cpp`); with 8 the delay is 65 ms on the road, 83 in the camp and 91 at a race start.
- **The submit thread.** With `submitahead` 1 (Performance) a finished frame goes to the GPU on the thread `fuelgx_submit` while the
  game thread computes the next step. Race CR1 on the console: 34.8 ms of the game thread without it, 22.4 ms with it; the delay grows
  from 83 to 89 ms. Between `RenderAndPresent` and `FinishSubmit()` (`include/fuelgx/submit_ahead.h`) the game thread must leave the
  renderer, buffers and textures alone; `FAIL submit thread: ... without FinishSubmit` in the log names a place that does not. The csv
  column `join` is the time the game thread waited for it. With `laps 1` it is off, so that the sections of a frame add up.
- **Where the brightness of Performance comes from.** With `directbb` 1 the exposure is measured from the last finished
  picture. The log line `EXPOSURE` says so for every view; Vita3K cannot read the picture and takes the estimate from the
  light times 1.28 (docs/LIGHTING.md), so no emulator picture shows what the meter does. `directexp 0` in `perf.cfg` takes
  the plain estimate. The values logged before 2026-12-24 were up to two thirds above Original.
- **What the haze and damp weather allow.** Performance takes the ground of weather with up to `drywet` percent of wetness (20; Original
  1) as dry, so that the fast ground shader draws it: the overcast races have 15 %, at which the reflection of the original is less
  than 4 % of the picture. Rain takes the fast ground shader too since 2026-12-27, with the reflection in it. `hazereach` N leaves out plants of which less than N percent of their own
  colour comes through the haze (`RetailHazeReach`), 0 draws all.
- **Water on the screen.** A drop bends a copy of the picture, and for the copy the scene ends and is drawn back. With `screendrops` 1
  (Performance) drops bend the last finished picture instead. A splash, which is as large as the distance it bends by, needs the picture
  of this frame: with `directbb` 1 the back buffer is exchanged for a spare display buffer and the old one is bent (`splashcopy` 0;
  1 takes the copy, scene `T04 ScreenCopy` in `PERFSCENES`).
- **Splitting the effects.** `fxoff` leaves some out, to measure: 1 dust, 2 tracks, 4 storm and tornado, 8 rain, motes and snow, 16 all but the
  player's. `raindrops` (12288), `rainsplashes` (1024) and `snowflakes` (12000) draw fewer drops, splashes and flakes; they are read when it first rains or snows. `winddust` N (1, Quality 2, Performance 3) draws one puff of wind-blown dust in place of N, 0 none. `partquads` and `partarea` (0 = off) limit the quads of an emitter of smoke and the thousands of pixels that all quads of a frame may cover; glows are never thinned by `partquads` or `partscale` (`partscale` 0 = no world particles).
- **Where the slow pictures are.** The last columns of the csv say what each picture shows: `x`, `z` (the player's vehicle, metres),
  `gates` (passed so far), `cars` (opponents in front of the camera, up to 60 m away), `dust` (quads), `tracks` and `screen` (draws of
  wheel tracks, of drops and splashes). The very last ones are `y` of the vehicle and the camera (`eyex` to `fwdz`, `fov` upright in
  degrees). With `pixcount 1` the list command `window <x0> <x1> <z0> <z1>` counts the pixels of a race only while the player's
  vehicle is in this rectangle; without it over the whole race.
  Vita3K counts no pixels (every program gets the same number), but its `PERFPIX` lines name the programs of the window. `paint` shows
  what one of them covers: 4 x its number `orig` + 0 opaque, 1 with holes, 2 blended draws it in a tenth of white a layer and the rest black;
  `paint 1` paints all that is not blended, to divide by.
- **Long frames by name.** `PERFLONG` lists the longest frames of a view with the sections that took the time.
- **Every part of a picture, always.** Without `laps` too, the game thread's time is split into named parts that add up to the
  whole picture: the csv columns `p:<name>` at the end of each line (microseconds) and the log line `PERFPARTS` (means).
  `p:update` is what has no part of its own, `p:join` the wait for the submit thread, `p:present` the end of the picture,
  with the wait for the screen, `p:jobwait` the wait for the two workers; the line `PERFJOBS` says for what: great walls, ground and the small map's
  roads on one, plants and the drivers' poses on the other, each in its order (csv `walls`, `groundjob`, `roadjob`, `plantjob`, `riderjob`,
  microseconds). The parts per draw still need `laps 1` (`PERFLAPS`). `laps 2` also splits the parts inside a draw: `picktexture` and `pickpixel` come out of `programs`, `bindprogram` and `bindtexture` out of `state`, `flushblocks` to `pixelwrite` out of `uniforms`. It sets about 6,800 marks a picture instead of 2,600: compare its parts with each other, not its sums with `laps 1`. `PERFCOUNT` also counts `smokes`
  (smoke and fire placed around), `smokesteps` and `smokeparticles` (simulated), `smoketoned` (quads that `smoketone` changed), `vehicles` (others and their drivers, queued).
- **Smoke, drivers and vehicles out of sight.** Switches of `perf.cfg` or a `set` line, for on and off in one launch:
  `nightless` 100 in Performance and Quality, 0 in Original (0: dark places at night as red as before 2026-12-29), `nightshift` 1 in Original, 0 in Performance and Quality (0: no night shift of the single pixel, see [LIGHTING.md](LIGHTING.md); measure it with `resstep`, not with `renderscale`, which shrinks only the picture without it), `exppartly` 1 (0: the exposure meter counts a white channel beside one that is not white as strong light, as before 2026-12-28), `groundrock` 1 in Quality (0: no fine materials on far rock), `propdunes` 1 (0: props also where dunes raise the ground by more than a metre, as before 2026-12-28; only in `perf.cfg`; `props=` in the lines REFVIEW PROPS), `propcards` 1 (0: no turned pictures of the props: tall grass, dust and smoke far away, see [PROPS.md](PROPS.md)), `bigtex` 100 (textures of 512 for placed objects from this radius in metres on, 0: none; only in `perf.cfg`), `glowtone` 2 (1: one gain for all colours, 0: dim glows of fires keep the share of bright ones), `windturn` 1 (0: steady wind, none on smoke), `rainmist` 4 in Original, 2 in Quality, 0 in Performance (puffs of mist at once in the heaviest rain, 0 none), `smokeshade` 1 (0: smoke does not take the shade of hills, buildings and trees), `paintshade` 1 (0: in the shade of hills paint keeps its mirrored sky and highlight), `cubeagain` 1 (0: the reflection cube keeps the coarse ground it was drawn with right after a jump), `shadowhours` 1 (0: shadows until 22:00 and from 6:00, not until 21:30 and from 6:30), `hglowsun` 180 (360 until 27 December), `hglowthings` 60 (metres within which nothing gets the golden glow while a low sun stands in open sky, 0: near things get it too), `hglowopen` 10 (percent of the golden glow and veil left with the sun in open sky, 100: all of it, as before 2026-12-27), `suntone` 2 (1: also thin smoke dims the disc, 0: the sun's disc fades behind camp smoke, as before 2026-12-26), `smoketone` 2 (1: one alpha for the three colours, 0: smoke brighter than white is cut to white before it is blended, as before 2026-12-26), `partsleep` 1 (0: smoke beyond `partdist` is simulated although it is not drawn), `detailstep` 0 (1: far objects fade out sooner under lasting load, see Automatic resolution), `riderjob` 1 (poses of the drivers on
  the worker after the plants; 2 before them, 0 on the game thread), `vehcull` 1 (0: vehicles and drivers beside the
  picture are queued too).
- **Waiting less.** Three more: `soundfirst` 1 (the sounds are worked out before the game waits for the submit thread; 0
  after it), `mapjob` 1 (the roads of the small map are made on the worker after the ground; 0 with the HUD), `partplaces` 1 (the largest smoke
  and fire effects get the draws of a picture, 0: the first of the list; `partleft` in the lines REFVIEW CATS counts those without a place), `partview` 1
  in Performance and Quality (smoke out of view moves in steps of up to 0.2 s, not in every picture; 0 as before).
- **Lists before the wait** (`listahead` 1; 0 as before): every 15th tick the streamer lists what of the map is near. It does so
  before the game waits for the submit thread now, not after it. What goes, what is loaded and what is uploaded still waits. After a jump,
  and when an archive has to go, everything stays behind the wait. The csv names the parts of a streaming step, in microseconds: `near`
  and `placed` (every 15th tick), `archives` (camps and races, the same tick), `proplist` (the list of the props, 7 ticks later; `proptake` = its taking over), `upload`.
  Together they are most of `sector`. On the console (`71b2999`, CR58) the longest `proptake` fell from 11.6 to 3.1 ms with 1. In Vita3K no archive is loaded while CR1, CR2, CR57 or CR58
  runs (`archives` under 0.03 ms in every picture): the long pictures of a race every 15th tick are `proplist` and `near`. CR54 loads one
  on the way, as free ride does when a camp comes near (next point).
- **Tiles before the wait** (`tileahead`, on in Performance and Quality; 2026-12-29): plants and ground take over finished tiles and choose those of the picture before
  the game waits for the submit thread, not after it, with the camera of the same picture. On the console the two take 0.85 and 0.95 ms a picture in CR57, 0.87 and
  0.97 in CR3, and late pictures wait 9.8 and 8.7 ms for that thread, so it should count in full there: by `tools/on_time.py` 1 ms less brings CR57 from 97.0/97.6 to 98.0/98.7 % and CR3 from
  95.3/95.2 to 96.6/96.6. After a jump, a change of detail, in films, menus and the count before a race everything stays behind the wait. No memory is held longer.
  Measured on the console (e12, `c050a5ad`, two drives a race, ms a picture, 1 less 0): CR57 Performance `cpu` -1.46 +-0.24, `gpu` -0.36 +-0.16; CR3 Performance -1.77 +-0.25, -0.87 +-0.24, `join` -0.58 +-0.30;
  CR57 Quality -1.15 +-0.36, -0.25 +-0.21, `join` -0.53 +-0.29; the control pair `nothing` shows no difference.
  It is done before `StepWorldStreaming`, which waits in every picture. Flip it: `flip 90 tileahead 0 1 nothing 0 1`; compare `join` and `cpu`.
  New vertices go to their buffer by `gxm::WriteUnusedVertices`, which leaves alone what the submit thread reads of it: `LockVertexBuffer` resets the order of the colours, and a draw would then turn them round once more.
  The buffers are marked as "colours already in order" when they are made. Until 2026-12-29 the first tile of each buffer did that by a lock: two
  waits and two lines `FAIL submit thread: LockVertexBuffer` in CR50, where the first grass (two buffers) comes only during the race.
  **Check:** `set arenacheck=1,submitdelay=100` before a race looks through the indices of the last four pictures at every write of a tile and says `FAIL arenacheck` when one of them reads those vertices;
  `submitdelay` holds the thread until the game waits for it (100 ms at the most), so that it reads after the write (without it hardly a write in Vita3K comes while it works; the line `arenacheck` counts them). `arenacheck=2` uses ranges again at once: then it has to complain.
- **World objects chosen from a small table** (`worldsearch`, on in Performance and Quality; 2026-12-29; console, CR57 in Quality, flipped: `cpu` -1.08 +-0.18 ms): for each view and each shadow slice the game looked at every placed object, about 930 in CR57
  and CR3, to draw 10 to 90 of them. With 1 it goes through a table with the sphere of each object of an archive, and with the place and the distance at which it has faded out for
  each object of the map (`include/fuelgx/world_search.h`), and looks only at what is left (about 100 for the shadow, 200 for the view). The choice has a margin and the old rules still decide, so the
  picture is the same. In Vita3K the search of both passes falls from 0.84 to 0.46 ms a picture. Flip it: `flip 90 worldsearch 0 1 nothing 0 1`; compare `p:castworld`, `p:worldqueue` and `cpu`.
  **Check:** `set worldsearch=2` looks at all of them and says `FAIL worldsearch` when one that is drawn was not chosen; with `worldsearch=3` too few are chosen and it has to complain.
- **Ground behind hills in pieces** (`hillpieces` 3; 1 = whole blocks, in all modes. Was on in Performance and Quality for a few hours on 2026-12-29, until the console measured CR20 in Quality: chip -0.14 +-0.36 ms, submit +0.17 +-0.23, worker (`groundjob`) +1.50 +-0.25): the ground is left out in blocks of 6 x 6 cells when nearer ground hides them. Each block
  counted as one box, so a crest hid no more than the lowest point at its foot does. With 3 a block is looked at in 3 x 3 pieces with their own lowest and highest points, and the view in 256 columns
  instead of 128; a block goes when all its pieces are hidden. Only the main view asks this, the shadows, the headlights and the reflections do not. Counted on the Mac from 124 cameras noted on the console,
  triangles less a picture in Performance and Quality: CR57 6,200, CR3 6,600, CR9 6,800, CR20 3,000, free ride 8,400 of 25,000 to 47,000. The search takes
  0.45 million instructions of the ground's worker instead of 0.27 (the first version 1.07; now four numbers at a time, without divisions and with half the sorting), 0.5 to 0.9 ms more there (estimated), and
  up to 119 KiB for its lists (Original 270); the heights take 288 bytes a tile, also with 1 (up to 157 tiles are drawn, some more are kept). On the console nothing waits for this worker: in CR57, CR20 and CR3
  (waves e12 and e13b) `p:jobwait` is 0.02 to 0.03 ms, the worker is busy for 4 to 7 ms of the 9.5 to 12 the game thread needs before it asks; only with `thinghide 1` in CR20 1 % of the pictures wait at all. Flip it: `flip 90 hillpieces 1 3 nothing 0 1`; compare `gpu`, `groundjob` and `p:join`.
  **Check:** `tests/hill_pieces_test.cpp` draws the ground from these cameras: no pixel of a block left out lies in front of the ground, with 1 or 3. Through the gaps between tile sizes (next item) one sees more sky with 3: 58
  pixels a picture on average instead of 18, so `groundedges 1` belongs to it. In Vita3K (Quality, the walls drawn) 3 saves 4,125 triangles at one open place and 2,980 at another, with no draw more or less.
- **The bed of a lake** (`lakebed` with `lakelid`, both 1 in Performance and Quality, 0 in Original; 2026-12-29; console, CR20 in Quality: chip -1.5 +-0.5 ms over the race, -2.0 +-1.5 ms at the places below; the ground's thread +0.3 ms; CR3 nothing shown): in Performance and Quality the lake is drawn opaque, and its bed was sent all the same. CR20 has its
  slowest pictures on the bridge over the lake at x -53150 z 200: there 21,000 to 25,600 of 50,000 triangles of ground are bed that only the water hides. With `lakebed 1` a block of 6 x 6 cells stays away when it lies
  below lake cells of the picture altogether and nothing open lies between it and the eye (`src/retail_ground_lake.h`): a line of sight to the bed comes down to just below the water somewhere, and where the ground or the
  drawn lake is higher than that, it has met one of them before. Rivers are see-through and count as open, and so does water that is not built yet. Off by itself where the lake is not opaque (Original, a sunk vehicle),
  with the eye less than 2 m above the water, and without `groundedges 1`. Shadows, headlights and reflections are as before.
  `lakelid 1` puts a lid of a few large triangles just below the waves into the water's own mesh (110 to 145 triangles a picture, no draw more): the waves open cracks between water tiles of two sizes, through which one saw the bed.
  Counted on the Mac, all triangles of ground and water: CR20's slow poses 57,300 / 59,300 / 58,300 / 60,400 / 62,300 to 33,100 / 40,500 / 36,900 / 37,600 / 38,900; CR3 at (-51287, -30043) 47,700 to 36,900,
  its other slow place 43,200 to 42,400; CR57 has no lake (all with `hillpieces` 1). It works on the ground's worker (`groundjob`): 0.15 to 0.17 million instructions more a picture over a lake and up to 0.1 more when the water changes tiles, next to none without a lake (counted on the Mac); against that some 300 blocks need no indices
  (not counted). `hillpieces` 3 took 0.18 million more and the console showed +1.5 ms for it, so expect 1 to 1.5 ms more there (estimated); it only matters if `p:jobwait` rises.
  **Measure:** Quality, CR20 with `flip 90 lakebed 0 1 nothing 0 1`; compare `gpu`, `groundjob` and `p:jobwait`, best at the places with x -53250 to -53050 and z 50 to 350. `t:terrain` fell by 16,400 +-8,800 there.
  The bed's vertices are what is saved, no pixels (the chip never shaded them), so the gain is the one of triangles, about 0.6 ms per 10,000 as with `landhide`: 1.1 to 1.4 ms there (estimated).
  **Check:** 2 follows 18 lines of sight to every block left out by another way and says `FAIL LAKEBED check` in the log when one comes through, 3 lets this check believe that every second water tile is missing, so it has to find some
  (both cost time). In Vita3K 0 of 2.4 million lines came through in a race of CR20. With `stilltime 1` the bed left out changes 1 to 11 pixels by more than 2 of 255 at the slow poses of CR20, as many as move at a pose of CR57 without
  a lake; the lid turns thin light lines on the water into water (up to 1,000 pixels at a shore), which is why both are off until somebody has looked at them. `tests/lake_bed_test.cpp` draws ground and waves from 169 cameras of races, free ride and shores: no pixel of a block left out in front. `ground_hole_frames` knows nothing of it.
  `v:terrain` in the csv counts the indices of a draw at most, not different vertices: about three for each triangle of ground.
- **Gaps between tiles of two sizes** (`groundedges`, 1 in all modes, 0 = as before; 2026-12-29, not measured on the console): where two sizes of tiles meet, the coarser one moves to the next size before the finer
  one has arrived, and leaves gaps of up to some metres. The far ground or the sky shows through them. Starting the change later cannot close them with our tile distances (the coarser tile would have to be done
  before it may begin), so nothing of the ground that is seen today is moved: with 1 a tile hangs a wall down from its sides towards a tile of another size in front of it, with the colours of its edge. Counted
  on the Mac from the same 124 cameras: 227 pixels of gaps a picture in Performance and Quality (Original 196), 0 with the walls, for 500 triangles a picture (Original 760) of the 25,000 to 47,000. The walls take
  16 vertices for each material of a tile that has all of its sides: in CR57 126,800 instead of 123,400 vertices a picture in Performance and Quality, 259 KiB of the tile buffer at the most (Original 549), and
  0.5 to 1 % more time to build a tile (counted on the Mac; the buffer itself stays at 27 MiB, see [GROUND.md](GROUND.md)). With the tile distances of the original game (2.0625 times the size everywhere) the same count gives 8 pixels: the
  gaps come from our shorter distances, in Original too. Only the view, not the shadows and the reflections, has the walls. Flip it:
  `flip 90 groundedges 1 2 nothing 0 1` (2: the tiles have walls, they are not drawn); compare `gpu`, `groundjob`.
  **Check:** `tests/hill_pieces_test.cpp` draws the walls as the game does and fails when a pixel of a gap is left.
- **Draws that were asked before** (`drawmemo`, on in Performance and Quality; 2026-12-29): for every draw the submit thread chose the technique, the programs, the flags and the textures anew. In CR57
  95 % of the draws ask exactly what an earlier one asked. With 1 the whole question (contents of the material, shader, flags, lights, target ...) is looked up in a table of 1,024 and the finished answer is
  used (`draw_memo.h`); the shadow map, the headlights' picture, the depth and copies of the picture are still found for every draw. The table takes 256 KiB of main memory, reserved at the start, also with 0.
  An answer ends when one of its textures is released or made anew. The whole table is emptied when a tunable or the preset changes, with the size of the picture, at a race's start or restart, when an archive
  comes or goes, when programs are released and after any pause of a second (loading, standby). Then the draws are worked out as before. Flip it: `flip 90 drawmemo 0 1 nothing 0 1`; compare `submit`, `p:join`, `cpu`
  and `wall`. **Check:** `set drawmemo=2` works everything out all the same and says `FAIL drawmemo` when the table has another answer; with `drawmemo=3` nothing ends an answer and it has to complain.
  For 3 drive several races in a row, or in Performance with `flip 90 groundext 0 1 nothing 0 1`: in one race alone nothing may change, and then it is silent.
  On the console (wave e13b, CR57 in Quality, flipped in two drives): `submit` -2.56 +-0.30 ms, `cpu` -2.12 +-0.38, `wall` -0.64 +-0.31, `gpu` -0.57 +-0.28. A whole race there with it and `worldsearch 1`: 98.4 % of the
  pictures on time instead of 92.1 and 92.4. In Vita3K 2 had no complaint in CR57, CR20 and CR3 in both presets, CR54, CR55, races at night, camps, storm and rain, with other vehicles, damage, a new livery and the
  preset changed during a drive. Of 78 moments with 0 and 1, 77 are the same in every pixel; in one of CR10 at night 13 pixels were 1 or 2 of 255 off, and in a second drive the same moment was the same too.
- **The smaller of two numbers in one comparison** (`fastmin`, on in all modes; 2026-12-29; console, CR3: `cpu` -0.5 +-0.3 ms, `plantjob` -0.3 ms): `fminf` and `fmaxf` of the console's C library ask a
  second function about both numbers, about 45 instructions a call. At the start of CR3 in Quality a picture makes 26,000 such calls, 12,000 of them for the smoke, 9,000 for the plants and 3,000
  for the sound. The program now has its own two functions with the same results in one comparison (`fast_minmax.h`), for every caller. Flip it: `flip 90 fastmin 0 1 nothing 0 1`; compare
  `p:particles`, `cpu`, `run`, `sim` and `plantjob`; 0 costs what the library cost. **Check:** `set fastmin=2` works out both and says `FAIL fastmin` at a difference; with 3 one is wrong and it has to complain.
- **Smoke outside the picture** (`partsave`, on in all modes; 2026-12-29; console, CR3: `cpu` -0.4 +-0.3 ms over the race): an effect that is partly in view had all its quads fitted to the tone curve and drawn, at the start of CR3
  45 % of them (120 of 265) for nothing, over drives in CR3, CR57 and CR20 28 %. With 1 they are left out before that, and a part of an effect with no quad in view costs no draw. What lies near the sun's disc stays, for the smoke in front of the sun.
  In Performance each quad's size and colour were also worked out twice, now once. Flip it: `flip 90 partsave 0 1 nothing 0 1`; compare `p:particles`, `cpu` and `submit`. **Check:** `set partsave=2`
  looks at the four corners of each quad that 1 leaves out and says `FAIL partsave` when it can be seen; with 3 too many are left out and it has to complain.
- **Tiles of the plants found without a division** (`ringstep`, on in all modes; 2026-12-29; console, CR20: no gain shown): in every picture the game thread looks through about 650 tiles of plants, for the next one
  to make and for those still missing. Each took four divisions to find its place in the window (2,600 a picture; the processor has no instruction for them) and its distance to the viewer, although nearly all are there
  already. With 1 the places of a row are counted on (`tile_ring.h`), and a tile that needs nothing is passed over before its distance is worked out. Flip it: `flip 90 ringstep 0 1 nothing 0 1`; compare `p:vegupdate`
  (0.8 ms before) and `cpu`. The thread `fuelgx_props` goes through its cells in the same way: about 1,300 cells and 5,200 divisions a picture before, on a core it shares. **Check:** `set ringstep=2` looks both ways and says `FAIL ringstep` at a difference; with 3 one answer is wrong and it has to complain.
- **Tiles of the ground found without a division** (`groundfind`, on in all modes; 2026-12-29; console, CR20: no gain shown): choosing the ground tiles of a picture asks about 1,600 times whether a tile is there. The hash map took a
  division with a long quotient for each (80 to 100 cycles) and one more for every neighbour it passed. With 1 a table with a power of two places answers (`src/key_table.h`); the map stays and keeps the order. Flip it:
  `flip 90 groundfind 0 1 nothing 0 1`; compare `cpu`. **Check:** `set groundfind=2` asks both and says `FAIL groundfind` at a difference; with 3 one answer is wrong and it has to complain.
  Other functions of the C library were counted at the same places (CR3, CR20, CR57 in Quality) and stay: `floorf` and `ceilf` 1,500 calls a picture on the game thread, `powf` 400 to 700, `memcpy` of 15 to 25 bytes about 2,300
  on the submit thread, 64-bit divisions 1,000 on the sound thread. None of them would give back 0.2 ms of the game or submit thread with the same bits.
- **The roads of the small map written once** (`hudwrite`, on in Performance and Quality; 2026-12-29, on the console driven only together with the rest): a worker made them in ordinary memory and the game thread copied them into the 2D batch after the wait for the
  submit thread, about 9,000 vertices (210 KB) a picture in CR57, 1,000 in CR20. With 1 the worker puts them at the end of the batch buffer of the same picture (`BatchSetAside`, up to 16,384 vertices, no memory of its own); the HUD
  only queues them. When they do not fit, or the HUD asks for another place, they are copied as before. Quads also stop reading the batch's uncached memory back for their joins. One or two draws more. Flip it:
  `flip 90 hudwrite 0 1 nothing 0 1`; compare `p:hud`, `cpu` and the column `roadjob`. **Check:** `set hudwrite=2` compares what the worker wrote (`OK hudwrite` or `FAIL hudwrite`); with 3 one vertex is wrong and it has to complain.
- **Archives beside the game** (`archahead` 1; 0 as before): the archive of a camp was read, unpacked and put together on the game thread.
  On the console that was picture 2760 of CR54 on 2026-12-26: 153 ms, of it `archives` 86.4 and `upload` 40.7. A thread of its own does it now,
  and the game thread takes the finished archive over at the next look at the map, every 15th tick. A camp is asked for from 5,000 m, so
  some ticks more are not seen. After a jump, behind the loading picture and for the archives of a race the game thread reads as before.
  A take-over gives a line `PERFNOTE` with the file and the time it was read beside. In Vita3K, in fixed steps, CR54 to the finish and a ride
  of 13 km on which two camps are loaded are the same with 1 and 0; a camp comes 15 pictures later, and `archives` stays under 0.5 ms (0:
  up to 294 ms). Highest size of the heap there 114,140 KiB with 1, 114,508 KiB with 0.
  The tour over the map (72 stops, one run each) holds with both, nothing left out: heap in use the same, highest size 149,336 KiB with 1, 145,560 KiB
  with 0 (of 160 MiB; an older build of the night before 136,224 KiB), least free graphics memory at a stop 24 MiB with 1, 28 MiB with 0, on average
  1.6 MiB less with 1; cause not known. The upload of the camp is still one long picture.
  On the console (`f0e4bb8`, CR54, a fresh start for each, 6,199 pictures, 99.74 % on time with both) the longest picture there took 165 ms with 0
  (`archives` 77, `upload` 67) and 91 ms with 1 (`archives` 0, `upload` 70). Two races in one start mislead: the second finds the file in the
  system's cache. The whole race with 1 (`25705db`): 99.81 % on time, no gap in the music.
- **An archive in pieces** (`campslices` 1; 0 as before, live): the upload of a camp was one picture of 67 to 70 ms on the console (CR54 at
  x 1345, z 16123). It is on the game thread, and neither a file nor a lock is in it: in Vita3K 17 of its 20 ms are two buffers that hold
  copies of many small parts (`BuildStaticBatches`, `BuildCasterBuffer`), the textures and meshes take under 2. Now each picture does as much as
  the limit of 96 KiB allows for the map, which goes first, and the archive is drawn when all of it is there. The limit counts bytes and
  not time, so a drive in fixed steps stays the same (`upload_pieces.h`). In Vita3K, CR54 in fixed steps: longest upload there 20.0 ms before,
  1.7 ms now, spread over 25 pictures; the draws and triangles of the world around it are the same in every picture, because the camp is 5 km
  away. After a jump and behind the loading picture everything still comes at once. A line `PERFNOTE` gives the number of pictures and the longest
  call of each step. **On the console** (build `eb80b39f`, Quality) it holds for CR54: 25 pictures, the longest call 3.7 ms.
  In CR5 (tanker) and CR13 (Crater Lake) the camp still stopped the picture there: 162 and 151 ms, and 57 to 66 ms at three more places. Five calls were not
  cut at all, or did work they did not count. Since 2026-12-30:
  the list of the nodes (137 ms) comes node by node, and the walk through all vertices of each draw group is done by the thread that reads the archive
  (`MeasureDrawGroups`); copies that no longer fit into a full batch are turned down before their vertices are turned, and count; a texture of more than
  128 KiB is filled over several pictures (`FillLater`, `gxm_internal.h`; it was one of 1024 x 1024); the vertices of the shadow casters go straight into their
  buffer instead of through 1.7 MiB of heap; and pieces of main memory up to 2 MiB take the block kept ready (`gpuspare`), because the system needs about 12 ms
  for each MiB. While that block is being made, the archive waits a picture; not for one the system has refused, and never more than 30 pictures (`SparePatience`: at first a block that never came would have kept the camp away for good).
  In Vita3K, CR5 in fixed steps, longest call: scene 2.1 to 3.4 ms before, 0.6 to 1.0 now; lists 32 to 48 before, 1.7 to 2.7 now (three runs, one of them CR13). The camp is there after 228 pictures instead of 234,
  12 MB of main memory are free at the end of that drive instead of 8, and a checksum over the lists, vertices and walls is the same for all four archives of CR5 and
  of CR13, the Crater Lake camp included; so are the finished memory and the smallest alpha of every texture above 128 KiB (87 and 86; two of the CR5 camp are filled over several pictures, none in CR13).
  In CR2, the race with the least free memory, no camp comes in the whole race; 14 MiB of main memory are free at the start and 10 at the end, 24 of video memory, and nothing is refused. With less than 14 MiB of main memory free no block is kept ready, and a stop of about 20 ms remains possible.
  On the console (`9a7463e5`, 30 December) the longest call is 20.4 ms in CR5 and 5.0 in CR13, and no picture of either race takes longer than 59 ms ("After the repairs").
- **Races in a row** (since 2026-12-29). Up to `c050a5ad`, race after race without a new start could run out of graphics memory (`FAIL sceKernelAllocMemBlock`), from
  CR6 on: a camp stays loaded wherever the player goes next, as in the original (16 MiB), what is released waits some pictures for the
  GPU (up to 9 MiB), and the opponents of the race before went only after the new place had come. Now, behind the black screen, the opponents and result
  pictures go first and everything released is free before the new place is read (`leavefirst` 1; 0: as before). If less than 48 MiB of main and
  video memory together are free then, the camps left behind go, too (`leavecamps` 48; 0: they stay; -1: as up to `c050a5ad`). Never at a restart of the same
  race, and never a camp that the next picture would ask for again. 48 is: the largest place takes 26, each of the two memories keeps 8
  free (`gxm_memory.cpp`), 6 are a reserve. Log lines: `LEFT BEHIND: <MiB> free, race <n>, archives <before>, now <after>`, and `MEMORY LOWEST since the
  jump` at the start of a race and `until this jump` before the next one: the least that was free, main and video, and the blocks refused.
  In Vita3K: all 72 career races in a row, in two sessions, Performance and Quality: none refused, at least 8 MiB of main and 16 of video memory free; ten races from
  the menu with MUSIC on All, music packs and own files: 8 and 16. Leaving CR4 by the pause menu is the tightest: 8 and 11.
  Loading: in the row of 72 six races read a camp again that had to go, 0.8 to 2.3 s of work in Vita3K: CR3 (29 MiB), CR19 (17), CR8 (13), CR27 (11),
  CR69 and CR71 (8 each); the others read what they read before. With `leavecamps -1` and `leavefirst 0` CR6 is refused 4 to 7 blocks and the player's own vehicle is missing there,
  in one run in CR7, too. The start pictures of the other races of a row of 28 are the same with and without.
  **On the console, 30 December** (build `4464d413`, before the last two changes to the sound, PCH-2000, Quality, two races in Performance): one start, 58 minutes with the loading, 16 races of 90 s, three jumps on the map, and four times five minutes in the free ride at three camps, one of them at 22:00.
  No line with FAIL, no program missing or late, no block refused, no crash. Least free: 8 MiB of main memory (CR5, the first race) and 15 of video memory (CR3).

  | Race, in this order | Average | Slowest second | On time, % | Longest picture, ms | Heap in use, KiB | Arena, highest so far, KiB |
  |---|---|---|---|---|---|---|
  | CR5 | 29.9 | 29.2 | 99.7 | 50 | 70,070 | 96,812 |
  | CR13 | 29.8 | 28.0 | 99.0 | 50 | 88,457 | 115,640 |
  | CR2 | 29.6 | 26.0 | 97.2 | 50 | 90,585 | 116,576 |
  | CR6 | 29.9 | 29.5 | 99.9 | 49 | 94,765 | 124,304 |
  | CR7 | 29.9 | 28.3 | 99.4 | 92 | 96,663 | 130,204 |
  | CR8 | 29.8 | 26.5 | 98.6 | 50 | 92,763 | 130,964 |
  | CR9 | 29.8 | 27.0 | 98.7 | 59 | 95,501 | 133,228 |
  | CR10 | 29.9 | 28.5 | 98.9 | 50 | 95,244 | 136,436 |
  | CR20 | 29.6 | 25.5 | 97.9 | 50 | 89,910 | 136,436 |
  | CR3 | 29.3 | 24.6 | 97.9 | 50 | 93,571 | 136,436 |
  | CR28 | 29.9 | 27.6 | 99.5 | 83 | 92,214 | 136,436 |
  | CR60 | 29.4 | 25.0 | 96.1 | 100 | 92,734 | 136,436 |
  | CR2, Performance | 29.9 | 29.3 | 99.6 | 50 | 92,559 | 137,388 |
  | CR13, Performance | 29.9 | 28.8 | 99.6 | 50 | 94,753 | 140,396 |
  | CR5 | 29.9 | 29.4 | 99.7 | 49 | 90,526 | 140,396 |
  | CR2 | 29.5 | 26.0 | 96.9 | 50 | 92,786 | 140,396 |

  The first and the last race are the same: CR5 29.9 and 29.9, CR2 29.6 and 29.5 with 26.0 in the slowest second both times. The heap in use stays between 88,000 and 97,000 KiB from the second race on. Its arena still grows a little, 136,436 to 140,396 KiB
  over the last eight races, with a limit of 163,840: a session of many hours is not covered by this. The music had no gap; one read of the card took 11.3 s, and at least 4.6 s of music were ready at any time.
  The longest pictures: CR60 100 ms (74 in `sound`), CR7 92 (68 in `dust`), CR28 83 (55 in `stream`) and 63 (44 in `dust`: the first rain or snow, below), CR9 59 (38 in `water`). All but that of the rain came once and are not explained. In CR7 it was not the rain or snow:
  their buffers were made only in CR28, six races later, and they stay until the game ends.
  **The time in the free ride says little about the speed:** at the first camp, by day and at 22:00, the vehicle stood still for more than half of the time after about 400 m, at the third camp nearly all of it; only at the second did it drive, 2.7 km.
  After a jump to the first camp two pictures took 0.8 s (plants) and 2.25 s (an archive read by the game thread) in the first second there, both times; not after a fresh start. The test puts the vehicle down without the loading picture of the
  game, so whether a player ever sees this is not known.
- **New blocks of graphics memory** (`gpuspare` 1, at most 4; 0 as before): single uploads of 24 to 41 ms with no archive, in 46 pictures of the
  waves e7 to e9. In CR20 it is always the same place (x -53341, z 359) and the same two textures of about 6 ms each; in the runs with the
  long picture the second one takes 36. In the runs without it, a picture nearby has a jolt of the same kind elsewhere: `p:water` 25 and
  27 ms, `p:castworld` 17, and `p:dust` 25 (below). All of them ask for buffers or textures, so the likely cause is the block of 2 MiB that
  the first one without room has to ask of the system. For the main memory the console confirms it (waves e12 to e14): 38 blocks of 2 MiB took 21 to 1,116 ms each, half of them more than 58, all beside the game. In video memory one takes 1 to 2 ms. When this was written it was not proven: `gpublocks` is too coarse for one block in a drive, and in Vita3K
  a block costs 0.1 ms and none is made at that place. An empty block is now kept ready by a thread beside the game (`fuelgx_gpu_spare`), and
  the last block that gets empty is kept instead of given back. With less than 14 MiB of main memory free none is made, below 8 MiB
  it is given back. Every block asked of the system or given back during a measured part gives a line `PERFNOTE` with its size and the time of
  both calls; "beside the game" marks those of the thread (before 2026-12-30 it marked others, too). A piece of 256 KiB to 2 MiB takes room in a block that is there, or the one
  kept ready, when it belongs to an archive in pieces; for anything else, behind the loading picture, and when none is ready, it still gets a block of its own.
- **Taking over the list of the props** (`takemerge` 1; 0 as before): on 2026-12-26 this was the longest picture of CR58 on the console,
  34.8 ms in `proptake`. The game thread built a map of all placed parts for it, one heap call each; whether their number or a wait for the
  heap's lock made it long was not told apart. The worker sorts the list now, and the take-over makes no heap call. One of more than 5 ms
  gives a line `PERFNOTE` with the number of parts after the measured part. Not measured on the console yet.
- **Shadow casters without holes** (`castersolid` 1, read when an archive is loaded, so a switch counts only after a race far
  away): the answer whether a texture has holes is noted before the upload takes its pixels. From `d6fd741` to `0a6dff0`
  every caster of a streamed archive took the dear program with the alpha test. The log line `PERFCOUNT` gives the
  triangles of both kinds, `shadowsolid` and `shadowtested`.
- **Single long pictures of wave e14** (72 races, 207,800 pictures, build before 2026-12-30), where one part took 12 ms or more over its usual time:
  - `signs` 25 to 66 ms (CR22, CR38, CR41): once a second the signs of all gates get their height, and the exact ground of a gate far off means
    building the roads and places around it. That table holds 8 km, so they push out those around the player and are built again soon. In Vita3K a place that is not
    loaded takes 20 ms on average and 69 at most, a loaded one 0.06. Since 2026-12-30 a sign more than 1 km away takes the height of the landscape until its ground is loaded.
    In Vita3K the dearest round of CR22 while driving took 37 ms before and 0.4 now; the signs within 2.3 km stand the same, those beyond 2.7 km up to 4 m higher or lower.
    On the console (`4464d413`, 30 December) the longest picture of CR22 is 53 ms instead of 71, and `signs` is in none of its long pictures any more.
  - `dust` 23 to 60 ms (CR21, CR28, CR44, CR68, CR69): the drops of the rain (1536 KiB) and the flakes of the snow (1500 KiB) are made when it first rains or snows, 17 to 22 ms
    each for the main memory and 6 to 11 to fill them. Since 2026-12-30 they lie in video memory while that has room, and 2,048 are filled in each picture.
    Their vertices have no colour that would have to be turned round for the graphics chip (declaration 22), so no draw goes over the whole buffer again: counted
    in CR28 and CR69, 0 times in the pictures that fill them and the 30 first ones.
    On the console (`4464d413`, 30 December) this holds only while video memory has room. After a fresh start CR28 has 51 ms as its longest picture instead of 78. In the session of 58 minutes there was less room and both buffers went to main memory:
    two new blocks of 1536 and 1500 KiB cost 19 ms each in CR28, `dust` took 44 ms and the picture 63. So once in a longer session such a picture remains.
  - `castground`, and most in `vegupdate` and `navigator`, about 19 ms each: **the log of the test run itself**. While `console_run.flag` is there, each line
    is written to the card at once. All 54 in `castground` are a line `LANDHIDE on` or `off`. Players do not have this.
  - Not explained: CR59 picture 2122 (`setup`, 58 ms) and CR31 picture 1493 (`sound`, 33 ms). The game thread did not work but waited; there is no log line, no new block, and the
    lock of the mixer waited 1.9 ms at most.
- **Buffers written in every picture** need three sets, one for each picture the GPU may still read. `framesets` 3 (2: as
  before; works in a `set` line) sets how many the dust, the wheel tracks, the drops and the tornado use. With two, every lock takes
  new memory, and when no GPU block has room, a block of 2 MiB is made and given back again and again: about 25 ms in the part `p:dust`,
  exactly every third picture. `PERFCOUNT` counts both per picture, with decimals: `renames` (locks that took new memory)
  and `gpublocks` (blocks asked of the system). In a drive over loaded ground both belong at 0.
- **Lightning.** `lightning` 0 none, 1 (standard), 2 without the white flash ([LIGHTING.md](LIGHTING.md)). Not measured yet: CR3, which has full
  clouds, with 0 and 1; the longest picture counts, that of a strike.
- **Tornado as the original.** `tornadolook` 0 the port's own, 1 (standard), 2 one in every race, 900 m ahead; `tornadodust` 0 to 64 quads at its
  foot ([WORLD_OBJECTS.md](WORLD_OBJECTS.md)). Not measured yet: CR21, start and the first minute, `tornadolook` 0 and 1, in Performance and Quality.
  What it does, each to be measured with 0: `tornadoforce`, `tornadobreak` (many pieces lying about cost most), `tornadothings` 0 to 17
  pieces, `tornadoedge` metres of soft edge. A number above 2 for `tornadolook` stands it as many metres ahead: 250 with CR54 has it on the
  road, takes all opponents and throws the trailer.
- **Sand storm of CR54 as the original.** `stormlook` 1 (standard; 0: before; read when a race loads): the four closed walls of sand of the
  original instead of the port's sheet and clouds ([WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Sand storm"), and no tornado in CR9, CR72 and the challenges called "tornado race". `stormlook 2` shows all four from the
  start, for pictures. Worked out along the route on flat ground, so an upper bound: a wall is in the picture on a third of the way, in one
  layer everywhere, and covers .22 of it in the middle case and .68 at most, just before it fades away. Inside a wall there is only the fog, which draws nothing. On the
  console (71b2999, Performance, the first 5 minutes): at the first wall 100.0 % of the pictures on time (99.7 without), GPU 32.8 ms
  (32.6), resolution one step down there; the rest of the drive as before. The walls are made behind the loading picture: 2.0 s the
  first time, 0.05 s after that.
- **The first use of a shader program costs a read from the card**, 3 ms and much more when something else reads too (the
  csv column `shaderload`, microseconds). `usedshaders` 1 reads the programs of earlier launches while the game loads:
  the list is `ux0:data/fuelgx/usedshaders.txt`, one line `USED SHADERS` in the log says how many. The game adds to it
  behind the black screen, in a menu outside a race and at the end. So measure from the second launch on, or with a list of
  a tour; without the file, or with `usedshaders` 0, a race is as in a first launch. docs/SHADERS.md, 11.11.
  A tour of the races alone does not fill the list: the vehicles a player may choose asked for 52 programs more in Performance and 62 in
  Quality (counted 2026-12-30 with `set usedshaders 0`). So a tour also needs a pose list with `vehicle 0` to `vehicle 77`.
  Programs of the list that are in no pack come last and get `usedloose` 300 ms together (-1: no limit): with thousands of files in
  `shadercache/` the search for one takes about 0.44 s. The line says `in no pack: read, not there, left out`. Until 28 December that
  search also held up everything the start uploads beside it. On the console 14 such lines made `world` 51.6 s instead of 45.2 (e8: `used_shaders`
  12.7-13.3 / 3.0 s, vegetation 8.0-8.5 / 5.4, ground 5.9-7.7 / 3.9). A line whose program is neither in a pack nor in the folder leaves the
  file at the next writing, `not there` counts them.
- **Loading times.** `SECTORS`, `PLACE` and `JUMPCLOCK` in the log. `propsahead` 1 makes the list of the props beside the loading (0:
  before it); both can be compared in one launch with `set` lines between jumps. The start itself needs `perf.cfg` and two launches.
  With 1 the line `PLACE: props list of ...` gives the time of the list, the wait that is left and the highest size of the heap.
  `propsthreads` 1 to 4 is the number of threads that make it.
  `JUMPCLOCK` ends with the highest size of the heap so far, with every setting: compare it between launches with the same jumps.
- **Plants beside the loading.** `set plantsahead 1` (0 is the default) between two jumps of one launch; it goes together with `plantsfirst` 1 or 0.
  Compare `filling` in `JUMPPARTS`, but also `event_sectors`, `event_player_vehicle` and `opponents`, which now share the processor with the plants.
  `PLANTS AHEAD: n tiles in m ms beside the loading, waited w ms for them; the camera is d m from there, k tiles made after it`: k are the
  tiles that had to be made for the final camera. In a race d and k are 0, the camera's place is known beforehand.
- **The parts of a jump.** `JUMPPARTS ms: fade_out=.. ... fade_in=..` at the end of every jump: each name is what took the time since the one
  before, together they are the time from the press to the clear picture (parts under a millisecond are left out). `event_sectors` is reading and
  upload of the sectors, `opponents` the other racers, `event_results` the pages of the result, `filling` ground and plants. Behind it the heap:
  what malloc never took of the heap during this jump, and the most in use at a mark. `SECTORS: upload ms` splits the upload: waiting for the
  thread that shows the picture, room in the graphics memory, copying with swizzling, the look for the least alpha, buffers. What is missing to
  `of` is computing. `SECTORS: upload ms by kind` gives the whole time once more by what is made: textures, materials and meshes of the map and
  of the archives, and the draw lists of the archives (`lists`: draws, copies in batches, shadow casters).
  `SECTORS: archives read again` counts the meshes and textures that the archives of camps and races read although the map or another archive has
  them already, out of how many, and their ms (added up over the loading threads, so more than the wait they cause).
- **Shorter waits, each with a switch.** `set` lines between jumps compare the first three in one launch; the fourth needs `perf.cfg` and two starts.
  A `set` line replaces the one before it: several values go into one line, `set plantsfirst=0,plantsahead=0`. Two lines are why the pairs of these two switches in
  waves e9 and e11 compared nothing (every `PLACE` line says `plants first=1`, no `PLANTS AHEAD` line).
  `texturetail` 1 reads of an unpacked texture only the mips that are kept (0: all of it); see KiB and `card` in `SECTORS`, and KiB of `veh_computer`
  in the `boot` line. `loadthreads` 3 reads and unpacks a place in three threads behind the loading picture (1: in one); see `update` in `SECTORS`.
  With 3 the reads overlap, so `card` can be larger than `update`. `filltogether` 1 makes the ground beside the plants (0: after them); see `PLACE: filled in`.
  `plantsfirst` 1 (with `filltogether` 1): while a place is filled behind black, the plants' thread runs before the ground's three, and the 768 m tiles are
  asked for at once (0: the ground first, as while driving). Priorities, a smaller number goes first, the game at 160: sound 152, music 159, loader 164,
  composed music 165, plants 166 instead of 168, water and sound files 167, ground 168 instead of 166, props 169. No thread gets above 166 that was not there
  before. Both go back when the filling ends; if not, the log says `FAIL PLACE: the priority of plants or ground`. A pair 0 / 1 compares `PLACE: filled in`.
  `terrainbeside` 1 reads heights and roads beside the vehicles at the start (0: after them); `terrain_rest` in the `boot` line is the wait that is left,
  in place of `terrain`. `startbeside` 1 also reads the plant index
  in the thread of the heights, and the effects, menu pictures and used shader programs beside the ground (`effects_rest`; 0: one after the other).
  Measured with complete packs (e8, two starts each, `world` / `garage_ready`): both 1 51.7 and 51.6 s / 21.0; `startbeside` 0 53.1 and 53.3 / 20.4;
  `terrainbeside` 0 53.1 and 53.2 / 17.4. So each gives about 1.5 s; the larger differences of e7 came from single shader files on the card.
  `garagefirst` 1: until the garage is there that thread reads the card in pieces of 128 KiB and only while the vehicles' thread does not (0: both at once).
  Compare `garage_ready` and `world`; `BOOT: the ground's thread waited` says for how long.
  `waterahead` 1: the water of the first menu picture is made beside sectors, ground and plants (0: that picture waits for it). Compare `menu_picture`,
  `start_ground` and the sum up to the picture in the `boot` line; `WATER: ... tiles built in` is the work itself.
  `plantblocks` 64: the trees and bushes are read in blocks of 32 KiB, at most so many at a time (0: each record by itself). 599 reads become 47; compare
  `vegetation=...(read ms, reads, size)` in the line `startup ms`.
  `vehiclesahead` 1 reads the vehicles of the free ride while the results of a race are shown, or under the question of the pause menu
  whether to leave it (0: when the race is left); see `VEHICLES AHEAD` (`dropped, the race goes on` after NO and CONTINUE) and `RACE LEFT`. `USED SHADERS` with 0 read takes 2 ms, as its lists are read from the card once only; no switch. The swizzling of textures has no switch: compare `upload` in `SECTORS` with 580f2618.
- **Programs that no list had.** `lateshaders` 1 reads them beside the pictures (0: the picture waits). After a race of a list and at the next black screen:
  `SHADERS LATE <name>: 12 programs not on the list (8 in no pack), longest read ... us (<file>), there after at most ... us, at most ... us in a picture`.
  No line: everything was on the list. `latedelay <ms>` makes each read slower, to see in the emulator what a slow card does. The csv column `shaderload` is only what a picture itself spends on it.
- **Collected barrels.** The log line `PROPS: ... barrels collected` has the time of putting the list of the props right in that frame; the csv columns `proplist` and `proptake` split the props' part of `sector`.
  A play script gets to a barrel with `put <x> <z> <yaw>` (one is at -50518 -30125); `fuel=` in its `PLAY` lines counts 100 for a drum and 400 for a group. A `put` over 400 m or more brings the drums back.
- **Log lines cost frames.** On the console every line goes over Wi-Fi and can stop the game for up to 0.4 s. The test drives therefore
  write theirs after the drive. A long frame of a drive that logs in between proves nothing.
- **Comparing two builds or two settings pixel by pixel.** `stilltime 1` in `perf.cfg` holds wind, clouds, exposure and water still. What is
  left of the differences is the start value of the exposure; compare each build with itself first.
- **Changing the quality while driving.** `switch <name> <frames> <quality>...` in a pose list changes the preset as the way into a race does and
  logs the time and the memory of every change. `bright <0.5..2>` sets the brightness option for the poses after it.
- **Heap.** `PERF heap` gives the size of the C heap, the highest one so far and how often newlib was refused more
  (`_newlib_heap_size_user`; src/heap_watch.cpp). Loading a race needs the most. A refused enlargement is a failed allocation: stop there.
  `HEAP FULL: ... left out` says that a texture, mesh, sub-archive or sound was not loaded for want of room (`HeapHasRoom`,
  `heap_room.h`); it is asked for again later. No drive should show the line.
- **Large tables beside the heap** (`bigblocks` 1; 0 = in the heap as before). The points of the roads, the height grid and the music
  store stay as long as the game runs. They lie in the physically contiguous main memory (`big_block.h`), 20 of its 26 MiB, cached like
  the heap. Each writes a line at the start: `BIG BLOCK: road points, 9895 KiB, contiguous; ... free`. `heap` in its place means that the
  memory was refused and the table is in the heap; the game goes on. `bigblocks 2` asks for more than there is, to test just that.
- **Who holds the heap.** Build with `-DFUELGX_HEAP_SITES=ON`; every `state <name>` of a pose list then also writes
  `ux0:data/fuelgx/heapsites_<n>.txt`, and `tools/heap_sites.py ELF DUMP [DUMP2]` names the callers, two dumps their difference, `--peak`
  the highest moment. Slow, and it takes 5 MB of video memory: for searching only.
- **A tour of places.** `jump <name> CR12` and `jump <name> camp3` (0 to 18) one after the other in one pose list, `state` after each. Do
  this after changes to loading: one place at a time never showed that the heap filled up from place to place. `PERF gpumem` gives the
  live bytes of the graphics memory and the blocks that hold them; the live bytes at the same place must be the same in every round.
- **A whole race.** `race <name> 0 CR1` drives the player's vehicle to the finish with the code of the computer drivers, against its
  opponents, and logs `REFVIEW RACE <name> checkpoint k of n at t s`, then `FINISHED after .. s, put back n, longest stand ..`. On the
  console these lines come after the race. CR1 takes about 105 s, CR2 about 200 s. On the Mac this driver
  finishes 74 of the 75 courses of the races (2026-12-28), if it turns back for a gate it passed beside. Without that about one drive in five
  does not end (all vehicles, all difficulties): it passes a gate, mostly 9 to 24 m from its middle, and drives on. Which races these are changes with every change to the driving. The one left,
  CR42-Chec-BJ, has a gate on a hilltop it does not get to; the game does not offer this race (no entry in `hubinfos.tsc`). Nothing of the
  port stood in the way in any of them: where it got stuck there was a tree, a pole, a fence or the steep side of a road, as in the data.
  The Mac runs give it a vehicle of the event, the emulator the one of the garage. In the emulator CR3, CR8, CR20 and CR45 finish; the first
  bike does not get up the slope before the first checkpoint of CR14, and in CR21 it can stay in front of the log trailer ([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md)).
- **Every kind of challenge, played.** A play script starts one with `event <name>`, `autodrive` or `hunt` drives it, and `press A` turns the pages.
  2026-12-28 in Vita3K, each from the start through the pages and the fuel to free ride, one challenge of each kind:

  | Kind | Challenge | Opponents | End | Fuel |
  |---|---|---|---|---|
  | Chopper Chase | Career race 57 | none | won, 63 s | +4000 |
  | Time trial | (1932)trail:8:6km | none | won, 237 s | +4000 |
  | Checkpoint attack | (152)canyon circuit:128:4km | none | won, 153 s | +4000 |
  | Knock-out | (164)canyon circuit:140:3km | as in the game | won, 148 s | +4000 |
  | Circuit | (201)canyon circuit:177:4km | as in the game: 4th of 8. Slowed to 60 km/h | won, 173 s | +4000 |
  | Checkpoint race | (1424)dirt road:0:5km | as in the game: 6th of 9. Slowed to 60 km/h | lost, 3rd of 9, 167 s | none |
  | Raid | raid1Yell | slowed to 50 km/h | won, 166 s | +2000 |
  | Seek & Destroy | (2303)road:9:5km | slowed to 90 km/h | won, both cars caught in 65 s | +4000 |
  | Checkpoint race, hovercraft | (1979)dirt road:5:6km | slowed to 60 km/h | won, 218 s | +4000 |

  A win against slowed opponents (`rivals`) shows that rules, pages and reward work, not that the challenge can be won as it is.
- **Gap in a cliff beside the camera is the near plane.** `pose hubA 28160 50236 4.7124` parks on a wall; the car slides and the eye
  comes within a metre of the rock, which the near plane (1.0) cuts off in a straight line, with sky and black behind. With a fixed
  camera the gap depends on the near value only (gone at 0.1), so it is to be expected on the console too. The original does the
  same: it shortens the near plane by the height above the ground alone and keeps the eye out of objects, not of the ground
  (0x00406490, 0x004063A0).

## Wave H4 Results — Retail Open-World Performance Engineering & Stability Drive (2026-12-22 to 2026-12-23)

After full PC visual parity (`USA1.DPC` open world, 4-slice `512×2048` `F32_R` shadow atlas, 4-layer ground splatting, dynamic vegetation/grass, water, sky dome + reflection cube, world particles, and 7-pass HDR bloom + exposure + radial blur) landed in `fuel_ingame`, Wave H4 profiled and optimized the complete open-world renderer directly on physical **`PCH-2000`** hardware at **native `960×544`** (`3` user cores, no plugins required).

### SGX543MP4+ BIF Ring-Buffer Guard-Page Crash Root Cause & Fix (`efc4052`)

- **Symptom:** Dense open-world frames (`west`, `drive`) randomly locked up or crashed with a GPU page fault on real SGX543MP4+ hardware (never seen in Vita3K) when uniform/draw volume approached the end of `fragmentRingBufferMem`.
- **Root cause:** `fuelgx_device_init` (`src/gxm_device.cpp`) mapped `fragmentRingBufferMem` (`SCE_GXM_MEMORY_ATTRIB_READ`) immediately before `fragmentUsseRingBufferMem` (mapped via `sceGxmMapFragmentUsseMemory` with `0` BIF read flags). SGX543 64/128-byte secondary-attribute DMA/prefetch bursts near the end of `fragmentRingBufferMem` crossed into the adjacent unmapped-in-BIF USSE ring address space, triggering an SGX543 BIF fault.
- **Fix (`efc4052`):** Append a zeroed **4 KiB BIF-readable guard page** after `vdmRingBufferMem`, `vertexRingBufferMem`, and `fragmentRingBufferMem` (reporting the un-padded ring sizes to `SceGxmContextParams`), and raise the default CDRAM parameter buffer to **32 MiB** (`kDefaultPbBytes`) to eliminate SGX543 split-scene flushes on dense open-world frames. Zero GPU faults across all subsequent Wave H4 runs and the 11.6-minute (`19,137`-frame) stability drive.

### Wave H4 Optimization Progression (`PCH-2000`, Native `960×544`)

All timings measured via `src/perf_probe.cpp` (`novsync 1`, `pb 32` from `cures1` onward) on the Offshore Shack reference views (`west`, `south`, `drive`) and 6-second moving `chase` drive (`359` frames):

| Stage / Preset | Clocks (ARM/Bus/GPU/Xbar) | `west` FPS (GPU / CPU `run`) | `south` FPS (GPU / CPU `run`) | `drive` FPS (GPU / CPU `run`) | `chase` 6 s FPS (GPU / Wall) | Notes |
|---|---|---|---|---|---|---|
| **Base (`base2/def`)** | `333/222/111/111` | `2.1` (`525.1` / `210.9 ms`) | — | — | `2.2` (`453.2` / `451.2 ms`) | Full retail PC-parity scene before Wave H4 |
| **Base (`base2/c444`)** | `444/222/222/166` | `3.9` (`273.0` / `161.4 ms`) | `4.3` (`249.9` / `134.7 ms`) | `5.1` (`212.3` / `123.5 ms`) | `4.3` (`235.8` / `234.9 ms`) | `scePowerSet*` 444/222 clocks (`+1.9×` GPU) |
| **Cures 1 (`cures1/best`)** | `444/222/222/166` | `6.2` (`128.9` / `157.3 ms`) | — | `8.0` (`107.3` / `124.0 ms`) | — | Invisible GPU cures (`pb 32`, `shadowatlas=1`, `ccopt=1`, `nowetness=1`, `halfps=1`, `fixalphaoff=1`, `sortorder=1`) + `sr=4`, CPU-bound |
| **CPU Wave 1–3 (`combined1/preset_A`)** | `444/222/222/166` | `5.8` (`185.3` / `64.8 ms`) | `6.3` (`168.4` / `54.3 ms`) | `8.3` (`129.7` / `50.9 ms`) | `6.3` (`159.3` / `158.6 ms`) | `fastuniforms=1`, `fastdraw=1`, `sortbyprog=1`, `cpuworkers=1`, `-O3` hot TUs, HUD/ground/world CPU opts (`−60%` CPU `run`) |
| **Detail G1–G6 (`combined1/preset_B`)** | `444/222/222/166` | `14.7` (`72.0` / `39.8 ms`) | `15.4` (`68.8` / `34.9 ms`) | `16.8` (`63.1` / `35.7 ms`) | `12.3` (`81.8` / `81.6 ms`) | Early Balanced (`shadowslices=2`, LOD/veg/ground/water tiers, HDR post-FX still active) |
| **Detail G1–G6 + `waterfar=1` (`combined1/preset_C`)** | `444/222/222/166` | `19.9` (`52.8` / `29.5 ms`) | `19.4` (`54.0` / `27.2 ms`) | `23.1` (`45.1` / `29.2 ms`) | `23.1` (`43.5` / `43.3 ms`) | `shadowslices=1`, `waterfar=1`, `groundlod=2`, `bloom=0`, `radialblur=0` |
| **+ `directbb=1` (`combined4/preset_C_plus`, `sr=1`)** | `444/222/222/166` | `26.1` (`40.1` / `20.8 ms`) | `26.7` (`39.3` / `14.7 ms`) | `31.1` (`33.5` / `19.5 ms`) | `30.2` (`32.8` / `33.2 ms`) | Direct-to-backbuffer inline tonemap (`−7.5 ms` T03→T01) |
| **Final Balanced (`quality=1` / Preset B++, `sr=4`)** | `444/222/222/166` | **`13.9`** (`76.4` / `26.9 ms`) | **`15.4`** (`69.0` / `21.8 ms`) | **`17.6`** (`59.7` / `22.6 ms`) | **`21.0`** (`47.9` / `47.7 ms`) | Calibrated `directbb=1`, `shadowreads=4` 2×2 PCF, `groundlod=1` (`ft1c_`), `waterlod=1`, `mistoff=1`, `blendfar=150`, `partscale=60` |
| **Final Performance (`quality=0` / Preset C++, `sr=4`)** | `444/222/222/166` | **`23.2`** (`45.3` / `19.3 ms`) | **`25.8`** (`40.7` / `16.8 ms`) | **`29.6`** (`35.2` / `17.1 ms`) | **`31.3`** (`31.7` / `32.0 ms`) | **5.5–7.3× speedup vs Base** (`spawn 26.0`, `east 26.4`, `north 25.1` FPS); crisp 2×2 PCF shadows, `0.1–0.3%` sky clip, `waterlod=2`, `mistoff=2`, `blendfar=100` |
| **Final Performance (`quality=0` / Stock clocks)** | `333/222/111/111` | `11.8` (`90.0` / `24.7 ms`) | — | `15.5` (`68.1` / `22.1 ms`) | `16.0` (`62.1` / `62.4 ms`) | Exact `1.93–1.99×` GPU clock scaling vs 222 MHz; confirms 100% GPU-bound at native `960×544` |

### Dropped Experiments (Measured on Real PS Vita Hardware)

All six experiments below were removed/disabled from hot paths after hardware A/B measurement:

| Experiment | Measured Hardware Result (`444/222` MHz) | Verdict |
|---|---|---|
| `useFastmath` (`ccopt=2`) | `west` `268.52 → 270.23 ms` (`+1.71 ms`), `drive` `209.46 → 210.12 ms` (`+0.66 ms`) | Dropped (regressed vs `-O3` `ccopt=1` which won `−14.71 / −7.13 ms`) |
| `useFastprecision` (`ccopt=4` / `7`) | `west` `268.52 → 267.05 ms` (`−1.47 ms`); combined `ccopt=7` `259.38 ms` was `+5.57 ms` slower than `ccopt=1` alone | Dropped (regressed combined) |
| `shadowsel=1` (branchless `?:` matrix pick) | `west` `268.52 → 399.44 ms` (**`+130.92 ms`**), `drive` `209.46 → 304.69 ms` (**`+95.23 ms`**) | Dropped (severe SGX543 register-pressure regression) |
| `vpopt=1` (vertex shaders `-O3`) | `west` `49.41 → 49.79 ms` (`+0.38 ms`), `south` `47.26 → 47.65 ms` (`+0.39 ms`), `drive` `40.46 → 40.57 ms` (`+0.11 ms`) | Dropped (small regression on every view) |
| `noemptyomni=1` (skip empty car-occlusion omni) | `drive` `210.90 → 210.62 ms` (`−0.28 ms`) | Dropped (`< 0.5 ms` gain, dead branch inside per-block ground loop) |
| `skylast=1` (draw sky dome after opaque world) | `west` `267.14 → 271.09 ms` (`+3.95 ms`), `drive` `210.90 → 206.39 ms` | Dropped (regressed `west`; superseded by `sortorder=1`) |

### Production Defaults & Quality Presets (`include/fuelgx/tunable.h`)

- **Always-on invisible optimizations (active in every preset including `Original`):** GXM 4 KiB ring guard pages, `32 MiB` CDRAM parameter buffer, `shadowatlas=1` (swizzled `F32_R`), `ccopt=1` (FP `-O3`), `postopt=1` (Post-FX `-O3`), `nowetness=1`, `halfps=1`, `fixalphaoff=1`, `sortorder=1`, `sortbyprog=1`, `fastdraw=1`, `fastuniforms=1`, `cpuworkers=1`, `expevery=8`. *(In Vita3K emulator mode `ShaderLodBias()`, `ccopt` and `halfps` are automatically gated off to avoid Vita3K's SPIR-V F16/`-O3` R/B channel-swap bug on `scat_mesh`/`scat_part`, with zero effect on real PS Vita hardware.)*
- **Clocks & default preset:** On interactive PS Vita launch, `perf::Init()` requests `444 / 222 / 222 / 166 MHz` via `scePowerSet*ClockFrequency` (no plugins needed; `perf.cfg` still overrides) and `fuel_ingame` defaults to **`quality=0` (Performance / Preset C++)** (`quality=1` Quality, then called Balanced / B++, `quality=2` Original). Automated parity runs (`autotest.flag` / `refviews.txt`) automatically default to **`quality=2` (Original)** unless overridden.
- **A list that measures Performance or Quality starts in it** (`set quality 0` in its `perf.cfg`). Started in Original and switched by a `set` line, a frame still on the submit thread could be routed as Original (off-screen) and ask for Performance programs that no pre-build has: about 20 s of compiles on 2026-12-25. A player cannot get there: both presets draw onto the display, and the menu changes them between two frames. A draw off the display in either preset logs `shader MISS not listed`.

### 10-Minute Stability, Thermal, Memory & Stutter Drive (`runs/console/perf_h4/drive10m/`)

Executed continuously on physical `PCH-2000` hardware (`804.9 s` total app runtime, `698.1 s` / **11.63 min** measured across 5 alternating real-physics `drive` and multi-kilometer `USA1` sector-streaming `run` legs; `perf.cfg` had only `novsync 1` + `set quality 0`, verifying automatic startup `444 / 222 / 222 / 166 MHz` clocks):

- **Reliability:** **`19,137` measured frames**, **`2,178,897` draw calls**, **`0` GXM errors**, **`0` crashes/core dumps**, **`0/0` stubs**, **`0` Phase-1 shader compiles** (`2,308` from cache via `shadercache.pack`).
- **Frame times (all 5 legs combined, `698.1 s`):** Mean **`27.41 FPS`** (`avg draws = 113.7`); GPU **`35.22` mean / `37.11` med / `50.68` p95 / `63.67` p99 / `93.40` worst ms**; CPU `run` **`15.10` mean / `13.71` med / `22.76` p95 / `48.63` p99 ms**; Wall **`36.48` mean / `37.08` med / `50.82` p95 / `64.78` p99 ms**.
  - **Steady-state driving leg (`leg5_drive_7to10m`, `5,399` frames, `170.2 s`):** **`31.7 FPS`** (`gpu = 31.52 ms`, `wall = 31.52 ms`, `cpu run = 14.30 ms`, **`worst wall = 58.15 ms`**, **`0` frames `> 100 ms`**).
  - **Multi-sector streaming legs (`leg2` / `leg4`, `8,340` frames across `4.2 km` of `USA1`):** `25.4 / 23.1 FPS` (`gpu = 39.09 / 41.18 ms`, `cpu run = 14.01 / 16.40 ms`).
- **Stutter breakdown:** `13,988 / 19,137` (`73.1%`) `> 33.3 ms`; **`21 / 19,137` (`0.110%`) `> 100 ms`** (`3` leg-start teleport rebuilds, `1` uncached west-sector prop shader compile, `3` SD2Vita sector reads of `89–101 ms`, and `14` one-time loose-`.gxp` SD2Vita cache loads of `146–217 ms`; `0` frames `> 100 ms` once warm in `leg5`).
- **Thermal, clocks & memory (zero throttling, zero leaks):**
  - Clocks: **`444 / 222 / 222 / 166 MHz`** constant from `start` through `drive_10m_end` / `end`.
  - Temperature & battery: **`30.0 °C` (start) → `30.1 °C` (5 m mid) → `30.2 °C` (10 m end)** (`+0.2 °C`, battery steady at **`87%`** on mains).
  - Memory: `free cdram` rock-steady at **`52,224 KiB` (`51.0 MiB` free)** from minute 1 through end; `free phycont` steady at **`26,624 KiB`** throughout; `heap used / arena` plateaued at `132,063 / 142,228 KiB` (7 m) and fell to **`131,808 / 142,228 KiB`** at end (`free user = 36,864 KiB`, zero memory leak).

## Whole races in Performance (2026-12-23 and 24)

Goal: 98 % of the pictures of a race at 33.3 ms, the rest at 50 ms, nothing above. 444/222/222/166 MHz, 960x544, real time, vsync,
`set quality 0` and `set spare 8`. The computer driver takes the player's place, 7 opponents, from the start to the finish. Raw data:
`~/Projects/vita3k/runs/console/perf_h4/proof2`.

| 67768bd | CR1 | CR2 |
|---|---|---|
| at 33.3 ms | 99.2 % (3,087 pictures) | 93.6 % (5,608); 54.3 % with e72b28f |
| at 50 ms / above | 22 / 2 at 66.7 ms | 385 / 0 |
| longest row of late pictures | 1 | 4 |
| GPU median / p95 / worst | 31.8 / 35.1 / 44.4 ms | 33.4 / 39.3 / 50.7 ms |
| CPU median / p95 | 22.7 / 29.4 ms | 24.5 / 31.6 ms |
| input to screen, mean | 86 ms | 98.5 ms (wanted: about 80) |
| vehicles and loose objects, 60 to 75 s, median / p95 | | 4.6 / 9.9 ms (12 to 36 before the resting log piles) |

Heap peak 145,312 KiB of 163,840, no refusal. 0 shader misses. Race display 0.5 to 0.9 ms, highest 1.8 ms.

**With the cheaper dust and the cheaper race display (c91c045, `fx28v`), CR2, same settings:**

| | first 45 s, new dust | first 45 s, old dust (`fxlod=0,fxarea=0,fxsize=0`) | whole race, new dust |
|---|---|---|---|
| at 33.3 ms | 93.7 % | 92.0 % | 94.8 % (5,278 pictures) |
| at 50 ms / above | 85 / 0 | 107 / 1 (150 ms) | 287 / 2 (66.7 and 117 ms) |
| GPU median / p95 | 33.6 / 39.5 ms | 34.0 / 39.5 ms | 32.7 / 39.3 ms |
| CPU median / p95 | 23.1 / 28.5 ms | 24.0 / 28.8 ms | 23.0 / 29.6 ms |
| of that vehicle effects, median / p95 | 1.6 / 2.2 ms | 2.0 / 2.8 ms | 1.4 / 2.1 ms |
| dust quads, pictures around the median | 253 | 498 | 193 |
| input to screen, mean | 101.5 ms | 103.0 ms | 94.4 ms |

The dust gives 0.4 ms of the median and nothing at the p95: what is late is late for another reason (tracks, splash). The opponents
decide differently in every real-time run (this race took 193 s, the one above 209), so the whole races compare only roughly. In both
long pictures (125 ms at x -38955, z -26688; 162 ms with the old dust at x -39168, z -27301) the game thread ran for only 26 and 28 ms;
it waited for something that no column names. Race display now 0.29 to 0.41 ms on average, highest 0.8 ms; in the first 150 pictures 1.7 ms
in the first race after the start of the program, 0.6 ms in the next two. The drives have no countdown, so its slowest picture is not
measured. Heap peak 133,968 KiB, 0 shader misses.

**How CR2 got from 48.6 to 34.0 ms** (GPU median of the first 500 pictures, no vsync, fixed steps; the steps were measured in several
runs, so they do not add up to the last digit):

| Step | GPU median |
|---|---|
| before | 48.6 ms |
| damp ground takes the fast ground shader (`drywet 20`) | 43.3 |
| the haze of the original, no plants behind it (`hazescale 100`, `hazereach 3`) | 40.9 |
| drops bend the last finished picture (`screendrops 1`) | 39.4 |
| fast shader for plants (`fastshade` bit 8) | 36.0 |
| fast shader for wheel tracks (`fastshade` bit 16) | 34.0 (p95 38.2) |
| for comparison: no vehicle effects, storm, rain or motes at all | 27.7 |

**Where CR2 is slow.** Not at one place. Late pictures by section: checkpoint 6 to 7 24 %, 10 to 11 15 %, start to 1 13 %, 2 to 3 12 %,
after 12 none. The worst picture (50.7 ms) is at x -38892, z -27266 with 3,113 pieces of wheel track and a splash.

| Mean per picture | wheel tracks | dust quads | copy for the splash | opponents within 60 m |
|---|---|---|---|---|
| around the median | 896 | 406 | 0.6 ms | 2.1 |
| slowest 5 % | 1,591 | 474 | 1.1 ms | 1.8 |

So it is the tracks and the water splash, not the number of cars. 47 % of the CR2 pictures copy the picture for a splash (CR1: 12 %). A
linear fit over the race gives 1.7 ms for such a picture and 1.1 ms for 1,000 more pieces of track; neither has been switched off for
a test. Pixels per picture at the start (`pixcount 1`): dust 819,000 (1.6 screens; before 8e5b8bd), ground 453,000, sky 264,000, tracks
174,000, vehicles 76,000.

**Splash without the 64-bit copy, and what the vehicle effects cost** (2026-12-24, `perf_h4/splash1`, pose list
`cfg/splash1.txt`). CR2, the first 1000 pictures with fixed steps and no vsync, 444/222/222/166 MHz, Performance; 318 of the
pictures have a splash. A splash picture now exchanges the back buffer for a spare display buffer, draws the old one into it
once (32 bits a pixel) and bends the old one; `splashcopy 1` is the old way (two copies through the F16x4 screen copy, three
scenes). In Vita3K the two give the same splash. The water is sampled clamped at the screen edges, before mirrored (a linear
strided texture cannot mirror). The default at the start and at the end differ by 0.04 ms at the median.

| GPU, ms | median | p95 | above 33.3 ms | splash pictures median / p95 | against the default, median of the pairs |
|---|---|---|---|---|---|
| default | 32.09 | 36.30 | 32.9 % | 32.53 / 37.20 | |
| default again | 32.01 | 36.32 | 31.9 % | 32.68 / 37.11 | -0.04 |
| `splashcopy 1` (old way) | 32.35 | 36.70 | 35.5 % | 33.57 / 37.99 | +0.18; splash pictures +0.98 |
| `fxoff 1` (no dust) | 30.51 | 34.97 | 13.8 % | 31.37 / 36.00 | -1.39 |
| `fxoff 2` (no wheel tracks) | 29.05 | 32.02 | 2.1 % | 29.22 / 33.10 | -2.73 |
| `fxoff 31` (all) | 27.64 | 31.21 | 1.5 % | 27.95 / 32.41 | -4.18 |
| `fxarea=100,fxsize=130` | 31.75 | 36.19 | 27.1 % | 31.95 / 36.55 | -0.32 |

All vehicle effects together cost 4.2 ms of the GPU (goal 4) and 0.5 ms of the game thread (0.97 to 0.47 ms median). Wheel
tracks are the largest part (2.7 ms, 985 pieces a picture here), then dust (1.4 ms, 294 quads). 0 FAIL, 0 shader misses, heap
peak 133,224 KiB. The pictures are the same way in every run; the drops on the screen are placed at random.

**Why the wheel tracks cost 2.7 ms, and the cheaper shader for the others** (2026-12-24, `perf_h4/tracks1..6`, same race,
pictures and settings as above; tracks5 was the minimal shader on all tracks). The cost is work per pixel, not geometry:

| CR2, 1000 pictures, no vsync, GPU ms | median | p95 | mean |
|---|---|---|---|
| all tracks, as before | 31.98 | 36.54 | 31.84 |
| same pieces, trivial fragment shader | 29.26 | 32.51 | 29.34 |
| every other piece, full shader | 30.58 | 34.70 | 30.53 |
| pieces joined in pairs (half the triangles) | 31.81 | 36.22 | 31.65 |
| no tracks | 29.04 | 32.62 | 29.14 |

A picture has 985 pieces on average: 356 off screen, 2 fully faded, 285 thinner than 2 pixels, 213 covering no pixel.
Dropping or joining those would gain almost nothing. They cover 178,000 pixels of which 96,000 are different ones (all
wheels of a vehicle often in one line; counted without the depth test). 73 % of the area is other vehicles closer than 15 m,
17 % the player's own, so shorter life or a distance limit would gain little too. Of the shader, the normal map costs 1.0 ms,
the shadow 0.2 ms; diffuse map, shadow and flat light save 1.7 ms of the 2.7.

**Built** (`trackcheap 1`, Performance default): the player's marks and every mark that has touched tarmac keep the full
shader; the other vehicles' marks on soft ground are lit as flat ground (no normal map, no highlight). One index buffer, two
draws. Same race, `perf_h4/tracks6`:

| GPU, ms | median | p95 | mean | above 33.3 ms |
|---|---|---|---|---|
| `trackcheap 0` (old) | 32.18 | 36.17 | 31.85 | 30.3 % |
| `trackcheap 1` | 30.57 | 34.17 | 30.49 | 8.6 % |
| `trackcheap 1` again | 30.65 | 34.09 | 30.45 | 8.7 % |
| `trackcheap 1`, `fxoff 1` (no dust) | 29.15 | 32.65 | 29.17 | 3.5 % |
| `trackcheap 1`, `fxarea=80,fxsize=130` | 30.51 | 34.16 | 30.43 | 8.5 % |

Shaded pixels: dust 324,000, cheap tracks 110,000, full tracks 35,000. The dust caps (`fxarea`, `fxsize`) change nearly
nothing here. The p95 without vsync is still above 33.3 ms. In the 86 slow pictures against the others: back buffer 33.0 to
28.8 ms, tracks 1200 to 965 pieces, shadow atlas 1.58 to 1.28 ms, dust, cars and draws nearly equal; 17 of them are the
picture before a world streaming step. Before and after in Vita3K: `perf_h4/sheets/tracks_before_after.png`.

**Whole races with both** (31fdbc5, `realtime 1`, vsync, `spare 8`, `perf_h4/whole2`, `whole3`):

| pictures on screen | CR2 run 1 | CR2 run 2 | CR1 |
|---|---|---|---|
| 33.3 ms | 6158 (98.1 %) | 5835 (98.1 %) | 2994 (99.0 %) |
| 50 ms | 116 | 110 | 28 |
| 66.7 ms | 1 | 1 | 1 |
| longest row of 50 ms or more | 2 | 1 | 1 |
| GPU median / p95 / worst, ms (with the wait for the screen) | 32.26 / 37.45 / 45.33 | 32.38 / 37.43 / 43.56 | 31.71 / 35.01 / 41.79 |
| CPU median / p95 / worst, ms | 22.96 / 29.28 / 74.48 | 23.28 / 29.37 / 53.65 | 22.37 / 27.54 / 51.78 |
| input to screen, mean, ms | 91.1 | 91.5 | 86.2 |
| race time, s | 213.49 | 202.39 | 103.51 |

CR2 before: 94.8 % (c91c045). 0 FAIL, 0 shader misses, heap peak 144,792 KiB.

**Start to the menu** (31fdbc5 with `set quality 0`, two starts, `log.txt` read over FTP every half second from the launch
command to `PERF clocks after load`): 43.1 and 42.9 s. Shaders are ready after 7.3 s (6.1 s after the program start), the
parts in the `startup ms` line add up to 17.4 s (before the records were read in one piece: 17.5 s), the rest is outside
those parts: about 10 s between the ground and the sky, about 7 s after the shaders. The "about 22 s" of the README is parts
plus shaders, not the time on the clock.

PrincessLog delivered nothing to the Mac in these runs; take the log from `log.txt` on the card (`device_log.txt` of
`tools/run_vita.sh`), an empty `princesslog.log` says nothing about shader misses.

**What Quality can carry** (2026-12-24, 17ccf78, `quality 1`, 444/222/222/166 MHz; `cfg/quality1.txt` in `perf_h4/q1a`,
`quality1b.txt` in `q1b`, `quality1_rt_b.txt` in `q1rt`, `quality1_whole.txt` in `q1whole`). `rich` is
`grassreach=100,grassdense=100,vegdense=100,blendfar=0,objview=600,partscale=100`; `max` adds
`trackcheap=0,lodscale=100,treecard=80,shadowevery=2`. Without vsync the worst GPU p95 is 41.7 ms for `rich` and 44.9 ms for
`max` (noise: base against base again, up to 0.2 ms at the median and 0.3 ms at the p95).

| Whole race, pace 3, vsync | 50 ms | above 50 ms | longest, ms | GPU median / p95 |
|---|---|---|---|---|
| `max` CR2 | 3660 | 107 (2.8 %) | 133 | 41.97 / 49.20 |
| `max` CR1 | 1963 | 21 (1.1 %) | 167 | 39.59 / 47.46 |
| `rich` CR2 | 3945 | 30 (0.8 %) | 117 | 39.63 / 45.40 |
| `rich` CR1 | 1988 | 15 (0.8 %) | 83 | 38.66 / 45.30 |

Heap peak 160,644 KiB over the list of settings and 153,648 KiB over the whole races (limit 163,840). 0 shader misses, no FAIL.

**Start to the first menu picture** (2026-12-24, on 17ccf78, normal start without flags and without a pose list). The program
writes one line, `boot N ms: step=ms(KiB) ...`, to the log and to `data/fuelgx/boot.txt` at the first picture; read the file
over FTP. Before: 69.7 and 69.3 s from the program's start; now 56.1 and 56.1 s (about 2.5 s more from the launch command).
The start no longer streams the world sectors at CR1's start line, which it never shows (10 s), and activates the first
event once, not twice (3.6 s). The largest parts now, in seconds:

| Part (name in the line) | s | what it does |
|---|---|---|
| `event_sectors` | 13.1 | world streamer: sectors around the event's start, 28 MiB read, uploaded |
| `menu_picture` | 6.2 | the first picture: what it makes and reads (8 MiB) before it is shown |
| `shaders` | 4.7 | reads the program packs and registers the programs |
| `terrain` | 4.4 | ground heights and roads of USA1 (33 MiB) |
| `event_course` | 3.6 | builds the road course of the start event |
| `ground`, `vegetation`, `veh_computer`, `courses` | 3.4, 3.2, 3.1, 2.6 | ground pictures; plants; computer vehicles; course list and camp places |

A save whose selected event is 0 starts in "USA1 BOYSEN SPRINT", the event made for the automated check, not at the camp
(the console's save does). Changed with `faststart`: it starts at Offshore Shack.

**With `faststart 1`** (docs/MENUS.md, "Start") `boot.txt` has a second line: `title`, `menu_ready`, `menu`, `garage_ready`, `chosen` (a race or camp picked early) and `world` with the time since the
program's start and the KiB read so far, the longest picture and the longest turn of the loader. `menu` is the number to compare with the 56.1 s above. The first line keeps the parts of the loader.

In a test run (`console_run.flag`) every log line is opened, appended and closed on the card on the calling thread: the
`RACE DISPLAY` line every 150 pictures took 11 to 43 ms (`last_log_us`), and in the `rich` whole races above it fell on the
late pictures. Without the flag nothing is written.

**Quality at pace 3 and 2, mist cards, camp smoke** (2026-12-24, 64503d7 with the `RACE DISPLAY` line off; `perf_h4/q5pace`,
`q5mist`, `q5smoke`, `q5area`; `cfg/q5_*.txt`). Whole races, `quality 1`, vsync:

| | 33.3 ms | 50 ms | above 50 ms | longest, ms | input to screen, ms | race, s |
|---|---|---|---|---|---|---|
| pace 3, CR2 | 0 | 4024 (99.6 %) | 16 (0.4 %) | 83 | 90.5 | 202.6 |
| pace 3, CR1 | 0 | 2002 (99.8 %) | 4 (0.2 %) | 83 | 88.7 | 100.6 |
| pace 2, CR2 | 4782 (82.5 %) | 1015 (17.5 %) | 0 | 50 | 109.8 | 210.4 |
| pace 2, CR1 | 2705 (92.8 %) | 210 (7.2 %) | 0 | 50 | 98.8 | 100.8 |

Heap peak 156,868 KiB after the four races. `mistoff=0` against 1 (no vsync, GPU median): spawn +2.1 ms, east +1.5, south
+1.6, west, CR2 and CR1 0; the worst p95 stays 41.1 ms; heap not higher (run order, 154,892 KiB peak). Camp smoke in
Performance at `west` (GPU mean against no smoke, day / 22:00): `partarea` 160 +0.72 / +0.86 ms, 120 +0.53 / +0.29, 90
+0.31 / +0.21, 60 +0.30 / +0.13. At 120 and below the grey smoke column above the red one is no longer in the picture
(`perf_h4/sheets/campsmoke_partarea.png`). The first start after the new shader pack took 56.1 s, as the second.

**c2392d9 and 8e284d7 on the console** (2026-12-24; `perf_h4/q6*`, `q8*`, `sheets/`). 0 shader misses, no FAIL, no crash dump.

- **Headlights** (`cfg/headlights.txt`, Performance, no vsync, GPU on against the mean of the two off poses): day +0.01 ms, night
  +2.6 (west) and +3.5 ms (road). Over the 1.5 ms limit; `headcull` and a new form follow.
- **Brightness** at the camp, parked: exposure used at 01:00 0.036 (spawn) and 0.053 (west). Mean brightness Performance minus
  Original of 255: day -2 to -7, 21:00 -11 to +1, 22:00 and 01:00 within 1.5: 01:00 is not twice as bright on the console. The pause
  menu freezes the exposure (largest step 4.5 % after closing). By day on land it moves smoothly; a camera under water swings it
  to 0.76 and back. Night driving was not measured.
- **Whole races, Performance** (c2392d9, vsync), at 33.3 ms: CR2 98.3 and 98.1 %, CR1 99.5 and 99.8 %. Longest 100 ms once, 3.7 s
  after a CR2 start, in no column of the csv; cause not known.
- **Fourth core** (8e284d7, CR2 twice each): Performance 98.2 / 98.4 % against 98.3 / 98.2 %, Quality 82.0 / 83.4 % against
  82.5 / 83.2 % (`core4` 0 against 1): no gain. The core was not used: with `idle 1` a thread pinned to it never ran
  (`core3_free=0.0% (ran on -1)`) and no worker was seen there, although the affinity call succeeds and CapUnlocker is under
  `*KERNEL`. A successful call is no proof that the fourth core works.
- **Start** (8e284d7, a save in use): title 6.0 to 6.9 s, world 55.3 to 56.6 s after the program's start, `boot.txt` 60 to 61 s
  after the launch command; longest picture 44 to 45 ms, longest turn of the loader 370 ms; START at 10 s, at 30 s and after the
  world works. `faststart 0`: 57.3 s with nothing on the screen. Save v5 became v6 with fuel, stars, distance, vehicles and records
  unchanged.
- **Map and profile** pages draw right in Performance and Quality; heap during the script at most 115,639 KiB. Zoom smoothness
  not measured.

**Cheaper headlights** (22e27aa, `cfg/headlights2.txt`, Performance, no vsync; `perf_h4/q9head_nv`, `sheets/headlights2.png`).
Camp view at night, GPU against the mean of the three poses without headlights (32.13 ms): headlights +1.8 ms (limit 1.5),
`headcull 0` +2.9, only the player's car casting +0.25 (shadow atlas 3.1 -> 0.9 ms). Road drive: the three baselines differ by
1.3 ms and the pictures with and without headlights are the same, so it shows nothing. The save became v7 with the next normal
start, contents unchanged.

**Plants in CR2** (400 pictures from the start, no vsync, 34.3 ms without them): the row of bushes at the roadside belongs to the grass.
`grassreach 50, grassdense 50` +0.8 ms, all grass +2.7 ms; `vegdense 100` +1.5 ms without a visible difference in the test picture.

**The three modes next to each other** (c91c045, 2026-12-24, defaults of each mode, vsync, same place and time). Sheet with the PC:
`~/Projects/vita3k/runs/console/perf_h4/sheets/modes_now.png`, single pictures in `mode0`, `mode1`, `mode2` next to it. Mean time of a
picture:

| View | Performance | Balanced | Original |
|---|---|---|---|
| camp, west, 9:50 | 33.2 ms (30.1 fps) | 71.6 (14.0) | 172 (5.8) |
| camp, east, 10:22 | 33.6 (29.7) | 59.6 (16.8) | 149 (6.7) |
| camp, start, 8:51 | 33.6 (29.7) | 60.5 (16.5) | 157 (6.4) |
| camp, west, 22:00 | 33.4 (29.9) | 73.9 (13.5) | 172 (5.8) |
| CR1, the first 6 s | 33.5 (29.8) | 89.1 (11.2) | 211 (4.7) |
| CR2, the first 6 s | 34.0 (29.4) | 86.8 (11.5) | 285 (3.5) |

0 shader misses, no FAIL; heap peak 145,476 / 145,472 / 147,136 KiB. The green number in the pictures is PSVshell's while the picture was
being written to the card; it says nothing about the drive.

What is wrong or missing in the pictures, against the PC where there is a PC picture:

- **Performance:** no camp smoke and no red glow beside the lorry (`west`, day and night). The small flags and signs at the left behind the
  tree trunk and the trees at the hill in `west` are missing. The painted marking is grey-white, on the PC warm and brighter. `east`: the
  sky at the right is blown out to white, the forest thinner and blue, without mist. No grass and no bushes in CR1 and CR2.
- **Balanced:** the ground is **worse than in Performance**: around the vehicle it is smeared, without stones, with a straight edge to the
  sharp part (`east`, `start`, also CR2). Otherwise as Performance at the sky, the forest and the marking; smoke, small flags and grass are
  there. It misses its 20 to 25 fps everywhere.
- **Original:** nearest to the PC in daylight, but **the lake has a rectangular hole** at the left where the sand shows (`east`, `start`),
  and at the start of CR2 **all trees and the row of bushes are missing**. Performance and Balanced show the trees, Balanced the bushes,
  and the emulator shows both in Original three seconds later in the same race. In CR1 the plants are there. Cause of either not known;
  the log names nothing.
- **All three:** the lake shows coarse square patches instead of the fine ripples of the PC (cause found on 27 December, `wateruv`,
  [LIGHTING.md](LIGHTING.md) "Patches"; to check: view `east` with `set wateruv=0` and `1`). At 22:00 the headlights do not light the camp in
  front of the car, on the PC they do; Original is darker than the PC, Performance shows the vehicles and the ground more orange.

**How to repeat and compare**

- Whole races: `perf.cfg` with `set quality 0` and `set spare 8`; pose list `realtime 1`, `race cr2 0 CR2`, `race cr1 0 CR1`. Read
  `PERFSHOWN` (pictures by sixtieths of a second), `PERFDELAY`, `PERF heap` and the csv.
- Two settings: `perf.cfg` with `novsync 1`; first `race warm 300 CR2`, then `set a=1,b=2` before each `race NAME 400 CR2`, `set default`
  and the first setting once more at the end (34.29 and 34.35 ms: that is the noise). Fixed steps give every run the same pictures.
- Without vsync the picture before a step of the world streaming (every 15th) shows about 3 ms more GPU time. In real time with vsync
  this is not there. Do not compare a p95 without vsync with the 33.3 ms of a race.
- After a change of shaders `tools/prebuild_shaders.sh` first (exit code 0, else a program does not compile), then upload the packs; `shader MISS` in the log has to be 0.

**Open, in this order**

1. CR2 p95 without vsync is 34.2 ms. Next in the slow pictures: dust (about 1.5 ms; octagons instead of squares would
   shade less, not tried), the shadow redraw, the sky (286,000 pixels) and the terrain (447,000).
2. Start to the menu takes 43 s; find the 17 s that the `startup ms` line does not count.
3. The delay in CR2; it should fall with the late pictures.
4. The bushes: done on 26 December, `grassreach 50, grassdense 50` ("Grass and smoke in the races" below).
5. Single long pictures: two at 66.7 ms in CR1, 125 ms in CR2. No cause found; the game thread waits.
   The slowest picture of a race countdown is not measured either.
6. PSVshell's own number against ours (`counter 1`; the number is in the picture), before anyone claims 30 fps.
7. Puddles on the tour (goal 0.5 ms), the end of the camp tour (GPU 34 to 36 ms), the red camp smoke in Performance (goal 0.5 ms).
8. The faults of the picture set above: trees missing in CR2 in Original (cause fixed on 28 December, see VEGETATION.md), smeared ground in Balanced, the hole in the lake, the headlights
   at night. Then Balanced to 20 to 25 fps, and the last shader list for all three presets.

## Grass and smoke in the races (2026-12-26)

Performance drew no grass and smoke only out to 80 m. `partdist 200, grassreach 50, grassdense 50` on the console (`eb2fcff`, 1199 pictures
from the start, automatic resolution, light with its net), without / with / without again:

| Race | On time, % | GPU ms | Pictures at full size |
|---|---|---|---|
| CR3 | 96.7 / 96.3 / 96.6 | 33.80 / 33.90 / 33.80 | 78 / 81 / 82 |
| CR20 | 93.9 / 94.2 / 94.7 | 34.31 / 34.28 / 34.18 | 0 / 0 / 0 |
| CR56 | 99.7 / 99.6 / 99.7 | 32.82 / 33.14 / 32.78 | 823 / 433 / 836 |
| CR58 | 99.8 / 99.7 / 99.7 | 31.28 / 32.83 / 31.34 | 1167 / 1069 / 1188 |

So both are the default of Performance. The price is a smaller picture more often where grass grows, and 12 to 16 MiB of graphics
memory (lowest free 29 MiB, the same without). The grass fades out from 20 to 29 m.

### Nearer to the PC: switches still off (2026-12-28)

What Performance leaves out in a race, looked at in Vita3K with the exposure of the console. The amounts are counted there, the times are measured
earlier on the console where it says so and estimates otherwise. The order is the order to try them in. The first, `landnear 1`, is on in
Performance and Quality (`landnear 0` in `perf.cfg` takes it off); the others are off.

| `perf.cfg` | What one sees | More work | Cost on the console |
|---|---|---|---|
| `landnear 1` | Shadows of the trees near the car; by far the most for the least | Shadow map: CR1 5 draws, 800 triangles; CR2 10 and 1,900; nothing in the picture | CR1 0.8 ms, CR2 2.0, CR20 nothing; cure below |
| `grassreach 100` | The edge where the grass ends, 20 to 29 m away, is gone | CR1: 3,400 triangles, many small transparent ones | under 1.9 ms (all grass 2.7, the half that is on 0.8) |
| `partquads 12, partarea 480` | The pale upper puffs of the red start smoke | Up to twice the pixels of smoke, only near it | about 0.5 to 0.8 ms at a start, nothing on the way |
| `grassdense 100` | Hardly anything while `grassreach` is 50 | CR1: 2,600 triangles | under 1.9 ms |
| `vegdense 100` | Nothing at the start of CR1 | 760 triangles | 1.5 ms (measured) |
| `objview 600, objminpx 1, lodscale 100` | Nothing at the start of CR1 | 29 draws, 11,000 triangles | not measured |
| `objfar 600` (Performance, 2026-12-29) | The flags of the camp in `west` | `west` 30 draws, 1,300 triangles (`objview 600`: 35 and 2,400); start of CR3 48 and 2,100 (62 and 9,100); of CR24 2 draws; of CR9, 20, 27, 28, 30, 47, 56 none | not measured |
| `treedense 100` (Performance, 2026-12-29) | The far trees that `vegdense` 50 leaves out: CR24 the ridge, CR38 and CR57 the conifers (about 20 x 60 pixels) | No more draws. Triangles CR57 1,850, CR47 900, CR38 780, CR3 770, CR24 290, CR56 40, CR20 6; tested pixels below | not measured |
| `treecard 80` | Nothing at the start of CR1 | 3 draws, 1,800 triangles | not measured |

CR20 and CR3 have no spare pixels. There only `landnear 1` was worth a try, as it adds none.

**The far trees (`treedense`, 2026-12-29, not measured yet).** Pair in Performance: the same list with and without `treedense 100`, `hglowauto 0`, in CR57, CR38 (the most, and the clearest gain) and CR20 (next to nothing); compare
`gpu` and `only:T01 back buffer`. Leaf pixels to be tested at 960 x 544, at most, reckoned on the host from the trees' cards without hills and houses in front: CR38 254,000, CR57 238,000, CR47 107,000, CR3 97,000, CR24 67,000, CR20
31,000, CR56 27,000 (by the triangle count the added trees end at about 450 m there). By estimate up to 1.5 ms in CR38 and CR57, 0.2 in CR20. `treedense 75` costs half and gives back half. Leaving out trees below 16 pixels would save 42 % of the
vertices in CR57 but only 9 % of the pixels, so there is no switch for it. The yellow plants missing beside the car in CR56 are grass and come back with
`grassdense 100` (2,600 triangles there), not with `vegdense`.

**Where the time of the trees' shadows goes (`landnear 1`, 2026-12-28).** Console, Performance, 75 %, two rounds each: the shadow map takes 3.2 ms more in CR2
(median 1.0 to 3.0, one picture in a hundred above 16, most of them in the forest of the first 800 pictures) and 0.7 in CR1. It is neither draws (7 more) nor triangles (600), but pixels: the plants of every tenth picture
of a lap in Vita3K, drawn again by a program of its own, against the console's times at the same places (64 places): 6.4 ms per million
leaf pixels that have to be tested, correlation 0.97 (0.50 with triangles). At the thickest spot of a picture the leaves lie 13 layers deep on average, up to 34.

| CR2, per picture | Leaf pixels tested | |
|---|---|---|
| as it is | 614,000 | |
| only where the camera sees (`softview`'s outline) | 356,000 | |
| and above the lowest ground (`shadowmask 1`) | 269,000 | 0.44 |
| `casterorder 1` too, if hidden leaves cost nothing | 136,000 | 0.22 |

By the same scale the 3.2 ms become about 1.4 with the mask and 0.7 with both; how early the chip rejects a leaf behind another only the console can say.
Forms that would change the shadow are not needed for that and give little: without cards under 1,024 texels 1 % fewer pixels,
without plants beyond 80 m 17 % fewer and 14 % of the shadow lost, beyond 60 m 38 % and 28 %.
Pair: `set quality 0`, `set autores 0`, `novsync 1`, `set renderscale 75`, `set landnear 1`, list `realtime 1` / `race cr2 9000 CR2` / `state end`, with nothing else,
with `set shadowmask 1`, and with `set shadowmask 1` and `set casterorder 1`; then the same for CR1 and CR20. Compare `gpu`, `gpu:T15/T16 shadow atlas` and
`p:jobwait`: with `landnear 1` the plants' worker looked at all 10,600 plants of 306 tiles a second time in every picture, with the mask at about 650 of 25 tiles
(CR2, Vita3K).

In CR57 the game thread waits for that second look (wave e9, `b1p_CR57`, Performance as shipped): `p:jobwait` 0.73 ms on average, over 2 ms in 1,039 of 6,420 pictures,
with `plants` 9.6 ms in `PERFJOBS`; before `landnear 1` (e8/l0_1) it was 0.02, and 96.1 % of the pictures were on time instead of 94.0. Vita3K, 2,000 pictures of CR57, two
rounds: `plantjob` 1.37 / 1.28 ms with `landnear 0`, 3.60 / 3.52 with 1, 1.27 with `shadowmask 1` too (`casterorder 1` on top: 1.36); `p:jobwait` 0.01, 0.98 / 0.82, 0.00.
So `shadowmask` is 1 in both presets since 2026-12-29. Pair for the console: CR57 as `b1p_CR57`, once with `set shadowmask 0`; compare `plantjob`, `p:jobwait`, `submit`
and the pictures on time (`tools/on_time.py`).

## The release candidate on the console (`58291e4`, 2026-12-26)

Exactly what a player gets (`quality 0`, `autores 1`, `hglowauto 1`), the first 1199 pictures of each race:

| Race | On time, % | Pictures a second | Worst 5 s | GPU / CPU ms | Size 100 / 87 / 75 | Longest ms |
|---|---|---|---|---|---|---|
| CR2 | 99.6 | 29.9 | 29.7 | 33.05 / 21.31 | 592 / 358 / 249 | 50 |
| CR3 | 96.5 | 29.4 | 28.1 | 33.73 / 23.53 | 23 / 37 / 1139 | 50 |
| CR20 | 94.2 | 29.1 | 27.8 | 34.26 / 20.71 | 0 / 16 / 1183 | 50 |
| CR56 | 99.8 | 29.9 | 29.7 | 33.18 / 21.58 | 469 / 297 / 433 | 50 |
| CR57 | 99.2 | 29.5 | 28.8 | 32.52 / 26.31 | 512 / 359 / 328 | 57 |
| CR58 | 99.5 | 29.9 | 29.7 | 32.71 / 22.29 | 1133 / 55 / 11 | 50 |

Drives of 240 s round the first camp in Quality: by day 28.9 pictures a second (worst 5 s 27.3), at 22:00 29.4 (27.1), none longer than
80 ms. Highest heap 100,616 of 163,840 KiB, least free graphics memory 31 MiB. The smoke's tone costs 0.4 to 0.6 ms of the
processor at a camp and nothing in CR56 and CR58, the glow's 0.1 ms; large textures nothing.

## Quality (preset 1): built up from Performance (2026-12-24)

Decided: looks better than Performance, never under 20 fps. Preset 1 is now the table of Performance plus
what `ApplyQualityPreset` lists for it (`include/fuelgx/tunable.h`); today that is the set `rich` of the table above
("What Quality can carry"), `shadowevery 2` (no measurable cost), `mistoff 0` and `headrange 130`. Vehicle effects take the limits of
Performance in both. The camp smoke has no limits here (`partdist`, `partquads`, `partarea` 0), as in the measurement; its fast
shader pair came after it. Whole races with `pace 2` (table "Quality at pace 3 and 2"): none above 50 ms, 83 % (CR2) and 93 %
(CR1) at 33.3 ms, for 10 to 19 ms more delay than `pace 3`, which had 0.2 to 0.4 % above 50 ms.

- **Pacing:** `pace 2` and `spare 8`, as in Performance; pictures change between 33 and 50 ms. `pace 3` (an even 50 ms) was the
  setting until the whole races were measured. The game runs up to four fixed steps a picture, so 20 fps plays at full speed.
- **Mist:** all cards (`mistoff 0`), 1.5 to 2.1 ms at three camp views, nothing in the races; closer to the original
  (`perf_h4/sheets/quality_mist.png`).
- **The smeared ground of the old Balanced** was `fastshade 4`: without bit 1 the ground takes the variants with one
  or no bump map (`ground1bump`, `groundnobump`), which lose the layers. The fast ground reads all three and ignores
  both settings, `shadowreads` too. The same variants return with **`shadowslices` above 1** (no fast ground then, so a
  second slice is no cheap extra). In rain they did too (seen in CR47), until the wet ground got its fast shader on 2026-12-27.
- **The white patch in the sky east of the first camp** was the mist: the cards are additive, and toned first and added
  afterwards they blow out. With `directbb 1` they are now toned with their alpha and screened onto the picture
  (`cardscreen`, docs/WORLD_OBJECTS.md). Performance keeps `mistoff 1`, one card of a set, so there is less haze than in
  Original; `mistoff 0` comes close to Original with the screen, but cost 1.9 ms more GPU time at the first camp
  (`mist1` run, before the screen).
- **Seen in Vita3K to change nothing one would notice:** `ground1bump 0`, `bloom 2` (no effect with `directbb 1`),
  `cubeevery 4`, `hazereach 0`, `waterlod 0` with `waterfar 0`, `groundfade 100`, `groundsplit 100`, `softshadow 18`,
  `lodscale 100`, `objminpx 1`, `treecard 80`, `vegreach 60`, `partshadow`/`blendshadow 1`, full dust (`fxlod`,
  `fxarea`, `fxsize` 0).

## Performance after the water and splash changes (2026-12-24 and 25)

Whole CR2 with vsync, `472debb`: 97.6 / 97.3 / 97.1 % at 33.3 ms (`c2392d9`: 98.3 / 98.1 %), CR1 99.4 %. Fixed steps, GPU median / 95 %: `535201b` 30.65 / 36.50,
`f77001d` 30.90 / 36.55, `472debb` 30.95 / 37.31 ms. Compared picture by picture and found to make no difference: `riverblend 0`, the old splash program,
`premultiply 0`, the HUD left out in both builds, `waterglint` 0 / 1 / 2 (`e4f7aa7`, at most 0.07 ms). `dustoct 1` in a whole race: 97.6 %. The cause of the
higher 95 % mark is open. Not yet run: a whole CR2 on `e4f7aa7` or later. More numbers: [PROGRESS](PROGRESS.md).

## Test switch: a smaller picture (`renderscale`, 2026-12-24)

`renderscale 75` or `67` draws the whole picture, HUD and menus included, into the upper left 720x408 or 640x368 of the
display buffers; `sceDisplaySetFrameBuf` gets that size with today's pitch and the display controller enlarges it.
100 (default) is today's path. `renderlod` adds a texture LOD bias in hundredths (-40 tried at 75). Below 100 the soft
particles lose their fade against the depth picture. Vita3K shows the smaller buffer enlarged (screen filter Bilinear).
Console lists: `runs/console/perf_h4/cfg/renderscale.*` (go: CR2 GPU median 7 ms lower and p95 at most 32 ms; kill: less
than 5 ms).

Measured on the console with `renderscale 75` in Quality (2026-12-24): CR2 GPU 35.5 -> 29.3 ms, p95 39.7 -> 31.9, the
camp 8.3 ms less, a whole CR2 with vsync 99.6 % at 33.3 ms. `renderlod` gained nothing.

## Automatic resolution (`autores`, built 2026-12-24, on in Performance and Quality since 2026-12-25)

The world is drawn into colour and depth surfaces of its own (832x472 or 720x408; at full size the path is today's) and
one quad enlarges it into the display buffer together with the grade of `directbb`, where HUD, menus and map follow at
960x544. When the HUD shows the pins of places, the quad also writes the world's depth for their test. About 4.3 MB of
CDRAM, 2 MB more once a splash bends a copy.

**The depth only where the light beams are** (`beamrect`, 1 = standard, 0 = as before, 2 = as 1 and logs the tiles of every
picture; `include/fuelgx/ui_depth_tiles.h`, host test `ui_depth_tiles_test`). Writing the depth means a third texture read and a
depth write for all 522,240 pixels, for beams about 20 pixels wide. Now the plain quad covers the screen and the same full-screen
quad with depth follows, clipped to the 32-pixel tiles under the beams. It is not a smaller quad, so every pixel keeps its exact texture
coordinates. Outside those tiles the depth stays at the far background, as in a picture without beams. The whole screen gets
the depth as before when the glow needs it (`hglownear`), behind a menu, with more than 12 separate beams, and when their tiles cover
more than a third of the screen. The tiles travel with the queued picture to the submit thread. No new shader programs.

On the console it saves 0.1 to 0.3 ms (`71b2999`, `42748ec`). Checked in Vita3K (26 December): 15 views at 75 and 87 %, standing still after the same number of
frames, `beamrect` 1 against 0. CR3, CR20 and free ride; beams behind the braces of a tower, a hill and the player's car, at the edge of the screen,
two and three at once, with drops on the lens, and a menu. In the beams' tiles no pixel differs, but for one view with drops (80 of 81,920
window pixels, 2 levels at most; two runs of the old path differ there too). Elsewhere the scrolling names of the race list differ, and a few
pixels of the world as between two runs of the old path. Over 1,500 pictures of a race the beam took 3 to 20 of the 510 tiles in CR3
and 1 to 24 in CR20.

`src/auto_res.cpp` chooses before each picture (host test `auto_res_test`): from the GPU times of the pictures before,
brought to full size, and from the draws, triangles, cards, mist and lens splashes of the coming one. A gap of 0.4 s (a
load) or another mode starts again at full size, and a menu over the picture is drawn at full size. There is one rule, for
races, free ride and camps and for Performance and Quality (decided 28 December); the share of the time that goes with the pixels (0.45) and the cost of the quad (1.5 ms) are
to be checked on the console.

- **30 pictures a second, the time in hand:** one long picture is not late, several in a row are. The controller keeps
  `debt = max(0, debt + GPU time - 33.37)` (30 at most) and draws smaller when the debt, with three more pictures as long
  as the predicted one, would pass 24 ms. One step up after 10 pictures that fit (predicted up to 37 ms, debt to come up
  to 14 ms).
- **No pulsing:** a step up that is taken back within 300 pictures (10 s) doubles the number of pictures the next one to
  that size needs, up to 600 (20 s). A size that then holds 300 pictures forgives it, and every smaller size with it. A
  larger size predicted at 31 ms or less is taken after 10 pictures all the same, so a real drop of the load is not waited
  out. Down is as fast as before.
- Until 28 December Quality had a rule of its own that only stepped in below 27 pictures a second. It is gone, and the
  place (race or free ride) is not asked: Quality in free ride and camps draws smaller as early as everything else.
- **A fourth size, 640x368** (`resmin`: 67 = standard, allowed everywhere; 75 = the three sizes 960x544, 832x472 and
  720x408 only). Width in steps of 16 and height of 8 as the others. It needs no
  surface memory of its own: colour, depth and the splash copy are the blocks of full size. New are one render target
  (expected 638,976 B of driver memory, as the console gives 832x472 and 720x408; not measured) and three texture slots,
  made only where `resmin` or `resstep` asks for them. Where the render target cannot be made, the log says so once, the
  world stays at 75 %, the log and the csv say 75, and it is tried again after the next load. In Vita3K (CR2) each render
  target takes 624 KiB of main memory and the colour and depth blocks 4.25 MB of video memory; since 28 December the
  fourth one is made there without a failed allocation.
- **The detail step** (`detailstep`: 1 in Quality since 2026-12-28, 0 elsewhere). One rung below the sizes for a load that
  lasts: when the smallest size is predicted over 33.4 ms for 150 pictures (net of the others), ordinary objects are drawn
  in from 600 to 300 m over 300 pictures, fading in their band. The distance comes back after 3600 pictures in a row at
  87 % or better, or with the next load. It comes after the smallest size, not before: in the replay both orders gave about
  the same share on time, and before it the view distance was also drawn in during races that were already fine.
  **Measured better than predicted.** The replay had given it 0.5 points on time, under the 1.5 asked of it. On the console (wave e8, CR20 in
  Quality, two pairs) it was 84.6 -> 87.9 and 84.3 -> 86.9 %, so it is on.
- **The parts of objects** (`objauto`, 1 in Performance and Quality; `DetailLadder` in `auto_res.h`). The sizes answer single
  pictures, this answers a load that lasts: the coarser parts of the world's objects come at 50 % of the original's distances (`lodscale`), at 35 when
  the picture has been smaller for 300 pictures net of the others, and, only with `objautoleast` 25, at 25 when it is predicted over 33.4 ms at the smallest size for 150. The
  default is 35: at 25 a hall near the road in CR57 has no windows and a fire engine in CR20 turns dark. The view distance (`detailstep`) waits for the last rung. It slides, 240 pictures a rung down and 480 back, so that objects change one after the other. Back only
  with the view distance whole and after 1,800 pictures of room (87 % or better for 35, full size for 50; every other picture takes four away); a step back
  that does not hold two minutes doubles the wait, up to eight minutes. A load starts at 50. The value is state and not a tunable: `drawmemo` keeps its
  answers, and the dead band of the parts holds during a slide. Nothing is loaded for it: all parts of the map's objects are there anyway, and the
  placed ones keep what `lodscale` asks for. A fixed `objlod` wins. Models that would lose
  their gloss or colour keep the finer part, for up to 2,200 triangles a picture ([PROPS.md](PROPS.md), `keeplook`); the log's `KEEPLOOK` line has the
  average, the most, and how often there was no room. `AutoResReport` logs the shares and the slides, the csv has the column `detail`.
  `objauto` 2 and 3 slide to 35 and to 25 whatever the times, for pictures and measurements.
  **Replayed** over 13 races of the console (waves e12 to e13b, the saving taken as 0.25 ms per 1,000 triangles): one or two slides in a race and none
  back. CR57 and CR3 are at 35 for nine tenths of the race, CR20 at 25 for three quarters to nine tenths. A free ride of nine minutes had five slides.
  **On the console** (wave e14, Quality): one slide in each of the races CR20, CR57 and CR3, at 35 for 94 % of the pictures.
  In a whole slide from 50 to 35 two to three objects in the picture change (5 to 16 draws), from 35 to 25 one or two.
- **Scripted runs** (`refviews.txt`, `autotest.flag`, console diagnosis) keep full size unless `perf.cfg` or the line of the list sets `autores`.
- The pause menu's tint (`menutint`) works on a smaller world too: the same quad enlarges and tints, so there is no scene
  break of its own. The camp menu draws a live stage of its own and counts as a world like any other.

**Replay over the console's whole races with vsync** (2026-12-25; csv of `perf_h4`: `k_whole`, `q6d`, `k_cr2b`, `k_cr2c`,
`k_cr2oct`, Quality `q8eq0`, `q8eq1`). A late picture is one with a `wall` above 41.7 ms (matches `PERFSHOWN`). The running
debt over the `gpu` column, late above a slack of 25 ms (Quality 18.5), finds 80 % of the late pictures of Performance's
CR2 with 91 % of its marks right (Quality: 98 and 98 %); a single picture above some time does much worse. The rules then
ran in that model with the times two pictures late. The gain per step is assumed, not measured.

| rule | race | 100 | 87 | 75 | changes a minute | late pictures left |
|---|---|---|---|---|---|---|
| first version: one picture above 32.5 ms | Perf CR2 | 4.2 % | 15.5 % | 80.3 % | 4 | 0.6 % of 714 |
| best single picture (36 / 33.5 / 10) | Perf CR2 | 64.2 % | 28.6 % | 7.1 % | 31 | 5.5 % |
| debt 21/8, no back-off | Perf CR2 | 77.2 % | 14.1 % | 8.7 % | 39 | 5.0 % |
| **built: debt 24/14, back-off** | Perf CR2 | 74.6 % | 15.0 % | 10.4 % | 31 | 7.4 % |
| **built** | Perf CR1 | 95.6 % | 3.2 % | 1.2 % | 8 | 15 of 37 |
| **built** (Quality's single 46 ms) | Quality CR2 | 94.1 % | 5.9 % | 0 % | 1.5 | all but 6 % (not its aim; pictures over 50 ms in the data: 2) |

**Quality races with the 30 rule, predicted** (28 December, not on the console yet). The real controller around the model
of the replay above, over the console's Quality races: the size recorded with each picture gives its time at full size
(pixel share 0.45, quad 1.5 ms), times come two pictures late, late when the running debt passes 18.5 ms. At the recorded
sizes the model gives the measured share on time to 0.2 points.

| races (pictures) | measured | 27 rule: on time, 100 / 87 / 75, changes a minute | 30 rule |
|---|---|---|---|
| CR2, 26 December (4,800) | 95.4 % | 94.3 %, 30/44/27, 22 | 98.4 %, 8/34/58, 53 |
| CR20, 26 December (2,400) | 86.3 % | 85.3 %, 2/5/93, 6 | 85.7 %, 2/2/96, 6 |
| CR2 whole, 25 December, recorded at full size (11,020) | 82.5 % | 93.9 %, 43/36/22, 23 | 98.3 %, 20/30/50, 43 |

With a slack of 25 ms the shares on time are 0.2 to 0.7 points higher; with a pixel share of 0.30 the 30 rule gives 98.7,
86.1 and 95.3 %. CR20 is at 75 % nearly all the time under either rule. The size changes about twice as often in CR2.
Script: `runs/qualres/replay/run.py`. These rows and the ones below were replayed before the longer waits above.

**The longer waits, predicted** (28 December; the same model with slack 25 ms for Performance races and 18.5 ms for the rest,
pixel share 0.45; camps repeated to three minutes). Before: a step up waited 40 pictures at most, a step up counted as
failed only within 30 pictures.

| run | on time, before / after | % at 100 / 87 / 75, before | after | changes a minute, before / after |
|---|---|---|---|---|
| first camp 22:00 west (`0eaecae`) | 99.5 / 99.9 | 5/85/10 | 1/96/2 | 28 / 10 |
| first camp night (`0eaecae`) | 98.3 / 99.8 | 0/20/80 | 0/1/98 | 57 / 4 |
| camp west at dusk (26 December) | 99.2 / 99.8 | 0/19/81 | 0/1/99 | 49 / 3 |
| camp 22:00 west (26 December) | 99.2 / 99.8 | 0/4/96 | 0/0/99 | 26 / 3 |
| camp 22:00 spawn view (26 December) | 99.9 / 99.9 | 1/98/1 | 1/99/0 | 2 / 3 |
| camp noon west (26 December) | 98.9 / 99.9 | 20/66/14 | 2/98/0 | 48 / 3 |
| scripted free ride drive (`0eaecae`) | 99.5 / 99.5 | 90/6/4 | 88/9/3 | 14 / 13 |
| Performance CR20, three runs (`e3`, `e7`) | 84.0 to 87.1, the same | 7/7/86, 3/8/88, 2/6/92 | 3/6/91, 2/4/94, 1/2/98 | 10 to 13 / 5 to 7 |
| Performance CR57, two runs | 98.7, 98.1 / 98.7, 98.2 | 26/29/45, 17/27/56 | 12/26/62, 4/19/77 | 41, 42 / 18, 12 |
| Performance CR3, two runs | 96.2, 96.8, the same | 11/13/77, 14/22/63 | 2/10/88, 4/12/84 | 18, 29 / 8, 10 |
| Quality CR2, three runs | 98.3 to 98.5 / 98.6 to 99.0 | 8/39/53, 7/22/71, 21/29/50 | 4/30/66, 5/14/81, 10/15/75 | 41 to 54 / 11 to 29 |
| Quality CR1 (25 December) | 99.0 / 99.2 | 45/35/20 | 24/57/20 | 35 / 18 |
| Quality CR20 (26 December) | 85.2, the same | 2/2/96 | 2/2/96 | 5 / 5 |

No run is worse on time (pixel share 0.30: the same picture). Over all the runs the share below full size goes from 85 to
91 %, the share at 75 % from 57 to 65 %. A variant that never forgives kept the camps at 4 changes a minute, but held the
day drive at 87 % half of the time. Script: `runs/qualres/replay/sweep_d/final.py`.

**The fourth size on the console** (28 December, `baaa92ce`, the short waits of that build; Quality in races, vsync;
`runs/console/e7/q75_*`, `q67_*`):

| race | on time, 75 / 67 | GPU median / p95, ms | % at 100 / 87 / 75 / 67 at 67 | changes |
|---|---|---|---|---|
| CR20 | 72.3 / 81.9 | 38.3 / 43.5 -> 36.33 / 41.30 | 0.0/1.2/5.7/93.1 | 14 -> 28 |
| CR2 | 97.0 / 98.9 | 33.32 / 38.72 -> 33.00 / 37.68 | 6.2/5.8/36.5/51.5 | 45 -> 90 |

The model had said 80.9 % for CR20 at 67. Replayed over `q67_CR2` with the waits of today it gives 98.9 % on time,
72 % of the pictures at 67 and 12 changes a minute (the console's short waits: 29); over `q67_CR20` 81.8 % and 7 a minute.

**Quality at 75 in three more races** (console, 28 December, one run each; `runs/console/e7/q75_*`; on time as in the table
below, `PERFSHOWN`): race 56 98.7 %, race 3 86.8 %, race 57 87.6 %.

**The 30 rule against the former 27 rule, both at 75** (the same day, one run each; `e7/qr27_*` against `q75_*`): race 2
95.9 % with the 27 rule and 97.0 with the 30 rule, race 20 74.1 and 72.3. **In these two races the 30 rule brings nothing
beyond the scatter between runs**: the replay had promised 4 points in race 2, and race 20 is a little lower. The one rule
is kept because it is one system for every place and mode, not because it is faster.

**Race 3 and race 57 in Quality at 67 with the cheaper shadow, predicted** (not on the console). The same model over
`e7/q75_CR3` and `q75_CR57`, taking 0.63 ms off every picture for the 512 shadow rows; pixel share 0.45 / 0.30. At 75
without the saving the model reads about 2 points higher than the console (89.0 and 89.8 % against 86.8 and 87.6), so read
the gains, not the levels.

| race | 75, as recorded | 75, 0.63 ms less | 67, 0.63 ms less | pictures at 67 |
|---|---|---|---|---|
| CR3 | 89.0 / 89.1 | 91.1 / 91.1 | 95.8 / 94.5 | 72 / 76 % |
| CR57 | 89.8 / 89.9 | 91.6 / 91.7 | 96.4 / 94.8 | 57 / 65 % |

The price is twice to three times the changes of size in the model (about 15 to 21 a minute against 6 to 10 at 75).

**Performance at 67 on the console** (the same day and build `baaa92ce`, so again the old, short waits; vsync; on time =
`PERFSHOWN` pictures of two sixtieths of all; `runs/console/e7/p67_*`, at 75 `r/`, `r2/`). Only race 20 was driven twice on
both sides; race 3 and race 57 once each.

| race | on time, 75 -> 67 | GPU median, ms | changes | % at 100 / 87 / 75 / 67 at 67 |
|---|---|---|---|---|
| CR20, two runs | 84.7, 83.6 -> 91.6, 92.0 % | 35.6 to 35.7 -> 34.4 | 42, 45 -> 69, 74 | 1.0/6.1/12.4/80.4, 2.5/7.9/10.3/79.3 |
| CR3 | 95.3 -> 96.8 % (within the scatter) | 33.48 -> 33.10 | 104 -> 128 | 12.6/20.7/34.8/31.9 |
| CR57 | 97.0 -> 96.0 % (within the scatter) | 33.07 -> 32.72 | 150 -> 188 | 21.8/23.9/28.3/26.1 |

**67 helps where the graphics chip is the limit and does about nothing in races that are already good.** No shader was
compiled and nothing failed; the longest picture took 4 sixtieths.

Replayed with the waits of today (both sizes over the same csv, pixel share 0.45), 67 costs no time on time in race 3 and
race 57; its price there is sharpness (a third to half of the pictures at 67) and about twice the changes of size: race 3
about 24 a minute against 10, race 57 25 to 26 against 12 to 15 (the console's short waits: 38 to 52 at 67). The model
promises 1 to 3 points on time there, which the console did not show; its count of late pictures (`wall` over 41.7 ms) also
reads 2 to 3 points higher than `PERFSHOWN` in these two races. In race 20 it matches: 91.6 and 91.9 % against 91.6 and 92.0.

**With `resmin 67`** (30 rule; the same model, which takes the time of 640x368 from the same pixel share, an assumption
that has not been measured):

| races | on time | 100 / 87 / 75 / 67 | changes a minute | with pixel share 0.30: on time, at 67 |
|---|---|---|---|---|
| CR2, 26 December | 98.4 % | 8/30/49/13 | 61 | 98.9 %, 24 % |
| CR20, 26 December | 94.3 % | 2/1/17/80 | 22 | 91.6 %, 82 % |
| CR2 whole, 25 December | 98.8 % | 20/29/35/17 | 56 | 97.5 %, 48 % |

**Console, off / on** (2026-12-25, `b7e2f3e`, vsync, two runs each; `runs/console/d25/table_off_on.csv`): Performance CR2 29.6 / 29.9
pictures a second, 97.6 / 99.5 % at 33.3 ms, CR1 99.3 / 99.8 %, camp at 22:00 92.7 / 99.3 %. Quality with the old rule: no change.

**Quality's former 27 rule (gone since 28 December), replayed over the console's runs without autores** (`d25/t_qual0`; the model gives the measured averages to
0.06; the share of one second windows below 27):

| run | pictures a second, off / 27 rule | below 27, off / 27 rule | 100 / 87 / 75 | changes a minute |
|---|---|---|---|---|
| CR2 (two) | 27.6, 27.5 / 29.1, 29.1 | 35, 37 % / 1.2, 1.5 % | 45/33/23, 40/40/20 | 24, 20 |
| CR1 (two) | 28.9, 28.9 / 29.5, 29.5 | 12, 12 % / 0.5, 0.7 % | 70/19/10, 74/16/9 | 14, 14 |
| camp 22:00 west | 26.5 / 28.3 | 100 / 4 % | 9/91/0 | 4 |
| scripted drive | 29.7 / 29.8 | 2.1 / 0.7 % | 97/1/2 | 3 |

**And measured there** (`0eaecae`, vsync, 2026-12-25; `d25/table_off_on_a2.csv`): steadier than the replay, but smaller pictures more often.

| run | pictures a second, off / on | at 33.3 ms, off / on | below 27, off / on | 100 / 87 / 75 | changes a minute | longest |
|---|---|---|---|---|---|---|
| CR2 (two) | 27.6, 27.5 / 29.5, 29.5 | 83, 82 / 97, 97 % | 35, 36 / 0.6, 0 % | 32/35/33, 26/31/43 | 14, 14 | 62, 63 ms |
| CR1 (two) | 28.9, 28.9 / 29.6, 29.6 | 92, 93 / 98, 98 % | 11, 12 / 0, 0 % | 55/21/24, 66/18/16 | 15, 11 | 122, 64 ms |
| camp 22:00 west | 26.5 / 29.5 | 74 / 97 % | 100 / 0 % | 0/43/57 | 4 | 50 ms |
| camp west by day | 28.2 / 28.7 | 87 / 91 % | 0 / 0 % | 91/9/0 | 8 | 50 ms |
| scripted drive | 29.7 / 29.9 | 98 / 99 % | 2.8 / 0 % | 98/1/1 | 2 | 50 ms |

The 122 ms picture holds 88 ms of loading a shader from the card, no miss. Performance on the same build, with the full mist: CR2 29.9
pictures a second, 99.5 % at 33.3 ms, longest 50 ms.

With the built rule and another truth than assumed (Perf CR2, share reduced / late left): pixel share 0.35: 29 / 13 %,
0.55: 23 / 5 %; times one picture late 22 / 2 %, three 28 / 12 %; slack 18 ms 25 / 21 %, 32 ms 25 / 1 %; the clock reading
1 ms less than the csv 15 / 30 %, 1 ms more 52 / 1 %. The last pair is the weak point: every rule with a limit in
milliseconds hangs on the clock to about 1 ms, and the clock here leaves the display wait out while the csv does not. CR1
is late in 0.45 % of its pictures and stays near 0.2 %. At a steady load just over the frame time the size still changes
up to 100 times a minute (without the back-off 180).

GPU times come from a fragment notification per scene and one thread that waits for them (`perf_probe.cpp`); the wait of
the display scene for its buffer is left out. `resstep 100/87/75/67` draws every picture that size; `resbudget` replaces the
limits by a single picture rule (test). Log after a race: `AUTORES`. Console lists: `runs/console/perf_h4/cfg/autores.*`.

## HUD parts, headlights, soft marks, flights and the card stop (2026-12-25, `0eaecae`)

Data: `runs/console/d25/` (`e_hud`, `f_head`, `f_soft`, `f_flight1`, `f_flight2`, `drives.md`, `sheets/`). Performance.

**HUD parts** (`hudparts`, CR2, 3000 fixed-step pictures each, no vsync; ms saved per picture when the part is left out, compared
picture by picture, scatter about ±0.15 ms):

| part left out | GPU | CPU | lost |
|---|---|---|---|
| map disc | 0.13 | 0.06 | hardly visible |
| map roads | 0.29 | 2.54 | the minimap |
| dial face / needles | 0.12 / 0.00 | 0.08 / 0.08 | dial numbers / readings |
| race boxes / texts | 0.14 / 0.17 | 0.15 / 0.42 | backings / names, checkpoints, time |
| compass and arrows | -0.13 (scatter) | 0.30 | compass |
| the rest (map icons, player arrow, banner) | 0.03 | 0.16 | those |
| whole HUD | 0.50 | 3.39 | everything |

`hudcheap` 1, 4 and 5 gain nothing (-0.08, -0.05, +0.02). Kept: every part, `hudcheap 0`. Open for later: the minimap roads take
2.5 ms of CPU in every picture.

**Changed after that (not yet measured on the console):** the map's lines (roads, gate lines, green route) are
built as one strip in cached memory and copied into the uncached batch memory in blocks of up to 512 vertices
(`src/hud_minimap_strip.h`), instead of one call per segment with 18 vertices a piece and the strip join read back from that
memory. The visible triangles are the same, colour for colour (`hud_minimap_test`). Around five places, standing / at 45 m/s:
calls 45..199 / 342..576 -> 2..8 / 11..18, vertices -22 % (at most 11274 -> 8774), quads unchanged. The host's time stays
about the same (6..21 us, all cached memory), so it says nothing about the console: measure `hudparts` "map roads" in CR2 again
(goal: at most 0.63 ms of CPU). The geometry itself is computed as before; if too much is left, that is the next part to save.

**Night headlights** (`headlights` 0 / 1, GPU mean): camp standing at 22:00 34.9 / 36.0 ms; a driven road at night 30.7 and 31.5 /
34.4 and 33.3 ms (the two "on" drives have the same settings, `headcull` being 1 by default); by day no difference. Kept on. The road
drive at night is above 33.3 ms at full size; the test lists keep full size, the game may take 87 or 75 % there.

**Soft marks** (`softmarks` 0 / 1): camp 32.9, 33.0 / 34.4, 34.6 ms, race grid 33.6 / 33.6 ms; no difference seen in the pictures. Kept 0 then;
since 2026-12-27 4, with another shader (next paragraph).

**The soft shadow of the vehicles** (docs/LIGHTING.md), db020c75 against d28, whole races, Performance, GPU mean of the first 2800 rows:
CR20 soft shadow 1.91 ms (new), shadow map 3.96 against 2.70, world 27.35 against 29.07; on time 81.5 against 87.9 %, CR3 85.1 against
89.4, CR57 78.0 against 79.1. The soft pass took 1.8 to 1.9 ms in every race. Standing, GPU median, Performance | Quality on the deck of CR3: all on
32.03 | 32.66, all off 30.36 | 28.94, `softwide 0` 32.63 | 32.76, `shadowgrid 0` 31.44 | 32.09, `softmarks 0` 29.44 | 30.27, `1` 30.87 | 31.50, `2`
32.00 | 32.64, `shadowregion 0` 32.04 | 32.66. So what cost most was the read on solid objects that fill the picture, then the pass and
the rows of the map.

**The same, made cheaper** (6cd8cecf, run e3 against e2 before it; whole races, Performance, ms):

| race | soft shadow | shadow map |
|---|---|---|
| CR57 | 2.21 -> 0.85 | 2.83 -> 1.80 |
| CR20 | 2.40 -> 1.08 | 3.93 -> 2.40 |
| CR3 | 2.31 -> 0.94 | 2.05 -> 1.27 |

One by one on the deck of CR3 (run e3, no vsync, fixed picture size, ms a picture; atlas 3.07, soft pass 0.68, main scene 26.17):

| setting | ms |
|---|---|
| as it is, first / last | 29.92 / 30.03 |
| `shadowrows 1024` (default 512) | 30.67 |
| `softview 0` (default 1) | 30.27 |
| `softmarks 3` (Performance and Quality have 4) | 30.02 |
| `softmarks 0` | 28.64 |

So the soft shadow costs 1.3 ms at its worst place, all of it in the objects that read the copy (the deck fills the picture); `softmarks 3`
brings nothing. It stays as it is.

**Soft shadow on grass** (`grasssoft 1`: grass, `2`: bushes and trees too; on in Quality, off in Performance). Measured in Quality only: 0.7 to 2 ms in CR58 in wave e7, whose plain runs drifted, and about 0 in e8. Grass reads
the hard shadow map once; with the switch it reads the blurred copy instead, 42 instructions a pixel instead of 38. All grass cost 1.5 ms in
CR58 (Performance, table "Grass and smoke in the races") and 2.7 ms in CR2 at full reach, so expected: 0.15 ms and 0.3 ms.
Still to measure: `grasssoft` 0 / 1 / 0 in CR58 in Performance (the pair of e7 there compared 0 with 0).

**Flights** (two runs; ms from the confirming press until the fade is over): race start 17182 / 17230, camp jump 9756 / 10288,
heliport 15077 / 14517. Race start flight 495 pictures in 16.6 s, 4 above 50 ms, longest 65 ms; heliport flight 498 and 497 pictures,
1 above 50 ms, longest 60 ms. The flights were started by two switches built in for this measurement only, not committed.

**The stop of about 9 s:** during play the music ran dry for 8.9 to 9.2 s, with card reads of 9.3 to 9.5 s (`MUSIC GAP` lines), 8 times
in drives between 12:26 and 14:51; in one of them the frame record also has a picture of 10.07 s. It happened with and without
measuring, and with the procedural music off. None in the drives from 15:00 on (with and without the run flag, probe and clean
build). The cause is not known. Every drive with a stop had at least 33 MB written to the card in the 30 minutes before (estimated
from uploads and fetched files), none of those with less had one, but several after 80 to 200 MB had none either. The build now times
the card calls (`IOSLOW`, `IOSUM`; without the run flag `gaps.txt` if `ux0:data/fuelgx/gaps.flag` exists).
Seen again, shorter, in the heavy races of 26 December, with a likely cause: [GAME_AUDIO](GAME_AUDIO.md), "Gaps in a full race".

## Release candidate check (2026-12-25, `1370284`)

The program of `1370284`, built clean without test hooks, on the real console. Shader packs uploaded first (8850 wanted, all
present), then a full package install (uninstall, VPK, promote). The installed program and the five `sce_sys` files equal the
package; `profile.sav` and `profile.sav.bak` had the same hashes before and after the whole check.

| Goal | Measured | Met |
|---|---|---|
| Drive right after the install: no music gap, no card stop | no gap while driving, one gap of 53 ms in the main menu; four world reads of 0.6 to 1.4 s, all while loading | yes |
| Start | title 6.2 s, menu 13.0 s, garage 19.1 s, world 54.0 s; longest picture while loading 514 ms; no music gap while loading | no limit set |
| Jumps | camp jump 9.9 s, race start 15.3 s without the start flight of 16.6 s; controls page 49 ms, Vita picture 42 ms | no limit set |
| Performance, race 2: at least 98 % of pictures within 33.3 ms | 29.9 pictures a second, 99.57 % (24 pictures 50 ms, one 78 ms) | yes |
| Quality, race 2: never under 20 a second | 29.4 pictures a second, 95.9 % within 33.3 ms, longest 50 ms | yes |
| Night road with automatic resolution holds 30 | 29.9 pictures a second, 99.4 % | yes |
| Menus | six tabs with the icon row centred, no LIVE, no online tab, no QUIT GAME, SAVE present; other pages complete | yes |
| Garage choice after quitting without saving | driver skin tone still the new one after the next start (test profile) | yes |
| 40 minutes of repeated rounds: no crash, memory levels off | 12 rounds, no crash, no dump, no music gap, no shader miss; heap below | yes |

**Long drive** (Performance, automatic resolution on, original music, run flag on, about 55 minutes with start; each round free
ride, camp visit, race start and leaving the race, camp jump; once past x -51350 z -30256). Heap used in KiB at the same point of
each round; the largest free block is not logged by this build.

| Round | 1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 |
|---|---|---|---|---|---|---|---|---|---|---|---|---|
| Round start | 117347 | 119389 | 119389 | 119391 | 119391 | 119391 | 119392 | 119392 | 119393 | 119393 | 119394 | 119395 |
| In the race | 120796 | 121191 | 121192 | 121193 | 121196 | 121194 | 121195 | 121196 | 121196 | 121197 | 121198 | 121199 |
| Round maximum | 122365 | 122752 | 122752 | 122753 | 122754 | 122754 | 122754 | 122754 | 122756 | 122756 | 122757 | 122757 |

About 2 MB come in the first round, after that 6 KiB over eleven rounds. Peaks: LPDDR 165,989,824 B, CDRAM 36,765,696 B.

**Long pictures.** Every round the same loads behind the loading screen (camp 2.8 s, race 12.4 s, leaving the race 3.2 s, map
jump 8.3 s), one picture of about 940 ms on a race menu page, and pictures of 215 to 245 ms around leaving the camp, race start,
leaving the race and at one point of the free ride. Seen once and not explained: round 7, free ride while steering, 288, 587 and
430 ms; round 9, race countdown and start, 338, 744 and 227 ms.

A first long drive was stopped after five minutes because its list ran in the Original preset; it is not counted.

### The release package on the console (26 December 2026)

Built from the release tree as a stranger would (`./build.sh` in an empty home folder, code `a26d3a0`), the data sent over FTP, the program
installed by the system's installer. Of the 506 data files only the music pack differed from what the console already had.

| Check | Measured |
|---|---|
| Without `libshacccg.suprx` (`packtest.flag`): start, camp, free ride, race 1, back, race 1 with QUALITY IN RACES (since 29 December Graphics) | 0 programs missing, 0 shader misses, no message; first look-up 13.9 s, start 64.4 s instead of about 54 |
| Modes by place | free ride Quality, race Performance, back Quality; with the option on the race is Quality too |
| Race 2, whole, Performance | 99.5 % of the pictures within 33.3 ms, 29.9 a second, longest 50 ms |
| First camp at 22:00, 40 s, Performance | 100 % |
| Sand Dunes at 21:00 and 21:36, Quality, full size | 99.3 to 99.7 %; `suntone` 0 / 1 / 0: 8.47 / 8.33 / 8.26 ms processor, 33.4 ms graphics chip, so no cost that can be seen |
| As a player with Tide on, release packs alone: free ride, two jumps, race 1 to the finish, back | 0 shader misses, no gap in the music (at least 474 of 512 ms ahead); jumps loaded in 3.4 and 3.6 s, race in 12.3 s, 3.3 s black when leaving it; start 50.6 s |
| Memory | heap highest 92,368 KiB, lowest free video memory 30,720 KiB |

A scripted list must begin with `start` to play as a player does. The menu opens by itself; a `press START` before `world`, as lists had it
for the title, does nothing (`FirstStart`, docs/MENUS.md). With `play` or a pose first it runs in Original, for which a release brings
no programs: 20 shader misses and gaps in the music in one such run say nothing about the release.

### Falling scenery and the way back: how to check it

Built and seen in Vita3K on 2026-12-27.

1. **Races 9, 36 and 54.** Drive past the dead trees, the fire tower, the pylons and the barns. Pass: each falls once, with dust and sound, no hitch at the
   start of a fall (frame time), the wreck can be hit, and all of it stands again after "Restart".
2. **Way back** (Triangle, and a wreck), in a race and in the free ride. Pass: letters and dirt cover the picture completely, the sound starts with them,
   nothing of the world shows in front of them. The log line `PUTBACK the world stood still for` gives the wait (0.5 s is the least; 6 s would be the port's own limit)
   and the longest time to queue the film; `PUTBACK film loaded` its memory.
3. **The chip under the film** (`putbackflat`, on; [VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md), "The film over the way back"). CR36 in Quality as in
   wave e14, where the player is put back after 4.5 s: `gpu` was 59 to 142 ms in pictures 137 to 142. Compare `gpu` and `gpu:T01 back buffer` of the
   pictures in which `n:other` rises by about 15 (with the switch at 0) with and without `set putbackflat 0`. Expected from the pixels: at most about 40 ms.
   Done on 30 December with the switch at 1, against wave e14: at most 49.5 ms in CR36 and 44.0 in CR61 ("After the repairs").

### Films

**Measured on the console on 27 December 2026** (`ad64cf2a`, Performance; only the program was replaced, the packs were those on the card). The game's
own .bik files, 200 pictures of each film; milliseconds a picture, the film has 33.3:

| Film | 3 threads | 2 threads | 1 thread | slowest second, 3 / 2 / 1 threads | work of one picture, median / 95 % / longest (3 threads) |
|---|---|---|---|---|---|
| Intro | 12.2 | 15.6 | 28.5 | 18.4 / 22.4 / 41.5 | 34.0 / 56.0 / 78.1 |
| YellowStone | 18.3 | 25.0 | 48.7 | 23.9 / 31.2 / 60.8 | 52.0 / 79.0 / 126.6 |
| VIDGMPL | 19.8 | 26.8 | 52.1 | 25.7 / 32.7 / 63.0 | 57.0 / 81.0 / 113.5 |

| Played whole, 3 threads | Intro (two runs) | YellowStone, world loaded |
|---|---|---|
| Length | 22.6 s | 46.7 s |
| Pictures left out | 5 and 4 of 675 | 3 of 1401 |
| Damaged, sound too late, sound error, reopened | 0 | 0 |
| Start | 82 and 80 ms | 92 ms |
| Longest stand of a picture | 86 and 84 ms | 63 ms |
| Free KiB before (graphics / contiguous / main) | 51200 / 26624 / 148480 | 43008 / 6144 / 12288 |
| Free KiB after | 51200 / 26624 / 146432 | 43008 / 6144 / 13312 |

So the films play as they are, with three threads. The film after a race has its sound on the console (wave e12, 29 December): four ways into it, 2,190 blocks of sound, none late, 2 to 4
pictures left out, judged from the log and not by ear.

**How to check them.** Steps 1, 4 and 5 have not been run on the console. The files are `ux0:data/fuel/VIDEOS/720P/*.bik` of the game. Back up and restore `saves/profile.sav`.

1. **All films, memory.** `perf.cfg`: `set films 3`, `set filmpress 2500`; list `start`, `wait 30`. 22 lines `film over` are expected (the intro twice). Pass: `damaged` 0,
   sound error 0, no `does not play`, and the free memory of `film after` the same from the second film on.
2. **A whole film.** `perf.cfg`: `set films 2`; list `start`, `wait 30`. Pass: `Intro: ended at 22.` s with about 675 frames and a longest gap under
   70 ms. Look and listen: picture upright and whole, colours as in the PC film (a wrong plane order shows as blue skin), no green edge, lips and
   sound together at the end, no crackling.
3. **With the world loaded**, where memory is short: the same settings with `start`, `world`, `wait 60`, `snap menu`, `press B`, `wait 5`, `press B`, `wait 200`,
   `snap ride`. Pass: the menu is there long before `world` (`screen at ms`), the YellowStone film plays after Circle, then the free ride is there
   with its music and no loading picture in between. Then the same with a race chosen first and left by the pause menu, where less memory is
   free: the film comes on the black screen after the race. `MEMORY world` in the log is the free memory at that moment.
   The film must have its sound: `sound` with more than 0 `blocks` and `error 0x00000000` in `film over`, 5 to 7 `pictures of memory`, no `FAIL film`.
   (On 29 December, program `2054eee2`, 7168 KiB were free after the race and the film played once without sound, once not at all: "no thread for it". With the fix it has its sound, wave e12.)
   A line `does not play now` followed by `still owed` means there was no memory for it: it comes at the next arrival, but the reason in brackets is to be reported.
4. **By hand, as a player** (no `perf.cfg`): a button skips after 1.5 s with a fade; the title goes into the menu by itself, and Cross held from the intro on
   chooses nothing there; a camp visited for the first time shows its film, the second time none.
5. **PS button during a film,** then back into the game: the film goes on or ends, the game does not hang. Vita3K cannot show this.
6. **Speed again**, after a change of the decoder: `set films 2`, `set filmspeed 200`; list `start`, `wait 30`. Nine lines `FILMSPEED` before the intro.
   27 ms a picture or less with 3 threads is enough, the slowest second included.

### A first start of the whole VPK: how to check it

Done on 29 December (`2054eee2`, large VPK, new player): title 26.8 s after the start (22.8 of it the intro film), menu 32.9, garage 40.4, world 63.7. What a new player sees, on a console that already has the port. `packtest.flag` makes the program ignore the card's shader cache, the compiler, the
card's list of used programs, the check mark and a music pack on the card ([SHADERS](SHADERS.md) 11.11); nothing of them is changed or removed.

1. Install the **whole** VPK, not only `eboot.bin`: `app0:shaders/`, `app0:shaderlib/`, `app0:music/` are what is tried.
2. Move `ux0:data/fuel/saves/profile.sav`, `profile.sav.bak` and `language.cfg` to another folder, for a new game. No `perf.cfg`, no `refviews.txt`.
3. Create the empty file `ux0:data/fuelgx/packtest.flag`. The folder `ux0:data/fuelgx/packtest/` must not be there.
4. Start the bubble by hand. Take the time to the first picture, to the title and, after START, to the camp (film skipped with a button). Pass: no message.
5. Read `ux0:data/fuelgx/boot.txt` (`shader_check` is the one look at all programs, only at a first start; 13.9 s on the console at first, 2.2 s since the first start was made faster. A message with a bar shows only when it takes longer
   than 3 s, on a slow card: at 2.2 s it would be gone before it is read), and `usedshaders.txt` and `shadercheck.txt` in
   `ux0:data/fuelgx/packtest/`, which the program has made; no file `*.gxp` there.
6. Free ride for some minutes, one race and back. No standing picture longer than on a known console. **Options > Audio > MUSIC** on PROCEDURAL: Tide plays in free ride. On ALL: Tide and the original songs in turn, by chance.
7. Start it a second time and take the times again: the difference is what the first start costs. No line `shader check` this time.
   (At first the folder `packtest` was never made, so no note was kept and every start looked again: 2226 and 2204 ms.)
8. For the log lines, once more with a list (`start`, `wait 30`, `press START`, `world`, `wait 60`, `snap menu`) and `set quality 0` after deleting the folder `packtest`:
   `request index valid (app0:shaders/index.txt)`, `pack hit (app0:shaders/shadercache.pack`, `shader check: 0 programs missing`, no `shader MISS`.
9. Remove `packtest.flag` and the folder `packtest`, and put the three files of step 2 back.

## The graphics chip in CR57, CR20 and CR3 (2026-12-27)

Console, Performance, whole races (`runs/console/e1`), means in ms. "Slow" are the slowest tenth of the pictures by `gpu`, "fast" the fastest three tenths:

| | world, slow / fast | shadow atlas, slow / fast | soft shadow | draws, slow / fast | size, slow / fast |
|---|---|---|---|---|---|
| CR57 | 33.0 / 26.4 | 3.6 / 2.9 | 1.8 | 449 / 270 | 76 / 82 % |
| CR20 | 34.5 / 27.9 | 5.5 / 2.7 | 1.9 | 305 / 278 | 75 / 78 % |
| CR3 | 34.6 / 27.5 | 3.1 / 1.8 | 1.8 | 356 / 285 | 76 / 78 % |

World is `gpu:world` and `gpu:T01 back buffer` together.

**CR57: draws.** Over 22 places the size of the picture and the number of draws explain 86 % of the chip's time (2.1 to 2.6 ms per 100
draws, left over 0.8 ms); triangles add nothing once the draws are known. Two remedies, all draws of a picture in Vita3K, without opponents:

| Place (x, z) | before | `wallcull` | and more batches (`batchkb`) |
|---|---|---|---|
| 40383, -22351 | 336 | 279 | 257 |
| 40418, -22468 | 325 | 282 | 236 |
| 40218, -22612 | 211 | 188 | 163 |
| 40063, -22492 | 378 | 362 | 302 |
| 40203, -22447 | 338 | 321 | 291 |
| 40093, -22310 | 360 | 307 | 265 |
| 40269, -22301 | 280 | 263 | 221 |

That is 47 to 95 draws less, by the figure above 1.0 to 2.5 ms: an estimate. The pictures differ in weather, plants, smoke and scrolling
names only. What each does is in [WORLD_OBJECTS.md](WORLD_OBJECTS.md), "Fewer draws".

**`wallcull` costs more than it brings.** The same build in CR57 with it on and off, first 2,700 pictures, vsync:

| `wallcull` | on time | `p:worldqueue` | cpu | draws | world part of the chip |
|---|---|---|---|---|---|
| 1 | 89.3 % | 6.28 ms | 30.41 ms | 271 | 28.99 ms |
| 0 | 95.6 % | 2.71 ms | 25.95 ms | 295 | 28.16 ms |

It is off by default since. The build that brought it and the larger batches was late more often than the one before (CR57 24 to 36 %).
The chip's times of these races hold the wait for the screen, so they do not say what a draw costs. The 2.1 to 2.6 ms above came from
comparing different places, also with that wait in them, and are not to be relied on: pairs for the chip need `novsync 1`.
`move` rose in CR57 for another reason: broken pieces that trembled for a minute, about 0.3 ms each
([VEHICLE_DYNAMICS.md](VEHICLE_DYNAMICS.md), "Things that break or fall over").

**CR20 and CR3: not draws, and not triangles.** The counts of a race in Vita3K, laid over the console's times by place (squares of 20 m; 62 and
53 of them): the draws go with the world's time by a correlation of 0.0 and 0.2, of all the counts the triangles of the shadow pass in CR20 go with it most, by 0.54. The picture is at its
smallest size in slow and fast places. That leaves what a pixel costs, which Vita3K cannot tell; the pairs below ask the console. `wallcull`
leaves out 44 meshes a picture in CR20 and none in CR3; the larger batches change nothing there.

**The csv says more now:** `only:<scene>` (vertices alone, no pixels yet), `n:`/`t:`/`v:<kind>` (draws, triangles, vertices), `bodies` and `loose`
(moved by the last step), `behind` (meshes left out behind walls), `trunks` (us looking for trunks near a body). The `p:` columns went up to
65535 us and now go to 524271, above 32767 in steps of 16.

**Knocked-over things (29 Dec):** `steps` (steps of 1/60 s in this picture; a late picture makes three instead of two), `awake` (loose things fully
computed), `contacts` and `impulses` (of vehicles and those things), the last three over all steps of the picture. `loose` also counts those that sleep.

**Pairs for the console**, Performance, `novsync 1`, one lap each, compared by place (`x`, `z`), not by row:

| Set | Race | Question |
|---|---|---|
| `loosesave` 0 / 1, with vsync, whole race | CR57 (40000..40200, -22400..-22600), CR20 | Does `sim` stay below 9 ms at the stands with two steps? Compare by `awake` and `steps`; before (e10): 119 of 8,164 pictures above 15 ms, up to 24.4. |
| `batchkb` 1024 / 2048 (before the race is loaded) | CR57 | The same for the batches; is the memory there (`free cdram`, heap)? |
| `batchkb` 2048 with `batchvideo` 0 / `batchkb` 4096 with `batchvideo` 1 (before the race is loaded, a run each) | CR57, CR20, CR3 | Does the chip read vertices and lists from video memory as fast (`gpu`)? Fewer draws: `submit`. Writing the lists there: `p:worldqueue`. |
| `pixcount` 0 / 1 | CR20 at -53480/540 and -53260/300, CR3 at -51300/-30040 and -51280/-30380 | Which kind of thing fills the pixels of the slow places? |
| `grasssoft` 0 / 1 | CR58, and Quality in the open | What does the soft shadow on grass cost? Expected 0.15 ms (Performance), 0.3 ms (Quality). |
| `quality` 0, before and after the white line's cone per pixel (no switch) | first camp facing west, 01:00 | What do the 6 or so instructions on the paint cost? |
| `fxoff` 0 / 2, then 0 / 8 | CR3, CR20 | Tracks; rain and motes |
| `midflush` 0 / 50 | CR57 | Does the chip run out of memory for its lists? Then a flush makes it faster, otherwise slower |

Without a pair: `bodies` and `loose` in CR20 at -53258/297, where `move` once rose (Vita3K: 10 bodies there, 1 of them loose, up to 5), and `trunks` (Vita3K:
7 us a picture, longest 0.3 ms).

**Ground behind the deck in CR20 (`landhide`, 2026-12-28; off again the same evening).** In CR57 the game waited 2.1 to 2.5 ms a picture for
the worker that draws the walls, 6 to 8 ms in whole stretches, against 0.02 ms without: 84.4 and 83.1 % of the pictures on time in Performance (`62f46f4f`),
97.0 and 96.0 % in the wave before, without it. The two waves differ in more than this switch; a pair is on its way. Measured (wave e8, `0e096dfc`, two pairs in CR20): `gpu`
-1.7 and -0.9 ms, pictures within 33.4 ms 25 -> 42 and 32 -> 36 %, but `cpu` +2 ms and the wait for the jobs +2.5 ms. What was expected: The console's runs with and without ground (`e7/br_base`, `br_noground`,
Performance, `renderscale 75`) at 28 places of the lap, laid over the ground's triangles, the hidden ones and the ground in view at the same places
in Vita3K: hidden ground costs 0.59 +- 0.22 ms per 10,000 triangles, 18,100 are hidden on average where the deck is, so about 1.1 ms a picture
(0.6 to 1.7) is expected on the bridge and nothing elsewhere. The ground's worker does the extra work, and on the bridge the game thread waits 3.3 ms for it (p95 5.9), elsewhere 0.02.
Cure to measure: CR20 and CR57 with `set landhide 1`, `set wallquick 1`, `set wallsize 100`, `set wallrest 1` against `set landhide 0`; compare the pictures on
time (`tools/on_time.py`), `walls` in `PERFJOBS` and in the csv, `p:jobwait` and `gpu` by place. Vita3K over 3,000 pictures: `walls` 2.86 -> 0.50 ms in CR20 and
3.55 -> 0.40 in CR57; of the 13,400 triangles of ground hidden in CR20 13,100 stay hidden, of 14,500 in CR57 9,200. Expected on the console: `walls`
at a fifth of what it was, some 0.6 ms on the bridge.
Pair: `set quality 0`, `set autores 0`, `novsync 1`, `set renderscale 75`, list `realtime 1` / `race cr20 9000 CR20` / `state end`, once as it is and once with
`set landhide 1` in `perf.cfg` (it is read while the race loads). Compare `gpu:T01 back buffer` at the same places with x -53550 to -52910 and z -60 to 470 (22 places), and
`p:jobwait`. Under 0.5 ms there it goes out again. Water behind the deck was tried with it
and taken out again: at 71 places it left out one tile in all.
Vita3K, with and without, cameras of driven races: 32 places in CR20, 22 in CR3, 17 in CR8, no hole; shorelines differ because the
original's lakes rise and fall. In CR3 and CR8 260 and 1,220 triangles are hidden on average.

**Hidden ground by need (`landhide 3`, 2026-12-29; on in Performance and Quality).** From wave e12: CR20 is late by the chip
alone, 667 of the 710 late pictures of both modes on and around the bridge. The rule and its numbers are in [WORLD_OBJECTS.md](WORLD_OBJECTS.md). Expected in CR20:
1.0 ms of the chip in Performance, 1.4 in Quality (the flips of e11, taken with the same `wallquick 1`, `wallsize 100` and `wallrest 1` that the presets have now);
by `tools/on_time.py` on e12 96.3 -> 98.5 and 92.5 -> 96.4 % on time.
Wave e13a: it never came on, 0.0 % of 6,841 pictures in CR20 Quality; the processor's time was wrong (WORLD_OBJECTS.md), mended since. Wave e14 (`eb80b39f`, Quality, whole races): used in 98.6 and 98.0 % of the pictures of CR20 with one change, 70.6 % in CR3 with five, 34.7 % in CR57 with one; the processor's time in CR20 reads 22 ms.
To see: `LANDHIDE race finished` (share of pictures, changes: at most about 5), pictures on time in CR20 P and Q, and CR57 no slower. Pair: whole races as shipped and with
`set landhide 0`. For the gain alone `flip 90 landhide 2 1 nothing 0 1` with `set landhide 2`; a flip to 3 does nothing without `autores`.

**Objects behind great walls (`thinghide`, 2026-12-29; on in Performance and Quality. Wave e13b, CR20 in Quality, flipped: `gpu` -1.0 +-0.7 ms).** WORLD_OBJECTS.md, "Objects behind the same walls". Expected in CR20 0.1 to 0.25 ms of
the chip if the walls are ready as seldom as in Vita3K (43 % of the pictures at the bridge), up to 0.6 if always; about 0.25 ms of the processor. CR20 Performance and
Quality: `set landhide 1` and `flip 90 thinghide 0 1 nothing 0 1`. Compare `gpu`, `p:worldqueue`, `p:jobwait` and `behind` (0 at the bridge = walls late).
The same in CR57, which must not get slower.

**Smaller great walls (`wallradius 8`, 2026-12-29; measured and off again, 30 in all modes).** On the console in Quality, 30 to 8: chip -0.07 +-0.18 ms in CR20 and -0.17 +-0.19 in CR57, no more things left out, the walls cost CR57 0.44 +-0.12 ms more, and pictures that wait over 2 ms for the workers go from about 1 to 1.5 % (CR20) and from 0.2 to 0.7 % (CR57). WORLD_OBJECTS.md, "How large a thing has to be". Expected in CR57 about 0.3 ms of the
chip (4,500 triangles of ground at 0.59 ms per 10,000), and only while `landhide 3` is on. CR57 and CR20 with `set landhide 1`, `set wallload 8` and `flip 90 wallradius 30 8 nothing 0 1`;
compare `gpu`, `walls`, `p:jobwait` and `behind` (fewer with 8 = the walls come too late for the objects). The second line `LANDHIDE` has the memory and the time of collecting.

**Glow where it adds nothing (`hglowleast 10`, `hglowrows 1`, 2026-12-29; on in Performance and Quality).** On the console in Quality with the glow on, `hglowleast` 0 to 10: chip -0.73 +-0.33 ms in CR20 and -0.62 +-0.28 in CR3, the glow drawn in 45 to 67 % of the pictures; `hglowrows`: nothing measurable (-0.09 +-0.26, -0.20 +-0.39). LIGHTING.md, "Not where it adds
nothing". Expected: about 1.0 ms of the chip in the pictures without the passes (what the glow cost in the waves before), 41 % of those of CR20 and 40 % of CR3; `hglowrows` a small part of the compose pass.
For the gain alone `flip 90 hglowleast 0 10 hglowrows 0 1 nothing 0 1` with `set hglowauto 0`, CR20 and CR3; compare `gpu`. Whole races as shipped: the line `GLOW race finished`
and the pictures on time; the net should take the glow out less often.

**Vertex registers (`regmask`, 2026-12-28; on in Performance and Quality since 2026-12-29, measured: "Several switches in one drive").** For CR57, where the submit thread holds up late pictures (e8/l0_1, l0_3, without `landhide`:
19.8 ms in them, 372 draws, 50 us each; the game thread waits 7.1 ms for it). Every draw copies 3.5 KB of vertex registers into uncached memory and its program
reads about 0.6 (2.6 with bones). Vita3K, 1,500 pictures of CR57: 970 KB a picture -> 292, the same draws and the same picture. Expected: 1 to 2.5 ms less
`submit` in the late pictures, not certain, since the speed of that memory was never measured. By calculation from the two runs, 1.9 ms less would bring the
pictures whose `cpu` is over 33.3 ms from 24 to 12 %, 3 ms to 7 %; `gpu` alone is over it in 22 to 28 %. Pair: CR57 as in l0_1, once with `set regmask 1`; compare `submit` and
`join` where `draws` is over 330, and the microseconds a draw. With `laps 1` in a pair of its own, `PERFLAPS` shows how much of `uniforms` is left.

**Bushes and grass in the headlights (`headplants`, 2026-12-28; on in Quality).** Measured (wave e8) at Crater Lake at 22:00 in Quality: +0.5 ms, the tufts in the
beam are visible. Expected was: 0.4 ms in Quality and 0.1 in Performance at Crater
Lake at 22:00, less elsewhere, nothing by day (VEHICLE_EFFECTS.md, "Headlight beams"). Pair, in Quality and Performance: `time 22`, the pose
`cam crater 203.64 -2570.99 2.0005 200.6673 2131.776 -2569.6277 201.5491 2131.506 -2570.0318 61.645`, `set headplants=0` and `=1`. Compare
`gpu:T01 back buffer`, and the picture: the bush left of the way is brighter than on the PC in Vita3K (85/48/25 against 60/32/16).

**What the shadow map saves, and what of it the picture keeps (CR20, Quality, 2026-12-28, `e7/ql_*`).** Two runs with `shadowrows 512` against four
with 768, means of 50 places of 40 m: shadow passes -1.2 ms, `gpu:T01 back buffer` +0.62, total -0.61 +- 0.35 (scatter between runs; at places
above 33 ms -0.73 +- 0.38). The longer main scene is no scatter of the drive: `only:T01 back buffer`, its start with vertices and no pixels,
grows by 0.67 +- 0.20, the rest stays (28.45 and 28.41). In about 70 % of the pictures the chip still works on the main scene's vertices when
the shadow passes end, and then a shorter shadow pass is a longer wait. So: judge by `gpu`, not by a single pass. Of the pictures above
42 ms only 41 % wait, which is why the slowest 5 % gain 1.25 ms. Fewer triangles save vertex work too: inside the places 10,000
shadow triangles more go with 0.9 ms in the total (8 runs; a correlation, not a pair).

**Coarser casters of the player (`coarseshadow`, 2026-12-28; 20 in Performance and Quality).** Measured (wave e8, `gpu`): CR20 -0.7 and -1.4 ms, CR3 -1.1,
CR57 +0.4. 7,000 to 10,000 triangles less in the shadow map in every picture: about
0.7 ms in the total expected in CR20, 0.5 in its slowest pictures, 0.3 in CR57. Pair: the list of `landhide` above with and without
`set coarseshadow 20` in `perf.cfg`. Compare `gpu` first, then `gpu:T15/T16 shadow atlas` and `t:shadow`. The log has a line `[shadow] coarse caster` for the
vehicle and one for the driver, with the time in the background.

**Boxes after spheres (`boxcull`, 2026-12-28; stays off).** Measured (wave e8): 1, 2 and 3 without a clear gain. Expected in CR20 about 0.3 ms in the total: 0.2 for 3,000 triangles in the picture (hidden
ground cost 0.59 ms per 10,000, and these have no pixels either), 0.15 for 1,900 in the shadow map; up to 0.4 at single places, less than the
scatter in CR3 and CR57. Pair: the same list with and without `set boxcull 3` (1: shadow map alone, 2: picture alone). Compare `gpu`,
`t:world`, `t:shadow` and `cpu`, which must not rise.

**Great draws in pieces (`cutbig`, 2026-12-29; 3 in Performance and Quality, 0 in Original).** On the console it is driven in every race since wave e13c; what it brings alone is not measured. Cutting takes 0.07 to 0.18 s for an archive there. Read while a place loads: `set cutbig 0`, 1 or 2 in `perf.cfg` before the start for less. Expected in CR20 in the shadow map (`gpu:T15/T16 shadow atlas`) 0.3 to 0.7 ms for 6,700
triangles less, in CR57 next to nothing. Pair: the same list with 0 and 1. In one drive: `set cutbig 4` in `perf.cfg` and `flip 90 cutbig 4 5 nothing 0 1`; 4 draws the same triangles as 0, but with 17 % more vertices in the cut draws, so
this shows a little more than the gain against 0. The picture: 2 instead of 1, or `cutbig 4 6`; expected 0.2 to 0.4 ms in CR57 and CR20 for 1,300 to 7,900 triangles less, most with `thinghide 1`. Compare `gpu`, `t:shadow`, `t:world` and `cpu` (`p:worldqueue`), and note the `[cut]` lines (loading time).

**Sky dome in parts (`skysectors`, 2026-12-28; on in Performance, measured: "Several switches in one drive").** About 7,500 triangles and 8,200 vertices less in the main picture and the same again in
the face of the reflection cube where one is drawn, for 0 to 3 draws more. Expected 0.35 ms in the total in CR3 and CR57, a little less in CR20. Pair: the same
list with and without `set skysectors 1`. Compare `gpu`, `only:T01 back buffer` (with `only:world` in Performance), `t:other` and `cpu`.

**Order of the triangles (`triorder`, `groundstrips`, 2026-12-28, not measured yet).** Both are read while loading: only in `perf.cfg` before the start. Three runs of
the same list: `set triorder 1`, `set triorder 2`, `set groundstrips 1`, each against the plain one. Expected in the total by estimate: `triorder` 1.0 ms in CR20, 0.8 in CR3,
0.4 in CR57 where the picture waits for vertices; 2 against 1 unknown (reading vertices from memory). `groundstrips`: 0.7 ms less in CR20 if the chip keeps 12 vertices, 0.3 more
if it keeps 16. Compare `gpu` and `only:`. Note the times of the `[order]` lines in the log and the loading time of the race.

**The bloom round a high sun (`hglowdaybloom`, 2026-12-28).** On (100) in both presets. Measured in Performance (wave e11, 29 December): CR24 +1.65 ms, still 99.4 % on time; CR56 +0.3 to 0.8 ms. Quality not yet. Before it a day view with the sun above `hglowhigh` ran no pass of
the glow; now one that looks towards the sun runs the three small scenes in turn and one draw over the upper 51 to 67 % of the rows. Pair: the same list with and without
`hglowdaybloom 0`, `hglowauto 0`: CR56 and CR24 in Performance, CR13 (`pose c13 -3899.8 -4259.9 0.903`, `time 10.6916 7`) in Quality. Compare `gpu` and the share of pictures on time. Its blurs reach further since the evening, with as many samples.

**The day glow kept off the open sky (`hglowdaysky`, 2026-12-29).** On (100) in both presets. Measured (wave e11): 0.1 ms, within the scatter. By day the glow is two draws over the same pixels instead of one, told apart by the depth of the picture, and a picture
drawn smaller is enlarged together with its depth. Pair: the same list as above with and without `hglowdaysky 0`, `hglowauto 0`. Compare `gpu`; look at the edge between sky and far hills, which must show no seam or flicker while driving.

**The glow that jumped (`hglowskymark`, 2026-12-29, not measured yet).** On (1) in both presets. Look first: CR57 in Performance, second lap at the elevated way and the halls (1:16 of the test drive), sun at the left edge; with 0 the yellow light
on the hall and the tanks jumps, with 1 it must not. The same standing still at the first camp, looking east at 10:22 and west at 18:00. Then the pair in `gpu` with and without `hglowskymark 0`, `hglowauto 0`, CR57. The programs are the same for both; against the build before, the bright pass has one division for each of its 16 taps instead of one in all, over
at most 9,216 pixels in every third picture. The log must have no `shader MISS` for `fuelgx_hdr_15` and `_22`.

**The red out of dark places at night (`nightless`, 2026-12-29, not measured yet).** On (100) in both presets, from 22:00 to 6:00. Pair: the same list with and without `nightless 0`, first camp west and Crater Lake at
22:00 in Quality, CR59 (4:36) in Performance, at full size and with `resstep 75`. Expected: no difference in `gpu` beyond the scatter; it replaces the blend of a quad that is drawn anyway. Look at tyres and dark ground at the
first camp (nearly grey, no black holes, no steps in the sky), at the change of resolution while driving (no jump in colour) and at the exposure in the `EXPOSURE` lines, which must stay within 5 % (the meter puts the colour back; Vita3K cannot show that). The log must have no `shader MISS`.

**Roads by day (`groundext`, `groundgloss`, 2026-12-28).** `groundext` is measured and on in Performance too since 2026-12-29 ("Several switches in one drive"); `groundgloss` (Quality) is not measured yet. Three runs of the same list with `hglowauto 0`: both 0; `groundext 1, groundgloss 0`; both 1. In Quality
at CR13 (`pose c13 -3899.8 -4259.9 0.903`, `time 10.6916 7`) and driving CR20 and CR3, in Performance CR20 and CR13 with both 0 and with `groundext 1`, which decides whether Performance gets it too. Compare `gpu`,
`only:T01 back buffer` and the share of pictures on time. A pixel of a road takes 1 instruction more with `groundext` and up to 7 with both, of 25 to 67. The log must have no `shader MISS`.

**Haze of vehicles from their middle (`carhaze`, 2026-12-28; on since 2026-12-29, measured: "Several switches in one drive").** Counted in Vita3K, vehicles and riders, million vertex instructions a picture,
0 -> 4: CR20 12.2 -> 7.0, CR3 12.4 -> 7.4, CR57 7.9 -> 4.1; 99.9 to 100 % of their vertices take it there, with 8 as with 4. Expected by estimate 2.1, 2.0 and 1.5 ms in the total where the picture
waits for vertices. Pair: the same list with and without `carhaze 4`; it can be switched while the game runs. Compare `gpu`, `only:T01 back buffer`, and `cpu`, which gets the work: 15 times the formula of the haze per
vehicle and picture. The programs are in the shader set with the switch off too. The races must be free of fog, or near vehicles keep the formula.

**Riders with one blended matrix (`skinblend`, 2026-12-28; off, measured: "Several switches in one drive").** Counted without `triorder`, million vertex instructions a picture less: CR20 1.2, CR3 1.7,
CR57 0.1, by estimate 0.5, 0.7 and 0.04 ms where the picture waits for vertices; with `triorder` 2 about 40 % less of it in CR20 and a third less in CR3. Pair: the same list with and without `skinblend 1` in
CR3 and CR20; it can be switched while the game runs. Compare `gpu` and `only:T01 back buffer`. The programs are in the shader set with the switch off too.

**One picture of 107.6 ms in CR3** (row 1319, car at -51519/-30237, `p:navigator` at its maximum): the cause is not found. CR3 is a circuit, so no
route is searched. The drive replayed on the Mac from the csv costs 0.009 ms a picture and at most 1.5 ms of the thread's own time anywhere;
none of the arrows near that place takes longer than 0.5 ms. So the game probably waited there, for a lock or for its turn. The 1.5 ms were
the roads and rivers of a square not loaded yet, made for one arrow; by the usual ratio of this column (about 1 : 50) that would be 75 ms on the
console. That no longer happens: arrows and route ask for rivers only where the ground is loaded (`SampleMarkerWater`), 0.08 ms at most. If
it comes again, the log has `GPS SLOW` with the time of the route, of the height and of the water, and whether the ground was loaded: a long time with
`ground loaded 1` is a wait.
## The first waves, in one line

- **All 15/15 samples (`Waves H1, H2 & H3`) and the full Wave H4 open-world optimization + 11.6-minute stability drive are observed and passing on physical PS Vita hardware (`PCH-2000`, 3.65 Ensō, 128 GB SD2Vita, `0` core dumps).**
