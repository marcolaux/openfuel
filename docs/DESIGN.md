# Design and layout

For people who want to read or change the code. This was the project's README until the preparation of the public
release (25 December 2026); what the project is and how to use it is in [the README](../README.md). Paths such as
`docs/...`, `tools/...` and `src/...` are from the top of the repository.

Design for the PS Vita (GXM) back end of a native port of FUEL (2009, Asobo, Zouna engine), plus a build-only
smoke test. A first half, outside this repository, wrote the Direct3D 9 renderer `D3D_Renderer_Z` down as C++ until its
behaviour was known; this repository says how a GXM back end would be written against that knowledge.

## State, in plain words

The game runs from the start through menus, free ride and races, in Vita3K and on a PS Vita. What works and what is missing is in
[the README](../README.md); timeline, numbers and open points are in [`PROGRESS.md`](PROGRESS.md).

- **Three sets of drawing options:** 0 Performance, 1 Quality (the default; the option Graphics chooses between these two), 2 Original. Original draws as the PC
  version does, is far too slow for the console and is not in the menu; comparisons with the PC use it. The numbers of each set are in `include/fuelgx/tunable.h`.
- **Speed:** the world is drawn at 960x544 down to 640x368, whatever 30 pictures a second allow ([`CONSOLE_TESTING.md`](CONSOLE_TESTING.md)).

## The first three days, for the record

This section and its numbers describe the stages of 20 to 22 December 2026.

- **Waves H1, H2 & H3 (all 15/15 standalone renderer, shader-build, translated game-shader, and retail `.DPC`/`.tsc`/`USA1.DPC` streaming/`sceAudioOut` samples) run on physical PS Vita hardware (`PCH-2000`, 3.65 Ensō, 128 GB SD2Vita, stock 333 MHz ARM / 111 MHz SGX543MP4+ defaults, 2026-12-21) as well as in Vita3K.** Headers, documents,
  a Python shader translator and its C++ port (`tools/compare_hlsl2cg.py`: 2,960 / 2,960 requests and 1,603 / 1,603 distinct texts
  byte-identical), and the library `fuelgx_gxm` (`docs/BACKEND.md`: of the 79 methods **44 are implemented, 26 partial, 9 stubs**,
  with `GxmRenderer` inheriting directly from `RendererZBase` `0x3200` bytes and `CaptureFrame` slot 101 implemented), plus retail `.DPC` BigFile 2D, 3D, world scene-graph,
  140 km terrain/road, continental `USA1.DPC` `+0x720` `StreamIndex_Z` / `SeadHandle_Z` / `WorldRef_Z` sector streaming & cross-archive
  `SHARED.DPC` texture + `0xD971E273` environment cubemap linking, articulated vehicle/physics/camera, `DATAS/PILOT.DPC` 57-bone rider/driver skinning & 6-category retail vehicle `.DPC` streaming (`BIKE`/`QUAD`/`BUGGY`/`TRUCK`/`MUSCLE`/`SUV`), `MISSION_COURSE` & `EMD` 7 race + `190` `missChallenge.tsc` challenge rule modes + `StuntHUD` + `Rtc_Z` cutscene camera,
  and `sceAudioOut` `.wav`/`Sound_Z` 48 kHz stereo audio subsystems (`dpc_loader`, `dpc_mesh`, `world_scene`, `world_terrain`,
  `world_streaming`, `ingame_vehicle`, `pilot_vehicle_stream`, `vehicle_specs`, `ai_traffic`, `physic_collision`, `race_rtc`, `weather_daylight`, `ingame_hud_menu`, `fuel_audio`), `LIBVITA_Common` (`vita_platform`), and the decompiled Zouna `Console_Z`
  `.tsc` startup script runner (`tsc_console`). Observed in Vita3K across **15 passing samples** (Stages E1–E9): start-up, run-time Cg compile, colour
  clear, 2D primitives, textures (`backend_boot`, `backend_draw2d`, `backend_texture` 134/134), quad pool and buffer Lock / rename
  (`backend_quadpool`), render targets, viewport, draw queue and depth tests (`backend_targets`, **28/28**), 3D self-test
  (`backend_draw3d`), device shader build & memory-card cache of 1,584 programs (`backend_shaders`), real translated game programs
  (`backend_gameshader`: **82/82** probes and relative checks across 16 phases including `alpha_test`, `queued_3d`, bone-skinned +
  vertex-morphed `skinned_mesh`, 2-pass per-pixel omni spotlighting `pixel_omni`, and the `0x008562C0` / `0x00878280` scene-copy +
  separable `fx.phl` Gaussian bloom + `ph_tonemapping` slot-32 `postfx` chain, plus **3,922 / 3,922** single-colour triples drawn in
  coverage with `0` skipped, `0` GXM errors, `0` unmapped uniforms and `0` unmapped samplers), engine bitmaps / DDS / handle table / font /
  2 MiB LPDDR & CDRAM slab sub-allocator / camera-driven `SetupViewport` (`0x00843100`, `0x007816C0`, `0x007813D0`) /
  `Virtual8/16/17/35/38/77` (`backend_engine`, **43/43** probes, `0/0` stubs), real retail `.DPC` 2D materials, bitmaps & multi-page
  `Fonts_Z` glyphs (`backend_dpc`, **37/37** probes), real retail `.DPC` 3D `Mesh_Z` / `SkinPc_Z` vehicle & font meshes (`backend_dpc3d`,
  **22/22** probes + 2/2 3D view checks on `P_MOTO.DPC` and `FONTES.DPC`), the `EngineMain` -> `Console_Z` (`BSource User.tsc`) ->
  `_CoreMainLoop` interactive front-end boot spine (`fuel_boot`, **18/18** probes in synthetic and retail modes), the end-to-end Playable Menu ->
  In-Game 3D World, Multi-Biome Continental Terrain, Feathered Road/Clutter, Vehicle + `PILOT.DPC` Rider Skinning, 6-Category Vehicle `.DPC` Streaming & `SHARED.DPC` Cubemap, AI/Traffic, Collision, Sector-Streaming, Sky Dome/Weather/Post-FX, Full 7 Race + `190` Challenge Modes, `StuntHUD`, Retail `SHARED.DPC` HUD/Save & Audio loop (`fuel_ingame`, `FUELIG001`, **62/62** checks in Vita3K across `menu_3d`, `drive_start`, `drive_active` for Stage E9 (`490,642` draws, `0` GXM errors, `0/0` stubs, `0` leaked blocks; LOD1 vehicles with 2-bone-IK riders, retail `USA1` + `SHARED` ground / road / foliage textures, `AutoMesh` props, `trtext/tt01.pc` 6-tab menus); **24/24** Wave H3 checks on PS Vita hardware; Stage E8 content and metrics: retail `DATAS/SHARED.DPC` `"interface"` (`11/11` slots) distressed UI/HUD banners + live 3D Boysen Canyon outdoor menu stage + `DATAS/{VEH,BIKE,QUAD,BUGGY,TRUCK,MUSCLE,SUV}.DPC` (`72/72` retail vehicles matched in `2.65 MiB` index RAM, `10.00 MiB` 6-category showcase scene with `MaterialObj_Z` painted liveries) + `DATAS/PILOT.DPC` 57-bone articulated riders/drivers (`4` pilots, `12,222` submesh draws across `BikeRider`/`QuadRider`/`BuggyDriver`) + `DATAS/SHARED.DPC` `0xD971E273` `256x256` 6-face `DXT1` environment cubemap (`sGlobalCube`) + AI/traffic pack (`83` `VehiclesParam.tsc` physics profiles / `800` `VehiclesDef.tsc` liveries / `62` `VehiclesUnlock.tsc` rules + `3` multi-car `IAManipulator_G` AI racers with `POS 1/4` HUD standings & `4` `TrafficManipulator_G` hub roamers + `982` `PhysicWorld_Z` `CollideSEAD`/`CollisionVol_Z` colliders & 15-axis SAT OBB vehicle-vs-vehicle impulse/SFX + `FakeShadows_G` contact shadows + `FXParticlesDraw_G` 3D tire-dust & boost-flame particles) +
  `GenWorld_Z` `13`-layer Format-6 `Binary_Z` multi-biome `VertexGouraud_Z` terrain, FBM-feathered 5-column road shoulders, and `1,200` cutout roadside bushes/trees/rocks (`MODULATE2X` `0.5x` calibrated) + retained `315k`-segment `GwRoad_Z` continental road archive (`11.61 MiB`, `~8 ms` dynamic play-zone recentering across `USA1`) + `DATAS/SHARED.DPC` 1,887-material catalog + `WORLD/USA1.DPC` cross-archive sector streaming (`206` in-game `USA1` submeshes) + `270` selectable events (`19` hubs / `72` career / `190` `missChallenge.tsc` challenge races / `285` POIs from `hubinfos.tsc` & `poi.tsc`, `L1`/`R1` `±10` menu paging, all 7 race/challenge rule modes incl. `TimeTrial`, `KnockOut`, `Checkpoint` timer bonus, `Raid`, `Seek & Destroy` Doppler, `Helico` 3D chopper chase `helico_draws=2`, `Circuit`) + `StuntHUD` (`0x009AC16C`) airtime/jump `+55` Fuel bonus (`fuel=10,180`) + `28x10` Rayleigh/Mie atmospheric sky dome, `camEye`-compensated horizon fog, `24`-hour `DaylightManipulator_G` / `WeatherManager_G` Golden Hour sunset & active `0x008562C0` `RunPostFxChain` bloom/tonemapping (`2,660` post-FX passes) + `ViewportHUD` & rotated `MapHUD` radar + `'FSV1'` CRC32 `profile.sav` progression + `5/5` twin-mast racing flag & billowing smoke-flare checkpoints cleared at `98.6 km/h` with floating 3D golden `Navigator3dHUD` chevrons (`7` drawn) + `Rtc_Z` camera + `sceAudioOut` `MENU.wav` / `Sound_Z` mixing `720,384` frames; `236,615`
  draws, `0` GXM errors, `0/0` stubs, `0` leaked LPDDR/CDRAM blocks), and the compiler operator probe (`backend_uniprobe`). Host test
  suites (19 suites + `dpc_mesh_test` + `vehicle_specs_test` + `hlsl2cg_host`, **73,689** explicit checks, 0 failures): uniform layout (1,311), post-FX kernels
  (550), `Renderer_Z` `0x3200`-byte base layout & target handles (385), camera/scatter math (174), bitmap adaptor (27), retail `.DPC` 2D
  parser (4,573), retail `.DPC` 3D mesh/skinned-material/streamed-bank/surface parser (`dpc_mesh_test`), `.tsc` console runner (154 checks incl. 14-script /
  59,607-command retail `BSource User.tsc`, 15 `LevelDef`s & 83 `VehicleDef`s), `World_Z`/`Node_Z`/`Warp_Z` scene graph (1,869),
  `GenWorld_Z`/`Binary_Z` 140 km Format-6 terrain, `13`-layer biome splatting, cutout clutter & `GwRoad_Z` continental road streamer, retail catalog textures & `AutoMesh` props (11,426), `Skel_Z`/`MVehicle_G`/`CameraGame_G`/`FakeShadows_G`/`FXParticlesDraw_G` vehicle rig, physics & FX (409), headless retail `CHALGE1.DPC` + `VEH.DPC` driving loop (33), `USA1.DPC` `StreamIndex_Z` + `SHARED.DPC` cross-archive
  streaming (`world_streaming_test`, 212), `MISSION_COURSE` / `EMD` race checkpoints, 7 race & `190` `missChallenge.tsc` challenge rule modes, `Navigator3dHUD` & 45/45 0-drift `Rtc_Z` cutscene sequences
  (`race_rtc_test`, 2,116), `.wav` / `Sound_Z` 48 kHz audio mixer (`fuel_audio_test`, 206), 24-hour daylight, Rayleigh/Mie sky dome, post-FX calibration & 7-preset weather/particle subsystem (`weather_daylight_test`, 41,603), career hub catalog / `270`-event challenge list / `StuntHUD` / `SHARED.DPC` `"interface"` UI catalog / `FSV1` save / interactive menu & `MapHUD` radar, `trtext` localization & 6-tab menus (`ingame_hud_menu_test`, 182), retail `VehiclesParam.tsc` / `VehiclesDef.tsc` / `VehiclesUnlock.tsc` specs, liveries & surface-grip physics (`vehicle_specs_test`), `IAManipulator_G` multi-car AI opponents, `KnockOut`/`SeekAndDestroy`/`HelicoChase` rules & `TrafficManipulator_G` hub roamers (`ai_traffic_test`, 7,241), `PhysicWorld_Z` `CollideSEAD`/`CollisionVol_Z` (`0x007FEDD0`) & 15-axis SAT OBB collision (`physic_collision_test`, 93), and `DATAS/PILOT.DPC` 57-bone rider/driver skinning, 6-category retail vehicle `.DPC` streaming & `DATAS/SHARED.DPC` `0xD971E273` cubemap validation, LOD1 mount anchors & rider IK (`pilot_vehicle_stream_test`, 1,125). **Observed on physical PS Vita
  hardware (Waves H1, H2 & H3, 2026-12-21, `docs/CONSOLE_TESTING.md`, stock 333 MHz ARM / 111 MHz SGX543MP4+ defaults):** all **15/15** samples pass
  with 0 core dumps: `gxm_smoke`
  (5/5, 7/7 CPU display-buffer readback probes + exact RGB captures), `backend_boot` (10/10), `backend_draw3d` (`shipped` 86/86,
  `vp_half` 86/86, `zero_to_w` 83/86 — **settles GXM near-plane clip space as `[-w, w]`**), `backend_draw2d` (57/57, exact row `500`
  line placement under `SCE_GXM_POLYGON_MODE_LINE`), `backend_texture` (134/134, all 12 formats, Morton swizzle, mip chains, cube maps,
  working `sceGxmTextureSetLodBias`), `backend_quadpool` (46/46), `backend_targets` (27/27 + `F32_R` `512x2048` shadow atlas),
  `backend_uniprobe` (24/24 required, 0/11 unfixed — proving the scalar-first intrinsic bug is real Sony `SceShaccCg`),
  `backend_engine` (43/43, `CaptureFrame` readback, DDS alignment, `0/0` stubs, `0` leaked blocks), **`backend_shaders`** (`ALL CHECKS PASSED`:
  2,960/2,960 SHA-1 translation identity, 1,584/1,584 programs compiled & cached, `StartShaderCompileThread` worker safe, `14.5 MiB` peak
  newlib heap, 333 MHz median translate `182.4 ms` / compile `1,097.5 ms`, `3.31 ms` patcher registration; single-file `shadercache.pack`
  cuts SD2Vita 1,584-blob load from `167.52 s` down to **`0.54 s`** and full `BuildShaderPrograms` from `230.94 s` to **`4.31–4.63 s`**),
  **`backend_gameshader`** (**82/82** CDRAM picture checks across 16 phases + **3,922/3,922** coverage with `2/2/4 MiB` `SceGxmShaderPatcher`
  pools + SGX543MP4+ TBDR `discard` HSR benchmark showing `opaque_no_discard` is **3.1x–66.1x** faster than `discard` with
  `gAlphaTest.z == 0`, raising `postfx` from `~21.5 fps` to **`~38.5 fps`** once `fo_*.gxp` opaque variants are active), **`backend_dpc`**
  (**37/37** retail `.DPC` 2D probes at locked **60 fps**), **`backend_dpc3d`** (**22/22** + **2/2** 3D views on `P_MOTO.DPC` &
  `FONTES.DPC` at locked **60 fps**, `15.6 s` cold run via `shadercache.pack`), **`fuel_boot`** (**18/18** probes executing all `14` retail
  `.tsc` scripts / `59,608` commands on SD2Vita at locked **60 fps**), and **`fuel_ingame`** (**24/24** checks across `menu_3d`,
  `drive_start`, `drive_active` with `USA1.DPC` SD2Vita streaming & live 48 kHz hardware `sceAudioOut`, jumping from `27.5–30.4 fps` with
  `discard` GXPs to **locked `~59–60 fps` / `16.82–16.99 ms` mean** at stock `333 MHz` ARM / `111 MHz` GPU clocks with non-`discard` opaque
  `fo_*.gxp` selection on `kAlphaTestOff` draws).
  Found in Vita3K: SceShaccCg splats leading scalar arguments on `min(scalar, float3)` etc. (also confirmed on hardware),
  resolves `tex2Dproj(sampler2D, float4)` to a 1-component PCF depth-shadow comparison instead of 4-channel RGBA projective fetch, and
  emits USSE dynamic `sa[idx1]` uniform indexing on 8/11-tap `for` loops that Vita3K evaluates to zero; both translators fix all three
  (`docs/SHADERS.md` section 2).
- **The smoke test is `samples/gxm_smoke`.** It builds into a VPK and has run both in the Vita3K emulator (version in
  `docs/BUILD.md`, firmware 3.74, 2026-12-20) and **on physical PS Vita hardware** (`PCH-2000`, 3.65 Ensō, 2026-12-21,
  `docs/CONSOLE_TESTING.md`). In Vita3K all five steps pass with the owner-supplied `libshacccg.suprx` (`module_start` 0,
  "SDK 3.0.0 ... shacc r13225"): four Cg programs compile with no diagnostics (328 / 228 / 320 / 260 bytes of GXP), and
  the triangle, textured quad and off-screen-render-target quad draw visibly (checked by `tools/check_screenshot.py`);
  Vita3K does not expose GPU results to CPU readback. On physical hardware, **5/5 steps pass**, including
  `ur0:/data/libshacccg.suprx` (`3,407,920` B, `"SDK 3.0.0, graphics/release"`) compile, **7/7 real CPU display-buffer
  readback probes** (`frame 2` & `frame 60`: 0 mismatches), and 7/7 exact RGB capture checks (`(255,64,32)`,
  `(64,192,255)`, `(85,85,85)`), confirming off-screen render-target -> display-scene synchronisation on SGX543MP4+.
  Hardware findings from Wave H1 are separated from emulator-only statements in `docs/CONSOLE_TESTING.md` and `docs/BACKEND.md`.
- **Distance to a port.** The game has 33,259 functions / 4,492,230 code bytes; 2,954 functions / 210,282 bytes (4.7% of
  the bytes) have source. A native port needs the rest as source too.
- The shader survey (`tools/survey_shaders.py`) proves only that the translator has a rule for every construct in
  the 2,960 requests; it does not show that any output is valid Cg.
- Marked as **inference** or **unverified** wherever a statement is a judgement, not read from a source.

## Layout

| Path | What |
|---|---|
| `include/fuelgx/renderer.h` | Portable C++ interface from the 86 renderer virtuals (78 pure virtuals + destructor) |
| `include/fuelgx/layout.h` | Vertex register ranges per state slot, fragment-side uniforms, texture inputs |
| `include/fuelgx/formats.h` | D3D9 to GXM texture / target / depth formats, blend, depth, stencil, flags; checked against the SDK under `__vita__` |
| `tools/hlsl2cg.py` | Prototype HLSL (SM3) to Cg translator, reads the game's shaders at run time, never copies them |
| `src/hlsl2cg/` | C++ port of it (host-compared, called by the shader build), `docs/TRANSLATOR.md` |
| `tools/survey_shaders.py` | Runs the translator over the pruned request list and summarises |
| `src/`, `include/fuelgx/gxm_backend.h`, `gxm_textures.h` | Static library `fuelgx_gxm`: GXM back end, partly filled in (docs/BACKEND.md) |
| `tests/`, `tools/run_host_tests.sh` | Host tests (no Vita SDK): uniform layout, translator driver build |
| `samples/gxm_smoke/` | GXM + SceShaccCg smoke test (5 steps), uses the library's set-up code |
| `samples/backend_boot/` | Boots the back end through `fuelgx::Renderer` only, colour clear per phase (title id FBBT00001) |
| `samples/backend_draw2d/` | 2D primitives and two textured quads through `fuelgx::Renderer` (FBD200001) |
| `samples/backend_texture/` | Library texture self-test, all supported formats (FBTX00001) |
| `samples/backend_quadpool/`, `backend_targets/`, `backend_draw3d/`, `backend_shaders/` | Quad pool (FBQP00001), render targets and queue (FBTG00001), 3D self-test (FBD300001), shader build and cache (FBSH00001) |
| `samples/backend_gameshader/`, `backend_uniprobe/`, `backend_engine/` | Real translated game programs incl. alpha test, queued 3D `EngineMesh`, skin/morph, pixel omni, `0x008562C0` post-FX & 3,922/3,922 coverage (FBGS00001; needs `backend_shaders` cache), operator probe (FBD300008), engine bitmap / DDS / handle / font / slab allocator / camera `SetupViewport` path (FBEN00001) |
| `samples/backend_dpc/`, `backend_dpc3d/`, `fuel_boot/`, `fuel_ingame/` | Retail `.DPC` 2D `Bitmap_Z`/`Material_Z`/`Fonts_Z` sample (FBDP00001), retail `.DPC` 3D `Mesh_Z`/`SkinPc_Z` sample (FBDM00001), `LIBVITA_Common` + `Console_Z` `.tsc` startup boot sample (FUEL00001), and end-to-end Menu -> In-Game 3D World/Terrain/Road/Vehicle/Pilot/Race/Challenge/Audio loop (FUELIG001); retail files staged to `ux0:/data/fuel/` via `tools/stage_game_data.py --e8` or `--e4b` (APFS copy-on-write cloning for Vita3K, or `--vita <host>` over FTP for PS Vita hardware; `tools/pack_shadercache.py` packs `shadercache.pack`) |
| `third_party/` | Nothing vendored; records why |
| `docs/` | Documents below |

The game's shaders (`~/projects/fuel-game/shaders`) are read only and must never be reproduced in this repo.

## Build

```sh
cd openfuel        # your clone
cmake -S . -B build -G Ninja -DCMAKE_TOOLCHAIN_FILE=$HOME/projects/vitasdk/share/vita.toolchain.cmake
cmake --build build                      # build/samples/<name>/<name>.vpk
tools/run_host_tests.sh                  # host tests, no Vita SDK
python3 tools/compare_hlsl2cg.py         # C++ against Python translator, outputs under ~/projects/vita3k/runs/
python3 tools/survey_shaders.py -j 8     # translator survey, output outside the repos
# headers together, Vita and host:
~/projects/vitasdk/bin/arm-vita-eabi-g++ -std=c++17 -fsyntax-only -I include all.cpp   # all.cpp includes the three headers
c++ -std=c++17 -fsyntax-only -I include all.cpp
```

Running the smoke test needs `libshacccg.suprx` from your own console; see `docs/BUILD.md`. In Vita3K:
`tools/run_vita3k.sh` (window-only capture; never a full-screen one; takes the screenshot after step 5 starts and
checks 7 pixels of it). The compiled GXP blobs are written to `ux0:data/` (host: `<Vita3K data>/fs/ux0/data/`), not to git.

## Documents

| File | Content |
|---|---|
| `docs/PROGRESS.md` | Timeline since 2026-12-20, what the console measured, open points |
| `docs/INTERFACE.md` | Table of the 91 virtuals (86 kept in scope, 5 thunks), what the engine expects, open questions |
| `docs/SHADERS.md` | Translation rules, survey numbers, run-time flow, cache, compile cost, risks, the device build (11) and drawing with the translated programs: name table, vertex declarations, program selection, coverage (12) |
| `docs/STATE_MAPPING.md` | Uniform blocks, texture units, formats, blend / depth / stencil, limits that do not fit, coordinates |
| `docs/RENDER_GRAPH.md` | Render targets, the frame as GXM scenes (non-HDR, HDR), persistent state, memory budget, reductions |
| `docs/BACKEND.md` | Back end: file map, table of the 79 virtuals with status, subsystem notes (queued drawing, game shader draw, operator probe), unconfirmed conventions, known issues, open questions, what to fill in next |
| `docs/CONVENTIONS_CHECK.md` | Read-only check of the implemented conventions against the original's decompiled source (63 rows, with a status column for what was applied) |
| `docs/TRANSLATOR.md` | C++ port of the shader translator: API, Python-to-C++ mapping, test procedure, fragile spots of the Python |
| `docs/CONSOLE_TESTING.md` | Testing on the console: rules, how to measure, results |
| `docs/GROUND.md`, `LIGHTING.md`, `VEGETATION.md`, `WORLD_OBJECTS.md`, `PROPS.md` | The world as in the original: ground, light and water, plants, objects, props |
| `docs/VEHICLE_DYNAMICS.md`, `VEHICLE_EFFECTS.md`, `VEHICLE_AUDIO.md`, `RETAIL_CAMERA.md` | Driving, vehicle effects, engine sound, camera |
| `docs/MENUS.md`, `GAME_AUDIO.md`, `PROCEDURAL_MUSIC.md`, `RACE_MUSIC.md`, `USER_MUSIC.md` | Menus, other sound, the procedural music for free ride and races, the player's own music |
| `docs/POST_LAUNCH_IDEAS.md` | Ideas for after version 1.0 |
| `docs/TRACE_TOOL.md` | Reading Direct3D traces of the PC version |
| `docs/BUILD.md` | Building and running the smoke test, what each step would show, unsure points |
| `third_party/README.md` | Why vitaShaRK is not vendored (SceShaccCg is called directly) |

## Decisions made

Settled on 2026-12-20. Nothing below has been run; these are choices, not results.

1. **Compiler route** (2026-12-20): SceShaccCg is called directly through the SDK stub, same call sequence as vitaShaRK's
   `shark_init_simple`; vitaShaRK is not vendored. `libshacccg.suprx` in `ur0:/data/` is needed to make programs; a
   release ships them ready-made, so a player with those packs needs no compiler (tried in the emulator only;
   `SHADERS.md` 11.11, 2026-12-25). Reason: it needs no `shacccg_ext.h`, which the SDK
   snapshot lacks. Revisit only if a run shows the compiler needs vitaShaRK's extension library. The principle
   (run-time compile, no offline compiler) is unchanged. `third_party/README.md`, `SHADERS.md`.
2. **Deferred / G-buffer path** (2026-12-20): dropped for now. Reason: GXM has one colour surface per scene and
   nothing shows the game reaches the path. The translator keeps flagging the 652 requests so the path can come back
   if a run shows it is reached. `SHADERS.md` 2, `RENDER_GRAPH.md` 6.1, `STATE_MAPPING.md` 9.
3. **Where translation runs** (2026-12-20): on the console, from the user's own game files; nothing derived from the
   retail shaders is distributed. The Python translator stays the reference until its output has been accepted by the
   real compiler, then it is ported to C++. Compiled programs are cached on the memory card and compiled in a first-boot
   pass, not on demand mid-game. Reason: no distributed derivative of retail shaders, and no compile hitches in play.
   `SHADERS.md` 6, 7.
4. **Quality set for the first build** (2026-12-20): non-HDR, native 960 x 544, shadow atlas 512 x 2048, no MSAA.
   Reason: memory budget and scene count on a tile renderer. `RENDER_GRAPH.md` 4, 5.
5. **First tests in the Vita3K emulator** (2026-12-20), so runs can be scripted; a console run comes later. An emulator
   run cannot show: speed, memory budget, tile-renderer costs, or how strict GXM is on hardware. Its results settle
   only "does it run and draw", not the console questions listed below.

## Decisions still to make

1. **Channel order of 8-bit targets** other than the display buffers (ARGB as in `formats.h`, or ABGR for all).
   `RENDER_GRAPH.md` 6.15, `STATE_MAPPING.md` 4.
2. **Relation to `Renderer_Z`.** Subclass or replacement; how the 24 non-overridden slots reach the back end.
   `INTERFACE.md` open question 7.
3. **Retail shader-cache listing.** If there is one from a play session, it gives the eager shader set.
   `SHADERS.md` 7 (lever 3).
4. **Test inputs.** Supply `libshacccg.suprx` (and a Vita3K install) for the smoke test. `BUILD.md`.

## Things only a console run can answer

Updated 2026-12-21 after **Waves H1, H2 & H3** (`docs/CONSOLE_TESTING.md`): all 10 hardware questions below were settled on the
`PCH-2000` (3.65 Ensō, 128 GB SD2Vita, stock 333 MHz ARM / 111 MHz SGX543MP4+ defaults).

1. **Answered on hardware (`gxm_smoke`):** `ur0:/data/libshacccg.suprx` (`3,407,920` B, `"SDK 3.0.0, graphics/release"`) loads and
   `sceShaccCgCompileProgram` compiles the smoke Cg programs (5/5 pass).
2. **Answered on hardware (`backend_uniprobe`, `backend_shaders`, `backend_gameshader`):** `backend_uniprobe` (24/24 required, 0/11
   unfixed) proves the scalar-first intrinsic bug is in Sony's `SceShaccCg` (`SDK 3.0.0`), and all **2,960** requests / **1,584** distinct
   single-output + input-`COLOR1` retail shaders (`499` VS, `1,085` PS; `19` distinct two-output skipped) translate and compile with `0`
   failures (`335/335` exact GXP byte-size match vs `cg_batch`), verifying `ATTRn`, `TEXUNITn`, `WPOS`, `half`, struct uniforms, and `discard`.
3. **Answered on hardware (`backend_shaders`, `backend_dpc3d`, `fuel_ingame`):** At stock 333 MHz ARM defaults, `hlsl2cg` translates in median **`182.4 ms`** (`max 364.9 ms`,
   `528.7 s` sum across 2,960 requests) and `SceShaccCg -O2` compiles in median **`1,097.5 ms`** (`VS 2,003.7 ms`, `PS 873.6 ms`, `2,409.6 s`
   sum across 1,584 programs) with **`14,844 KiB` (`~14.5 MiB`)** peak newlib heap; `StartShaderCompileThread(0)` + main-thread patcher
   registration (`3.31 ms`) is safe (`800/800` fragment variants, `0` core dumps). Packing the `1,584` `FXGP` blobs into a single `4.08 MiB`
   `shadercache.pack` archive (`FXPK` v1) cut SD2Vita exFAT cache-blob I/O from **`167.52 s` -> `0.54 s` (`311x` faster)** and total cold
   `BuildShaderPrograms` from **`230.94 s` -> `4.31–4.63 s` (`50x` faster)** with `0` compiler loads; Vita3K pre-baked `*_a7327598.gxp` blobs
   share the identical `compilerTag` and require `0` on-console compiles.
4. **Answered on hardware (`backend_draw3d`, `backend_draw2d`, `backend_gameshader`):** GXM near-plane clip space is **`[-w, w]`** (`shipped`
   86/86, `vp_half` 86/86, `zero_to_w` 83/86); pixel centre & `+0.5` line placement lands `y = 500` on exact row `500`
   (`SCE_GXM_POLYGON_MODE_LINE`); `WPOS` (`wpos=0.5`) and render-target `v` direction (`queued_3d` & `postfx` `T03 -> T04/T05 -> T11 -> T01`)
   match D3D9 across **82/82** CDRAM checks (`0` findings, symmetric green `(26,252,26)`).
5. **Answered on hardware (`gxm_smoke`, `backend_targets`):** Off-screen render-target -> display-scene synchronisation works on SGX543MP4+
   (7/7 CPU display-buffer readbacks in `gxm_smoke`; 27/27 + `F32_R` shadow atlas in `backend_targets`).
6. **Partly answered on hardware (`backend_targets`):** `F32_R` `512x2048` shadow atlas works; driver memory measured at `966,656` B for
   `960x544` and `409,600` B for `480x272`. **Open (if HDR/MSAA ever enabled):** speed and blending of `F16x4` targets, multisampled depth size.
7. **Answered on hardware (`backend_gameshader`):** Default uniform buffer upload, `float3` / `OmniLight` struct uniform layout (`pixel_omni`
   `gOmni0/1`), `c[253]` skinning/morph indexing (`skinned_mesh`), and unused uniforms work across 82/82 picture checks and 3,922/3,922
   coverage draws (`0` unmapped uniforms). Narrowing `c[253]` remains an optional Wave H3 bandwidth optimisation.
8. **Answered on hardware (`backend_texture` 134/134, `backend_gameshader` 30/30 samplers):** all 12 formats, Morton swizzle, NPOT linear,
   mip chains, cube maps, `REPEAT`/`MIRROR` swizzled POT rule, borderless `*_BORDER -> CLAMP`, `sceGxmTextureSetLodBias`, and `TEXUNIT`
   manifest sampler binding (`30/30` mapped, `0` unbound) verified on SGX543MP4+. (Anisotropy table remains unimplemented.)
9. **Answered on hardware (`backend_gameshader` Step 5 TBDR `discard` profile & `fuel_ingame` opaque `fo_*.gxp` bring-up):** `opaque_no_discard` (`352` B GXP)
   runs `1..32` full-screen `960x544` layers in **`3.22 -> 3.97 ms` (`4.21 GPix/s`)** in both FTB and BTF order via ISP deferred HSR, whereas
   compiling `discard` into the GXP (`596` B) forces ISP punch-through feedback even when `gAlphaTest.z == 0` (**`10.00 ms` `L1` = `3.10x`
   slower; `30.32 ms` `L32` FTB = `7.6x`; `262.05 ms` `L32` BTF = `66.1x`**). Implementing `shaders::GetOpaquePixelProgram` (`fo_*.gxp` non-`discard`
   opaque variants selected automatically by `gameshader::Draw` when `flag::kAlphaTestOff` is set) raised stock-clock `fuel_ingame` from
   **`27.5–30.4 fps` (`32.82–36.94 ms` mean, `50.09 ms` drops)** to **locked `~59–60 fps` (`16.82–16.99 ms` mean)** and `backend_gameshader`
   `postfx` from **`~21.5 fps` (`45.4–47.7 ms`)** to **`~38.5 fps` (`26.0–26.3 ms`)**.
10. **Answered on hardware (`backend_shaders`, `backend_gameshader`, `backend_dpc`, `backend_dpc3d`, `fuel_boot`, `fuel_ingame`):** All 1,584 translated retail shaders fit SGX543MP4+ instruction,
    register, and varying limits, and all **3,922 / 3,922** `(vs, ps, decl)` triples (`479` VS + `3,794` PS) patch and draw with `0` errors
    after raising `SceGxmShaderPatcher` pools in `src/gxm_shader.cpp` from `512 KiB` (`0x805B0023`/`0x805B0024` USSE exhaustion on hardware)
    to **`2 MiB` buffer / `2 MiB` Vertex USSE / `4 MiB` Fragment USSE**. Wave H3 verified retail `.DPC` 2D/3D assets, `14`-script / `59,608`-command
    `.tsc` boot, `USA1.DPC` + `SHARED.DPC` SD2Vita streaming (`26` mesh/bitmap loads), and 48 kHz hardware `sceAudioOut` (`port=1`, `498k–820k`
    stereo frames) on physical hardware within `85.3 / 110.6 MiB` newlib heap, `22.5 MiB` LPDDR, and `22.5 MiB` CDRAM (`0` leaks).
