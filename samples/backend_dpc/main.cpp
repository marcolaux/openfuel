/*
 * backend_dpc: loads real retail FUEL .DPC BigFile archives from ux0:data/fuel/DATAS/ through fuelgx::dpc,
 * binds the DPC handle table to SetEngineHandleResolver, uploads real retail Bitmap_Z textures lazily via
 * SlotForBitmap (WITHOUT calling gxm::Draw2DSetTexture or CreateTextureSlot directly), and renders a structured
 * 960x544 verification scene:
 *   - Top panels: real retail MaterialObj_Z -> MaterialAnim_Z -> Material_Z -> Bitmap_Z 2D quads from LMENU.DPC,
 *     LWYOMING.DPC (when staged), and a 256x256 alpha-blended font atlas preview quad from FONTES.DPC, drawn via
 *     SetMaterial + DrawQuadRect (including SetMaterial(nullptr) -> SetDefaultMaterial).
 *   - Bottom panels: real retail Fonts_Z text strings from FONTES.DPC drawn via SetFont + DrawString:
 *       Row 1: "FUEL VITA3K DPC" (plain white)
 *       Row 2: "0123456789" (multi-page Fonts_Z atlas switching across page 0 and page 1)
 *       Row 3: "^900RED ^090GRN ^099CYN ^990YEL" (^rgb inline colour codes)
 *       Row 4: "\xB5FUEL ^900DPC" (1-px black \xB5 outline + ^900 red in both UI and 53px headline Fonts_Z)
 *
 * Emits runtime-computed "DPC PROBE <x> <y> <want> <label>" lines verified by tools/check_backend_dpc.py.
 * Zero retail game bytes, strings, or extracted assets are embedded in this source file.
 */
#include <math.h>
#include <stdint.h>
#include <string.h>

#include <psp2/io/stat.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/dpc_loader.h"
#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = 128u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_dpc] " __VA_ARGS__)

using namespace fuelgx;

namespace
{

constexpr const char* kPathLmenu = "ux0:data/fuel/DATAS/LMENU.DPC";
constexpr const char* kPathFontes = "ux0:data/fuel/DATAS/FONTES.DPC";
constexpr const char* kPathLwyoming = "ux0:data/fuel/DATAS/LWYOMING.DPC";
constexpr const char* kPathRtcsys = "ux0:data/fuel/DATAS/RTCSYS.DPC";

dpc::ResourceRegistry g_registry;
const dpc::Archive* g_arcLmenu = nullptr;
const dpc::Archive* g_arcFontes = nullptr;
const dpc::Archive* g_arcLwyoming = nullptr;
const dpc::Archive* g_arcRtcsys = nullptr;

const dpc::LoadedMaterial* g_matLmenu = nullptr;
dpc::LoadedBitmap* g_bmLmenu = nullptr;
const dpc::LoadedMaterial* g_matAux = nullptr;
dpc::LoadedBitmap* g_bmAux = nullptr;
const dpc::LoadedMaterial* g_matSplash = nullptr;
dpc::LoadedBitmap* g_bmSplash = nullptr;
const dpc::LoadedFont* g_fontSmall = nullptr;
const dpc::LoadedFont* g_fontLarge = nullptr;

struct Probe
{
    int x = 0;
    int y = 0;
    const char* want = nullptr;
    char label[64] = {};
};

constexpr uint32_t kMaxProbes = 64;
Probe g_probes[kMaxProbes];
uint32_t g_probeCount = 0;

void AddProbe(int x, int y, const char* want, const char* label)
{
    if (g_probeCount >= kMaxProbes)
        return;
    Probe& p = g_probes[g_probeCount++];
    p.x = x;
    p.y = y;
    p.want = want;
    strncpy(p.label, label, sizeof(p.label) - 1);
    p.label[sizeof(p.label) - 1] = '\0';
}

bool VitaFileExists(const char* path)
{
    SceIoStat st = {};
    return sceIoGetstat(path, &st) >= 0;
}

// ---- Standard CPU mip-0 texel decoder for runtime probe coordinate calculation --------------------------------------
struct Rgba8
{
    uint8_t r, g, b, a;
};

void DecodeRgb565(uint16_t c, uint8_t* r, uint8_t* g, uint8_t* b)
{
    const uint32_t r5 = (c >> 11) & 0x1Fu;
    const uint32_t g6 = (c >> 5) & 0x3Fu;
    const uint32_t b5 = c & 0x1Fu;
    *r = static_cast<uint8_t>((r5 * 255u + 15u) / 31u);
    *g = static_cast<uint8_t>((g6 * 255u + 31u) / 63u);
    *b = static_cast<uint8_t>((b5 * 255u + 15u) / 31u);
}

bool SampleMip0Texel(const dpc::LoadedBitmap& bm, int32_t tx, int32_t ty, Rgba8* out)
{
    const int32_t w = bm.width();
    const int32_t h = bm.height();
    if (!bm.pixels || w <= 0 || h <= 0 || !out)
        return false;
    if (tx < 0)
        tx = 0;
    else if (tx >= w)
        tx = w - 1;
    if (ty < 0)
        ty = 0;
    else if (ty >= h)
        ty = h - 1;

    const uint8_t fmt = bm.formatCode();
    const uint8_t* px = bm.pixels;
    const uint32_t uw = static_cast<uint32_t>(w);
    const uint32_t ux = static_cast<uint32_t>(tx);
    const uint32_t uy = static_cast<uint32_t>(ty);

    if (fmt == 7u) // A1R5G5B5
    {
        const uint32_t off = (uy * uw + ux) * 2u;
        if (off + 2u > bm.pixelSize)
            return false;
        uint16_t v = 0;
        memcpy(&v, px + off, 2);
        out->a = (v & 0x8000u) ? 255u : 0u;
        out->r = static_cast<uint8_t>((((v >> 10) & 0x1Fu) * 255u) / 31u);
        out->g = static_cast<uint8_t>((((v >> 5) & 0x1Fu) * 255u) / 31u);
        out->b = static_cast<uint8_t>(((v & 0x1Fu) * 255u) / 31u);
        return true;
    }
    if (fmt == 8u) // R5G6B5
    {
        const uint32_t off = (uy * uw + ux) * 2u;
        if (off + 2u > bm.pixelSize)
            return false;
        uint16_t v = 0;
        memcpy(&v, px + off, 2);
        DecodeRgb565(v, &out->r, &out->g, &out->b);
        out->a = 255u;
        return true;
    }
    if (fmt == 10u) // A4R4G4B4
    {
        const uint32_t off = (uy * uw + ux) * 2u;
        if (off + 2u > bm.pixelSize)
            return false;
        uint16_t v = 0;
        memcpy(&v, px + off, 2);
        out->a = static_cast<uint8_t>(((v >> 12) & 0xFu) * 17u);
        out->r = static_cast<uint8_t>(((v >> 8) & 0xFu) * 17u);
        out->g = static_cast<uint8_t>(((v >> 4) & 0xFu) * 17u);
        out->b = static_cast<uint8_t>((v & 0xFu) * 17u);
        return true;
    }
    if (fmt == 12u) // A8R8G8B8 (B, G, R, A in memory)
    {
        const uint32_t off = (uy * uw + ux) * 4u;
        if (off + 4u > bm.pixelSize)
            return false;
        out->b = px[off + 0];
        out->g = px[off + 1];
        out->r = px[off + 2];
        out->a = px[off + 3];
        return true;
    }
    if (fmt == 13u) // X8R8G8B8 (3-byte B, G, R source)
    {
        const uint32_t off = (uy * uw + ux) * 3u;
        if (off + 3u > bm.pixelSize)
            return false;
        out->b = px[off + 0];
        out->g = px[off + 1];
        out->r = px[off + 2];
        out->a = 255u;
        return true;
    }
    if (fmt == 26u) // L8
    {
        const uint32_t off = uy * uw + ux;
        if (off + 1u > bm.pixelSize)
            return false;
        out->r = out->g = out->b = px[off];
        out->a = 255u;
        return true;
    }
    if (fmt == 14u || fmt == 15u || fmt == 16u || fmt == 17u) // DXT1 / DXT3 / DXT5
    {
        const uint32_t bw = (uw + 3u) / 4u;
        const uint32_t bx = ux / 4u;
        const uint32_t by = uy / 4u;
        const uint32_t idx = (uy & 3u) * 4u + (ux & 3u);
        const uint32_t bsz = (fmt == 14u) ? 8u : 16u;
        const uint32_t boff = (by * bw + bx) * bsz;
        if (boff + bsz > bm.pixelSize)
            return false;
        const uint32_t coff = (fmt == 14u) ? boff : (boff + 8u);
        uint16_t c0 = 0, c1 = 0;
        uint32_t cbits = 0;
        memcpy(&c0, px + coff, 2);
        memcpy(&c1, px + coff + 2u, 2);
        memcpy(&cbits, px + coff + 4u, 4);

        uint8_t r0, g0, b0, r1, g1, b1;
        DecodeRgb565(c0, &r0, &g0, &b0);
        DecodeRgb565(c1, &r1, &g1, &b1);
        Rgba8 pal[4];
        pal[0] = {r0, g0, b0, 255u};
        pal[1] = {r1, g1, b1, 255u};
        if (fmt != 14u || c0 > c1)
        {
            pal[2] = {static_cast<uint8_t>((2u * r0 + r1 + 1u) / 3u), static_cast<uint8_t>((2u * g0 + g1 + 1u) / 3u),
                      static_cast<uint8_t>((2u * b0 + b1 + 1u) / 3u), 255u};
            pal[3] = {static_cast<uint8_t>((r0 + 2u * r1 + 1u) / 3u), static_cast<uint8_t>((g0 + 2u * g1 + 1u) / 3u),
                      static_cast<uint8_t>((b0 + 2u * b1 + 1u) / 3u), 255u};
        }
        else
        {
            pal[2] = {static_cast<uint8_t>((r0 + r1) / 2u), static_cast<uint8_t>((g0 + g1) / 2u),
                      static_cast<uint8_t>((b0 + b1) / 2u), 255u};
            pal[3] = {0u, 0u, 0u, 0u};
        }
        *out = pal[(cbits >> (2u * idx)) & 3u];
        if (fmt == 15u) // DXT3 explicit 4-bit alpha
        {
            uint64_t abits = 0;
            memcpy(&abits, px + boff, 8);
            out->a = static_cast<uint8_t>(((abits >> (4u * idx)) & 0xFu) * 17u);
        }
        else if (fmt == 16u || fmt == 17u) // DXT5 interpolated alpha
        {
            const uint32_t a0 = px[boff + 0];
            const uint32_t a1 = px[boff + 1];
            uint64_t abits = 0;
            for (uint32_t i = 0; i < 6u; ++i)
                abits |= static_cast<uint64_t>(px[boff + 2u + i]) << (8u * i);
            const uint32_t ai = static_cast<uint32_t>((abits >> (3u * idx)) & 7u);
            if (ai == 0u)
                out->a = static_cast<uint8_t>(a0);
            else if (ai == 1u)
                out->a = static_cast<uint8_t>(a1);
            else if (a0 > a1)
                out->a = static_cast<uint8_t>(((8u - ai) * a0 + (ai - 1u) * a1 + 3u) / 7u);
            else if (ai == 6u)
                out->a = 0u;
            else if (ai == 7u)
                out->a = 255u;
            else
                out->a = static_cast<uint8_t>(((6u - ai) * a0 + (ai - 1u) * a1 + 2u) / 5u);
        }
        return true;
    }
    return false;
}

void SampleMip0Bilinear(const dpc::LoadedBitmap& bm, float fx, float fy, float outRgba[4])
{
    const float x = fx - 0.5f;
    const float y = fy - 0.5f;
    const int32_t ix = static_cast<int32_t>(floorf(x));
    const int32_t iy = static_cast<int32_t>(floorf(y));
    const float tx = x - static_cast<float>(ix);
    const float ty = y - static_cast<float>(iy);

    Rgba8 c00 = {}, c10 = {}, c01 = {}, c11 = {};
    SampleMip0Texel(bm, ix, iy, &c00);
    SampleMip0Texel(bm, ix + 1, iy, &c10);
    SampleMip0Texel(bm, ix, iy + 1, &c01);
    SampleMip0Texel(bm, ix + 1, iy + 1, &c11);

    const float w00 = (1.0f - tx) * (1.0f - ty) / 255.0f;
    const float w10 = tx * (1.0f - ty) / 255.0f;
    const float w01 = (1.0f - tx) * ty / 255.0f;
    const float w11 = tx * ty / 255.0f;
    outRgba[0] = w00 * c00.r + w10 * c10.r + w01 * c01.r + w11 * c11.r;
    outRgba[1] = w00 * c00.g + w10 * c10.g + w01 * c01.g + w11 * c11.g;
    outRgba[2] = w00 * c00.b + w10 * c10.b + w01 * c01.b + w11 * c11.b;
    outRgba[3] = w00 * c00.a + w10 * c10.a + w01 * c01.a + w11 * c11.a;
}

enum class PatchKind : uint8_t
{
    White,
    Black,
    Transparent,
};

bool FindUniformQuadPatch(const dpc::LoadedBitmap& bm, float x0, float y0, float x1, float y1, PatchKind kind,
                          int* outSx, int* outSy)
{
    const int32_t w = bm.width();
    const int32_t h = bm.height();
    const float qw = x1 - x0;
    const float qh = y1 - y0;
    if (w <= 4 || h <= 4 || qw <= 12.0f || qh <= 12.0f)
        return false;

    for (int sy = static_cast<int>(y0) + 6; sy < static_cast<int>(y1) - 6; ++sy)
    {
        const float v = (static_cast<float>(sy) + 0.5f - y0) / qh;
        const int32_t ty = static_cast<int32_t>(v * static_cast<float>(h));
        if (ty < 2 || ty + 2 >= h)
            continue;
        for (int sx = static_cast<int>(x0) + 6; sx < static_cast<int>(x1) - 6; ++sx)
        {
            const float u = (static_cast<float>(sx) + 0.5f - x0) / qw;
            const int32_t tx = static_cast<int32_t>(u * static_cast<float>(w));
            if (tx < 2 || tx + 2 >= w)
                continue;
            bool ok = true;
            for (int32_t dy = -2; dy <= 2 && ok; ++dy)
            {
                for (int32_t dx = -2; dx <= 2; ++dx)
                {
                    Rgba8 c = {};
                    if (!SampleMip0Texel(bm, tx + dx, ty + dy, &c))
                    {
                        ok = false;
                        break;
                    }
                    if (kind == PatchKind::White && !(c.r >= 225u && c.g >= 225u && c.b >= 225u && c.a >= 245u))
                    {
                        ok = false;
                        break;
                    }
                    if (kind == PatchKind::Black && !(c.r <= 8u && c.g <= 8u && c.b <= 8u && c.a >= 245u))
                    {
                        ok = false;
                        break;
                    }
                    if (kind == PatchKind::Transparent && c.a != 0u)
                    {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok)
            {
                *outSx = sx;
                *outSy = sy;
                return true;
            }
        }
    }
    return false;
}

bool FindGlyphInkOrHolePixel(const dpc::LoadedFont& font, uint8_t ch, int baseX, int baseY, bool wantTransparent,
                             int* outSx, int* outSy)
{
    const dpc::LoadedFont::RawGlyph* rg = font.FindRawGlyph(ch);
    if (!rg || rg->materialIndex >= font.pageCount)
        return false;
    const dpc::LoadedBitmap* bm = font.pages[rg->materialIndex].bitmap;
    if (!bm)
        return false;
    const int gw = static_cast<int>(rg->x1 - rg->x0);
    const int gh = static_cast<int>(rg->y1 - rg->y0);
    const int gx0 = static_cast<int>(rg->x0);
    const int gy0 = static_cast<int>(rg->y0);
    if (gw < 5 || gh < 5)
        return false;

    for (int dy = 2; dy <= gh - 3; ++dy)
    {
        for (int dx = 2; dx <= gw - 3; ++dx)
        {
            // DrawString UV bias is +0.25f and pixel centre is +0.5f -> (gx0 + dx + 0.75f, gy0 + dy + 0.75f),
            // which bilinearly blends the 2x2 texels (gx0 + dx + {0,1}, gy0 + dy + {0,1}).
            bool ok = true;
            for (int oy = 0; oy <= 1 && ok; ++oy)
            {
                for (int ox = 0; ox <= 1; ++ox)
                {
                    Rgba8 c = {};
                    if (!SampleMip0Texel(*bm, gx0 + dx + ox, gy0 + dy + oy, &c))
                    {
                        ok = false;
                        break;
                    }
                    if (wantTransparent)
                    {
                        if (c.a != 0u)
                        {
                            ok = false;
                            break;
                        }
                    }
                    else if (!(c.r >= 230u && c.g >= 230u && c.b >= 230u && c.a >= 245u))
                    {
                        ok = false;
                        break;
                    }
                }
            }
            if (ok)
            {
                *outSx = baseX + dx;
                *outSy = baseY + dy;
                return true;
            }
        }
    }
    return false;
}

bool FindOutlinedGlyphBlackPixel(const dpc::LoadedFont& font, uint8_t ch, int baseX, int baseY, bool isFirstChar,
                                 int* outSx, int* outSy)
{
    const dpc::LoadedFont::RawGlyph* rg = font.FindRawGlyph(ch);
    if (!rg || rg->materialIndex >= font.pageCount)
        return false;
    const dpc::LoadedBitmap* bm = font.pages[rg->materialIndex].bitmap;
    if (!bm)
        return false;
    const int gw = static_cast<int>(rg->x1 - rg->x0);
    const int gh = static_cast<int>(rg->y1 - rg->y0);

    float bestMaxRgb = 999.0f;
    int bestDx = 0, bestDy = 0;
    const int minDx = isFirstChar ? -1 : 1; // avoid 1-px overlap with left neighbour's +1 outline
    const int maxDx = gw - 2;               // avoid 1-px overlap with right neighbour's -1 outline
    for (int dy = -1; dy <= gh; ++dy)
    {
        for (int dx = minDx; dx <= maxDx; ++dx)
        {
            float rgb[3] = {0.2f, 0.2f, 0.2f}; // clear background
            const int offs[4][2] = {{0, -1}, {0, 1}, {-1, 0}, {1, 0}};
            for (const auto& o : offs)
            {
                const int lx = dx - o[0];
                const int ly = dy - o[1];
                if (lx >= 0 && lx < gw && ly >= 0 && ly < gh)
                {
                    float s[4] = {};
                    SampleMip0Bilinear(*bm, rg->x0 + static_cast<float>(lx) + 0.75f,
                                       rg->y0 + static_cast<float>(ly) + 0.75f, s);
                    const float keep = 1.0f - s[3];
                    rgb[0] *= keep;
                    rgb[1] *= keep;
                    rgb[2] *= keep;
                }
            }
            if (dx >= 0 && dx < gw && dy >= 0 && dy < gh)
            {
                float s[4] = {};
                SampleMip0Bilinear(*bm, rg->x0 + static_cast<float>(dx) + 0.75f,
                                   rg->y0 + static_cast<float>(dy) + 0.75f, s);
                for (int k = 0; k < 3; ++k)
                {
                    float src = 2.0f * s[k];
                    if (src > 1.0f)
                        src = 1.0f;
                    rgb[k] = src * s[3] + rgb[k] * (1.0f - s[3]);
                }
            }
            float mx = rgb[0] > rgb[1] ? rgb[0] : rgb[1];
            if (rgb[2] > mx)
                mx = rgb[2];
            mx *= 255.0f;
            if (mx < bestMaxRgb)
            {
                bestMaxRgb = mx;
                bestDx = dx;
                bestDy = dy;
            }
        }
    }
    if (bestMaxRgb >= 16.0f)
        return false;
    *outSx = baseX + bestDx;
    *outSy = baseY + bestDy;
    return true;
}

// ---- Multi-page SetFont + DrawString helper -------------------------------------------------------------------------
// Retail Fonts_Z objects can span multiple atlas Material_Z pages (e.g. '1' on page 1 in Font[2], or 5 pages in Font[0]).
// Splits `text` into contiguous page runs, preserving \xB5 outline and ^rgb colour state across runs, and draws every run
// through SetFont + Renderer::DrawString.
void DrawLoadedFontString(Renderer* r, const dpc::LoadedFont& font, Vec2f pos, const char* text, const Vec4f& baseColor,
                          float z, uint8_t flag)
{
    if (!r || !text || font.pageCount == 0)
        return;

    const float cursorY = floorf(pos.y);
    float cursorX = floorf(pos.x);
    float runStartX = cursorX;
    int32_t curPage = -1;
    bool curOutline = false;
    bool runInitOutline = false;
    bool curHasColor = false;
    char curColor[3] = {'9', '9', '9'};
    bool runInitHasColor = false;
    char runInitColor[3] = {'9', '9', '9'};

    char runBuf[256] = {};
    uint32_t runLen = 0;

    auto flushRun = [&]() {
        if (runLen == 0 || curPage < 0)
            return;
        char fullBuf[272] = {};
        uint32_t fp = 0;
        if (runInitOutline)
            fullBuf[fp++] = static_cast<char>(0xB5u);
        if (runInitHasColor)
        {
            fullBuf[fp++] = '^';
            fullBuf[fp++] = runInitColor[0];
            fullBuf[fp++] = runInitColor[1];
            fullBuf[fp++] = runInitColor[2];
        }
        memcpy(fullBuf + fp, runBuf, runLen);
        fullBuf[fp + runLen] = '\0';

        const dpc::LoadedFont::Page& page = font.pages[curPage];
        SetFont(page.material, page.glyphs);
        const Vec2f runPos = {runStartX, cursorY};
        r->DrawString(&runPos, fullBuf, &baseColor, z, 0, flag);
        runLen = 0;
    };

    auto startRun = [&](int32_t pageIdx) {
        curPage = pageIdx;
        runStartX = cursorX;
        runInitOutline = curOutline;
        runInitHasColor = curHasColor;
        memcpy(runInitColor, curColor, 3);
        runLen = 0;
    };

    const uint8_t* p = reinterpret_cast<const uint8_t*>(text);
    while (*p)
    {
        const uint8_t c = *p++;
        if (c == 0xB5u)
        {
            curOutline = !curOutline;
            if (curPage >= 0 && runLen > 0 && runLen + 2u < sizeof(runBuf))
                runBuf[runLen++] = static_cast<char>(c);
            else if (curPage >= 0 && runLen == 0)
                runInitOutline = curOutline;
            continue;
        }
        if (c == '^')
        {
            if (!p[0] || !p[1] || !p[2])
                break;
            curHasColor = true;
            curColor[0] = static_cast<char>(p[0]);
            curColor[1] = static_cast<char>(p[1]);
            curColor[2] = static_cast<char>(p[2]);
            p += 3;
            if (curPage >= 0 && runLen > 0 && runLen + 5u < sizeof(runBuf))
            {
                runBuf[runLen++] = '^';
                runBuf[runLen++] = curColor[0];
                runBuf[runLen++] = curColor[1];
                runBuf[runLen++] = curColor[2];
            }
            else if (curPage >= 0 && runLen == 0)
            {
                runInitHasColor = true;
                memcpy(runInitColor, curColor, 3);
            }
            continue;
        }
        if (c == ' ')
        {
            const int32_t spPage = (curPage >= 0) ? curPage : 0;
            if (curPage < 0)
                startRun(0);
            if (runLen + 2u < sizeof(runBuf))
                runBuf[runLen++] = ' ';
            cursorX += font.pages[spPage].glyphs[static_cast<uint8_t>(' ')].advance;
            continue;
        }

        int32_t wantPage = font.FindPageForChar(c);
        if (wantPage < 0)
            wantPage = 0;
        if (curPage != wantPage)
        {
            flushRun();
            startRun(wantPage);
        }
        if (runLen + 2u < sizeof(runBuf))
            runBuf[runLen++] = static_cast<char>(c);
        cursorX += font.pages[wantPage].glyphs[c].advance;
    }
    flushRun();
}

float GlyphAdvance(const dpc::LoadedFont& font, uint8_t ch)
{
    if (ch == ' ' && font.pageCount > 0)
        return font.pages[0].glyphs[static_cast<uint8_t>(' ')].advance;
    const int32_t p = font.FindPageForChar(ch);
    return (p >= 0) ? font.pages[p].glyphs[ch].advance : 0.0f;
}

// ---- Layout constants (960x544) -------------------------------------------------------------------------------------
constexpr float kQuadAX0 = 24.0f, kQuadAY0 = 20.0f, kQuadAX1 = 144.0f, kQuadAY1 = 140.0f;
constexpr float kQuadBX0 = 160.0f, kQuadBY0 = 20.0f, kQuadBX1 = 280.0f, kQuadBY1 = 140.0f;
constexpr float kQuadCX0 = 24.0f, kQuadCY0 = 156.0f, kQuadCX1 = 88.0f, kQuadCY1 = 220.0f;
constexpr float kQuadDX0 = 304.0f, kQuadDY0 = 20.0f, kQuadDX1 = 664.0f, kQuadDY1 = 200.0f;
constexpr float kQuadEX0 = 688.0f, kQuadEY0 = 20.0f, kQuadEX1 = 944.0f, kQuadEY1 = 276.0f;

constexpr int kRow1X = 24, kRow1Y = 240;
constexpr int kRow2X = 24, kRow2Y = 286;
constexpr int kRow3X = 24, kRow3Y = 332;
constexpr int kRow4X = 24, kRow4Y = 380;
constexpr int kRow5X = 24, kRow5Y = 424;

constexpr const char* kRow1Text = "FUEL VITA3K DPC";
constexpr const char* kRow2Text = "0123456789";
constexpr const char* kRow3Text = "^900RED ^090GRN ^099CYN ^990YEL";
constexpr const char* kRow4Text = "\xB5" "FUEL ^900DPC";

bool LoadAndBindDpcArchives()
{
    const char* why = nullptr;
    if (!g_registry.LoadArchiveFromFile(kPathLmenu, &g_arcLmenu, &why) || !g_arcLmenu)
    {
        LOG("STEP 2 FAIL: could not load %s (%s)\n", kPathLmenu, why ? why : "?");
        return false;
    }
    if (!g_registry.LoadArchiveFromFile(kPathFontes, &g_arcFontes, &why) || !g_arcFontes)
    {
        LOG("STEP 2 FAIL: could not load %s (%s)\n", kPathFontes, why ? why : "?");
        return false;
    }
    if (VitaFileExists(kPathLwyoming))
    {
        if (!g_registry.LoadArchiveFromFile(kPathLwyoming, &g_arcLwyoming, &why) || !g_arcLwyoming)
        {
            LOG("STEP 2 FAIL: %s present but failed to parse (%s)\n", kPathLwyoming, why ? why : "?");
            return false;
        }
    }
    if (VitaFileExists(kPathRtcsys))
    {
        if (!g_registry.LoadArchiveFromFile(kPathRtcsys, &g_arcRtcsys, &why) || !g_arcRtcsys)
        {
            LOG("STEP 2 FAIL: %s present but failed to parse (%s)\n", kPathRtcsys, why ? why : "?");
            return false;
        }
    }

    if (g_arcLmenu->bitmapCount == 0 || g_arcLmenu->materialCount == 0 || g_arcLmenu->materialObjCount == 0 ||
        g_arcFontes->bitmapCount == 0 || g_arcFontes->materialCount == 0 || g_arcFontes->fontCount == 0)
    {
        LOG("STEP 2 FAIL: zero bitmaps/materials/fonts decoded (lmenu bm=%u mat=%u, fontes bm=%u font=%u)\n",
            (unsigned)g_arcLmenu->bitmapCount, (unsigned)g_arcLmenu->materialCount, (unsigned)g_arcFontes->bitmapCount,
            (unsigned)g_arcFontes->fontCount);
        return false;
    }

    for (uint32_t a = 0; a < g_registry.archiveCount(); ++a)
    {
        const dpc::Archive* arc = g_registry.archive(a);
        if (!arc || arc->accountedFileBytes != arc->fileBytes || arc->objectCount == 0)
        {
            LOG("STEP 2 FAIL: archive[%u] byte accounting mismatch\n", (unsigned)a);
            return false;
        }
    }

    LOG("STEP 2 PASS: loaded %u DPC archives (objs=%u bm=%u mat=%u anim=%u matObj=%u fonts=%u)\n",
        (unsigned)g_registry.archiveCount(), (unsigned)g_registry.totalObjects(), (unsigned)g_registry.totalBitmaps(),
        (unsigned)g_registry.totalMaterials(), (unsigned)g_registry.totalMaterialAnims(),
        (unsigned)g_registry.totalMaterialObjs(), (unsigned)g_registry.totalFonts());
    return true;
}

bool VerifyResolverAndSelectSceneAssets()
{
    dpc::BindEngineHandleResolver(&g_registry);

    // Validate every decoded Bitmap_Z across all loaded archives with PlanTexture before first GPU draw.
    for (uint32_t a = 0; a < g_registry.archiveCount(); ++a)
    {
        const dpc::Archive* arc = g_registry.archive(a);
        for (uint32_t i = 0; i < arc->bitmapCount; ++i)
        {
            const dpc::LoadedBitmap* bm = arc->bitmaps[i];
            const char* planWhy = nullptr;
            if (!bm || bm->slot() != -1 || !dpc::ValidateBitmapTexturePlan(*bm, nullptr, nullptr, &planWhy))
            {
                LOG("STEP 3 FAIL: Bitmap_Z[%u:%u] texture plan invalid (%s)\n", (unsigned)a, (unsigned)i,
                    planWhy ? planWhy : "slot != -1");
                return false;
            }
            if (dpc::ResourceRegistry::ResolveActiveHandle(bm->handle) != bm->asEngineBitmap() ||
                dpc::ResourceRegistry::ResolveActiveHandle(bm->handle ^ 0xFFu) != nullptr)
            {
                LOG("STEP 3 FAIL: Bitmap_Z handle resolver check failed\n");
                return false;
            }
        }
    }
    if (dpc::ResourceRegistry::ResolveActiveHandle(0u) != nullptr)
    {
        LOG("STEP 3 FAIL: null handle did not resolve to nullptr\n");
        return false;
    }

    // Resolve LMENU.DPC menu material through MaterialObj_Z -> MaterialAnim_Z -> Material_Z -> Bitmap_Z.
    const dpc::LoadedMaterialObj* lmenuMo = g_arcLmenu->materialObjs[0];
    if (!lmenuMo || lmenuMo->entryCount == 0 || lmenuMo->entries[0].count == 0)
    {
        LOG("STEP 3 FAIL: LMENU MaterialObj_Z empty\n");
        return false;
    }
    g_matLmenu = g_registry.ResolveMaterialFromHandle(lmenuMo->entries[0].matHandles[0]);
    g_bmLmenu = g_matLmenu ? g_registry.FindBitmapByHandle(g_matLmenu->texHandle(0)) : nullptr;
    if (!g_matLmenu || !g_bmLmenu)
    {
        LOG("STEP 3 FAIL: LMENU MaterialObj_Z -> Material_Z -> Bitmap_Z chain unresolved\n");
        return false;
    }

    // Select splash & auxiliary panels from LWYOMING.DPC when staged, else from FONTES.DPC non-font Material_Z.
    if (g_arcLwyoming && g_arcLwyoming->materialObjCount > 0 && g_arcLwyoming->materialCount > 0)
    {
        const dpc::LoadedMaterialObj* wyMo = g_arcLwyoming->materialObjs[0];
        if (wyMo && wyMo->entryCount > 0 && wyMo->entries[0].count > 0)
            g_matSplash = g_registry.ResolveMaterialFromHandle(wyMo->entries[0].matHandles[0]);
        g_bmSplash = g_matSplash ? g_registry.FindBitmapByHandle(g_matSplash->texHandle(0)) : nullptr;
        g_matAux = g_arcLwyoming->materials[0];
        g_bmAux = g_matAux ? g_registry.FindBitmapByHandle(g_matAux->texHandle(0)) : nullptr;
    }
    if (!g_matSplash || !g_bmSplash)
    {
        g_matSplash = g_arcFontes->materials[0];
        g_bmSplash = g_matSplash ? g_registry.FindBitmapByHandle(g_matSplash->texHandle(0)) : nullptr;
    }
    if (!g_matAux || !g_bmAux)
    {
        g_matAux = g_matLmenu;
        g_bmAux = g_bmLmenu;
    }
    if (!g_matSplash || !g_bmSplash || !g_matAux || !g_bmAux)
    {
        LOG("STEP 3 FAIL: splash/aux Material_Z -> Bitmap_Z unresolved\n");
        return false;
    }

    // Select headline (Font[0]) and UI (Font[fontCount - 1]) Fonts_Z from FONTES.DPC.
    g_fontLarge = g_arcFontes->fonts[0];
    g_fontSmall = g_arcFontes->fonts[g_arcFontes->fontCount - 1u];
    if (!g_fontLarge || !g_fontSmall || g_fontLarge->pageCount == 0 || g_fontSmall->pageCount == 0 ||
        !g_fontSmall->pages[0].material || !g_fontSmall->pages[0].bitmap)
    {
        LOG("STEP 3 FAIL: Fonts_Z pages unresolved\n");
        return false;
    }

    // Install engine defaults from real LMENU.DPC assets (zero synthetic bitmaps, zero Draw2DSetTexture calls).
    SetDefaultMaterial(g_matLmenu->asEngineMaterial());
    SetDefaultBitmap(g_bmLmenu->asEngineBitmap());
    SetFont(g_fontSmall->pages[0].material, g_fontSmall->pages[0].glyphs);

    LOG("STEP 3 PASS: handle resolver bound; LMENU %dx%d fmt=%u, splash %dx%d fmt=%u, fonts=%u (pages %u/%u)\n",
        (int)g_bmLmenu->width(), (int)g_bmLmenu->height(), (unsigned)g_bmLmenu->formatCode(),
        (int)g_bmSplash->width(), (int)g_bmSplash->height(), (unsigned)g_bmSplash->formatCode(),
        (unsigned)g_arcFontes->fontCount, (unsigned)g_fontLarge->pageCount, (unsigned)g_fontSmall->pageCount);
    return true;
}

bool ComputeRuntimeProbes()
{
    g_probeCount = 0;
    int px = 0, py = 0;

    // 1. Top panels: real retail Material_Z + Bitmap_Z quads.
    if (!FindUniformQuadPatch(*g_bmLmenu, kQuadAX0, kQuadAY0, kQuadAX1, kQuadAY1, PatchKind::White, &px, &py))
    {
        LOG("STEP 4 FAIL: no uniform white patch in Quad A (LMENU)\n");
        return false;
    }
    AddProbe(px, py, "white", "lmenu_matobj_dxt5_white");

    if (!FindUniformQuadPatch(*g_bmLmenu, kQuadBX0, kQuadBY0, kQuadBX1, kQuadBY1, PatchKind::White, &px, &py))
    {
        LOG("STEP 4 FAIL: no uniform patch in Quad B (LMENU default material cyan)\n");
        return false;
    }
    AddProbe(px, py, "cyan", "lmenu_default_mat_tinted_cyan");

    if (!FindUniformQuadPatch(*g_bmAux, kQuadCX0, kQuadCY0, kQuadCX1, kQuadCY1, PatchKind::White, &px, &py))
    {
        LOG("STEP 4 FAIL: no uniform patch in Quad C (aux A1R5G5B5 yellow)\n");
        return false;
    }
    AddProbe(px, py, "yellow", "aux_bitmap_tinted_yellow");

    if (FindUniformQuadPatch(*g_bmSplash, kQuadDX0, kQuadDY0, kQuadDX1, kQuadDY1, PatchKind::White, &px, &py))
        AddProbe(px, py, "white", "splash_matobj_dxt1_bright_white");
    if (!FindUniformQuadPatch(*g_bmSplash, kQuadDX0, kQuadDY0, kQuadDX1, kQuadDY1, PatchKind::Black, &px, &py))
    {
        LOG("STEP 4 FAIL: no uniform black patch in Quad D (splash DXT1)\n");
        return false;
    }
    AddProbe(px, py, "black", "splash_matobj_dxt1_dark_black");

    const dpc::LoadedBitmap* atlasBm = g_fontSmall->pages[0].bitmap;
    if (!atlasBm ||
        !FindUniformQuadPatch(*atlasBm, kQuadEX0, kQuadEY0, kQuadEX1, kQuadEY1, PatchKind::White, &px, &py))
    {
        LOG("STEP 4 FAIL: no uniform ink patch in Quad E (FONTES atlas preview)\n");
        return false;
    }
    AddProbe(px, py, "white", "fontes_atlas_preview_ink_white");

    if (!FindUniformQuadPatch(*atlasBm, kQuadEX0, kQuadEY0, kQuadEX1, kQuadEY1, PatchKind::Transparent, &px, &py))
    {
        LOG("STEP 4 FAIL: no transparent patch in Quad E (FONTES atlas preview)\n");
        return false;
    }
    AddProbe(px, py, "clear", "fontes_atlas_preview_alpha_clear");

    // 2. Row 1 ("FUEL VITA3K DPC") via direct SetFont + DrawString on g_fontSmall page 0.
    {
        float cx = static_cast<float>(kRow1X);
        for (const char* s = kRow1Text; *s; ++s)
        {
            const uint8_t ch = static_cast<uint8_t>(*s);
            const float adv = GlyphAdvance(*g_fontSmall, ch);
            if (ch == 'F' || ch == 'V' || ch == '3' || ch == 'D')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx), kRow1Y, false, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 1 ink probe failed for '%c'\n", (char)ch);
                    return false;
                }
                char lbl[48] = {};
                sceClibSnprintf(lbl, sizeof(lbl), "row1_plain_char_%c_white", (char)ch);
                AddProbe(px, py, "white", lbl);
            }
            else if (ch == ' ')
            {
                AddProbe(static_cast<int>(cx + adv * 0.5f), kRow1Y + 10, "clear", "row1_space_gap_clear");
            }
            cx += adv;
        }
    }

    // 3. Row 2 ("0123456789") via multi-page SetFont + DrawString ('1' lives on page 1!).
    {
        float cx = static_cast<float>(kRow2X);
        for (const char* s = kRow2Text; *s; ++s)
        {
            const uint8_t ch = static_cast<uint8_t>(*s);
            const float adv = GlyphAdvance(*g_fontSmall, ch);
            if (ch == '0' || ch == '1' || ch == '5' || ch == '9')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx), kRow2Y, false, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 2 digit ink probe failed for '%c'\n", (char)ch);
                    return false;
                }
                char lbl[48] = {};
                sceClibSnprintf(lbl, sizeof(lbl), "row2_digit_%c_page%d_white", (char)ch,
                                (int)g_fontSmall->FindPageForChar(ch));
                AddProbe(px, py, "white", lbl);
            }
            if (ch == '0' && FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx), kRow2Y, true, &px, &py))
            {
                AddProbe(px, py, "clear", "row2_digit_0_interior_hole_clear");
            }
            cx += adv;
        }
    }

    // 4. Row 3 ("^900RED ^090GRN ^099CYN ^990YEL") via direct SetFont + DrawString.
    {
        float cx = static_cast<float>(kRow3X);
        const char* curWant = "white";
        const uint8_t* s = reinterpret_cast<const uint8_t*>(kRow3Text);
        while (*s)
        {
            const uint8_t ch = *s++;
            if (ch == '^')
            {
                if (s[0] == '9' && s[1] == '0' && s[2] == '0')
                    curWant = "red";
                else if (s[0] == '0' && s[1] == '9' && s[2] == '0')
                    curWant = "green";
                else if (s[0] == '0' && s[1] == '9' && s[2] == '9')
                    curWant = "cyan";
                else if (s[0] == '9' && s[1] == '9' && s[2] == '0')
                    curWant = "yellow";
                s += 3;
                continue;
            }
            const float adv = GlyphAdvance(*g_fontSmall, ch);
            if (ch == 'R' || ch == 'G' || ch == 'C' || ch == 'Y')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx), kRow3Y, false, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 3 colour probe failed for '%c'\n", (char)ch);
                    return false;
                }
                char lbl[48] = {};
                sceClibSnprintf(lbl, sizeof(lbl), "row3_caret_%s_char_%c", curWant, (char)ch);
                AddProbe(px, py, curWant, lbl);
            }
            cx += adv;
        }
    }

    // 5. Row 4 (UI Font[2] "\xB5FUEL ^900DPC") and Row 5 (53px headline Font[0] "\xB5FUEL ^900DPC"):
    //    verify interior white/red ink AND 1-px black \xB5 outline pixels.
    {
        float cx4 = static_cast<float>(kRow4X);
        const uint8_t* s4 = reinterpret_cast<const uint8_t*>(kRow4Text);
        while (*s4)
        {
            const uint8_t ch = *s4++;
            if (ch == 0xB5u)
                continue;
            if (ch == '^')
            {
                s4 += 3;
                continue;
            }
            if (ch == 'F')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx4), kRow4Y, false, &px, &py))
                    return false;
                AddProbe(px, py, "white", "row4_small_outlined_F_white");
            }
            else if (ch == 'P')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx4), kRow4Y, false, &px, &py) ||
                    !FindOutlinedGlyphBlackPixel(*g_fontSmall, ch, static_cast<int>(cx4), kRow4Y, false, &px, &py))
                    return false;
                AddProbe(px, py, "black", "row4_small_outlined_P_1px_black");
                if (!FindGlyphInkOrHolePixel(*g_fontSmall, ch, static_cast<int>(cx4), kRow4Y, false, &px, &py))
                    return false;
                AddProbe(px, py, "red", "row4_small_outlined_900_P_red");
            }
            cx4 += GlyphAdvance(*g_fontSmall, ch);
        }

        float cx5 = static_cast<float>(kRow5X);
        bool firstVis = true;
        const uint8_t* s5 = reinterpret_cast<const uint8_t*>(kRow4Text);
        while (*s5)
        {
            const uint8_t ch = *s5++;
            if (ch == 0xB5u)
                continue;
            if (ch == '^')
            {
                s5 += 3;
                continue;
            }
            if (ch == 'U')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontLarge, ch, static_cast<int>(cx5), kRow5Y, false, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 5 large 'U' white probe failed\n");
                    return false;
                }
                AddProbe(px, py, "white", "row5_large_outlined_U_white");
                if (!FindOutlinedGlyphBlackPixel(*g_fontLarge, ch, static_cast<int>(cx5), kRow5Y, firstVis, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 5 large 'U' outline black probe failed\n");
                    return false;
                }
                AddProbe(px, py, "black", "row5_large_outlined_U_1px_black");
            }
            else if (ch == 'P')
            {
                if (!FindGlyphInkOrHolePixel(*g_fontLarge, ch, static_cast<int>(cx5), kRow5Y, false, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 5 large 'P' red probe failed\n");
                    return false;
                }
                AddProbe(px, py, "red", "row5_large_outlined_900_P_red");
                if (!FindOutlinedGlyphBlackPixel(*g_fontLarge, ch, static_cast<int>(cx5), kRow5Y, firstVis, &px, &py))
                {
                    LOG("STEP 4 FAIL: Row 5 large 'P' outline black probe failed\n");
                    return false;
                }
                AddProbe(px, py, "black", "row5_large_outlined_900_P_1px_black");
            }
            if (ch != ' ')
                firstVis = false;
            cx5 += GlyphAdvance(*g_fontLarge, ch);
        }
    }

    // 6. Background clear probes in panel gutters and margins.
    AddProbe(10, 10, "clear", "clear_top_left_margin");
    AddProbe(152, 80, "clear", "clear_gutter_quadA_quadB");
    AddProbe(292, 80, "clear", "clear_gutter_quadB_quadD");
    AddProbe(676, 80, "clear", "clear_gutter_quadD_quadE");
    AddProbe(520, 320, "clear", "clear_middle_right_area");
    AddProbe(900, 510, "clear", "clear_bottom_right_margin");

    LOG("STEP 4 PASS: computed %u runtime DPC probes\n", (unsigned)g_probeCount);
    return g_probeCount >= 24u;
}

void DrawQuad(Renderer* r, float x0, float y0, float x1, float y1, const Vec4f& color)
{
    const Vec2f p = {x0, y0}, q = {x1, y1};
    const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
    r->DrawQuadRect(&p, &q, uv0, uv1, &color, &color, 0.5f, 0);
}

void DrawScene(Renderer* r)
{
    r->Virtual5();
    const Vec4f clear = {0.2f, 0.2f, 0.2f, 1.0f};
    r->Clear(0, 0, 960, 544, &clear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);

    // Under 2D x2 modulation (2.0 * vColor.rgb * tex.rgb), 0.5 vertex colour outputs 1.0 * tex.rgb.
    const Vec4f half = {0.5f, 0.5f, 0.5f, 1.0f};
    const Vec4f cyanHalf = {0.0f, 0.5f, 0.5f, 1.0f};
    const Vec4f yellowHalf = {0.5f, 0.5f, 0.0f, 1.0f};
    const Vec4f white = {1.0f, 1.0f, 1.0f, 1.0f};

    // Top panels: real retail Material_Z + Bitmap_Z via SetMaterial + DrawQuadRect (engine handle resolver path).
    r->SetMaterial(g_matLmenu->asEngineMaterial());
    DrawQuad(r, kQuadAX0, kQuadAY0, kQuadAX1, kQuadAY1, half);

    r->SetMaterial(nullptr); // uses SetDefaultMaterial(g_matLmenu)
    DrawQuad(r, kQuadBX0, kQuadBY0, kQuadBX1, kQuadBY1, cyanHalf);

    r->SetMaterial(g_matAux->asEngineMaterial());
    DrawQuad(r, kQuadCX0, kQuadCY0, kQuadCX1, kQuadCY1, yellowHalf);

    r->SetMaterial(g_matSplash->asEngineMaterial());
    DrawQuad(r, kQuadDX0, kQuadDY0, kQuadDX1, kQuadDY1, half);

    r->SetMaterial(g_fontSmall->pages[0].material);
    DrawQuad(r, kQuadEX0, kQuadEY0, kQuadEX1, kQuadEY1, half);

    // Bottom panels: real retail FUEL Fonts_Z text strings via SetFont + DrawString.
    SetFont(g_fontSmall->pages[0].material, g_fontSmall->pages[0].glyphs);
    const Vec2f pos1 = {static_cast<float>(kRow1X), static_cast<float>(kRow1Y)};
    r->DrawString(&pos1, kRow1Text, &white, 0.5f, 0, 0);

    const Vec2f pos2 = {static_cast<float>(kRow2X), static_cast<float>(kRow2Y)};
    DrawLoadedFontString(r, *g_fontSmall, pos2, kRow2Text, white, 0.5f, 0);

    SetFont(g_fontSmall->pages[0].material, g_fontSmall->pages[0].glyphs);
    const Vec2f pos3 = {static_cast<float>(kRow3X), static_cast<float>(kRow3Y)};
    r->DrawString(&pos3, kRow3Text, &white, 0.5f, 0, 0);

    SetFont(g_fontSmall->pages[0].material, g_fontSmall->pages[0].glyphs);
    const Vec2f pos4 = {static_cast<float>(kRow4X), static_cast<float>(kRow4Y)};
    r->DrawString(&pos4, kRow4Text, &white, 0.5f, 0, 0);

    const Vec2f pos5 = {static_cast<float>(kRow5X), static_cast<float>(kRow5Y)};
    DrawLoadedFontString(r, *g_fontLarge, pos5, kRow4Text, white, 0.5f, 0);
}

bool VerifyUploadedBitmapSlotsAndStubs()
{
    const dpc::LoadedBitmap* const mustUploaded[] = {
        g_bmLmenu,
        g_bmAux,
        g_bmSplash,
        g_fontSmall->pages[0].bitmap,
        g_fontSmall->pageCount > 1 ? g_fontSmall->pages[1].bitmap : g_fontSmall->pages[0].bitmap,
        g_fontLarge->pages[0].bitmap,
    };

    bool ok = true;
    uint32_t liveSlots = 0;
    for (uint32_t a = 0; a < g_registry.archiveCount(); ++a)
    {
        const dpc::Archive* arc = g_registry.archive(a);
        for (uint32_t i = 0; i < arc->bitmapCount; ++i)
        {
            const int16_t s = arc->bitmaps[i]->slot();
            if (s >= 0)
            {
                if (!IsTextureSlotValid(static_cast<uint16_t>(s)))
                    ok = false;
                ++liveSlots;
            }
        }
    }
    for (const dpc::LoadedBitmap* bm : mustUploaded)
    {
        if (!bm || bm->slot() < 0 || !IsTextureSlotValid(static_cast<uint16_t>(bm->slot())))
            ok = false;
    }

    unsigned stubFuncs = 0, stubCalls = 0;
    GetStubTotals(&stubFuncs, &stubCalls);
    if (stubFuncs != 0 || stubCalls != 0)
        ok = false;

    LOG("STEP 5 %s: SlotForBitmap uploaded %u retail textures (lmenu=%d aux=%d splash=%d fontP0=%d fontP1=%d) stubs=%u/%u\n",
        ok ? "PASS" : "FAIL", (unsigned)liveSlots, (int)g_bmLmenu->slot(), (int)g_bmAux->slot(),
        (int)g_bmSplash->slot(), (int)g_fontSmall->pages[0].bitmap->slot(),
        (int)(g_fontSmall->pageCount > 1 ? g_fontSmall->pages[1].bitmap->slot() : -1), stubFuncs, stubCalls);
    return ok;
}

} // namespace

int main(void)
{
    LOG("start\n");

    Renderer* r = CreateGxmRenderer();
    if (!r || !r->Initialize(960, 544, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    ViewportRecord vr = {};
    vr.x = 0;
    vr.y = 0;
    vr.w = 960;
    vr.h = 544;
    SetViewportRecord(0, vr);
    r->SetupViewport(0, 0.0f);
    LOG("STEP 1 PASS: Initialize(960x544) and viewport 0 ready\n");

    if (!LoadAndBindDpcArchives() || !VerifyResolverAndSelectSceneAssets() || !ComputeRuntimeProbes())
    {
        dpc::BindEngineHandleResolver(nullptr);
        g_registry.Clear();
        r->Shutdown();
        delete r;
        LOG("done\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }

    bool allOk = true;
    for (int frame = 0; frame < 60; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    allOk = VerifyUploadedBitmapSlotsAndStubs() && allOk;

    for (uint32_t i = 0; i < g_probeCount; ++i)
        LOG("DPC PROBE %d %d %s %s\n", g_probes[i].x, g_probes[i].y, g_probes[i].want, g_probes[i].label);

    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 6 PASS: hold finished\n");

    LogStubSummary();
    SetFont(nullptr, nullptr);
    SetDefaultMaterial(nullptr);
    SetDefaultBitmap(nullptr);
    dpc::BindEngineHandleResolver(nullptr);
    g_registry.Clear();
    r->Shutdown();
    delete r;

    if (allOk)
        LOG("STEP 7 PASS: shutdown done\n");
    else
        LOG("STEP 7 FAIL: one or more checks failed\n");
    LOG("done\n");
    sceKernelExitProcess(allOk ? 0 : 1);
    return allOk ? 0 : 1;
}
