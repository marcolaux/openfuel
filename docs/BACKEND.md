# GXM back end (`src/`, library `fuelgx_gxm`)

Status 2026-12-22. **Waves H1, H2 & H3 (all 15/15 standalone renderer, shader-build, translated game-shader, and retail `.DPC`/`.tsc`/`USA1.DPC` streaming/`sceAudioOut` samples)** are **observed on
physical PS Vita hardware** (`PCH-2000`, 3.65 Ensō, 128 GB SD2Vita, `docs/CONSOLE_TESTING.md`, stock 333 MHz ARM / 111 MHz SGX543MP4+ defaults) and **Stages E1–E9 + Stages R1 & R2** are **observed in Vita3K** (v0.2.1 build 4709, firmware 3.74, Vulkan, macOS arm64; `fuel_ingame` **82 of 82** automated checks, **21 host test suites / `77,003` explicit checks**). The words used in this document:

- **observed on PS Vita hardware**: seen in a Wave H1 / H2 / H3 run on `PCH-2000` (log via PrincessLog TCP `:9999` / `log.txt` and exact CDRAM capture);
- **observed in Vita3K**: seen in a run of a sample (log line or window screenshot checked by a script);
- **built only**: compiled and linked into the library, never executed;
- **never run**: no sample or test calls it, not even in the emulator (host-only tests are named as such).

What is observed in Vita3K: start-up of GXM, run-time compile of the built-in Cg programs, a colour clear, the 2D primitives
(untextured and textured, `backend_draw2d`), the texture path (`backend_texture`, `backend_draw2d`), the quad pool, record
draws and buffer Lock / rename (`backend_quadpool`), render targets, scenes, viewport / scissor, the draw queue and depth tests
(`backend_targets`), the first 3D mesh draw with matrices, light, material, alpha test, stencil and the clip conventions
(`backend_draw3d`, a self-test that owns its device), the shader build on the device: translation, compile, memory-card cache
and registration of 1,584 programs (`backend_shaders`), 2D and quad-pool draws queued as in the original with the dynamic batch and a
deferred `Clear` (`backend_draw2d`, `backend_quadpool`, `backend_targets`), and draws with the real translated game programs
(`backend_gameshader`, **82 of 82** required probes and relative checks across 16 phases: a lit textured sphere and a 2D quad, material / light / fog per channel, pixel-shader alpha test, a 100%
queued mixed 3D + off-screen + 2D frame via `EngineMesh` and `gameshader::DrawQueuedItem`, bone-skinned + vertex-morphed 3D spheres `skinned_mesh`, 2-pass per-pixel omni spotlighting `pixel_omni`, the `0x008562C0` / `0x00878280` post-processing & scene-copy graph `postfx` with separable `fx.phl` Gaussian bloom + `ph_tonemapping` slot-32 tint, and a coverage pass drawing **3,922 of 3,922** single-colour program triples with `0` skipped and `0` GXM errors), the engine-bitmap, handle-table, default-material/bitmap, font, light-cookie, `SetObjectMatrixEx`, 2 MiB LPDDR/CDRAM slab sub-allocator, camera-driven `SetupViewport` (`0x00843100` / `0x007816C0` / `0x007813D0`) and `Virtual8/16/17/35/38/77` path
(`backend_engine`, **43 of 43** probes, 11 steps, `0/0` stubs), retail `.DPC` BigFile 2D `Bitmap_Z` / `Material_Z` / `MaterialAnim_Z` / `MaterialObj_Z` / multi-page `Fonts_Z` rendering (`backend_dpc`, **37 of 37** probes), retail `.DPC` 3D `Mesh_Z` / `SkinPc_Z` / `SurfacePc_Z` rendering (`backend_dpc3d`, **22 of 22** probes + 2/2 3D view checks on retail `P_MOTO.DPC` and `FONTES.DPC`), the `LIBVITA_Common` + decompiled `Console_Z` `.tsc` startup script runner & boot loop (`fuel_boot`, **18 of 18** probes in both synthetic and retail `ux0:/data/fuel/` modes), the end-to-end Playable Menu -> In-Game 3D World, 140 km Multi-Biome Continental Terrain/Road/Clutter Streamer, Articulated Vehicle + `PILOT.DPC` Rider/Driver Skinning, 6-Category Vehicle `.DPC` Streaming & `SHARED.DPC` Cubemap Reflections, Retail Vehicle Specs, Multi-Car AI/Traffic, OBB Collision, `USA1.DPC`/`SHARED.DPC` Cross-Archive Sector-Streaming, Rayleigh/Mie Sky Dome, Dynamic Weather/Daylight, `0x008562C0` Post-FX, Career/Save, Full 7 Race + `190` `missChallenge.tsc` Challenge Modes, `StuntHUD`, Retail `SHARED.DPC` `ViewportHUD`/`MapHUD`, `Navigator3dHUD` & `sceAudioOut` Audio loop (`fuel_ingame`, `FUELIG001`, **62 of 62** checks in Vita3K for Stage E9 (`490,642` draws, `0` GXM errors, `0/0` stubs, `0` leaked blocks); **24 of 24** checks on physical PS Vita hardware in Wave H3; Stage E8 metrics: `236,615` draws, `0` GXM errors, `0/0` stubs, `cp=5/5` twin-mast flag & billowing smoke-flare gates cleared at `98.6 km/h` (`POS 1/4`) with `7` floating 3D golden `Navigator3dHUD` chevrons, `4` articulated 57-bone `DATAS/PILOT.DPC` riders/drivers (`12,222` submesh draws across `BikeRider`, `QuadRider`, `BuggyDriver`), `6` retail vehicle category `.DPC`s (`BIKE`/`QUAD`/`BUGGY`/`TRUCK`/`MUSCLE`/`SUV`, `72/72` vehicles matched in `2.65 MiB` index RAM, `10.00 MiB` 6-category showcase scene with `MaterialObj_Z` painted liveries), `DATAS/SHARED.DPC` `0xD971E273` `256x256` 6-face `DXT1` environment cubemap bound on `sGlobalCube`, `270` selectable events across `19` hubs incl. all `190` `missChallenge.tsc` challenges & 7 rule modes (`TimeTrial`, `KnockOut`, `Checkpoint` timer bonus, `Raid`, `Seek & Destroy` Doppler, `Helico` 3D chopper chase `helico_draws=2`, `Circuit`), `StuntHUD` jump hang-time & `+55` Fuel bonus (`fuel=10,180`), `11/11` `DATAS/SHARED.DPC` `"interface"` distressed UI/HUD textures, `13` Format-6 `Binary_Z` biome grids + FBM-feathered 5-column roads + `1,200` cutout roadside bushes/trees/rocks, `206` cross-archive backfilled `USA1` submeshes, `28x10` sky dome + `camEye`-compensated horizon fog + `2,660` `0x008562C0` bloom/tonemap post-FX passes, `4` `FakeShadows_G` contact shadows + `128` `FXParticlesDraw_G` 3D tire-dust/boost particles, `83` `VehiclePP` physics profiles / `800` liveries / `62` unlock rules, `3` multi-car `IAManipulator_G` AI opponents + `4` `TrafficManipulator_G` hub roamers, `982` `PhysicWorld_Z` `CollideSEAD`/`CollisionVol_Z` colliders & OBB vehicle collisions + `Sound_Z` impact SFX, `3` live `USA1` terrain/road recenters, `31` storm particles, `'FSV1'` `profile.sav` saved & verified, `720,384` stereo frames mixed, `108.0 / 145.6 MiB` newlib heap, `0` leaked blocks), plus the operator probe `backend_uniprobe`. Host tests (19 test executables + `dpc_mesh_test` + `vehicle_specs_test` + `compare_hlsl2cg.py`, **67,962+** explicit checks, `0` failures): uniform layout (1,311 checks), post-FX kernels (550), `Renderer_Z` `0x3200`-byte base class (385), camera/scatter math (174), bitmap adaptor (27), retail `.DPC` BigFile/2D parser (4,573), retail `.DPC` 3D mesh/skinned-material/streamed-bank/surface parser (`dpc_mesh_test`), `.tsc` console interpreter (154 checks incl. 14-script / 59,607-command retail `BSource User.tsc` trace), `World_Z`/`Node_Z`/`Warp_Z` scene graph (1,869), `GenWorld_Z`/`Binary_Z` 140 km terrain, `13`-layer biome splatting, cutout clutter & `GwRoad_Z` continental road streamer (6,925), `Skel_Z`/`MVehicle_G`/`CameraGame_G`/`FakeShadows_G`/`FXParticlesDraw_G` vehicle rig, physics & FX (409), headless retail driving loop (33), `USA1.DPC` `StreamIndex_Z` + `SHARED.DPC` cross-archive streaming (212), `MISSION_COURSE`/`EMD` race checkpoints, 7 race & `190` `missChallenge.tsc` challenge rule modes, `Navigator3dHUD` & 45/45 0-drift `Rtc_Z` cutscenes (2,098), `.wav`/`Sound_Z` 48 kHz audio mixer (206), 24-hour daylight, Rayleigh/Mie sky dome, post-FX calibration & 7-preset weather/particle subsystem (41,603), career hub catalog / `270`-event challenge list / `StuntHUD` (`0x009AC16C`) / `SHARED.DPC` `"interface"` UI catalog / `FSV1` save / interactive menu & `MapHUD` radar (99), retail `VehiclesParam.tsc` / `VehiclesDef.tsc` / `VehiclesUnlock.tsc` specs, liveries & surface-grip physics (`vehicle_specs_test`), `IAManipulator_G` multi-car AI racers, `KnockOut`/`SeekAndDestroy`/`HelicoChase` rules & `TrafficManipulator_G` hub roamers (7,241), `PhysicWorld_Z` `CollideSEAD`/`CollisionVol_Z` (`0x007FEDD0`) & 15-axis SAT OBB collision (93), `DATAS/PILOT.DPC` 57-bone rider/driver skinning, 6-category retail vehicle `.DPC` streaming & `DATAS/SHARED.DPC` `0xD971E273` cubemap validation (179), and the C++ translator against the Python one (2,960 / 2,960 requests, 1,603 / 1,603 distinct texts identical). Never run: `OptimizeVertices`, `OptimizeFaces`, `Virtual113`, `Virtual114`, and the 9 remaining stubs in the table (`ReleaseOverlappingStateBlocks` is now observed in Vita3K across Stage R2's overlapping vertex slots `10, 19, 21, 28, 29`).
The conventions in `docs/CONVENTIONS_CHECK.md` were checked against the original's source and the fixes applied (status column per
row there), and disassembly of `0x00875DB0` (`PShaderDecl_Z::ShaderDecl_Z_vftable_2`) closed all 19 unmapped samplers and 15
unmapped uniforms (`unmapped = 0`). Still open after that: linking real engine objects to `gxm_engine.h` (the hooks themselves are
now verified in `backend_engine`), and the console checks (`docs/CONSOLE_TESTING.md`).

## What exists

- Library target `fuelgx_gxm` (top-level `CMakeLists.txt`), `-Wall -Wextra`, no warnings in `src/`.
- `fuelgx::GxmRenderer` (declared in `src/gxm_internal.h`) implements the 79 methods of `fuelgx::Renderer`
  (78 pure virtuals plus the destructor; the "86" of `INTERFACE.md` includes 7 rows that were dropped from the
  interface). Each virtual is defined in the file of the subsystem that owns it. Factory: `fuelgx::CreateGxmRenderer()` and
  `fuelgx::LogStubSummary()` in `include/fuelgx/gxm_backend.h`.
- The same header exports C-callable support functions (`fuelgx_gpu_alloc`, `fuelgx_cg_init`, `fuelgx_cg_compile`,
  `fuelgx_device_init`, `fuelgx_patcher_create`, `fuelgx_display_callback`, ...), the code moved out of `samples/gxm_smoke`.
- `include/fuelgx/gxm_textures.h` (public, non-virtual): `CreateTextureSlot`, `IsTextureSlotValid`, `FlushReleasedTextures`,
  `gxm::SamplerState`, `gxm::Draw2DSetTexture`, and under `FUELGX_SELFTEST` the texture self-test entry. These exist because the
  interface has no texture-creation virtual and none that selects a 2D texture (see "Open questions for the owner").
- `FUELGX_STUB()` (`src/gxm_internal.h`): every unimplemented body, and the unimplemented part of a partial one, uses it. The
  first call of each function logs `STUB first call: <name>`; `LogStubSummary()` prints name and count of every stub entered
  (only those called, not all of them).
- Frame model: no `BeginFrame` virtual exists. The 2D draws, the quad-pool commits, the dynamic batch and 3D `EngineMesh` draws are queued as in the original
  (library records carry magic `0x44455551` at +0xC; 3D `EngineMesh` records of 0x38 bytes have 0 at +0xC); `Clear` with no scene open is kept and replayed, in call
  order, at the start of the back buffer scene. `RenderAndPresent` closes the open batch segment (`Virtual106`), runs the draw queue
  (`RunQueues`: one scene per target in graph order, off-screen first, back buffer last; library records are drawn by the library,
  other items by the registered callback `SetQueueCallbacks` if set, else automatically by `gameshader::DrawQueuedItem`), opens the back buffer scene if nothing did, replays the pending
  clears, ends the scene and queues the buffer. The frame reset (`Virtual5` / `Virtual11`) must be called once per frame by the owner.
  Entries that draw at once (`gameshader::Draw`, `DrawRectDepth`, the draw3d self-test, `Clear` inside an open scene) need a scene that
  the caller opened (`BeginTargetScene(back buffer)`) and are not queue items; a caller that mixes them with queued off-screen items
  gets the log line `RunQueues: ending the open scene`, which `tools/run_vita3k.sh` treats as a failure for `backend_targets`,
  `backend_gameshader` and `backend_draw3d`.
- Shader build: the shader library (`shaders::` in `include/fuelgx/shader_build.h`) is driven by `BuildShaderPrograms` /
  `StartShaderCompileThread`; the compiler module is loaded lazily at the first compile (`fuelgx_cg_init` only checks that
  `libshacccg.suprx` exists). Details in `docs/SHADERS.md` section 11.
- Clip space: one function pair in `gxm_uniforms.cpp` ties the conventions together: `SetClipFixup` (default: no y flip, `z' = 2z - w`),
  `ClipZForDepth(d)` (clip z that writes D3D depth `d`) and `ViewportDepthTransform(minZ, maxZ)` (z offset / scale for an explicit
  `sceGxmSetViewport`: 0.5 / 0.5 for 0..1 under the default fix-up, `minZ` / `maxZ - minZ` without it).
- CMake option `FUELGX_SELFTEST` (default ON) builds `src/gxm_texture_selftest.cpp` into the library and the sample
  `backend_texture`. The self-test owns its own device and must not run next to a `GxmRenderer`. Turn it off for a build that
  is not a test.

## File map

| File | Owns |
|---|---|
| `include/fuelgx/gxm_backend.h` | Public header: C support API, factory, stub summary |
| `include/fuelgx/gxm_textures.h` | Public header: texture slot creation, `SamplerState`, `Draw2DSetTexture`, self-test entry |
| `include/fuelgx/gxm_buffers.h` | Public header: Lock / Unlock / rename of vertex and index buffers, `EnsureVertexBufferD3dColorSwapped` |
| `include/fuelgx/gxm_targets.h` | Public header: `CreateTarget`, `BeginTargetScene` / `EndTargetScene`, `SetViewportRecord`, sub-viewport `TargetDescriptor` (`vpX/vpY/vpW/vpH`), `EngineMesh` (0x38 bytes), queue callbacks and caps, `DrawRectDepth`, the `TargetBitmap` of the getters |
| `include/fuelgx/shader_build.h` | Public header: the `shaders::` library (config, requests, programs, `GetFragmentProgramEx` for `F32_R`/`F16x4`/`UCHAR4` output formats, `GetOpaquePixelProgram`, technique table, stats) |
| `include/fuelgx/gxm_draw3d_selftest.h` | Self-test entry of the 3D path (`FUELGX_SELFTEST`) |
| `include/fuelgx/gxm_uniform_probe_selftest.h` | Entry of the operator probe (`FUELGX_SELFTEST`, `backend_uniprobe`) |
| `include/fuelgx/gxm_gameshader.h` | Public header: the 32 vertex declarations, D3D type to GXM mapping, `SwapD3dColorElements`, technique selection (`SelectTechnique`), `SetShadowMapEnabled` (`s3C5E0`), name table accessors, `gameshader::Draw`, `gameshader::DrawQueuedItem`, `Release` |
| `include/fuelgx/gxm_postfx.h`, `src/gxm_postfx.{h,cpp}` | Public & private post-FX API (`0x008562C0` / `0x00878280`): `SetSampleOffsetWeight` + kernel helpers, GPU scene-copy blits (`CopyTarget`, `CopyTargetRect`, `BlitSlotRect`), `RunFxPass`, `RunPostFxChain`, `0x0E` stencil transitions |
| `src/camera_scatter.{h,cpp}` | Portable camera projection (`0x00843100`), frustum rays & atmospheric `ScatterConstant_Z` (`0x007816C0`, `0x00781000`, `0x007813D0`), `ViewportRecordFromEngine` |
| `include/fuelgx/dpc_loader.h`, `src/dpc_loader.cpp` | Retail `.DPC` BigFile parser, `UnpackDecodeRS`, `NameZGetID`, `(entry << 8) \| tag` `ResourceRegistry`, `Bitmap_Z` / `Material_Z` / `MaterialAnim_Z` / `MaterialObj_Z` / `Fonts_Z` loaders |
| `include/fuelgx/dpc_mesh.h`, `src/dpc_mesh.cpp` | Retail `.09` & `.07` 3D `.DPC` loader (incl. `+0x720` sector-streamed resource bank): `Mesh_Z` / `MeshPc_Z`, `Skin_Z` / `SkinPc_Z`, `Skel_Z`, `Lod_Z`, bicubic Bezier `SurfacePc_Z` tessellation, `UploadSceneToGxm` |
| `include/fuelgx/renderer_z_base.h`, `src/renderer_z_base.cpp` | Portable `0x3200`-byte `Renderer_Z` base-class layout (`RendererZBase : public Renderer`, `GxmRenderer final : public RendererZBase`, `6 x 0x22C` `Viewport_Z` records + ~35 decompiled base methods, `BaseMarkHandles` `0x00650F80`, `BuildDebugFontGlyphTable` `0x00851ED0`) |
| `include/fuelgx/world_scene.h`, `src/world_scene.cpp` | `ClassManager_Z` 178-class CRC registry, block-streamed `World_Z` (`0x007AB360`) / `Node_Z` (`0x00771D20`) / `Warp_Z` (`0x00805100`) / `MaterialAnim_Z` (`0x00800570`) / `Light_Z` / `HFog_Z` / `Omni_Z` / `Camera_Z` / `RotShape_Z` loader, GXM skybox & world-prop draw submitter |
| `include/fuelgx/world_terrain.h`, `src/world_terrain.cpp` | `GenWorld_Z` (`0x0077C690`) + `Binary_Z` (`0x007C1DA0` Format-6 `4668x4668` 140 km continental heightfield) + `GwRoad_Z` (`0x007C41B0` 335k+ packed road polylines) & `Spline_Z` loader, `SampleTerrainHeight` / `SampleRoadCenterline`, chunked `VertexND_Z` 3D terrain & road ribbon synthesis, `4 m` Ring 0, retail `USA1` + `SHARED` ground / road / foliage bitmaps |
| `include/fuelgx/retail_vegetation.h`, `src/retail_vegetation.cpp`, `src/retail_vegetation_gxm.cpp` | Trees, bushes and grass generated like FUEL.exe does and drawn with `ground_rotshape`, see [VEGETATION.md](VEGETATION.md) |
| `include/fuelgx/retail_automesh.h`, `src/retail_automesh.cpp`, `include/fuelgx/retail_props.h`, `src/retail_props.cpp` | Rocks, wrecks, houses and barrels strewn by the rules of the original, see [PROPS.md](PROPS.md) |
| `include/fuelgx/world_streaming.h`, `src/world_streaming.cpp` | `+0x720` `StreamIndex_Z` (`0x006DCBF0` / `0x007D8CA0`) O(1) 2048-byte sector direct-seek reader, `< 1 MiB` cross-archive `SharedArchiveCatalog` (`DATAS/SHARED.DPC`), `World_Z` `DisplaySEAD`/`CollideSEAD` + `WorldRef_Z` `OpenBF` parser, and LRU-budgeted `Usa1SectorStreamer` |
| `include/fuelgx/ingame_vehicle.h`, `src/ingame_vehicle.cpp` | `Skel_Z` (`0x007B4830`) + `SkinPc_Z` (`0x0084253C` / `0x00845620`) articulated slot-19 bone-palette skinning, `VehicleCatalog` (`VEH.DPC` & `P_MOTO.DPC`), `MVehicle_G` off-road driving physics, the player camera (`src/retail_camera.cpp`, `docs/RETAIL_CAMERA.md`) -> `SetupViewport`, slot-13 `liveryTint` modulation, unified `CombinedChaseCameraHandleResolver` |
| `include/fuelgx/pilot_vehicle_stream.h`, `src/pilot_vehicle_stream.cpp` | `DATAS/PILOT.DPC` (`IT_Pilot` `0x009C4854` / `IT_DynPilotMove_G` `0x009B00CC`) 57-bone `PilotSkel` & 17-binding modular rider/driver skinning (`BikeRider`/`QuadRider`/`BuggyDriver`), 6-category retail vehicle `.DPC` streaming (`BIKE`/`QUAD`/`BUGGY`/`TRUCK`/`MUSCLE`/`SUV`, `UserDefine_Z` `V:WHEEL`/`V:LINK*` assembly & `MaterialObj_Z` painted liveries), LOD1 assembly with mesh-sampled mount anchors (`PilotVehicleMountAnchors`) and 2-bone rider IK, `BONUS1` / `TRAFFIC_TM` indexing, and `DATAS/SHARED.DPC` `0xD971E273` environment cubemap loader |
| `include/fuelgx/vehicle_specs.h`, `src/vehicle_specs.cpp` | Retail `Param/VehiclesParam.tsc` (`83` `VehiclePP` blocks), `GameTsc/Story/VehiclesDef.tsc` (`83` defs, `800` `AddVehicleColor` liveries), and `VehiclesUnlock.tsc` (`62` `UnlockNeed` rules) loader, `.DPC` catalog matcher, `IsVehicleUnlocked`, and `StepVehiclePhysicsWithSpec`, which feeds the retail step |
| `include/fuelgx/retail_vehicle_dynamics.h`, `src/retail_vehicle_dynamics.cpp` | The vehicle step of the PC game, ported: rigid body, tyres, drivetrain, assists, hull contacts. See `docs/VEHICLE_DYNAMICS.md` |
| `include/fuelgx/retail_ai_driver.h`, `src/retail_ai_driver.cpp`, `src/retail_race_route.cpp` | The computer drivers of the PC game and their way through a race, ported. See `docs/VEHICLE_DYNAMICS.md` |
| `include/fuelgx/ai_traffic.h`, `src/ai_traffic.cpp` | `IAManipulator_G` (`0x009AEC74`) / `IAPathBlockManager` (`0x009C4FB4`) multi-car AI opponents (`EMD_SetNbIA`, `EMD_SetAIElasticParam`, `EMD_ForceStartPosition`, `AddMissionIASpeed`, `StepChallengeAiRules` for `KnockOut`/`SeekAndDestroy`/`HelicoChase`, live `POS 1/N` `RaceStandings`) & `TrafficManipulator_G` (`0x009C37BC`, `AddHubTrafficVehicle`) free-ride hub traffic + `EnqueueAiAndTrafficDraws` |
| `include/fuelgx/physic_collision.h`, `src/physic_collision.cpp` | The solid boxes, spheres and faces of the placed objects, `PhysicWorld_Z` (`0x009C8EEC`) `CollideSEAD` `256x256` zero-alloc broadphase (the response is in `retail_vehicle_dynamics.cpp`) |
| `include/fuelgx/race_rtc.h`, `src/race_rtc.cpp` | `MISSION_COURSE` (`0x004F4DB0` / `0x004F5A10`) & `.tsc` `EMD_*` (`0x00552EA0` / `0x0041D280` / 1-arg degree `0x005510A0`) race & `190` `missChallenge.tsc` challenge rule loaders (`ChallengeRuleMode`, `EMD_SetCheckpointTimerBonus`), `RaceSession` with the pursuit helicopter, `Navigator3dHUD`, and 10-section `Rtc_Z` (`0x2A11CEE8`, `0x007D6AD0`) cutscene parser + `msgId == 0x30` camera player |
| `include/fuelgx/weather_daylight.h`, `src/weather_daylight.cpp` | `DaylightManipulator_G` + `WeatherManager_G` 24-hour keyframed solar/lunar lighting arc, 7 weather presets, the weather of the races (`race_weather.h`), Rayleigh/Mie `GxmSkyDomePack`, GXM slot 14/15 override, and 96 dust motes around the camera |
| `include/fuelgx/rain_tank.h`, `src/rain_tank.cpp`, `src/rain_tank_gxm.cpp` | Falling rain and its splashes as in the PC game; `snow_tank` the same for snow. See `docs/LIGHTING.md` |
| `include/fuelgx/ingame_hud_menu.h`, `src/ingame_hud_menu.cpp` | Retail `hubinfos.tsc` & `poi.tsc` `CareerCatalog` (`19` hubs, `72` career + `190` challenge races, `285` POIs), `270`-event `BuildPlayableEventListWithChallenges` (`L1`/`R1` `±10` paging), `StuntHUD` (`0x009AC16C`) `StuntTracker` jump/wheelie/drift/high-speed Fuel & boost bonuses, `'FSV1'` CRC32 `PlayerProfileSave`, interactive Main & Pause/Teleport menus, `trtext/*.pc` localization (`TrTextCatalog`) & 6-tab `TopMenu`, `ViewportHUD`, and player-up `MapHUD` radar |
| `include/fuelgx/fuel_audio.h`, `src/fuel_audio.cpp` | RIFF `.wav` disk streamer (`< 64 KiB` RAM), Xbox IMA ADPCM `0x0069` codec, `.DPC` `Sound_Z` (`0x329ECCE8`) inline/`+0x720` loader, 48 kHz stereo `AudioMixer`, RPM engine controller, and PS Vita `sceAudioOut` (`SceAudio_stub`) driver |
| `include/fuelgx/vita_platform.h`, `src/vita_platform.cpp` | `LIBVITA_Common`: case-insensitive Vita/POSIX `Vfs`, monotonic timers, `sceCtrl` analog pad input, SecuROM / offline XLive / Bink / DirectSound / ODBC32 / AVIFIL32 stubs |
| `include/fuelgx/tsc_console.h`, `src/tsc_console.cpp` | Decompiled Zouna `Console_Z` (`0x0069A590`) + `ConsoleInterp_Z` `.tsc` startup script runner (acronym aliases, `%1..%N` args, `#IF`/`#SET` directives, structured `LevelDef` & `VehicleDef` extraction) |
| `src/gxm_internal.h` | Private header: `GxmRenderer` class, `FUELGX_STUB`, `GpuBlock`, `FrameRing`, `ClearPipeline`, `RenderTarget`, `Texture`, buffer records, one marked block per subsystem (draw2d, texture, uniforms, draw3d, quadpool, queued, gameshader) |
| `src/gxm_targets_internal.h` | Private header of the targets and queue code: `Target`, `Scene`, queue item and list types |
| `src/gxm_device.cpp` | `sceGxmInitialize`, context, display render target, 3 display buffers, sync objects, depth surface, begin / end scene, swap (display queue), display callback; `16 MiB` vertex ring (`FUELGX_VERTEX_RING_BYTES`, see "Uniform ring") |
| `src/gxm_memory.cpp` | CDRAM / LPDDR blocks (`fuelgx_gpu_alloc`, `GpuBlock`), USSE blocks |
| `src/gxm_renderer.cpp` | stub registry, `Initialize` / `Shutdown` / `ReleaseAll`, `EnsureScene` / `EndFrame`, `Clear` (clear quad), the stubs of the draw group |
| `src/gxm_state.cpp` | Cull / depth / stencil / blend mapping from `formats.h` (`ApplyRenderFlags`, `MakeBlendInfo` both overloads, `SetStencilState` / `ApplyStencilState`, `ApplyClearState`), `Virtual8/35/38/113/114` |
| `src/gxm_uniforms.cpp` | State blocks (`StateBlockSet`, `RegisterFile`, dirty tracking), colour-correction / matrix / light / material setters, `UploadUniformsForDraw`, `SetClipFixup` and the other uniform knobs |
| `src/uniform_layout.{h,cpp}` | Portable (no SDK) part of the uniform side: block sizes, `PackMaterial`, `PackOmniLight`, matrix helpers; host-tested |
| `src/gxm_texture.cpp` | Texture slot table (4096 slots), `CreateTextureSlot`, `ReleaseTextureSlot` (deferred free), Morton swizzle, mip / cube layout, `BindFragmentTexture`, `TextureSlotGet`, `TextureTableTerm` |
| `src/gxm_texture_selftest.cpp` | Self-test of the texture path (own device, private textured program), `FUELGX_SELFTEST` only |
| `include/fuelgx/gxm_engine.h` | Public header: engine handle resolver, default material / bitmap, `FontGlyph` + `SetFont`, near-plane global, light flag mode, viewport-derived constants |
| `src/bitmap_adapt.{h,cpp}` | Portable (host-tested) partial `EngineBitmap` / material layout, DDS parser, texture plan (levels, cube, 24 to 32 bit expansion) |
| `src/gxm_bitmap.cpp` | `SlotForBitmap`: creates the texture slot of an engine bitmap on first use, writes the slot id into the record (+0x10) |
| `src/gxm_draw2d.cpp` | 2D pipeline (one vertex program, coloured and textured fragment program), the seven 2D virtuals, `Draw2DSetTexture` |
| `src/gxm_buffers.cpp` | `FrameRing` (per-frame LPDDR bump allocator), vertex / index buffers with Lock / rename / deferred free, `Optimize*`, the dynamic batch (`Virtual92` / `93` / `106`, segments, join vertices, `BatchTerm`) |
| `src/gxm_quadpool.cpp` | Quad pool (0x2000-record buffers, three sets), `ReserveRecords` / `CommitRecords` / record draws, `TrimPools`, `Virtual87`, `SelectQuadProgram`, `QuadPoolTerm` |
| `src/gxm_draw3d.cpp`, `src/draw3d_scene.h`, `src/gxm_draw3d_selftest.cpp` | `CreateMeshProgram` / `DrawMeshIndexed` (the first path that calls `UploadUniformsForDraw`), the test scene as plain data (shared with the host test), the self-test (`FUELGX_SELFTEST`) |
| `src/gxm_uniform_probe_selftest.cpp` | Operator probe: one quad per tiny vertex program reading the `c` array with one operator form, next to a reference quad (`FUELGX_SELFTEST`) |
| `src/gxm_gamenames.cpp` | Name table (uniform / sampler / attribute names of the translated programs to library fields, 61 + 30 + 57 names), the 32 vertex declarations, D3D type mapping, `SwapD3dColorElements` |
| `src/gxm_drawgame.cpp` | `gameshader::SelectTechnique` (the original's pass builder rules), vertex-program cache per (program, declaration), `gameshader::Draw`, `Release` |
| `src/gxm_shader.cpp` | SceShaccCg load (lazy) and compile, shader patcher, built-in clear pipeline, `CompileOrLoad` with cache hooks, the two shader-build virtuals |
| `src/gxm_shader_build.cpp`, `src/gxm_shader_cache.cpp`, `src/gxm_shader_build.h` | The shader build: request / technique tables, translate, compile, blob cache and index on the memory card, registration, fragment-program variants, parameter map (`docs/SHADERS.md` 11) |
| `src/gxm_targets.cpp` | Render targets (T01 to T05, T11, T15 / T16, user targets), scenes (`BeginTargetScene`), the viewport transform, the target getters, `InitTargets` / `TermTargets` |
| `src/gxm_queue.cpp` | Draw queue (lists [2 buffers][6 viewports]), `EnqueueDrawItem`, `SetupViewport`, frame resets, `RenderAndPresent` / `RunQueues`, `DrawRectDepth` |
| `src/hlsl2cg/` | C++ port of `tools/hlsl2cg.py`; built into the library, not called (`docs/TRANSLATOR.md`) |
| `tests/` | 21 host test suites (`uniform_layout_test`, `postfx_kernel_test`, `renderer_z_base_test`, `camera_scatter_test`, `bitmap_adapt_test`, `dpc_parse_test`, `dpc_mesh_test`, `tsc_console_test`, `world_scene_test`, `world_terrain_test`, `ingame_vehicle_test`, `ingame_loop_test`, `world_streaming_test`, `race_rtc_test`, `fuel_audio_test`, `weather_daylight_test`, `ingame_hud_menu_test`, `vehicle_specs_test`, `ai_traffic_test`, `physic_collision_test`, `pilot_vehicle_stream_test`) + `hlsl2cg_host`, built and run by `tools/run_host_tests.sh` |
| `samples/backend_boot/` | Colour clear per phase through `fuelgx::Renderer` only (title id `FBBT00001`) |
| `samples/backend_draw2d/` | 2D scene, untextured and two textured quads (`FBD200001`) |
| `samples/backend_texture/` | Runs the library self-test (`FBTX00001`) |
| `samples/backend_quadpool/` | Quad pool, record draws, buffer lock / rename (`FBQP00001`) |
| `samples/backend_targets/` | Render targets, viewport / scissor, draw queue, depth test (`FBTG00001`) |
| `samples/backend_draw3d/` | Runs the 3D self-test, five phases (`FBD300001`) |
| `samples/backend_shaders/` | Full shader build and cache check on 2,960 requests (`FBSH00001`) |
| `samples/backend_gameshader/` | Real translated programs: 16 picture phases (incl. `alpha_test`, `queued_3d`, `skinned_mesh`, `pixel_omni`, `postfx`; 82/82 checks) and full 3,922/3,922 coverage (`FBGS00001`); needs the `backend_shaders` cache |
| `samples/backend_uniprobe/` | Operator probe of vertex uniform reads (`FBD300008`) |
| `samples/backend_engine/` | Engine-bitmap (`SlotForBitmap`, 24-bit BGR, embedded DDS A8R8G8B8 & DXT1), handle resolver, default material/bitmap, font, light cookies, `SetObjectMatrixEx`, 2 MiB slab allocator, camera `SetupViewport`, `Virtual8/16/17/35/38/77` (`FBEN00001`, 43/43 probes) |
| `samples/backend_dpc/` | Retail `.DPC` BigFile 2D `Bitmap_Z` / `Material_Z` / `MaterialObj_Z` / multi-page `Fonts_Z` rendering (`FBDP00001`, 37/37 probes; staged via `tools/stage_game_data.py`) |
| `samples/backend_dpc3d/` | Retail `.DPC` 3D `Mesh_Z` / `SkinPc_Z` + material + bitmap rendering (`FBDM00001`, 22/22 probes + 2/2 3D view checks) |
| `samples/fuel_boot/` | `EngineMain` -> `LIBVITA_Common` -> `Console_Z` `.tsc` startup chain (`BSource User.tsc`) -> `_CoreMainLoop` interactive front-end (`FUEL00001`, 18/18 probes) |
| `samples/fuel_ingame/` | Boot-to-play Retail Game & CI loop (`FUELIG001`, **82/82** checks in Vita3K for Stage R2; **71/71** for Stage R1; **62/62** for Stage E9; **24/24** Wave H3 checks **observed on PS Vita hardware at ~59–60 fps stock clocks**): interactive-first Offshore Shack Free Roam & 19-Zone 216-Star Campaign (`ux0:/data/fuelgx/autotest.flag` runs automated CI), 2-slice `T15/T16` reversed-Z PCF shadow atlas, `78/78` streamable playable vehicles (`<= 3.49 MiB` `LOD1` player slot + `4.14 MiB` `LOD3` AI pack, `scat_mesh`/`scat_skin` `+bDirt`/`+bCubemap`/`+bShadowMap` + `decal.vhl/phl` tire skidmarks) + `DATAS/PILOT.DPC` 57-bone IK riders + decompiled `IT_Dyn_VehicleMove_G` physics & 18-surface `SP_*` blending + 100% textured `USA1` hubs + `4 m` Ring 0 `ground.vhl/phl` bump splatting + retail trees, bushes and `ground_rotshape` grass + Fresnel/refractive `ground_water` across all 8 `AGW_TerraBigLake` basins + `211` helipad decals + `sfx.phl` mud, water and dirt on the screen / `tornado.vhl/phl` Special-Race disasters + `IT_FUEL` barrels / `CarcasseLivery_DYN` wrecks / `265` Free-Roam start triggers / `KillVolume_G` + 10-slot Free-Roam Race `EDITOR` (`'FSV1'` v4) + `14` retail `SHARED.DPC` circular HUD dials/compass/minimap & baseline-aligned `Fonts_Z` + `57` Doppler Trucks / `15` Mavericks / `45` Trophies + Free-Roam 3D GPS + live `RtcCutscenePlayer` + RIFF cue-jumped `DynamicMusicController` (`tools/check_fuel_ingame.py`, staged via `tools/stage_game_data.py --e9`) |
| `src/gxm_console_diag.cpp` | Console diagnostics: `-Wl,--wrap=sceClibPrintf` gated on `ux0:/data/fuelgx/console_run.flag`, `ux0:/data/fuelgx/log.txt` flush, 1 Hz `perf:` mean/worst frame-time stats |
| `tools/run_vita.sh`, `tools/pack_shadercache.py` | Console deploy/verify harness (headless `promote` first install + `eboot.bin` hot-update, TCP `:9999` + `log.txt` + exact CDRAM `.bmp` -> `.png` captures + `.psp2dmp` check) and single-file `FXPK` `shadercache.pack` packer/uploader |
| `tools/run_vita3k.sh`, `tools/check_backend_*.py` | Run a sample in Vita3K (`-a gxm_smoke`, `backend_boot`, `backend_draw2d`, `backend_texture`, `backend_quadpool`, `backend_targets`, `backend_draw3d`, `backend_gameshader`, `backend_uniprobe`, `backend_engine`; `backend_shaders` runs `tools/check_backend_shaders.py`, options after `--`) and check its screenshot or log. `tools/stage_shader_data.py` writes the shader inputs into the emulator's data folder (never into a repository) |
| `tools/gxptool.py` | Disassembles compiled programs, also from the shader cache and the packs (`docs/SHADERS.md` 11.12) |
| `tools/vita_text_slack.ld` | Linker fragment that keeps room for the SCE data (`docs/BUILD.md`) |

## The 79 virtuals

Counts: **44 implemented, 26 partial, 9 stub** (Wave H1 implemented `CaptureFrame` slot 101 at `0x00854600`, moving stubs from 10 to 9; Stage E3c derived `GxmRenderer` directly from `0x3200`-byte `RendererZBase`, backed internal target handles at `+0x0FF0..+0x108C`, chained `BaseMarkHandles` in `Virtual77`, and moved `Virtual48`, `Virtual49`, `Virtual51`, `Virtual52` and `Virtual102` from stub to implemented; Stage E1: 38 / 26 / 15; wave B3: 32 / 26 / 21). "implemented" means the body does what the header or the decompiled
notes say and nothing else is missing for it; "partial" means it does part of it (see the note); "stub" means
`FUELGX_STUB()` and a safe return value. Run state, not repeated in every row: **observed on PS Vita hardware in Waves H1, H2 & H3** (2026-12-21, `docs/CONSOLE_TESTING.md`, **all 15/15 samples**) and in Vita3K are `gxm_smoke`, `backend_boot`, `backend_draw3d`, `backend_draw2d`, `backend_texture`, `backend_quadpool`, `backend_targets`, `backend_uniprobe`, `backend_engine` (including `CaptureFrame` slot 101), `backend_shaders`, `backend_gameshader`, `backend_dpc`, `backend_dpc3d`, `fuel_boot`, and `fuel_ingame` (including `Virtual48`, `Virtual102`, `GetShadowSliceTarget`, and `Virtual77`). Host-tested (`renderer_z_base_test` 385/385) and linked into `fuel_ingame`: `Virtual48`, `Virtual49`, `Virtual51`, `Virtual52`, `Virtual102`. Never run: `OptimizeVertices`, `OptimizeFaces`,
`Virtual113`, `Virtual114`. The stub list is slots 30, 50, 53 to 59.

| Slot | Method | Status | File | Note |
|---|---|---|---|---|
| 0 | `~Renderer()` | implemented | `gxm_renderer.cpp` | calls the same release as Shutdown |
| 2 | `Shutdown` | implemented | `gxm_renderer.cpp` | releases in reverse order: open scene, `sceGxmFinish`, game vertex programs (`gameshader::Release`), targets and queue, frame ring, 2D / quad pool (and the batch buffers) / clear pipelines, patcher with the shader build, Cg, textures, device. Everything that holds GPU-referenced memory or patcher programs is released after the finish; without it Vita3K crashed in `PipelineCache::retrieve_pipeline` (seen once with the game vertex programs). Run at the end of every sample |
| 5 | `Virtual5` | partial | `gxm_queue.cpp` | frame reset with argument 1: empties the lists, resets the dynamic batch (0x00858B50), flips the buffer sets, re-initialises the current state block. The engine must call this or `Virtual11` once per frame; items surviving a frame are skipped with a log. Object-set release and device-loss recovery are not done. Observed in Vita3K (`backend_targets`, `backend_quadpool`) |
| 6 | `RenderAndPresent` | partial | `gxm_queue.cpp` | closes the batch (`Virtual106`), sorts the lists, groups the items by target, runs one scene per target in graph order (shadow atlas, other off-screen targets, back buffer), replays the deferred clears at the start of the back buffer scene, presents. Library records are drawn by the library, other items by the registered callback (`SetQueueCallbacks`). No wireframe, `XLiveRender`, capture hook. Observed in Vita3K (`backend_targets`, all samples). Known issue: scene order against immediate draws (below) |
| 7 | `SetupViewport` | partial | `gxm_queue.cpp` | selects the viewport list, writes state block 0 (including camera position & orthonormal basis when `hasEngineViewport` is set), populates camera `View` (slot 2), `Proj` (slot 3, `0x00843100`), `ScatterConstant_Z` (slot 4, `0x007816C0` / `0x00781000` / `0x007813D0`), `ThreadViewportConstant_Z` (slot 32), and viewport-derived motion-blur constants (`index == 0`), applies rectangle + scissor, overlap clear. Observed in Vita3K (`backend_targets`, `backend_engine` STEP 7 + 3D world quad) |
| 8 | `Virtual8` | implemented | `gxm_state.cpp` | stores frame `dt` and runs `SetupViewport` across active engine viewports (skipping disabled bit `0x200000`, `0x00652870`). Observed in Vita3K (`backend_engine` STEP 8) |
| 11 | `Virtual11` | partial | `gxm_queue.cpp` | frame reset with argument 0, twice; same limits as slot 5. Observed (`backend_targets`) |
| 12 | `TrimPools` | partial | `gxm_quadpool.cpp` | shrinks the bookkeeping arrays of the quad pool to their size, frees no buffer, returns 0; the original also trims the slot table, the dynamic batch and other lists. Observed (`backend_quadpool`) |
| 14 | `Virtual14` | implemented | `gxm_queue.cpp` | queues the kind 0x17 and 0xE items with the marker mesh and the null material. Observed (`backend_targets`) |
| 16 | `Virtual16` | implemented | `gxm_renderer.cpp` | returns active frustum scalars `(dfovX, -dfovY, zScale, centerX, centerY)` synced from `SetupViewport` (`0x00651770` / `0x00651930`). Observed (`backend_engine` STEP 8) |
| 17 | `Virtual17` | implemented | `gxm_renderer.cpp` | validates viewport `idx` and live `targetHandle` via `ResolveEngineHandle`, returning `(fp0, -fp1, 1.0f, fp2, fp3)` (`0x00651870`). Observed (`backend_engine` STEP 8) |
| 18 | `SetColorCorrection` | partial | `gxm_uniforms.cpp` | CPU copy plus the vec4 `gColorCorrection` (offset, contrast, 1/gamma, 0; clamps of 0x00843A00). The original builds a gamma ramp (`SetGammaRamp`); no shader reads the vec4 and GXM has no gamma ramp. Run in `backend_boot` |
| 19 | `SetColorCorrectionA` | partial | `gxm_uniforms.cpp` | as 18 |
| 20 | `SetColorCorrectionB` | partial | `gxm_uniforms.cpp` | as 18 |
| 21 | `SetColorCorrectionC` | partial | `gxm_uniforms.cpp` | as 18 |
| 23 | `GetColorCorrectionA` | partial | `gxm_uniforms.cpp` | returns the stored value; run in `backend_boot` |
| 24 | `GetColorCorrectionB` | partial | `gxm_uniforms.cpp` | as 23 |
| 25 | `GetColorCorrectionC` | partial | `gxm_uniforms.cpp` | as 23 |
| 29 | `EnqueueDrawItem` | implemented | `gxm_queue.cpp` | copies the 0x110-byte current record into the list [buffer][viewport] (0x0084F5A0) after snapshotting active state blocks (`+0x58 + 4*slot`, slot 31 untouched) for non-library meshes, returns the index. `SetMaterial` writes `+0x14`, `SetLights` writes `+0xE8` and `+0x18 + 4*(10+i)`. Observed (`backend_targets`, `backend_quadpool`, `backend_gameshader` `queued_3d`) |
| 30 | `Virtual30` | stub | `gxm_queue.cpp` | the two-colour-output re-queue pass; dropped with that path |
| 31 | `GetQueuedItemCount` | implemented | `gxm_queue.cpp` | count of the current viewport's list. Observed (`backend_targets`) |
| 32 | `Clear` | partial | `gxm_renderer.cpp` | rectangle clear as one quad; immediate inside an open scene, with no scene open it is deferred and replayed in call order at the start of the back buffer scene (`RenderAndPresent` replays any that remain). Colour clear seen in Vita3K; depth clear seen (a region cleared to 0.9 rejects a quad at 0.92 and accepts one at 0.88, `backend_draw3d`) with the clip z from `gxm::ClipZForDepth`; stencil clear issued, not observed |
| 33 | `SetProjectionMatrix` | implemented | `gxm_uniforms.cpp` | block 3 = transpose(m) as 0x0084F980; host test of the layout; observed in Vita3K through `backend_draw3d` and `backend_quadpool` |
| 34 | `SetViewMatrix` | implemented | `gxm_uniforms.cpp` | block 2: transpose(inverse(rotation part)), +0x50 = translation, as 0x0084FA20; observed in Vita3K through `backend_draw3d` and `backend_quadpool` |
| 35 | `Virtual35` | implemented | `gxm_state.cpp` | writes `Transpose4(m)` into slot 2 `+0x10` and `v` (or zero when null) into `+0x50` (`0x0084FB40`). Observed (`backend_engine` STEP 8) |
| 36 | `SetObjectMatrixEx` | partial | `gxm_uniforms.cpp` | block 12 = transpose(m), translation minus view +0x50; the second argument is a matrix pointer in the original (CONVENTIONS_CHECK S15c): when non-null, block 12 +0x50..0x5C = that matrix times the camera position, w = 1. `renderer.h` keeps the virtual `int32_t` slot and adds a 32-bit `const Mat4*` convenience overload. Observed in Vita3K with both zero (`backend_draw3d`) and non-zero matrix pointer (`backend_engine`) |
| 37 | `SetObjectMatrix` | implemented | `gxm_uniforms.cpp` | forwards with flag 0; observed in Vita3K through `backend_draw3d` and `backend_quadpool` |
| 38 | `Virtual38` | implemented | `gxm_state.cpp` | calls `SetLights(lightSet)` and packs directional/sky/fog/radiosity state (`0x0084EC60` / `0x0084EF50`, quaternion conjugate `0x00645560`) into slots 14 & 15 and special bitmaps 2 & 3. Observed (`backend_engine` STEP 8) |
| 39 | `SetLights` | partial | `gxm_uniforms.cpp` | up to 3 lights into slots 23..25; with count > 0 unused slots get the default light block (all zero, +0x24 = 1.0), with count 0 they are invalidated; light textures resolved through the engine handle resolver (+0x134, object, +0x9C, bitmap), stored on `CurrentQueueItem()` (`+0x18 + 4*(10+i)`) and bound by `DrawQueuedItem` as `sProjSpotMap0..2`; light flags from `SetLightFlagMode`. Observed in Vita3K through `backend_draw3d` and `backend_engine` |
| 40 | `AcquireStateBlock` | implemented | `gxm_uniforms.cpp` | returns the block, marks valid + dirty; nullptr for slot >= 36; observed in Vita3K through `backend_draw3d` |
| 42 | `ReleaseOverlappingStateBlocks` | implemented | `gxm_uniforms.cpp` | other valid slots whose register range overlaps become invalid (`0x00856230`); observed in Vita3K (`fuel_ingame` Stage R2 across overlapping vertex slots `10` `WaterConstant_Z`, `19` `BlendMatPacket_Z`, `21` `VizQueryConstant_Z`, `28` `MorphConstant_Z`, `29` `FlareConstant_Z`) |
| 43 | `SetMaterial` | partial | `gxm_uniforms.cpp` | copies as 0x0084F470 into block 13, fog switch in block 15, updates `CurrentQueueItem()` `+0x14`; a null material installs the default material when supplied (`SetDefaultMaterial`), else `FUELGX_STUB()`. Observed in Vita3K on both non-null (`backend_draw3d`, `backend_draw2d`) and null (`backend_engine`, 0 stubs) paths |
| 46 | `GetShadowSliceTarget` | implemented | `gxm_targets.cpp` | bitmap record of the atlas colour (R32F 512 x 2048), atlas created on first call; registers internal handles for `"GetShadowSliceTarget"` (`+0x1000`) and `"GetShadowSliceMaterial"` (`+0x0FF0`) in `ZState()`. Observed (`backend_targets`) |
| 47 | `GetShadowSliceZBuffer` | implemented | `gxm_targets.cpp` | bitmap record of the atlas depth (S8D24); registers internal handle at `ZState().shadowSliceZBufferHandles[0]` (`+0x1010`). Observed (`backend_targets`) |
| 48 | `Virtual48` | implemented | `gxm_targets.cpp` | resolves `ZState().shadowSliceMaterialHandles[0]` (`+0x0FF0`, `"GetShadowSliceMaterial"`, `0x00837800`) via `gxm::ResolveEngineHandle`. Host-tested (`renderer_z_base_test`), built into `fuel_ingame` |
| 49 | `Virtual49` | implemented | `gxm_targets.cpp` | forwards to `Virtual52()` (`0x00837940`) |
| 50 | `GetCubeMapZ` | stub | `gxm_targets.cpp` | cube map T17 / T18 not built (face layout of a GXM cube target unverified) |
| 51 | `Virtual51` | implemented | `gxm_targets.cpp` | resolves `ZState().cubeFaceMaterialHandles[index]` (`+0x1028 + 4*index`, `0 <= index < 6`, `0x00837A40`) via `gxm::ResolveEngineHandle` |
| 52 | `Virtual52` | implemented | `gxm_targets.cpp` | resolves `ZState().cubeMapMaterialHandle` (`+0x1020`, or `GetCubeMapMaterial()` when built) and returns its `+0x9C` resolved bitmap (`0x00837A80`) |
| 53 | `GetCubeMapMaterial` | stub | `gxm_targets.cpp` | cube map T17 / T18 not built (face layout of a GXM cube target unverified) |
| 54 | `GetGBufferBitmap` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 55 | `FindGBufferMaterial` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 56 | `GetZBufferBitmap` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 57 | `FindZBufferMaterial` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 58 | `GetLightBufferBitmap` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 59 | `FindLightBufferMaterial` | stub | `gxm_targets.cpp` | G-buffer / Z / light buffer dropped with the two-colour-output path |
| 61 | `ReleaseTextureSlot` | implemented | `gxm_texture.cpp` | deferred free (250 ms); run in `backend_texture` and `backend_draw2d` |
| 64 | `CreateVertexBuffer` | implemented | `gxm_buffers.cpp` | one LPDDR block per buffer; Lock / Unlock / rename as free functions in `gxm_buffers.h`. Observed (`backend_quadpool`, `backend_boot`) |
| 65 | `CreateIndexBuffer` | implemented | `gxm_buffers.cpp` | as 64 |
| 66 | `DestroyVertexBuffer` | implemented | `gxm_buffers.cpp` | frees the block at once, or after 3 frames when a scene may still read it |
| 67 | `DestroyIndexBuffer` | implemented | `gxm_buffers.cpp` | as 66 |
| 68 | `BuildShaderPrograms` | implemented | `gxm_shader_build.cpp` | progress 0..1, 1.0 built and registered, -1.0 failure; `mask` only distinguishes 0 from nonzero. **Observed on PS Vita hardware** (`backend_shaders` 1,584/1,584, `backend_gameshader`) and in Vita3K |
| 70 | `StartShaderCompileThread` | implemented | `gxm_shader_build.cpp` | one-shot worker for phase 1 (translate / cache / compile); argument ignored. **Observed on PS Vita hardware** (`backend_shaders`: worker compile + main-thread patcher registration `3.31 ms` safe, 0 core dumps) and in Vita3K |
| 77 | `Virtual77` | implemented | `gxm_renderer.cpp` | marks/initialises debug font (`0x00836F80` / `0x00851ED0`): resolves an `M4Font` handle when set (`SetDebugFontHandle`), or builds the self-contained 128x64 8x8 ASCII debug bitmap font and installs it via `SetFont`. Observed (`backend_engine` STEP 8 + 7 pixel probes) |
| 81 | `ReserveRecords` | implemented | `gxm_quadpool.cpp` | pool of 0x2000-record buffers, lock whole, returns the write pointer; more than 0x2000 returns nullptr. Observed (`backend_quadpool`) |
| 82 | `CommitRecords` | implemented | `gxm_quadpool.cpp` | queues a draw item (0x00850510); the pool record is allocated at commit; items sort before the batch and opaque before blended (kind 0xF opaque, 0x12 / 0x13 blended). Observed (`backend_quadpool`) |
| 83 | `DrawTriangleRecords` | implemented | `gxm_quadpool.cpp` | queued, observed |
| 84 | `DrawStrip2D` | partial | `gxm_draw2d.cpp` | `triangleCount + 2` points as TRIANGLE_STRIP, depth test and write on, material texture; seen in Vita3K. Queued through the dynamic batch (reserves count + 2 vertices; join vertices between strips) |
| 85 | `DrawStripRecords` | implemented | `gxm_quadpool.cpp` | opaque and blended, observed |
| 86 | `DrawStripRecords2` | implemented | `gxm_quadpool.cpp` | as 85; the source differs by one constant (0x18 against 0xF), meaning unknown |
| 87 | `Virtual87` | implemented | `gxm_queue.cpp` | the queue dispatch of the original: library records (magic `0x44455551` at +0xC) are drawn by the library, other items by `SetQueueCallbacks` if set, else `gameshader::DrawQueuedItem` (`EngineMesh`) |
| 88 | `DrawLine2D` | partial | `gxm_draw2d.cpp` | GXM LINES, 1 pixel, +0.5 placement, flags 0xF, never blended, no material; queued through the batch (lines reserve `count`, prims `count / 2`); seen in Vita3K (row and column probes, alpha 0.5 line stays opaque) |
| 89 | `DrawLineProjected` | partial | `gxm_draw2d.cpp` | view-space points projected with block 3 (needs `SetProjectionMatrix`, else logs once and draws nothing), then as `DrawLine2D`; seen in Vita3K (`backend_draw2d`). Argument types in the header are still the guessed ones |
| 91 | `DrawCrossMarker` | partial | `gxm_draw2d.cpp` | `point` is a view-space point, projected as slot 89; skipped when z < 0; two lines; seen in Vita3K |
| 92 | `Virtual92` | implemented | `gxm_buffers.cpp` | dynamic reserve (0x00851880 / 851C00 / 851D80): returns the vertex pointer in the batch; a segment is one draw record plus one draw item, queued when it opens, primitive count written on close. 24-byte `Vertex2D`, 0x8000 vertices per buffer. Unsupported primitive types are refused (the original reserves 0). Observed (`backend_draw2d`, `backend_quadpool`, `backend_targets`) |
| 93 | `Virtual93` | implemented | `gxm_buffers.cpp` | gives back the unused vertices and stores the last position (0x008519D0); join vertices (previous last position, new first, colour 0, +4 primitives) between strips. Observed as slot 92 |
| 94 | `DrawQuad2D` | partial | `gxm_draw2d.cpp` | 4 points in strip order (TL TR BL BR), per-vertex RGB, raw alpha in the vertex; the low byte of `flag` selects depth test + write (nonzero base 3, zero none); blend only for alpha < 1 or material flag 0x20; texture from the current material. Seen in Vita3K, including the flag-byte probe pairs and the x2 modulation |
| 95 | `DrawQuadRect` | partial | `gxm_draw2d.cpp` | p = min, q = max corner, r / s = (u, v); vertex alpha = colour alpha x alpha_eff (min of both colour alphas and the material fade); depth on. Untextured, gradient and textured seen in Vita3K |
| 96 | `DrawTriangle2D` | partial | `gxm_draw2d.cpp` | depth on, material texture, raw alpha; seen in Vita3K |
| 97 | `DrawFan2D` | partial | `gxm_draw2d.cpp` | `count` = number of triangles (`count + 2` points: centre then rim), TRIANGLE_FAN, depth on; seen in Vita3K |
| 98 | `DrawString` | partial | `gxm_draw2d.cpp` | glyph loop as the original (L3): font material and 256 glyph records come from `SetFont` (owner supplies them; none supplied: logs once, draws nothing); `~` toggles, outline = four black offset `DrawQuadRect`s. Observed in Vita3K through real `EngineMaterial` + `EngineBitmap` (`backend_engine`, incl. `^rgb` colour codes and `\xB5` 1-px black outline) |
| 99 | `OptimizeVertices` | implemented | `gxm_buffers.cpp` | identity permutation, returns 0 (allowed by renderer.h) |
| 100 | `OptimizeFaces` | implemented | `gxm_buffers.cpp` | identity permutation, returns 0 |
| 101 | `CaptureFrame` | implemented | `gxm_renderer.cpp` | `0x00854600`: reads back the display buffer CDRAM pixels into caller memory. **Observed on PS Vita hardware** (`backend_engine`: real clear pixels `(51,51,51,255)`); not readable in Vita3K |
| 102 | `Virtual102` | implemented | `gxm_renderer.cpp` | sets `kEngineFlagCaptureShot` (`0x800`) in `ZState().engineFlags` (`+0x110C`, `0x00843B80`). Host-tested (`renderer_z_base_test`), built into `fuel_ingame` |
| 106 | `Virtual106` | partial | `gxm_buffers.cpp` | 0x008437A0: closes the batch segment and resets its fields; pool unlock done; the object-set unlock (engine objects) is not. Called first by `RenderAndPresent`. Observed |
| 109 | `Initialize` | implemented | `gxm_renderer.cpp` | device, patcher, SceShaccCg check (the module itself loads at the first compile), clear and 2D pipelines, frame ring, device-level targets and the queue pipeline; arguments ignored, fixed 960 x 544 |
| 113 | `Virtual113` | implemented | `gxm_state.cpp` | stores the int (inference: multisample type) |
| 114 | `Virtual114` | implemented | `gxm_state.cpp` | returns it |

Stub return values are chosen to fail visibly where the original has a failure value (`BuildShaderPrograms` -1.0,
`StartShaderCompileThread` false, `EnqueueDrawItem` -1, `AcquireStateBlock` returns a block now, nullptr only for slot >= 36).
`GetQueuedItemCount` counts the current viewport's list, including the library's own items. Slots 94 to 98 (2D draws) and 81 to 86 are queued.

## Subsystem notes

### 2D draw path (`gxm_draw2d.cpp`)

Positions are pixels of the current target, origin top left (CONVENTIONS_CHECK D12). The vertex program takes the centre and half size
of state block 0 (written by `SetupViewport`; 480 / 272 before the first call) and `z` through the projection of block 3: clip
z = P33 * z + P43, w = z, with the GXM clip fix-up folded in (a = 2 * P33 - 1, b = 2 * P43); without `SetProjectionMatrix` the draws
use P33 = 1, P43 = 0. `z` is clamped from below to the near-plane global (default 0.05, `gxm::SetNearPlaneGlobal`), no upper bound.
Vertices are copied to `FrameRing`; indices are a static sequential u16 list of 16384 entries (a draw is limited to that, fan and
strip to 2000 triangles). Per draw the render flags are packed as in the original (bit 0 depth test, 1 depth write, 2 / 3 colour
write, 4 blend) and applied with `ApplyRenderFlags`: strips, fans, triangles, `DrawQuadRect` and lines have depth test and write on;
`DrawQuad2D` takes them from the low byte of `flag`. Blend only when the alpha (vertex alpha, or alpha_eff for `DrawQuadRect`) is
below 1 or the current material has flag 0x20; the blend operation comes from the material flags (0x1000 additive, 0x4000
DST_ALPHA / ONE, 0x2000 reverse subtract, else SRC_ALPHA / INV_SRC_ALPHA); material type 0xB turns colour write off and 0x16 keeps
depth write with blend. Lines (slots 88, 89, 91) use flags 0xF, no material, never blend, and get a +0.5 pixel offset (D3D9 line
placement). Both fragment programs multiply the colour by 2 (textured: `2 * vColor.rgb * tex.rgb`, alpha `vColor.a * tex.a`); the
untextured variant assumes a white texture. `Vertex2D.color` is a D3DCOLOR (dword 0xAARRGGBB, bytes B, G, R, A in memory: what `0x004ADA20`
packs and what the engine writes into vertices reserved with `Virtual92`); the 2D vertex program swizzles `.bgra`. Since wave B3 every
2D draw is queued through the dynamic batch (item kind 0, sortA 3; segment key = the original's four compare fields plus texture slot,
blend mode, 2D view snapshot, viewport index and target descriptor).

Texture source: the current material (`SetMaterial`, +0x9C first texture handle, resolved through `SetEngineHandleResolver`) gives a
bitmap, which `SlotForBitmap` turns into a slot on first use; with no material texture the default bitmap (`SetDefaultBitmap`)
is used, and with none of these the untextured variant is drawn. Sampler: address modes from material flags (clamp 0x100 / 0x200,
border 0x400 / 0x800), point filters when bit 4 of the bitmap flags (+0x20) is clear, else linear. `gxm::Draw2DSetTexture(slot,
SamplerState)` is kept as a **test-only** override that wins over the material lookup (the samples use it, the engine must not).
A slot that is no longer valid makes the textured draw skip (logged once). Not done: the per-shader texture index table
(`ps[0x164]`; the first handle is used), the quality and anisotropy tables.
Observed on PS Vita hardware (Wave H1, 2026-12-21): `backend_draw2d` **57/57 PASS** after setting `SCE_GXM_POLYGON_MODE_LINE` + 1-px line width for `SCE_GXM_PRIMITIVE_LINES` (hardware rasterized 0 line pixels under `TRIANGLE_FILL`); `y = 500` draws on exact row `500` (`499` and `501` clear), whereas Vita3K was off by 1 row.
Observed in Vita3K (`backend_draw2d`): row and column placement of rectangles and lines, x2 modulation (0.25 gives mid grey), blend on
alpha 0.5 and no blend on an opaque draw or a line, the flag-byte depth pairs, view-space cross marker and projected line, text and
outline from a made-up two-glyph font, textured x2; earlier: a 4 x 4 checker with point filter, a 2 x 2 R5G6B5 with linear filter and
clamp, u to the right and v down. The engine-bitmap lookup (`SlotForBitmap`) itself was never run.

### State blocks and uniform upload (`gxm_uniforms.cpp`, `uniform_layout.*`)

Blocks: `StateBlockSet` holds 36 blocks of `0x10 + 16 * max(count, 17)` bytes (slot 19: 2,032), 16-byte aligned; the engine writes
by offset, data starts at +0x10. Valid / dirty bits are outside the block. `InitDefaults(0.02, 0.0)` fills slots 7, 13, 14, 15 (g1 = frame step 0.02 s, g2 = elapsed time starting at 0.0; slot 7 vec4 0 is written once). Field +0x25C is {5000, 1, 0.5, 1}; +0x284 / +0x288 start from the viewport constants (a = 0, b = 1, c = 6, d = 0, e = 0.95) and `SetupViewport` writes them; 0x28C uses integer divides. The fragment block is persistent: the caller zero-initialises it once and `GatherFragmentUniforms` overwrites only what it owns (the light block 0x240 is zeroed first). `Acquire` marks a
slot dirty; `Flush` copies dirty valid slots to `RegisterFile`, which marks a register dirty only if its value changed.
`UploadUniformsForDraw(ctx, vp, fp, packedFlags)`: flush, reserve the default uniform buffer of each program (only if
`sceGxmProgramGetDefaultUniformBufferSize != 0`), write by `sceGxmSetUniformDataF` per named parameter (found with
`sceGxmProgramFindParameterByName`, cached per program), not by resource index. Vertex: parameter `c` (`float4 c[253]`), register r at
float offset 4r. With `regmask 1` (Performance and Quality; Original 0) only the registers that the program reads are copied, in blocks of four: on average 9.5 of the 64 blocks, with bones
32 more. `src/vertex_registers.inc` holds them for the 499 translated vertex programs by the SHA-1 of their text (`tools/vertex_registers.py`, to be run again
after a change of `src/hlsl2cg`; a text that is not in it gets all registers), `kFastRegisterBlocks` in `src/vertex_registers.h` what `src/fast_shaders` read
besides. `regmask 2` is a test aid: it puts 1e30 into the registers that are not copied. Fragment: the dense block of `layout.h` (99 vec4) plus the alpha-test vec4 (index 99) and the colour-correction vec4
(index 100), looked up by the `kFragmentFields[i].name` strings; `SetFragmentUniformName` overrides a name. **Nothing calls it**; it
was not run, not even in the emulator. Host test (214 checks, `tools/run_host_tests.sh`) covers the portable layout part only.
Matrices: D3D row-major, row-vector (`v * M`); the registers hold the transpose (c25 + i = column i), so a shader does
`dot(c[25+i], v)`.

Render state in `gxm_state.cpp`: `MakeBlendInfo(enabled, mode, mask)` (all four modes and off, colour mask; the one-argument
overload is the mask-only form used by the clear and 2D pipelines and by the self-test), `SetStencilState` / `ApplyStencilState`
(two-sided, ref, masks, depth function), `ApplyRenderFlags` applies the stored stencil state when bit 11 is set. Alpha test is a
uniform (`MakeAlphaTest(packedFlags)`), written by `UploadUniformsForDraw`.

### Texture path (`gxm_texture.cpp`, `gxm_textures.h`)

Slot table of 4096 slots with 16-bit ids (`0xFFFF` = none). `CreateTextureSlot(TextureCreateDesc)`: linear wherever GXM allows it
(one level, uncompressed, any size, stride = width rounded up to 8 pixels, `sceGxmTextureInitLinearStrided`); swizzled (CPU
Morton order, `sceGxmTextureInitSwizzled`) only where required: mip chain, block compressed, cube, or
`TextureLayout::Swizzled`. Those need power-of-two sizes, otherwise creation fails with a log line. Pixel input is in GXM memory
order, no channel conversion (A8R8G8B8 = bytes B, G, R, A). Memory: `FUELGX_MEM_LPDDR`, mapped read-only,
from the slabs of `gxm_memory.cpp`
(2 MiB each, a new one goes behind the others so that old ones fill up first and the new ones become empty again; one empty slab is kept ready, `gpuspare`; the pieces of an archive that comes while driving lie in slabs up to 2 MiB, too); when less than 24 MB of user memory would stay free, video memory instead, as long as 16 MB stay
free there (`TextureMemoryKind`; vertices and indices have no such second place). The textures of a loaded scene are made while it is
uploaded, not at the first draw, and the pixels in the C heap are freed at once (`UploadBitmapRecord`, `dpc_mesh.h`). `ReleaseTextureSlot` defers the free by 250 ms;
`FlushReleasedTextures()` frees at once; `ReleaseAll` (Shutdown) frees the whole table after `sceGxmFinish`. Sampler state is set on
a per-bind copy; a single-level texture forces the mip filter off; a cube texture takes only the mag filter in Vita3K. Cube input is six faces of level 0 only (T7). The slot of a render target is updated through `TextureSlotInitLinearStrided`, and `BindFragmentTexture` refuses (and logs once per slot) a target whose scene is still open. Single render
thread assumed (the original has a critical section).

Formats observed on PS Vita hardware (Wave H1, 2026-12-21, `backend_texture` **134/134 PASS**) and in Vita3K (16 x 16, four quadrants): codes 7, 8, 10, 12, 13, 14, 15, 16/17, 20,
23, 26 (see `formats.h` for the GXM formats). Code 24 has no GXM format and is not supported; code 30 (a DDS file inside the bitmap) goes through the DDS parser in `bitmap_adapt` for DXT1 / DXT3 / DXT5 and A8R8G8B8 (verified on hardware in `backend_engine`). Wave H1 hardware fixes (`src/gxm_texture.cpp`, `src/gxm_renderer.cpp`): (1) SGX543MP4+ rejects `REPEAT`/`MIRROR` on `LINEAR_STRIDED` (clamping instead), so `TextureLayout::Auto` now swizzles all POT textures (making `MIRROR` work on both hardware and Vita3K) and uses `sceGxmTextureInitLinear` for NPOT 1-mip textures; (2) borderless slots sanitize `*_BORDER` (`4..7`, incl. `CLAMP_FULL_BORDER` / `CLAMP_HALF_BORDER`) to `SCE_GXM_TEXTURE_ADDR_CLAMP` because swizzled SGX543MP4+ textures expect a prepended GXT border table before mip 0; (3) `sceGxmTextureSetLodBias` works on hardware (`0..31` = level 0, `31` neutral `0.0` bias, `32..63` positive mip bias stepping smoothly across mip levels); (4) guarded `GxmRenderer::ReleaseAll()` so uninitialised instances do not release global GPU slab pools. Layouts observed: linear,
swizzled 16 x 16 and 32 x 8, linear 20 x 12, a 6-level chain (A8R8G8B8 and DXT1, 32 x 32), cube faces (`cubeprobe` face offsets match hardware). Samplers observed: point and
linear filters, clamp, repeat, and mirror for U and V separately.

### Render targets, scenes, viewport and draw queue (`gxm_targets.cpp`, `gxm_queue.cpp`)

Settled for the first build: non-HDR, 960 x 544, shadow atlas 512 x 2048, no MSAA, no two-colour-output path. Observed in Vita3K
(`backend_targets`).

- **Targets** (handles in `gxm_targets.h`): back buffer 0 (display, three buffers + S8D24), shadow atlas 1 (F32_R + S8D24, created at
  first use), main 2, screen copy 3 (960 x 544 ARGB), shrunk copy 4, bloom A / B 5, 6 (480 x 272), user targets from 7 (`CreateTarget`).
  Allocated (CDRAM, 256 KiB blocks): 5,767,168 bytes after `Initialize` for the device-level set, 14,155,776 with the atlas; with the
  three display buffers and depth 23,592,960 of 134,217,728. One `SceGxmRenderTarget` per distinct size, `scenesPerFrame` 8 (a guess).
  Colour surfaces are linear, depth surfaces tiled S8D24. Each colour surface has a texture slot made with `CreateTextureSlot` and
  re-initialised onto the target's memory. Not built: HDR targets (T06 to T10), T07, T12 to T14, cube map T17 / T18.
- **Scenes**: one at a time. `BeginTargetScene(target, flags, depth, stencil, ...)` / `EndTargetScene()`; the display scene is
  `BeginTargetScene(back buffer)`. Depth / stencil start at the background value and are neither loaded nor stored unless
  `kSceneDepthForceLoad` / `ForceStore` are given (the atlas depth is not readable after its scene). No colour load or clear exists
  in the header: colour is cleared by drawing.
- **Viewport**: D3D semantics. `sceGxmSetViewport(x + w/2, w/2, y + h/2, -h/2, zOffset, zScale)` always with the viewport enabled, y
  scale negative (observed). z offset / scale come from `gxm::ViewportDepthTransform` and follow the clip fix-up (see "Clip space"
  above); this is the single place, so a viewport with the default 0 .. 1 depth range is 0.5 / 0.5 under `z' = 2z - w`. Region clip =
  viewport rectangle intersected with the optional scissor; in Vita3K it is tile granular (32 pixels, rounded outward), not a pixel
  scissor. The original's `SetupViewport` makes no D3D viewport call itself (the viewport is set when a draw uploads the viewport
  block); here the viewport is applied to the open scene at once.
- **2D inside a viewport rectangle**: 2D positions are absolute pixels of the target (the vertex program uses the rectangle's centre and half size from block 0 and the GXM viewport maps back to the same rectangle, so a point lands on its own pixel; the rectangle clips); a viewport record with w or h <= 0 means the whole target.
- **Queue** (`EnqueueDrawItem` and friends, `RunQueues`): lists [2 buffers][6 viewports], 0x110-byte records, growth 0x800, at most
  0x8000 items drawn per list. Sort order (stable radix, as the original): item bytes +5, +6, kind, +7, depth key; the render target is
  not part of the key, so the back end buckets by target after sorting. Drawing is a registered callback (`SetQueueCallbacks`),
  because the original's draw routine needs the shader library, pass binding and the mesh type; library records (2D, batch, pool) are
  drawn by the library (`Virtual87`). `Virtual5`, `11` and `106` are three different things in the original (slot 106 resets only the
  dynamic batch). Not modelled: base-class slots, the sampler filter reset, everything that reads the engine's camera object.
- **Queue rules (wave B3, from `0x0084F5A0`)**: item +0 depth key, +4 kind, +5 sortA, +6 sortB, +7 sortC, +8 variant, +9 pass kind, +0xA
  flags, +0x10 mesh, +0x14 material, +0xD4 target descriptor. Stable radix sort, key bytes [0..1] = 65535 / (depth + 1), [2] sortC, [3]
  kind, [4] sortB, [5] sortA, ascending; targets are bucketed after the sort, scene order atlas, other off-screen, back buffer. Pool
  items (kind 0xF opaque, 0x12 / 0x13 blended, sortA 0) therefore draw before batch items (kind 0, sortA 3) whatever the call order
  (shown by `backend_quadpool`). Buffer sets are `frame % FUELGX_DISPLAY_BUFFERS`; writes before `BeginScene` are safe because
  `RenderAndPresent(N-1)` waited for scene N-3. Pool items snapshot state blocks 2, 3, 12 at commit.
- **Deferred `Clear`**: kept when no scene is open and replayed in call order at the start of the back buffer scene (a D3D `Clear` is
  immediate on the back buffer, so this is order-equivalent). `DrawRectDepth` and the frame-clear quad at scene open stay immediate.
- **Not an engine path**: `DrawRectDepth` exists to test depth state (z is a D3D depth value, converted with `ClipZForDepth`).

### Quad pool, record draws and buffers (`gxm_quadpool.cpp`, `gxm_buffers.cpp`)

Observed in Vita3K (`backend_quadpool`, 21 grid probes and 14 others).

- **Pool**: three sets (`FUELGX_DISPLAY_BUFFERS`, set = frame % 3; the original has two), each a list of 0x50000-byte vertex buffers
  (0x2000 records of 0x28 bytes) plus a shared index buffer of 0x800 quads (`0,1,2,2,3,0`, ...); the pool grows and never frees until
  `QuadPoolTerm`. `ReserveRecords` locks the current buffer whole and returns the write pointer; `CommitRecords` queues a draw item (the pool record is
  allocated at commit, the original allocates at reserve; the original skips pool buffer 0 after a reset, not modelled). State as the 2D path: no cull, depth ALWAYS, no
  depth write. Blend (SRC_ALPHA / ONE_MINUS_SRC_ALPHA, an inference) when a strip record has alpha below 1. Vertex layout used
  (inference for +0xC..+0x1C): float3 position, unused float, float4 colour (alpha at +0x1C), float2 uv at +0x20. The program
  (`SelectQuadProgram`) reads `c[34]` from `UploadUniformsForDraw`: this was the first use of the uniform upload in the emulator.
- **Uniform ring**: each draw's default uniform buffers are cut from the context's vertex and fragment ring buffers. The
  translated vertex programs declare `c[253]`, so one draw takes ~4 KiB, and the SDK's `2 MiB` vertex ring wraps after
  ~512 draws. GXM reports nothing: draws that have not run yet simply read the uniforms of later ones, and geometry
  disappears (Stage E9, observed in Vita3K). The ring is now `16 MiB` (`FUELGX_VERTEX_RING_BYTES`), enough for 3 frames in flight of Stage R2's largest measured frame
  (`1,189` draws, `4,813,072` bytes < `5.33 MiB` third). `gxm_uniforms.cpp` counts bytes per frame, warns once when a frame uses more than a third of a
  ring, and logs `uniform ring summary` at shutdown. Not yet run on hardware at `16 MiB`. Narrowing `c[253]` per program would shrink it again.
- **Buffers**: one LPDDR block per buffer; `Lock` stand-ins are free functions (`gxm_buffers.h`). A lock that may write on a buffer used
  within the last 3 frames renames it (new block, contents copied unless `kLockDiscard`, old block freed 3 frames after its last use);
  destroying such a buffer defers the free. The frame number for this rule only moves when a quad-pool or buffer virtual runs, and
  `NoteVertexBufferUse` is called by nothing yet.
- **Differences found against the headers**: slot 86 passes 0x18 where slot 85 passes 0xF (meaning unknown); the commit queues a
  record in the original (now done); `Virtual87` is the queue dispatch (not the allocator of the 0x38-byte records, as thought before the
  queued wave); `Virtual92` / `Virtual93` are reserve and partial commit on the dynamic batch (`INTERFACE.md` says unknown).
- **Item flags**: the item flags word (D26) is stored, not applied to pool draws (0x8F would cull CCW; the winding convention is
  unverified). Pool draw state (no cull, depth ALWAYS, no write) is kept from before. The `0x006DDD20(a, 9, 0.0f)` material helper is skipped.

### First 3D draw (`gxm_draw3d.cpp`, `backend_draw3d`)

`CreateMeshProgram` / `DrawMeshIndexed` (non-virtual, raw pointers, so they work on the memory behind `CreateVertexBuffer` or any GPU
block): apply the packed render flags with `ClipYFlipped()`, bind the programs, `UploadUniformsForDraw`, stream 0, `sceGxmDraw`. The
self-test (own device, test programs written for it, `uniform float4 c[253]` read through the game's PC-path matrix registers c20 /
c25 / c29, material at c58 / c59, lights at c63..c66) runs five phases (`shipped`, `zero_to_w`, `yflip`, `vp_half`, `vp01`) with 86 probes
each compared with a window screenshot. `shipped`, `zero_to_w` and `vp_half` pass; `yflip` and `vp01` are expected to differ. Seven
probes that expect clipping in front of the near plane are reported as "known emulator difference": Vita3K draws geometry in front
of z = 0. The painted helipad marking (node `AE12FCB9`) is missing in Vita3K in the reference view `east` and half in
`south`; on the console it is whole in both views, with the Performance and the Original preset (2026-12-23), so this is an
emulator fault. In Vita3K it is whole up to camera yaw 1.460 and gone from 1.515. A triangle with a
corner between the eye and the near plane gets a wrong depth there.
The same marking (object `ACEC9875`) lies at all 19 camps. In the usual view from behind the car Vita3K leaves it out at Sand Dunes and
Crater Lake too, but draws it at Mount Rainier, where it is half the size. From 12.5 m behind it is there at all 19 (2026-12-28).
At CRATER OF THE MOON it is missing at the starting place in all three modes. There one corner is 0.12 m in front of the eye (near plane 1 m). Moving the
car confirms the rule in Vita3K: with that corner at -0.27 m the marking is whole, at 0.51 m gone, and with only the other corner in that range (0.02 m)
one of its two triangles is gone; at VALLEY 2, where it is whole, it goes when the car is 1.3 m farther back (corner at 0.38 m).
The host test pushes every item of the scene through the matrix writers and compares x, y, z' / w with a reference computed
from the D3D matrices only (1,294 checks). Run with `tools/run_vita3k.sh -a backend_draw3d -t 110`. Bugs it found, now fixed:
`SetLights` returned early for 0 lights and kept the previous ones; `Clear(depth)` wrote the D3D depth as clip z.

### Shader build (`gxm_shader_build.cpp`, `gxm_shader_cache.cpp`)

Described in `docs/SHADERS.md` section 11 (flow, cache format, numbers). Library API `include/fuelgx/shader_build.h`; sample
`backend_shaders`. `gameshader::Draw` (next subsection) is the first user of the built programs.

### Drawing with the translated game shaders (`gxm_drawgame.cpp`, `gxm_gamenames.cpp`, `backend_gameshader`)

Details, tables and coverage numbers are in `docs/SHADERS.md` section 12. `gameshader::Draw(DrawRequest)` binds a (vertex program,
pixel program, declaration) triple: the `SceGxmVertexProgram` is created per (program, declaration) from the 32 `D3DVERTEXELEMENT9`
arrays read from the original binary (attributes matched to the manifest by semantic and usage index), the fragment program comes from
`shaders::GetFragmentProgram`, uniforms go through `UploadUniformsForDraw` with the `0x00875DB0`-proven name table (62 distinct uniforms:
53 mapped, 9 mapped-no-data, 0 unmapped; all 1,085 single-colour pixel programs also declare `gAlphaTest` for D3D9 alpha testing), and
samplers are bound by name (30 distinct samplers, 30 mapped, 0 unmapped; default 2D / cube texture for unbound slots). For queued 3D
draws, `gameshader::DrawQueuedItem(QueueDrawInfo)` restores the item's snapshotted state blocks (`+0x58 + 4*slot`), builds `PassKey`
from the `0x38`-byte `EngineMesh` (`0x00773540` / `0x00854BC0`) and `QueueItem`, calls `SelectTechnique` (`0x00854FF0`), resolves all 8
material texture channels (`material + 0x9C + 4*slot`), light cookies (`sProjSpotMap0..2`), special bitmaps (`sRadiosityMap`,
`sGlobalCube`, `sLightBuffer`, `sBumpMap0..2`) and non-active render targets through `SlotForBitmap`, converts D3DCOLOR vertex buffers
once via `EnsureVertexBufferD3dColorSwapped`, marks buffer use (`NoteVertexBufferUse` / `NoteIndexBufferUse`), and draws all passes
inside `RunQueues`. **Observed on PS Vita hardware** (Wave H2, `backend_gameshader` `FBGS00001`, `docs/CONSOLE_TESTING.md`) and in Vita3K:
all **16 picture phases (`82 of 82` required probes and relative checks, `0` fail, `0` findings**, including exact symmetric CDRAM green
`(26,252,26)` / `(50,255,50)`, `alpha_test`, `queued_3d`, `skinned_mesh`, `pixel_omni` `float3` / `OmniLight` uniform array layout, and
`postfx` bloom + `ph_tonemapping` + stencil `150/150`) and **`3,922 of 3,922` coverage draws (`0` skipped, `0` GXM errors; `479` VS +
`3,794` PS alive)** after raising `SceGxmShaderPatcher` pools in `src/gxm_shader.cpp` from `512 KiB` (`0x805B0023` / `0x805B0024` USSE
exhaustion on hardware) to **`2 MiB` buffer / `2 MiB` Vertex USSE / `4 MiB` Fragment USSE**, plus `STEP 5` off-screen `sceGxmFinish`
SGX543MP4+ TBDR `discard` HSR profiling (`opaque_no_discard` `3.22 -> 3.97 ms` for `1..32` `960x544` layers vs `10.00 -> 30.32 ms` FTB /
`262.05 ms` BTF when `discard` is compiled in with `gAlphaTest.z == 0`).

**D3DCOLOR.** For a D3D9 `D3DDECLTYPE_D3DCOLOR` attribute the shader sees (r, g, b, a) from the bytes B, G, R, A (the engine's colours are
D3DCOLOR: `0x004ADA20` packs byte0 = B, byte2 = R). GXM has no attribute swizzle and delivers the bytes in memory order as (x, y, z, w).
The 2D path swizzles in its own vertex program (`.bgra`). The translated programs are shared between declarations (a `COLOR0` input is a
D3DCOLOR in declaration 25 and a float4 in declaration 7), so they cannot swizzle. `D3DTnL_VertexBuffer_Z` (`0x0084C1D0`) is created
with `FVF = 0` and knows neither stride nor declaration until drawn, so `gxm::EnsureVertexBufferD3dColorSwapped(vb, decl, stream)` tracks
converted element offsets on `VertexBufferImpl` (reset on every non-read-only `LockVertexBuffer`) and runs `SwapD3dColorElements` once
automatically before the first draw (`backend_gameshader` `queued_3d` verifies raw D3DCOLOR normals over 150 frames without double-swap).

### Operator probe (`gxm_uniform_probe_selftest.cpp`, `backend_uniprobe`)

Found while looking for the wrong material colour (below). One quad per tiny vertex program that writes registers of the `c` array
(set through `SetMaterial` / `AcquireStateBlock`) to the colour with one operator form, drawn next to a reference quad that holds the
expected colour as a literal; `tools/check_backend_uniprobe.py` compares the two pixels of one window capture. **Observed in Vita3K**
(35 probes: 24 match, 11 "unfixed" forms differ as documented): a call of `min`, `max`, `pow`, `step`, `fmod`, `lerp`, `smoothstep` or
`clamp` whose first argument or arguments are scalars and a later one is a float3 is compiled by SceShaccCg as the scalar overload with
the vector cut to its x component, and the scalar result is copied to all three channels: `min(1.0, float3(0.3, 0.6, 0.9))` comes out as
(0.3, 0.3, 0.3). With the scalar last (`min(v, s)`, `clamp(v, s, s)`, `lerp(v, v, s)`, `pow(v, s)`), with the scalar spelled out as a
float3, or with an exact-match user overload in front, the result is per channel. Uniform storage, array sizes and the `c` layout play
no part (a plain copy of c58 and c59, float4 madd into `.xyz`, the whole translated lighting expression: all correct). Whether the
front end of SceShaccCg or Vita3K's recompilation of its output is at fault cannot be told from the picture; the translator now avoids
the form (SHADERS.md section 2, "scalar-first intrinsics").

### Shader translator (`src/hlsl2cg`)

See `docs/TRANSLATOR.md`. Host-only comparison with the Python tool: identical on all 1,603 distinct texts (and on all 2,960 requests
including the manifest). Called by the shader build; on ARMv7-A it produced the exact same SHA-1 text as Python and host C++ for
**2,960 of 2,960** requests both **on physical PS Vita hardware** (`backend_shaders`, median `182.4 ms` at stock 333 MHz) and in Vita3K.

## What was observed for `backend_boot` (Vita3K v0.2.1 build 4709, firmware 3.74, Vulkan, macOS arm64)

`tools/run_vita3k.sh -a backend_boot`: `Initialize` returned true; `libshacccg.suprx` loaded from `ur0:/data`; the two
clear programs compiled (300 bytes of VP, 228 bytes of FP, no diagnostics); the device-level targets
were created (the 512 x 2048 F32_R shadow atlas now only at first use); 120 frames plus 150 hold frames ran with no `FAIL` line from the library; window screenshots show green
during phase 1 and yellow during the hold, matching the clear colours (macOS capture shifts saturated colours, so the
check is by channel dominance, see `tools/check_backend_boot.py`); the stub summary listed 4 stub functions entered
in the first runs; on the tree after the second wave (merged 2026-12-20) it lists 0 stub functions entered, because the cache hooks,
`GetQueuedItemCount` and `BuildShaderPrograms` are no longer stubs. `gxm_smoke`
steps 1 to 5 still pass and its host pixel check still passes after its set-up code moved into the library.

Not observed: any depth or stencil effect of `Clear` (the emulator shows no way to read them), speed, memory, anything
on a console, shutdown behaviour beyond the program reaching its `done` line, blend or colour-mask variants.

## Fill in next, in this order

Done: the 2D draw path, state blocks and uniform setters, the texture slot table, the first 3D mesh draw, the quad pool with record
draws and buffer Lock / rename, render targets / scenes / viewport / draw queue, the shader build with the memory-card cache, queued
drawing with the dynamic batch and deferred `Clear` (wave B3), draws with the translated game shaders (wave B3), wave B4 (`0x00875DB0`
uniform and sampler name table with 0 unmapped, `gAlphaTest` + `discard`, `gameshader::DrawQueuedItem`, D3DCOLOR buffer conversion,
`SlotForBitmap` / handle resolver / font / light cookies in `backend_engine`), Stage E1 (`0x008562C0` & `0x00878280` post-processing &
scene-copy pass chain + `gSampleOffsetWeight`, zero-stream fallback reaching `3,922 / 3,922` single-colour coverage, camera-driven
`SetupViewport`, 2 MiB LPDDR/CDRAM slab sub-allocator, `Virtual8/16/17/35/38/77`, `skinned_mesh` & `pixel_omni`), Stage E2 (retail `.DPC`
BigFile 2D `Bitmap_Z` / `Material_Z` / `Fonts_Z` in `backend_dpc` and 3D `Mesh_Z` / `SkinPc_Z` / `SurfacePc_Z` in `backend_dpc3d`), Stage
E3a/b/c (`GxmRenderer : RendererZBase` `0x3200`-byte direct inheritance, internal target handles, `Virtual48/49/51/52/102`,
`LIBVITA_Common`, `Console_Z` `.tsc` runner in `fuel_boot`), Stage E4a (`World_Z` / `Node_Z` / `Warp_Z` scene graph, `GenWorld_Z` /
`Binary_Z` 140 km terrain & `GwRoad_Z` road network, `Skel_Z` articulated vehicles + `MVehicle_G` physics + `CameraGame_G` chase camera),
Stage E4b (`WORLD/USA1.DPC` `+0x720` `StreamIndex_Z` / `SeadHandle_Z` / `WorldRef_Z` sector streaming, `DATAS/SHARED.DPC`
cross-archive texture & material linking, `MISSION_COURSE` & `EMD` race checkpoints + `Rtc_Z` cutscene camera, and `sceAudioOut` 48 kHz
`.wav` / `Sound_Z` audio mixer), Waves H1–H3 hardware bring-up (`15/15` samples on physical `PCH-2000`, `CaptureFrame` slot 101, `shadercache.pack`, `fo_*.gxp` non-`discard` opaque GXPs at ~59–60 fps stock clocks), and Stage E5 in Vita3K (`ContinentalRoadArchive` `11.61 MiB` dynamic `USA1` terrain/road streamer, 24h `DaylightManipulator_G` + `WeatherManager_G` + 4x4 radial-normal `Warp_Z` skybox & rain/dust particles, `79`-event `CareerCatalog` + `'FSV1'` `profile.sav` + interactive menus + `ViewportHUD`/`MapHUD` in `fuel_ingame` `28/28`):

1. **Vita3K-first gameplay & visual stages (Stages E6–E9, all closed, iterated in Vita3K before hardware Wave H4):**
   - **Stage E6:** Retail per-vehicle physics/livery/unlock specs (`Param/VehiclesParam.tsc`, `VehiclesDef.tsc`, `VehiclesUnlock.tsc`), multi-car AI opponents & hub traffic (`IAManipulator_G` `0x009AEC74`, `TrafficManipulator_G` `0x009C37BC`), and `CollideSEAD` / OBB vehicle & prop collision (`PhysicWorld_Z` `0x009C8EEC`).
   - **Stage E7:** `Navigator3dHUD` (`0x009A55BC`) 3D overhead GPS chevron ribbon, `StuntHUD` (`0x009AC16C`), all 7 race & `missChallenge.tsc` (`190`-challenge) modes, and `DATAS/PILOT.DPC` rider skinning on 2-wheelers.
   - **Stage E8:** Quad-pool tire dust / gravel / boost-flame particles (`FXParticlesDraw_G` `0x009AE794`), `FakeShadows_G` / `T15/T16` sun shadow-atlas pass, and menu-toggleable `0x008562C0` `RunPostFxChain` bloom + tonemapping + motion blur in `fuel_ingame`.
   - **Stage E9:** LOD1 vehicles with IK-mounted riders (E9a), retail `USA1` + `SHARED` world textures and `AutoMesh` props (E9b), localized 6-tab menus, chevrons and checkpoint gates (E9c).
2. **Smaller optional renderer leftovers (Vita3K / Wave H4 hardware)**: dynamic cube-map targets `T17 / T18` (`GetCubeMapZ` / `GetCubeMapMaterial`), real `Bitmap_Z` instances on target getters, engine object-set release in `Virtual5` / `Virtual106`, narrowing vertex `c[253]` per program, and Wave H4 physical `PCH-2000` validation of Stages E5–E9 once Vita3K iteration settles.
3. **Further `FUELDecompilation` x86 waves (only if wanted)**: ~95.3% of `libfuel.obj` x86 code bytes remain undecompiled.

## Unconfirmed conventions

Every point the four implementation notes marked as inferred, emulator-only or unknown. None is verified against the original
renderer's behaviour or a console.

2D draw path. Conventions now taken from the original's source (`CONVENTIONS_CHECK.md` D1 to D19, applied; Vita3K shows the result,
nothing is checked on a console): absolute pixel positions, z through the projection with the near-global clamp, depth test and write
on by default with the flag byte of `DrawQuad2D` selecting them, blend only for alpha < 1 or material flag 0x20, x2 colour, +0.5 line
placement, view-space points for slots 89 and 91, texture from the current material. Still inference:
- Vertex colour is D3DCOLOR (B, G, R, A in memory) with a `.bgra` swizzle in the 2D vertex program (decompiled: `0x004ADA20`,
  CONVENTIONS_CHECK); the earlier R, G, B, A layout is gone. For the game-shader path see "Drawing with the translated game shaders".
- The untextured variant assumes a white texture under the x2 modulation (the default bitmap's content is unknown, open question 1).
- Alpha test on ps_3_0 programs (original bit 5 / 6 rules) is not applied to the 2D path (CONVENTIONS_CHECK C7).
- Depth write and test of the 2D path were checked in Vita3K only through the flag-byte probe pairs.
- `DrawString` indexes glyphs by unsigned char (the original uses a signed char); the glyph table and font come from the owner.
- `Virtual77` is not derivable from the header (L4, not answerable).

State blocks and uniforms. Numbers are the item numbers used by `backend_draw3d`'s notes; "Vita3K" = observed there, nothing on a console:
1. **Clip z — answered on PS Vita hardware (Wave H1, 2026-12-21).** Default is `z' = 2z - w` (`ZClip::MinusWToW`; `SetClipFixup(false, false)` gives the old `[0, w]` form) with viewport z mapping 0.5 / 0.5 (`ViewportDepthTransform`). On physical `PCH-2000` (SGX543MP4+), `backend_draw3d` passes `shipped` **86/86** and `vp_half` **86/86** (`zero_to_w` 83/86 with 3 near-plane probes unclipped), proving GXM NDC near-plane clip space is **`[-w, w]`** (even the 7 near-plane probes Vita3K failed to clip were clipped cleanly on hardware). (`docs/CONVENTIONS_CHECK.md` S1 and C1 have the original's side.)
2. **y flip: none**, confirmed in Vita3K (upper half of NDC lands in the upper half of the screen, x not mirrored; the viewport
   `(480, 480, 272, -272)` reproduces the default). `ClipYFlipped()` feeds `ApplyRenderFlags` / `ApplyStencilState`.
3. **Half pixel: none**, confirmed in Vita3K (a quad with edges at 860.25 / 900.25 covers pixels 860..899; pixel centres at k + 0.5).
4. Field 0x220 (`MatInverse`) = inverse of the stored matrix: host test only, no program reads it.
5. Field 0x28C: integer divides `(float)(w28 / w2C)` as the original (zero divisor gives 0, a guard); host test only.
6. Light flags: renderer +0xD3C is not modelled; `gxm::SetLightFlagMode` selects the +0x3C / +0x2C source, default both switches 1 (CONVENTIONS_CHECK S6, writer of +0xD3C not found). `SetLights` itself runs (Omni[3], Omni[7] correct in Vita3K).
7. Stencil: partly confirmed in Vita3K (func / ref / REPLACE / EQUAL; two-sided: the D3D clockwise set acts on faces clockwise on screen, no
   y flip). The default is now two-sided (S7), unchanged in `backend_draw3d`. Z-fail DECR_WRAP, the swap under y flip were not tested.
8. Globals g1 = 0.02 (frame step) confirmed from `0x00688A20` and `EngineMain`. g2 starts at **0.0** by my x87 stack reading of `0x00688A20`; CONVENTIONS_CHECK S8 and the task text say -1.0 (the -1 is stored to 0xA7C91C / 0xA7C920). Disagreement recorded, not settled by a run; the default is one constant (`kDefaultGlobalG2`). Slot 7 vec4 0 is written once at start.
9. Renderer-sourced fields: +0x25C = {5000, 1, 0.5, 1} (original: constants set at target creation); +0x284 / +0x288 start from a = 0, b = 1, c = 6, d = 0, e = 0.95 and are rewritten by `SetupViewport`; +0x264 (post-process table) stays zero until a post-process pass exists.
10. The fragment block is persistent (the caller zero-inits it); the light list is the exception and is zeroed when the slots are invalid (S10). Invalid blocks give zero in the fragment block (a light slot without a light: Omni[11] black, seen); vertex register behaviour is by design, untested.
11. Slot 15 before any `SetMaterial` is zero: untested.
12. Engine records read through 32-bit pointers at the decompiled offsets: the code reads what such records hold on ARM32 (a made-up light set
    was read correctly); that the real engine objects have this layout is not checked.
13. Fragment uniform names (`gAlphaTest`, `Mtl`, `Omni`) are found by name in programs compiled by SceShaccCg (arrays keep their size). The
    translator's names are different (`gMaterial.*`, `gDLight.*`, ...; no translated pixel program names a `layout.h` field): open, the
    mapping table is missing (`SHADERS.md` 11.7).
14. The colour-correction vec4 is a stand-in: the original sets a gamma ramp, and GXM has none (open question 4). `colorCorrection_` starts at {0, 1, 1} (host-checked default, `backend_boot` STEP 1c).
15. Light texture binding in `SetLights`, the default light and the matrix-pointer second argument of `SetObjectMatrixEx` are done (host test or never run, see the table); the header still declares `int flag`.
Also in Vita3K: `float4 c[253]` as a global gives a default uniform buffer of 4,048 bytes and all of it is addressable by register index;
alpha test as `discard` works including the 8-bit threshold; `kCullCCW` = `SCE_GXM_CULL_CCW` needs no swap; the light direction sign is
`dot(DLIGHT_DIR, normal)`.

Render targets, viewport, queue (Vita3K only):
- Viewport signs (negative y scale), z range, tile-granular region clip, `scenesPerFrame = 8`, driver memory per render target (confirmed on hardware in Wave H1: `966,656` B for `960x544`, `409,600` B for `480x272`), off-screen -> back-buffer sync and `F32_R` `512x2048` shadow atlas (`backend_targets` 27/27 PASS on hardware).
- Depth load / store force flags are set but nothing reads depth after its scene, so their effect was not observed.
- Default queue capabilities (post-fx on, stencil on, occlusion off), frame-start colour clear off (`SetFrameClearColor`), overlap clear colour black:
  choices, the original reads device caps and globals not in the decompiled code.
- Shadow atlas colour F32_R with a separate depth surface; the clear quad has only a U8 program, so a colour clear of the atlas is not available.

Queued drawing (wave B3, Vita3K only): the segment key extras (texture slot, blend mode, 2D view snapshot, viewport index, target descriptor),
the choice of `frame % 3` buffer sets, the item flags word of pool items (not applied), pool draw state, and the object-set release in
`Virtual106` / the frame reset are inference or not modelled. The deferred-`Clear` order rests on the claim that a D3D `Clear` on the back
buffer is immediate; items that survive a frame because the engine did not call a frame reset are skipped with a log.

Translated game shaders (wave B3, Vita3K only): the name-to-field assignment of 45 uniforms and 11 samplers is inference from `VS_Const.h`,
`hlsl_const.h` and the pixel-record notes (the compiled programs prove only the names); stride of a stream = end of its last element
rounded up to 4 (the original takes it from the vertex buffer); a missing w of a float3 position fed to a float4 input is 1; whether GXM
pads `float3` array elements in the default uniform buffer and the transpose of D3D column matrices (implemented as one float3 per
element / transpose; `gLocalToWorldNormalMatrix` is drawn by 384 programs but no picture depends on it); the renderer words `+0xE38`,
`+0xE3A` and the three settings of `0x008560C0`; the six slot-32 post-process names; D3DCOLOR conversion by `SwapD3dColorElements`
(the byte order is from the source, the place where the engine adaptor converts is open).

Quad pool: record fields +0xC..+0x1C, whether callers pass world or screen space, vertex format id 0xF, the meaning of the bytes at renderer
+0xD20 / +0xD26 and slot 86's 0x18, the blend choice, three sets instead of two (whether the emulator hides a race), and the cap of 0x2000
records per reservation are inference or unknown.

Shader build (**observed on PS Vita hardware in Wave H2** and in Vita3K): stock 333 MHz Cortex-A9 median `182.4 ms` translate (`528.7 s`
sum across 2,960 requests) and `1,097.5 ms` `SceShaccCg -O2` compile (`VS 2,003.7 ms`, `PS 873.6 ms`, `2,409.6 s` sum across 1,584
programs), `14,844 KiB` (`~14.5 MiB`) peak newlib heap arena; `StartShaderCompileThread` worker + main-thread patcher registration
(`3.31 ms`) verified safe; patcher block sizes raised from `512 KiB` to **`2 MiB` buffer / `2 MiB` Vertex USSE / `4 MiB` Fragment USSE**
(`src/gxm_shader.cpp`) to fit all `479` VS + `3,794` PS variants on hardware without `0x805B0023`/`0x805B0024`; `CgIdentityTag()`
(`CRC32("ur0:/data/libshacccg.suprx" + 3407920)`) matches Vita3K so Mac-baked caches transfer byte-for-byte with `0` on-device compiles.
Still unknown: the meaning of `mask` and of the argument of `StartShaderCompileThread`.

Texture path (emulator results, console unknown unless stated):
- Swizzle order: y in the even bits, x in the odd bits (confirmed exact on PS Vita hardware in Wave H1 and in Vita3K).
- Mip layout (swizzled): level 0 first, levels back to back, tight; observed on hardware and in Vita3K for A8R8G8B8 and DXT1, 32 x 32, 6 levels.
- Cube face stride: tight size of the full mip chain to 1 x 1 whatever the mip count, rounded up to 2048 when
  large (340 bytes stay tight, 680 are rounded). Hardware (Wave H1) confirmed the offsets for 4-byte texels only, where the
  former rule of 1024 gives the same numbers; the 8-byte cases (`cubeF16*`) are checked in Vita3K only.
- Memory type for textures: `FUELGX_MEM_LPDDR` (uncached), video memory when less than 24 MiB of user memory are free (`gxm_texture.cpp`).
  Vertices and indices, too, when less than 8 MiB are (`gxm_memory.cpp`, `LeaveMain`): down to 8 MiB of video memory, 16 for textures. Quality in CR2, three
  loads in Vita3K: free main memory 8 / 6 / 6 MiB instead of 5 / 1 / 1, free video memory 21 MiB. `mainfull` in `perf.cfg`: N pretends that main memory is full
  from N MiB on, -1 switches the way into video memory off. What it costs or gains in time on the console is not measured.
- Released textures wait 250 ms and released vertices and indices some pictures before their memory is free. `GiveBackReleased` (`gxm_texture.cpp`) waits for
  the submit thread and the GPU instead and frees all at once: only at a jump, behind the black screen. `TakeGpuMemoryLow` gives the least that was free.
- **Wave H1 hardware findings (`PCH-2000`, SGX543MP4+):** `REPEAT`/`MIRROR` fail on `LINEAR_STRIDED` (clamping instead), so `TextureLayout::Auto` now swizzles all POT textures (making `MIRROR` work on both hardware and Vita3K) and uses `sceGxmTextureInitLinear` for NPOT 1-mip textures. Borderless slots sanitize `*_BORDER` (`4..7`) to `SCE_GXM_TEXTURE_ADDR_CLAMP` because swizzled SGX543MP4+ textures expect a prepended GXT border table before mip 0. Hardware `sceGxmTextureSetLodBias` (no-op in Vita3K) works on SGX543MP4+: `0..31` = level 0 (`31` neutral `0.0` bias), `32..63` = positive mip bias stepping smoothly across mip levels.
- Cube textures: min / mip filter and U / V address return `SCE_GXM_ERROR_UNSUPPORTED` in Vita3K; only mag filter applied.
- Code 13 (X8R8G8B8) alpha reads 1 only with the X byte 0; code 26 (L8) alpha reads 1.
- Maximum texture size 4096 is a guess (VITA_PORT.md figure); NPOT with mips or NPOT DXT is not supported.
- The deferral time of 250 ms before a released texture is freed is a guess for "up to about 3 queued frames".

Translator (`TRANSLATOR.md`): Vita run time and memory are estimates; the `#if` evaluator handles int64 only.

## Known issues

1. **Scene order against immediate draws.** The 2D draws, quad pool and batch are queued now, so the Renderer virtuals alone cannot open
   the back buffer scene before `RenderAndPresent`. What is still immediate: `Clear` inside an open scene, `DrawRectDepth`, the
   frame-clear quad at scene open, `gameshader::Draw`, the self-tests. If the caller itself opens the back buffer scene while off-screen
   items are queued, `RunQueues` ends it, runs the off-screen scenes and reopens; whether the colour drawn before survives is unknown
   (GXM has no colour load flag; nothing observed). The log line is `RunQueues: ending the open scene`; `tools/run_vita3k.sh` fails
   `backend_targets`, `backend_gameshader` and `backend_draw3d` if it appears. `backend_targets` draws a mixed frame (three off-screen
   targets, deferred clears, textured quads, a batch quad, a pool triangle on the back buffer) and the colours survive.
2. **Frame reset required.** The queue and the dynamic batch are emptied by `Virtual5` / `Virtual11`, not by `RenderAndPresent`. A caller
   that never calls one sees items that survive a frame skipped with a log.
3. **Back-end bitmap records.** The target getters return `TargetBitmap`, not the engine's bitmap type; the integration has to replace it.
4. **Fixed (an earlier wave)**: 2D inside a viewport rectangle (absolute pixels now), `BindFragmentTexture` on a target whose scene is open
   (refused and logged once per slot), and the const-cast update of target texture slots (`TextureSlotInitLinearStrided`).
   The quad pool's buffer frame counter now advances once per frame from `EndFrame` (`BuffersSetFrame`), not only when a pool or buffer
   virtual runs. The refusal and the frame-counter change were only exercised by the unchanged samples (`backend_quadpool`,
   `backend_targets`); no sample binds a target with its scene open.
5. **2D without handle data**: with no engine handle resolver, default material or default bitmap supplied, 2D draws are untextured
   (white texture assumed) and `DrawString` draws nothing.
6. **`SetupViewport` sizes**: a record with w or h <= 0 is the whole target; other cases of invalid rectangles are not handled.
7. **Shader build memory**: on physical PS Vita hardware (`backend_shaders`), newlib heap arena peaked at **`14,844 KiB` (`~14.5 MiB`,
   in-use `12,460 KiB`)** during compilation and **`12,652 KiB`** on cold cached boot (`LPDDR peak 4.4 MiB`, `CDRAM peak 14.5 MiB`).
8. **First-boot compile, `shadercache.pack`, & `kAlphaTestOff` opaque GXPs** (`CONSOLE_TESTING.md` Waves H2 & H3): full cold build of all 1,584 programs
   takes `~5,074 s` wall on stock 333 MHz Cortex-A9 (`692 s` in Vita3K; Vita3K caches are byte-compatible via FTP). Wave H3 added single-file
   `shadercache.pack` (`FXPK` v1, `4.08 MiB`, `src/gxm_shader_cache.cpp` & `tools/pack_shadercache.py`), cutting SD2Vita exFAT cache-blob I/O
   from **`167.52 s` -> `0.54 s` (`311x` faster)** and cold `BuildShaderPrograms(0xFFFF)` from **`230.94 s` -> `4.31–4.63 s` (`50x` faster)**.
   Wave H3 also implemented `shaders::GetOpaquePixelProgram` (`fo_*.gxp` non-`discard` opaque pixel variants selected automatically by
   `gameshader::Draw` when `flag::kAlphaTestOff` is set), raising stock-clock `fuel_ingame` from **`27.5–30.4 fps` (`32.8–36.9 ms`)** to
   **locked `~59–60 fps` (`16.82–16.99 ms` mean)** and `backend_gameshader` `postfx` from **`~21.5 fps` -> `~38.5 fps`**.
9. Stale files in the shader cache folder (old blobs after a format change, `.tmp` files, cached failure verdicts) are not cleaned up.
10. The vertex register array `c` is 253 vec4 in all 499 translated vertex programs: not narrowed.
11. **Scalar-first intrinsics** (found in wave B3, fixed in the translator): SceShaccCg miscompiles `min(s, v3)`, `max`, `pow`, `step`,
    `fmod`, `lerp`, `smoothstep`, `clamp` with leading scalar arguments (see "Operator probe"); the translator now emits exact-match
    overloads for every program that uses these words. The shader cache was rebuilt for it.
12. **Game-shader gaps** (updated Stage E1): alpha test, all 30 samplers, all 54 live uniforms (including `gSampleOffsetWeight` at `ps+0x264`; only the 8 dead `gOmni3/4` uniforms remain `mapped_no_data`), queued `EngineMesh` dispatch, automatic `VertexBuffer` D3DCOLOR conversion, the zero-stream default vertex-attribute fallback (**3,922 / 3,922** single-colour triples drawn, `0` skipped, `0` GXM errors), constant `for`-loop unrolling (`ph_hdrbloom` / `ph_motionblur`), RGBA `tex2Dproj` spotlight cookie lowering, and the `0x008562C0` / `0x00878280` post-process & scene-copy pass driver are now closed (`SHADERS.md` 12.1–12.8). Remaining: the 19 dropped two-colour pixel programs (`ENABLE_DEFERRED_RENDERING`, dropped by owner decision).
    Note on slot 15 (`FogConstant_Z`): `SetMaterial` sets `c[71].w = 1` for non-additive materials, and `mesh.vhl` evaluates
    `Fog(i.position)` on untransformed `i.position`, so non-identity `SetObjectMatrix` draws keep `c[70] = (0, 0, 0, 1)` (`1 - dot(pos, c[70]) = 0`)
    while world-space (`ObjectMatrix == Identity`) terrain/road draws apply a `camEye`-compensated plane via `ApplyWeatherTerrainHorizonFog`.
13. **Shutdown order & render-target slot protection**: `gameshader::Release` must run after `sceGxmFinish` and before the patcher is destroyed (`ReleaseAll` does it). `GxmRenderer::ReleaseTextureSlot` rejects slots owned by active render targets (`gxm::TargetOwnsTextureSlot`, e.g. `kTargetMain` `T03` slot `0`) so releasing a zero-initialized `EngineBitmap` record (`kOffSlot == 0`) can never tear down an off-screen target slot; `RunQueues` `doPostFxComposite` also sources `RunPostFxChain` from `kTargetScreenCopy` whenever `T03` was copied prior to `sortA == 3` 2D HUD draws.

## Open questions for the owner

From the first list, after `docs/CONVENTIONS_CHECK.md` (section 9 of that file has the disposition):

1. **Where the Vita obtains the engine data the draws read**: supply through `include/fuelgx/gxm_engine.h`: `SetEngineHandleResolver`
   (handle to object), `SetDefaultMaterial`, `SetDefaultBitmap`, `SetFont(material, glyphs256)`, `SetNearPlaneGlobal`,
   `SetViewportDerivedConstants`, `SetLightFlagMode`. Also the viewport record fields +0x54 / +0x58 and what the default bitmap holds (with
   the x2 modulation an all-white one doubles the vertex colour; the untextured 2D variant assumes white). Not done on this side: the
   bitmap load-state virtual (11) is not callable here, the per-shader texture index table `ps[0x164]` (first handle only) and the
   anisotropy / quality tables.
2. **Relation to `Renderer_Z`** (`INTERFACE.md` open question 7), still open.
3. **Clip-space conventions** (items 1 to 3 above): the original's side is known (`CONVENTIONS_CHECK.md` S1 to S3); the GXM side
   (near-plane clip range, `[0, w]` or `[-w, w]`) needs a console.
4. **Colour correction**: the formula and the pass are known; is a shader-side gamma ramp as the last pass acceptable?
5. **Translator first wiring** and **self-test in the library** (`FUELGX_SELFTEST` defaults to ON): the translator is wired in now (shader
   build); the question remains whether the Python tool stays the reference and whether the self-tests move out of the library before the
   game links it.
6. **Format codes 24 and 30**: does any shipped bitmap use them (`CONVENTIONS_CHECK.md` O4)? Which DDS formats occur?
7. **Shadow target size with `-HS`** (2048 x 8192) exceeds GXM's 4096 (`CONVENTIONS_CHECK.md` O6).
8. **Light flags**: does the engine write renderer +0xD3C, and which class do `0x0070B270` and `0x0070B440` belong to (O7)? Which of the 2x or 1x vertex
   colour conventions do the engine's UI colours assume (O9)?
9. **Header updates** (applied in wave B4 where non-breaking):
   - All comments in `renderer.h` (slots 7, 36, 87, 89, 91, 92, 93, 94, 95, `Vertex2D`, `EngineBitmap`, `EngineMaterial`), the 32-bit
     non-virtual `SetObjectMatrixEx(const Mat4&, const Mat4*)` overload, `layout.h` `0x00875DB0` uniform annotations and `kTextureInputs`
     sampler names, and `EngineMesh` / `QueueItem` context in `gxm_targets.h` are now applied while keeping the vtable signatures intact.
   - Optional breaking virtual renames (`Virtual92` -> `ReserveDynamicVertices`, `Virtual93` -> `SetStripJoinMode`, `Virtual87` ->
     `DispatchQueueItem`, changing virtual slot 36's parameter type from `int32_t` to `const Mat4*`) remain deferred unless requested.
10. **g2 initial value**: CONVENTIONS_CHECK S8 and the task text say -1.0; the disassembly of `0x00688A20` read by me gives 0.0. Which is right
    decides `kDefaultGlobalG2`.
11. **D3DCOLOR buffer conversion** (answered in wave B4): `D3DTnL_VertexBuffer_Z` (`0x0084C1D0`) has `FVF = 0` and knows neither stride
    nor declaration at `Unlock`; `EnsureVertexBufferD3dColorSwapped` converts D3DCOLOR elements once on first draw and resets on
    non-read-only `LockVertexBuffer`.
12. **Engine settings for program selection**: the renderer settings `+0x3C5D8/DC/E0` that `0x008560C0` reads (taken as 0; `+0xE38` /
    `+0xE3A` now come from `QueueItem` `+0x0C` / `+0x0E`, and all 30 sampler inputs are proven from `0x00875DB0`).
13. **Console runs**: **closed across Waves H1, H2 & H3** (`15/15` samples verified on physical PS Vita hardware at stock `333 MHz` ARM /
    `111 MHz` SGX543MP4+ defaults with `0` core dumps; see `CONSOLE_TESTING.md`).

Questions that no longer exist: the source of the unknown globals g1, g2 and of the renderer-object fields +0x25C, +0x264, +0x284, +0x288
(answered in `CONVENTIONS_CHECK.md` S8, S9; 0x264 only partly), and "where does the engine create textures".
