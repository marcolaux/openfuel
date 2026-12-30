/*
 * backend_shaders: first-boot shader build over ALL programs, then a second build from the cache, through
 * fuelgx::Renderer::BuildShaderPrograms / StartShaderCompileThread (docs/SHADERS.md).
 *
 * Needs libshacccg.suprx and the data folder staged by
 * tools/stage_shader_data.py (ux0:data/fuel/ = the user's own shaders; nothing of it is in the repository).
 *
 * Launch = one process. Steps (STEP n PASS/FAIL lines):
 *   1  pass 1 ("first boot"): Initialize, build (worker thread unless configured otherwise), register, fragment-variant
 *      and recompile-after-release probes. When Config::maxCompiles stops it, the launch ends with out/CHUNK and the host
 *      relaunches it (the cache makes the next launch resume where this one stopped).
 *   2  pass 2: shut the renderer down, create a new one, build again from the cache. Expected: zero compiles, the
 *      compiler module never loaded.
 * Result files in ux0:data/fuelgx_shaders/out/: pass1.tsv, pass2.tsv (one line per request, see
 * tools/check_backend_shaders.py), programs.tsv (parameter map of every program), summaries.txt (key=value blocks per
 * launch and pass), DONE / CHUNK / ERROR markers.
 * Optional ux0:data/fuelgx_shaders/config.txt: "stride N", "thread 0|1", "chunk N", "fragtest N", "pass2 0|1",
 * "release 0|1" (one per line).
 */
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuelgx/formats.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/layout.h"
#include "fuelgx/renderer.h"
#include "fuelgx/shader_build.h"

extern "C" {
unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_shaders] " __VA_ARGS__)
#define BASE "ux0:data/fuelgx_shaders/"
#define OUT BASE "out/"

using namespace fuelgx;

struct Opts
{
    unsigned stride = 1, chunk = 0, fragTest = 40;
    bool thread = true, pass2 = true, release = true;
};

static bool ReadAll(const char* path, char** buf)
{
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff n = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    *buf = (char*)malloc((size_t)n + 1);
    const int r = sceIoRead(fd, *buf, (unsigned)n);
    sceIoClose(fd);
    (*buf)[r > 0 ? r : 0] = 0;
    return true;
}

static void Put(const char* path, const char* s, bool append)
{
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | (append ? SCE_O_APPEND : SCE_O_TRUNC), 0666);
    if (fd < 0)
        return;
    sceIoWrite(fd, s, (unsigned)strlen(s));
    sceIoClose(fd);
}

static Opts LoadOpts()
{
    Opts o;
    char* t = nullptr;
    if (!ReadAll(BASE "config.txt", &t))
        return o;
    for (char* l = strtok(t, "\r\n"); l; l = strtok(nullptr, "\r\n"))
    {
        char k[32];
        unsigned v;
        if (sscanf(l, "%31s %u", k, &v) != 2)
            continue;
        if (!strcmp(k, "stride")) o.stride = v ? v : 1;
        else if (!strcmp(k, "chunk")) o.chunk = v;
        else if (!strcmp(k, "fragtest")) o.fragTest = v;
        else if (!strcmp(k, "thread")) o.thread = v != 0;
        else if (!strcmp(k, "pass2")) o.pass2 = v != 0;
        else if (!strcmp(k, "release")) o.release = v != 0;
    }
    free(t);
    return o;
}

static void Summary(const char* tag, const shaders::BuildStats& s, float result, uint64_t wallUsec, const char* extra)
{
    static char b[4096];
    snprintf(b, sizeof(b),
             "@@ %s\n"
             "result_x1000=%d\nwall_usec=%llu\nrequests=%u\nselected=%u\nprocessed=%u\nphase1_done=%d\ncomplete=%d\nregistered=%d\n"
             "index_hit=%d\ntranslated=%u\ncompiled=%u\nloaded_from_cache=%u\nvia_index=%u\nok=%u\nskipped_two_colour=%u\n"
             "skipped_two_colour_distinct=%u\ntranslate_failed=%u\ncompile_failed=%u\nno_input=%u\ndistinct_programs=%u\n"
             "registered_programs=%u\nblobs_written=%u\nblobs_corrupt=%u\ntranslate_usec=%llu\ncompile_usec=%llu\n"
             "load_usec=%llu\nregister_usec=%llu\nphase1_usec=%llu\nheap_arena_before_kib=%u\nheap_arena_peak_kib=%u\n"
             "heap_inuse_peak_kib=%u\nheap_arena_after_kib=%u\ncompiler_loaded=%d\ncompiler_released=%d\ncompiler_module_kib=%u\n"
             "compiler_version=%s\ntechniques=%u\nrequests_table=%u\n%s@@end\n",
             tag, (int)(result * 1000.0f), (unsigned long long)wallUsec, s.requests, s.selected, s.processed, s.phase1Done,
             s.complete, s.registered, s.indexHit, s.translated, s.compiled, s.loadedFromCache, s.viaIndex, s.okRequests,
             s.skippedTwoColour, s.skippedTwoColourDistinct, s.translateFailed, s.compileFailed, s.noInput, s.distinctPrograms,
             s.registeredPrograms, s.cacheBlobsWritten, s.cacheBlobsCorrupt, (unsigned long long)s.translateUsec,
             (unsigned long long)s.compileUsec, (unsigned long long)s.loadUsec, (unsigned long long)s.registerUsec,
             (unsigned long long)s.totalUsec, s.heapArenaBeforeKiB, s.heapArenaPeakKiB, s.heapInUsePeakKiB, s.heapArenaAfterKiB,
             s.compilerLoaded, s.compilerReleased, s.compilerModuleKiB, s.compilerVersion, s.techniques,
             shaders::RequestCount(), extra);
    Put(OUT "summaries.txt", b, true);
}

static void DumpPrograms()
{
    Put(OUT "programs.tsv", "", false);
    static char line[8192];
    for (uint32_t i = 0; i < shaders::ProgramCount(); ++i)
    {
        const shaders::ProgramInfo* p = shaders::Program(i);
        int n = snprintf(line, sizeof(line), "%u\t%s\t", (unsigned)i, p->stage ? "PS" : "VS");
        for (int k = 0; k < 8; ++k)
            n += snprintf(line + n, sizeof(line) - n, "%02x", p->sha1Body[k]);
        n += snprintf(line + n, sizeof(line) - n, "\t%u\t%d\t%u\t%016llx\t%u\t", (unsigned)p->gxpBytes, p->usesVertexC, (unsigned)p->cVec4,
                      (unsigned long long)p->layoutFieldMask, (unsigned)p->colorTargets);
        for (unsigned k = 0; k < p->samplerCount; ++k)
            n += snprintf(line + n, sizeof(line) - n, "%s%s=%u", k ? "," : "", p->samplerName[k], (unsigned)p->samplerUnit[k]);
        n += snprintf(line + n, sizeof(line) - n, "\t");
        for (uint32_t k = 0; k < p->paramCount && n < (int)sizeof(line) - 120; ++k)
        {
            const shaders::ParamUse& u = p->params[k];
            n += snprintf(line + n, sizeof(line) - n, "%s%s:%u:%u:%u:%u:%d:%d:%u", k ? ";" : "", u.name, (unsigned)u.category,
                          (unsigned)u.componentCount, (unsigned)u.arraySize, (unsigned)u.resourceIndex, (int)u.layoutField,
                          (int)u.d3dRegister, (unsigned)u.d3dVec4);
        }
        n += snprintf(line + n, sizeof(line) - n, "\n");
        Put(OUT "programs.tsv", line, true);
    }
}

// Fragment-variant probe: for the first techniques whose pairs are built, create all 20 variants.
static void FragmentProbe(unsigned maxPairs, unsigned* pairs, unsigned* created, unsigned* failed)
{
    *pairs = *created = *failed = 0;
    for (uint32_t t = 0; t < shaders::TechniqueCount() && *pairs < maxPairs; ++t)
    {
        const shaders::Technique* q = shaders::TechniqueAt(t);
        for (int k = 0; k < q->passCount && *pairs < maxPairs; ++k)
        {
            const shaders::RequestInfo* vs = shaders::Request(q->vsRequest[k]);
            const shaders::RequestInfo* ps = shaders::Request(q->psRequest[k]);
            if (!vs || !ps || vs->program < 0 || ps->program < 0 || ps->status != shaders::Status::Ok)
                continue;
            ++*pairs;
            for (int v = 0; v < kFragmentVariantsPerShader; ++v)
            {
                if (shaders::GetFragmentProgram((uint32_t)ps->program, (uint32_t)vs->program, v))
                    ++*created;
                else
                    ++*failed;
            }
        }
    }
}

// Runs one build in a fresh renderer. Returns 0 ok, 1 incomplete (chunk), -1 failure.
static int RunPass(int pass, const Opts& o, bool probes, unsigned* compiledOut)
{
    shaders::Config c;
    c.journalPath = pass == 1 ? OUT "pass1.tsv" : OUT "pass2.tsv";
    c.stride = o.stride;
    c.maxCompiles = pass == 1 ? o.chunk : 0;
    c.releaseCompilerAfterBuild = o.release;
    shaders::Configure(c);
    if (pass == 2)
        sceIoRemove(OUT "pass2.tsv");

    Renderer* r = CreateGxmRenderer();
    LOG("== pass %d: Initialize ==\n", pass);
    if (!r->Initialize(960, 544, 0, false))
    {
        LOG("STEP %d FAIL: Initialize returned false\n", pass);
        delete r;
        return -1;
    }
    const uint64_t t0 = sceKernelGetProcessTimeWide();
    float res;
    if (pass == 1 && o.thread)
    {
        LOG("pass 1: StartShaderCompileThread\n");
        if (!r->StartShaderCompileThread(0))
        {
            LOG("STEP %d FAIL: StartShaderCompileThread returned false\n", pass);
            delete r;
            return -1;
        }
        unsigned lastLog = 0;
        for (;;)
        {
            res = r->BuildShaderPrograms(0xFFFF);
            const shaders::BuildStats& s = shaders::Stats();
            if (res < 0 || res >= 1.0f || s.phase1Done)
                break;
            const unsigned sec = (unsigned)((sceKernelGetProcessTimeWide() - t0) / 5000000u);
            if (sec != lastLog)
            {
                lastLog = sec;
                LOG("progress x1000: %d (compiled %u translated %u)\n", (int)(res * 1000.0f), s.compiled, s.translated);
            }
            sceKernelDelayThread(250 * 1000);
        }
        res = r->BuildShaderPrograms(0xFFFF); // worker done: registration on this thread
    }
    else
        res = r->BuildShaderPrograms(0xFFFF);
    const uint64_t wall = sceKernelGetProcessTimeWide() - t0;
    const shaders::BuildStats& s = shaders::Stats();
    LOG("pass %d: BuildShaderPrograms -> x1000 %d, wall %llu ms\n", pass, (int)(res * 1000.0f), (unsigned long long)(wall / 1000));

    char extra[512] = "";
    int rc = 0;
    if (res < 0)
        rc = -1;
    else if (res < 1.0f)
        rc = 1;
    if (rc == 0 && probes)
    {
        unsigned pairs, created, failed;
        FragmentProbe(o.fragTest, &pairs, &created, &failed);
        LOG("FRAGPROBE pairs %u created %u failed %u (patcher fragment programs now %u)\n", pairs, created, failed,
            (unsigned)shaders::FragmentProgramCount());
        int n = snprintf(extra, sizeof(extra), "frag_pairs=%u\nfrag_created=%u\nfrag_failed=%u\n", pairs, created, failed);
        // compile once more after the compiler was released: does it come back?
        uint32_t bytes = 0, usec = 0;
        uint32_t req = 0;
        for (; req < shaders::RequestCount(); ++req)
            if (shaders::Request(req)->status == shaders::Status::Ok && shaders::Request(req)->stage == 1)
                break;
        if (s.compilerReleased && req < shaders::RequestCount())
        {
            const bool ok = shaders::RecompileRequest(req, &bytes, &usec);
            LOG("RECOMPILE after release: %s (%u bytes, %u us)\n", ok ? "ok" : "FAILED", bytes, usec);
            snprintf(extra + n, sizeof(extra) - n, "recompile_after_release=%d\nrecompile_usec=%u\n", ok, usec);
        }
        DumpPrograms();
    }
    Summary(pass == 1 ? "pass1" : "pass2", s, res, wall, extra);
    LOG("pass %d: requests %u, ok %u, two-colour skipped %u (%u distinct), translate failed %u, compile failed %u; "
        "compiled %u, from cache %u (%u via index); programs %u registered %u; compiler loaded %d\n",
        pass, s.requests, s.okRequests, s.skippedTwoColour, s.skippedTwoColourDistinct, s.translateFailed, s.compileFailed,
        s.compiled, s.loadedFromCache, s.viaIndex, s.distinctPrograms, s.registeredPrograms, s.compilerLoaded);
    *compiledOut = s.compiled + (s.compilerLoaded ? 1000000u : 0u); // compiles, and a large marker when the module was loaded
    r->Shutdown();
    delete r;
    return rc;
}

int main(void)
{
    LOG("start\n");
    sceIoMkdir("ux0:data/fuelgx_shaders", 0777);
    sceIoMkdir(BASE "out", 0777);
    sceIoRemove(OUT "CHUNK");
    const Opts o = LoadOpts();
    LOG("options: stride %u chunk %u thread %d pass2 %d release %d\n", o.stride, o.chunk, o.thread, o.pass2, o.release);

    unsigned compiled1 = 0, compiled2 = 0;
    const int r1 = RunPass(1, o, true, &compiled1);
    if (r1 < 0)
    {
        LOG("STEP 1 FAIL: first-boot pass\n");
        Put(OUT "ERROR", "pass 1 failed", false);
    }
    else if (r1 > 0)
    {
        LOG("STEP 1 INCOMPLETE: compile limit reached, relaunch resumes from the cache\n");
        Put(OUT "CHUNK", "more pending", false);
    }
    else
    {
        LOG("STEP 1 PASS: first-boot pass complete\n");
        bool ok = true;
        if (o.pass2)
        {
            const int r2 = RunPass(2, o, false, &compiled2);
            ok = r2 == 0 && compiled2 == 0; // no compile, and the compiler module never loaded
            LOG("STEP 2 %s: second build from the cache\n", ok ? "PASS" : "FAIL");
        }
        Put(ok ? OUT "DONE" : OUT "ERROR", ok ? "done" : "pass 2 failed", false);
    }
    LogStubSummary();
    LOG("done\n");
    sceKernelDelayThread(500 * 1000);
    sceKernelExitProcess(0);
    return 0;
}
