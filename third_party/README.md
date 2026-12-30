# third_party

Nothing is vendored. Run-time shader compilation calls SceShaccCg directly
through the SDK stub (`libSceShaccCg_stub.a`, `<psp2/shacccg.h>`); the glue
(about 60 lines) is in `samples/gxm_smoke/main.c` (`cg_init`, `cg_compile`).

## Why not vitaShaRK

vitaShaRK (https://github.com/Rinnegatamante/vitaShaRK, LGPL-3.0) was cloned
anonymously and read. It is a thin wrapper: load the module, set the allocator,
build a callback list whose `openFile` returns the in-memory source, fill
`SceShaccCgCompileOptions`, call `sceShaccCgCompileProgram`. That is exactly
what the sample does.

- Reference commit read: `df24065e65098b2d1ac533760109ad4367573f28`
  ("Add Razor shader association support.", 2026-08-22).
- `source/vitashark.c` includes `<shacccg_ext.h>` and calls
  `sceShaccCgExtEnableExtensions()` in `shark_init`. That header is neither in
  this vitasdk snapshot nor in vitaShaRK's repository, and the functions are
  not exported by `libSceShaccCg_stub.a`. The library therefore does not build
  against the snapshot as it is (only `shark_init_simple` avoids the extension
  call). Vendoring would mean patching it or adding a third dependency.
- The extra features (Razor association files, xxhash, logging callback) are
  not needed.
- LGPL-3.0 obligations are avoided by not copying the code; the sample's glue
  is original and mirrors the call sequence only.

So SceShaccCg is called directly, in the same order as `shark_init_simple` does; vitaShaRK is not vendored. `libshacccg.suprx` in `ur0:/data/` is a stated requirement for users, as for other Vita homebrew that compiles
shaders at run time. Revisit only if a run shows the compiler needs vitaShaRK's extension library (`shark_init`); then
vendor it, supply `shacccg_ext.h` and record the commit here.

No sources were fetched into this tree; the clone was deleted after reading.

## gxptool

`tools/gxptool.py` fetches gxptool, a disassembler for compiled shaders, from VitaGX (https://github.com/Code-Grub/VitaGX, zlib licence)
into `.deps/gxptool/` and builds it there. It is a tool for the computer; nothing of it is in this repository or in the VPK.

- Commit: `44a10c847cbc2d04a3c518852f4972e636547d25` (0.6.0, 2026-12-29), also in the script.
