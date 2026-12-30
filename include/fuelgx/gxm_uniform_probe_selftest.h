// fuelgx/gxm_uniform_probe_selftest.h -- library-internal probe of vertex uniform reads (CMake option FUELGX_SELFTEST).
//
// Owns its own device, patcher and Cg compiler (do not run it next to an initialised GxmRenderer). Draws one quad per test
// vertex program; each program is a few lines of Cg that write material / light registers of the "c" array (set through
// SetMaterial and AcquireStateBlock) to the output colour with one particular operator form. Prints
// "UNIPROBE PROBE vx vy rx ry r g b label" (pixel of the variant, pixel of its reference quad, expected colour 0..255), "UNIPROBE SHOW" when the picture is stable, and parameter
// component / array sizes read back from the compiled programs. tools/check_backend_uniprobe.py compares a window
// screenshot with the probes. Returns 0 when everything was created and drawn. Emulator only.
#pragma once

#ifdef FUELGX_SELFTEST
extern "C" int fuelgx_uniform_probe_run(unsigned holdFrames);
#endif
