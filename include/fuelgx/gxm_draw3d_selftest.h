// fuelgx/gxm_draw3d_selftest.h -- library-internal self-test of the 3D mesh draw path (CMake option FUELGX_SELFTEST).
//
// Owns its own device, patcher and Cg compiler (do not run it next to a GxmRenderer that was initialised). Builds
// small test programs that read the register layout of the translated game shaders, sets the matrices, light and
// material through the Renderer interface setters, and draws the scene of src/draw3d_scene.h in three phases that
// differ only in the clip-space fix-up (SetClipFixup): "default", "zfix" (z = 2z - w), "yflip". Every phase prints
// "[fuelgx] SELFTEST3D SHOW <phase>" when its picture is stable, after "SELFTEST3D PROBE x y expect label" lines
// that list the expected pixels. tools/check_backend_draw3d.py compares both with window screenshots.
// Returns 0 when everything was created and drawn, negative otherwise. Says nothing about pixels. Emulator only.
#pragma once

#ifdef FUELGX_SELFTEST
extern "C" int fuelgx_draw3d_selftest_run(unsigned holdFrames);
#endif
