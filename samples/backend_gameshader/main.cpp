/*
 * backend_gameshader: draws with the REAL translated game shaders (docs/SHADERS.md section 12).
 *
 * Needs the user's data folder (ux0:data/fuel/) and the compiled-program cache
 * (ux0:data/fuelgx/shadercache/) of samples/backend_shaders; nothing of the game is in the repository.
 *
 *   STEP 1  renderer, shader build from the cache
 *   STEP 2  name table: every uniform / sampler / attribute name of every program, counted and classified
 *           (GAMESHADER NAMES lines, out/names.tsv)
 *   STEP 3  pictures: a Vertex2D quad with the 2D program pair, a lit textured sphere with the Vertex3D "VLight" pair,
 *           and inputs changed one at a time (light direction, material colour, fog). "GAMESHADER SHOW <phase>" is
 *           printed when a phase is stable; tools/run_vita3k.sh takes a window screenshot 1 s later and
 *           tools/check_backend_gameshader.py compares it with the "GAMESHADER PROBE" lines.
 *   STEP 4  coverage pass: for every (vertex program, pixel program, declaration) triple of the technique table one
 *           draw with default state (GAMESHADER COVERAGE lines, out/coverage.tsv). "Without a GXM error" says nothing
 *           about the picture.
 */
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <map>
#include <set>
#include <string>
#include <vector>

#include "fuelgx/formats.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/renderer.h"
#include "fuelgx/shader_build.h"

extern "C" {
unsigned int _newlib_heap_size_user = 160u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_gameshader] " __VA_ARGS__)
#define BASE "ux0:data/fuelgx_gameshader/"
#define OUT BASE "out/"

using namespace fuelgx;
namespace gs = fuelgx::gameshader;

static bool g_fail = false;

// ---- files ---------------------------------------------------------------------------------------------------------
static SceUID OpenOut(const char* path)
{
    return sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
}
static void Wr(SceUID fd, const char* fmt, ...) __attribute__((format(printf, 2, 3)));
static void Wr(SceUID fd, const char* fmt, ...)
{
    char b[512];
    va_list ap;
    va_start(ap, fmt);
    const int n = vsnprintf(b, sizeof(b), fmt, ap);
    va_end(ap);
    if (fd >= 0 && n > 0)
        sceIoWrite(fd, b, (unsigned)(n < (int)sizeof(b) ? n : (int)sizeof(b) - 1));
}

// ---- GPU memory (one arena, never freed: the process ends after the run) ---------------------------------------------
static uint8_t* g_arena = nullptr;
static uint32_t g_arenaSize = 0, g_arenaUsed = 0;
static SceUID g_arenaUid = -1;

static bool ArenaInit(uint32_t size)
{
    g_arena = (uint8_t*)fuelgx_gpu_alloc(FUELGX_MEM_LPDDR, size, 4096, SCE_GXM_MEMORY_ATTRIB_READ, &g_arenaUid);
    g_arenaSize = size;
    g_arenaUsed = 0;
    return g_arena != nullptr;
}
static void* ArenaAlloc(uint32_t bytes)
{
    const uint32_t at = (g_arenaUsed + 63u) & ~63u;
    if (!g_arena || at + bytes > g_arenaSize)
        return nullptr;
    g_arenaUsed = at + bytes;
    memset(g_arena + at, 0, bytes);
    return g_arena + at;
}

// ---- textures --------------------------------------------------------------------------------------------------------
// Pixels are written in GXM memory order of A8R8G8B8: bytes B, G, R, A.
static uint16_t MakeTexture(uint32_t w, uint32_t h, const uint32_t* rgba /* 0xRRGGBBAA per texel */, bool cube = false)
{
    const uint32_t faces = cube ? 6 : 1;
    std::vector<uint8_t> px((size_t)w * h * 4 * faces);
    for (uint32_t f = 0; f < faces; ++f)
        for (uint32_t i = 0; i < w * h; ++i)
        {
            const uint32_t c = rgba[i];
            uint8_t* d = &px[((size_t)f * w * h + i) * 4];
            d[0] = (uint8_t)(c >> 8);  // B
            d[1] = (uint8_t)(c >> 16); // G
            d[2] = (uint8_t)(c >> 24); // R
            d[3] = (uint8_t)c;         // A
        }
    TextureCreateDesc d;
    d.engineFormat = 12;
    d.width = (uint16_t)w;
    d.height = (uint16_t)h;
    d.mipCount = 1;
    d.cube = cube;
    d.pixels = px.data();
    return CreateTextureSlot(d);
}

// ---- matrices (Direct3D row-vector convention, memory layout of D3DMATRIX) ---------------------------------------
static Mat4 Ident()
{
    Mat4 r;
    memset(&r, 0, sizeof(r));
    r.m[0] = r.m[5] = r.m[10] = r.m[15] = 1.0f;
    return r;
}

// ---- geometry --------------------------------------------------------------------------------------------------------
struct Mesh
{
    void* vb = nullptr;
    void* ib = nullptr;
    uint32_t indexCount = 0;
};

// Writes declaration 0 (VertexND, 36 bytes) with RAW UN-SWAPPED D3DCOLOR tangent/normal (bytes B, G, R, A).
static void FillSphereRaw(void* vbOut, uint16_t* ixOut, float radius, int seg, int rings)
{
    uint8_t* v = (uint8_t*)vbOut;
    for (int r = 0; r <= rings; ++r)
        for (int s = 0; s <= seg; ++s)
        {
            const float th = 3.14159265f * (float)r / (float)rings; // 0 at the +Y pole
            const float ph = 6.28318531f * (float)s / (float)seg;
            const float n[3] = {sinf(th) * cosf(ph), cosf(th), sinf(th) * sinf(ph)};
            const float p[3] = {n[0] * radius, n[1] * radius, n[2] * radius};
            const float uv[2] = {(float)s / (float)seg, (float)r / (float)rings}; // v = 0 at the top
            uint8_t* d = v + (size_t)(r * (seg + 1) + s) * 36;
            memcpy(d, p, 12);
            const uint8_t tan[4] = {255, 128, 128, 255}; // (r, g, b) = (128, 128, 255) in B, G, R, A order
            memcpy(d + 12, tan, 4);
            const uint8_t nb[4] = {(uint8_t)lroundf((n[2] * 0.5f + 0.5f) * 255.0f), (uint8_t)lroundf((n[1] * 0.5f + 0.5f) * 255.0f),
                                   (uint8_t)lroundf((n[0] * 0.5f + 0.5f) * 255.0f), 255};
            memcpy(d + 16, nb, 4);
            memcpy(d + 20, uv, 8);
            memcpy(d + 28, uv, 8);
        }
    uint32_t k = 0;
    for (int r = 0; r < rings; ++r)
        for (int s = 0; s < seg; ++s)
        {
            const uint16_t a = (uint16_t)(r * (seg + 1) + s), b = (uint16_t)(a + 1), c = (uint16_t)(a + seg + 1), d = (uint16_t)(c + 1);
            ixOut[k++] = a; ixOut[k++] = c; ixOut[k++] = b;
            ixOut[k++] = b; ixOut[k++] = c; ixOut[k++] = d;
        }
}

// Declaration 0 (VertexND): pos F3 @0, tangent D3DCOLOR @12, normal D3DCOLOR @16, uv0 F2 @20, uv1 F2 @28; 36 bytes.
// The vertices are written in the engine's layout (D3DCOLOR = bytes B, G, R, A) and converted with gs::SwapD3dColorElements, so that
// the program reads (r, g, b, a) as it does under Direct3D 9: the normal element holds (nz, ny, nx, 255) before the conversion.
static Mesh MakeSphere(float radius, int seg, int rings)
{
    Mesh m;
    const int nv = (seg + 1) * (rings + 1);
    m.indexCount = (uint32_t)(seg * rings * 6);
    m.vb = ArenaAlloc((uint32_t)nv * 36);
    m.ib = ArenaAlloc(m.indexCount * 2);
    if (!m.vb || !m.ib)
        return Mesh();
    FillSphereRaw(m.vb, (uint16_t*)m.ib, radius, seg, rings);
    gs::SwapD3dColorElements(0, 0, m.vb, (uint32_t)nv);
    return m;
}

// Declaration 25 (Vertex2D): pos F3 @0, D3DCOLOR @12, uv F2 @16; 24 bytes. Quad in pixels, z given.
static Mesh MakeQuad2D(float x0, float y0, float x1, float y1, float z, uint8_t grey)
{
    Mesh m;
    m.vb = ArenaAlloc(4 * 24);
    m.ib = ArenaAlloc(6 * 2);
    if (!m.vb || !m.ib)
        return Mesh();
    const float xs[4] = {x0, x1, x0, x1}, ys[4] = {y0, y0, y1, y1}, us[4] = {0, 1, 0, 1}, vs[4] = {0, 0, 1, 1};
    for (int i = 0; i < 4; ++i)
    {
        uint8_t* d = (uint8_t*)m.vb + i * 24;
        const float p[3] = {xs[i], ys[i], z};
        memcpy(d, p, 12);
        const uint8_t c[4] = {grey, grey, grey, 255}; // grey: B, G, R equal
        memcpy(d + 12, c, 4);
        const float uv[2] = {us[i], vs[i]};
        memcpy(d + 16, uv, 8);
    }
    const uint16_t ix[6] = {0, 1, 2, 2, 1, 3};
    memcpy(m.ib, ix, sizeof(ix));
    m.indexCount = 6;
    return m;
}

// ---- program pairs -----------------------------------------------------------------------------------------------------
struct Pair
{
    bool ok = false;
    int vs = -1, ps = -1, decl = -1;
    gs::Selection sel;
};

static const char* ProgKey(int program)
{
    // request key of the first request that maps to this program (for the log)
    for (uint32_t i = 0; i < shaders::RequestCount(); ++i)
        if (shaders::Request(i)->program == program)
            return shaders::Request(i)->key;
    return "?";
}

static Pair Pick(const char* what, uint8_t selector, uint32_t shaderId, uint8_t kind)
{
    Pair p;
    gs::PassKey k;
    k.variantSelector = selector;
    k.rendererMaskA = 0; // mask = (0 | material bits 1) & 0xFFFF = 1: the unknown renderer masks are taken as "nothing extra"
    k.shaderId = shaderId;
    k.kind = kind;
    if (!gs::SelectTechnique(k, &p.sel))
    {
        LOG("PAIR %s: no technique for selector %u shader %u kind %u\n", what, selector, shaderId, kind);
        return p;
    }
    p.vs = p.sel.pass[0].vsProgram;
    p.ps = p.sel.pass[0].psProgram;
    p.decl = p.sel.decl;
    p.ok = p.vs >= 0 && p.ps >= 0 && p.decl >= 0;
    LOG("PAIR %s: selector %u (variant %u) shader %u kind %u -> %d pass(es), decl %d, vs %d [%s] ps %d [%s]\n", what, selector,
        p.sel.variant, shaderId, kind, p.sel.passCount, p.decl, p.vs, p.vs >= 0 ? ProgKey(p.vs) : "-", p.ps,
        p.ps >= 0 ? ProgKey(p.ps) : "-");
    if (p.ok)
    {
        const shaders::ProgramInfo* pi = shaders::Program((uint32_t)p.ps);
        for (uint32_t i = 0; i < pi->samplerCount; ++i)
            LOG("PAIR %s:   sampler %u %s\n", what, i, pi->samplerName[i]);
    }
    return p;
}

// ---- step 2: name table ------------------------------------------------------------------------------------------------
struct NameRow
{
    uint32_t vsCount = 0, psCount = 0;
    int category = 0;
    gs::UniformStatus status = gs::UniformStatus::Unmapped;
    std::string source, note;
};

static bool ManifestInputFor(uint32_t program, const char* attr, shaders::VertexInput* out)
{
    // The compiled attribute is "<struct>.<name>" or "<name>"; the manifest names the member.
    const size_t n = strlen(attr);
    shaders::VertexInput best;
    bool found = false;
    for (uint32_t i = 0; i < shaders::VertexInputCount(program); ++i)
    {
        shaders::VertexInput vi;
        if (!shaders::VertexInputAt(program, i, &vi))
            continue;
        const size_t m = strlen(vi.name);
        if (m > n || strcmp(attr + (n - m), vi.name) != 0)
            continue;
        if (m < n && attr[n - m - 1] != '.')
            continue;
        if (!found || m > strlen(best.name))
        {
            best = vi;
            found = true;
        }
    }
    if (found)
        *out = best;
    return found;
}

static void NameReport()
{
    std::map<std::string, NameRow> rows;
    uint32_t progs[2] = {0, 0};
    for (uint32_t pi = 0; pi < shaders::ProgramCount(); ++pi)
    {
        const shaders::ProgramInfo* p = shaders::Program(pi);
        if (!p)
            continue;
        ++progs[p->stage];
        for (uint32_t k = 0; k < p->paramCount; ++k)
        {
            const shaders::ParamUse& u = p->params[k];
            char key[96];
            snprintf(key, sizeof(key), "%d|%s", (int)u.category, u.name);
            NameRow& r = rows[key];
            r.category = u.category;
            (p->stage == 0 ? r.vsCount : r.psCount)++;
            if (r.source.empty())
            {
                if (u.category == SCE_GXM_PARAMETER_CATEGORY_UNIFORM)
                {
                    if (p->stage == 0 && strcmp(u.name, "c") == 0)
                    {
                        r.status = gs::UniformStatus::Mapped;
                        r.source = "vertex register array c[]: state slots (layout.h kVertexSlots)";
                    }
                    else if (const gs::UniformEntry* e = gs::FindUniformEntry(u.name))
                    {
                        r.status = e->status;
                        r.source = e->source;
                        r.note = e->note;
                    }
                    else
                    {
                        r.status = gs::UniformStatus::Unmapped;
                        r.source = "-";
                        r.note = "not in the name table";
                    }
                }
                else if (u.category == SCE_GXM_PARAMETER_CATEGORY_SAMPLER)
                {
                    const char* in = gs::SamplerInput(u.name);
                    r.status = in[0] ? gs::UniformStatus::Mapped : gs::UniformStatus::Unmapped;
                    r.source = in[0] ? in : "-";
                    r.note = in[0] ? "bound by sampler name" : "no known texture input";
                }
                else if (u.category == SCE_GXM_PARAMETER_CATEGORY_ATTRIBUTE)
                {
                    shaders::VertexInput vi;
                    if (ManifestInputFor(pi, u.name, &vi))
                    {
                        char s[64];
                        snprintf(s, sizeof(s), "%s%u (%s)", vi.usage, (unsigned)vi.usageIndex, vi.type);
                        r.status = gs::UniformStatus::Mapped;
                        r.source = s;
                        r.note = "vertex declaration element by usage";
                    }
                    else
                    {
                        r.status = gs::UniformStatus::Unmapped;
                        r.source = "-";
                        r.note = "no manifest input of this name";
                    }
                }
                else
                {
                    r.source = "-";
                    r.note = "category not handled";
                }
            }
        }
    }
    SceUID fd = OpenOut(OUT "names.tsv");
    Wr(fd, "category\tname\tvs_programs\tps_programs\tstatus\tsource\tnote\n");
    uint32_t distinct[5] = {}, mapped[5] = {}, nodata[5] = {}, unmapped[5] = {};
    static const char* const catName[5] = {"attribute", "uniform", "sampler", "aux", "ubuf"};
    for (const auto& kv : rows)
    {
        const NameRow& r = kv.second;
        const char* name = strchr(kv.first.c_str(), '|') + 1;
        const int c = r.category < 5 ? r.category : 4;
        ++distinct[c];
        const char* st = r.status == gs::UniformStatus::Mapped ? "mapped" : r.status == gs::UniformStatus::MappedNoData ? "mapped_no_data" : "unmapped";
        (r.status == gs::UniformStatus::Mapped ? mapped : r.status == gs::UniformStatus::MappedNoData ? nodata : unmapped)[c]++;
        Wr(fd, "%s\t%s\t%u\t%u\t%s\t%s\t%s\n", catName[c], name, r.vsCount, r.psCount, st, r.source.c_str(), r.note.c_str());
        if (c == SCE_GXM_PARAMETER_CATEGORY_UNIFORM)
            LOG("GAMESHADER NAME uniform %-34s vs %4u ps %4u %s [%s]\n", name, r.vsCount, r.psCount, st, r.source.c_str());
    }
    if (fd >= 0)
        sceIoClose(fd);
    LOG("GAMESHADER NAMES programs vs %u ps %u\n", progs[0], progs[1]);
    for (int c = 0; c < 3; ++c)
        LOG("GAMESHADER NAMES %s distinct %u mapped %u mapped_no_data %u unmapped %u\n", catName[c], distinct[c], mapped[c], nodata[c], unmapped[c]);
}

// ---- step 3: pictures ---------------------------------------------------------------------------------------------------
struct Probe
{
    int x, y;
    const char* want;
    const char* label;
};

static uint16_t g_texChecker = kNoTextureSlot, g_texSphere = kNoTextureSlot, g_texRad = kNoTextureSlot, g_texWhite = kNoTextureSlot,
                g_texCube = kNoTextureSlot;

struct SceneInputs
{
    float lightDir[3];
    float diffuse[3];
    float emissive[3];
    bool fog;
    float ambient;
    int material; // index of the material record: SetMaterial repacks only when the record POINTER changes
};

static void SetBlockVec(uint8_t* b, uint32_t off, float x, float y, float z, float w)
{
    const float v[4] = {x, y, z, w};
    memcpy(b + off, v, 16);
}

static void SetScene(Renderer* R, const SceneInputs& in)
{
    static uint8_t matPool[8][0xA0] __attribute__((aligned(16)));
    uint8_t* mat = matPool[in.material & 7];
    memset(mat, 0, 0xA0);
    const float one = 1.0f;
    memcpy(mat + 0x0C, in.diffuse, 12);
    memcpy(mat + 0x18, &one, 4);
    memcpy(mat + 0x1C, in.emissive, 12);
    memcpy(mat + 0x2C, &one, 4); // texture transform column 0 = (1, 0, 0)
    memcpy(mat + 0x40, &one, 4); // column 1 = (0, 1, 0)
    // camera: world translation (0, 0, -4), looking along +z. yScale 2 -> focal length 544 px.
    Mat4 proj;
    memset(&proj, 0, sizeof(proj));
    const float aspect = 960.0f / 544.0f, zn = 1.0f, zf = 100.0f;
    proj.m[5] = 2.0f;
    proj.m[0] = 2.0f / aspect;
    proj.m[10] = zf / (zf - zn);
    proj.m[11] = 1.0f;
    proj.m[14] = -zn * zf / (zf - zn);
    Mat4 view = Ident();
    view.m[14] = -4.0f;
    R->SetProjectionMatrix(proj);
    R->SetViewMatrix(view); // before SetObjectMatrix
    R->SetObjectMatrix(Ident());
    R->SetMaterial(reinterpret_cast<const EngineMaterial*>(mat)); // also writes the material's fog switch
    uint8_t* light = (uint8_t*)R->AcquireStateBlock(14);
    memset(light + 0x10, 0, 7 * 16);
    SetBlockVec(light, 0x10, 1, 1, 1, 1);
    SetBlockVec(light, 0x20, in.lightDir[0], in.lightDir[1], in.lightDir[2], 0);
    SetBlockVec(light, 0x30, in.ambient, in.ambient, in.ambient, 1);
    SetBlockVec(light, 0x40, 1, 1, 1, 1);
    uint8_t* fog = (uint8_t*)R->AcquireStateBlock(15); // written after SetMaterial: the values stay
    memset(fog + 0x10, 0, 32);
    if (in.fog)
    {
        SetBlockVec(fog, 0x10, 0, 0, 0, 0.25f); // plane: dot(pos, plane) = 0.25 * pos.w
        SetBlockVec(fog, 0x20, 0, 0, 1, 1);     // colour blue, switch on
    }
}

static const Vec4f kClear = {0.35f, 0.35f, 0.35f, 1.0f};

// gameshader::Draw draws at once, inside the scene that is open. Renderer::Clear with no scene open is deferred to the start of the
// back buffer scene of RenderAndPresent, so a frame that draws immediately opens the back buffer scene itself and clears inside it.
static void BeginFrameScene(Renderer* R)
{
    if (!BeginTargetScene(kTargetBackBuffer))
    {
        LOG("FAIL BeginTargetScene(back buffer)\n");
        g_fail = true;
    }
    R->Clear(0, 0, 960, 544, &kClear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
}

static void Frame(Renderer* R)
{
    R->RenderAndPresent(1.0f / 60.0f);
}

static void ShowPhase(Renderer* R, const char* phase, const Probe* probes, int probeCount, const SceneInputs& in, const Pair& pair2d,
                      const Pair& pairLit, const Mesh& quad, const Mesh& sphere)
{
    for (int i = 0; i < probeCount; ++i)
        LOG("GAMESHADER PROBE %s %d %d %s %s\n", phase, probes[i].x, probes[i].y, probes[i].want, probes[i].label);
    int errs = 0;
    gs::DrawOutcome last2d, lastLit;
    for (int f = 0; f < 150; ++f)
    {
        BeginFrameScene(R);
        SetScene(R, in);
        if (pair2d.ok && quad.vb)
        {
            gs::DrawRequest d;
            d.vsProgram = pair2d.vs;
            d.psProgram = pair2d.ps;
            d.decl = pair2d.decl;
            d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, flag::kColorRGB | flag::kColorAlpha);
            d.packedFlags = flag::kColorRGB | flag::kColorAlpha;
            d.geometry.stream[0] = quad.vb;
            d.geometry.indices = quad.ib;
            d.geometry.indexCount = quad.indexCount;
            gs::TextureBinding tb[1] = {{"sDiffuse", g_texChecker, gxm::SamplerState()}};
            tb[0].state.minFilter = tb[0].state.magFilter = kFilterPoint;
            tb[0].state.addrU = tb[0].state.addrV = kAddrClamp;
            d.textures = tb;
            d.textureCount = 1;
            d.defaultTexture2D = g_texWhite;
            d.defaultTextureCube = g_texCube;
            last2d = gs::Draw(d);
            if (last2d.status != gs::DrawStatus::Ok)
                ++errs;
        }
        if (pairLit.ok && sphere.vb)
        {
            gs::DrawRequest d;
            d.vsProgram = pairLit.vs;
            d.psProgram = pairLit.ps;
            d.decl = pairLit.decl;
            d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, flag::kDefault);
            d.packedFlags = flag::kDefault & ~flag::kCullCCW; // winding is not under test
            d.geometry.stream[0] = sphere.vb;
            d.geometry.indices = sphere.ib;
            d.geometry.indexCount = sphere.indexCount;
            gs::TextureBinding tb[2] = {{"sDiffuse", g_texSphere, gxm::SamplerState()}, {"sRadiosityMap", g_texRad, gxm::SamplerState()}};
            tb[0].state.minFilter = tb[0].state.magFilter = kFilterPoint;
            tb[0].state.addrU = tb[0].state.addrV = kAddrClamp;
            d.textures = tb;
            d.textureCount = 2;
            d.defaultTexture2D = g_texWhite;
            d.defaultTextureCube = g_texCube;
            lastLit = gs::Draw(d);
            if (lastLit.status != gs::DrawStatus::Ok)
                ++errs;
        }
        Frame(R);
        if (f == 60)
        {
            LOG("GAMESHADER SHOW %s\n", phase);
        }
    }
    LOG("GAMESHADER PHASE %s: 2d %s (unmapped %u nodata %u unbound %u), lit %s (unmapped %u nodata %u unbound %u), draw errors %d\n", phase,
        gs::StatusName(last2d.status), last2d.unmappedUniforms, last2d.noDataUniforms, last2d.unboundSamplers, gs::StatusName(lastLit.status),
        lastLit.unmappedUniforms, lastLit.noDataUniforms, lastLit.unboundSamplers, errs);
    if (errs)
        g_fail = true;
}

#include "phase_skin_omni.h"
#include "phase_postfx.h"
#include "phase_tbdr_discard.h"

static void Pictures(Renderer* R)
{
    // textures
    const uint32_t checker[4] = {0xFF0000FF, 0x00FF00FF, 0x0000FFFF, 0xFFFFFFFF}; // TL red, TR green, BL blue, BR white
    g_texChecker = MakeTexture(2, 2, checker);
    // sphere diffuse: top row white, bottom row yellow (v = 0 at the +Y pole)
    const uint32_t sph[4] = {0xFFFFFFFF, 0xFFFFFFFF, 0xFFFF00FF, 0xFFFF00FF};
    g_texSphere = MakeTexture(2, 2, sph);
    uint32_t rad[16];
    for (int i = 0; i < 16; ++i)
        rad[i] = 0x808080FF; // 0.5: the pixel shader multiplies by 2
    g_texRad = MakeTexture(4, 4, rad);
    uint32_t white[16];
    for (int i = 0; i < 16; ++i)
        white[i] = 0xFFFFFFFF;
    g_texWhite = MakeTexture(4, 4, white);
    g_texCube = MakeTexture(4, 4, white, true);
    LOG("textures: checker %u sphere %u rad %u white %u cube %u\n", g_texChecker, g_texSphere, g_texRad, g_texWhite, g_texCube);

    ViewportRecord vr;
    vr.x = vr.y = 0;
    vr.w = 960;
    vr.h = 544;
    SetViewportRecord(0, vr);
    R->SetupViewport(0, 0.0f);

    // Which technique keys give the pairs? Print a small table so the log shows the selector behaviour.
    for (uint32_t shader : {16u, 0u})
        for (uint8_t kind = 0; kind < 4; ++kind)
        {
            char hits[64] = "";
            for (uint8_t sel = 0; sel < 8; ++sel)
            {
                gs::PassKey k;
                k.variantSelector = sel;
                k.rendererMaskA = 0; // mask = (0 | material bits 1) & 0xFFFF = 1: the unknown renderer masks are taken as "nothing extra"
                k.shaderId = shader;
                k.kind = kind;
                gs::Selection s;
                if (gs::SelectTechnique(k, &s))
                    snprintf(hits + strlen(hits), sizeof(hits) - strlen(hits), " %u->v%u", sel, s.variant);
            }
            LOG("SELECT shader %u kind %u selectors giving a technique:%s\n", shader, kind, hits);
        }

    const Pair pair2d = Pick("2d", 0, 16, 0);
    const Pair pairLit = Pick("vlight", 2, 0, 0);
    const Mesh quad = MakeQuad2D(40, 40, 240, 240, 10.0f, 128);
    const Mesh sphere = MakeSphere(1.0f, 48, 32);
    if (!quad.vb || !sphere.vb)
    {
        LOG("FAIL: geometry allocation\n");
        g_fail = true;
        return;
    }

    // Sphere: centre (480, 272), silhouette radius 140.5 px (544 * 1 / sqrt(16 - 1)).
    const Probe quadProbes[] = {{90, 90, "red", "2d quad: top left texel is red"},
                                {190, 90, "green", "2d quad: top right texel is green"},
                                {90, 190, "blue", "2d quad: bottom left texel is blue"},
                                {190, 190, "white", "2d quad: bottom right texel is white"},
                                {20, 140, "clear", "2d quad: left of the quad is clear"},
                                {260, 140, "clear", "2d quad: right of the quad is clear"},
                                {140, 20, "clear", "2d quad: above the quad is clear"},
                                {140, 260, "clear", "2d quad: below the quad is clear"}};
    const Probe silhouette[] = {{480 + 130, 272, "nonclear", "sphere: inside the silhouette, right"},
                                {480 - 130, 272, "nonclear", "sphere: inside the silhouette, left"},
                                {480, 272 + 130, "nonclear", "sphere: inside the silhouette, below"},
                                {480, 272 - 130, "nonclear", "sphere: inside the silhouette, above"},
                                {480 + 153, 272, "clear", "sphere: outside the silhouette, right"},
                                {480 - 153, 272, "clear", "sphere: outside the silhouette, left"},
                                {480, 272 + 153, "clear", "sphere: outside the silhouette, below"},
                                {480, 272 - 153, "clear", "sphere: outside the silhouette, above"}};

    std::vector<Probe> pa(quadProbes, quadProbes + 8);
    pa.insert(pa.end(), silhouette, silhouette + 8);
    pa.push_back({480, 192, "lit", "lit_a: light toward the camera, upper (white texture row) is lit"});
    pa.push_back({480, 352, "litYellow", "lit_a: lower (yellow texture row) is lit yellow"});
    SceneInputs in = {{0, 0, -1}, {0.4f, 0.4f, 0.4f}, {0, 0, 0}, false, 0.1f, 0};
    ShowPhase(R, "lit_a", pa.data(), (int)pa.size(), in, pair2d, pairLit, quad, sphere);

    const Probe pb[] = {{480, 192, "dark", "lit_b: light away from the camera, upper is dark"},
                        {480, 352, "dark", "lit_b: lower is dark"},
                        {480 + 130, 272, "nonclear", "lit_b: silhouette right"},
                        {480 + 153, 272, "clear", "lit_b: outside right"}};
    in.lightDir[2] = 1;
    ShowPhase(R, "lit_b", pb, 4, in, pair2d, pairLit, quad, sphere);

    const Probe pc[] = {{480 + 90, 272, "lit", "lit_c: light along +x, right side is lit"},
                        {480 - 90, 272, "dark", "lit_c: left side is dark"}};
    in.lightDir[0] = 1;
    in.lightDir[2] = 0;
    ShowPhase(R, "lit_c", pc, 2, in, pair2d, pairLit, quad, sphere);

    const Probe pm[] = {{480, 192, "lit", "mat_dim: diffuse (0.2, 0.2, 0.2): upper is still lit (grey, darker than lit_a)"}};
    in.lightDir[0] = 0;
    in.lightDir[2] = -1;
    in.diffuse[0] = in.diffuse[1] = in.diffuse[2] = 0.2f;
    in.material = 1;
    ShowPhase(R, "mat_dim", pm, 1, in, pair2d, pairLit, quad, sphere);

    // Material colour per channel: the diffuse and emissive colour of the real bVLight program (the vertex program reads them as
    // float4 registers c58 / c59). Predicted upper pixel: 2 * (0.92 * diffuse + emissive) clamped, e.g. diffuse (0.5, 0.05, 0.05)
    // gives about (235, 23, 23); diffuse 0.1 plus emissive (0.5, 0, 0) gives about (255, 46, 46).
    struct MatPhase { const char* name; float d[3], e[3]; const char* want; const char* label; };
    const MatPhase mats[] = {
        {"mat_dr", {0.5f, 0.05f, 0.05f}, {0, 0, 0}, "domR", "mat_dr: diffuse (0.5, 0.05, 0.05): upper is red"},
        {"mat_dg", {0.05f, 0.5f, 0.05f}, {0, 0, 0}, "domG", "mat_dg: diffuse (0.05, 0.5, 0.05): upper is green"},
        {"mat_db", {0.05f, 0.05f, 0.5f}, {0, 0, 0}, "domB", "mat_db: diffuse (0.05, 0.05, 0.5): upper is blue"},
        {"mat_er", {0.1f, 0.1f, 0.1f}, {0.5f, 0, 0}, "domR", "mat_er: diffuse 0.1 + emissive (0.5, 0, 0): upper is red"},
        {"mat_eg", {0.1f, 0.1f, 0.1f}, {0, 0.5f, 0}, "domG", "mat_eg: diffuse 0.1 + emissive (0, 0.5, 0): upper is green"},
        {"mat_eb", {0.1f, 0.1f, 0.1f}, {0, 0, 0.5f}, "domB", "mat_eb: diffuse 0.1 + emissive (0, 0, 0.5): upper is blue"}};
    int matId = 3;
    for (const MatPhase& m : mats)
    {
        const Probe pm1[] = {{480, 192, m.want, m.label}};
        memcpy(in.diffuse, m.d, sizeof(in.diffuse));
        memcpy(in.emissive, m.e, sizeof(in.emissive));
        in.material = matId++;
        ShowPhase(R, m.name, pm1, 1, in, pair2d, pairLit, quad, sphere);
    }
    in.emissive[0] = in.emissive[1] = in.emissive[2] = 0;

    const Probe pf[] = {{480, 192, "bluish", "fog_on: blue fog, upper is blue"}, {480, 352, "bluish", "fog_on: lower is blue"}};
    in.diffuse[0] = in.diffuse[1] = in.diffuse[2] = 0.4f;
    in.emissive[0] = 0;
    in.material = 2;
    in.fog = true;
    ShowPhase(R, "fog_on", pf, 2, in, pair2d, pairLit, quad, sphere);

    // ---- Phase 12: alpha_test (3 rows x 3 alpha regions using pair2d) ------------------------------------------------
    {
        const uint32_t pxA0[4] = {0xFF000000, 0xFF000000, 0xFF000000, 0xFF000000};
        const uint32_t pxA64[4] = {0x00FF0040, 0x00FF0040, 0x00FF0040, 0x00FF0040};
        const uint32_t pxA255[4] = {0x0000FFFF, 0x0000FFFF, 0x0000FFFF, 0x0000FFFF};
        const uint16_t colTex[3] = {MakeTexture(2, 2, pxA0), MakeTexture(2, 2, pxA64), MakeTexture(2, 2, pxA255)};
        const float colX0[3] = {40.0f, 160.0f, 280.0f};
        const float colX1[3] = {140.0f, 260.0f, 380.0f};
        const float rowY0[3] = {60.0f, 180.0f, 300.0f};
        const float rowY1[3] = {140.0f, 260.0f, 380.0f};
        const uint32_t rowFlags[3] = {
            flag::kColorRGB | flag::kColorAlpha | flag::kAlphaTestOff,
            flag::kColorRGB | flag::kColorAlpha,
            flag::kColorRGB | flag::kColorAlpha | flag::kAlphaRef80,
        };
        Mesh cells[3][3];
        for (int r = 0; r < 3; ++r)
            for (int c = 0; c < 3; ++c)
                cells[r][c] = MakeQuad2D(colX0[c], rowY0[r], colX1[c], rowY1[r], 10.0f, 128);

        const Probe pAlpha[9] = {
            {90, 100, "red", "alpha_test: off, a=0 draws red"},
            {210, 100, "green", "alpha_test: off, a=64 draws green"},
            {330, 100, "blue", "alpha_test: off, a=255 draws blue"},
            {90, 220, "clear", "alpha_test: ref 0, a=0 discarded"},
            {210, 220, "green", "alpha_test: ref 0, a=64 draws green"},
            {330, 220, "blue", "alpha_test: ref 0, a=255 draws blue"},
            {90, 340, "clear", "alpha_test: ref 128, a=0 discarded"},
            {210, 340, "clear", "alpha_test: ref 128, a=64 discarded"},
            {330, 340, "blue", "alpha_test: ref 128, a=255 draws blue"},
        };
        for (const Probe& pr : pAlpha)
            LOG("GAMESHADER PROBE alpha_test %d %d %s %s\n", pr.x, pr.y, pr.want, pr.label);

        SceneInputs alphaScene = {{0, 0, -1}, {0.4f, 0.4f, 0.4f}, {0, 0, 0}, false, 0.1f, 0};
        int errs = 0;
        gs::DrawOutcome lastAlpha;
        for (int f = 0; f < 150; ++f)
        {
            BeginFrameScene(R);
            SetScene(R, alphaScene);
            if (pair2d.ok)
            {
                for (int r = 0; r < 3; ++r)
                    for (int c = 0; c < 3; ++c)
                    {
                        if (!cells[r][c].vb)
                            continue;
                        gs::DrawRequest d;
                        d.vsProgram = pair2d.vs;
                        d.psProgram = pair2d.ps;
                        d.decl = pair2d.decl;
                        d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, rowFlags[r]);
                        d.packedFlags = rowFlags[r];
                        d.geometry.stream[0] = cells[r][c].vb;
                        d.geometry.indices = cells[r][c].ib;
                        d.geometry.indexCount = cells[r][c].indexCount;
                        gs::TextureBinding tb[1] = {{"sDiffuse", colTex[c], gxm::SamplerState()}};
                        tb[0].state.minFilter = tb[0].state.magFilter = kFilterPoint;
                        tb[0].state.addrU = tb[0].state.addrV = kAddrClamp;
                        d.textures = tb;
                        d.textureCount = 1;
                        d.defaultTexture2D = g_texWhite;
                        d.defaultTextureCube = g_texCube;
                        lastAlpha = gs::Draw(d);
                        if (lastAlpha.status != gs::DrawStatus::Ok)
                            ++errs;
                    }
            }
            Frame(R);
            if (f == 60)
                LOG("GAMESHADER SHOW alpha_test\n");
        }
        LOG("GAMESHADER PHASE alpha_test: %s (unmapped %u nodata %u unbound %u), draw errors %d\n",
            gs::StatusName(lastAlpha.status), lastAlpha.unmappedUniforms, lastAlpha.noDataUniforms, lastAlpha.unboundSamplers, errs);
        if (errs)
            g_fail = true;
    }

    // ---- Phase 13: queued_3d (100% queued frame: off-screen target + deferred clear + 2 sorted 3D spheres + 2D quad) -
    {
        static uint8_t qDiffuseBmp[0x30] __attribute__((aligned(16)));
        static uint8_t qRadBmp[0x30] __attribute__((aligned(16)));
        static uint8_t qDiffusePx[4 * 4 * 4] __attribute__((aligned(16)));
        static uint8_t qRadPx[4 * 4 * 4] __attribute__((aligned(16)));
        for (int i = 0; i < 16; ++i)
        {
            qDiffusePx[i * 4 + 0] = 0xFF; qDiffusePx[i * 4 + 1] = 0xFF; qDiffusePx[i * 4 + 2] = 0xFF; qDiffusePx[i * 4 + 3] = 0xFF;
            qRadPx[i * 4 + 0] = 0x80; qRadPx[i * 4 + 1] = 0x80; qRadPx[i * 4 + 2] = 0x80; qRadPx[i * 4 + 3] = 0xFF;
        }
        auto initBitmapRec = [](uint8_t* rec, uint32_t hash, const void* px) {
            memset(rec, 0, 0x30);
            const uint32_t addr = (uint32_t)(uintptr_t)px;
            const int16_t slot = -1;
            const uint16_t kind = 0;
            const int32_t w = 4, h = 4, sz = 4 * 4 * 4;
            memcpy(rec + 0x04, &hash, 4);
            memcpy(rec + 0x0C, &addr, 4);
            memcpy(rec + 0x10, &slot, 2);
            memcpy(rec + 0x12, &kind, 2);
            memcpy(rec + 0x14, &w, 4);
            memcpy(rec + 0x18, &h, 4);
            memcpy(rec + 0x1C, &sz, 4);
            rec[0x20] = 4; // linear filter flag
            rec[0x29] = 0; // 1 mip level
            rec[0x2C] = 12; // A8R8G8B8
        };
        initBitmapRec(qDiffuseBmp, 0x11111111u, qDiffusePx);
        initBitmapRec(qRadBmp, 0x22222222u, qRadPx);
        SetEngineHandleResolver([](uint32_t h) -> void* {
            if (h == 1u) return qDiffuseBmp;
            if (h == 2u) return qRadBmp;
            return nullptr;
        });

        static uint8_t matPlain[0xC0] __attribute__((aligned(16)));
        static uint8_t matLeft[0xC0] __attribute__((aligned(16)));
        static uint8_t matRight[0xC0] __attribute__((aligned(16)));
        auto initMat = [](uint8_t* m, float r, float g, float b, bool textured) {
            memset(m, 0, 0xC0);
            const float diff[3] = {r, g, b};
            const float one = 1.0f;
            const uint16_t bits = 1;
            memcpy(m + 0x0C, diff, 12);
            memcpy(m + 0x18, &one, 4);
            memcpy(m + 0x2C, &one, 4);
            memcpy(m + 0x40, &one, 4);
            memcpy(m + 0x44, &bits, 2);
            if (textured)
            {
                const uint32_t hDiff = 1u, hRad = 2u;
                memcpy(m + 0x9C, &hDiff, 4);
                memcpy(m + 0xA4, &hRad, 4);
            }
        };
        initMat(matPlain, 1.0f, 1.0f, 1.0f, false);
        initMat(matLeft, 0.5f, 0.05f, 0.05f, true);
        initMat(matRight, 0.05f, 0.05f, 0.5f, true);

        TargetCreateDesc td;
        td.width = 128;
        td.height = 128;
        td.color = TargetColorFormat::U8U8U8U8;
        td.depthStencil = false;
        td.name = "queued_3d_off";
        const TargetHandle offTarget = CreateTarget(td);

        ViewportRecord vr1;
        vr1.x = vr1.y = 0;
        vr1.w = 128;
        vr1.h = 128;
        vr1.flags = kViewportRenderToTarget;
        vr1.target = offTarget;
        SetViewportRecord(1, vr1);

        TargetDescriptor offDesc;
        memset(&offDesc, 0, sizeof(offDesc));
        offDesc.bind = -1;
        offDesc.colorTarget = offTarget;
        offDesc.colorTarget1 = kNoTarget;
        offDesc.depthTarget = kNoTarget;

        const int seg = 48, rings = 32;
        const int nv = (seg + 1) * (rings + 1);
        const uint32_t indexCount = (uint32_t)(seg * rings * 6);
        VertexBuffer* vb = R->CreateVertexBuffer((uint32_t)nv * 36u, BufferPoolManaged | BufferWriteOnly);
        IndexBuffer* ib = R->CreateIndexBuffer(indexCount, BufferPoolManaged | BufferWriteOnly);
        if (!vb || !ib || offTarget == kNoTarget)
        {
            LOG("FAIL queued_3d: resource creation (vb=%p ib=%p target=%d)\n", (void*)vb, (void*)ib, (int)offTarget);
            g_fail = true;
        }
        else
        {
            void* vptr = gxm::LockVertexBuffer(vb, 0, 0, 0);
            void* iptr = gxm::LockIndexBuffer(ib, 0, 0, 0);
            if (vptr && iptr)
                FillSphereRaw(vptr, (uint16_t*)iptr, 1.0f, seg, rings); // raw UN-SWAPPED D3DCOLOR normals
            if (vptr) gxm::UnlockVertexBuffer(vb);
            if (iptr) gxm::UnlockIndexBuffer(ib);

            EngineMesh engineMesh;
            engineMesh.stream0 = vb;
            engineMesh.indices = ib;
            engineMesh.primType = PrimitiveTriangleList;
            engineMesh.shaderId = 0;
            engineMesh.numVertices = (uint32_t)nv;
            engineMesh.primCount = indexCount / 3u;
            engineMesh.stride = 36;

            Mat4 proj;
            memset(&proj, 0, sizeof(proj));
            const float aspect = 960.0f / 544.0f, zn = 1.0f, zf = 100.0f;
            proj.m[5] = 2.0f;
            proj.m[0] = 2.0f / aspect;
            proj.m[10] = zf / (zf - zn);
            proj.m[11] = 1.0f;
            proj.m[14] = -zn * zf / (zf - zn);
            Mat4 view = Ident();
            view.m[14] = -4.0f;
            Mat4 objLeft = Ident();
            objLeft.m[12] = -1.2f;
            Mat4 objRight = Ident();
            objRight.m[12] = 1.2f;

            const Probe pQueued[4] = {
                {80, 80, "yellow", "queued_3d: off-screen target quad is yellow"},
                {317, 220, "domR", "queued_3d: left sphere upper is red (sorted after right)"},
                {643, 220, "domB", "queued_3d: right sphere upper is blue (sorted before left)"},
                {480, 272, "clear", "queued_3d: centre gap between spheres is clear"},
            };
            for (const Probe& pr : pQueued)
                LOG("GAMESHADER PROBE queued_3d %d %d %s %s\n", pr.x, pr.y, pr.want, pr.label);

            for (int f = 0; f < 150; ++f)
            {
                // 1) Viewport 1: queue yellow DrawQuadRect into off-screen target (128x128).
                R->SetupViewport(1, 0.0f);
                R->SetMaterial(reinterpret_cast<const EngineMaterial*>(matPlain));
                SetDefaultBitmap(nullptr);
                gxm::Draw2DSetTexture(kNoTextureSlot);
                CurrentQueueItem().setTargetDescriptor((uint32_t)(uintptr_t)&offDesc);
                const Vec2f offP0 = {0.0f, 0.0f}, offP1 = {128.0f, 128.0f};
                const Vec4f yellow = {0.5f, 0.5f, 0.0f, 1.0f}; // ph_2d multiplies by 2 -> (1, 1, 0)
                R->DrawQuadRect(&offP0, &offP1, nullptr, nullptr, &yellow, &yellow, 10.0f, 0);
                R->Virtual106();
                CurrentQueueItem().setTargetDescriptor(0);

                // 2) Viewport 0: deferred back-buffer clear + 2 sorted 3D EngineMesh spheres + top-left 2D quad.
                R->SetupViewport(0, 0.0f);
                R->Clear(0, 0, 960, 544, &kClear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);
                R->SetProjectionMatrix(proj);
                R->SetViewMatrix(view);
                uint8_t* light = (uint8_t*)R->AcquireStateBlock(14);
                memset(light + 0x10, 0, 7 * 16);
                SetBlockVec(light, 0x10, 1, 1, 1, 1);
                SetBlockVec(light, 0x20, 0, 0, -1, 0);
                SetBlockVec(light, 0x30, 0.1f, 0.1f, 0.1f, 1);
                SetBlockVec(light, 0x40, 1, 1, 1, 1);
                uint8_t* fog = (uint8_t*)R->AcquireStateBlock(15);
                memset(fog + 0x10, 0, 32);
                SetBlockVec(fog, 0x10, 0, 0, 0, 1.0f); // plane w = 1 -> dot(pos, c70) = 1 -> fog weight 0 after SetMaterial sets switch 1

                // Default bitmap provides grey 0.5 radiosity through SlotForBitmap for sRadiosityMap.
                SetDefaultBitmap(reinterpret_cast<EngineBitmap*>(qRadBmp));

                // Sphere 1 (left, red, lower depthKey -> drawn SECOND after RadixSort).
                R->SetObjectMatrix(objLeft);
                R->SetMaterial(reinterpret_cast<const EngineMaterial*>(matLeft));
                QueueItem& q = CurrentQueueItem();
                q.setKind(1);
                q.setSort(0, 0, 0);
                q.setVariant(2);
                q.setRenderFlags(flag::kDefault & ~flag::kCullCCW);
                q.setDepthKey(1.0f);
                q.setTargetDescriptor(0);
                R->EnqueueDrawItem(&engineMesh, 0);

                // Sphere 2 (right, blue, higher depthKey -> drawn FIRST by RadixSort).
                R->SetObjectMatrix(objRight);
                R->SetMaterial(reinterpret_cast<const EngineMaterial*>(matRight));
                q.setKind(1);
                q.setSort(0, 0, 0);
                q.setVariant(2);
                q.setRenderFlags(flag::kDefault & ~flag::kCullCCW);
                q.setDepthKey(10.0f);
                q.setTargetDescriptor(0);
                R->EnqueueDrawItem(&engineMesh, 0);

                // Top-left quad sampling the off-screen target.
                gxm::SamplerState ss;
                ss.minFilter = ss.magFilter = kFilterPoint;
                ss.addrU = ss.addrV = kAddrClamp;
                gxm::Draw2DSetTexture(TargetTextureSlot(offTarget), ss);
                const Vec2f qp0 = {30.0f, 30.0f}, qp1 = {130.0f, 130.0f};
                const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
                const Vec4f halfWhite = {0.5f, 0.5f, 0.5f, 1.0f};
                R->DrawQuadRect(&qp0, &qp1, uv0, uv1, &halfWhite, &halfWhite, 10.0f, 0);
                gxm::Draw2DSetTexture(kNoTextureSlot);

                R->RenderAndPresent(1.0f / 60.0f);
                R->Virtual5();
                if (f == 60)
                    LOG("GAMESHADER SHOW queued_3d\n");
            }
            LOG("GAMESHADER PHASE queued_3d: ok (offTarget %d, vb renames %u)\n", (int)offTarget,
                (unsigned)gxm::VertexBufferRenameCount(vb));
        }

        if (offTarget != kNoTarget)
            DestroyTarget(offTarget);
        int16_t sDiff = -1, sRad = -1;
        memcpy(&sDiff, qDiffuseBmp + 0x10, 2);
        memcpy(&sRad, qRadBmp + 0x10, 2);
        if (sDiff >= 0) R->ReleaseTextureSlot((uint32_t)sDiff);
        if (sRad >= 0) R->ReleaseTextureSlot((uint32_t)sRad);
        R->DestroyVertexBuffer(vb);
        R->DestroyIndexBuffer(ib);
        SetDefaultBitmap(nullptr);
        SetEngineHandleResolver(nullptr);
        R->SetupViewport(0, 0.0f);
        R->Virtual5();
    }

    RunSkinAndOmniPhases(R);
    PhasePostFx(R);
}

// ---- step 4: coverage ------------------------------------------------------------------------------------------------------
struct Tri
{
    int vs, ps, decl;
    bool operator<(const Tri& o) const
    {
        if (vs != o.vs) return vs < o.vs;
        if (ps != o.ps) return ps < o.ps;
        return decl < o.decl;
    }
};

static void* g_declStream[gs::kDeclCount][gs::kMaxStreams];

static bool PrepareDeclStreams(int decl)
{
    const gs::Decl* d = gs::DeclAt(decl);
    if (!d)
        return false;
    for (int s = 0; s < gs::DeclStreamCount(decl); ++s)
    {
        const uint32_t stride = gs::DeclStride(decl, s);
        uint8_t* b = (uint8_t*)ArenaAlloc(stride * 4 + 64);
        if (!b)
            return false;
        g_declStream[decl][s] = b;
        const float xs[4] = {-0.5f, 0.5f, -0.5f, 0.5f}, ys[4] = {0.5f, 0.5f, -0.5f, -0.5f};
        for (int e = 0; e < d->elementCount; ++e)
        {
            const gs::DeclElement& el = d->element[e];
            if (el.stream != s)
                continue;
            const bool isPos = el.usage == gs::U_POSITION && el.usageIndex == 0;
            const bool isFloat = el.type <= gs::T_FLOAT4;
            for (int v = 0; v < 4; ++v)
            {
                uint8_t* at = b + v * stride + el.offset;
                if (isPos && isFloat)
                {
                    const float p[4] = {xs[v], ys[v], 0.5f, 1.0f};
                    memcpy(at, p, 4 * (el.type + 1 < 4 ? el.type + 1 : 4));
                }
                else if (el.usage == gs::U_NORMAL && el.type == gs::T_D3DCOLOR)
                {
                    const uint8_t n[4] = {128, 128, 255, 255}; // coverage pass: no picture, byte order does not matter
                    memcpy(at, n, 4);
                }
            }
        }
    }
    return true;
}

static void Coverage(Renderer* R)
{
    std::set<Tri> tris;
    uint32_t passesTotal = 0, passesNoProgram = 0;
    for (uint32_t t = 0; t < shaders::TechniqueCount(); ++t)
    {
        const shaders::Technique* tq = shaders::TechniqueAt(t);
        for (int p = 0; p < tq->passCount && p < 3; ++p)
        {
            ++passesTotal;
            const shaders::RequestInfo* vr = shaders::Request(tq->vsRequest[p]);
            const shaders::RequestInfo* pr = shaders::Request(tq->psRequest[p]);
            if (!vr || !pr || vr->program < 0 || pr->program < 0)
            {
                ++passesNoProgram;
                continue;
            }
            tris.insert({vr->program, pr->program, (int)tq->decl});
        }
    }
    std::set<std::pair<int, int>> pairs;
    for (const Tri& t : tris)
        pairs.insert({t.vs, t.ps});
    LOG("GAMESHADER COVERAGE population: techniques %u passes %u (no program: %u) distinct (vs,ps,decl) %u distinct (vs,ps) %u\n",
        (unsigned)shaders::TechniqueCount(), passesTotal, passesNoProgram, (unsigned)tris.size(), (unsigned)pairs.size());

    uint32_t* idx = (uint32_t*)nullptr;
    (void)idx;
    uint16_t* ib = (uint16_t*)ArenaAlloc(16);
    const uint16_t six[6] = {0, 1, 2, 2, 1, 3};
    memcpy(ib, six, sizeof(six));

    SceUID fd = OpenOut(OUT "coverage.tsv");
    Wr(fd, "vs\tps\tdecl\tstatus\tgxm\tunmapped\tnodata\tunbound\tvs_key\tps_key\n");
    uint32_t counts[(int)gs::DrawStatus::Count] = {};
    std::map<std::string, uint32_t> missing;
    uint32_t unmappedPairs = 0, unboundPairs = 0, noDataPairs = 0;
    uint32_t done = 0, inFrame = 0;
    uint32_t shown = 0;
    const uint32_t kPerFrame = 12;
    bool inScene = false;
    for (const Tri& t : tris)
    {
        if (!g_declStream[t.decl][0] && !PrepareDeclStreams(t.decl))
        {
            LOG("coverage: no memory for decl %d streams\n", t.decl);
            break;
        }
        if (!inScene)
        {
            BeginFrameScene(R);
            SetScene(R, {{0, 0, -1}, {0.4f, 0.4f, 0.4f}, {0, 0, 0}, false, 0.1f, 7});
            inScene = true;
        }
        gs::DrawRequest d;
        d.vsProgram = t.vs;
        d.psProgram = t.ps;
        d.decl = t.decl;
        d.fragmentVariant = FragmentVariantIndex(false, BlendMode::SrcAlphaInvSrcAlpha, flag::kDefault);
        d.packedFlags = flag::kDefault;
        for (int s = 0; s < gs::DeclStreamCount(t.decl); ++s)
            d.geometry.stream[s] = g_declStream[t.decl][s];
        d.geometry.indices = ib;
        d.geometry.indexCount = 6;
        d.defaultTexture2D = g_texWhite;
        d.defaultTextureCube = g_texCube;
        const gs::DrawOutcome o = gs::Draw(d);
        ++counts[(int)o.status];
        if (o.status == gs::DrawStatus::MissingElement)
            ++missing[std::string(o.detail) + " in decl " + std::to_string(t.decl)];
        if (o.status == gs::DrawStatus::Ok)
        {
            unmappedPairs += o.unmappedUniforms ? 1 : 0;
            noDataPairs += o.noDataUniforms ? 1 : 0;
            unboundPairs += o.unboundSamplers ? 1 : 0;
        }
        else if (shown < 25)
        {
            ++shown;
            LOG("coverage: vs %d [%s] ps %d [%s] decl %d -> %s %s (0x%08X)\n", t.vs, ProgKey(t.vs), t.ps, ProgKey(t.ps), t.decl,
                gs::StatusName(o.status), o.detail, (unsigned)o.gxmCode);
        }
        Wr(fd, "%d\t%d\t%d\t%s %s\t0x%08X\t%u\t%u\t%u\t%s\t%s\n", t.vs, t.ps, t.decl, gs::StatusName(o.status), o.detail, (unsigned)o.gxmCode,
           o.unmappedUniforms, o.noDataUniforms, o.unboundSamplers, ProgKey(t.vs), ProgKey(t.ps));
        ++done;
        if (++inFrame >= kPerFrame)
        {
            Frame(R);
            inScene = false;
            inFrame = 0;
        }
        if (done % 250 == 0)
            LOG("coverage: %u / %u (vertex programs %u, fragment programs %u)\n", done, (unsigned)tris.size(),
                (unsigned)gs::VertexProgramCount(), (unsigned)shaders::FragmentProgramCount());
    }
    if (inScene)
        Frame(R);
    if (fd >= 0)
        sceIoClose(fd);
    // MissingElement is a SKIP with a reason: the technique's declaration has no element for an input of the vertex program
    // (Direct3D 9 would feed zero; GXM cannot read an attribute without a stream). Everything else that is not Ok is an error.
    const uint32_t skipped = counts[(int)gs::DrawStatus::MissingElement];
    uint32_t bad = 0;
    for (int i = 1; i < (int)gs::DrawStatus::Count; ++i)
        if (i != (int)gs::DrawStatus::MissingElement)
            bad += counts[i];
    LOG("GAMESHADER COVERAGE result: triples %u drawn_ok %u with_error %u skipped %u (declaration lacks an input of the vertex program); passes "
        "without a program (two-colour pixel programs) %u\n",
        (unsigned)tris.size(), counts[0], bad, skipped, passesNoProgram);
    for (const auto& kv : missing)
        LOG("GAMESHADER COVERAGE skipped missing %s: %u\n", kv.first.c_str(), kv.second);
    for (int i = 1; i < (int)gs::DrawStatus::Count; ++i)
        if (counts[i] && i != (int)gs::DrawStatus::MissingElement)
            LOG("GAMESHADER COVERAGE error %s %u\n", gs::StatusName((gs::DrawStatus)i), counts[i]);
    LOG("GAMESHADER COVERAGE ok-draws with unmapped uniforms %u, with no-data uniforms %u, with unbound samplers %u; vertex programs %u, fragment "
        "programs %u\n",
        unmappedPairs, noDataPairs, unboundPairs, (unsigned)gs::VertexProgramCount(), (unsigned)shaders::FragmentProgramCount());
}

int main(void)
{
    LOG("start\n");
    sceIoMkdir("ux0:data/fuelgx_gameshader", 0777);
    sceIoMkdir(OUT, 0777);
    Renderer* R = CreateGxmRenderer();
    if (!R->Initialize(960, 544, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false\n");
        LOG("FAIL Initialize\n");
        sceKernelExitProcess(1);
        return 1;
    }
    const float res = R->BuildShaderPrograms(0xFFFF);
    const shaders::BuildStats& st = shaders::Stats();
    if (res < 1.0f || !shaders::BuildFinished() || !st.registered)
    {
        LOG("STEP 1 FAIL: shader build %d / 1000, registered %d (needs the cache of backend_shaders)\n", (int)(res * 1000.0f), (int)st.registered);
        LOG("FAIL shaders\n");
        R->Shutdown();
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: renderer and shader programs (%u programs, %u techniques, compiles in this launch %u)\n", (unsigned)shaders::ProgramCount(),
        (unsigned)shaders::TechniqueCount(), st.compiled);
    if (!ArenaInit(4u * 1024 * 1024))
    {
        LOG("FAIL: arena\n");
        sceKernelExitProcess(1);
        return 1;
    }

    NameReport();
    LOG("STEP 2 PASS: name table written\n");

    Pictures(R);
    if (g_fail)
        LOG("STEP 3 FAIL: a picture draw returned an error\n");
    else
        LOG("STEP 3 PASS: picture draws returned no error (see the host check for the pixels)\n");

    SceUID skip = sceIoOpen(BASE "nocoverage", SCE_O_RDONLY, 0); // test aid: an empty file with this name skips step 4
    if (skip >= 0)
    {
        sceIoClose(skip);
        LOG("STEP 4 SKIPPED: %snocoverage exists\n", BASE);
    }
    else
    {
        Coverage(R);
        LOG("STEP 4 PASS: coverage pass ran (counts above)\n");
    }

    ProfileTbdrDiscard(R);

    gs::Release();
    if (g_arena)
    {
        fuelgx_gpu_free(g_arena, g_arenaUid, 1);
        g_arena = nullptr;
        g_arenaUid = -1;
    }
    R->Shutdown();
    LOG("done\n");
    sceKernelExitProcess(g_fail ? 1 : 0);
    return 0;
}
