/*
 * backend_draw2d: draws a fixed 2D scene through the fuelgx::Renderer interface only (no sceGxm calls here).
 *
 * Scene on a dark grey clear (0.2, 0.2, 0.2), pixel coordinates of 960 x 544, origin top left, y down
 * (tools/check_backend_draw2d.py samples exactly these places):
 *   DrawQuadRect   red            (40,40)-(240,200)
 *   DrawQuad2D     green          (300,40)-(500,200)
 *   DrawQuadRect   top yellow -> bottom blue gradient (560,40)-(760,200)
 *   DrawTriangle2D cyan           (60,500) (260,500) (160,300)
 *   DrawFan2D      magenta, 4 triangles, centre (400,400), rim a 160 px square (320..480)
 *   DrawStrip2D    white          (560,300)-(680,400), 4 triangles
 *   DrawLine2D     green          y = 500, x 560..900 (must land on row 500, rows 499 and 501 stay clear)
 *   DrawLine2D     green          x = 930, y 300..400 (column 930), same rule
 *   DrawLine2D     (0, 0.4, 0, alpha 0.5) y = 520, x 560..900: lines never blend, so the colour is x2 = (0, 0.8, 0)
 *   DrawCrossMarker red           view-space point projected to (800,350) (projection: P11 = P22 = 1, view z = 1), half extent 30
 *   DrawLineProjected yellow      view-space points projected to (580,450) and (900,450); must land on row 450
 * Corrected conventions (docs/CONVENTIONS_CHECK.md), probed in tools/check_backend_draw2d.py:
 *   x2 colour       DrawQuadRect (0.25, 0.25, 0.25) at (40,215)-(240,275) reads mid grey (0.5), untextured and textured
 *   blend           DrawQuad2D (0.5, 0.5, 0.5) alpha 0.5 at (300,230)-(500,290) is white at alpha 0.5 over the clear grey
 *   flag byte       two quad pairs, the first quad at z 0.3 (flag 1), the second at z 0.6 overlapping it: with flag 1 the
 *                   second fails the depth test (overlap keeps the first colour), with flag 0 it is drawn over it
 *   DrawString      font made of two glyphs ('A' = checker texel red, 'B' = texel blue), text "AB~BA" at (790,235), and
 *                   an outlined "A" at (840,235); the font material is a zero record and the texture comes from the test hook
 * Textured (the textures are made with CreateTextureSlot, selected with the TEST-ONLY hook gxm::Draw2DSetTexture; the
 * original takes the texture from the current material, which needs engine objects this sample does not have):
 *   DrawQuadRect   (780,30)-(940,110), A8R8G8B8 4 x 4 checker red / blue, point filter, texel 40 x 20,
 *                  texel (0,0) red
 *   DrawQuad2D     (780,130)-(940,210), R5G6B5 2 x 2 (red green / blue white), linear filter, clamp, texel 80 x 40
 * Queued drawing (docs/BACKEND.md): every draw above is queued in the dynamic batch and drawn by RenderAndPresent in
 * sort order, the Clear is kept and run first; the frame starts with Virtual5 (the engine's frame reset: lists, batch). All
 * these draws have the same sort key, so they come out in call order (the flag-byte pairs depend on it). The batch joins
 * strips with degenerate vertices: the probes between the shapes ("clear, between quads", ...) show no join artefacts.
 * Frames: 60 drawn frames, then 150 hold frames ("HOLD start" line) so a host screenshot can be taken; then exit.
 */
#include <string.h>

#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_draw2d] " __VA_ARGS__)

using namespace fuelgx;

static uint16_t g_texChecker = kNoTextureSlot, g_tex565 = kNoTextureSlot;

static bool CreateTextures()
{
    // A8R8G8B8: bytes B, G, R, A. 4 x 4 checker, texel (0,0) red, (1,0) blue.
    uint32_t checker[16];
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
            checker[y * 4 + x] = ((x + y) & 1) ? 0xFF0000FFu : 0xFFFF0000u; // 0xAARRGGBB: blue : red
    TextureCreateDesc d;
    d.engineFormat = 12;
    d.width = d.height = 4;
    d.pixels = checker;
    g_texChecker = CreateTextureSlot(d);

    // R5G6B5 2 x 2: red, green / blue, white.
    const uint16_t px565[4] = {0xF800, 0x07E0, 0x001F, 0xFFFF};
    TextureCreateDesc e;
    e.engineFormat = 8;
    e.width = e.height = 2;
    e.pixels = px565;
    g_tex565 = CreateTextureSlot(e);
    LOG("textures: checker slot %u, rgb565 slot %u\n", (unsigned)g_texChecker, (unsigned)g_tex565);
    return g_texChecker != kNoTextureSlot && g_tex565 != kNoTextureSlot;
}

// Projection, font material and glyph table the corrected draws read (all synthetic: no engine objects here).
static uint8_t g_fontMaterial[0xA0];
static FontGlyph g_glyphs[256];

static void SetupEngineData(Renderer* r)
{
    // View space to pixels: P11 = P22 = P34 = 1 (cross marker, projected line), P33 / P43 the no-camera values.
    Mat4 proj = {};
    proj.m[0] = 1.0f;
    proj.m[5] = 1.0f;
    proj.m[10] = 1.00049019f;
    proj.m[11] = 1.0f;
    proj.m[14] = -0.0490240231f;
    r->SetProjectionMatrix(proj);
    // Font material: zero record except the fade (+0x18) = 1, which the 2D draws multiply into the alpha (0 = invisible).
    const float one = 1.0f;
    memcpy(g_fontMaterial + 0x18, &one, 4);
    // Two glyphs: 'A' = texel (0,0) of the checker (red), advance 10; 'B' = texel (1,0) (blue), advance 12; height 10.
    g_glyphs['A'] = {0.0f, 0.0f, 0.25f, 0.25f, 10.0f, 10.0f, 1, {0, 0, 0}};
    g_glyphs['B'] = {0.25f, 0.0f, 0.5f, 0.25f, 12.0f, 10.0f, 1, {0, 0, 0}};
    SetFont(reinterpret_cast<const EngineMaterial*>(g_fontMaterial), g_glyphs);
}

static void DrawScene(Renderer* r)
{
    r->Virtual5(); // frame reset: queue lists and dynamic batch start empty
    const Vec4f clear = {0.2f, 0.2f, 0.2f, 1.0f};
    r->Clear(0, 0, 960, 544, &clear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);

    const Vec4f red = {1, 0, 0, 1}, green = {0, 1, 0, 1}, cyan = {0, 1, 1, 1}, magenta = {1, 0, 1, 1},
                white = {1, 1, 1, 1}, yellow = {1, 1, 0, 1}, blue = {0, 0, 1, 1};

    {
        const Vec2f p = {40, 40}, q = {240, 200};
        const float uv0[2] = {0, 0}, uv1[2] = {1, 1};
        r->DrawQuadRect(&p, &q, uv0, uv1, &red, &red, 0.5f, 0);
    }
    {
        const Vec2f pos[4] = {{300, 40}, {500, 40}, {300, 200}, {500, 200}};
        const Vec3f col[4] = {{0, 1, 0}, {0, 1, 0}, {0, 1, 0}, {0, 1, 0}};
        r->DrawQuad2D(pos, col, nullptr, 0.5f, 1.0f, 0);
    }
    {
        const Vec2f p = {560, 40}, q = {760, 200};
        r->DrawQuadRect(&p, &q, nullptr, nullptr, &yellow, &blue, 0.5f, 0);
    }
    {
        const Vec2f a = {60, 500}, b = {260, 500}, c = {160, 300};
        r->DrawTriangle2D(&a, &b, &c, &cyan, 0.5f);
    }
    {
        const Vec2f pts[6] = {{400, 400}, {320, 320}, {480, 320}, {480, 480}, {320, 480}, {320, 320}};
        r->DrawFan2D(pts, 4, &magenta, 0.5f);
    }
    {
        const Vec2f pts[6] = {{560, 300}, {560, 400}, {620, 300}, {620, 400}, {680, 300}, {680, 400}};
        r->DrawStrip2D(pts, 4, &white, 0.5f);
    }
    {
        const Vec2f a = {560, 500}, b = {900, 500};
        r->DrawLine2D(&a, &b, &green, 0.5f);
    }
    {
        // Lines: vertical, and one with alpha 0.5 that must not blend.
        const Vec2f a = {930, 300}, b = {930, 400};
        r->DrawLine2D(&a, &b, &green, 0.5f);
        const Vec2f c = {560, 520}, d = {900, 520};
        const Vec4f halfGreen = {0, 0.4f, 0, 0.5f};
        r->DrawLine2D(&c, &d, &halfGreen, 0.5f);
    }
    {
        // View-space point at z = 1 with P11 = P22 = 1: x = (800 - 480) / 480, y = (272 - 350) / 272 give pixel (800, 350).
        const Vec3f c = {320.0f / 480.0f, -78.0f / 272.0f, 1.0f};
        r->DrawCrossMarker(&c, &red, 30.0f, 1);
        // Projected line at py = 450, px 580 .. 900.
        const Vec3f a = {100.0f / 480.0f, -178.0f / 272.0f, 1.0f}, b = {420.0f / 480.0f, -178.0f / 272.0f, 1.0f};
        r->DrawLineProjected(&a, &b, &yellow, 1, 0);
    }
    {
        // x2 colour: (0.25) x 2 = 0.5.
        const Vec4f quarter = {0.25f, 0.25f, 0.25f, 1.0f};
        const Vec2f p = {40, 215}, q = {240, 275};
        r->DrawQuadRect(&p, &q, nullptr, nullptr, &quarter, &quarter, 0.5f, 0);
    }
    {
        // Blend: white at alpha 0.5 (vertex colour 0.5 x 2) over the clear grey.
        const Vec2f pos[4] = {{300, 230}, {500, 230}, {300, 290}, {500, 290}};
        const Vec3f col[4] = {{0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}, {0.5f, 0.5f, 0.5f}};
        r->DrawQuad2D(pos, col, nullptr, 0.5f, 0.5f, 0);
    }
    {
        // Flag byte: pair A (flag 1 / 1): the second quad fails the depth test where it overlaps the first.
        const Vec2f a0 = {560, 230}, a1 = {620, 290}, b0 = {590, 230}, b1 = {650, 290};
        r->DrawQuadRect(&a0, &a1, nullptr, nullptr, &red, &red, 0.3f, 1);
        r->DrawQuadRect(&b0, &b1, nullptr, nullptr, &blue, &blue, 0.6f, 1);
        // Pair B (flag 1 / 0): the second quad has no depth test and covers the first.
        const Vec2f c0 = {670, 230}, c1 = {730, 290}, d0 = {700, 230}, d1 = {760, 290};
        r->DrawQuadRect(&c0, &c1, nullptr, nullptr, &red, &red, 0.3f, 1);
        r->DrawQuadRect(&d0, &d1, nullptr, nullptr, &blue, &blue, 0.6f, 0);
    }
    {
        // Textured quads; white vertex colour so the texture colours come through unchanged.
        gxm::SamplerState point;
        point.minFilter = point.magFilter = kFilterPoint;
        point.addrU = point.addrV = kAddrClamp;
        gxm::Draw2DSetTexture(g_texChecker, point);
        const Vec2f p = {780, 30}, q = {940, 110};
        const float uv0[2] = {0, 0}, uv1[2] = {1, 1};
        r->DrawQuadRect(&p, &q, uv0, uv1, &white, &white, 0.5f, 0);

        gxm::SamplerState linear;
        linear.addrU = linear.addrV = kAddrClamp;
        gxm::Draw2DSetTexture(g_tex565, linear);
        const Vec2f pos[4] = {{780, 130}, {940, 130}, {780, 210}, {940, 210}};
        const Vec3f col[4] = {{1, 1, 1}, {1, 1, 1}, {1, 1, 1}, {1, 1, 1}};
        const Vec2f uvs[4] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
        r->DrawQuad2D(pos, col, uvs, 0.5f, 1.0f, 0);


        // x2 with a texture: vertex 0.25 x texel white x 2 = 0.5 (uv at the centre of texel (1,1)).
        gxm::Draw2DSetTexture(g_tex565, linear);
        const Vec2f pos2[4] = {{880, 235}, {930, 235}, {880, 285}, {930, 285}};
        const Vec3f col2[4] = {{0.25f, 0.25f, 0.25f}, {0.25f, 0.25f, 0.25f}, {0.25f, 0.25f, 0.25f}, {0.25f, 0.25f, 0.25f}};
        const Vec2f uvs2[4] = {{0.75f, 0.75f}, {0.75f, 0.75f}, {0.75f, 0.75f}, {0.75f, 0.75f}};
        r->DrawQuad2D(pos2, col2, uvs2, 0.5f, 1.0f, 0);

        // Text: the font material is a zero record, the checker texture comes from the test hook.
        gxm::Draw2DSetTexture(g_texChecker, point);
        const Vec2f at1 = {790, 235}, at2 = {840, 235};
        r->DrawString(&at1, "AB~BA", &white, 0.5f, 0, 0);
        r->DrawString(&at2, "\xB5" "A", &white, 0.5f, 0, 0);

        gxm::Draw2DSetTexture(kNoTextureSlot);
    }
}

int main(void)
{
    LOG("start\n");
    Renderer* r = CreateGxmRenderer();
    if (!r->Initialize(960, 544, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false\n");
        LOG("FAIL Initialize\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: Initialize returned true\n");
    if (!CreateTextures())
    {
        LOG("FAIL CreateTextureSlot\n");
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1b PASS: textures created\n");
    SetupEngineData(r);

    for (int frame = 0; frame < 60; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 2 PASS: 60 frames drawn\n");

    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 3 PASS: hold finished\n");

    LogStubSummary();
    r->ReleaseTextureSlot(g_texChecker);
    r->ReleaseTextureSlot(g_tex565);
    r->Shutdown(); // frees what the texture table still holds
    delete r;
    LOG("STEP 4 PASS: shutdown done\n");
    LOG("done\n");
    sceKernelExitProcess(0);
    return 0;
}
