// The shader build on the device (docs/SHADERS.md): reads the user's HLSL sources and the request / technique tables
// from the data folder, translates with src/hlsl2cg, compiles with SceShaccCg (gxm_shader.cpp), keeps a cache of compiled
// programs on the memory card (gxm_shader_cache.cpp), registers the programs with the shader patcher, records which
// parameters each program has, and creates fragment-program variants on demand.
//
// Two phases. Phase 1 (translate / load / compile, no patcher, no GPU) can run on a worker thread; phase 2 (patcher
// registration) runs on the thread that calls BuildShaderPrograms, because the patcher may be in use by the renderer.
#include <algorithm>
#include <atomic>
#include <map>
#include <set>
#include <string>
#include <tuple>
#include <unordered_set>
#include <vector>

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/processmgr.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/late_reads.h"
#include "fuelgx/load_turn.h"
#include "fuelgx/layout.h"
#include "fuelgx/perf_probe.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/shader_build.h"
#include "fuelgx/side_thread.h"
#include "fuelgx/tunable.h"
#include "fuelgx/used_shaders.h"
#include "gxm_internal.h"
#include "gxm_shader_build.h"
#include "shader_places.h"
#include "vertex_registers.h"
#include "fuelgx/headlights.h"
#include "hlsl2cg/hlsl2cg.h"

using namespace fuelgx::shaders;
namespace sb = fuelgx::gxm::sb;

namespace shaderplaces = fuelgx::shaderplaces;

namespace
{

// Identity of the translator for cache purposes. The translated text is hashed anyway (a different translation is a
// different key); this guards the manifest format, the compile options and the blob layout.
const char* const kTranslatorTag = "hlsl2cg-cpp-6";
const char* const kOptionsTag = "entry=main;O2;fx;warn2;perf;wpos=0.5";

// ShaderLodBias(): the samplers that get their bias in the pixel shader, the ones Draw binds with a bitmap of the scene
// that may have mip levels. Its request index and pack lie beside the ones of the normal mode.
const char* const kLodBiasSamplers[] = {"sDiffuse",     "sEnvmap", "sOcclusion",      "sNormal",       "sSpecular", "sNormalLocal",
                                        "sDirt",        "sAddNormalLocal", "sRadiosityMap", "sBumpMap0", "sBumpMap1", "sBumpMap2"};
const char* IndexFileName() { return sb::ShaderLodBias() ? "index_lodbias.txt" : "index.txt"; }
const char* PackFileName() { return sb::ShaderLodBias() ? "shadercache_lodbias.pack" : sb::kPackFileName; }
std::string IndexPath(const std::string& cacheDir) { return cacheDir + IndexFileName(); }
std::string PackPath(const std::string& cacheDir) { return cacheDir + PackFileName(); }

struct Cfg
{
    std::string dataDir = "ux0:/data/fuel/";
    std::string cacheDir = sb::PackTest() ? sb::kPackTestDir : "ux0:/data/fuelgx/shadercache/";
    std::string journal;
    uint32_t stride = 1, maxCompiles = 0, stackKiB = 1024;
    bool releaseAfter = true;
};

struct Req
{
    uint8_t stage = 0;
    std::string file, entry, defstr, key;
    std::vector<std::string> defines;
};

hlsl2cg::Options TranslateOptions(const Req& rq)
{
    hlsl2cg::Options opt;
    opt.entry = rq.entry;
    opt.stage = rq.stage ? hlsl2cg::Stage::Pixel : hlsl2cg::Stage::Vertex;
    opt.defines = rq.defines;
    if (sb::ShaderLodBias())
    {
        opt.lod_bias_samplers.assign(std::begin(kLodBiasSamplers), std::end(kLodBiasSamplers));
        opt.cube_strip_samplers.assign(1u, "sGlobalCube");
    }
    return opt;
}

struct Src
{
    std::string real, text;
};

struct Prog
{
    ProgramInfo info;
    std::vector<ParamUse> params;
    hlsl2cg::Manifest manifest;
    void* mem = nullptr; // memalign'ed block holding the program (blob file or compile copy)
    std::string blob;
    uint32_t textLen = 0;
    int32_t sampleRequest = -1; // first request index that produced or loaded this program
    bool isOpaqueVariant = false; // a variant or another program outside the request table
    uint32_t variantMask = 0xFFFFFFFFu; // VariantMask(), all ones: not looked up yet
    uint16_t traits = 0; // Traits(), 0: not looked up yet
    std::vector<std::pair<uint32_t, int>> variants; // key -> program index, -1 when it cannot be built
};

struct Lib
{
    Cfg cfg;
    std::vector<Req> reqs;
    std::vector<RequestInfo> pub;
    std::vector<std::string> errors; // backing store for RequestInfo::error
    std::vector<Prog*> progs;
    std::map<std::string, int> progByBlob;
    std::map<std::string, Src> sources; // lower-case name -> source
    std::string requestsText;
    std::vector<Technique> techniques;
    sb::Index index;
    uint8_t stamp[20] = {};
    bool indexUsable = false;
    bool indexFromPackage = false; // and so the package's pack holds all of it
    bool inputsLoaded = false;
    bool phase1Done = false;
    BuildStats stats;
    std::vector<std::string> skippedHashes; // distinct bodies of two-colour programs
    SceGxmShaderPatcher* patcher = nullptr;
    std::map<uint64_t, SceGxmFragmentProgram*> fragPrograms;
    static constexpr uint32_t kFpCacheSize = 512u;
    struct FpCacheEntry
    {
        uint64_t key = 0;
        SceGxmFragmentProgram* fp = nullptr;
    };
    FpCacheEntry fpCache[kFpCacheSize];
    // worker
    SceUID thread = -1;
    std::atomic<int> workerState{0}; // 0 none, 1 running, 2 finished
    std::atomic<uint32_t> processed{0};
};

Cfg g_cfgInit;
Lib* g_lib = nullptr;

Lib& L()
{
    if (!g_lib)
    {
        g_lib = new Lib();
        g_lib->cfg = g_cfgInit;
        memset(&g_lib->stats, 0, sizeof(g_lib->stats));
    }
    return *g_lib;
}

void SampleHeap(BuildStats& s)
{
    const struct mallinfo mi = mallinfo();
    const uint32_t arena = (uint32_t)((unsigned)mi.arena / 1024u);
    const uint32_t used = (uint32_t)((unsigned)mi.uordblks / 1024u);
    if (arena > s.heapArenaPeakKiB)
        s.heapArenaPeakKiB = arena;
    if (used > s.heapInUsePeakKiB)
        s.heapInUsePeakKiB = used;
}

// ---------------------------------------------------------------------------------------------------------
// Text helpers
// ---------------------------------------------------------------------------------------------------------
std::string Lower(std::string s)
{
    for (size_t i = 0; i < s.size(); ++i)
        if (s[i] >= 'A' && s[i] <= 'Z')
            s[i] = (char)(s[i] - 'A' + 'a');
    return s;
}

std::vector<std::string> SplitTabs(const std::string& l)
{
    std::vector<std::string> f;
    size_t s = 0;
    for (;;)
    {
        const size_t e = l.find('\t', s);
        f.push_back(l.substr(s, e == std::string::npos ? std::string::npos : e - s));
        if (e == std::string::npos)
            break;
        s = e + 1;
    }
    return f;
}

template <class F>
void ForEachLine(const std::string& t, F fn)
{
    size_t pos = 0;
    while (pos < t.size())
    {
        size_t e = t.find('\n', pos);
        if (e == std::string::npos)
            e = t.size();
        size_t end = e;
        if (end > pos && t[end - 1] == '\r')
            --end;
        fn(t.substr(pos, end - pos));
        pos = e + 1;
    }
}

// ---------------------------------------------------------------------------------------------------------
// Inputs
// ---------------------------------------------------------------------------------------------------------
bool ResolveSource(void* user, const std::string& name, const std::string&, std::string* id, std::string* text)
{
    const std::map<std::string, Src>& m = *(const std::map<std::string, Src>*)user;
    size_t cut = name.find_last_of("/\\:");
    const std::string base = Lower(cut == std::string::npos ? name : name.substr(cut + 1));
    std::map<std::string, Src>::const_iterator it = m.find(base);
    if (it == m.end())
        return false;
    *id = it->second.real;
    *text = it->second.text;
    return true;
}

// The same without the four shadow slices of the plants' vertex half: it then gives the place itself (plants_vp.inc, FUEL_WIDE).
bool ResolveWithoutSlices(void* user, const std::string& name, const std::string& from, std::string* id, std::string* text)
{
    if (!ResolveSource(user, name, from, id, text))
        return false;
    const std::string line = "#define VERTEX_SHADOW_SLICES";
    const size_t at = text->find(line);
    if (at != std::string::npos)
        text->replace(at, line.size(), "");
    return true;
}

bool LoadSources(Lib& lib)
{
    lib.sources.clear();
    const std::string dir = lib.cfg.dataDir + "shaders/";
    SceUID d = sceIoDopen(dir.c_str());
    if (d < 0)
    {
        FUELGX_LOG("shader build: cannot open %s (0x%08X)\n", dir.c_str(), (unsigned)d);
        return false;
    }
    static SceIoDirent ent;
    std::vector<std::string> names;
    for (;;)
    {
        memset(&ent, 0, sizeof(ent));
        const int r = sceIoDread(d, &ent);
        if (r <= 0)
            break;
        if (SCE_S_ISDIR(ent.d_stat.st_mode))
            continue;
        if (!shaderplaces::IsStrayFile(ent.d_name))
            names.push_back(ent.d_name);
    }
    sceIoDclose(d);
    for (size_t i = 0; i < names.size(); ++i)
    {
        Src s;
        s.real = names[i];
        if (!sb::ReadWholeFile((dir + names[i]).c_str(), &s.text))
        {
            FUELGX_LOG("shader build: cannot read %s\n", names[i].c_str());
            return false;
        }
        lib.sources[Lower(names[i])] = s;
    }
    FUELGX_LOG("shader build: %u source files in %s\n", (unsigned)lib.sources.size(), dir.c_str());
    return !lib.sources.empty();
}

bool ReadTable(const Lib& lib, const char* file, std::string* out)
{
    for (unsigned place = 0; place < shaderplaces::kPlaces; ++place)
        if (sb::ReadWholeFile(shaderplaces::ShaderTablePlace(place, lib.cfg.dataDir, file).c_str(), out))
            return true;
    return false;
}

bool LoadRequests(Lib& lib)
{
    if (!ReadTable(lib, "requests.tsv", &lib.requestsText))
    {
        FUELGX_LOG("shader build: cannot read requests.tsv in %s or %sshaderlib/\n", shaderplaces::kPackageTables, lib.cfg.dataDir.c_str());
        return false;
    }
    lib.reqs.clear();
    ForEachLine(lib.requestsText, [&](const std::string& l) {
        if (l.empty() || l[0] == '#')
            return;
        const std::vector<std::string> f = SplitTabs(l);
        if (f.size() < 3 || (f[0] != "VS" && f[0] != "PS"))
            return;
        Req r;
        r.stage = f[0] == "PS" ? 1 : 0;
        r.file = f[1];
        r.entry = f[2];
        r.defstr = f.size() > 3 ? f[3] : std::string();
        size_t s = 0;
        while (s < r.defstr.size())
        {
            size_t e = r.defstr.find('#', s);
            if (e == std::string::npos)
                e = r.defstr.size();
            if (e > s)
                r.defines.push_back(r.defstr.substr(s, e - s));
            s = e + 1;
        }
        const size_t dot = r.file.find_last_of('.');
        r.key = (dot == std::string::npos ? r.file : r.file.substr(0, dot)) + "#" + r.entry + "#" + r.defstr;
        lib.reqs.push_back(r);
    });
    return !lib.reqs.empty();
}

void LoadTechniques(Lib& lib)
{
    std::string t;
    lib.techniques.clear();
    if (!ReadTable(lib, "techniques.tsv", &t))
        return;
    // variant TAB shaderId TAB kind TAB flags TAB mask TAB decl TAB vs:ps[;vs:ps...]
    ForEachLine(t, [&](const std::string& l) {
        if (l.empty() || l[0] == '#')
            return;
        const std::vector<std::string> f = SplitTabs(l);
        if (f.size() < 7)
            return;
        Technique q;
        memset(&q, 0, sizeof(q));
        q.variant = (uint8_t)strtoul(f[0].c_str(), nullptr, 0);
        q.shaderId = (uint32_t)strtoul(f[1].c_str(), nullptr, 0);
        q.kind = (uint8_t)strtoul(f[2].c_str(), nullptr, 0);
        q.flags = (uint8_t)strtoul(f[3].c_str(), nullptr, 0);
        q.mask = (uint16_t)strtoul(f[4].c_str(), nullptr, 0);
        q.decl = (uint8_t)strtoul(f[5].c_str(), nullptr, 0);
        size_t s = 0;
        while (s < f[6].size() && q.passCount < 3)
        {
            size_t e = f[6].find(';', s);
            if (e == std::string::npos)
                e = f[6].size();
            unsigned vs = 0, ps = 0;
            if (sscanf(f[6].substr(s, e - s).c_str(), "%u:%u", &vs, &ps) == 2)
            {
                q.vsRequest[q.passCount] = (uint16_t)vs;
                q.psRequest[q.passCount] = (uint16_t)ps;
                q.passCount++;
            }
            s = e + 1;
        }
        lib.techniques.push_back(q);
    });
    std::sort(lib.techniques.begin(), lib.techniques.end(), [](const Technique& a, const Technique& b) {
        if (a.variant != b.variant) return a.variant < b.variant;
        if (a.shaderId != b.shaderId) return a.shaderId < b.shaderId;
        if (a.kind != b.kind) return a.kind < b.kind;
        if (a.flags != b.flags) return a.flags < b.flags;
        return a.mask < b.mask;
    });
}

void ComputeStamp(Lib& lib)
{
    sb::Sha1Ctx c;
    sb::Sha1Init(&c);
    // Raise it after a translator change that alters only some texts: every request is translated once again, and the blobs,
    // which are named after their text, stay. kTranslatorTag would recompile all of them.
    const char* tag = "fuelgx-stamp-4";
    sb::Sha1Update(&c, tag, strlen(tag) + 1);
    sb::Sha1Update(&c, lib.requestsText.data(), lib.requestsText.size());
    for (std::map<std::string, Src>::const_iterator it = lib.sources.begin(); it != lib.sources.end(); ++it)
    {
        sb::Sha1Update(&c, it->first.c_str(), it->first.size() + 1);
        const uint32_t n = (uint32_t)it->second.text.size();
        sb::Sha1Update(&c, &n, 4);
        sb::Sha1Update(&c, it->second.text.data(), it->second.text.size());
    }
    const uint32_t vt = sb::VersionTag();
    sb::Sha1Update(&c, &vt, 4);
    sb::Sha1Final(&c, lib.stamp);
}

bool EnsureInputs(Lib& lib)
{
    if (lib.inputsLoaded)
        return true;
    if (!LoadRequests(lib) || !LoadSources(lib))
        return false;
    LoadTechniques(lib);
    lib.pub.assign(lib.reqs.size(), RequestInfo());
    lib.errors.assign(lib.reqs.size(), std::string());
    for (size_t i = 0; i < lib.reqs.size(); ++i)
    {
        RequestInfo& p = lib.pub[i];
        memset(&p, 0, sizeof(p));
        p.key = lib.reqs[i].key.c_str();
        p.stage = lib.reqs[i].stage;
        p.status = Status::Pending;
        p.origin = Origin::None;
        p.program = -1;
        p.error = "";
    }
    ComputeStamp(lib);
    lib.indexUsable = false;
    lib.indexFromPackage = false;
    for (unsigned place = 0; place < shaderplaces::kPlaces && !lib.indexUsable; ++place)
    {
        const std::string path = shaderplaces::ShaderFilePlace(place, lib.cfg.cacheDir, IndexFileName());
        if (!sb::IndexLoad(path.c_str(), &lib.index))
            continue;
        const uint32_t tag = sb::CgIdentityTag();
        lib.indexUsable = memcmp(lib.index.stamp, lib.stamp, 20) == 0 && lib.index.entries.size() == lib.reqs.size() &&
                          (!tag || !lib.index.compilerTag || tag == lib.index.compilerTag);
        lib.indexFromPackage = lib.indexUsable && place == 0u;
        FUELGX_LOG("shader build: request index %s (%s)\n",
                   lib.indexUsable ? "valid" : "stale (sources, requests, options or compiler changed)", path.c_str());
    }
    if (!lib.indexUsable)
    {
        lib.index = sb::Index();
        lib.index.entries.assign(lib.reqs.size(), sb::IndexEntry());
    }
    memcpy(lib.index.stamp, lib.stamp, 20);
    lib.index.compilerTag = sb::CgIdentityTag();
    lib.stats.requests = (uint32_t)lib.reqs.size();
    lib.stats.techniques = (uint32_t)lib.techniques.size();
    lib.stats.indexHit = lib.indexUsable;
    lib.stats.inputsLoaded = true;
    lib.inputsLoaded = true;
    return true;
}

// ---------------------------------------------------------------------------------------------------------
// Manifest <-> meta text stored in the blob
// ---------------------------------------------------------------------------------------------------------
std::string I(int v)
{
    char b[16];
    snprintf(b, sizeof(b), "%d", v);
    return b;
}

std::string SerializeManifest(const hlsl2cg::Manifest& m)
{
    std::string t = "T\t" + I(m.has_color_targets ? m.color_targets : -1) + "\t" + I(m.uses_wpos) + "\n";
    for (size_t i = 0; i < m.samplers.size(); ++i)
    {
        const hlsl2cg::Sampler& s = m.samplers[i];
        t += "S\t" + s.name + "\t" + s.type + "\t" + I(s.unit) + "\t" + I(s.has_register) + "\t" + s.d3d_register + "\n";
    }
    for (size_t i = 0; i < m.uniforms.size(); ++i)
    {
        const hlsl2cg::Uniform& u = m.uniforms[i];
        t += "U\t" + u.name + "\t" + u.type + "\t" + I(u.vs) + "\t" + I(u.has_register) + "\t" + I(u.d3d_register) + "\t" +
             I(u.has_array) + "\t" + u.array + "\t" + I(u.alias_of_c) + "\t" + I(u.has_members) + "\n";
        for (size_t k = 0; k < u.members.size(); ++k)
            t += "M\t" + u.members[k].name + "\t" + u.members[k].d3d_register + "\n";
    }
    for (size_t i = 0; i < m.vs_inputs.size(); ++i)
    {
        const hlsl2cg::VsInput& v = m.vs_inputs[i];
        t += "I\t" + v.name + "\t" + v.usage + "\t" + I(v.index) + "\t" + v.type + "\t" + v.cg + "\n";
    }
    for (size_t i = 0; i < m.outputs.size(); ++i)
        t += "O\t" + m.outputs[i] + "\n";
    return t;
}

void ParseManifest(const std::string& meta, hlsl2cg::Manifest* m)
{
    *m = hlsl2cg::Manifest();
    ForEachLine(meta, [&](const std::string& l) {
        const std::vector<std::string> f = SplitTabs(l);
        if (f.empty())
            return;
        if (f[0] == "T" && f.size() >= 3)
        {
            const int ct = atoi(f[1].c_str());
            m->has_color_targets = ct >= 0;
            m->color_targets = ct >= 0 ? ct : 0;
            m->uses_wpos = atoi(f[2].c_str()) != 0;
        }
        else if (f[0] == "S" && f.size() >= 6)
        {
            hlsl2cg::Sampler s;
            s.name = f[1];
            s.type = f[2];
            s.unit = atoi(f[3].c_str());
            s.has_register = atoi(f[4].c_str()) != 0;
            s.d3d_register = f[5];
            m->samplers.push_back(s);
        }
        else if (f[0] == "U" && f.size() >= 10)
        {
            hlsl2cg::Uniform u;
            u.name = f[1];
            u.type = f[2];
            u.vs = atoi(f[3].c_str()) != 0;
            u.has_register = atoi(f[4].c_str()) != 0;
            u.d3d_register = atoi(f[5].c_str());
            u.has_array = atoi(f[6].c_str()) != 0;
            u.array = f[7];
            u.alias_of_c = atoi(f[8].c_str()) != 0;
            u.has_members = atoi(f[9].c_str()) != 0;
            m->uniforms.push_back(u);
        }
        else if (f[0] == "M" && f.size() >= 3 && !m->uniforms.empty())
        {
            hlsl2cg::UniformMember mm;
            mm.name = f[1];
            mm.d3d_register = f[2];
            m->uniforms.back().members.push_back(mm);
        }
        else if (f[0] == "I" && f.size() >= 6)
        {
            hlsl2cg::VsInput v;
            v.name = f[1];
            v.usage = f[2];
            v.index = atoi(f[3].c_str());
            v.type = f[4];
            v.cg = f[5];
            m->vs_inputs.push_back(v);
        }
        else if (f[0] == "O" && f.size() >= 2)
            m->outputs.push_back(f[1]);
    });
}

// ---------------------------------------------------------------------------------------------------------
// Programs and their parameter map
// ---------------------------------------------------------------------------------------------------------
int D3dRegisterNumber(const std::string& r) // "c12" -> 12
{
    return (r.size() > 1 && (r[0] == 'c' || r[0] == 'C')) ? atoi(r.c_str() + 1) : -1;
}

int ArrayLength(const std::string& a) // "[253]" -> 253
{
    const size_t p = a.find('[');
    return p == std::string::npos ? 0 : atoi(a.c_str() + p + 1);
}

void BuildParams(Prog& p)
{
    using namespace fuelgx;
    const SceGxmProgram* g = p.info.program;
    const uint32_t n = sceGxmProgramGetParameterCount(g);
    p.params.clear();
    p.info.layoutFieldMask = 0;
    p.info.usesVertexC = false;
    p.info.cVec4 = 0;
    for (uint32_t i = 0; i < n; ++i)
    {
        const SceGxmProgramParameter* q = sceGxmProgramGetParameter(g, i);
        ParamUse u;
        memset(&u, 0, sizeof(u));
        const char* nm = sceGxmProgramParameterGetName(q);
        snprintf(u.name, sizeof(u.name), "%s", nm ? nm : "");
        u.category = (uint8_t)sceGxmProgramParameterGetCategory(q);
        u.componentCount = (uint8_t)sceGxmProgramParameterGetComponentCount(q);
        u.arraySize = (uint16_t)sceGxmProgramParameterGetArraySize(q);
        u.resourceIndex = (uint16_t)sceGxmProgramParameterGetResourceIndex(q);
        u.layoutField = -1;
        u.d3dRegister = -1;
        u.d3dVec4 = 0;
        if (u.category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM)
        {
            if (p.info.stage == 1)
            {
                for (int f = 0; f < kFragmentFieldCount; ++f)
                    if (strcmp(u.name, kFragmentFields[f].name) == 0)
                        u.layoutField = (int16_t)f;
                if (strcmp(u.name, "gAlphaTest") == 0)
                    u.layoutField = (int16_t)kFragmentFieldCount;
                else if (strcmp(u.name, "gColorCorrection") == 0)
                    u.layoutField = (int16_t)(kFragmentFieldCount + 1);
                if (u.layoutField >= 0)
                    p.info.layoutFieldMask |= 1ull << u.layoutField;
            }
            else if (strcmp(u.name, "c") == 0)
            {
                p.info.usesVertexC = true;
                p.info.cVec4 = (uint16_t)(u.arraySize);
            }
            // D3D register from the manifest: exact name, or "struct.member"
            for (size_t k = 0; k < p.manifest.uniforms.size(); ++k)
            {
                const hlsl2cg::Uniform& mu = p.manifest.uniforms[k];
                if (mu.name == u.name)
                {
                    if (mu.has_register)
                        u.d3dRegister = (int16_t)mu.d3d_register;
                    u.d3dVec4 = (uint16_t)(mu.has_array ? ArrayLength(mu.array) : 0);
                    if (mu.has_members && !mu.members.empty())
                    {
                        u.d3dRegister = (int16_t)D3dRegisterNumber(mu.members[0].d3d_register);
                        u.d3dVec4 = (uint16_t)mu.members.size();
                    }
                    break;
                }
                const size_t nl = mu.name.size();
                if (strncmp(u.name, mu.name.c_str(), nl) == 0 && u.name[nl] == '.')
                {
                    for (size_t m = 0; m < mu.members.size(); ++m)
                        if (mu.members[m].name == u.name + nl + 1)
                        {
                            u.d3dRegister = (int16_t)D3dRegisterNumber(mu.members[m].d3d_register);
                            u.d3dVec4 = 1;
                        }
                    break;
                }
            }
        }
        p.params.push_back(u);
    }
    p.info.paramCount = (uint32_t)p.params.size();
    p.info.params = p.params.empty() ? nullptr : &p.params[0];
    p.info.colorTargets = p.manifest.has_color_targets ? (uint8_t)p.manifest.color_targets : 0;
    p.info.samplerCount = 0;
    for (size_t k = 0; k < p.manifest.samplers.size() && k < 16; ++k)
    {
        const hlsl2cg::Sampler& s = p.manifest.samplers[k];
        p.info.samplerUnit[k] = (uint8_t)s.unit;
        snprintf(p.info.samplerName[k], sizeof(p.info.samplerName[k]), "%s", s.name.c_str());
        p.info.samplerCount++;
    }
}

int AddProgram(Lib& lib, uint32_t stage, const std::string& blob, const SceGxmProgram* program, uint32_t bytes, void* mem,
               const uint8_t sha[20], const hlsl2cg::Manifest& mf, uint32_t textLen = 0, bool countAsDistinct = true)
{
    Prog* p = new Prog();
    memset(&p->info, 0, sizeof(p->info));
    p->info.stage = (uint8_t)stage;
    p->info.program = program;
    p->info.gxpBytes = bytes;
    memcpy(p->info.sha1Body, sha, 20);
    p->mem = mem;
    p->blob = blob;
    p->textLen = textLen;
    p->isOpaqueVariant = !countAsDistinct;
    p->manifest = mf;
    BuildParams(*p);
    p->info.cBlocks = stage == 0u ? fuelgx::uniform::RegisterBlocksRead(sha) : 0u;
    lib.progs.push_back(p);
    const int idx = (int)lib.progs.size() - 1;
    lib.progByBlob[blob] = idx;
    if (countAsDistinct)
        lib.stats.distinctPrograms = (uint32_t)(idx + 1);
    return idx;
}

// ---------------------------------------------------------------------------------------------------------
// One request
// ---------------------------------------------------------------------------------------------------------
const char* StatusWord(Status s)
{
    switch (s)
    {
    case Status::Ok: return "ok";
    case Status::SkippedTwoColour: return "mrt";
    case Status::TranslateFailed: return "terr";
    case Status::CompileFailed: return "cerr";
    case Status::NoInput: return "noinput";
    default: return "pending";
    }
}
const char* OriginWord(Origin o)
{
    switch (o)
    {
    case Origin::Compiled: return "compiled";
    case Origin::Cache: return "cache";
    case Origin::CacheIndex: return "index";
    default: return "none";
    }
}

void Journal(Lib& lib, uint32_t i, uint32_t warnings, uint32_t textLen)
{
    if (lib.cfg.journal.empty())
        return;
    const RequestInfo& r = lib.pub[i];
    std::string err = r.error ? r.error : "";
    for (size_t k = 0; k < err.size(); ++k)
        if (err[k] == '\t' || err[k] == '\n' || err[k] == '\r')
            err[k] = ' ';
    const struct mallinfo mi = mallinfo();
    char head[160];
    snprintf(head, sizeof(head), "%u\t%s\t%s\t%s\t", (unsigned)i, r.stage ? "PS" : "VS", StatusWord(r.status), OriginWord(r.origin));
    std::string l = head;
    l += sb::Hex(r.sha1Body, 20) + "\t" + sb::Hex(r.sha1Full, 20);
    char nums[160];
    snprintf(nums, sizeof(nums), "\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%d\t", (unsigned)textLen, (unsigned)r.translateUsec,
             (unsigned)r.compileUsec, (unsigned)r.loadUsec, (unsigned)r.gxpBytes, (unsigned)warnings,
             (unsigned)((unsigned)mi.arena / 1024u), (int)r.program);
    l += nums;
    l += std::string(r.key) + "\t" + err + "\n";
    sb::AppendFile(lib.cfg.journal.c_str(), l.data(), l.size());
}

void SetIndex(Lib& lib, uint32_t i, char status, const std::string& blob, const uint8_t body[20], const uint8_t full[20])
{
    sb::IndexEntry& e = lib.index.entries[i];
    e.status = status;
    e.blob = blob;
    memcpy(e.sha1Body, body, 20);
    memcpy(e.sha1Full, full, 20);
}

void NoteSkippedBody(Lib& lib, const uint8_t body[20])
{
    const std::string h = sb::Hex(body, 20);
    if (std::find(lib.skippedHashes.begin(), lib.skippedHashes.end(), h) == lib.skippedHashes.end())
    {
        lib.skippedHashes.push_back(h);
        lib.stats.skippedTwoColourDistinct = (uint32_t)lib.skippedHashes.size();
    }
}

void Finish(Lib& lib, uint32_t i, Status st, Origin o, int prog, const std::string& err, uint32_t warnings = 0,
            uint32_t textLen = 0)
{
    RequestInfo& r = lib.pub[i];
    r.status = st;
    r.origin = o;
    r.program = prog;
    if (prog >= 0)
    {
        r.gxpBytes = lib.progs[prog]->info.gxpBytes;
        if (lib.progs[prog]->sampleRequest < 0)
            lib.progs[prog]->sampleRequest = (int32_t)i;
    }
    lib.errors[i] = err.substr(0, err.find('\n'));
    r.error = lib.errors[i].c_str();
    BuildStats& s = lib.stats;
    switch (st)
    {
    case Status::Ok: s.okRequests++; break;
    case Status::SkippedTwoColour: s.skippedTwoColour++; break;
    case Status::TranslateFailed: s.translateFailed++; break;
    case Status::CompileFailed: s.compileFailed++; break;
    case Status::NoInput: s.noInput++; break;
    default: break;
    }
    Journal(lib, i, warnings, textLen);
}

// The packs of the request table: one read whole (nearly all of it is needed), and the card's for what a package's lacks.
struct BasePacks
{
    sb::Pack whole;
    sb::PackFile more;
};

sb::LoadResult LoadBaseBlob(const Lib& lib, const BasePacks& packs, const std::string& blob, uint32_t stage, sb::Blob* b, bool* fromPack)
{
    const uint32_t vtag = sb::VersionTag(), ctag = sb::CgIdentityTag();
    *fromPack = sb::PackBlobLoad(packs.whole, blob, stage, vtag, ctag, b) == sb::LoadResult::Hit ||
                sb::PackFileBlobLoad(packs.more, blob, stage, vtag, ctag, b) == sb::LoadResult::Hit;
    return *fromPack ? sb::LoadResult::Hit : sb::BlobLoad(lib.cfg.cacheDir.c_str(), blob, stage, vtag, ctag, b);
}

// Returns false when the per-launch compile limit stopped the request (not marked done).
bool ProcessRequest(Lib& lib, uint32_t i, const BasePacks& packs)
{
    const Req& rq = lib.reqs[i];
    RequestInfo& pub = lib.pub[i];
    BuildStats& st = lib.stats;
    const uint32_t vtag = sb::VersionTag();
    const uint32_t ctag = sb::CgIdentityTag();
    const char* cdir = lib.cfg.cacheDir.c_str();

    // 1. the request index: no translation when the blob is there
    if (lib.indexUsable)
    {
        const sb::IndexEntry& e = lib.index.entries[i];
        if (e.status != '-')
        {
            memcpy(pub.sha1Body, e.sha1Body, 20);
            memcpy(pub.sha1Full, e.sha1Full, 20);
            if (e.status == 'm')
            {
                NoteSkippedBody(lib, e.sha1Body);
                Finish(lib, i, Status::SkippedTwoColour, Origin::CacheIndex, -1, "");
                st.viaIndex++;
                return true;
            }
            if (e.status == 't' || e.status == 'c')
            {
                Finish(lib, i, e.status == 't' ? Status::TranslateFailed : Status::CompileFailed, Origin::CacheIndex, -1,
                       "failed in an earlier boot (cached verdict; delete the cache folder to retry)");
                st.viaIndex++;
                return true;
            }
            if (e.status == 'o')
            {
                std::map<std::string, int>::iterator it = lib.progByBlob.find(e.blob);
                if (it != lib.progByBlob.end())
                {
                    memcpy(pub.sha1Body, e.sha1Body, 20);
                    Finish(lib, i, Status::Ok, Origin::CacheIndex, it->second, "");
                    st.viaIndex++;
                    st.loadedFromCache++;
                    return true;
                }
                const uint64_t t0 = sb::NowUsec();
                sb::Blob b;
                bool fromPack = false;
                const sb::LoadResult ir = LoadBaseBlob(lib, packs, e.blob, rq.stage, &b, &fromPack);
                if (ir == sb::LoadResult::Corrupt)
                    st.cacheBlobsCorrupt++;
                if (ir == sb::LoadResult::Hit)
                {
                    hlsl2cg::Manifest mf;
                    ParseManifest(b.meta, &mf);
                    const int pi = AddProgram(lib, rq.stage, e.blob, b.program, b.programSize, b.mem, b.sha1, mf, b.textLen);
                    pub.loadUsec = (uint32_t)(sb::NowUsec() - t0);
                    st.loadUsec += pub.loadUsec;
                    Finish(lib, i, Status::Ok, Origin::CacheIndex, pi, "");
                    st.viaIndex++;
                    st.loadedFromCache++;
                    if (fromPack)
                        st.viaPack++;
                    return true;
                }
                st.loadUsec += sb::NowUsec() - t0;
                // blob missing / stale / damaged: fall through and rebuild this request
            }
        }
    }

    // 2. translate
    const hlsl2cg::Options opt = TranslateOptions(rq);
    hlsl2cg::Result tr;
    uint64_t t0 = sb::NowUsec();
    const bool ok = hlsl2cg::translate(rq.file, opt, ResolveSource, &lib.sources, &tr);
    pub.translateUsec = (uint32_t)(sb::NowUsec() - t0);
    st.translateUsec += pub.translateUsec;
    st.translated++;
    SampleHeap(st);
    if (!ok)
    {
        memset(pub.sha1Full, 0, 20);
        const uint8_t zero[20] = {};
        SetIndex(lib, i, 't', "", zero, zero);
        Finish(lib, i, Status::TranslateFailed, Origin::None, -1, tr.error);
        return true;
    }
    sb::Sha1(tr.cg.data(), tr.cg.size(), pub.sha1Full);
    size_t bodyAt = 0;
    for (int nl = 0; nl < 2; ++nl)
    {
        bodyAt = tr.cg.find('\n', bodyAt);
        if (bodyAt == std::string::npos)
        {
            bodyAt = tr.cg.size();
            break;
        }
        ++bodyAt;
    }
    sb::Sha1(tr.cg.data() + bodyAt, tr.cg.size() - bodyAt, pub.sha1Body);
    const uint32_t textLen = (uint32_t)(tr.cg.size() - bodyAt);

    // 3. two colour outputs are dropped by decision
    if (rq.stage == 1 && tr.manifest.has_color_targets && tr.manifest.color_targets >= 2)
    {
        NoteSkippedBody(lib, pub.sha1Body);
        SetIndex(lib, i, 'm', "", pub.sha1Body, pub.sha1Full);
        Finish(lib, i, Status::SkippedTwoColour, Origin::None, -1, "", 0, textLen);
        return true;
    }

    // 4. same body already in the table, in the cache, or compile
    const std::string blob = sb::BlobName(rq.stage, pub.sha1Body, vtag);
    std::map<std::string, int>::iterator it = lib.progByBlob.find(blob);
    if (it != lib.progByBlob.end())
    {
        SetIndex(lib, i, 'o', blob, pub.sha1Body, pub.sha1Full);
        Finish(lib, i, Status::Ok, Origin::Cache, it->second, "", 0, textLen);
        st.loadedFromCache++;
        return true;
    }
    t0 = sb::NowUsec();
    sb::Blob b;
    bool fromPack = false;
    const sb::LoadResult lr = LoadBaseBlob(lib, packs, blob, rq.stage, &b, &fromPack);
    if (lr == sb::LoadResult::Hit)
    {
        if (memcmp(b.sha1, pub.sha1Body, 20) != 0) // 64-bit name collision: refuse the blob
        {
            free(b.mem);
        }
        else
        {
            hlsl2cg::Manifest mf;
            ParseManifest(b.meta, &mf);
            const int pi = AddProgram(lib, rq.stage, blob, b.program, b.programSize, b.mem, b.sha1, mf, b.textLen);
            pub.loadUsec = (uint32_t)(sb::NowUsec() - t0);
            st.loadUsec += pub.loadUsec;
            SetIndex(lib, i, 'o', blob, pub.sha1Body, pub.sha1Full);
            Finish(lib, i, Status::Ok, Origin::Cache, pi, "", 0, textLen);
            st.loadedFromCache++;
            if (fromPack)
                st.viaPack++;
            return true;
        }
    }
    if (lr == sb::LoadResult::Corrupt)
        st.cacheBlobsCorrupt++;

    if (lib.cfg.maxCompiles && st.compiled >= lib.cfg.maxCompiles)
        return false;
    sb::CgResult cr;
    const bool cok = sb::CgCompileEx(rq.key.c_str(), "main", tr.cg.c_str(),
                                     rq.stage ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP, true, &cr);
    st.compiled++;
    pub.compileUsec = cr.usec;
    st.compileUsec += cr.usec;
    SampleHeap(st);
    if (!cok)
    {
        FUELGX_LOG("shader build: compile failed %s: %s\n", rq.key.c_str(), cr.firstError);
        const uint8_t* z = pub.sha1Body;
        if (ctag) // without a compiler this is no verdict on the program
            SetIndex(lib, i, 'c', "", z, pub.sha1Full);
        Finish(lib, i, Status::CompileFailed, Origin::Compiled, -1, cr.firstError, cr.warnings, textLen);
        return true;
    }
    if (sceGxmProgramCheck(cr.program) < 0)
    {
        free((void*)cr.program);
        SetIndex(lib, i, 'c', "", pub.sha1Body, pub.sha1Full);
        Finish(lib, i, Status::CompileFailed, Origin::Compiled, -1, "sceGxmProgramCheck rejected the compiled program", cr.warnings, textLen);
        return true;
    }
    if (sb::BlobStore(cdir, blob, rq.stage, vtag, ctag, pub.sha1Body, textLen, cr.program, cr.size, SerializeManifest(tr.manifest)))
        st.cacheBlobsWritten++;
    else
        FUELGX_LOG("shader cache: could not write %s\n", blob.c_str());
    const int pi = AddProgram(lib, rq.stage, blob, cr.program, cr.size, (void*)cr.program, pub.sha1Body, tr.manifest, textLen);
    SetIndex(lib, i, 'o', blob, pub.sha1Body, pub.sha1Full);
    Finish(lib, i, Status::Ok, Origin::Compiled, pi, "", cr.warnings, textLen);
    return true;
}

void StoreIndex(Lib& lib)
{
    if (!lib.inputsLoaded)
        return;
    sb::MakeDirs(lib.cfg.cacheDir.c_str());
    if (!sb::IndexStore(IndexPath(lib.cfg.cacheDir).c_str(), lib.index))
        FUELGX_LOG("shader cache: could not write index.txt\n");
}

void StorePackIfComplete(Lib& lib)
{
    BuildStats& st = lib.stats;
    if (!st.complete || lib.cfg.stride != 1 || lib.progs.empty())
        return;
    if (st.packHit && st.viaPack == lib.progs.size() && st.cacheBlobsWritten == 0)
        return;

    std::vector<sb::PackStoreItem> items;
    items.reserve(lib.progs.size());
    for (size_t i = 0; i < lib.progs.size(); ++i)
    {
        const Prog& p = *lib.progs[i];
        if (p.isOpaqueVariant || p.blob.empty() || !p.info.program || p.info.gxpBytes < 16u)
            continue;
        sb::PackStoreItem it;
        it.name = p.blob.c_str();
        it.stage = p.info.stage;
        it.sha1 = p.info.sha1Body;
        it.textLen = p.textLen;
        it.program = p.info.program;
        it.programSize = p.info.gxpBytes;
        it.meta = SerializeManifest(p.manifest);
        items.push_back(it);
    }
    if (items.empty())
        return;

    const std::string packPath = PackPath(lib.cfg.cacheDir);
    const uint64_t t0 = sb::NowUsec();
    if (sb::PackStore(packPath.c_str(), sb::VersionTag(), sb::CgIdentityTag(), items.data(), (uint32_t)items.size()))
    {
        st.packWritten = true;
        FUELGX_LOG("shader cache: wrote %s (%u programs, %u us)\n", sb::kPackFileName, (unsigned)items.size(),
                   (unsigned)(sb::NowUsec() - t0));
    }
    else
    {
        FUELGX_LOG("shader cache: could not write %s\n", sb::kPackFileName);
    }
}

// ---------------------------------------------------------------------------------------------------------
// Phase 1
// ---------------------------------------------------------------------------------------------------------
std::atomic<uint32_t> g_workStep{0u}, g_workDone{0u}, g_workTotal{0u}; // WorkDone

void BeginWork(uint32_t step, uint32_t total)
{
    g_workDone.store(0u);
    g_workTotal.store(total);
    g_workStep.store(step);
}

bool Phase1(Lib& lib)
{
    BuildStats& st = lib.stats;
    const uint64_t t0 = sb::NowUsec();
    {
        const struct mallinfo mi = mallinfo();
        st.heapArenaBeforeKiB = (uint32_t)((unsigned)mi.arena / 1024u);
    }
    if (!EnsureInputs(lib))
    {
        st.phase1Done = true;
        return false;
    }
    const uint32_t stride = lib.cfg.stride ? lib.cfg.stride : 1;
    st.selected = 0;
    for (uint32_t i = 0; i < lib.reqs.size(); i += stride)
        st.selected++;
    BeginWork(1u, st.selected);

    BasePacks packs;
    std::string packPath;
    unsigned place = 0;
    const uint64_t packT0 = sb::NowUsec();
    for (; place < shaderplaces::kPlaces && !packs.whole.valid; ++place)
    {
        packPath = shaderplaces::ShaderFilePlace(place, lib.cfg.cacheDir, PackFileName());
        sb::PackLoad(packPath.c_str(), sb::VersionTag(), sb::CgIdentityTag(), &packs.whole);
    }
    if (packs.whole.valid)
    {
        st.packHit = true;
        st.packReadUsec = sb::NowUsec() - packT0;
        st.loadUsec += st.packReadUsec;
    }
    // Game files of another edition: programs this console compiled for them earlier lie in a pack on the card.
    if (!lib.indexFromPackage && place < shaderplaces::kPlaces)
        sb::PackFileOpen(PackPath(lib.cfg.cacheDir).c_str(), sb::VersionTag(), sb::CgIdentityTag(), &packs.more);
    FUELGX_LOG("shader build: %u requests, %u selected, index %s, pack %s (%s, %u entries, %u us; %u more on the card)\n",
               (unsigned)lib.reqs.size(), (unsigned)st.selected, lib.indexUsable ? "valid" : "not usable",
               packs.whole.valid ? "hit" : "miss", packPath.c_str(), (unsigned)packs.whole.entryCount, (unsigned)st.packReadUsec,
               (unsigned)packs.more.entryCount);
    bool complete = true;
    uint32_t sinceIndex = 0;
    for (uint32_t i = 0; i < lib.reqs.size(); i += stride)
    {
        const uint32_t compiledBefore = st.compiled;
        if (compiledBefore) // a long build must not let the console sleep
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
        if (!ProcessRequest(lib, i, packs))
        {
            complete = false;
            break;
        }
        st.processed++;
        lib.processed = st.processed;
        g_workDone.store(st.processed);
        if (st.compiled != compiledBefore && ++sinceIndex >= 200)
        {
            StoreIndex(lib);
            sinceIndex = 0;
        }
        if (st.processed % 250 == 0)
            FUELGX_LOG("shader build: %u/%u requests (compiled %u, translated %u, cache %u)\n", (unsigned)st.processed,
                       (unsigned)st.selected, (unsigned)st.compiled, (unsigned)st.translated, (unsigned)st.loadedFromCache);
    }
    sb::PackFree(&packs.whole);
    sb::PackFileClose(&packs.more);
    if (!lib.indexUsable || st.compiled > 0 || st.translated > 0)
        StoreIndex(lib);
    st.complete = complete;
    StorePackIfComplete(lib);
    lib.phase1Done = true;
    st.phase1Done = true;
    st.totalUsec += sb::NowUsec() - t0;
    st.compilerLoaded = sb::CgLoaded();
    st.compilerModuleKiB = sb::CgModuleKiB();
    snprintf(st.compilerVersion, sizeof(st.compilerVersion), "%s", sb::CgVersion());
    {
        const struct mallinfo mi = mallinfo();
        st.heapArenaAfterKiB = (uint32_t)((unsigned)mi.arena / 1024u);
    }
    SampleHeap(st);
    FUELGX_LOG("shader build: phase 1 %s (%u us): ok %u, two-colour skipped %u (%u distinct), translate failed %u, compile failed %u; "
               "compiled %u, from cache %u (%u via index, %u via pack)\n",
               complete ? "complete" : "INCOMPLETE (compile limit)", (unsigned)st.totalUsec,
               (unsigned)st.okRequests, (unsigned)st.skippedTwoColour,
               (unsigned)st.skippedTwoColourDistinct, (unsigned)st.translateFailed, (unsigned)st.compileFailed,
               (unsigned)st.compiled, (unsigned)st.loadedFromCache, (unsigned)st.viaIndex, (unsigned)st.viaPack);
    return true;
}

int WorkerMain(SceSize, void*)
{
    Lib& lib = L();
    Phase1(lib);
    lib.workerState = 2;
    return 0;
}

// ---------------------------------------------------------------------------------------------------------
// Phase 2
// ---------------------------------------------------------------------------------------------------------
void Phase2(Lib& lib, SceGxmShaderPatcher* patcher)
{
    const uint64_t t0 = sb::NowUsec();
    lib.patcher = patcher;
    uint32_t n = 0;
    for (size_t i = 0; i < lib.progs.size(); ++i)
    {
        Prog& p = *lib.progs[i];
        if (p.info.patcherId)
        {
            n++;
            continue;
        }
        SceGxmShaderPatcherId id = nullptr;
        fuelgx::load_turn::Require("shader program");
        const int r = sceGxmShaderPatcherRegisterProgram(patcher, p.info.program, &id);
        if (r < 0)
        {
            FUELGX_LOG("FAIL RegisterProgram(%s) -> 0x%08X\n", p.blob.c_str(), (unsigned)r);
            continue;
        }
        p.info.patcherId = id;
        n++;
    }
    lib.stats.registeredPrograms = n;
    lib.stats.registerUsec += sb::NowUsec() - t0;
    lib.stats.registered = n == lib.progs.size();
    FUELGX_LOG("shader build: registered %u of %u programs (%u us)\n", (unsigned)n, (unsigned)lib.progs.size(),
               (unsigned)(sb::NowUsec() - t0));
}

} // namespace

bool fuelgx::gxm::sb::ShaderLodBias()
{
    static int mode = -1;
    if (mode < 0)
    {
        SceIoStat st;
        mode = sceIoGetstat("ux0:/data/fuelgx/shader_lod_bias.flag", &st) >= 0 ? 1 : 0;
        FUELGX_LOG("mip LOD bias: %s\n", mode ? "in the pixel shaders (emulator mode)" : "in the texture control words");
    }
    return mode != 0;
}

uint32_t fuelgx::gxm::sb::VersionTag()
{
    static uint32_t tag = 0;
    if (!tag)
    {
        std::string s = std::string("fuelgx-shader|blob") + I((int)kBlobFormat) + "|" + kTranslatorTag + "|" + kOptionsTag;
        if (ShaderLodBias())
            s += "|lodbias|cubestrip";
        tag = Crc32(s.data(), s.size());
    }
    return tag;
}

void fuelgx::gxm::sb::NoteMiss(const char* name, const char* what, uint32_t translateUsec, uint32_t compileUsec)
{
    if (!BuildFinished())
        return;
    g_lib->stats.misses++;
    FUELGX_LOG("shader MISS %s (%s): translate %u us, compile %u us\n", name, what, (unsigned)translateUsec, (unsigned)compileUsec);
}

const char* fuelgx::gxm::sb::CacheDir()
{
    return (g_lib ? g_lib->cfg.cacheDir : g_cfgInit.cacheDir).c_str();
}

// ---------------------------------------------------------------------------------------------------------
// Internal entry points (gxm_internal.h "shaders" block)
// ---------------------------------------------------------------------------------------------------------
namespace fuelgx
{
namespace gxm
{

float ShaderBuildRun(SceGxmShaderPatcher* patcher, uint32_t mask)
{
    Lib& lib = L();
    if (mask == 0)
        return lib.stats.selected ? (float)lib.processed / (float)lib.stats.selected : 0.0f;
    if (lib.workerState == 1)
        return lib.stats.selected ? 0.98f * (float)lib.processed / (float)lib.stats.selected : 0.0f;
    if (lib.thread >= 0)
    {
        sceKernelWaitThreadEnd(lib.thread, nullptr, nullptr);
        sceKernelDeleteThread(lib.thread);
        lib.thread = -1;
    }
    if (!lib.phase1Done && !Phase1(lib))
        return -1.0f;
    if (!lib.stats.inputsLoaded)
        return -1.0f;
    if (!lib.stats.complete)
        return lib.stats.selected ? 0.98f * (float)lib.stats.processed / (float)lib.stats.selected : 0.0f;
    if (!lib.stats.registered)
        Phase2(lib, patcher);
    if (lib.cfg.releaseAfter && lib.stats.compiled > 0 && sb::CgLoaded())
    {
        // Compile pass finished: give the compiler's memory back (docs/SHADERS.md "The compiler").
        fuelgx_cg_release();
        lib.stats.compilerReleased = true;
        const struct mallinfo mi = mallinfo();
        lib.stats.heapArenaAfterKiB = (uint32_t)((unsigned)mi.arena / 1024u);
    }
    return lib.stats.registered ? 1.0f : 0.99f;
}

bool ShaderBuildStartWorker()
{
    Lib& lib = L();
    if (lib.workerState != 0 || lib.thread >= 0)
        return true; // already started (or finished): the worker is a one-shot
    if (lib.phase1Done)
        return true;
    lib.workerState = 1;
    // Priority a little below the calling thread, so rendering is not starved. Stack: the translator recurses
    // (struct / constructor nesting up to 64), the compiler's needs are unknown.
    const int prio = sceKernelGetThreadCurrentPriority() + 8;
    lib.thread = sceKernelCreateThread("fuelgx_shaderbuild", WorkerMain, prio, lib.cfg.stackKiB * 1024, 0, 0, nullptr);
    if (lib.thread < 0)
    {
        FUELGX_LOG("FAIL sceKernelCreateThread(shader worker) -> 0x%08X\n", (unsigned)lib.thread);
        lib.thread = -1;
        lib.workerState = 0;
        return false;
    }
    const int r = sceKernelStartThread(lib.thread, 0, nullptr);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceKernelStartThread(shader worker) -> 0x%08X\n", (unsigned)r);
        sceKernelDeleteThread(lib.thread);
        lib.thread = -1;
        lib.workerState = 0;
        return false;
    }
    return true;
}

void ShaderBuildRelease(SceGxmShaderPatcher* patcher)
{
    gameshader::DropDrawMemo();
    if (!g_lib)
        return;
    Lib& lib = *g_lib;
    if (lib.thread >= 0)
    {
        sceKernelWaitThreadEnd(lib.thread, nullptr, nullptr);
        sceKernelDeleteThread(lib.thread);
        lib.thread = -1;
    }
    for (std::map<uint64_t, SceGxmFragmentProgram*>::iterator it = lib.fragPrograms.begin(); it != lib.fragPrograms.end(); ++it)
        if (patcher && it->second)
            sceGxmShaderPatcherReleaseFragmentProgram(patcher, it->second);
    for (size_t i = 0; i < lib.progs.size(); ++i)
    {
        Prog* p = lib.progs[i];
        if (patcher && p->info.patcherId)
            sceGxmShaderPatcherUnregisterProgram(patcher, p->info.patcherId);
        free(p->mem);
        delete p;
    }
    Cfg keep = lib.cfg;
    delete g_lib;
    g_lib = nullptr;
    g_cfgInit = keep;
}

} // namespace gxm
} // namespace fuelgx

// ---------------------------------------------------------------------------------------------------------
// Public API (fuelgx/shader_build.h)
// ---------------------------------------------------------------------------------------------------------
namespace fuelgx
{
namespace shaders
{

void Configure(const Config& c)
{
    Cfg n;
    n.dataDir = c.dataDir ? c.dataDir : n.dataDir;
    n.cacheDir = c.cacheDir ? c.cacheDir : n.cacheDir;
    n.journal = c.journalPath ? c.journalPath : "";
    n.stride = c.stride ? c.stride : 1;
    n.maxCompiles = c.maxCompiles;
    n.stackKiB = c.workerStackKiB ? c.workerStackKiB : 1024;
    n.releaseAfter = c.releaseCompilerAfterBuild;
    g_cfgInit = n;
    if (g_lib)
        g_lib->cfg = n;
}

const BuildStats& Stats() { return L().stats; }
bool BuildFinished() { return g_lib && g_lib->stats.complete && g_lib->stats.registered; }
uint32_t RequestCount() { return g_lib ? (uint32_t)g_lib->pub.size() : 0; }
const RequestInfo* Request(uint32_t i) { return g_lib && i < g_lib->pub.size() ? &g_lib->pub[i] : nullptr; }
uint32_t ProgramCount() { return g_lib ? (uint32_t)g_lib->progs.size() : 0; }
const ProgramInfo* Program(uint32_t i) { return g_lib && i < g_lib->progs.size() ? &g_lib->progs[i]->info : nullptr; }
uint32_t TechniqueCount() { return g_lib ? (uint32_t)g_lib->techniques.size() : 0; }
const Technique* TechniqueAt(uint32_t i) { return g_lib && i < g_lib->techniques.size() ? &g_lib->techniques[i] : nullptr; }

const Technique* FindTechnique(uint8_t variant, uint32_t shaderId, uint8_t kind, uint8_t flags, uint16_t mask)
{
    if (!g_lib)
        return nullptr;
    const std::vector<Technique>& t = g_lib->techniques;
    size_t lo = 0, hi = t.size();
    while (lo < hi)
    {
        const size_t mid = (lo + hi) / 2;
        const Technique& a = t[mid];
        bool less;
        if (a.variant != variant) less = a.variant < variant;
        else if (a.shaderId != shaderId) less = a.shaderId < shaderId;
        else if (a.kind != kind) less = a.kind < kind;
        else if (a.flags != flags) less = a.flags < flags;
        else less = a.mask < mask;
        if (less)
            lo = mid + 1;
        else
            hi = mid;
    }
    if (lo < t.size() && t[lo].variant == variant && t[lo].shaderId == shaderId && t[lo].kind == kind &&
        t[lo].flags == flags && t[lo].mask == mask)
        return &t[lo];
    return nullptr;
}

SceGxmFragmentProgram* GetFragmentProgramEx(uint32_t ps, uint32_t vs, int variant,
                                            SceGxmOutputRegisterFormat outputFormat)
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher || ps >= g_lib->progs.size() || vs >= g_lib->progs.size() ||
        variant < 0 || variant >= kFragmentVariantsPerShader)
        return nullptr;
    Lib& lib = *g_lib;
    const Prog& pp = *lib.progs[ps];
    const Prog& vp = *lib.progs[vs];
    if (pp.info.stage != 1 || vp.info.stage != 0 || !pp.info.patcherId || !vp.info.patcherId)
        return nullptr;
    uint32_t fmtTag = 0u;
    int effVariant = variant;
    if (outputFormat == SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT)
    {
        fmtTag = 1u;
        effVariant = 0; // F32_R targets do not support alpha blending; collapse to unblended ALL-mask key
    }
    else if (outputFormat == SCE_GXM_OUTPUT_REGISTER_FORMAT_HALF4)
    {
        fmtTag = 2u;
    }
    else if (outputFormat != SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4)
    {
        fmtTag = 3u;
    }
    const uint64_t key = ((uint64_t)fmtTag << 56) | ((uint64_t)ps << 40) | ((uint64_t)vs << 8) | (uint64_t)effVariant;
    Lib::FpCacheEntry& ce = lib.fpCache[(key ^ (key >> 11) ^ (key >> 40)) & (Lib::kFpCacheSize - 1u)];
    if (ce.fp && ce.key == key)
        return ce.fp;
    std::map<uint64_t, SceGxmFragmentProgram*>::iterator it = lib.fragPrograms.find(key);
    if (it != lib.fragPrograms.end())
    {
        ce.key = key;
        ce.fp = it->second;
        return it->second;
    }
    SceGxmBlendInfo bi;
    if (outputFormat == SCE_GXM_OUTPUT_REGISTER_FORMAT_FLOAT)
    {
        bi = gxm::MakeBlendInfo((uint8_t)SCE_GXM_COLOR_MASK_ALL);
    }
    else
    {
        const int blendIdx = effVariant / kFragmentMaskVariants;
        const int maskIdx = effVariant % kFragmentMaskVariants;
        const uint8_t colorMask = ColorMaskFromFlags((uint32_t)maskIdx << 2);
        bi = gxm::MakeBlendInfo(blendIdx != 0, (BlendMode)(blendIdx ? blendIdx - 1 : 0), colorMask);
    }
    SceGxmFragmentProgram* fp = nullptr;
    const uint64_t start = sb::NowUsec();
    fuelgx::load_turn::Require("shader program");
    const int r = sceGxmShaderPatcherCreateFragmentProgram(lib.patcher, pp.info.patcherId, outputFormat,
                                                           SCE_GXM_MULTISAMPLE_NONE, &bi, vp.info.program, &fp);
    perf::AddColumn(perf::kColShaderMake, (uint32_t)(sb::NowUsec() - start));
    if (r < 0)
    {
        FUELGX_LOG("FAIL CreateFragmentProgram(ps %u, vs %u, variant %d, fmt %u) -> 0x%08X\n",
                   (unsigned)ps, (unsigned)vs, variant, (unsigned)fmtTag, (unsigned)r);
        return nullptr;
    }
    lib.fragPrograms[key] = fp;
    ce.key = key;
    ce.fp = fp;
    return fp;
}

SceGxmFragmentProgram* GetFragmentProgram(uint32_t ps, uint32_t vs, int variant)
{
    return GetFragmentProgramEx(ps, vs, variant, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4);
}

uint32_t FragmentProgramCount() { return g_lib ? (uint32_t)g_lib->fragPrograms.size() : 0; }

namespace
{

// ---- keys of the pixel variants -----------------------------------------------------------------------------------
enum : uint32_t
{
    kVarOpaque = 1u << 0,
    kVarO3 = 1u << 1,
    kVarHalf = 1u << 2,
    kVarDry = 1u << 3,
    kVarDirectBb = 1u << 4,
    kVarTierShift = 5,
    kVarTierMask = 3u << kVarTierShift,
    kVarFast = 1u << 7, // the pixel or vertex half of a fast pair (src/fast_shaders)
    kVarReadsShift = 8,
    kVarReadsMask = 7u << kVarReadsShift,
    kVarSoft = 1u << 11,
    // Vertex half: what the pixel half expects of it beyond the defines of the vertex request.
    kVarFastDecal = 1u << 12,
    kVarFastBroken = 1u << 13,
    kVarFastCube = 1u << 14,
    kVarFlatTracks = 1u << 15, // pixel half of the wheel tracks
    // A half of a fast pair at night: the headlights (FUEL_HEAD), and near them the ground's relief (FUEL_HEAD_NEAR).
    kVarNear = 1u << 16,
    kVarGloss = 1u << 17, // both halves of the ground's fast pair: the sun mirrored in it (tunable groundgloss)
    kVarExt = 1u << 18, // both halves of the ground's fast pair by day, with a decal: extinction above 1 arrives (tunable groundext)
    kVarNight = 1u << 19,
    kVarScreen = 1u << 20, // additive RotShape cards (mist, glows) drawn directly to the back buffer
    // Pixel half of a fast mesh pair for a blended draw: alpha before the tone curve. Both halves of smoke for BlendMode::Smoke.
    kVarPremultiplied = 1u << 21,
    kVarWet = 1u << 22, // both halves of the ground's fast pair: with the sky in it, for rain
    kVarWide = 1u << 23, // both halves, instead of kVarSoft: the blurred shadow (soft_fp.inc)
    kVarHaze = 1u << 24, // vertex half of a mesh: the haze of its object (object_haze.h) in place of scatteringbase
    kVarSkinBlend = 1u << 25, // vertex half of a mesh with four bones: kBlendMatrices in place of Blend4
    kVarFoam = 1u << 27, // cheap lake with the foam of its shores (tunable lakefoam)
};
// Part of the file names. Raise it with every change of VariantSource, FastSource or src/fast_shaders, so that older files are
// not taken for new ones. All letters are used up; two kinds may share a sign, their keys differ (wide, cube map).
constexpr char kVariantVersion = 'c';
constexpr char kWideVersion = 'o';     // for the pairs with soft_fp.inc
constexpr char kWideNightVersion = '9'; // and at night
constexpr char kFastMeshVersion = 'g'; // for src/fast_shaders/mesh_fp.inc alone
constexpr char kNightVersion = '9';    // for the night halves of the fast pairs (head_vp.inc and the FUEL_HEAD parts)
constexpr char kShadeVersion = 'l';      // for the vertex halves with shade_vp.inc, by day
constexpr char kShadeNightVersion = '9'; // and at night
constexpr char kFastPartsVersion = 'f'; // for src/fast_shaders/parts_*.inc alone
constexpr char kCheapPuddleVersion = 't'; // for the cheap (tier 3) form of ph_water_puddle alone
constexpr char kCheapWaterVersion = 'm';  // for the cheap form of the lake and river shaders
constexpr char kSplashVersion = 'u';      // for the Performance and Quality form of the splash (kVarScreen)
constexpr char kGlossVersion = '4';       // for both halves of the ground with kVarGloss
constexpr char kScreenMudVersion = 'v';   // and for that of mud and dirt

bool HasDefine(const std::vector<std::string>& defines, const char* name)
{
    return std::find(defines.begin(), defines.end(), name) != defines.end();
}

// What the choice of a variant asks about a request, as bits: comparing the names of its defines took most of the shader
// check, which asks for every pair of programs and every setting.
enum : uint16_t
{
    kHasShadowMap = 1u,
    kHasOmni = 2u,
    kHasNormal = 4u,
    kHasNormalLocal = 8u,
    kHasNoDecal = 16u,
    kHasBroken = 32u,
    kHasCubemap = 64u,
    kHasNoWetness = 128u,
    kOfGround = 1u << 8, // the file, without its ending
    kOfPlants = 2u << 8,
    kOfTracks = 3u << 8,
    kOfParts = 4u << 8,
    kOfMesh = 5u << 8,
    kOfSkin = 6u << 8,
    kOfWater = 7u << 8,
    kOfMask = 7u << 8,
    kHasAddNormalLocal = 1u << 11,
    kOfVehicle = 1u << 12, // vertex programs of vehicles and riders
    kFourBones = 1u << 13,
    kTraitsKnown = 1u << 15,
};

uint16_t TraitsOf(const Req& rq)
{
    uint32_t t = kTraitsKnown;
    const std::pair<const char*, uint16_t> defines[] = {
        {"bShadowMap", kHasShadowMap}, {"bOmni", kHasOmni},       {"bNormal", kHasNormal},   {"bNormalLocal", kHasNormalLocal},
        {"bNoDecal", kHasNoDecal},     {"bBroken", kHasBroken},   {"bCubemap", kHasCubemap}, {"bNoWetness", kHasNoWetness},
        {"bAddNormalLocal", kHasAddNormalLocal}};
    for (const std::pair<const char*, uint16_t>& d : defines)
        t |= HasDefine(rq.defines, d.first) ? d.second : 0u;
    const std::pair<const char*, uint16_t> files[] = {{"ground", kOfGround},   {"ground_rotshape", kOfPlants}, {"decal", kOfTracks},
                                                      {"scat_part", kOfParts}, {"scat_mesh", kOfMesh},         {"scat_skin", kOfSkin},
                                                      {"ground_water", kOfWater}};
    const std::string ending = rq.stage ? ".phl" : ".vhl";
    for (const std::pair<const char*, uint16_t>& f : files)
        t |= rq.file == f.first + ending ? f.second : 0u;
    if (!rq.stage && (rq.entry == "vh_car" || rq.file == "scat_skin.vhl"))
        t |= kOfVehicle;
    if (!rq.stage && rq.file == "scat_skin.vhl" && rq.entry == "vh_blend4")
        t |= kFourBones;
    return static_cast<uint16_t>(t);
}

const Req* SampleRequest(Lib& lib, uint32_t ps)
{
    Prog& p = *lib.progs[ps];
    for (size_t i = 0; p.sampleRequest < 0 && i < lib.pub.size(); ++i)
        if (lib.pub[i].program == (int32_t)ps)
            p.sampleRequest = (int32_t)i;
    return p.sampleRequest >= 0 && (size_t)p.sampleRequest < lib.reqs.size() ? &lib.reqs[(size_t)p.sampleRequest] : nullptr;
}

uint16_t Traits(Lib& lib, uint32_t prog)
{
    uint16_t& traits = lib.progs[prog]->traits;
    if (const Req* rq = traits ? nullptr : SampleRequest(lib, prog))
        traits = TraitsOf(*rq);
    return traits;
}

// Wheel dust, exhaust smoke and flames. Its fast form goes with the original vertex program.
bool IsDust(const Req& rq)
{
    return rq.file == "sfx.phl" && rq.entry == "ph_billboard_soft" && !HasDefine(rq.defines, "bShadowMap");
}

// The splash and drops on the screen, which bend the picture behind them.
bool IsSplash(const Req& rq)
{
    return rq.file == "sfx.phl" && rq.entry == "ph_screenwater";
}

// Mud and dirt on the screen. With kVarScreen (Performance and Quality) they leave alone what is brighter than white below them.
bool IsScreenMud(const Req& rq)
{
    return rq.file == "sfx.phl" && (rq.entry == "ph_screenmud" || rq.entry == "ph_screendirt");
}

// The parts of a key that can change this program.
uint32_t VariantMask(Lib& lib, uint32_t ps)
{
    Prog& p = *lib.progs[ps];
    if (p.variantMask != 0xFFFFFFFFu)
        return p.variantMask;
    p.variantMask = 0u;
    const Req* rq = SampleRequest(lib, ps);
    if (p.info.stage != 1 || p.isOpaqueVariant || p.blob.compare(0, 2, "f_") != 0 || !rq)
        return 0u;
    uint32_t m = kVarOpaque | kVarDirectBb;
    const bool ground = rq->file == "ground.phl";
    // Vita3K's GXP->SPIR-V recompiler mis-decodes SGX543 F16 / -O3 packed USSE ops on scat_mesh/scat_part (turning
    // foliage/smoke blue in emulator mode); the console handles both.
    if (!sb::ShaderLodBias())
        m |= kVarO3 | (ground || rq->file == "scat_mesh.phl" || rq->file == "scat_part.phl" ? (uint32_t)kVarHalf : 0u);
    if (ground)
        m |= kVarTierMask | (HasDefine(rq->defines, "bNoWetness") ? 0u : (uint32_t)kVarDry);
    if (rq->file == "ground_water.phl")
        m |= kVarTierMask | (rq->entry == "ph_water_lake" ? (uint32_t)kVarFoam : 0u);
    if (rq->file == "scat_rotshape.phl" || IsSplash(*rq) || IsDust(*rq) || IsScreenMud(*rq))
        m |= kVarScreen;
    if (HasDefine(rq->defines, "bShadowMap"))
        m |= kVarReadsMask;
    // bAddNormalLocal counts only without another normal map, and then only on damaged parts.
    const auto has = [rq](const char* d) { return HasDefine(rq->defines, d); };
    const bool mesh = rq->file == "scat_mesh.phl" &&
                      !(has("bAddNormalLocal") && has("bBroken") && !has("bNormal") && !has("bNormalLocal") && !has("bCubemap"));
    if (rq->entry == "ph_base" && (ground || mesh))
        // Soft shadows: the ground, and blended meshes on it, whose interpolators 8 and 9 are free.
        m |= kVarFast | (has("bShadowMap") && (ground || (!has("bCubemap") && !has("bBroken")))
                             ? (uint32_t)kVarSoft
                             : 0u);
    if (IsDust(*rq) || ((rq->file == "ground_rotshape.phl" || rq->file == "scat_part.phl") && rq->entry == "ph_base") ||
        (rq->file == "decal.phl" && rq->entry == "ph_decal" && HasDefine(rq->defines, "bNormal")))
        m |= kVarFast;
    p.variantMask = m;
    return m;
}

uint32_t VariantKey(Lib& lib, uint32_t ps, const PixelVariant& v)
{
    const uint32_t mask = VariantMask(lib, ps);
    if ((mask & kVarFast) && v.directBb && (v.fast & 4u) && IsDust(*SampleRequest(lib, ps)))
        return mask & (kVarFast | kVarO3 | (v.screen ? (uint32_t)kVarScreen : 0u));
    // Tiers 1 and 2 belong to the ground (the only program that also has a dry form). On the water 3 is the cheap form
    // without the sun's glint, 1 the one with it and 2 the see-through one (with it).
    uint32_t tier = (mask & kVarTierMask) ? v.tier & 3u : 0u;
    const bool water = tier && (Traits(lib, ps) & kOfMask) == kOfWater;
    if (tier == 3u && !water)
        tier = 0u;
    // Note: tex2Dproj / SMP2d.gather4 on F32_111R triggers a hardware GPU crash on PS Vita SGX543.
    const uint32_t reads = v.shadowReads == 0 ? 1u : v.shadowReads == 1 ? 2u : v.shadowReads == 4 ? 3u : 0u;
    uint32_t key = (v.opaque || tier ? (uint32_t)kVarOpaque : 0u) | (v.optimize ? (uint32_t)kVarO3 : 0u) |
                   (v.halfPs ? (uint32_t)kVarHalf : 0u) | (v.noWetness && !tier ? (uint32_t)kVarDry : 0u) |
                   (v.directBb ? (uint32_t)kVarDirectBb : 0u) | tier << kVarTierShift |
                   (v.directBb && v.screen ? (uint32_t)kVarScreen : 0u) |
                   (water && tier != 2u && (v.tier & kShaderTierFoam) ? (uint32_t)kVarFoam : 0u) |
                   (tier == 3u || water ? 0u : reads << kVarReadsShift);
    return key & mask;
}

// The vertex halves that read the shade of hills and large buildings: all but the smoke's and those for a cube map.
bool ReadsShade(const Req& rq, uint32_t key) { return !(key & kVarFastCube) && rq.file.compare(0, 10, "scat_part.") != 0; }

std::string VariantName(const Req& rq, const Prog& base, uint32_t key)
{
    if (key == kVarOpaque)
        return "fo_" + base.blob.substr(2);
    char prefix[16];
    const bool shade = !base.info.stage && (key & kVarFast) && ReadsShade(rq, key);
    snprintf(prefix, sizeof(prefix), "%c%c%05x_", base.info.stage ? 's' : 'w',
             key & kVarGloss ? kGlossVersion
             : (key & kVarWide) ? (key & kVarNight ? kWideNightVersion : kWideVersion)
             : shade ? (key & kVarNight ? kShadeNightVersion : kShadeVersion)
             : key & kVarNight ? kNightVersion
             : (key & kVarFast) && rq.file == "scat_mesh.phl" ? kFastMeshVersion
             : (key & kVarFast) && rq.file.compare(0, 10, "scat_part.") == 0 ? kFastPartsVersion
             : (key & kVarTierMask) >> kVarTierShift != 0u && rq.entry == "ph_water_puddle" ? kCheapPuddleVersion
             : (key & kVarTierMask) >> kVarTierShift != 0u && rq.file == "ground_water.phl" ? kCheapWaterVersion
                                                                                           : (key & kVarScreen) && IsSplash(rq) ? kSplashVersion
                                                                                           : (key & kVarScreen) && IsScreenMud(rq) ? kScreenMudVersion
                                                                                           : kVariantVersion,
             (unsigned)key);
    // The emulator's pixel halves of the fast pairs have the mip bias in the program (BiasInProgram); the console's names stay.
    const char* const mode = base.info.stage && (key & kVarFast) && sb::ShaderLodBias() ? "b_" : "";
    return prefix + (mode + base.blob.substr(2));
}

// Adds a program that no request names and registers it with the patcher.
int RegisterExtra(Lib& lib, uint32_t stage, const std::string& name, const SceGxmProgram* program, uint32_t bytes, void* mem,
                  const uint8_t sha[20], const hlsl2cg::Manifest& mf, uint32_t textLen)
{
    const int pi = AddProgram(lib, stage, name, program, bytes, mem, sha, mf, textLen, false);
    SceGxmShaderPatcherId id = nullptr;
    fuelgx::load_turn::Require("shader program");
    const int rc = sceGxmShaderPatcherRegisterProgram(lib.patcher, program, &id);
    if (rc < 0)
    {
        FUELGX_LOG("FAIL RegisterProgram(%s) -> 0x%08X\n", name.c_str(), (unsigned)rc);
        return -1;
    }
    lib.progs[(size_t)pi]->info.patcherId = id;
    return pi;
}

// Replaces the body of the function `name` (its definition, not a call). False when the program has none.
bool ReplaceBody(std::string& cg, const char* name, const std::string& body)
{
    const std::string needle = std::string(name) + "(";
    for (size_t at = cg.find(needle); at != std::string::npos; at = cg.find(needle, at + 1))
    {
        if (at == 0 || (cg[at - 1] != ' ' && cg[at - 1] != '\t'))
            continue;
        int depth = 0;
        size_t i = at + needle.size() - 1;
        for (; i < cg.size(); ++i)
            if (cg[i] == '(')
                ++depth;
            else if (cg[i] == ')' && --depth == 0)
                break;
        size_t open = cg.find_first_not_of(" \t\r\n", i + 1);
        if (open != std::string::npos && cg[open] == ':') // the semantic of what it returns, " : COLOR"
            open = cg.find_first_of("{;", open);
        if (open == std::string::npos || cg[open] != '{')
            continue;
        depth = 0;
        for (size_t j = open; j < cg.size(); ++j)
            if (cg[j] == '{')
                ++depth;
            else if (cg[j] == '}' && --depth == 0)
            {
                cg.replace(open, j - open + 1, "{\n" + body + "}");
                return true;
            }
    }
    return false;
}

void WaitLateReads();

// Compiles (or loads from the cache) a pixel or vertex program that no request names, and registers it.
int BuildExtraProgram(Lib& lib, const std::string& blob, const std::string& cg, const hlsl2cg::Manifest& manifest,
                      const uint8_t sha[20], int ccFlags, uint32_t stage = 1u)
{
    std::map<std::string, int>::iterator existing = lib.progByBlob.find(blob);
    if (existing != lib.progByBlob.end())
        return existing->second;
    WaitLateReads();
    sb::Blob b;
    if (sb::ExtraBlobLoad(blob, stage, &b) == sb::LoadResult::Hit)
    {
        hlsl2cg::Manifest mf;
        ParseManifest(b.meta, &mf);
        return RegisterExtra(lib, stage, blob, b.program, b.programSize, b.mem, b.sha1, mf, b.textLen);
    }
    sb::CgResult cr;
    const SceShaccCgTargetProfile prof = stage ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP;
    if (!sb::CgCompileEx(blob.c_str(), "main", cg.c_str(), prof, true, &cr, ccFlags) || sceGxmProgramCheck(cr.program) < 0)
    {
        FUELGX_LOG("FAIL shader variant %s: %s\n", blob.c_str(), cr.firstError);
        free((void*)cr.program);
        return -1;
    }
    sb::BlobStore(lib.cfg.cacheDir.c_str(), blob, stage, sb::VersionTag(), sb::CgIdentityTag(), sha, (uint32_t)cg.size(), cr.program,
                  cr.size, SerializeManifest(manifest));
    return RegisterExtra(lib, stage, blob, cr.program, cr.size, (void*)cr.program, sha, manifest, (uint32_t)cg.size());
}

bool VariantSource(Lib& lib, uint32_t ps, uint32_t key, std::string* out, hlsl2cg::Manifest* manifest);

const char kFastGroundFp[] =
#include "fast_shaders/ground_fp.inc"
    ;
const char kFastGroundVp[] =
#include "fast_shaders/ground_vp.inc"
    ;
const char kFastMeshFp[] =
#include "fast_shaders/mesh_fp.inc"
    ;
const char kFastMeshVp[] =
#include "fast_shaders/mesh_vp.inc"
    ;
const char kFastHeadVp[] =
#include "fast_shaders/head_vp.inc"
    ;
const char kFastShadeVp[] =
#include "fast_shaders/shade_vp.inc"
    ;
const char kFastDustFp[] =
#include "fast_shaders/dust_fp.inc"
    ;
const char kFastSoftFp[] =
#include "fast_shaders/soft_fp.inc"
    ;
const char kFastPlantsFp[] =
#include "fast_shaders/plants_fp.inc"
    ;
const char kFastPlantsVp[] =
#include "fast_shaders/plants_vp.inc"
    ;
const char kFastTracksFp[] =
#include "fast_shaders/tracks_fp.inc"
    ;
const char kFastTracksVp[] =
#include "fast_shaders/tracks_vp.inc"
    ;
const char kFastPartsFp[] =
#include "fast_shaders/parts_fp.inc"
    ;
const char kFastPartsVp[] =
#include "fast_shaders/parts_vp.inc"
    ;

// Emulator mode (ShaderLodBias()): the material fetches of a fast pixel half with their bias as a uniform, which Draw sets from
// the sampler state as for the translated programs.
std::string BiasInProgram(std::string text)
{
    std::string head = "#define FUEL_BIASED(s, uv) tex2Dbias(s, float4(uv, 0.0f, fuelLodBias_##s))\n";
    for (const char* sampler : kLodBiasSamplers)
    {
        const std::string plain = std::string("tex2D(") + sampler + ",", biased = std::string("FUEL_BIASED(") + sampler + ",";
        bool used = false;
        for (size_t at = text.find(plain); at != std::string::npos; at = text.find(plain, at + biased.size()), used = true)
            text.replace(at, plain.size(), biased);
        if (used)
            head += std::string("uniform float ") + hlsl2cg::kLodBiasPrefix + sampler + ";\n";
    }
    return head + text;
}

// Blend4 of scat_skin.vhl: it takes the position, the normal and the tangent through four matrices each and adds up what comes out.
// The sum of the matrices, taken once, is the same but for the rounding. A bone has six rows from c[125 + matid]: three with the
// translation, and the same three without it for directions (PackBonePaletteToSlot19). The first three serve both here.
constexpr char kBlendMatrices[] = R"cg(
	int m0 = i.matids.x, m1 = i.matids.y, m2 = i.matids.z, m3 = i.matids.w;
	float4 b = i.blends;
	float4 r0 = b.x * c[125 + m0] + b.y * c[125 + m1] + b.z * c[125 + m2] + b.w * c[125 + m3];
	float4 r1 = b.x * c[126 + m0] + b.y * c[126 + m1] + b.z * c[126 + m2] + b.w * c[126 + m3];
	float4 r2 = b.x * c[127 + m0] + b.y * c[127 + m1] + b.z * c[127 + m2] + b.w * c[127 + m3];
	float3 n = i.normal * 2.0f - 1.0f;
	float3 t = i.tangent.xyz * 2.0f - 1.0f;
	o.utangent = t;
	o.handedness = i.tangent.w * 2.0f - 1.0f;
	o.position = float4(dot(r0, position), dot(r1, position), dot(r2, position), 1.0f);
	o.normal = normalize(float3(dot(r0.xyz, n), dot(r1.xyz, n), dot(r2.xyz, n)));
	o.tangent = normalize(float3(dot(r0.xyz, t), dot(r1.xyz, t), dot(r2.xyz, t)));
)cg";

// The Cg text of one half of a fast pair. The pixel half replaces the original, the vertex half follows it.
bool FastSource(Lib& lib, uint32_t prog, uint32_t key, std::string* out, hlsl2cg::Manifest* manifest)
{
    const Req& rq = *SampleRequest(lib, prog);
    const bool ground = rq.file.compare(0, 7, "ground.") == 0, plants = rq.file.compare(0, 16, "ground_rotshape.") == 0,
               tracks = rq.file.compare(0, 6, "decal.") == 0, parts = rq.file.compare(0, 10, "scat_part.") == 0;
    std::string& cg = *out;
    cg.clear();
    if (rq.stage && sb::ShaderLodBias()) // Vita3K gets half precision wrong
        cg = "#define half float\n#define half2 float2\n#define half3 float3\n#define half4 float4\n";
    for (const std::string& d : rq.defines)
        cg += "#define " + d + " 1\n";
    if (key & kVarSoft)
        cg += "#define FUEL_SOFT 1\n";
    if (key & kVarWide)
        cg += "#define FUEL_WIDE 1\n";
    if (key & kVarNight)
        cg += "#define FUEL_HEAD 1\n";
    if (key & kVarNear)
        cg += "#define FUEL_HEAD_NEAR 1\n";
    if (key & kVarWet)
        cg += "#define FUEL_WET 1\n";
    if (key & kVarGloss)
        cg += "#define FUEL_GLOSS 1\n";
    if (key & kVarExt)
        cg += "#define FUEL_EXT 1\n";
    // Emulator mode turns the cube map into a strip (kLodBiasSamplers).
    if (rq.stage && sb::ShaderLodBias() && ((key & kVarWet) || (rq.file == "scat_mesh.phl" && HasDefine(rq.defines, "bCubemap"))))
        cg += "#define FUEL_CUBE_STRIP 1\n" + hlsl2cg::CubeStripFunction(TranslateOptions(rq).cube_strip_size) + "\n";
    if (key & kVarPremultiplied)
        cg += "#define FUEL_PREMULTIPLIED 1\n";
    if (rq.stage)
    {
        if (key & kVarOpaque)
            cg += "#define FUEL_OPAQUE 1\n";
        if (key & kVarFlatTracks)
            cg += "#define FUEL_FLAT 1\n";
        if (key & kVarScreen)
            cg += "#define FUEL_SCREEN 1\n";
        if (key & kVarWide)
            cg += kFastSoftFp;
        const char* const body = ground ? kFastGroundFp : plants ? kFastPlantsFp : tracks ? kFastTracksFp : parts ? kFastPartsFp : rq.file == "sfx.phl" ? kFastDustFp : kFastMeshFp;
        cg += sb::ShaderLodBias() ? BiasInProgram(body) : std::string(body);
        *manifest = lib.progs[prog]->manifest;
        return true;
    }
    if (ground && !(key & kVarFastDecal))
        cg += "#define bNoDecal 1\n";
    if (key & kVarFastBroken)
        cg += "#define bBroken 1\n";
    if (key & kVarFastCube)
        cg += "#define bCubemap 1\n";
    hlsl2cg::Result tr;
    if (!hlsl2cg::translate(rq.file, TranslateOptions(rq), plants && (key & kVarWide) ? ResolveWithoutSlices : ResolveSource, &lib.sources, &tr))
        return false;
    *manifest = tr.manifest;
    const size_t at = tr.cg.rfind(" main("), end = tr.cg.find(')', at);
    if (at == std::string::npos || end == std::string::npos)
        return false;
    // "VS_Input i, float3 morph_d0 : ATTR0" -> "i, morph_d0"
    const std::string params = tr.cg.substr(at + 6, end - at - 6);
    std::string args;
    for (size_t from = 0; from < params.size();)
    {
        const size_t comma = std::min(params.find(',', from), params.size());
        size_t last = std::min(params.find(':', from), comma);
        while (last > from && params[last - 1] == ' ')
            --last;
        const size_t space = params.rfind(' ', last - 1);
        args += (args.empty() ? "" : ", ") + params.substr(space + 1, last - space - 1);
        from = comma + 1;
    }
    cg += "#define FUEL_PARAMS " + params + "\n#define FUEL_ARGS " + args + "\n";
    std::string base = tr.cg;
    if (plants && (key & kVarNight)) // plants_vp.inc needs the normal that vh_base makes from leaf, plant and viewer
    {
        const size_t sun = base.find("sunlight=saturate(sundot);");
        if (sun == std::string::npos || sun > at)
            return false;
        base.insert(sun + 26, " fuelNormal = normal.xyz;");
        base.insert(0, "static float3 fuelNormal;\n");
    }
    if (key & kVarHaze)
    {
        if (!ReplaceBody(base, "scatteringbase",
                         "\tfloat4 p = float4(iPos.xyz, 1.0f);\n"
                         "\textinction = float3(dot(fuelHaze[0], p), dot(fuelHaze[1], p), dot(fuelHaze[2], p));\n"
                         "\tinscatter = float3(dot(fuelHaze[3], p), dot(fuelHaze[4], p), dot(fuelHaze[5], p));\n"))
            return false;
        base.insert(0, "uniform float4 fuelHaze[6];\n");
    }
    if ((key & kVarSkinBlend) && !ReplaceBody(base, "Blend4", kBlendMatrices))
        return false;
    const size_t entry = base.rfind(" main(");
    cg += base.substr(0, entry) + " fuel_base(" + base.substr(entry + 6);
    if (key & kVarNight)
        cg += kFastHeadVp;
    if (ReadsShade(rq, key))
        cg += kFastShadeVp;
    cg += ground ? kFastGroundVp : plants ? kFastPlantsVp : tracks ? kFastTracksVp : parts ? kFastPartsVp : kFastMeshVp;
    return true;
}

// Translates, compiles and stores one variant. The caller owns cr->program.
bool CompileVariant(Lib& lib, uint32_t ps, uint32_t key, const std::string& name, sb::CgResult* cr, hlsl2cg::Manifest* manifest,
                    uint32_t* textLen, uint32_t* translateUsec)
{
    const uint64_t t0 = sb::NowUsec();
    std::string cg;
    const uint32_t stage = lib.progs[ps]->info.stage;
    const bool ok = (key & kVarFast) ? FastSource(lib, ps, key, &cg, manifest) : VariantSource(lib, ps, key, &cg, manifest);
    *translateUsec = (uint32_t)(sb::NowUsec() - t0);
    *textLen = (uint32_t)cg.size();
    const auto compile = [&](int o3) {
        return sb::CgCompileEx(name.c_str(), "main", cg.c_str(), stage ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP, true, cr, o3);
    };
    bool made = ok && compile((key & kVarO3) ? 1 : 0);
    // Level 3 needs more registers than level 2: the night programs of the skinned meshes with four bones and a shadow map do not fit.
    if (ok && !made && (key & kVarO3) && strstr(cr->firstError, "not enough registers"))
    {
        made = compile(0);
        if (made)
            FUELGX_LOG("shader variant %s: too few registers at level 3, made at level 2 (%u bytes)\n", name.c_str(), (unsigned)cr->size);
    }
    if (!made || sceGxmProgramCheck(cr->program) < 0)
    {
        FUELGX_LOG("FAIL shader variant %s of %s: %s\n", name.c_str(), SampleRequest(lib, ps)->key.c_str(),
                   ok ? cr->firstError : "not translated");
        free((void*)cr->program);
        cr->program = nullptr;
        return false;
    }
    if (!sb::BlobStore(lib.cfg.cacheDir.c_str(), name, stage, sb::VersionTag(), sb::CgIdentityTag(), lib.progs[ps]->info.sha1Body,
                       *textLen, cr->program, cr->size, SerializeManifest(*manifest)))
        FUELGX_LOG("shader cache: could not write %s\n", name.c_str());
    return true;
}

} // namespace

int32_t GetPaintPixelProgram(int kind)
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher)
        return -1;
    static int made[3] = {-2, -2, -2};
    static const char* const kNames[3] = {"paint_w1", "paint_k1", "paint_h1"};
    static const char* const kText[3] = {
        "float4 main() : COLOR { return float4(0.1, 0.1, 0.1, 1.0); }\n",
        "float4 main() : COLOR { return float4(0.0, 0.0, 0.0, 1.0); }\n",
        "uniform sampler2D sDiffuse : TEXUNIT0;\nfloat4 main(float2 uv : TEXCOORD0) : COLOR\n"
        "{ if (tex2D(sDiffuse, uv).a < 0.5) discard; return float4(0.0, 0.0, 0.0, 1.0); }\n"};
    const uint8_t sha[20] = {};
    if (made[kind] == -2)
        made[kind] = BuildExtraProgram(*g_lib, kNames[kind], kText[kind], hlsl2cg::Manifest(), sha, 0);
    return made[kind];
}

int32_t GetFlatPixelProgram()
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher)
        return -1;
    static int flat = -2;
    if (flat == -2)
    {
        const uint8_t sha[20] = {};
        flat = BuildExtraProgram(*g_lib, "flat_01", "float4 main() : COLOR { return float4(0.2, 0.2, 0.2, 1.0); }\n",
                                 hlsl2cg::Manifest(), sha, 0);
    }
    return flat;
}

int32_t GetFlatDiscardPixelProgram()
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher)
        return -1;
    static int flatD = -2;
    if (flatD == -2)
    {
        const uint8_t sha[20] = {};
        flatD = BuildExtraProgram(
            *g_lib, "flat_d1",
            "uniform float4 gAlphaTest;\nfloat4 main() : COLOR { if (gAlphaTest.z > 99.0) discard; return float4(0.2, 0.2, 0.2, 1.0); }\n",
            hlsl2cg::Manifest(), sha, 0);
    }
    return flatD;
}

namespace
{
UsedVariantList g_usedVariants; // LoadUsedVariants, AppendUsedVariants
bool g_usedListKnown = false;    // what the files have is in it
std::vector<UsedVariantLine> g_usedLines; // of the files

int QualityNow()
{
    static tune::Tunable quality("quality", tune::kQualityPerformance);
    return quality.get();
}

// Programs read beside the pictures (SetLateReads)
struct LateBlob
{
    std::string name;
    uint32_t stage = 0u;
    uint64_t asked = 0u;
    uint32_t readUs = 0u, waitUs = 0u; // the read alone; with the ones before it
    bool hit = false, loose = false;
    sb::Blob blob;
};
using LateBlobs = fuelgx::LateReads<LateBlob>;
LateBlobs g_late;
std::atomic<bool> g_lateOn{false};
SceUID g_lateWork = -1; // counts what was asked for
fuelgx::SideThread* g_lateThread = nullptr; // for the rest of the program
LateStats g_lateStats;

tune::Tunable g_lateDelay("latedelay", 0); // test aid: so many ms more for each file, a slow card in the emulator

void ReadLate()
{
    for (;;)
    {
        sceKernelWaitSema(g_lateWork, 1, nullptr);
        while (LateBlob* b = g_late.Next())
        {
            const uint64_t t0 = sb::NowUsec();
            b->loose = !sb::InVariantPack(b->name);
            b->hit = sb::ExtraBlobLoad(b->name, b->stage, &b->blob) == sb::LoadResult::Hit;
            if (g_lateDelay.get() > 0)
                sceKernelDelayThread((SceUInt)g_lateDelay.get() * 1000u);
            b->readUs = (uint32_t)(sb::NowUsec() - t0);
            b->waitUs = (uint32_t)(sb::NowUsec() - b->asked);
            g_late.Done();
        }
    }
}

// Before this thread reads a program itself: the pack files are one reader's at a time.
void WaitLateReads()
{
    while (!g_late.Idle())
        sceKernelDelayThread(500);
}

// The variant `key` of a pixel or vertex program: known, in the cache, or compiled now. With `late` it may be kLateProgram.
int VariantByKey(Lib& lib, uint32_t prog, uint32_t key, bool late = false)
{
    fuelgx::load_turn::Require("shader variant"); // LoadUsedVariants adds to the same lists in the second thread of the start
    for (const std::pair<uint32_t, int>& known : lib.progs[prog]->variants)
        if (known.first == key)
            return known.second;

    const uint64_t start = sb::NowUsec();
    const uint64_t place = (uint64_t)prog << 32 | key;
    LateBlobs::Answer answer = g_late.Look(place);
    if (answer == LateBlobs::Answer::Reading)
    {
        if (late)
            return kLateProgram;
        WaitLateReads();
        answer = LateBlobs::Answer::Ready;
    }
    int result = -1;
    const uint32_t stage = lib.progs[prog]->info.stage;
    const std::string name = VariantName(*SampleRequest(lib, prog), *lib.progs[prog], key);
    const std::map<std::string, int>::iterator existing = lib.progByBlob.find(name);
    LateBlob read;
    if (answer == LateBlobs::Answer::Ready)
        read = g_late.Take(place);
    else if (existing == lib.progByBlob.end())
    {
        if (late)
        {
            read.name = name;
            read.stage = stage;
            read.asked = start;
            uint64_t left = 0u;
            if (g_late.Ask(place, std::move(read)))
                sceKernelSignalSema(g_lateWork, 1);
            else if (g_late.AnyReady(&left)) // what was read for a draw that is out of view: registered now, its place is free
                VariantByKey(lib, (uint32_t)(left >> 32), (uint32_t)left, true);
            return kLateProgram;
        }
        WaitLateReads();
        read.hit = sb::ExtraBlobLoad(name, stage, &read.blob) == sb::LoadResult::Hit;
    }
    sb::Blob& b = read.blob;
    if (existing != lib.progByBlob.end())
    {
        free(b.mem); // two pairs of programs may ask for the same file
        result = existing->second;
    }
    else if (read.hit)
    {
        hlsl2cg::Manifest mf;
        ParseManifest(b.meta, &mf);
        result = RegisterExtra(lib, stage, name, b.program, b.programSize, b.mem, b.sha1, mf, b.textLen);
        lib.stats.opaqueFromCache += key == kVarOpaque;
    }
    else
    {
        sb::CgResult cr;
        hlsl2cg::Manifest mf;
        uint32_t textLen = 0u, translateUsec = 0u;
        const bool ok = CompileVariant(lib, prog, key, name, &cr, &mf, &textLen, &translateUsec);
        sb::NoteMiss(name.c_str(), SampleRequest(lib, prog)->key.c_str(), translateUsec, cr.usec);
        if (ok)
            result = RegisterExtra(lib, stage, name, cr.program, cr.size, (void*)cr.program, lib.progs[prog]->info.sha1Body, mf, textLen);
        lib.stats.opaqueCompiled += key == kVarOpaque;
    }
    lib.stats.opaquePrograms += key == kVarOpaque && result >= 0;
    lib.progs[prog]->variants.emplace_back(key, result);
    if (result >= 0)
        g_usedVariants.Used({QualityNow(), key, lib.progs[prog]->blob});
    const uint32_t micros = (uint32_t)(sb::NowUsec() - start);
    perf::AddColumn(perf::kColShaderLoad, micros);
    if (answer == LateBlobs::Answer::Ready)
    {
        ++g_lateStats.programs;
        g_lateStats.loose += read.loose;
        g_lateStats.waitUs = std::max(g_lateStats.waitUs, read.waitUs);
        g_lateStats.pictureUs = std::max(g_lateStats.pictureUs, micros);
        if (read.readUs > g_lateStats.longestUs)
        {
            g_lateStats.longestUs = read.readUs;
            snprintf(g_lateStats.longest, sizeof(g_lateStats.longest), "%s", name.c_str());
        }
    }
    return result;
}

// Keys of the two halves of a fast pair. False when these programs have none.
bool FastPairKeys(Lib& lib, uint32_t ps, uint32_t vs, const PixelVariant& v, uint32_t* psKey, uint32_t* vsKey)
{
    const uint32_t mask = VariantMask(lib, ps);
    if (!(mask & kVarFast) || lib.progs[vs]->info.stage != 0 || lib.progs[vs]->blob.compare(0, 2, "v_") != 0)
        return false;
    const uint16_t p = Traits(lib, ps), q = Traits(lib, vs);
    if (!q)
        return false;
    const uint32_t of = p & kOfMask, vsOf = q & kOfMask;
    const bool ground = of == kOfGround, plants = of == kOfPlants, tracks = of == kOfTracks,
               parts = of == kOfParts; // bit 4 with the dust and smoke of the vehicles
    if (!v.directBb || !(v.fast & (ground ? 1u : plants ? 8u : tracks ? 16u : parts ? 4u : 2u)))
        return false;
    // Also the skinned meshes (riders, flags, banners, barrels): the same outputs as scat_mesh.vhl. At night the translated
    // shaders would get no light with the light pass off, by day (fastshade 32) they cost about twice as much per pixel.
    const bool skinned = !ground && !plants && !tracks && !parts && (v.headlights || (v.fast & 32u)) && vsOf == kOfSkin;
    if (!(v.fast & 32u) && (p & (kHasAddNormalLocal | kHasBroken)) == (kHasAddNormalLocal | kHasBroken) &&
        !(p & (kHasNormal | kHasNormalLocal)))
        return false;
    if (!skinned && vsOf != (ground || plants || tracks || parts ? of : static_cast<uint32_t>(kOfMesh)))
        return false;
    if ((p & ~q & (kHasShadowMap | kHasOmni)) || ((p ^ q) & (kHasNormal | kHasNormalLocal)))
        return false;
    if ((p & kHasShadowMap) && !v.oneShadowSlice && !parts) // parts_fp.inc reads no shadow
        return false;
    const bool wantsSoft = v.softShadow && (ground || v.softBlend);
    uint32_t soft = wantsSoft ? mask & kVarSoft : 0u;
    if (v.softWide && (tracks || (wantsSoft && !parts)) && (p & kHasShadowMap))
        soft = kVarWide;
    const uint32_t common = kVarFast | (mask & kVarO3) | soft;
    *psKey = common | (v.opaque ? (uint32_t)kVarOpaque : 0u) | (tracks && v.flatTracks ? (uint32_t)kVarFlatTracks : 0u);
    *vsKey = common | (ground && !(p & kHasNoDecal) ? (uint32_t)kVarFastDecal : 0u) |
             (p & kHasBroken ? (uint32_t)kVarFastBroken : 0u) |
             (p & kHasCubemap ? (uint32_t)kVarFastCube : 0u);
    if (ground && !v.noWetness && !(p & kHasNoWetness))
    {
        *psKey |= kVarWet;
        *vsKey |= kVarWet;
    }
    // The four reads leave no interpolator for it, and the lamps light nothing while the sun is up (headdusk 0).
    if (ground && v.gloss && soft != kVarSoft && !v.headlights)
    {
        *psKey |= kVarGloss;
        *vsKey |= kVarGloss;
    }
    if (ground && v.fullExtinction && !v.headlights && !(p & kHasNoDecal)) // at night ground_vp.inc scales it anyway
    {
        *psKey |= kVarExt;
        *vsKey |= kVarExt;
    }
    if (v.haze && (q & kOfVehicle)) // nothing else asks for it: that would only make the shader set larger
        *vsKey |= kVarHaze;
    if (v.skinBlend && (q & kFourBones))
        *vsKey |= kVarSkinBlend;
    if (v.premultiplied && !ground && !plants && !tracks)
        *psKey |= kVarPremultiplied;
    if (v.premultiplied && parts) // the vertex half unpacks the alpha (PackSmokeAlpha)
        *vsKey |= kVarPremultiplied;
    if (v.headlights && v.headPlants && plants) // the lamps are in the light of the vertex, the pixel half is the day's
        *vsKey |= kVarNight;
    if (v.headlights && (ground || (!plants && !tracks && !parts))) // no beam on tracks and smoke
    {
        // The lamps are in the vertex half; of the pixel halves only the ground's with a decal and blended meshes near the
        // lamps differ at night.
        *vsKey |= kVarNight;
        if (ground && !(p & kHasNoDecal))
            *psKey |= kVarNight;
        if (ground && v.headNear)
        {
            *vsKey |= kVarNear;
            *psKey |= kVarNight | kVarNear;
        }
        // Paint on the ground: the cone per pixel (mesh_fp.inc, FUEL_HEAD_PIXEL). Only the plain meshes, or every blended one would
        // have a night program more. None with a shadow map: from 17:30 to 21:30, when there are both lamps (IsHeadlightHour) and cast
        // shadows (RetailShadowHour), the cone stays the one of the vertices.
        constexpr uint32_t kNotPaint = kHasShadowMap | kHasNormal | kHasNormalLocal | kHasAddNormalLocal | kHasBroken | kHasCubemap;
        if (of == kOfMesh && vsOf == kOfMesh && !(p & kNotPaint) && v.premultiplied && v.headNear)
        {
            *vsKey |= kVarNear;
            *psKey |= kVarNight | kVarNear;
        }
    }
    return true;
}
} // namespace

int32_t GetPixelVariant(uint32_t ps, const PixelVariant& v)
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher || ps >= g_lib->progs.size())
        return -1;
    const uint32_t key = VariantKey(*g_lib, ps, v);
    return key ? VariantByKey(*g_lib, ps, key, g_lateOn.load()) : -1;
}

bool GetFastPair(uint32_t ps, uint32_t vs, const PixelVariant& v, int32_t* pixelProgram, int32_t* vertexProgram)
{
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher || ps >= g_lib->progs.size() || vs >= g_lib->progs.size())
        return false;
    uint32_t psKey, vsKey;
    if (!FastPairKeys(*g_lib, ps, vs, v, &psKey, &vsKey))
        return false;
    const bool late = g_lateOn.load();
    const int p = VariantByKey(*g_lib, ps, psKey, late);
    const int q = p != -1 ? VariantByKey(*g_lib, vs, vsKey, late) : -1; // both halves are asked for in the same picture
    if (q == -1)
        return false;
    if (p < 0 || q < 0)
    {
        *pixelProgram = *vertexProgram = kLateProgram;
        return true;
    }
    *pixelProgram = p;
    *vertexProgram = q;
    return true;
}

void SetLateReads(bool on)
{
    if (on && !g_lateThread)
    {
        g_lateWork = sceKernelCreateSema("fuelgx_lateshader", 0, 0, 0x7FFFFFFF, nullptr);
        if (g_lateWork < 0)
            return;
        g_lateThread = new fuelgx::SideThread("fuelgx_lateshader", ReadLate, 64, 4);
    }
    g_lateOn.store(on);
}

LateStats TakeLateStats()
{
    const LateStats st = g_lateStats;
    g_lateStats = LateStats();
    return st;
}

bool AppendUsedVariants(const char* listPath)
{
    const std::string& added = g_usedVariants.Added();
    if ((added.empty() && !g_usedVariants.HasForgotten()) || !g_usedListKnown)
        return true;
    if (g_usedVariants.HasForgotten())
    {
        // The file is not there when only the shipped list had the line
        std::string old;
        const bool there = sb::ReadWholeFile(listPath, &old);
        const std::string text = g_usedVariants.Rewritten(old);
        if (there || !text.empty())
        {
            const void* const parts[] = {text.data()};
            const size_t sizes[] = {text.size()};
            if (!sb::WriteFileAtomic(listPath, parts, sizes, 1))
                return false;
        }
        g_usedVariants.Written();
        return true;
    }
    // The empty line ends one that was cut off by switching the console off
    const std::string text = "\n" + added;
    if (!sb::AppendFile(listPath, text.data(), text.size()))
        return false;
    g_usedVariants.Written();
    return true;
}

// ms for programs of the list that are in no pack; -1: without a limit
fuelgx::tune::Tunable gUsedLoose("usedloose", 300);

UsedVariants LoadUsedVariants(const char* listPath)
{
    UsedVariants st;
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher)
        return st;
    Lib& lib = *g_lib;
    WaitLateReads();
    const uint64_t start = sb::NowUsec();
    // Read once: what is added to the file later is registered already
    std::vector<UsedVariantLine>& lines = g_usedLines;
    const std::string shipped[] = {shaderplaces::ShaderFilePlace(0, sb::CacheDir(), "usedshaders.txt"),
                                   shaderplaces::ShaderFilePlace(1, sb::CacheDir(), "usedshaders.txt")};
    for (const char* path : {shipped[0].c_str(), shipped[1].c_str(), listPath})
    {
        if (g_usedListKnown)
            break;
        std::string text;
        if (!sb::ReadWholeFile(path, &text))
            continue;
        if (text.size() > UsedVariantList::kLongestText)
        {
            FUELGX_LOG("used shaders: %s has %u bytes, not read\n", path, (unsigned)text.size());
            if (path == listPath)
                sb::WriteFileAtomic(path, nullptr, nullptr, 0); // starts again
            continue;
        }
        const std::vector<UsedVariantLine> of = ParseUsedVariants(text);
        lines.insert(lines.end(), of.begin(), of.end());
    }

    struct Item
    {
        std::string name; // the order in the pack
        uint32_t prog, key;
    };
    std::vector<Item> items;
    {
        const fuelgx::load_turn::Hold turn("used shader list");
        std::set<std::pair<uint32_t, uint32_t>> seen;
        const int now = QualityNow();
        if (!g_usedListKnown)
            g_usedVariants.Known(lines);
        g_usedListKnown = true;
        for (const UsedVariantLine& l : lines)
        {
            const std::map<std::string, int>::const_iterator it = lib.progByBlob.find(l.blob);
            if (it == lib.progByBlob.end()) // of another version of the game's programs
                g_usedVariants.Forget(l);
            if (l.quality != now || l.key == 0u || it == lib.progByBlob.end() || !SampleRequest(lib, (uint32_t)it->second) ||
                items.size() >= UsedVariantList::kMostOf || !seen.emplace((uint32_t)it->second, l.key).second)
                continue;
            const Prog& base = *lib.progs[(size_t)it->second];
            items.push_back({VariantName(*SampleRequest(lib, (uint32_t)it->second), base, l.key), (uint32_t)it->second, l.key});
        }
    }
    std::sort(items.begin(), items.end(), [](const Item& a, const Item& b) { return a.name < b.name; });
    st.listed = (uint32_t)items.size();
    // The card is read without the turn: in the second thread of the start a slow read would hold up the pictures and
    // everything the first loader uploads. Lists and patcher only with it, one program at a time.
    const auto known = [&lib](const Item& i) {
        Prog& base = *lib.progs[i.prog];
        for (const std::pair<uint32_t, int>& v : base.variants)
            if (v.first == i.key)
                return true;
        const std::map<std::string, int>::const_iterator it = lib.progByBlob.find(i.name);
        if (it == lib.progByBlob.end())
            return false;
        if (it->second >= 0)
            base.variants.emplace_back(i.key, it->second);
        return true;
    };
    const auto add = [&](const Item& i, const sb::Blob& b) {
        const fuelgx::load_turn::Hold turn("used shader");
        if (known(i)) // a picture has asked for it meanwhile
        {
            free(b.mem);
            return;
        }
        hlsl2cg::Manifest mf;
        ParseManifest(b.meta, &mf);
        Prog& base = *lib.progs[i.prog];
        const int result = RegisterExtra(lib, base.info.stage, i.name, b.program, b.programSize, b.mem, b.sha1, mf, b.textLen);
        ++st.loaded;
        st.bytes += b.programSize;
        if (result >= 0)
            lib.progs[i.prog]->variants.emplace_back(i.key, result);
    };
    std::vector<std::pair<const Item*, uint32_t>> loose; // with the stage: the list of programs is not looked at without the turn
    for (const Item& i : items)
    {
        sb::BlobSpot spot;
        uint32_t stage = 0u;
        {
            const fuelgx::load_turn::Hold turn("used shader");
            if (known(i))
                continue;
            stage = lib.progs[i.prog]->info.stage;
            if (!sb::FindInVariantPack(i.name, &spot))
            {
                loose.emplace_back(&i, stage);
                continue;
            }
        }
        sb::Blob b;
        if (sb::SpotBlobLoad(spot, i.name, stage, &b) == sb::LoadResult::Hit)
            add(i, b);
        // One that cannot be read is left to the draw that asks for it.
    }
    // In no pack: the console compiled it, or the list is of another version. Finding a file, and even more finding that
    // there is none, takes up to half a second each where the folder holds thousands of them. So for a short time only; what
    // is left waits for the draw that asks for it.
    const uint64_t looseStart = sb::NowUsec();
    if (!loose.empty()) // from another place each time, so that every one has its turn in some start
        std::rotate(loose.begin(), loose.begin() + (ptrdiff_t)(looseStart / 1000u % loose.size()), loose.end());
    for (const auto& [i, stage] : loose)
    {
        if (gUsedLoose.get() >= 0 && sb::NowUsec() - looseStart >= (uint64_t)gUsedLoose.get() * 1000u)
        {
            ++st.left;
            continue;
        }
        sb::Blob b;
        if (sb::LooseBlobLoad(i->name, stage, &b) == sb::LoadResult::Hit)
        {
            ++st.loose;
            add(*i, b);
        }
        else
        {
            // Another version made it: it leaves the list of the player (AppendUsedVariants) and is not looked for again
            ++st.missing;
            const fuelgx::load_turn::Hold turn("used shader");
            const auto gone = [&, k = i->key, blob = lib.progs[i->prog]->blob](const UsedVariantLine& l) {
                return l.quality == QualityNow() && l.key == k && l.blob == blob;
            };
            for (const UsedVariantLine& l : lines)
                if (gone(l))
                    g_usedVariants.Forget(l);
            lines.erase(std::remove_if(lines.begin(), lines.end(), gone), lines.end());
        }
    }
    st.looseMicros = (uint32_t)(sb::NowUsec() - looseStart);
    st.micros = (uint32_t)(sb::NowUsec() - start);
    return st;
}

int32_t GetOpaquePixelProgram(uint32_t ps)
{
    PixelVariant v;
    v.opaque = true;
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher || ps >= g_lib->progs.size())
        return -1;
    const uint32_t key = VariantKey(*g_lib, ps, v);
    return key ? VariantByKey(*g_lib, ps, key) : -1; // never late: also for pictures that are drawn once and kept
}

bool CompilerAvailable() { return sb::CgIdentityTag() != 0u; }

const char* CacheFolder() { return sb::CacheDir(); }
void MakeFolders(const char* path) { sb::MakeDirs(path); }
bool OnlyPackage() { return sb::PackTest(); }

bool RequestIndexFits()
{
    Lib& lib = L();
    return EnsureInputs(lib) && lib.indexUsable;
}

std::string SourceStamp()
{
    std::string hex;
    char b[4];
    for (const uint8_t v : L().stamp)
    {
        snprintf(b, sizeof(b), "%02x", (unsigned)v);
        hex += b;
    }
    return hex;
}

bool ShaderPacksUsable()
{
    for (const char* file : {PackFileName(), sb::kVariantPackFileName})
    {
        bool usable = false;
        for (unsigned place = 0; place < shaderplaces::kPlaces && !usable; ++place)
        {
            sb::PackFile pack;
            usable = sb::PackFileOpen(shaderplaces::ShaderFilePlace(place, sb::CacheDir(), file).c_str(), sb::VersionTag(),
                                      sb::CgIdentityTag(), &pack);
            sb::PackFileClose(&pack);
        }
        if (!usable)
            return false;
    }
    return true;
}

WorkProgress WorkDone() { return {g_workStep.load(), g_workDone.load(), g_workTotal.load()}; }

PrebuildStats PrebuildVariants(const PixelVariant* variants, uint32_t count, uint32_t maxCompiles, const char* listPath,
                               PrebuildMode mode)
{
    const bool checkOnly = mode == PrebuildMode::Check;
    const uint64_t started = sb::NowUsec();
    PrebuildStats st;
    if (!g_lib || !g_lib->stats.registered)
        return st;
    Lib& lib = *g_lib;

    // The (vertex, pixel) pairs a draw can ask for. The ground also takes the requests with a decal or without wetness
    // (GroundDecalProgram), which no technique names.
    std::set<std::pair<uint32_t, uint32_t>> pairs;
    std::map<std::string, std::vector<uint32_t>> grounds; // pixel programs of ph_base, by the defines a decal and wetness leave alone
    const auto groundKind = [](const Req& rq) {
        std::string kind;
        for (const char* d : {"bShadowMap", "bOmni", "bCompression", "bNoSlice3"})
            kind += HasDefine(rq.defines, d) ? '1' : '0';
        return kind;
    };
    const auto isGround = [](const Req& rq) { return rq.file == "ground.phl" && rq.entry == "ph_base"; };
    for (size_t i = 0; i < lib.reqs.size(); ++i)
        if (lib.pub[i].program >= 0 && isGround(lib.reqs[i]))
            grounds[groundKind(lib.reqs[i])].push_back((uint32_t)lib.pub[i].program);
    std::set<std::pair<uint32_t, uint32_t>> groundsDone; // vertex program, request
    for (const Technique& t : lib.techniques)
        for (uint32_t p = 0; p < t.passCount && (t.variant == 1 || t.variant == 3 || t.variant == 6 || t.variant == 7); ++p)
        {
            if (t.vsRequest[p] >= lib.pub.size() || t.psRequest[p] >= lib.pub.size())
                continue;
            const int vs = lib.pub[t.vsRequest[p]].program, ps = lib.pub[t.psRequest[p]].program;
            if (vs < 0 || ps < 0)
                continue;
            pairs.emplace((uint32_t)vs, (uint32_t)ps);
            const Req& rq = lib.reqs[t.psRequest[p]];
            if (isGround(rq) && groundsDone.emplace((uint32_t)vs, (uint32_t)t.psRequest[p]).second)
                for (const uint32_t other : grounds[groundKind(rq)])
                    pairs.emplace((uint32_t)vs, other);
        }

    // The key of a variant depends only on what FastPairKeys and VariantKey look at, so one pair speaks for all of its kind.
    // Asking for each pair and each setting took ten seconds of a first start.
    struct Kind
    {
        uint32_t vs = 0u, ps = 0u; // the pair that is asked
        std::set<uint32_t> allVs, allPs;
        std::set<uint64_t> given; // keys that all of them have
    };
    std::map<std::tuple<uint32_t, uint16_t, bool, uint16_t, bool>, Kind> kinds;
    for (const std::pair<uint32_t, uint32_t>& p : pairs)
    {
        const Req* rq = SampleRequest(lib, p.second);
        const Prog& vertex = *lib.progs[p.first];
        Kind& k = kinds[std::make_tuple(VariantMask(lib, p.second), Traits(lib, p.second), rq && IsDust(*rq), Traits(lib, p.first),
                                        vertex.info.stage == 0 && vertex.blob.compare(0, 2, "v_") == 0)];
        if (k.allPs.empty())
            k.vs = p.first, k.ps = p.second;
        k.allVs.insert(p.first);
        k.allPs.insert(p.second);
    }

    std::vector<std::pair<uint32_t, uint32_t>> work; // program, key
    std::unordered_set<uint64_t> seen;
    for (uint32_t i = 0; i < count; ++i)
    {
        const size_t before = work.size();
        for (auto& entry : kinds)
        {
            Kind& k = entry.second;
            const auto add = [&](const std::set<uint32_t>& programs, uint32_t key) {
                if (!key || !k.given.insert((uint64_t)(&programs == &k.allVs) << 32 | key).second)
                    return;
                for (const uint32_t prog : programs)
                    if (seen.insert((uint64_t)prog << 32 | key).second)
                        work.emplace_back(prog, key);
            };
            const auto addFast = [&](const PixelVariant& v) {
                uint32_t psKey = 0u, vsKey = 0u;
                if (!FastPairKeys(lib, k.ps, k.vs, v, &psKey, &vsKey))
                    return false;
                add(k.allPs, psKey);
                add(k.allVs, vsKey);
                add(k.allVs, vsKey & ~(uint32_t)kVarHaze); // where the haze is too far from affine
                add(k.allVs, vsKey & ~(uint32_t)kVarSkinBlend);
                add(k.allVs, vsKey & ~(uint32_t)(kVarHaze | kVarSkinBlend));
                return true;
            };
            if (!addFast(variants[i]))
                add(k.allPs, VariantKey(lib, k.ps, variants[i]));
            if (variants[i].directBb) // the additive cards; for every other program the same key as above
            {
                PixelVariant screen = variants[i];
                screen.screen = true;
                add(k.allPs, VariantKey(lib, k.ps, screen));
                PixelVariant blended = variants[i];
                blended.premultiplied = true;
                addFast(blended); // blended draws take the opaque forms too; the vertex half is of its own for smoke
                for (int premultiplied = 0; variants[i].softShadow && premultiplied < 2; ++premultiplied)
                {
                    // Blended meshes on the ground next to the car (PixelVariant::softBlend)
                    PixelVariant soft = variants[i];
                    soft.softBlend = true;
                    soft.premultiplied = premultiplied != 0;
                    addFast(soft);
                }
            }
        }
        if (work.size() > before)
            FUELGX_LOG("shader prebuild: variant %u adds %u programs\n", (unsigned)i, (unsigned)(work.size() - before));
    }
    FUELGX_LOG("shader prebuild: %u pairs of %u kinds, %u programs wanted, %u ms\n", (unsigned)pairs.size(), (unsigned)kinds.size(), (unsigned)work.size(),
               (unsigned)((sb::NowUsec() - started) / 1000u));
    BeginWork(2u, (uint32_t)work.size());

    st.wanted = (uint32_t)work.size();
    std::string list;
    bool all = true;
    for (const std::pair<uint32_t, uint32_t>& w : work)
    {
        const std::string name = VariantName(*SampleRequest(lib, w.first), *lib.progs[w.first], w.second);
        if (w.second == kVarOpaque && mode == PrebuildMode::Files) // once per pixel program: which requests the list covers
            FUELGX_LOG("shader prebuild: covers %s (%s)\n", name.c_str(), SampleRequest(lib, w.first)->key.c_str());
        const uint32_t stage = lib.progs[w.first]->info.stage;
        sb::Blob b;
        g_workDone.fetch_add(1u);
        if (mode == PrebuildMode::Missing && sb::ExtraBlobExists(name))
        {
            ++st.present;
            continue;
        }
        if (checkOnly)
        {
            if (sb::ExtraBlobExists(name))
                ++st.present;
            else if (++st.missing == 1u)
                FUELGX_LOG("shader check: %s is missing (%s)\n", name.c_str(), SampleRequest(lib, w.first)->key.c_str());
        }
        else if (mode == PrebuildMode::Files && sb::BlobLoad(lib.cfg.cacheDir.c_str(), name, stage, sb::VersionTag(), sb::CgIdentityTag(), &b) == sb::LoadResult::Hit)
        {
            free(b.mem);
            ++st.present;
        }
        else if (maxCompiles && st.compiled >= maxCompiles)
        {
            all = false;
            continue;
        }
        else
        {
            sb::CgResult cr;
            hlsl2cg::Manifest mf;
            uint32_t textLen = 0u, translateUsec = 0u;
            if (!CompileVariant(lib, w.first, w.second, name, &cr, &mf, &textLen, &translateUsec))
            {
                ++st.failed;
                continue;
            }
            free((void*)cr.program);
            sceKernelPowerTick(SCE_KERNEL_POWER_TICK_DISABLE_AUTO_SUSPEND);
            if (++st.compiled % 100u == 0u)
                FUELGX_LOG("shader prebuild: %u compiled of %u, heap %u KiB\n", (unsigned)st.compiled, (unsigned)st.wanted,
                           (unsigned)mallinfo().uordblks / 1024u);
        }
        list += name + "\n";
    }
    for (const std::string& name : sb::BuiltinBlobNames())
        list += name + "\n";
    if (!listPath)
    {
        st.complete = all && st.missing == 0u;
        return st;
    }
    // Also after a part, so that a pack of what exists can be made.
    const void* parts[1] = {list.data()};
    const size_t sizes[1] = {list.size()};
    st.complete = sb::WriteFileAtomic(listPath, parts, sizes, 1) && all;
    return st;
}

namespace
{

// The Cg text of a variant (key: kVar*).
bool VariantSource(Lib& lib, uint32_t ps, uint32_t key, std::string* out, hlsl2cg::Manifest* manifest)
{
    const Req& rq = *SampleRequest(lib, ps);
    const uint32_t tier = (key & kVarTierMask) >> kVarTierShift;
    const uint32_t reads = (key & kVarReadsMask) >> kVarReadsShift; // 0: original, 1: none, 2: one, 3: four
    hlsl2cg::Options opt = TranslateOptions(rq);
    const bool water = rq.file == "ground_water.phl";
    const bool seeThrough = water && tier == 2u;
    const bool cheapWater = water && tier != 0u;
    const bool glints = water && (tier == 1u || tier == 2u);
    const bool groundTier = !water && (tier == 1u || tier == 2u);
    if (key & kVarHalf)
        opt.keep_half = true;
    if (((key & kVarDry) || groundTier) && !HasDefine(opt.defines, "bNoWetness"))
        opt.defines.push_back("bNoWetness");
    if (cheapWater)
        opt.defines.erase(std::remove(opt.defines.begin(), opt.defines.end(), "bShadowMap"), opt.defines.end());
    hlsl2cg::Result tr;
    if (!hlsl2cg::translate(rq.file, opt, ResolveSource, &lib.sources, &tr))
        return false;
    *manifest = tr.manifest;
    std::string& cg = *out;
    cg = tr.cg;
    if (key & kVarOpaque)
    {
        const std::string needle = "\tif (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;\n";
        const size_t pos = cg.find(needle);
        if (pos != std::string::npos)
            cg.erase(pos, needle.size());
    }
    if (groundTier)
    {
        const std::string endTok = "tNormal.xyz = normalize(tNormal.xyz*2-1);";
        const char* startFloat = tier == 1u ? "float4\ttNormal1" : "float4\ttNormal0";
        const char* startHalf = tier == 1u ? "half4\ttNormal1" : "half4\ttNormal0";
        size_t a = cg.find(startHalf);
        const bool matchedHalf = a != std::string::npos;
        if (!matchedHalf)
            a = cg.find(startFloat);
        const size_t e = a != std::string::npos ? cg.find(endTok, a) : std::string::npos;
        if (a != std::string::npos && e != std::string::npos)
        {
            const std::string t4 = matchedHalf ? "half4" : "float4";
            const std::string repl =
                tier == 1u
                    ? (matchedHalf
                           ? "half4 tNormal = lerp(half4(0.5h, 1.0h, 0.5h, 0.5h), tNormal0, "
                             "(1.0h - half(i.variables.x)) * (1.0h - half(i.variables.y)));\n\t\t\t"
                             "tNormal.xyz = normalize(tNormal.xyz * 2.0h - 1.0h);"
                           : "float4 tNormal = lerp(float4(0.5f, 1.0f, 0.5f, 0.5f), tNormal0, "
                             "(1.0f - i.variables.x) * (1.0f - i.variables.y));\n\t\t\t"
                             "tNormal.xyz = normalize(tNormal.xyz * 2.0f - 1.0f);")
                    : (t4 + " tNormal = " + t4 + "(0.0f, 1.0f, 0.0f, 0.5f);");
            cg.replace(a, (e + endTok.size()) - a, repl);
        }
        const std::string omniHalf = "half3 omni = GetDeferredLights(vPos.xy);";
        const std::string omniFloat = "float3 omni = GetDeferredLights(vPos.xy);";
        if (const size_t p = cg.find(omniHalf); p != std::string::npos)
            cg.replace(p, omniHalf.size(), "half3 omni = half3(0.0f, 0.0f, 0.0f);");
        else if (const size_t pf = cg.find(omniFloat); pf != std::string::npos)
            cg.replace(pf, omniFloat.size(), "float3 omni = float3(0.0f, 0.0f, 0.0f);");
        const std::string specTok = "s = pow(max(s,0.0001),spec_power);";
        if (const size_t p = cg.find(specTok); p != std::string::npos)
            cg.replace(p, specTok.size(), "s = 0.0f;");
    }
    else if (cheapWater)
    {
        // Distant water: keep one normal fetch + Fresnel cubemap + scattering; drop depth/refraction/foam/shadow.
        const size_t start = cg.find("float2 screenUV;");
        const size_t n0 = start != std::string::npos ? cg.find("tNormal0 =", start) : std::string::npos;
        const size_t n0End = n0 != std::string::npos ? cg.find('\n', n0) : std::string::npos;
        const size_t env = n0End != std::string::npos ? cg.find("vEnvironment =", n0End) : std::string::npos;
        const size_t envEnd = env != std::string::npos ? cg.find('\n', env) : std::string::npos;
        const size_t ret = envEnd != std::string::npos ? cg.find("return PackHDRSample(", envEnd) : std::string::npos;
        if (start != std::string::npos && n0 != std::string::npos && n0End != std::string::npos &&
            env != std::string::npos && envEnd != std::string::npos && ret != std::string::npos)
        {
            std::string n0Line = "float3 " + cg.substr(n0, n0End - n0);
            if (const size_t copy = n0Line.find("scrolluv"); copy != std::string::npos) // river and puddle: a copy of i.uv
                n0Line.replace(copy, 8, "i.uv");
            const std::string envLine = "float4 " + cg.substr(env, envEnd - env);
            // The original's sparkles (its specular term) without the shadow and with a fourth power in place of
            // pow(d, 140): t = saturate(35 d - 34), t^4. `scale` is what the original stretches the normal by. Without
            // them the programs have no glint code at all; which tiles can show one is decided per tile
            // (RetailWaterGlintPossible).
            const auto glint = [glints](const char* scale) {
                if (!glints)
                    return std::string("\t\tfloat glint = 0.0f;\n");
                return std::string("\t\tfloat3 sharp = tNormal0;\n\t\tsharp.y *= gWater.Settings3.x * ") + scale +
                       ";\n"
                       "\t\tfloat glint = saturate(35.0f * dot(reflect(-eye, normalize(sharp)), i.lightDir) - 34.0f);\n"
                       "\t\tglint *= glint;\n"
                       "\t\tglint *= glint * gWater.Settings3.z * 0.3f;\n";
            };
            const std::string body =
                n0Line + "\n"
                "\t\tfloat3 normal = tNormal0;\n"
                "\t\tnormal.y *= gWater.Settings0.w * 0.2f;\n"
                "\t\tnormal = normalize(normal);\n"
                "\t\tfloat3 light = i.sunlight.xyz + i.skylight.xyz;\n"
                "\t\tfloat3 waterColor = i.diffuse.rgb * light * gWater.Settings0.x;\n"
                "\t\tfloat3 eye = normalize(i.eyevec * 2.0f - 1.0f);\n"
                "\t\tfloat3 vReflect = reflect(-eye, normal);\n"
                "\t\t" + envLine + "\n"
                "\t\tvEnvironment.rgb = UnpackHDRSample(vEnvironment);\n"
                "\t\tfloat fresnel = Fresnel(eye, normal, gWater.Settings1.w);\n"
                "\t\tfloat4 color;\n"
                "\t\tcolor.rgb = lerp(waterColor, vEnvironment.rgb, fresnel);\n" +
                glint("3.0f") +
                "\t\tcolor.rgb += light * glint;\n" +
                // The original's foam (its "Ecume"): all of it where there is less than half a metre of water along the line of sight, none from
                // 5.5 m on. The depth comes with the vertices (RetailLakeDepthByte); the waves lower the water by 0.2 m on average.
                (key & kVarFoam ? "\t\tfloat path = max(i.diffuse.a * 7.6f - 2.2f, 0.0f) / max(eye.y, 0.1f);\n"
                                  "\t\tfloat foam = saturate(1.1f - path * 0.2f * gWater.Settings2.x);\n"
                                  "\t\tfoam *= foam * tex2D(sDiffuse, i.uv.xy - normal.xz * 0.5f).w;\n"
                                  "\t\tcolor.rgb = lerp(color.rgb, light, foam);\n"
                                : "") +
                "\t\tcolor.rgb *= i.extinction.xyz;\n"
                "\t\tcolor.rgb += i.inscatter.xyz;\n\t\t";
            std::string puddle;
            // Puddles and rivers are a few centimetres deep at their shores, which only the depth behind them shows
            const bool shallow = rq.entry == "ph_water_puddle";
            const bool river = rq.entry == "ph_water_river";
            if (seeThrough)
            {
                // The lake while the vehicle is sunk: Fresnel over a fog that grows along a flat line of sight, so the
                // bed shows from above and the far lake stays closed.
                puddle = body;
                const size_t lit = puddle.find("\t\tfloat4 color;");
                puddle.insert(lit, "\t\tfloat path = 16.0f / max(eye.y, 0.1f);\n"
                                   "\t\tfloat fog = 1.0f - exp(-path * gWater.Settings2.z * (40.0f / 255.0f));\n"
                                   "\t\tfloat coverage = fresnel + (1.0f - fresnel) * fog;\n");
                puddle += "coverage = saturate(coverage + glint);\n\t\t";
            }
            else if (shallow || river)
            {
                // No depth to read here either: 9 cm in a puddle and up to 40 cm in a river (longer along a flat line of
                // sight), thinning with the vertex alpha towards the edge (10/255 inside a puddle; in a river 40/255 from
                // 40 cm of water on and less where it is shallower, retail_water.cpp), and blending in place of the
                // refraction. Same fog, Fresnel and fade.
                puddle = n0Line + "\n"
                         "\t\tfloat3 normal = tNormal0;\n"
                         "\t\tnormal.y *= gWater.Settings0.w;\n"
                         "\t\tnormal = normalize(normal);\n"
                         "\t\tfloat3 light = i.sunlight.xyz + i.skylight.xyz;\n"
                         "\t\tfloat3 waterColor = i.diffuse.rgb * light * gWater.Settings0.x;\n"
                         "\t\tfloat3 eye = normalize(i.eyevec * 2.0f - 1.0f);\n"
                         "\t\tfloat3 vReflect = reflect(-eye, normal);\n"
                         "\t\t" + envLine + "\n"
                         "\t\tvEnvironment.rgb = UnpackHDRSample(vEnvironment);\n"
                         "\t\tfloat fresnel = Fresnel(eye, normal, gWater.Settings1.w);\n"
                         "\t\tfloat soft = saturate(i.diffuse.a * " + (shallow ? "25.5f" : "6.4f") + ");\n"
                         "\t\tfloat path = " + (shallow ? "45.0f" : "4.0f") + " * soft / max(eye.y, 0.1f);\n"
                         "\t\tfloat fog = 1.0f - exp(-path * gWater.Settings2.z * (" + (shallow ? "10.0f" : "40.0f") + " / 255.0f));\n"
                         "\t\tfloat cover = fresnel + (1.0f - fresnel) * fog;\n" +
                         glint(shallow ? "5.0f" : "3.0f") +
                         // A glint covers the ground even where the water itself is thin
                         "\t\tfloat3 lit = waterColor * fog * (1.0f - fresnel) + vEnvironment.rgb * fresnel + light * glint;\n"
                         "\t\tcover += (1.0f - cover) * saturate(glint);\n"
                         "\t\tfloat4 color;\n"
                         "\t\tcolor.rgb = lit / max(cover, 0.001f);\n"
                         "\t\tcolor.rgb *= i.extinction.xyz;\n"
                         "\t\tcolor.rgb += i.inscatter.xyz;\n" +
                         std::string("\t\tfloat coverage = cover * soft * saturate(1.0f - i.zBuffUV.w * ") + (shallow ? "0.005f" : "0.002f") +
                         ");\n\t\t";
            }
            cg.replace(start, ret - start, puddle.empty() ? body : puddle);
            if (!puddle.empty())
            {
                const size_t after = cg.find("float coverage =");
                const size_t out = after != std::string::npos ? cg.find("return PackHDRSample(", after) : std::string::npos;
                const size_t semi = out != std::string::npos ? cg.find(';', out) : std::string::npos;
                if (semi != std::string::npos)
                    cg.replace(out, semi + 1 - out, "return PackHDRSample(color.rgb, coverage);");
            }
        }
    }
    if (reads)
    {
        std::string body;
        if (reads == 1)
            body = "    return 1.0;\n";
        else if (reads == 2)
            body = "    return step(((float4)tex2D(sShadowMap, tcproj.xy)).x, tcproj.z);\n";
        else
            body = "    float2 t = float2(gShadowMatrices.TextureSize.y, gShadowMatrices.TextureSize.z);\n"
                   "    float2 w = frac(tcproj.xy * float2(gShadowMatrices.TextureSize.x, gShadowMatrices.TextureSize.w));\n"
                   "    float a = step(((float4)tex2D(sShadowMap, tcproj.xy)).x, tcproj.z);\n"
                   "    float b = step(((float4)tex2D(sShadowMap, tcproj.xy + float2(t.x, 0))).x, tcproj.z);\n"
                   "    float c = step(((float4)tex2D(sShadowMap, tcproj.xy + float2(0, t.y))).x, tcproj.z);\n"
                   "    float d = step(((float4)tex2D(sShadowMap, tcproj.xy + t)).x, tcproj.z);\n"
                   "    return lerp(lerp(a, b, w.x), lerp(c, d, w.x), w.y);\n";
        ReplaceBody(cg, "PixelShadow4", body);
        ReplaceBody(cg, "PixelShadow2", body);
        if (reads == 1)
            ReplaceBody(cg, "PixelShadow1", body);
    }
    if (IsSplash(rq) && (key & kVarScreen))
    {
        // Straight to the display it bends the finished picture, and its own colours go out as they are (no curve).
        // A splash over light water copies the dark tyre from far off: what it brings stays above 60 % of what is
        // there (one more read a pixel of the splash; the shards beside the tyre were black).
        const std::string dim = "refraction.rgb*= saturate((1-lightingImportance) + lightingImportance * d);";
        if (const size_t p = cg.find(dim); p != std::string::npos)
            cg.insert(p + dim.size(), "\n\tfloat2 here = i.uvscreen.xy * 0.5 + 0.5; here.y = 1-here.y;"
                                      "\n\trefraction.rgb = max(refraction.rgb, 0.6 * tex2D(sRenderTarget, here).rgb);");
    }
    if (IsScreenMud(rq) && (key & kVarScreen))
    {
        // For BlendMode::Premultiplied. In linear light white paint is far above 1 and stays white behind mud; the picture has it
        // cut to 1, and mud made it grey. What lies below is worked out from the last picture l, in which this mud is too: with
        // m = mud * alpha, q = alpha - m and b = 6 below - 5 (0 to 1) it shows m + below (1 - alpha) + b q, and
        // b = (6 (l - m + 5 q)) / (1 - alpha + 6 q) - 5 is 1 - 6 (1 - l) / (1 - alpha + 6 q).
        // The three pictures of mud have one colour, 35 of 255 with a spread of 2.5, so its tone is worked out once per draw.
        // Red and green of the vertex colour are the place on the screen (PackScreenSplats). Dirt lies over the whole screen: i.uv.
        const size_t d = cg.find("uniform sampler2D sDiffuse");
        if (d == std::string::npos)
            return false;
        cg.insert(d, "uniform sampler2D sRenderTarget : TEXUNIT1;\n");
        if (cg.find("uniform float4 gHDRSettings") == std::string::npos)
        {
            const std::string test = "uniform float4 gAlphaTest";
            const size_t at = cg.find(test);
            if (at == std::string::npos)
                return false;
            cg.insert(at + test.size(), ", uniform float4 gHDRSettings");
        }
        for (const char* wide : {"float4 diffuse", "float4\tdiffuse"}) // half is enough, as in the original
            if (const size_t at = cg.find(wide); at != std::string::npos)
                cg.replace(at, 6, "half4");
        // 11 instructions for mud and 24 for dirt; written out from the original's text it was 25 and 36.
        return ReplaceBody(cg, "main", rq.entry == "ph_screenmud" ?
            "\thalf t = saturate(half(35.0f / 255.0f * gHDRSettings.z));\n"
            "\tt *= 1.85h - 0.85h * t;\n"
            "\thalf a = ((half4)tex2D(sDiffuse, i.uv)).a * i.diffuse.a;\n"
            "\thalf3 l = ((half4)tex2D(sRenderTarget, i.diffuse.xy)).rgb;\n"
            "\thalf3 b = saturate((l - 1.001h) * (1.0h / (0.16683h + a * (0.83333h - t))) + 1.0h);\n"
            "\treturn half4((b * (1.0h - t) + t) * a, a);\n" :
            // The vertex alpha goes from 0 to 2: up to 1 the clean channel r grows, above it turns into the dirtier one, g.
            "\thalf4 k = (half4)tex2D(sDiffuse, i.uv);\n"
            "\thalf a = k.r * i.diffuse.a + (k.g - 2.0h * k.r) * saturate(i.diffuse.a - 1.0h);\n"
            "\thalf3 t = saturate(k.a * (half3(i.diffuse.rgb) * half(gHDRSettings.z)));\n"
            "\thalf3 m = t * (1.85h - 0.85h * t) * a;\n"
            "\thalf3 l = ((half4)tex2D(sRenderTarget, i.uv)).rgb;\n"
            "\thalf3 q = a - m;\n"
            "\thalf3 b = saturate((l - 1.001h) / (q + (0.16683h - 0.16667h * a)) + 1.0h);\n"
            "\treturn half4(m + b * q, a);\n");
    }
    if ((key & kVarDirectBb) && !IsSplash(rq))
    {
        const size_t alphaParam = cg.find("uniform float4 gAlphaTest");
        const size_t lastRet = cg.rfind("\treturn ");
        if (alphaParam != std::string::npos && lastRet != std::string::npos)
        {
            const size_t semi = cg.find(';', lastRet);
            if (semi != std::string::npos)
            {
                const bool hasHdrSettings = cg.find("gHDRSettings") != std::string::npos;
                const std::string retVar = cg.substr(lastRet + 8, semi - (lastRet + 8));
                // Additive cards: the light they add is toned with its alpha and screened onto the picture (BlendMode::Screen),
                // near the sum in linear light; toned first and added afterwards it blows out.
                const std::string alpha = (key & kVarScreen) ? " * half(" + retVar + ".w)" : "";
                const std::string tone =
                    "\t{ half3 _t = saturate(half3(" + retVar + ".xyz)" + alpha + " * half(gHDRSettings.z));\n"
                    "\t  " + retVar + ".xyz = _t * (1.85h - 0.85h * _t); }\n";
                cg.insert(lastRet, tone);
                if (!hasHdrSettings)
                {
                    const size_t ap2 = cg.find("uniform float4 gAlphaTest");
                    if (ap2 != std::string::npos)
                        cg.insert(ap2 + 25, ", uniform float4 gHDRSettings");
                }
            }
        }
    }
    return true;
}

} // namespace

// --- gameshader ---
uint32_t VertexInputCount(uint32_t program)
{
    return g_lib && program < g_lib->progs.size() ? (uint32_t)g_lib->progs[program]->manifest.vs_inputs.size() : 0;
}

bool VertexInputAt(uint32_t program, uint32_t i, VertexInput* out)
{
    if (!g_lib || program >= g_lib->progs.size() || !out)
        return false;
    const std::vector<hlsl2cg::VsInput>& v = g_lib->progs[program]->manifest.vs_inputs;
    if (i >= v.size())
        return false;
    const hlsl2cg::VsInput& in = v[i];
    memset(out, 0, sizeof(*out));
    snprintf(out->name, sizeof(out->name), "%s", in.name.c_str());
    snprintf(out->usage, sizeof(out->usage), "%s", in.usage.c_str());
    snprintf(out->type, sizeof(out->type), "%s", in.type.c_str());
    out->usageIndex = (uint8_t)in.index;
    out->isInt = in.type.compare(0, 3, "int") == 0;
    const char c = in.type.empty() ? 0 : in.type[in.type.size() - 1];
    out->components = (c >= '1' && c <= '4') ? (uint8_t)(c - '0') : 1;
    return true;
}

bool SamplerIsCube(uint32_t program, uint32_t i)
{
    if (!g_lib || program >= g_lib->progs.size())
        return false;
    const std::vector<hlsl2cg::Sampler>& s = g_lib->progs[program]->manifest.samplers;
    return i < s.size() && s[i].type.find("CUBE") != std::string::npos;
}

SceGxmShaderPatcher* Patcher() { return g_lib ? g_lib->patcher : nullptr; }
// --- end gameshader ---

bool RecompileRequest(uint32_t i, uint32_t* gxpBytes, uint32_t* compileUsec)
{
    if (!g_lib || i >= g_lib->reqs.size())
        return false;
    Lib& lib = *g_lib;
    const Req& rq = lib.reqs[i];
    const hlsl2cg::Options opt = TranslateOptions(rq);
    hlsl2cg::Result tr;
    if (!hlsl2cg::translate(rq.file, opt, ResolveSource, &lib.sources, &tr))
        return false;
    sb::CgResult cr;
    const bool ok = sb::CgCompileEx(rq.key.c_str(), "main", tr.cg.c_str(), rq.stage ? SCE_SHACCCG_PROFILE_FP : SCE_SHACCCG_PROFILE_VP,
                                    true, &cr);
    if (ok)
        free((void*)cr.program);
    if (gxpBytes)
        *gxpBytes = cr.size;
    if (compileUsec)
        *compileUsec = cr.usec;
    return ok;
}

bool CompilePixelRequestWithoutDiscard(uint32_t i, int32_t* outProgram, uint32_t* gxpBytes, uint32_t* compileUsec)
{
    if (outProgram)
        *outProgram = -1;
    if (!g_lib || !g_lib->stats.registered || !g_lib->patcher || i >= g_lib->reqs.size())
        return false;
    Lib& lib = *g_lib;
    const Req& rq = lib.reqs[i];
    if (rq.stage != 1)
        return false;
    const hlsl2cg::Options opt = TranslateOptions(rq);
    hlsl2cg::Result tr;
    if (!hlsl2cg::translate(rq.file, opt, ResolveSource, &lib.sources, &tr))
        return false;

    const std::string needle = "\tif (gAlphaTest.z != 0.0f && !(_fuel_a > gAlphaTest.x)) discard;\n";
    const size_t pos = tr.cg.find(needle);
    if (pos == std::string::npos)
        return false;
    std::string cg = tr.cg;
    cg.erase(pos, needle.size());
    if (cg.find("discard") != std::string::npos)
        return false;

    sb::CgResult cr;
    if (!sb::CgCompileEx("nodiscard_probe", "main", cg.c_str(), SCE_SHACCCG_PROFILE_FP, true, &cr))
        return false;
    if (sceGxmProgramCheck(cr.program) < 0)
    {
        free((void*)cr.program);
        return false;
    }
    uint8_t sha[20] = {};
    sb::Sha1(cg.data(), cg.size(), sha);
    const int pi = AddProgram(lib, 1, "nodiscard_probe", cr.program, cr.size, (void*)cr.program, sha, tr.manifest);
    Prog& p = *lib.progs[(size_t)pi];
    SceGxmShaderPatcherId id = nullptr;
    fuelgx::load_turn::Require("shader program");
    if (sceGxmShaderPatcherRegisterProgram(lib.patcher, p.info.program, &id) < 0)
        return false;
    p.info.patcherId = id;
    if (outProgram)
        *outProgram = pi;
    if (gxpBytes)
        *gxpBytes = cr.size;
    if (compileUsec)
        *compileUsec = cr.usec;
    return true;
}

void ReleaseCompiler()
{
    fuelgx_cg_release();
    if (g_lib)
        g_lib->stats.compilerReleased = true;
}

} // namespace shaders
} // namespace fuelgx
