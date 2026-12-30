# Renderer interface (design draft)

Portable form of the `Renderer_Z` virtuals for the GXM back end. The C++ header is
`include/fuelgx/renderer.h`. Nothing here has been linked or run; every statement about behaviour is a reading
of the decompiled source in `FUELDecompilation/LIBPC_TNL/D3DTnL_Renderer_*.cpp` and of
`fuel-tools/docs/RENDERER_NOTES.md`. "Established" below means the purpose is visible in the decompiled body
or in the notes. "Inference" means a reading of that body that was not checked another way. "Unknown" means
the purpose could not be read, and the method is named `Virtual<slot>`.

## What "86" means

- `Renderer_Z` (`Engine/Includes/Renderer_Z.h`) declares 109 virtual slots, 0..108.
- `D3D_Renderer_Z` adds slots 109..114 and overrides 85 of the base slots, 91 definitions in all.
- Five of those 91 are one-line overrides in `OffRoad/trivial.cpp` (slots 41, 75, 105, 107, 108). The other
  86 are the ones `RENDERER_NOTES.md` counts. The table lists all 91; the five thunks are marked.
- 24 base slots are not overridden by `D3D_Renderer_Z` (list after the table). They run engine-side code in
  `Renderer_Z` and are not part of the back-end interface as far as the sources show.

Counts: of the 86, 79 are kept as methods (this includes the destructor), 7 are dropped, and all 5 thunks are
dropped (12 dropped rows in total). 21 of the 79 kept methods have an unknown purpose and are named
`Virtual<slot>`.

The "Size" column is the byte size from the batch files of `fuel-tools`; `?` means the address is not in any
batch file (not measured). The "Original signature" column is the declaration in `D3DTnL_Renderer_Z.h`; the
return type comes first and the arguments follow in parentheses.

## Table

| Slot | Address | Size | Original signature (as decompiled) | New method | Group | Confidence |
|---|---|---|---|---|---|---|
| 0 | 0x008362D0 | 30 | `void * (int)` | `~Renderer()` | device / life cycle | established |
| 2 | 0x00836EC0 | 188 | `void ()` | `Shutdown` | device / life cycle | established |
| 4 | 0x008521B0 | 324 | `void ()` | dropped: hot-reload polling of file-backed resource banks (compares file times, reloads stale entries); development feature, not needed on the Vita | device / life cycle | established |
| 5 | 0x00858AC0 | ? | `void ()` | `Virtual5` | device / life cycle | unknown |
| 6 | 0x00858AE0 | 75 | `void (float)` | `RenderAndPresent` | device / life cycle | inference |
| 7 | 0x00843100 | 1673 | `void (int, float)` | `SetupViewport` | draw | established |
| 8 | 0x008430D0 | 34 | `void (float)` | `Virtual8` | state | unknown |
| 11 | 0x00858B30 | ? | `void ()` | `Virtual11` | device / life cycle | unknown |
| 12 | 0x008385D0 | 149 | `char ()` | `TrimPools` | device / life cycle | established |
| 14 | 0x0084FC80 | 133 | `void (int)` | `Virtual14` | draw | unknown |
| 16 | 0x00843840 | 65 | `void (float *, float *, float *, float *, float *)` | `Virtual16` | state | unknown |
| 17 | 0x00843890 | 101 | `char (int, int, int, int, int, int)` | `Virtual17` | state | unknown |
| 18 | 0x00843A00 | 371 | `void (float, float, float)` | `SetColorCorrection` | state | established |
| 19 | 0x00839CD0 | 46 | `void (int)` | `SetColorCorrectionA` | state | established |
| 20 | 0x00839CA0 | 46 | `void (float)` | `SetColorCorrectionB` | state | established |
| 21 | 0x00839C70 | 46 | `void (int)` | `SetColorCorrectionC` | state | established |
| 23 | 0x00839C60 | ? | `float ()` | `GetColorCorrectionA` | state | established |
| 24 | 0x00839C50 | 7 | `float ()` | `GetColorCorrectionB` | state | established |
| 25 | 0x00839C40 | 7 | `float ()` | `GetColorCorrectionC` | state | established |
| 29 | 0x0084F5A0 | 136 | `int (int, int)` | `EnqueueDrawItem` | draw | inference |
| 30 | 0x0084F750 | 545 | `void ()` | `Virtual30` | draw | unknown |
| 31 | 0x0084F580 | ? | `int ()` | `GetQueuedItemCount` | draw | inference |
| 32 | 0x0084FB60 | 114 | `void (int, int, int, int, int, int, int, int)` | `Clear` | draw | established |
| 33 | 0x0084F980 | 29 | `void (int)` | `SetProjectionMatrix` | state | established |
| 34 | 0x0084FA20 | 175 | `void (int)` | `SetViewMatrix` | state | inference |
| 35 | 0x0084F9A0 | 124 | `void (int, int)` | `Virtual35` | state | unknown |
| 36 | 0x0084FAD0 | 129 | `void (int, int)` | `SetObjectMatrixEx` | state | inference |
| 37 | 0x00839C20 | 20 | `void (int)` | `SetObjectMatrix` | state | established |
| 38 | 0x0084EC10 | 40 | `void (int)` | `Virtual38` | state | unknown |
| 39 | 0x0084F1C0 | 116 | `void (int)` | `SetLights` | state | inference |
| 40 | 0x00839BD0 | 72 | `int (int)` | `AcquireStateBlock` | state | established |
| 41 | 0x00856220 | ? | `void (int, int)` | dropped: empty override (`ret`) in `OffRoad/trivial.cpp` (trivial override) | state | established |
| 42 | 0x00856230 | 133 | `void (int)` | `ReleaseOverlappingStateBlocks` | state | established |
| 43 | 0x0084F470 | 261 | `void (int)` | `SetMaterial` | state | established |
| 46 | 0x00837660 | 411 | `int (int)` | `GetShadowSliceTarget` | render targets | established |
| 47 | 0x00837830 | 267 | `int (int)` | `GetShadowSliceZBuffer` | render targets | established |
| 48 | 0x00837800 | 42 | `int (int)` | `Virtual48` | render targets | unknown |
| 49 | 0x00837940 | 13 | `int (int)` | `Virtual49` | render targets | unknown |
| 50 | 0x00837950 | 225 | `int (int)` | `GetCubeMapZ` | render targets | established |
| 51 | 0x00837A40 | 50 | `int (int)` | `Virtual51` | render targets | unknown |
| 52 | 0x00837A80 | 49 | `int ()` | `Virtual52` | render targets | unknown |
| 53 | 0x00837AC0 | 387 | `int ()` | `GetCubeMapMaterial` | render targets | established |
| 54 | 0x00837CE0 | 381 | `int ()` | `GetGBufferBitmap` | render targets | established |
| 55 | 0x00837C80 | 38 | `int ()` | `FindGBufferMaterial` | render targets | inference |
| 56 | 0x00837FE0 | 381 | `int ()` | `GetZBufferBitmap` | render targets | established |
| 57 | 0x00837C50 | 38 | `int ()` | `FindZBufferMaterial` | render targets | inference |
| 58 | 0x00837E60 | 381 | `int ()` | `GetLightBufferBitmap` | render targets | established |
| 59 | 0x00837CB0 | 38 | `int ()` | `FindLightBufferMaterial` | render targets | inference |
| 61 | 0x0084D250 | 128 | `void (int)` | `ReleaseTextureSlot` | textures | established |
| 64 | 0x0084C1D0 | 125 | `int (int, int)` | `CreateVertexBuffer` | buffers | established |
| 65 | 0x0084C270 | 127 | `int (int, int)` | `CreateIndexBuffer` | buffers | established |
| 66 | 0x0084C250 | 26 | `void (int)` | `DestroyVertexBuffer` | buffers | established |
| 67 | 0x0084C2F0 | 26 | `void (int)` | `DestroyIndexBuffer` | buffers | established |
| 68 | 0x0086C990 | 556 | `float (int)` | `BuildShaderPrograms` | device / life cycle | inference |
| 70 | 0x0086C840 | 182 | `char (int)` | `StartShaderCompileThread` | device / life cycle | established |
| 75 | 0x0086FE50 | ? | `int ()` | dropped: returns 0, same as the base class; no state (trivial override) | device / life cycle | established |
| 76 | 0x0086FE70 | 5 | `float (int)` | dropped: returns 0.0 and ignores its argument; no state | device / life cycle | established |
| 77 | 0x00836F80 | 56 | `void ()` | `Virtual77` | text | unknown |
| 81 | 0x00850090 | 42 | `int (int, int, int, int)` | `ReserveRecords` | draw | inference |
| 82 | 0x008500C0 | 20 | `void (int)` | `CommitRecords` | draw | inference |
| 83 | 0x008500E0 | 248 | `void (int, int, int)` | `DrawTriangleRecords` | draw | established |
| 84 | 0x00850D30 | 565 | `void (int, int, int, float)` | `DrawStrip2D` | draw | established |
| 85 | 0x008501E0 | 124 | `void (int, int, int)` | `DrawStripRecords` | draw | established |
| 86 | 0x00850260 | 124 | `void (int, int, int)` | `DrawStripRecords2` | draw | established |
| 87 | 0x0084F630 | 34 | `void * ()` | `Virtual87` | draw | unknown |
| 88 | 0x00851250 | 381 | `void (int, int, int, float)` | `DrawLine2D` | draw | established |
| 89 | 0x00851400 | 469 | `void (int, int, int, int, int)` | `DrawLineProjected` | draw | established |
| 91 | 0x008515E0 | 472 | `void (int, int, int, int)` | `DrawCrossMarker` | draw | established |
| 92 | 0x008517C0 | 154 | `int (int, int, int, int, int)` | `Virtual92` | draw | unknown |
| 93 | 0x00851860 | 23 | `void (int, int)` | `Virtual93` | draw | unknown |
| 94 | 0x008508D0 | 583 | `void (int, int, int, float, float, int)` | `DrawQuad2D` | draw | established |
| 95 | 0x008505F0 | 726 | `void (int, int, int, int, int, int, float, int)` | `DrawQuadRect` | draw | established |
| 96 | 0x00850B20 | 525 | `void (int, int, int, int, float)` | `DrawTriangle2D` | draw | established |
| 97 | 0x00850F70 | 722 | `void (int, int, int, float)` | `DrawFan2D` | draw | established |
| 98 | 0x00854230 | 971 | `void (int, int, int, int, int, int)` | `DrawString` | text | established |
| 99 | 0x00839BC0 | 14 | `int (int, int, int, bool, int)` | `OptimizeVertices` | buffers | established |
| 100 | 0x00839BB0 | 14 | `HRESULT (void *, DWORD, DWORD, BYTE, DWORD *)` | `OptimizeFaces` | buffers | established |
| 101 | 0x00854600 | 1106 | `char (int, int, int, int, int)` | `CaptureFrame` | capture | established |
| 102 | 0x00843B80 | 13 | `void (int)` | `Virtual102` | capture | unknown |
| 103 | 0x00854A60 | 166 | `void (int, int)` | dropped: starts AVI capture (AVI writer at +0x3CE68, Video for Windows); not needed | capture | established |
| 104 | 0x00854B10 | 69 | `void ()` | dropped: stops AVI capture; not needed | capture | established |
| 105 | 0x00843790 | ? | `void ()` | dropped: trivial.cpp override that only calls the base implementation (trivial override) | device / life cycle | established |
| 106 | 0x008437A0 | 151 | `void ()` | `Virtual106` | device / life cycle | unknown |
| 107 | 0x00843BC0 | ? | `int (int, int, int)` | dropped: trivial.cpp override, returns 0 (trivial override) | device / life cycle | established |
| 108 | 0x00843BD0 | ? | `void (int, int, int, int)` | dropped: trivial.cpp override, empty (trivial override) | device / life cycle | established |
| 109 | 0x00836840 | 1650 | `bool (int, int, int, bool)` | `Initialize` | device / life cycle | established |
| 110 | 0x0086E110 | 127 | `char ()` | dropped: D3D device `Reset` with the saved present parameters (display-mode switch); D3D specific | device / life cycle | established |
| 111 | 0x0086E190 | 112 | `bool ()` | dropped: D3D device `Reset` (other direction of the mode switch); D3D specific | device / life cycle | established |
| 112 | 0x0086E0D0 | 64 | `void ()` | dropped: chooses between slots 110 and 111; D3D specific | device / life cycle | established |
| 113 | 0x00839BA0 | 13 | `void (int)` | `Virtual113` | device / life cycle | unknown |
| 114 | 0x00839B90 | 7 | `int ()` | `Virtual114` | device / life cycle | unknown |

### Base slots that `D3D_Renderer_Z` does not override

These have no D3D override and so no back-end behaviour. Addresses are the base-class addresses given in
`Renderer_Z.h`; the header has no address for some. Not analysed here.

| Slot | Base address | Base signature |
|---|---|---|
| 1 | 0x00651470 | `void ()` |
| 3 | none in header | `void ()` |
| 9 | none in header | `void ()` |
| 10 | none in header | `void (int)` |
| 13 | none in header | `void (int)` |
| 15 | 0x00651560 | `void ()` |
| 22 | 0x00658C00 | `void ()` |
| 26 | none in header | `void * ()` |
| 27 | none in header | `void (int, int)` |
| 28 | 0x00658F60 | `void ()` |
| 44 | 0x00658AA0 | `void ()` |
| 45 | 0x00658A50 | `void ()` |
| 60 | 0x00652B00 | `void ()` |
| 62 | 0x00658940 | `void ()` |
| 63 | 0x00658930 | `void ()` |
| 69 | 0x00652AD0 | `void ()` |
| 71 | 0x00657200 | `void ()` |
| 72 | 0x00657230 | `void ()` |
| 73 | 0x006588C0 | `void ()` |
| 74 | 0x00658840 | `void ()` |
| 78 | 0x006587F0 | `void ()` |
| 79 | 0x00657260 | `void ()` |
| 80 | 0x006573F0 | `void ()` |
| 90 | none in header | `void (int)` |
## What the engine side expects of the back end

Everything in this section is read from the decompiled bodies. Where it is a guess it says so.

**Object model.** The engine holds one renderer object and calls it through the vtable. The decompiled
virtuals read engine-owned fields of that object (viewport records at `+4 + 0x22C * i`, the current material at
`+0xD30`, flags at `+0x110C`, and so on). Those fields belong to `Renderer_Z`, not to the back end. How the
Vita class relates to `Renderer_Z` (subclass of it, or a replacement under it) is open question 7.

**Handle and pointer types.**

- Engine objects (bitmaps, materials, fonts, cameras) are reached through a handle table (global `0x00A7C088`):
  a 32-bit handle is `(index << 8) | generation byte`, and the lookup compares the generation byte
  (visible in slots 17, 48, 51, 55, 57, 59, 98). The slots that return `int` for such an object return the
  resolved object pointer. In the header these are `EngineBitmap*`, `EngineMaterial*`, `EngineObject*`.
- Vertex and index buffers are wrapper records from pools (`VertexBuffer*`, `IndexBuffer*`). The wrapper has
  its own virtual `Lock` and `Unlock` and a destructor virtual (slot 0), which are not renderer virtuals.
- Texture slots are 16-bit ids; `0xFFFF` means none (slot 61).
- State slots are numbered 0..35. `AcquireStateBlock(slot)` returns raw memory that the engine fills by field
  offset (`RENDERER_NOTES.md`, "Vertex-shader constants and the state slots").
- The decompiled `int` arguments are 32-bit values in the original. Pointers are 4 bytes on the Vita as well,
  but the header uses real pointer types. Five arguments are float bit patterns held in `int`
  (slots 19, 21, 32 argument 6, 91 argument 3, 98 argument 4). The header declares them as `float`.

**Ownership.**

- Buffers: the engine owns the contents. The back end owns the device-side memory behind the wrapper. Create
  and destroy are paired; destroy ignores null. Flags are `BufferFlags` in the header (decoded from slots 64 and
  65). Index buffers are 16-bit only (slot 65 uses `D3DFMT_INDEX16`).
- Textures: the engine bitmap holds the pixels. The back end creates the GPU texture on first bind and
  releases it in `ReleaseTextureSlot`. Slot 61 releases a slot; who calls it, and when, is not read here
  (inference: when the bitmap is freed, because the bitmap stores its slot index at `+0x10`).
- Pixels returned by `CaptureFrame`: allocated with `malloc` by the back end, freed with `free` by the caller.
- State blocks: pool memory owned by the back end, valid until the frame queues are reset (inference from
  slots 5, 11 and 106, which call the reset helper 0x00858B50 or reset the batch and the queued items).
- Named render-target bitmaps (slots 46..59): created on first use by the back end's function, owned by the
  engine's resource manager, resized to the current resolution.

**Ordering (inference, from the call structure only).**

1. `Initialize` once, `Shutdown` before destruction.
2. Per viewport, `SetupViewport(i, dt)`. It sets the viewport rectangle, may clear it, and fills the viewport
   and camera state blocks and the projection and view matrices.
3. State: `AcquireStateBlock` plus direct writes, `SetProjectionMatrix`, `SetViewMatrix`, `SetObjectMatrix`,
   `SetLights`, `SetMaterial`. `SetMaterial` sets the "current material" that the immediate draw calls
   (slots 81..98) read. `DrawString` selects the font as the current material and puts the previous one back.
4. Draw: either queued items (`EnqueueDrawItem`, consumed later) or immediate geometry
   (`DrawLine2D`, `DrawQuad2D`, `DrawString`, the record functions). The immediate calls only append to the
   dynamic batch (`+0x3EAA0`, 0x18-byte vertices) or the quad pool (`+0x3EB00`, 0x28-byte records); none of
   them calls Direct3D itself.
5. `RenderAndPresent` runs the whole frame: sort and draw the queued items, flush the batches, end the scene and
   present. The queue is double buffered on the byte at `+0x10C8` (slot 6 flips it around the call).
6. The frame queues are reset by slots 5, 11 and 106 (their exact roles are open).
7. Queue and batch memory is internal to the back end in the original. The sizes seen: quad pool buffers
   0x50000 bytes, dynamic batch buffers 0xC0000 bytes with 0x8000 vertices per lock
   (`RENDERER_NOTES.md`, "Geometry").

**Threading.** A critical section guards the texture slot table and the frame reset, and `StartShaderCompileThread`
starts a worker thread that runs `BuildShaderPrograms`-style loading (inference for the second part). GXM
contexts are not thread-safe (`VITA_PORT.md`).

**Things the back end must provide that are not virtuals of this class.** Texture upload and bind
(`0x0084CBD0`, `0x0084CA80`, `0x0084CB80`), the draw loop (`0x00854D50`, `0x00854BC0`, called from
`0x00858E60`), the pass binding (`0x00855300`) and the state uploads (`0x00825960`, slot objects' virtual 1).
They sit behind `RenderAndPresent` and `EnqueueDrawItem`. They are described in `RENDERER_NOTES.md` and
`VITA_PORT.md`, not in this interface.

## Open questions

1. **Texture creation and binding have no virtual.** Textures are created from engine bitmaps while a pass is
   bound (`0x0084CBD0`, format codes in `RENDERER_NOTES.md`). The back end needs an entry point of its own for
   "bitmap to GPU texture". The texture formats and sampler state belong in `formats.h`; this header only
   has `ReleaseTextureSlot`. Handle type for that entry point is not chosen (use a `uint32_t` slot id as in
   slot 61).
2. **Queue item and mesh layout.** `EnqueueDrawItem(mesh, a2)` takes a pointer whose meaning is
   inferred from `0x00854FF0` (mesh word `+0x12` is the vertex-format id, mesh `+8` an optional set-up object).
   The 0x110-byte item layout, and what `a2` (byte at `+0xD25`) selects, were not read. `Virtual14` and
   `Virtual30` also queue items.
3. **State block layout.** `AcquireStateBlock` hands out memory that the engine writes by offset. The block
   layouts are in `layout.h`; the interface assumes one `void*` per slot. Whether blocks of
   slot 20 and 33..35 (no pool class) must exist is open (`RENDERER_NOTES.md`).
4. **Clear flags.** Slot 32 passes flags to `ClearConstant_Z`, which calls the Direct3D `Clear`, so the values
   are `D3DCLEAR` bits (1 target, 2 depth, 4 stencil). Slot 7 calls it with 5 but its comment says "colour and
   depth". One of the two readings is wrong; unresolved. Also the colour pointer: four floats (assumed, 0x00A064C8
   in slot 7 is a global the body does not show).
5. **Vertex flag byte.** Slots 89, 91, 94, 95, 98 take a byte that selects vertex flags 3 or 0 (`fmt = flag ? 3 : 0 | 0xC`).
   Its meaning (blending mode, depth test, or a vertex-format choice) is not established, and neither is which
   shader technique the immediate calls use. The record layout `QuadVertexRecord` (40 bytes) is not established
   either, apart from a float at `+0x1C` that is compared with 1.0.
6. **Buffer wrapper interface.** Lock and Unlock are virtuals of the wrapper (not of the renderer). The Vita
   mapping (ring buffers in mapped memory, per `VITA_PORT.md`) changes what Lock returns. The interface needs
   a `VertexBuffer` and `IndexBuffer` class declaration; their vtables are at 0x009D89BC and 0x009D89D8 and were
   not read for this design.
7. **Relation to `Renderer_Z`.** `SetupViewport`, `RenderAndPresent`, `Virtual8`, `Virtual77`, `SetMaterial`
   (null case) call or fall back to base-class slots. Whether `fuelgx::Renderer` replaces
   `Renderer_Z` or sits under it, and how the 24 non-overridden slots reach it, is open. The base fields
   (viewport records, material at `+0xD30`, flags) are read by the back-end code.
8. **Roles of slots 5, 11, 106 and 113/114.** Three different frame-queue resets and an int accessor pair with
   no visible reader. The field behind 113/114 (+0x37D4) is the multisample type (0x00836840 copies it into the
   present parameters; 0x00836600 clears it when HDR is usable; `RENDER_GRAPH.md` 1.1), so they are probably
   set / get multisample type (inference). The names `Virtual5`, `Virtual11`, `Virtual106`, `Virtual113`,
   `Virtual114` stay until a caller is found.
9. **Scope of shader queue slots.** `BuildShaderPrograms` and `StartShaderCompileThread` are the natural hooks
   for run-time Cg compilation, but the meaning of the 16-bit mask (pass-kind bits?) and of the float result
   (progress) is read only from one body.
10. **`OptimizeVertices` and `OptimizeFaces`.** The engine may use the output remap. An identity permutation
    is an inference; no caller was read.

## Not checked

- No caller of any of the 86 virtuals was read (the engine-side files are mostly not decompiled).
- Slot bodies were read at the level of the decompiled C++; none was compared against disassembly in this task.
- `D3D_Renderer_Z` slots 5, 11 and 106 may do more than the helper comments say.

## Roads and camps on the small map

0x0049F9B0 collects the roads round the vehicle and 0x004A3750 draws them in three passes. Colour and width go by the class of the
road, not by what has been discovered:

| Class | Colour | Width (0x0049EFE0) |
|---|---|---|
| 14 gulch | blue | 15 |
| 0 to 3 hidden trails | a tenth of the orange, alpha .4 | 10 |
| 4, 5 trails | orange | 15 |
| 6 to 9, 13, 16, 20 earth roads and tracks | orange | 25 |
| 10 to 12, 15, 17, 19 made roads, race track, bridge, runway | white | 35 |
| 18 highway | white | 50 |

White are the classes with 0 at +0xB4 of the table that 0x006F24A0 fills. Until 2026-12-28 the port drew 10, 18 and 19 orange and 17 blue, 4 and 5 too wide
and 18 too narrow.

In free ride the emblem of every camp is on the map, visited or not (0x004AB220). The port had only that of the camp one started from. It
draws the nearest, no two are in reach at once. The original fades it over half a second when a race begins or ends; the port switches it.

## GPS route

One route serves the green line on the small map (PC captures `race_go`, `race_hud`) and the chevrons above the road.
Read in the code:

**Who makes it.** The small map's object (0x0049E980 returns it, vtable 0x009AB75C) holds up to 30 points, 10 m apart
(+0x184 count, +0x188), so 300 m. 0x004A2250 makes them again at every update of the map. (0x00622240 is not the GPS, as
stated here before, but a virtual of `IAOnroadFollower_G`, vtable 0x009C4F0C. `GPSMgr_G` itself was not traced.)

**In a race** it is the track of the computer drivers: the chain of `IAPathBlockManager` (world +0x3344) that belongs to
the player's race state (0x005C0DF0, 0x00628330, 0x00627590), cost class 6, without short cuts: from gate to gate over
roads and trails, or the spline of a circuit. It is made once per race. The place on it moves with the vehicle
(0x005C1D40, 0x00628750): looked for near the last place, in the neighbouring pieces when more than 30 m off, and never
past the player's next gate. The points themselves go on past the gate, through the next legs (0x006291F0), over the laps
to the finish. Beside a gate that was not driven through (0x00623A80) they lead straight back to it and end there. The
small map also marks the roads of the whole race (0x0049F9B0, 0x0062C6E0), for a circuit its spline (0x004A1BD0).

**In free ride** there is a route only to a target pinned on the map; without one there are neither line nor chevrons
(0x004A291B). The way goes over the roads by plain length (0x006D7E70); both ends look for a road within 1000, 2001, 3002
and 4003 m (0x006D4250). A target over 2000 m away gets a point on the way first. It is made again when the target moves
more than 10 m; the target goes out within 20 m of it.

**More than 10 m off the route** (circuits: straight on from the nearest point, none of this):

- a road within 50 m (and not further than the track + 5 m): the way over the roads to the gate, if it is not longer than
  1.2 x the straight line from the track to the gate + 1.5 x the distance off the track (0x006D8E20), then on along the track;
- else a point further along the route, up to the gate: up to 30 of them, a quarter of the distance apart (10 to 100 m),
  each step on worth half its length, and only where the vehicle can go straight: no climb over 10 m in 10 m, no water
  (0x004A1F30). If none can be reached, the nearest point.

**The chevrons** (0x004BC0A0) run along a line of their own: it begins 25 m straight ahead of the vehicle; if the point
35 m along the route lies more than 0.1 rad to the side, five points turn from there to it; then the route every 10 m, the
first four points drawn 0.8, 0.6, 0.4 and 0.2 of the way towards that beginning. If the point at 35 m is 200 m or more from the
vehicle, nothing shows.

**The switch** is one byte, world (`[0x00A7C094]`) +0x33F3: the "GPS" row of Options > Display (rows 0x00A6642C,
handler 0x00495390) and the toggle button (0x004445C0, W on the keyboard) write it. 0x00A6536E is the run-time hide
switch (1 = hidden), set by the script command `SetGPS3DVisibleState` (0x0054C370). The script command
`SetHudsVisibleState` (0x0054C2E0), when it switches the HUD on, passes +0x33F3 on to it. So with GPS "No" a race shows
neither compass nor arrows (`race_go`, `race_hud`: the captures were made with "No", `options_display`), while free ride
right after loading still shows the compass (`freeride_hud`), the switch not having been applied yet. The port does the
same (`HudCompassShown`). A factory value was not found: no initialising write of +0x33F3 is in the code. The port
starts with it on, for a new profile and for a save from before the option. Afterwards a save keeps what the player chose: the row
in the options, or Circle while driving, which switches compass and chevrons off and on and saves at once.

**With GPS "Yes"** (PC, 2026-12-24, career race "The Leap of Faith"): the compass with the gate's letter and a red beam
under it, and chevrons above the road: flat along the route, half transparent red with a pale core, a shallow V, five or
six of them getting smaller towards the gate, the nearest about 5 to 10 % of the picture wide. The arrows beside the
compass and free ride with a target were not captured. The gate's badge is `MAP_CHECKPOINT_ICON` ("C"), the finish's
`MAP_FINISH_ICON` ("F"), 32 of 1280 on the compass and 15 on the small map; a pinned target keeps the yellow ring.

Read in the code (0x004BC0A0, the route follower, and 0x004BBBA0, its sprite emitter):

- picture: effect 0x15 of the table at 0x00A66C24, `FX_GPS_ARROW` (material 0x41C7296E). The index is taken as counted
  from 0, as the navigator line's 0x1D (`FX_NAVIGATOR3D_LINE`) is. `FX_GPS_ARROW2` is not used here;
- the route is lifted 7.5 m above the road (0x004BC355);
- the emitter has room for 16 particles (+0x50, +0x168); the values 2.25 (+0x100), 0.01 (+0x78), 0.1 to 0.3 (+0x10C)
  and 1.0 (+0x160) are set, their fields were not identified.

Not read: the size of a chevron in the code, how fast they run along the line, fading, the colours (taken from globals
filled at run time), the blend mode and the depth test.

The port (`gps_route.cpp`; host tests `gps_route_test`, and `ai_traffic_test` over the 75 races of the data) does the
same. In a race `GpsGuide::UpdateRace` follows `AiRacePack::corridor`, the way of the computer drivers, up to 1500 m past
the next gate. Until 1.0 it searched the shortest way over the roads to the next gate instead: on 29 % of the places along
the races the chevrons were more than 8 m beside the track, on circuits nearly everywhere. Now it is under 2 %, in
hairpins, where they cut the corner as the original's do. Hunting trucks and to a pinned target, `GpsGuide::Update` searches: A* over the
routed pieces of the road network, 32 pieces a frame, at most 6000 entries (about 200 KiB while it runs, then freed); a way
that leads nowhere ends straight. It is searched again when the objective changes, or the vehicle is over 60 m off it, at
most every two seconds. In place of the original's point at 2000 m the whole way is searched. Off the route at most four points are tried, five
times a second, and rivers are only looked for within 100 m, lakes further on too.
On the track an update takes under a microsecond on the Mac; the console was not measured. Up to seven chevrons,
35 m ahead and every 10 m on that line, each pointing along it, 7.5 m over the ground or the water. The picture of effect 0x15 is an atlas (256x128): the left
quarter is the single red chevron with the pale core, the rest orange rows of another effect. Each chevron is that quarter,
5 m across and 2.5 m long, the nearest tipped 30 degrees down, the next 10, the rest flat, fainter with distance, one draw
with the HUD's 2D quads in alpha blend (nothing hides them, unlike sprites in the world). Fitted to `c5/pc-gps` (nearest
about 5.5 % of the width); the original's own size and tilt were not read. The small map shows the way in green, a thin line (1.8 of 1280), in a
race and to a target pinned on the map, 300 m of it, with GPS on or off; while there is a way, no straight lines from gate to gate. No arrows are computed while nothing shows them. The port's own choices: count,
that they stand still on the line, fading, blend, and that the search takes every routed road without looking at the vehicle. The arrows the port drew
before were flat blades at about the camera's height, seen edge-on: that is why none showed.

The arrows beside the compass (0x004C1BF0, `docs/VEHICLE_EFFECTS.md`) follow the code of the original; no PC capture has them.
