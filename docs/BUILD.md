# Building and running the GXM smoke test

**Status: never run on a console. Emulator results below are Vita3K only (v0.2.1 build 4709, firmware 3.74).**
On 2026-12-20, with the owner-supplied `libshacccg.suprx` in the emulator's `ur0:/data/`, all five steps pass in
Vita3K: the module loads, the four embedded Cg programs compile without diagnostics, and the triangle, the
textured quad and the off-screen-target quad are visibly drawn (details in "Emulator result, 2026-12-20" below).
That shows the emulator accepts and renders this call sequence; it shows nothing about a console. The GXM call sequence is
written from the headers and from memory of common usage, not from a verified
sample; see "Unsure points" below.

Compiler route (decided 2026-12-20): the program calls SceShaccCg directly, with the same call sequence
as vitaShaRK's `shark_init_simple`; vitaShaRK is not vendored, because its `shark_init` needs `shacccg_ext.h` /
`sceShaccCgExtEnableExtensions`, which the SDK snapshot does not have. Revisit only if a run shows the compiler
needs that extension library (`third_party/README.md`).

## Requirements

- vitasdk snapshot at `~/projects/vitasdk` (GCC 15.2), CMake >= 3.16, Ninja or Make.
- Nothing is fetched; no third-party sources are needed (see `third_party/README.md`).

## Configure and build

```sh
cd openfuel        # your clone
cmake -S . -B build -G Ninja \
      -DCMAKE_TOOLCHAIN_FILE=$HOME/projects/vitasdk/share/vita.toolchain.cmake
cmake --build build
```

Output: `build/samples/gxm_smoke/gxm_smoke.vpk` (about 24 KB), plus
`gxm_smoke.self` and the ELF next to it. Title id `FSMK00001`, title
"GXM smoke test". The SELF is built with `UNSAFE` because the program loads a
module with `sceKernelLoadStartModule`; the console must run homebrew that
allows unsafe SELFs.

## What you must supply on the console

A player of a release with its shader packs (`data/shaders/`, copied to `ux0:data/fuelgx/shadercache/`) needs no compiler
(`docs/SHADERS.md` 11.11). Everything that makes programs does:

The SceShaccCg compiler module is not part of the SDK or of this repository.
You provide **`libshacccg.suprx`** from your own console (it is never
fetched, moved or copied by scripts). The program
tries, in order:

1. `ur0:/data/libshacccg.suprx`
2. `ux0:/data/libshacccg.suprx`
3. `ux0:/data/fuel_smoke/libshacccg.suprx`

and prints the result of each `sceKernelLoadStartModule`. Put the file at the
first path. (How the module is extracted from the console
is not described here and not checked from this machine.)

## Install

Copy `gxm_smoke.vpk` to the console and install it with the usual VPK installer
(e.g. VitaShell), or unpack it to a folder and run it from there. The bubble
is "GXM smoke test".

## Reading the log

Everything goes through `sceClibPrintf` with the prefix `[gxm_smoke]`, so a
UART or a debug-log plugin (or a `psp2shell`/netdump style tool) shows it.
Every call prints `ok <name>` or `FAIL <name> -> 0x<code>`, and each step ends with a `STEP n PASS` or
`STEP n FAIL` line. After the first failure the program stops and waits for Start; once step 2 has passed, the
CPU-drawn pattern stays on screen during that wait with the last bar red.

Expected on success, in order:

```
start. Vita3K only, never on a console; Cg sources never compiled before.
== step 1: GXM set-up (no shader programs) ==
ok sceGxmInitialize, sceGxmCreateContext, sceGxmCreateRenderTarget(display 960x544),
ok sceGxmColorSurfaceInit(display) / sceGxmSyncObjectCreate (x3), scratch surface + sync object,
ok sceGxmShaderPatcherCreate, sceGxmTextureInitLinear(checker), sceGxmCreateRenderTarget(offscreen 256x256),
ok sceGxmColorSurfaceInit(offscreen), sceGxmTextureInitLinear(offscreen)
STEP 1 PASS
== step 2: 300 frames without shader programs ==
scratch scene 0..4 Begin/EndScene -> 0; frame 0..2, then every 100: DisplayQueueFinish, BeginScene(offscreen),
EndScene, DisplayQueueAddEntry -> 0x00000000
STEP 2 PASS
== step 3: load SceShaccCg ==
sceKernelLoadStartModule(ur0:/data/libshacccg.suprx) -> 0x<uid>
SceShaccCg version: ...
STEP 3 PASS
== step 4: run-time Cg compile, pipelines ==
compiling vs_color.cg ... / ok vs_color.cg -> N bytes of GXP   (x4, plus any cg warnings)
pipeline color / pipeline textured (params found, ok ... CreateVertexProgram / CreateFragmentProgram)
STEP 4 PASS
== step 5: render loop (Start exits) ==
frame 0..2 sceGxmBeginScene/EndScene/DisplayQueueAddEntry -> 0x00000000, then one line set every 600 frames
STEP 5 PASS
Start pressed after N frames; shutting down
```

On screen during steps 2 and 3: eight vertical bars across the top three quarters, from the left red, green, blue,
white, yellow, cyan, magenta, grey; below them a black band with a white stripe moving to the right; a 1 px white
frame on the window edge. The code writes 32-bit words `0xFFBBGGRR` (the A8B8G8R8 memory order), so seeing red
first, then green, then blue means the display format's channel order is as assumed. If step 3 fails (module
missing) the grey bar turns red and the pattern stays until Start: "set-up fine, compiler missing". A black picture
means the set-up (or the display path) failed.

After step 5 starts: dark blue background; left a red/green/blue triangle, middle a
orange/light-blue checker quad (cells 8 px of the 64 px texture), right the same checker quad that was first drawn into
the 256x256 off-screen target (on a dark blue clear) and then sampled. The
right quad should look like the middle one with a dark border.

## Test steps and what a successful run would show

All five steps have run in Vita3K only (see "Emulator result, 2026-12-20"); none has run on a console. The right-hand column is what each step is meant to
answer.

| Step | What runs | What it would show for the port |
|---|---|---|
| 1 | `sceGxmInitialize`, context, ring buffers, display render target, 3 display buffers with sync objects, shader patcher (no programs), off-screen render target + colour surface + texture, 64x64 checker texture | The base set-up and the memory-block recipe (CDRAM for framebuffers/targets, uncached main memory for vertex data and USSE) are valid; error codes for budget problems appear here. No shader needed |
| 2 | 5 empty scenes on a 4th display-sized surface with a sync object, then 300 frames of `DisplayQueueFinish`, empty scene on the off-screen target, `sceGxmFinish`, CPU-written colour bars + moving stripe in the display buffer, `DisplayQueueAddEntry` | Display buffers, stride 1024, size, A8B8G8R8 channel order and the flip work, visible in the screenshot; begin/end scene and queue return codes. No shader needed |
| 3 | Load `libshacccg.suprx` | The owner-supplied module loads from the app. On failure the pattern stays with the last bar red. Emulator: loads, `module_start` returns 0 |
| 4 | `sceShaccCgCompileProgram` on four embedded Cg programs, copy the GXP, patcher registration, vertex/fragment programs | Whether the run-time compile route (and the SDK header layout of `SceShaccCgCompileOptions`) can be used, whether diagnostics are readable, vertex attribute/stream set-up from compiled parameters; needed before any HLSL-to-Cg translation is worth doing |
| 5 | Clear quad + coloured triangle (left), textured quad with the checker, point filter (middle), scene A draws that quad into the 256x256 linear target and scene B samples it (right) | The default uniform buffer, indexed draw, colour and `tex2D` pipelines, texture binding by sampler resource index, one render-target chain (target on texture memory, two scenes per frame, texture read after write); clear is done as a draw (GXM has no clear call). PASS = no call error and, where the emulator allows it, 7 pixel probes of the display buffer read back after `sceGxmFinish` match (see below) |

What the program cannot answer: it has no depth surface (depth function ALWAYS), so the clip-space depth range
is untested; the half-pixel / pixel-centre convention is not probed; it draws with NDC y up and no flip, and the
v direction of a render target shows only as a colour inversion of the checker between the middle quad and the
right quad (8 rows, a vertical flip swaps the two colours); `WPOS`, `TEXUNITn` and `ATTRn` spellings of the
translator are not used (the Cg here uses plain parameter names and finds them by name).

The "quad pool" and "dynamic batch" paths of the original are
not in this first program; steps 3 and 4 draw from one static buffer.

## Unsure points (GXM)

- Scene ordering for step 5: scene A is begun with no sync objects and scene B
  samples its output with no explicit fence or notification. Whether
  `sceGxmEndScene` notifications, a sync object or `sceGxmFinish` between the
  scenes is needed (and a texture cache flush) is unverified. Symptom if wrong:
  the right quad flickers or shows the previous frame.
- `sceGxmSetFrontDepthFunc(ALWAYS)` and `sceGxmSetRegionClip` are called with
  no depth/stencil surface; unclear whether either is required or rejected.
- `sceGxmCreateRenderTarget` with `driverMemBlock = -1`, `scenesPerFrame = 1`
  even though the off-screen target is rendered once per frame in its own object.
- Off-screen texture is linear with stride equal to width (256 pixels); the
  colour surface and texture share the CDRAM block mapped READ|WRITE.
- Display queue: `displayQueueMaxPendingCount = 2` with three buffers, and the
  callback calls `sceDisplayWaitSetFrameBuf`. Callback data is a one-pointer struct
  copied by `sceGxmDisplayQueueAddEntry`.
- `sceShaccCgCompileProgram` third argument (`unk`) is 0 as in vitaShaRK;
  `SceShaccCgCompileOptions` is zeroed (not `sceShaccCgInitializeCompileOptions`)
  and filled field by field as vitaShaRK does. `_newlib_heap_size_user` is set
  to 96 MB so the compiler's `malloc` has room; the size is a guess.
- The Cg uses `float4 out vPosition : POSITION`, `TEXCOORD0` varyings, an
  unsemantic attribute list, `uniform sampler2D` and a bare `float4 main()` return
  value from memory of Vita Cg practice; none of it has been compiled.
- Texture V direction when sampling a render target is not examined (no flip).

## LiveArea pictures of FUELIG001

The icon, the start picture, and the LiveArea background and gate are the game's own artwork, taken from a retail
install. Retail pictures never go into git, so each machine makes them itself:

```sh
python3 tools/make_livearea.py                    # needs Pillow, pngquant, clang++ and the retail install
python3 tools/make_livearea.py --check            # size, 8-bit palette, no interlace, no alpha
```

It reads `~/Projects/fuel-game` (or `$FUEL_GAME_DIR`, `--game-dir`) and writes to
`~/Projects/vita3k/runs/livearea_retail/` (`--out`): the four pictures, and `sheet.png`, which shows them as the console
puts them together. They were chosen on 2026-12-25 among five versions (the others are in `49850fc`).

| Picture | Source |
|---|---|
| `bg.png`, background | `SetupFiles/ScreenTest.jpg`, a quad race |
| `startup.png`, gate | loading picture, bitmap `0x78308D0C` of `DATAS/LWYOMING.DPC` |
| `icon0.png`, bubble | the same loading picture, mirrored above and below because the logo is wider than it is high |
| `pic0.png`, start | title picture over the whole screen, bitmap `0xFB2DDC70` of `WORLD/MENU.DPC` |

CMake takes the pictures from the folder in `FUEL_LIVEAREA_DIR` (default as above), every build looks again, and
`samples/fuel_ingame/sce_sys/livearea/contents/template.xml` goes with them. Unless all four are there, the package is
built without pictures and the configure step says so. A VPK with the pictures holds retail artwork: do not pass it on
and do not commit it.

Template style `a1`: the 280x158 gate covers x 280..560, y 139..297 of the 840x500 background (from Vita3K's layout
table, not measured on a console). The console refuses other PNG forms (error `0x8010113D`). Uploading `eboot.bin`
alone brings no new picture to an installed title, so `tools/run_vita.sh` compares the VPK's `sce_sys/` files with
those in `ux0:/app/<TITLEID>/` and, if one differs, uninstalls the title and installs the whole VPK (the bubble may move
on the home screen; saves under `ux0:/data/fuel/saves/` stay). `param.sfo` is not compared: after changing only the
bubble name, or going back to a package without pictures, uninstall the title by hand. None of this has run on a console
yet.

## Running in Vita3K

Set up done on this Mac (Apple Silicon, macOS 27.3), 2026-12-20. Nothing here needed a click.

**Emulator.** Vita3K `v0.2.1 4709-4d2eb5773` (Vita3K build 4709, commit `4d2eb57730e822a6f8452ba04723ab025794e0d7`),
the nightly "continuous" release asset
`https://github.com/Vita3K/Vita3K/releases/download/continuous/macos-arm64-latest.dmg`
(sha256 `1c8b715a40ba82c82f6f46c22e3a1d37ace2e190958a6a06e7bcfc1bacf9ee7c`). `Vita3K.app` was copied out of the dmg to
`~/projects/vita3k/` (not a git repo). The download carried no quarantine attribute (only `com.apple.provenance`), so
nothing had to be cleared. Data directory: `~/Library/Application Support/Vita3K/Vita3K` (`fs/ux0`, `fs/ur0`, ...,
`vita3k.log`). The nightly URL moves on; record the version printed by `Vita3K -v` when results are compared.

**Firmware** (installed from the command line, `Vita3K --firmware <file.PUP>`; quits when done), both from Sony's update servers,
saved in `~/projects/vita3k/dl/`:

| Package | URL | Version |
|---|---|---|
| main (`PSVUPDAT.PUP`, 133,834,240 bytes) | `http://dus01.psv.update.playstation.net/update/psv/image/2022_0209/rel_f2c7b12fe85496ec88a0391b514d6e3b/PSVUPDAT.PUP` (linked from the PlayStation system software page) | 3.74 |
| fonts (`PSP2UPDAT.PUP`, saved as `PSP2UPDAT_fonts.PUP`) | `http://dus01.psp2.update.playstation.net/update/psp2/image/2019_0924/sd_8b5f60b56c3da8365b973dba570c53a5/PSP2UPDAT.PUP?dest=us` (the `bit.ly/2P2rb0r` link used by Vita3K) | 3.73 |

**`libshacccg.suprx` is not in the firmware.** `fs/vs0/sys/external/` holds 141 modules, none is the Cg compiler, and
`find fs -iname '*shac*'` finds nothing. Vita3K's own `SceShaccCg` module is a list of `UNIMPLEMENTED()` stubs. So the
smoke test stops at step 3 in the emulator unless your own `libshacccg.suprx` is in
`~/Library/Application Support/Vita3K/Vita3K/fs/ur0/data/` (the first path the program tries is `ur0:/data/`). With
it Vita3K loads and runs the module (next section).

**Command line used** (all of it scripted in `tools/run_vita3k.sh`):

| Need | How |
|---|---|
| install firmware | `Vita3K --firmware PSVUPDAT.PUP`, then the font package the same way |
| install a VPK and start it | `Vita3K --frontend sdl path/to/app.vpk`: installs, then boots the title, plain SDL window, no GUI. An already installed title can be started with `-r <TITLEID>`. |
| renderer | `-B Vulkan` or `-B OpenGL` (Vulkan runs through MoltenVK on Apple M2 Max here) |
| log to file | the log goes to stdout (redirect it) and to `<data>/vita3k.log`; `-l 0..6` sets the level (`sceClibPrintf` lines appear at level 2, info) |
| keep config untouched | `-w` |
| exit | send SIGTERM; the emulator closes cleanly. The program itself only exits on Start. |

Screenshot: `screencapture -l <window id>` on the emulator window only (the id comes from a small Swift helper the
script builds into `~/projects/vita3k/bin`). **Never use a full-screen capture**; it records whatever else is open.
No permission prompt appeared on this Mac; if macOS asks for screen recording, allow it once for the
terminal app that runs the script.

```sh
tools/run_vita3k.sh [-a gxm_smoke|backend_boot|backend_draw2d|backend_texture] [-t SECONDS] [-s SHOT_SECONDS] [-b vulkan|opengl] [-n] [OUTDIR]   # default OUTDIR under $TMPDIR; -a backend_*: see docs/BACKEND.md
```

It builds, installs firmware if missing, installs and starts the VPK, waits, screenshots, closes the emulator, writes
`program.log` (the program's lines only), `vita3k_stdout.log`, `vita3k.log`, `screenshot.png`. Exit status: 0 no
`FAIL`, 1 a `FAIL` line, 2 set-up or build problem, 3 program did not start. It also prints the `STEP n PASS/FAIL` lines.

**What a run shows, and what it does not.**

- It shows whether the program starts, which calls return which error codes in the emulator's HLE, and the Cg
  compiler's diagnostics (once the real module is loadable). That is useful for finding spelling and call-order mistakes
  before using the console.
- It is not hardware. It says nothing reliable about speed, the memory budget (the emulator does not enforce CDRAM /
  LPDDR limits as a console does), or tile-renderer costs (scene count, load/store of render targets, F16 target cost).
- It may accept GXM calls, parameters, formats and alignments a console rejects or renders differently, and it may reject
  or mis-render things a console handles. A clean emulator run is not a pass; only a console run settles the
  "Things only a console run can answer" list in the README.
- Without the module: steps 1 and 2 pass, step 3 fails, and the window shows the colour bars
  with the last bar red, program waiting for Start. Vita3K shows a CPU-written display buffer only if no scene has been
  begun on that buffer's own colour surface: an empty scene on a display surface made the window black from then on
  (the emulator shows its render result and ignores CPU pixels). So step 2 puts its scenes on the off-screen target
  and on a scratch surface, and writes the pattern into the display buffers only with the CPU. Whether a console shows
  CPU pixels in a buffer that also had a scene is not tested. `tools/run_vita3k.sh -s N` sets a fixed screenshot time;
  by default the script now waits for the `STEP 5` line and shoots 2 s later (an earlier default of 6 s fell in step 2,
  which is why the step-5 draws first seemed to be missing).

## Emulator result, 2026-12-20 (Vita3K only, not a console)

Vita3K v0.2.1 build 4709, firmware 3.74, macOS arm64. The owner-supplied `libshacccg.suprx` was in
`fs/ur0/data/`; the default config loads it (`module_start` returned 0, version string "SDK 3.0.0 ... shacc r13225").

- **Steps 1 to 5 all print PASS.** The four Cg programs compile with no diagnostics (not even warnings): `vs_color`
  328 bytes of GXP, `fs_color` 228, `vs_tex` 320, `fs_tex` 260. `sceGxmProgramCheck`, patcher registration, vertex and
  fragment program creation return 0; the render loop runs 600+ frames with every call returning 0.
- **The step-5 draws were never missing.** The earlier "black area" screenshot was taken about 6 s after start, while
  step 2 (CPU colour bars) was still running; step 5 begins after step 4's compile. With the screenshot taken during
  step 5 the window shows the dark clear colour, the vertex-coloured triangle (red bottom left, green bottom right,
  blue top), the orange/light-blue checker quad, and the off-screen-target quad (same checker with a dark border), in
  the intended places, with the same v direction in the middle and right quads. Same picture with the Vulkan
  renderer (default) and with OpenGL (`-b opengl`). Draw state in the program (cull none, depth ALWAYS, no depth
  buffer, default viewport, region clip, one dynamic uniform set per draw) was not at fault.
  The display scenes use the display buffer's own colour surface and sync object with the CPU pattern overwritten by
  a sentinel first; the earlier "black window after a scene on a CPU-drawn buffer" problem did not appear in step 5
  because the CPU never draws into the buffers again.
- **Pixel check.** The GPU result is not visible to the CPU in Vita3K: reading the display buffer after
  `sceGxmFinish` returns the sentinel written before step 5, with `disable-surface-sync` true (the default) and also
  false (`tools/run_vita3k.sh -y`, private config copy). So step 5 prints `STEP 5 PASS (calls only) ... READBACK
  UNAVAILABLE`, and the real check is done on the host: `tools/check_screenshot.py` reads 7 pixels of the window-only
  screenshot (background, triangle centroid, two checker cells of the middle quad, background and two checker cells of
  the render-target quad) and `run_vita3k.sh` runs it; all 7 match. The macOS window capture colour-converts saturated
  colours (orange 255,64,32 reads 222,64,34; light blue 64,192,255 reads 120,192,253), so those probes use a wide
  tolerance: they tell orange from blue from background and show the v direction, not exact values. The in-program
  probes (`readback_check` in `main.c`, expected colours 26,26,46 / 85,85,85 / 255,64,32 / 64,192,255) would give
  exact values wherever the GPU result is visible to the CPU, and fail the step if it is visible and wrong; whether a
  console shows it is not tested.
- **GXP blobs.** Step 4 writes the four compiled programs to `ux0:data/fuel_smoke_<name>_cg.gxp`. In the emulator
  that is `~/Library/Application Support/Vita3K/Vita3K/fs/ux0/data/fuel_smoke_{vs_color,fs_color,vs_tex,fs_tex}_cg.gxp`.
  They are outputs of Sony's compiler; keep them out of git.
- **Not established:** anything about a console (acceptance of these calls, speed, memory, behaviour of scenes on
  sync objects, CPU read of a display buffer); depth range, pixel centre and `WPOS` origin (not probed); whether
  the SceShaccCg spellings the translator assumes (`ATTRn`, `TEXUNITn`, `WPOS`, `half`, struct uniforms, `discard`,
  two colour outputs) compile (this program uses none of them).

## vita-elf-create: SCE data at the end of the text segment

Symptom: the link succeeds, then `vita-elf-create` aborts with `Cannot allocate N bytes for SCE data at end of segment 0;
segment 1 overlaps` (N was 1972 for these samples). Cause, as measured here with `vita-elf-create` from the installed SDK: it
appends the SCE module data to the end of the text segment, in the gap before the data segment, and the linker places the
data segment at the next 64 KiB boundary above the text. When the text segment ends less than about N bytes below that
boundary there is no room. It depends on code size alone, so an unrelated change can trigger it or hide it. Reproduced by
linking `backend_draw2d` with a padding section of 122,000 bytes (text end 0x8103fc10, data start 0x81040000); the same
link passes at 120,000 and 124,000.

Remedy in the tree: `tools/vita_text_slack.ld`, an `INSERT AFTER .eh_frame` linker fragment that advances the location counter by
16 KiB without a section, added to the link flags of every executable by the top-level `CMakeLists.txt`. The data segment is
placed from the advanced position, so the gap is at least 16 KiB whatever the code size; the file does not grow. Checked by
linking `backend_draw2d` with padding values from 121,000 to 124,000 (11 links, steps of 250 and one of 500 including the
failing 122,000): all pass `vita-elf-create`. The earlier workaround (compiling the self-test with `-Os`) was removed. Not
checked: loading on a console (the emulator loads these builds), and whether a very different import count needs more than
16 KiB (the SCE data was about 2 KiB). If a different SDK version changes the layout rule, the symptom above is the cue.

## libstdc++, newlib and our threads

Threads are made with `sceKernelCreateThread`, pthread is not linked. libstdc++ then takes the program for single-threaded:

- `std::shared_ptr` counts were plain loads and stores. `src/toolchain/sys/single_threaded.h`, in the include path of every
  target, makes them atomic.
- The guard of a function-local `static` was no lock. `src/thread_guard.cpp` replaces the three `__cxa_guard_*` functions; the
  linker option `-u __cxa_guard_acquire` takes them before `libstdc++.a`.
- `std::mutex` is **no lock at all**: `lock()` and `unlock()` are compiled to nothing, without a warning. On the console use
  `ShortLock` (`include/fuelgx/short_lock.h`, for a few lines) or a kernel `LwMutex`. Found when two threads of the film decoder took
  the same packet and freed it twice; the block tables of a film player that is gone since and of `src/heap_watch.cpp` had the same fault.
- `std::atomic_load(&shared_ptr)` and its relatives (`_Sp_locker`) have no lock. Nothing uses them; do not start.

newlib: `malloc`/`free` hold a recursive kernel mutex, `errno` and the `printf` state are per thread. The list of open `FILE`s has
no lock (`__sfp_lock_acquire` is empty): `fopen`/`fclose` only on the game thread, workers use `sceIo*`.

## The steps of `build.sh`

The way for a player is in [INSTALL](INSTALL.md#2-building-it-yourself). This is what stands behind the one command.

Without a folder it looks in the usual Steam and disc install places (not checked against such installs). On Windows
with WSL, a game in `C:\Games\FUEL` is `/mnt/c/Games/FUEL`.

It first says what it will download, from where and how large, and asks. `--yes` answers for scripts. Everything goes
into `.deps/` inside the clone; what is made from your game goes into `~/openfuel-setup` (`--out` changes it). That
folder must not be passed on: it holds the game's data.

A release that brings the home screen pictures (`data/livearea/`) needs neither Pillow nor a C++ compiler on your
computer; its `python` step says "Not needed". Such a release
downloads only the VitaSDK and the source of FFmpeg: no Python packages at all.

You should see nine numbered steps and at the end a table with `done` (or `skipped`) for each, then `Ready.`

| Step | What it does | Download | Time here | On disk |
|---|---|---|---|---|
| `sdk` | the VitaSDK, a fixed version, checked by its checksum | about 100 MB | 15 s | 0.5 GB |
| `python` | a Python environment with Pillow (not needed if the release brings the pictures) | about 5 MB | 5 s | small |
| `livearea` | the four pictures for the Vita's home screen | - | 5 s | small |
| `bink` | a small FFmpeg that decodes the game's own films; left out if it does not build | about 11 MB | 1.5 min | 0.2 GB |
| `mymusic` | the same FFmpeg once more, with the decoders for MY MUSIC; left out if it does not build | - | 2 min | 0.2 GB |
| `vpk` | compiles the program and packs `openfuel-vita-1.0.1.vpk` with the shader programs a release brings; with the music packs also `openfuel-vita-1.0.1-with-music.vpk` ([how](#the-version-with-music)) | - | 2.5 min | 0.6 GB, 1 GB with music |
| `data` | copies what the port reads from your game, the films too | - | 1 s to minutes | 4.0 GB |
| `shaders` | copies the game's shader files | - | seconds | small |
| `music` | nothing to do | - | - | - |
| `music --from-game` | cuts a free-ride pack from your game, separating two of its songs into instruments | about 460 MB | 3.5 min | 2 GB |

Times are from a Mac with an Apple M-series processor and a fast connection. A release with its ready-made pictures
and shader programs takes about 6 minutes and downloads about 110 MB. The data step
is that quick only where the file system can share a file's content (APFS on the same disk). A slower computer takes
longer, above all for `vpk`. The development repository brings neither.

### Single steps, alone

```
./build.sh check             what is there, what is missing, the state of every step
./build.sh sdk | python | livearea | bink | mymusic | vpk | data | shaders | music     one step
./build.sh --with-music | --no-music     the VPK with the procedural music, or only the small one
./build.sh music --from-game     free-ride music cut from your game; "./build.sh music" takes it away again
./build.sh send HOST         copy the result to a Vita that runs vitacompanion (not tried from this folder)
```

A finished step is skipped as long as its inputs are the same; `--force` does it again. A run that was stopped or failed
goes on where it was when started again: downloads resume, half-made files are not taken for finished ones. Each step
writes a log, `~/openfuel-setup/logs/<step>.log`.

### The version with music

`./build.sh` makes the small version and says so; that is no error. For the one with the music, put all four packs of the release into `data/music/` of the clone first. Then
`./build.sh` makes both VPKs from one build. `--no-music` makes only the small one all the same; `--with-music` insists on the music and stops at once, with the names, if a pack is missing.
`./build.sh check` says which version it would build and how much room that needs.

- **Your game's own songs in free ride:** `./build.sh music --from-game` cuts the pack from two songs of your copy. It asks
  before downloading Python packages and the model `htdemucs_ft` of
  [Demucs](https://github.com/facebookresearch/demucs). The program code of Demucs is MIT; its author says the **model
  weights are not covered by that licence and are provided only for scientific purposes**, and part of the music they
  were trained on may only be used for academic purposes. The pack is for your own use: **do not pass it on.** It needs
  Python 3.9 to 3.13. A pack on the memory card wins over the one in the VPK. A later plain
  `./build.sh` or `./build.sh music` takes it out of the output again; delete it on the console too. `--from-game` again brings yours back
  without separating the songs a second time.
- If the music step fails, everything else is still built.

Music cut from your game is one file on the console, `ux0:data/fuel/MUSIC/freeride_proc.pack`.

### Where it was tried

As of 25 December 2026 the build was tried with one installation of
the game, from a clean start, on a Mac with an Apple processor and on Linux (in Docker containers on that Mac):

| System | Tried |
|---|---|
| macOS, Apple processor | every step |
| Ubuntu 26.04 LTS, arm64 | every step but `music` (6 minutes on 2 processor cores); also a game folder with other upper and lower case, paths with spaces, stopping and going on |
| Ubuntu 24.04 LTS, x86_64 (emulated, so slow) | every step but `music` (14 minutes, nearly all of it `vpk`) |

The step `music` has **not** been tried on Linux. **Not tried at all:** Windows (WSL), Linux on a real PC, other Linux
distributions, Intel Macs, and other editions of the game (disc, Steam, other languages). Expect trouble there, and
please report it. The result of these steps was installed and played on one PS Vita, sent over FTP and installed by a
developer tool; the way over USB and VitaShell is the usual one for homebrew.

On Ubuntu 26.04 the Python is 3.14, which the packages that cut music out of your game do not support yet (they need
3.9 to 3.13); everything else works with it.
