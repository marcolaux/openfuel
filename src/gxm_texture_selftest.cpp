// FUELGX_SELFTEST: library-internal texture self-test. Compiled only with the CMake option FUELGX_SELFTEST.
//
// Creates textures of every supported format from generated pixel data and draws each on a quad with a private
// minimal textured Cg program (the real draw path does not exist yet). It owns its own device, patcher and Cg
// compiler, so it must not run next to a GxmRenderer. It does not read pixels back: it prints, for every quad, the
// screen positions it expects to carry a known colour ("SELFTEST PROBE label x y expected"), together with calibration
// swatches ("SELFTEST PALETTE name x y"), and tools/check_backend_texture.py compares both against the window
// screenshot.
#ifdef FUELGX_SELFTEST

#include <psp2/kernel/processmgr.h>

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "fuelgx/gxm_textures.h"
#include "gxm_internal.h"

using namespace fuelgx;
using namespace fuelgx::gxm;

namespace
{

// ---- generated pixel data -----------------------------------------------------------------------------------
struct F4
{
    float r, g, b, a;
};

const F4 kQuadColor[4] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 1, 1}}; // TL, TR, BL, BR
const float kQuadAlpha[4] = {1.0f, 2.0f / 3.0f, 1.0f / 3.0f, 0.0f};
const float kQuadLum[4] = {1.0f, 0.0f, 0.5f, 1.0f};
const F4 kLevelColor[6] = {{1, 0, 0, 1}, {0, 1, 0, 1}, {0, 0, 1, 1}, {1, 1, 0, 1}, {0, 1, 1, 1}, {1, 0, 1, 1}};

enum class Kind
{
    Quad,   // four quadrants
    Levels, // one colour per mip level
    Face    // one colour per cube face (param = face)
};
struct Pattern
{
    Kind kind;
    uint32_t param;
    bool lum;     // formats 20 / 26: value from kQuadLum
};

F4 Sample(const Pattern& p, uint32_t level, uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    switch (p.kind)
    {
    case Kind::Levels:
        return kLevelColor[level % 6];
    case Kind::Face:
        return kLevelColor[p.param % 6];
    case Kind::Quad:
    default:
    {
        const uint32_t q = (x >= w / 2 ? 1u : 0u) + (y >= h / 2 ? 2u : 0u);
        F4 c = kQuadColor[q];
        c.a = kQuadAlpha[q];
        if (p.lum)
            c.r = kQuadLum[q];
        return c;
    }
    }
}

uint32_t Q(float v, uint32_t maxv) { return (uint32_t)floorf(v * (float)maxv + 0.5f); }

uint16_t Half(float f)
{
    // values used here are 0, 1/3, 2/3, 1 (normal, no denormals needed)
    if (f == 0.0f)
        return 0;
    uint32_t b;
    memcpy(&b, &f, 4);
    const int e = (int)((b >> 23) & 0xFF) - 127 + 15;
    return (uint16_t)((e << 10) | ((b >> 13) & 0x3FF));
}

uint16_t Rgb565(const F4& c) { return (uint16_t)((Q(c.r, 31) << 11) | (Q(c.g, 63) << 5) | Q(c.b, 31)); }

void PutBlock(const TextureFormatRow& f, const F4& c, uint8_t* o)
{
    uint8_t* col = o;
    if (f.blockBytes == 16)
        col = o + 8;
    if (f.gxmFormat == kTexUBC2_ABGR)
    {
        const uint8_t n = (uint8_t)Q(c.a, 15);
        memset(o, n | (n << 4), 8);
    }
    else if (f.gxmFormat == kTexUBC3_ABGR)
    {
        o[0] = o[1] = (uint8_t)Q(c.a, 255);
        memset(o + 2, 0, 6);
    }
    const uint16_t c0 = Rgb565(c);
    col[0] = (uint8_t)c0;
    col[1] = (uint8_t)(c0 >> 8);
    col[2] = col[3] = 0; // c1 = 0 < c0: four-colour mode (c0 is never 0 for the colours used here except black, unused)
    memset(col + 4, 0, 4);
}

void PutTexel(const TextureFormatRow& f, const F4& c, uint8_t* o)
{
    switch (f.engineCode)
    {
    case 7: // A1R5G5B5
    {
        const uint16_t v = (uint16_t)((Q(c.a, 1) << 15) | (Q(c.r, 31) << 10) | (Q(c.g, 31) << 5) | Q(c.b, 31));
        memcpy(o, &v, 2);
        break;
    }
    case 8:
    {
        const uint16_t v = Rgb565(c);
        memcpy(o, &v, 2);
        break;
    }
    case 10: // A4R4G4B4
    {
        const uint16_t v = (uint16_t)((Q(c.a, 15) << 12) | (Q(c.r, 15) << 8) | (Q(c.g, 15) << 4) | Q(c.b, 15));
        memcpy(o, &v, 2);
        break;
    }
    case 12: // bytes B, G, R, A
        o[0] = (uint8_t)Q(c.b, 255);
        o[1] = (uint8_t)Q(c.g, 255);
        o[2] = (uint8_t)Q(c.r, 255);
        o[3] = (uint8_t)Q(c.a, 255);
        break;
    case 13: // X8R8G8B8: X byte left 0 on purpose, the 1RGB swizzle must make alpha read 1
        o[0] = (uint8_t)Q(c.b, 255);
        o[1] = (uint8_t)Q(c.g, 255);
        o[2] = (uint8_t)Q(c.r, 255);
        o[3] = 0;
        break;
    case 20: // R32F
        memcpy(o, &c.r, 4);
        break;
    case 23: // bytes in memory: R, G, B, A halves
    {
        const uint16_t h[4] = {Half(c.r), Half(c.g), Half(c.b), Half(c.a)};
        memcpy(o, h, 8);
        break;
    }
    case 26:
        o[0] = (uint8_t)Q(c.r, 255);
        break;
    default:
        break;
    }
}

// Tight source layout of gxm_textures.h: faces, levels, rows. Returns malloc'ed data.
uint8_t* Generate(uint8_t code, uint32_t w, uint32_t h, uint32_t mips, uint32_t faces, Pattern pat)
{
    const TextureFormatRow* f = FindTextureFormat(code);
    size_t total = 0;
    for (uint32_t l = 0; l < mips; ++l)
    {
        const uint32_t lw = (w >> l) ? (w >> l) : 1, lh = (h >> l) ? (h >> l) : 1;
        total += f->blockBytes ? (size_t)((lw + 3) / 4) * ((lh + 3) / 4) * f->blockBytes
                               : (size_t)lw * lh * (f->bitsPerPixel / 8u);
    }
    total *= faces;
    uint8_t* buf = (uint8_t*)calloc(1, total);
    uint8_t* o = buf;
    for (uint32_t face = 0; face < faces; ++face)
    {
        Pattern fp = pat;
        if (pat.kind == Kind::Face)
            fp.param = face;
        for (uint32_t l = 0; l < mips; ++l)
        {
            const uint32_t lw = (w >> l) ? (w >> l) : 1, lh = (h >> l) ? (h >> l) : 1;
            if (f->blockBytes)
            {
                const uint32_t bw = (lw + 3) / 4, bh = (lh + 3) / 4;
                for (uint32_t by = 0; by < bh; ++by)
                    for (uint32_t bx = 0; bx < bw; ++bx, o += f->blockBytes)
                        PutBlock(*f, Sample(fp, l, bx * 4, by * 4, lw, lh), o);
            }
            else
            {
                const uint32_t es = f->bitsPerPixel / 8u;
                for (uint32_t y = 0; y < lh; ++y)
                    for (uint32_t x = 0; x < lw; ++x, o += es)
                        PutTexel(*f, Sample(fp, l, x, y, lw, lh), o);
            }
        }
    }
    return buf;
}

uint16_t MakeSlot(const char* label, uint8_t code, uint32_t w, uint32_t h, uint32_t mips, bool cube, TextureLayout lay,
                  Pattern pat)
{
    uint8_t* px = Generate(code, w, h, mips, cube ? 6 : 1, pat);
    TextureCreateDesc d;
    d.engineFormat = code;
    d.width = (uint16_t)w;
    d.height = (uint16_t)h;
    d.mipCount = (uint8_t)mips;
    d.cube = cube;
    d.layout = lay;
    d.pixels = px;
    const uint16_t s = CreateTextureSlot(d);
    free(px);
    FUELGX_LOG("SELFTEST TEX %-28s format %2u %4u x %-4u mips %u%s -> %s (slot %u)\n", label, (unsigned)code, w, h, mips,
               cube ? " cube" : "", s == kNoTextureSlot ? "FAIL" : "ok", (unsigned)s);
    return s;
}

// ---- cells, quads, probes -----------------------------------------------------------------------------------
struct Quad
{
    float x, y, w, h, u0, v0, u1, v1;
    float dir[3];
    bool cube;
    uint16_t slot;
    SamplerState ss;
    float mode; // 0 rgb, 1 alpha as grey, 2 flat colour
    float color[4];
};
Quad g_quads[256];
uint32_t g_quadCount = 0;
uint16_t g_dummySlot = kNoTextureSlot;
int g_fail = 0;

struct PaletteEntry
{
    const char* name;
    float c[4];
};
const PaletteEntry kPalette[] = {
    {"red", {1, 0, 0, 1}},         {"green", {0, 1, 0, 1}},       {"blue", {0, 0, 1, 1}},
    {"white", {1, 1, 1, 1}},       {"yellow", {1, 1, 0, 1}},      {"cyan", {0, 1, 1, 1}},
    {"magenta", {1, 0, 1, 1}},     {"black", {0, 0, 0, 1}},       {"grey85", {1.f / 3, 1.f / 3, 1.f / 3, 1}},
    {"grey170", {2.f / 3, 2.f / 3, 2.f / 3, 1}}, {"grey128", {0.5f, 0.5f, 0.5f, 1}}, {"ltcyan", {0.5f, 1, 1, 1}},
};
const uint32_t kPaletteCount = sizeof(kPalette) / sizeof(kPalette[0]);

Quad* AddQuad(float x, float y, float w, float h, uint16_t slot, const SamplerState& ss)
{
    if (g_quadCount >= sizeof(g_quads) / sizeof(g_quads[0]) || slot == kNoTextureSlot)
        return nullptr;
    Quad& q = g_quads[g_quadCount++];
    q = Quad();
    q.x = x; q.y = y; q.w = w; q.h = h;
    q.u1 = 1; q.v1 = 1;
    q.slot = slot;
    q.ss = ss;
    return &q;
}

void Probe(const char* kind, const char* label, float x, float y, const char* expect)
{
    FUELGX_LOG("SELFTEST %s %s %d %d %s\n", kind, label, (int)x, (int)y, expect);
}

SamplerState PointClamp()
{
    SamplerState s;
    s.minFilter = s.magFilter = kFilterPoint;
    s.addrU = s.addrV = kAddrClamp;
    return s;
}

// Four-quadrant probes on a quad that shows a Pattern::Quad texture.
void QuadrantProbes(const char* label, const Quad& q, const char* const names[4], const char* kind = "PROBE")
{
    static const char* suffix[4] = {"TL", "TR", "BL", "BR"};
    for (int i = 0; i < 4; ++i)
    {
        char l[64];
        snprintf(l, sizeof(l), "%s.%s", label, suffix[i]);
        Probe(kind, l, q.x + q.w * (i % 2 ? 0.75f : 0.25f), q.y + q.h * (i / 2 ? 0.75f : 0.25f), names[i]);
    }
}

struct FormatTest
{
    const char* label;
    uint8_t code;
    const char* rgb[4];
    const char* alpha[4]; // null: alpha cell not drawn
};
const FormatTest kFormats[] = {
    {"A1R5G5B5", 7, {"red", "green", "blue", "white"}, {"white", "white", "black", "black"}},
    {"R5G6B5", 8, {"red", "green", "blue", "white"}, {nullptr}},
    {"A4R4G4B4", 10, {"red", "green", "blue", "white"}, {"white", "grey170", "grey85", "black"}},
    {"A8R8G8B8", 12, {"red", "green", "blue", "white"}, {"white", "grey170", "grey85", "black"}},
    {"X8R8G8B8", 13, {"red", "green", "blue", "white"}, {"white", "white", "white", "white"}},
    {"DXT1", 14, {"red", "green", "blue", "white"}, {nullptr}},
    {"DXT3", 15, {"red", "green", "blue", "white"}, {"white", "grey170", "grey85", "black"}},
    {"DXT5", 16, {"red", "green", "blue", "white"}, {"white", "grey170", "grey85", "black"}},
    {"R32F", 20, {"white", "cyan", "ltcyan", "white"}, {nullptr}},
    {"A16B16G16R16F", 23, {"red", "green", "blue", "white"}, {"white", "grey170", "grey85", "black"}},
    {"L8", 26, {"white", "black", "grey128", "white"}, {"white", "white", "white", "white"}},
    {"DXT5(code17)", 17, {"red", "green", "blue", "white"}, {nullptr}},
};

constexpr float kRowY0 = 44.0f, kRowPitch = 100.0f, kCellPitch = 94.0f, kCellX0 = 16.0f;
float CellX(int i) { return kCellX0 + kCellPitch * (float)i; }
float RowY(int r) { return kRowY0 + kRowPitch * (float)r; }

void BuildScene()
{
    SamplerState pt = PointClamp();

    // Calibration swatches: the check script classifies every probe by the nearest swatch as captured, so it does not
    // depend on how the host window capture shifts saturated colours.
    for (uint32_t i = 0; i < kPaletteCount; ++i)
    {
        Quad* q = AddQuad(16.0f + 44.0f * (float)i, 8.0f, 32, 24, g_dummySlot, pt);
        if (!q)
            continue;
        q->mode = 2;
        memcpy(q->color, kPalette[i].c, sizeof(q->color));
        Probe("PALETTE", kPalette[i].name, q->x + 16, q->y + 12, kPalette[i].name);
    }

    // Rows 0 and 1: one cell per format (colour), then the alpha channel shown as grey.
    const uint32_t nf = sizeof(kFormats) / sizeof(kFormats[0]);
    uint16_t slots[sizeof(kFormats) / sizeof(kFormats[0])];
    for (uint32_t i = 0; i < nf; ++i)
    {
        const FormatTest& ft = kFormats[i];
        slots[i] = MakeSlot(ft.label, ft.code, 16, 16, 1, false, TextureLayout::Auto,
                            {Kind::Quad, 0, ft.code == 20 || ft.code == 26});
        if (slots[i] == kNoTextureSlot)
            g_fail++;
    }
    int c0 = 0, c1 = 0;
    for (uint32_t i = 0; i < nf; ++i)
    {
        const FormatTest& ft = kFormats[i];
        const bool row0 = ft.code != 26 && ft.code != 17;
        Quad* q = AddQuad(row0 ? CellX(c0++) : CellX(c1++), RowY(row0 ? 0 : 1) + 8, 64, 64, slots[i], pt);
        if (q)
            QuadrantProbes(ft.label, *q, ft.rgb);
    }
    for (uint32_t i = 0; i < nf; ++i)
    {
        const FormatTest& ft = kFormats[i];
        if (!ft.alpha[0])
            continue;
        Quad* q = AddQuad(CellX(c1++), RowY(1) + 8, 64, 64, slots[i], pt);
        if (!q)
            continue;
        q->mode = 1;
        char l[48];
        snprintf(l, sizeof(l), "%s.alpha", ft.label);
        QuadrantProbes(l, *q, ft.alpha);
    }

    // Row 2: layouts.
    const float y2 = RowY(2) + 8;
    {
        uint16_t s = MakeSlot("swizzled 16x16", 12, 16, 16, 1, false, TextureLayout::Swizzled, {Kind::Quad, 0, false});
        Quad* q = AddQuad(CellX(0), y2, 64, 64, s, pt);
        if (q)
            QuadrantProbes("swizzled16x16", *q, kFormats[3].rgb);
        else
            g_fail++;
    }
    {
        uint16_t s = MakeSlot("swizzled 32x8", 12, 32, 8, 1, false, TextureLayout::Swizzled, {Kind::Quad, 0, false});
        Quad* q = AddQuad(CellX(1), y2, 64, 16, s, pt);
        if (q)
            QuadrantProbes("swizzled32x8", *q, kFormats[3].rgb);
        else
            g_fail++;
    }
    {
        uint16_t s = MakeSlot("linear 20x12 (NPOT)", 12, 20, 12, 1, false, TextureLayout::Auto, {Kind::Quad, 0, false});
        Quad* q = AddQuad(CellX(2), y2, 80, 48, s, pt);
        if (q)
            QuadrantProbes("linear20x12", *q, kFormats[3].rgb);
        else
            g_fail++;
    }
    SamplerState mipSs;
    mipSs.minFilter = mipSs.magFilter = kFilterLinear;
    mipSs.mipFilter = kMipFilterEnabled;
    mipSs.addrU = mipSs.addrV = kAddrClamp;
    static const char* const lvlName[4] = {"red", "green", "blue", "yellow"};
    uint16_t mipSlot = kNoTextureSlot;
    for (int k = 0; k < 2; ++k)
    {
        const uint8_t code = k == 0 ? 12 : 14;
        uint16_t s = MakeSlot(k == 0 ? "mip chain A8R8G8B8 32x32x6" : "mip chain DXT1 32x32x6", code, 32, 32, 6, false,
                              TextureLayout::Auto, {Kind::Levels, 0, false});
        if (k == 0)
            mipSlot = s;
        float x = CellX(3 + k);
        const float size[4] = {32, 16, 8, 4};
        for (int l = 0; l < 4; ++l)
        {
            Quad* q = AddQuad(x, y2, size[l], size[l], s, mipSs);
            if (!q)
            {
                g_fail++;
                break;
            }
            char lab[48];
            snprintf(lab, sizeof(lab), "%s.level%d", k == 0 ? "mipA8R8G8B8" : "mipDXT1", l);
            Probe("PROBE", lab, q->x + q->w / 2, q->y + q->h / 2, lvlName[l]);
            x += size[l] + 2;
        }
    }
    // Cubes of 4 byte and 8 byte texels: the face stride depends on the texel size.
    {
        struct CubeCase
        {
            const char *label, *probe;
            uint8_t code;
            uint32_t dim;
            float x, y;
        };
        const CubeCase cases[3] = {{"cube 16x16", "cube", 12, 16, CellX(5), y2},
                                   {"cube F16 16x16", "cubeF16", 23, 16, 520.0f, RowY(4) + 8},
                                   {"cube F16 8x8", "cubeF16s8", 23, 8, 620.0f, RowY(4) + 8}};
        static const float dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const char* const faceName[6] = {"red", "green", "blue", "yellow", "cyan", "magenta"};
        static const char* const dirName[6] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
        const SamplerState cs = PointClamp();
        for (const CubeCase& c : cases)
        {
            uint16_t s = MakeSlot(c.label, c.code, c.dim, c.dim, 1, true, TextureLayout::Auto, {Kind::Face, 0, false});
            for (int f = 0; f < 6; ++f)
            {
                Quad* q = AddQuad(c.x + 30.0f * (float)(f % 3), c.y + 30.0f * (float)(f / 3), 28, 28, s, cs);
                if (!q)
                {
                    g_fail++;
                    break;
                }
                q->cube = true;
                memcpy(q->dir, dirs[f], sizeof(q->dir));
                char lab[32];
                snprintf(lab, sizeof(lab), "%s.%s", c.probe, dirName[f]);
                Probe("PROBE", lab, q->x + 14, q->y + 14, faceName[f]);
            }
        }
    }

    // Cube layout probe: raw memory filled with grey = (offset / granule) * 2, so the grey a face shows tells where
    // the hardware (Vita3K) reads that face from. INFO only.
    {
        static const unsigned dim[6] = {4, 8, 16, 32, 64, 32}, lv[6] = {1, 1, 1, 1, 1, 6};
        static const float dirs[6][3] = {{1, 0, 0}, {-1, 0, 0}, {0, 1, 0}, {0, -1, 0}, {0, 0, 1}, {0, 0, -1}};
        static const char* const dirName[6] = {"+X", "-X", "+Y", "-Y", "+Z", "-Z"};
        for (int e = 0; e < 6; ++e)
        {
            uint16_t s = MakeSlot("cube layout probe", 12, dim[e], dim[e], lv[e], true, TextureLayout::Auto, {Kind::Face, 0, false});
            const SceGxmTexture* t = TextureSlotGet(s);
            if (!t)
            {
                g_fail++;
                continue;
            }
            uint32_t full = 0; // same face stride rule as CreateTextureSlot (4 byte texels)
            for (unsigned l = 0; (dim[e] >> l) >= 1; ++l)
                full += (dim[e] >> l) * (dim[e] >> l) * 4;
            const uint32_t stride = full > 512 ? (full + 2047) & ~2047u : (full + 3) & ~3u;
            uint32_t bytes = (6 * stride + 4095) & ~4095u;
            uint32_t gran = 64;
            while (bytes / gran > 120)
                gran *= 2;
            uint8_t* m = (uint8_t*)sceGxmTextureGetData(t);
            for (uint32_t o = 0; o < bytes; ++o)
                m[o] = (uint8_t)((o / gran) * 2);
            for (int f = 0; f < 6; ++f)
            {
                Quad* q = AddQuad(590.0f + 52.0f * (float)e + 16.0f * (float)(f % 3), y2 + 16.0f * (float)(f / 3), 14, 14, s, PointClamp());
                if (!q)
                    break;
                q->cube = true;
                memcpy(q->dir, dirs[f], sizeof(q->dir));
                char lab[64];
                snprintf(lab, sizeof(lab), "cubeprobe.s%ux%u.g%u.%s", dim[e], lv[e], gran, dirName[f]);
                Probe("INFO", lab, q->x + 7, q->y + 7, "?");
            }
        }
    }

    // Row 3: address modes (u: 128 px wide, uv 0..2), v modes, filters.
    const float y3 = RowY(3) + 8;
    uint16_t addrSlot = MakeSlot("addr/filter 16x16", 12, 16, 16, 1, false, TextureLayout::Auto, {Kind::Quad, 0, false});
    struct AddrCase
    {
        const char* name;
        uint32_t mode;
        const char* exp[4];
    };
    const AddrCase ac[4] = {{"clamp", kAddrClamp, {"red", "green", "green", "green"}},
                            {"repeat", kAddrRepeat, {"red", "green", "red", "green"}},
                            {"mirror", kAddrMirror, {"red", "green", "green", "!red"}},
                            {"border", kAddrClampFullBorder, {"red", "green", "?", "?"}}};
    for (int i = 0; i < 4; ++i)
    {
        SamplerState a = pt;
        a.addrU = ac[i].mode;
        Quad* q = AddQuad(16.0f + 140.0f * (float)i, y3, 128, 32, addrSlot, a);
        if (!q)
        {
            g_fail++;
            continue;
        }
        q->u1 = 2.0f;
        q->v1 = 0.5f;
        for (int k = 0; k < 4; ++k)
        {
            char lab[48];
            snprintf(lab, sizeof(lab), "addrU.%s.x%d", ac[i].name, 16 + 32 * k);
            // "?" = nothing expected; "!name" = what the mode means, but Vita3K draws it as clamp (INFO only)
            const char* e = ac[i].exp[k];
            Probe(e[0] == '?' || e[0] == '!' ? "INFO" : "PROBE", lab, q->x + 16 + 32 * (float)k, q->y + 16, e);
        }
    }
    struct VCase
    {
        const char* name;
        uint32_t mode;
        const char* exp[4];
    };
    const VCase vc[3] = {{"clamp", kAddrClamp, {"red", "blue", "blue", "blue"}},
                         {"repeat", kAddrRepeat, {"red", "blue", "red", "blue"}},
                         {"mirror", kAddrMirror, {"red", "blue", "blue", "!red"}}};
    for (int i = 0; i < 3; ++i)
    {
        SamplerState a = pt;
        a.addrU = kAddrClamp;
        a.addrV = vc[i].mode;
        Quad* q = AddQuad(580.0f + 32.0f * (float)i, RowY(3) + 2, 24, 96, addrSlot, a);
        if (!q)
        {
            g_fail++;
            continue;
        }
        q->u1 = 0.5f;
        q->v1 = 2.0f;
        for (int k = 0; k < 4; ++k)
        {
            char lab[48];
            snprintf(lab, sizeof(lab), "addrV.%s.y%d", vc[i].name, 12 + 24 * k);
            const char* e = vc[i].exp[k];
            Probe(e[0] == '!' ? "INFO" : "PROBE", lab, q->x + 6, q->y + 12 + 24 * (float)k, e);
        }
    }
    for (int i = 0; i < 2; ++i)
    {
        SamplerState f = PointClamp();
        if (i)
            f.minFilter = f.magFilter = kFilterLinear;
        Quad* q = AddQuad(700.0f + 76.0f * (float)i, y3, 64, 64, addrSlot, f);
        if (!q)
        {
            g_fail++;
            continue;
        }
        Probe("PROBE", i ? "filterLinear.x31" : "filterPoint.x31", q->x + 31, q->y + 16, i ? "mix:red:green" : "red");
        Probe("PROBE", i ? "filterLinear.x32" : "filterPoint.x32", q->x + 32, q->y + 16, i ? "mix:red:green" : "green");
    }

    // Row 4: LOD bias sweep of the 32x32 mip chain drawn 1:1 (level 0 = red at the neutral value).
    static const int biases[] = {0, 8, 16, 24, 31, 32, 33, 40, 48, 56, 63};
    for (unsigned i = 0; i < sizeof(biases) / sizeof(biases[0]); ++i)
    {
        SamplerState b = mipSs;
        b.lodBiasRaw = biases[i];
        Quad* q = AddQuad(16.0f + 44.0f * (float)i, RowY(4) + 8, 32, 32, mipSlot, b);
        if (!q)
            continue;
        char lab[32];
        snprintf(lab, sizeof(lab), "lodBiasRaw%d", biases[i]);
        Probe("INFO", lab, q->x + 16, q->y + 16, "?");
    }
}

// ---- drawing ---------------------------------------------------------------------------------------------------
const char* kVs =
    "void main(float2 aPosition, float3 aTex, float3 out vTex : TEXCOORD0, float4 out vPosition : POSITION)\n"
    "{\n"
    "  vPosition = float4(aPosition, 0.5f, 1.0f);\n"
    "  vTex = aTex;\n"
    "}\n";
const char* kFs2D =
    "float4 main(float3 vTex : TEXCOORD0, uniform sampler2D uTex, uniform float4 uColor, uniform float uMode)\n"
    "{\n"
    "  float4 t = tex2D(uTex, vTex.xy);\n"
    "  float4 r = float4(t.rgb, 1.0f);\n"
    "  if (uMode > 1.5f) r = uColor;\n"
    "  else if (uMode > 0.5f) r = float4(t.a, t.a, t.a, 1.0f);\n"
    "  return r;\n"
    "}\n";
const char* kFsCube =
    "float4 main(float3 vTex : TEXCOORD0, uniform samplerCUBE uTex, uniform float4 uColor, uniform float uMode)\n"
    "{\n"
    "  float4 t = texCUBE(uTex, vTex);\n"
    "  float4 r = float4(t.rgb, 1.0f);\n"
    "  if (uMode > 0.5f) r = float4(t.a, t.a, t.a, 1.0f);\n"
    "  return r;\n"
    "}\n";

struct FragVariant
{
    SceGxmShaderPatcherId id = nullptr;
    SceGxmFragmentProgram* fp = nullptr;
    const SceGxmProgram* prog = nullptr;
    const SceGxmProgramParameter *pColor = nullptr, *pMode = nullptr;
    uint32_t unit = 0;
};

bool BuildFrag(SceGxmShaderPatcher* patcher, const char* name, const char* src, const SceGxmProgram* vs, FragVariant& v)
{
    v.prog = CompileOrLoad(name, src, SCE_SHACCCG_PROFILE_FP);
    if (!v.prog || sceGxmShaderPatcherRegisterProgram(patcher, v.prog, &v.id) < 0)
        return false;
    v.pColor = sceGxmProgramFindParameterByName(v.prog, "uColor");
    v.pMode = sceGxmProgramFindParameterByName(v.prog, "uMode");
    const SceGxmProgramParameter* pTex = sceGxmProgramFindParameterByName(v.prog, "uTex");
    if (!pTex)
    {
        FUELGX_LOG("FAIL selftest: uTex not found in %s\n", name);
        return false;
    }
    v.unit = sceGxmProgramParameterGetResourceIndex(pTex);
    SceGxmBlendInfo bi = MakeBlendInfo(kMaskAll);
    int r = sceGxmShaderPatcherCreateFragmentProgram(patcher, v.id, SCE_GXM_OUTPUT_REGISTER_FORMAT_UCHAR4,
                                                     SCE_GXM_MULTISAMPLE_NONE, &bi, vs, &v.fp);
    if (r < 0)
        FUELGX_LOG("FAIL selftest: CreateFragmentProgram(%s) -> 0x%08X\n", name, (unsigned)r);
    return r >= 0;
}

} // namespace

extern "C" int fuelgx_texture_selftest_run(unsigned frames, void (*onFirstFrame)(void))
{
    FUELGX_LOG("SELFTEST begin\n");
    FuelgxDevice dev;
    SceGxmShaderPatcher* patcher = nullptr;
    if (fuelgx_device_init(&dev, 0) < 0)
        return -1;
    if (fuelgx_patcher_create(&patcher) < 0)
        return -2;
    if (fuelgx_cg_init() < 0)
        return -3;

    const SceGxmProgram* vs = CompileOrLoad("selftest_vs.cg", kVs, SCE_SHACCCG_PROFILE_VP);
    SceGxmShaderPatcherId vid = nullptr;
    SceGxmVertexProgram* vp = nullptr;
    FragVariant f2d, fcube;
    if (!vs || sceGxmShaderPatcherRegisterProgram(patcher, vs, &vid) < 0)
        return -4;
    const SceGxmProgramParameter* aPos = sceGxmProgramFindParameterByName(vs, "aPosition");
    const SceGxmProgramParameter* aTex = sceGxmProgramFindParameterByName(vs, "aTex");
    if (!aPos || !aTex)
        return -5;
    SceGxmVertexAttribute at[2];
    memset(at, 0, sizeof(at));
    at[0].offset = 0;
    at[0].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[0].componentCount = 2;
    at[0].regIndex = sceGxmProgramParameterGetResourceIndex(aPos);
    at[1].offset = 8;
    at[1].format = SCE_GXM_ATTRIBUTE_FORMAT_F32;
    at[1].componentCount = 3;
    at[1].regIndex = sceGxmProgramParameterGetResourceIndex(aTex);
    SceGxmVertexStream vstream;
    vstream.stride = 20;
    vstream.indexSource = SCE_GXM_INDEX_SOURCE_INDEX_16BIT;
    if (sceGxmShaderPatcherCreateVertexProgram(patcher, vid, at, 2, &vstream, 1, &vp) < 0)
        return -6;
    if (!BuildFrag(patcher, "selftest_fs2d.cg", kFs2D, vs, f2d) || !BuildFrag(patcher, "selftest_fscube.cg", kFsCube, vs, fcube))
        return -7;
    FUELGX_LOG("SELFTEST programs ok\n");

    // Textures and quads.
    g_dummySlot = MakeSlot("dummy 8x8", 12, 8, 8, 1, false, TextureLayout::Auto, {Kind::Quad, 0, false});
    if (g_dummySlot == kNoTextureSlot)
        return -8;
    BuildScene();

    // Slot release / reuse: create, release through the renderer virtual, create again.
    {
        GxmRenderer r;
        uint16_t a = MakeSlot("release test a", 8, 16, 16, 1, false, TextureLayout::Auto, {Kind::Quad, 0, false});
        r.ReleaseTextureSlot(a);
        FUELGX_LOG("SELFTEST release: slot %u released, valid now: %d (expect 0)\n", (unsigned)a, (int)IsTextureSlotValid(a));
        if (IsTextureSlotValid(a))
            g_fail++;
        r.ReleaseTextureSlot(a);          // double release: ignored
        r.ReleaseTextureSlot(kNoTextureSlot); // none: ignored
    }

    // Vertex data: 4 vertices of 5 floats per quad, static.
    GpuBlock vmem, imem;
    if (!GpuBlockAlloc(vmem, FUELGX_MEM_LPDDR, (g_quadCount + 1) * 80, 16, SCE_GXM_MEMORY_ATTRIB_READ) ||
        !GpuBlockAlloc(imem, FUELGX_MEM_LPDDR, 4096, 16, SCE_GXM_MEMORY_ATTRIB_READ))
        return -9;
    uint16_t* idx = (uint16_t*)imem.base;
    for (uint16_t i = 0; i < 4; ++i)
        idx[i] = i;
    float* vtx = (float*)vmem.base;
    for (uint32_t i = 0; i < g_quadCount; ++i)
    {
        const Quad& q = g_quads[i];
        const float nx0 = q.x / FUELGX_SCREEN_W * 2.0f - 1.0f, nx1 = (q.x + q.w) / FUELGX_SCREEN_W * 2.0f - 1.0f;
        const float ny0 = 1.0f - q.y / FUELGX_SCREEN_H * 2.0f, ny1 = 1.0f - (q.y + q.h) / FUELGX_SCREEN_H * 2.0f;
        // strip: bottom-left, bottom-right, top-left, top-right (screen y grows downwards, v grows downwards)
        const float vx[4][2] = {{nx0, ny1}, {nx1, ny1}, {nx0, ny0}, {nx1, ny0}};
        const float vt[4][2] = {{q.u0, q.v1}, {q.u1, q.v1}, {q.u0, q.v0}, {q.u1, q.v0}};
        for (int k = 0; k < 4; ++k)
        {
            float* o = vtx + (i * 4 + k) * 5;
            o[0] = vx[k][0];
            o[1] = vx[k][1];
            o[2] = q.cube ? q.dir[0] : vt[k][0];
            o[3] = q.cube ? q.dir[1] : vt[k][1];
            o[4] = q.cube ? q.dir[2] : 0.0f;
        }
    }
    {
        // Vertex block g_quadCount: the full-screen background quad.
        static const float full[20] = {-1, -1, 0, 1, 0, 1, -1, 1, 1, 0, -1, 1, 0, 0, 0, 1, 1, 1, 0, 0};
        memcpy(vtx + g_quadCount * 20, full, sizeof(full));
    }
    FUELGX_LOG("SELFTEST scene: %u quads, %d texture failure(s)\n", g_quadCount, g_fail);

    int drawErr = 0;
    SceGxmContext* ctx = dev.ctx;
    for (unsigned frame = 0; frame < frames; ++frame)
    {
        if (fuelgx_device_begin_scene(&dev) < 0)
        {
            drawErr++;
            break;
        }
        sceGxmSetRegionClip(ctx, SCE_GXM_REGION_CLIP_OUTSIDE, 0, 0, FUELGX_SCREEN_W - 1, FUELGX_SCREEN_H - 1);
        ApplyClearState(ctx, false, false, 0);
        sceGxmSetVertexProgram(ctx, vp);
        // Background: full-screen flat grey.
        for (int pass = -1; pass < (int)g_quadCount; ++pass)
        {
            Quad bg;
            const Quad* q;
            if (pass < 0)
            {
                bg = Quad();
                bg.slot = g_dummySlot;
                bg.mode = 2;
                bg.color[0] = bg.color[1] = bg.color[2] = 0.25f;
                bg.color[3] = 1;
                q = &bg;
            }
            else
                q = &g_quads[pass];
            const FragVariant& fv = q->cube ? fcube : f2d;
            sceGxmSetFragmentProgram(ctx, fv.fp);
            if (!BindFragmentTexture(ctx, fv.unit, q->slot, q->ss))
            {
                drawErr++;
                continue;
            }
            void* ub = nullptr;
            int r = sceGxmReserveFragmentDefaultUniformBuffer(ctx, &ub);
            if (r >= 0 && fv.pColor)
                r = sceGxmSetUniformDataF(ub, fv.pColor, 0, 4, q->color);
            if (r >= 0 && fv.pMode)
                r = sceGxmSetUniformDataF(ub, fv.pMode, 0, 1, &q->mode);
            if (r < 0)
            {
                drawErr++;
                continue;
            }
            if (pass < 0)
            {
                sceGxmSetVertexStream(ctx, 0, vtx + g_quadCount * 20);
            }
            else
                sceGxmSetVertexStream(ctx, 0, vtx + pass * 20);
            r = sceGxmDraw(ctx, SCE_GXM_PRIMITIVE_TRIANGLE_STRIP, SCE_GXM_INDEX_FORMAT_U16, idx, 4);
            if (r < 0)
                drawErr++;
        }
        fuelgx_device_end_scene(&dev);
        fuelgx_device_swap(&dev);
        if (frame == 5 && onFirstFrame)
            onFirstFrame();
    }
    FUELGX_LOG("SELFTEST drawn %u frames, %d draw error(s)\n", frames, drawErr);

    // Tear down: GPU idle first, then every slot goes through the same release path.
    sceGxmFinish(ctx);
    sceGxmDisplayQueueFinish();
    {
        GxmRenderer r;
        for (uint32_t s = 0; s < 4096; ++s)
            r.ReleaseTextureSlot(s);
    }
    FlushReleasedTextures();
    GpuBlockFree(vmem);
    GpuBlockFree(imem);
    sceGxmShaderPatcherReleaseFragmentProgram(patcher, f2d.fp);
    sceGxmShaderPatcherReleaseFragmentProgram(patcher, fcube.fp);
    sceGxmShaderPatcherReleaseVertexProgram(patcher, vp);
    sceGxmShaderPatcherUnregisterProgram(patcher, f2d.id);
    sceGxmShaderPatcherUnregisterProgram(patcher, fcube.id);
    sceGxmShaderPatcherUnregisterProgram(patcher, vid);
    fuelgx_patcher_destroy(patcher);
    fuelgx_cg_release();
    fuelgx_device_term(&dev);
    FUELGX_LOG("SELFTEST end: %d texture failure(s), %d draw error(s)\n", g_fail, drawErr);
    return (g_fail || drawErr) ? -10 : 0;
}

#endif // FUELGX_SELFTEST
