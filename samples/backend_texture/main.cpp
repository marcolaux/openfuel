/*
 * backend_texture: runs the library-internal texture self-test (src/gxm_texture_selftest.cpp, CMake option
 * FUELGX_SELFTEST). It uses no fuelgx::Renderer; the self-test owns its device.
 *
 *   STEP 1 PASS/FAIL  self-test ran: every texture created, every frame drawn
 *   "SHOW start"      printed from frame 5 on; tools/run_vita3k.sh takes the window screenshot after it
 * The self-test prints "[fuelgx] SELFTEST PROBE|PALETTE|INFO label x y expected" lines, tools/check_backend_texture.py
 * compares them with the screenshot.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/gxm_textures.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_texture] " __VA_ARGS__)

static void OnShow(void)
{
    LOG("SHOW start\n");
}

int main(void)
{
    LOG("start\n");
    const int r = fuelgx_texture_selftest_run(300, OnShow);
    if (r < 0)
    {
        LOG("STEP 1 FAIL: self-test returned %d (see the [fuelgx] lines above)\n", r);
        LOG("FAIL selftest\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: self-test ran, all textures created, all frames drawn\n");
    LOG("done\n");
    sceKernelExitProcess(0);
    return 0;
}
