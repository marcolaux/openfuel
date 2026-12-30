// Run-time Cg compile through SceShaccCg (moved from samples/gxm_smoke), shader patcher, the built-in clear
// pipeline, program cache hooks. Nothing here reads or contains retail shaders: the clear programs are written
// for this library.
#include <psp2/io/stat.h>
#include <psp2/kernel/modulemgr.h>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gxm_internal.h"
#include "gxm_shader_build.h"

// ---------------------------------------------------------------------------------------------------------
// SceShaccCg. Mirrors vitaShaRK's shark_init_simple / shark_compile_shader flow (see third_party/README.md);
// source text is handed to the compiler from memory through a dummy open-file callback.
// The module is loaded lazily, on the first compile: a boot that finds everything in the cache never loads the
// compiler (docs/SHADERS.md "The compiler").
// ---------------------------------------------------------------------------------------------------------
static SceShaccCgSourceFile g_cgInput;
static SceShaccCgCallbackList g_cgCallbacks;
static SceUID g_cgModule = -1;
static bool g_cgReady = false;
static char g_cgVersion[48];
static uint32_t g_cgModuleKiB = 0;
static const char* const kCgPaths[] = {
    "ur0:/data/libshacccg.suprx",
    "ux0:/data/libshacccg.suprx",
    "ux0:/data/fuel_smoke/libshacccg.suprx",
};

static SceShaccCgSourceFile* CgOpenFile(const char* name, const SceShaccCgSourceLocation* from,
                                        const SceShaccCgCompileOptions* opts, const char** err)
{
    (void)name;
    (void)from;
    (void)opts;
    (void)err;
    return &g_cgInput;
}

namespace fuelgx
{
namespace gxm
{
namespace sb
{

bool PackTest()
{
    static const bool on = FileExists(kPackTestFlag);
    return on;
}

uint32_t CgIdentityTag()
{
    static uint32_t tag = 0;
    static bool done = false;
    if (!done)
    {
        done = true;
        for (unsigned i = 0; !PackTest() && i < sizeof(kCgPaths) / sizeof(kCgPaths[0]); i++)
        {
            SceIoStat st;
            if (sceIoGetstat(kCgPaths[i], &st) >= 0)
            {
                const uint32_t sz = (uint32_t)st.st_size;
                tag = Crc32(&sz, sizeof(sz), Crc32(kCgPaths[i], strlen(kCgPaths[i])));
                if (!tag)
                    tag = 1;
                break;
            }
        }
    }
    return tag;
}

bool CgLoaded() { return g_cgReady; }
const char* CgVersion() { return g_cgVersion; }
uint32_t CgModuleKiB() { return g_cgModuleKiB; }

bool CgEnsure()
{
    if (g_cgReady)
        return true;
    if (fuelgx::gxm::sb::PackTest())
        return false;
    if (g_cgModule < 0)
    {
        SceUID mod = -1;
        for (unsigned i = 0; i < sizeof(kCgPaths) / sizeof(kCgPaths[0]); i++)
        {
            mod = sceKernelLoadStartModule(kCgPaths[i], 0, nullptr, 0, nullptr, nullptr);
            FUELGX_LOG("sceKernelLoadStartModule(%s) -> 0x%08X\n", kCgPaths[i], (unsigned)mod);
            if (mod >= 0)
                break;
        }
        if (mod < 0)
        {
            FUELGX_LOG("FAIL libshacccg.suprx not found or not loadable; see docs/BUILD.md\n");
            return false;
        }
        g_cgModule = mod;
        SceKernelModuleInfo mi;
        memset(&mi, 0, sizeof(mi));
        mi.size = sizeof(mi);
        if (sceKernelGetModuleInfo(mod, &mi) >= 0)
        {
            uint32_t total = 0;
            for (int i = 0; i < 4; i++)
                total += (uint32_t)mi.segments[i].memsz;
            g_cgModuleKiB = total / 1024;
        }
    }
    int r = sceShaccCgSetDefaultAllocator(malloc, free);
    FUELGX_LOG("sceShaccCgSetDefaultAllocator -> 0x%08X\n", (unsigned)r);
    sceShaccCgInitializeCallbackList(&g_cgCallbacks, SCE_SHACCCG_TRIVIAL);
    g_cgCallbacks.openFile = CgOpenFile;
    const char* ver = sceShaccCgGetVersionString();
    snprintf(g_cgVersion, sizeof(g_cgVersion), "%s", ver ? ver : "(null)");
    FUELGX_LOG("SceShaccCg version: %s (module %u KiB)\n", g_cgVersion, (unsigned)g_cgModuleKiB);
    g_cgReady = true;
    return true;
}

bool CgCompileEx(const char* name, const char* entry, const char* src, SceShaccCgTargetProfile profile, bool quiet,
                 CgResult* res, int ccFlags)
{
    *res = CgResult();
    if (!CgEnsure())
    {
        snprintf(res->firstError, sizeof(res->firstError), "compiler not available");
        return false;
    }
    SceShaccCgCompileOptions o;
    memset(&o, 0, sizeof(o));
    g_cgInput.fileName = name;
    g_cgInput.text = src;
    g_cgInput.size = (SceUInt32)strlen(src);
    o.mainSourceFile = name;
    o.targetProfile = profile;
    o.entryFunctionName = entry;
    o.useFx = 1;
    o.locale = SCE_SHACCCG_ENGLISH;
    o.warningLevel = 2;
    o.optimizationLevel = (ccFlags & 1) ? 3 : 2;
    // useFastmath and useFastprecision regressed / broke visuals on SGX543 (Wave H4); keep disabled.
    o.useFastmath = 0;
    o.useFastprecision = 0;
    o.performanceWarnings = 1;

    if (!quiet)
        FUELGX_LOG("compiling %s (%u bytes of Cg)\n", name, (unsigned)g_cgInput.size);
    const uint64_t t0 = NowUsec();
    const SceShaccCgCompileOutput* out = sceShaccCgCompileProgram(&o, &g_cgCallbacks, 0);
    res->usec = (unsigned)(NowUsec() - t0);
    if (!out)
    {
        snprintf(res->firstError, sizeof(res->firstError), "sceShaccCgCompileProgram returned NULL");
        if (!quiet)
            FUELGX_LOG("FAIL sceShaccCgCompileProgram returned NULL for %s\n", name);
        return false;
    }
    for (int i = 0; i < out->diagnosticCount; i++)
    {
        const SceShaccCgDiagnosticMessage* d = &out->diagnostics[i];
        if (d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR)
        {
            if (res->errors++ == 0)
            {
                snprintf(res->firstError, sizeof(res->firstError), "line %d: %s",
                         d->location ? (int)d->location->lineNumber : -1, d->message ? d->message : "");
                for (char* c = res->firstError; *c; ++c)
                    if (*c == '\n' || *c == '\t' || *c == '\r')
                        *c = ' ';
            }
        }
        else if (d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING)
            res->warnings++;
        if (!quiet)
            FUELGX_LOG("  cg %s line %d: %s\n",
                       d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_ERROR     ? "ERROR"
                       : d->level == SCE_SHACCCG_DIAGNOSTIC_LEVEL_WARNING ? "warning"
                                                                          : "info",
                       d->location ? (int)d->location->lineNumber : -1, d->message);
    }
    if (!out->programData)
    {
        if (!quiet)
            FUELGX_LOG("FAIL %s produced no program (see diagnostics above)\n", name);
        if (!res->firstError[0])
            snprintf(res->firstError, sizeof(res->firstError), "no program and no error diagnostic");
        sceShaccCgDestroyCompileOutput(out);
        return false;
    }
    if (!quiet)
        FUELGX_LOG("ok   %s -> %u bytes of GXP\n", name, (unsigned)out->programSize);
    // Copy: the output is destroyed right away, the patcher keeps pointers into the program.
    void* copy = memalign(16, ((size_t)out->programSize + 15) & ~(size_t)15);
    if (!copy)
    {
        snprintf(res->firstError, sizeof(res->firstError), "out of memory copying the program");
        sceShaccCgDestroyCompileOutput(out);
        return false;
    }
    memcpy(copy, out->programData, out->programSize);
    res->size = out->programSize;
    res->program = (const SceGxmProgram*)copy;
    sceShaccCgDestroyCompileOutput(out);
    return true;
}

} // namespace sb
} // namespace gxm
} // namespace fuelgx

extern "C" int fuelgx_cg_init(void)
{
    // Lazy: the module is loaded at the first compile (a cached boot never compiles). Without it the game runs on a
    // complete shader pack; the program checks that at the start (docs/SHADERS.md, "Shipped packs").
    if (!fuelgx::gxm::sb::CgIdentityTag())
        FUELGX_LOG("no libshacccg.suprx (ur0:/data, ux0:/data, ux0:/data/fuel_smoke): only cached programs\n");
    return 0;
}

extern "C" const SceGxmProgram* fuelgx_cg_compile(const char* name, const char* src,
                                                  SceShaccCgTargetProfile profile, unsigned* sizeOut)
{
    fuelgx::gxm::sb::CgResult r;
    if (!fuelgx::gxm::sb::CgCompileEx(name, "main", src, profile, false, &r))
        return nullptr;
    if (sizeOut)
        *sizeOut = r.size;
    return r.program;
}

extern "C" void fuelgx_cg_release(void)
{
    // No-op when the compiler was never loaded. After a release the next compile sets the compiler up again
    // (allocator, callbacks) without loading the module a second time.
    if (g_cgReady)
    {
        sceShaccCgReleaseCompiler();
        g_cgReady = false;
        FUELGX_LOG("SceShaccCg released\n");
    }
}

// ---------------------------------------------------------------------------------------------------------
// Shader patcher
// ---------------------------------------------------------------------------------------------------------
namespace
{
fuelgx::gxm::GpuBlock g_patcherBuffer;
fuelgx::gxm::UsseBlock g_patcherVertexUsse, g_patcherFragmentUsse;

void* PatcherHostAlloc(void*, SceSize s) { return malloc(s); }
void PatcherHostFree(void*, void* m) { free(m); }
} // namespace

extern "C" int fuelgx_patcher_create(SceGxmShaderPatcher** out)
{
    using namespace fuelgx::gxm;
    // Sized from physical PS Vita hardware measurements (`backend_gameshader` 3,922-triple coverage pass):
    // 512 KiB exhausted Vertex USSE (`0x805B0023`) after 343 vertex programs (~1.49 KiB/VS, 613 needed -> ~915 KiB)
    // and Fragment USSE (`0x805B0024`) after 1,532 fragment programs (~0.33 KiB/PS, 3,793 needed -> ~1.24 MiB).
    // 2 MiB buffer + 2 MiB Vertex USSE + 4 MiB Fragment USSE covers the full game technique set with >2x headroom.
    const uint32_t kBufferSize = 2u * 1024u * 1024u;
    const uint32_t kVertexUsseSize = 2u * 1024u * 1024u;
    const uint32_t kFragmentUsseSize = 4u * 1024u * 1024u;
    if (!GpuBlockAlloc(g_patcherBuffer, FUELGX_MEM_LPDDR, kBufferSize, 4096, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !UsseAlloc(g_patcherVertexUsse, UsseKind::Vertex, kVertexUsseSize) ||
        !UsseAlloc(g_patcherFragmentUsse, UsseKind::Fragment, kFragmentUsseSize))
    {
        fuelgx_patcher_destroy(nullptr);
        return -1;
    }
    SceGxmShaderPatcherParams pp;
    memset(&pp, 0, sizeof(pp));
    pp.userData = nullptr;
    pp.hostAllocCallback = PatcherHostAlloc;
    pp.hostFreeCallback = PatcherHostFree;
    pp.bufferAllocCallback = nullptr;
    pp.bufferFreeCallback = nullptr;
    pp.bufferMem = g_patcherBuffer.base;
    pp.bufferMemSize = g_patcherBuffer.size;
    pp.vertexUsseMem = g_patcherVertexUsse.mem.base;
    pp.vertexUsseMemSize = g_patcherVertexUsse.mem.size;
    pp.vertexUsseOffset = g_patcherVertexUsse.offset;
    pp.fragmentUsseMem = g_patcherFragmentUsse.mem.base;
    pp.fragmentUsseMemSize = g_patcherFragmentUsse.mem.size;
    pp.fragmentUsseOffset = g_patcherFragmentUsse.offset;
    int r = sceGxmShaderPatcherCreate(&pp, out);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmShaderPatcherCreate -> 0x%08X\n", (unsigned)r);
        fuelgx_patcher_destroy(nullptr);
        return -2;
    }
    return 0;
}

extern "C" void fuelgx_patcher_destroy(SceGxmShaderPatcher* patcher)
{
    using namespace fuelgx::gxm;
    ShaderBuildRelease(patcher); // fragment programs, registered programs, program memory of the shader build
    if (patcher)
        sceGxmShaderPatcherDestroy(patcher);
    UsseFree(g_patcherFragmentUsse);
    UsseFree(g_patcherVertexUsse);
    GpuBlockFree(g_patcherBuffer);
}

// ---------------------------------------------------------------------------------------------------------
// Cache hooks and compile entry
// ---------------------------------------------------------------------------------------------------------
namespace
{
std::vector<std::string> g_builtinNames;
}

const std::vector<std::string>& fuelgx::gxm::sb::BuiltinBlobNames() { return g_builtinNames; }

namespace fuelgx
{
namespace gxm
{

// key = blob file name (sb::BlobName); the stage is its first letter, 'v' or 'f'.
bool ShaderCacheLoad(const char* key, const SceGxmProgram** program)
{
    *program = nullptr;
    if (!key || (key[0] != 'v' && key[0] != 'f'))
        return false;
    sb::Blob b;
    if (sb::ExtraBlobLoad(key, key[0] == 'f' ? 1 : 0, &b) != sb::LoadResult::Hit)
        return false;
    *program = b.program; // the file buffer stays allocated: the program points into it (never freed by the library)
    return true;
}

void ShaderCacheStore(const char* key, const SceGxmProgram* program, unsigned size)
{
    if (!key || (key[0] != 'v' && key[0] != 'f') || strlen(key) < 18)
        return;
    uint8_t sha[20] = {};
    sb::FromHex(key + 2, sha, 8); // the name carries the first 8 bytes of the body hash
    sb::MakeDirs(sb::CacheDir());
    if (!sb::BlobStore(sb::CacheDir(), key, key[0] == 'f' ? 1 : 0, sb::VersionTag(), sb::CgIdentityTag(), sha, 0, program, size, std::string()))
        FUELGX_LOG("shader cache: could not write %s\n", key);
}

const SceGxmProgram* CompileOrLoad(const char* key, const char* cgSource, SceShaccCgTargetProfile profile, int ccFlags)
{
    const uint32_t stage = profile == SCE_SHACCCG_PROFILE_FP ? 1 : 0;
    uint8_t sha[20];
    if (ccFlags == 0)
        sb::Sha1(cgSource, strlen(cgSource), sha);
    else
    {
        char tag[24];
        snprintf(tag, sizeof(tag), "//cc=%d\n", ccFlags & 7);
        std::string hashIn = std::string(tag) + cgSource;
        sb::Sha1(hashIn.data(), hashIn.size(), sha);
    }
    const std::string name = sb::BlobName(stage, sha, sb::VersionTag());
    g_builtinNames.push_back(name);
    const SceGxmProgram* p = nullptr;
    if (ShaderCacheLoad(name.c_str(), &p))
        return p;
    const uint64_t t0 = sb::NowUsec();
    unsigned size = 0;
    if (ccFlags == 0)
        p = fuelgx_cg_compile(key, cgSource, profile, &size);
    else
    {
        sb::CgResult r;
        if (sb::CgCompileEx(key, "main", cgSource, profile, false, &r, ccFlags))
        {
            size = r.size;
            p = r.program;
        }
    }
    sb::NoteMiss(name.c_str(), key, 0u, (uint32_t)(sb::NowUsec() - t0));
    if (p)
        ShaderCacheStore(name.c_str(), p, size);
    return p;
}

// ---------------------------------------------------------------------------------------------------------
// Clear pipeline: one quad, position in clip space, depth and colour as uniforms.
// ---------------------------------------------------------------------------------------------------------
static const char* kClearVs =
    "void main(float2 aPosition, uniform float uDepth, float4 out vPosition : POSITION)\n"
    "{\n"
    "  vPosition = float4(aPosition, uDepth, 1.0f);\n"
    "}\n";

static const char* kClearFs =
    "float4 main(uniform float4 uColor)\n"
    "{\n"
    "  return uColor;\n"
    "}\n";

bool BuildClearPipeline(SceGxmShaderPatcher* patcher, ClearPipeline& p)
{
    p.vs = CompileOrLoad("fuelgx_clear_vs.cg", kClearVs, SCE_SHACCCG_PROFILE_VP);
    p.fs = CompileOrLoad("fuelgx_clear_fs.cg", kClearFs, SCE_SHACCCG_PROFILE_FP);
    if (!p.vs || !p.fs)
        return false;
    int r = sceGxmShaderPatcherRegisterProgram(patcher, p.vs, &p.vid);
    if (r < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(clear vs) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    r = sceGxmShaderPatcherRegisterProgram(patcher, p.fs, &p.fid);
    if (r < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(clear fs) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(p.vs, "aPosition");
    p.pDepth = sceGxmProgramFindParameterByName(p.vs, "uDepth");
    p.pColor = sceGxmProgramFindParameterByName(p.fs, "uColor");
    if (!aPos || !p.pDepth || !p.pColor)
    {
        FUELGX_LOG("FAIL clear program parameters: aPosition=%p uDepth=%p uColor=%p\n", aPos, p.pDepth, p.pColor);
        return false;
    }
    SceGxmVertexAttribute attr;
    memset(&attr, 0, sizeof(attr));
    attr.streamIndex = 0;
    attr.offset = 0;
    attr.format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    attr.componentCount = 2;
    attr.regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    SceGxmVertexStream stream;
    stream.stride = 8;
    stream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    r = sceGxmShaderPatcherCreateVertexProgram(patcher, p.vid, &attr, 1, &stream, 1, &p.vp);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateVertexProgram(clear) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    SceGxmBlendInfo withColor = MakeBlendInfo(kMaskAll);
    SceGxmBlendInfo noColor = MakeBlendInfo(kMaskNone);
    r = sceGxmShaderPatcherCreateFragmentProgram(patcher, p.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                 SCE_GXM_MULTISAMPLE_NONE, &withColor, p.vs, &p.fpColor);
    if (r >= 0)
        r = sceGxmShaderPatcherCreateFragmentProgram(patcher, p.fid, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, &noColor, p.vs, &p.fpNoColor);
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateFragmentProgram(clear) -> 0x%08X\n", (unsigned)r);
        return false;
    }
    return true;
}

void DestroyClearPipeline(SceGxmShaderPatcher* patcher, ClearPipeline& p)
{
    if (p.fpNoColor)
        sceGxmShaderPatcherReleaseFragmentProgram(patcher, p.fpNoColor);
    if (p.fpColor)
        sceGxmShaderPatcherReleaseFragmentProgram(patcher, p.fpColor);
    if (p.vp)
        sceGxmShaderPatcherReleaseVertexProgram(patcher, p.vp);
    if (p.fid)
        sceGxmShaderPatcherUnregisterProgram(patcher, p.fid);
    if (p.vid)
        sceGxmShaderPatcherUnregisterProgram(patcher, p.vid);
    p = ClearPipeline();
}

} // namespace gxm
} // namespace fuelgx

namespace fuelgx
{
// The build and its worker are in gxm_shader_build.cpp. The 16-bit mask of the original is not understood (INTERFACE.md
// open question 9): every nonzero value builds everything, 0 does nothing but report. Result: progress 0..1, 1.0 =
// every program built and registered, -1.0 = failure (the original's failure value).
float GxmRenderer::BuildShaderPrograms(uint32_t mask)
{
    if (!patcher_)
        return -1.0f;
    return gxm::ShaderBuildRun(patcher_, mask);
}
bool GxmRenderer::StartShaderCompileThread(int32_t)
{
    return gxm::ShaderBuildStartWorker();
}
} // namespace fuelgx
