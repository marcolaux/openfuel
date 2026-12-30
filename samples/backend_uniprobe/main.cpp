/*
 * backend_uniprobe: runs the library-internal uniform probe (src/gxm_uniform_probe_selftest.cpp, CMake option
 * FUELGX_SELFTEST): one quad per small vertex program that writes material / light registers of the "c" array to the
 * colour with one operator form.
 *
 *   STEP 1 PASS/FAIL  probe ran: programs built, every draw call returned success
 *   "UNIPROBE SHOW"   printed when the picture is stable; tools/run_vita3k.sh takes a window screenshot 1 s later,
 *                     tools/check_backend_uniprobe.py compares it with the "UNIPROBE PROBE" lines.
 */
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/gxm_uniform_probe_selftest.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_uniprobe] " __VA_ARGS__)

int main(void)
{
    LOG("start\n");
    const int r = fuelgx_uniform_probe_run(150);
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
