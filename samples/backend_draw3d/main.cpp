/*
 * backend_draw3d: runs the library-internal 3D draw self-test (src/gxm_draw3d_selftest.cpp, CMake option
 * FUELGX_SELFTEST). The scene (src/draw3d_scene.h) is set through the Renderer interface setters with Direct3D
 * convention matrices and drawn in three phases ("default", "zfix", "yflip", they differ only in SetClipFixup).
 * The self-test owns its device.
 *
 *   STEP 1 PASS/FAIL  self-test ran: programs built, every draw call returned success
 *   "SELFTEST3D SHOW <phase>"  printed when a phase's picture is stable; tools/run_vita3k.sh takes a window screenshot
 *                     1 s later, tools/check_backend_draw3d.py compares it with the "SELFTEST3D PROBE" lines.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/gxm_draw3d_selftest.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_draw3d] " __VA_ARGS__)

int main(void)
{
    LOG("start\n");
    const int r = fuelgx_draw3d_selftest_run(150);
    if (r < 0)
    {
        LOG("STEP 1 FAIL: self-test returned %d (see the [fuelgx] lines above)\n", r);
        LOG("FAIL selftest\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: self-test ran, every draw call succeeded\n");
    LOG("done\n");
    sceKernelExitProcess(0);
    return 0;
}
