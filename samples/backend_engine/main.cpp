/*
 * backend_engine: exercises the engine-data path, slab sub-allocator, camera-driven SetupViewport, and bounded
 * virtuals (Virtual8/16/17/35/38/77) on Vita through public fuelgx headers only, WITHOUT calling gxm::Draw2DSetTexture.
 *
 * Exercised paths:
 *   1. Mini engine handle table (entry = handle >> 8, tag = handle & 0xFF) registered via SetEngineHandleResolver:
 *      valid lookup and stale-tag / invalid-entry rejection.
 *   2. SetObjectMatrixEx(objMat, &extraMat) 32-bit pointer overload + ApplyObjectExtra transforming the camera
 *      position from state block 0 (+0x30..+0x38) into state block 12 (+0x50..+0x5C).
 *   3. SetLights synthetic 1-light set resolving light cookie handles (lightData +0x134 -> object +0x9C -> bitmap).
 *   4. 0x00875DB0 game-shader uniform & sampler name table verification (gameshader::FindUniformEntry / SamplerInput).
 *   5. Pooled 2 MiB LPDDR & CDRAM slab sub-allocator (fuelgx_get_memory_stats): 32 small 8x8 textures share <= 2 LPDDR
 *      kernel memblocks instead of 32, 8 x 64 KiB CDRAM slices share 1 CDRAM slab, and freeing reclaims all slice bytes
 *      with free-span coalescing.
 *   6. Camera-driven SetupViewport (0x00843100 + 0x007816C0 + 0x0077A0F0): synthetic 0x22C W5Viewport unpacked via
 *      ViewportRecordFromEngine + rotated/translated Camera_Z, verifying slots 0, 2, 3, 4, 32 and rendering a 3D
 *      world-space quad (60,400)-(140,480) using only SetupViewport's camera matrices.
 *   7. Bounded virtuals with 0 stubs: Virtual8, Virtual16, Virtual17 (live vs stale handle), Virtual35, Virtual38
 *      (slot 14 directional/sky light, slot 15 fog volume, omni lights, radiosity special bitmaps 2 & 3), and Virtual77
 *      (both engine M4Font resolution and built-in 8x8 ASCII debug font rendering on screen).
 *   8. Queued 2D + 3D scene creating every scene bitmap texture lazily via SlotForBitmap:
 *      - Quad 1 ( 40, 40)-(160,160): format 12 (A8R8G8B8 4x4 red/green/blue/white quadrants, point filter)
 *      - Quad 2 (200, 40)-(320,160): format 13 (X8R8G8B8 4x4, 3-byte B,G,R source -> Expand24To32), cyan
 *      - Quad 3 (360, 40)-(480,160): format 30 (embedded DDS A8R8G8B8 4x4), green
 *      - Quad 4 (520, 40)-(640,160): format 30 (embedded DDS DXT1 4x4 swizzled block), red
 *      - Quad 5 ( 40,220)-(160,340): SetMaterial(nullptr) -> defaultMaterial (yellow bitmap), 0 stubs entered
 *      - Quad 6 (200,220)-(320,340): SetMaterial(&matStale) -> stale handle rejected -> defaultBitmap (blue)
 *      - Custom 48x48 SetFont + DrawString at (380,240), (560,240), (660,240)
 *      - Camera-driven 3D world-space YZ-plane quad at (60,400)-(140,480), magenta
 *      - Virtual77 built-in 8x8 ASCII fallback debug font at (600,420) "H ^090H" and (660,420) "\xB5H"
 */
#include <math.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/kernel/clib.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_gameshader.h"
#include "fuelgx/gxm_targets.h"
#include "fuelgx/gxm_textures.h"
#include "fuelgx/layout.h"
#include "fuelgx/renderer.h"

extern "C" {
unsigned int _newlib_heap_size_user = 96u * 1024u * 1024u;
}

#define LOG(...) sceClibPrintf("[backend_engine] " __VA_ARGS__)

using namespace fuelgx;

// ---- 1. Mini engine handle table (entry = handle >> 8, tag = handle & 0xFF) ----------------------------------------
namespace
{

constexpr uint32_t kMaxHandles = 64;
constexpr uint32_t kTraceCap = 16;

struct HandleEntry
{
    void* ptr = nullptr;
    uint8_t tag = 0;
};

HandleEntry g_handleTable[kMaxHandles];
uint32_t g_resolveCalls = 0;
uint32_t g_resolveHits = 0;
uint32_t g_resolveMisses = 0;
uint32_t g_traceHandles[kTraceCap];
void* g_traceResults[kTraceCap];
uint32_t g_traceCount = 0;

void ResetHandleTrace()
{
    g_resolveCalls = 0;
    g_resolveHits = 0;
    g_resolveMisses = 0;
    g_traceCount = 0;
}

uint32_t MakeHandle(uint32_t entry, uint8_t tag)
{
    return (entry << 8) | static_cast<uint32_t>(tag);
}

uint32_t RegisterHandle(uint32_t entry, uint8_t tag, void* ptr)
{
    g_handleTable[entry].ptr = ptr;
    g_handleTable[entry].tag = tag;
    return MakeHandle(entry, tag);
}

void* ResolveEngineHandleCb(uint32_t handle)
{
    ++g_resolveCalls;
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    void* out = nullptr;
    if (entry > 0 && entry < kMaxHandles && tag != 0 && g_handleTable[entry].tag == tag)
    {
        out = g_handleTable[entry].ptr;
        ++g_resolveHits;
    }
    else
    {
        ++g_resolveMisses;
    }
    if (g_traceCount < kTraceCap)
    {
        g_traceHandles[g_traceCount] = handle;
        g_traceResults[g_traceCount] = out;
        ++g_traceCount;
    }
    return out;
}

// ---- 2. Synthetic 32-bit EngineBitmap, EngineMaterial, Camera_Z & W5Viewport builders -------------------------------
constexpr uint32_t kBitmapRecordBytes = 0x30;
constexpr uint32_t kMaterialRecordBytes = 0xC0;
constexpr uint32_t kEngineViewportBytes = 0x22C;

void PutU16(uint8_t* dst, uint32_t off, uint16_t v) { memcpy(dst + off, &v, 2); }
void PutI16(uint8_t* dst, uint32_t off, int16_t v) { memcpy(dst + off, &v, 2); }
void PutU32(uint8_t* dst, uint32_t off, uint32_t v) { memcpy(dst + off, &v, 4); }
void PutI32(uint8_t* dst, uint32_t off, int32_t v) { memcpy(dst + off, &v, 4); }
void PutF32(uint8_t* dst, uint32_t off, float v) { memcpy(dst + off, &v, 4); }

float GetF32(const uint8_t* src, uint32_t off)
{
    float v = 0.0f;
    memcpy(&v, src + off, 4);
    return v;
}

int32_t GetI32(const uint8_t* src, uint32_t off)
{
    int32_t v = 0;
    memcpy(&v, src + off, 4);
    return v;
}

int16_t ReadBitmapSlot(const uint8_t* bm)
{
    int16_t s = -1;
    memcpy(&s, bm + 0x10, 2);
    return s;
}

void InitBitmapRecord(uint8_t* rec, uint32_t hash, const void* data, int32_t w, int32_t h, int32_t dataSize,
                      uint8_t filterFlags, uint8_t mipsMinusOne, uint8_t formatCode)
{
    memset(rec, 0, kBitmapRecordBytes);
    PutU32(rec, 0x04, hash);
    PutU32(rec, 0x0C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(data)));
    PutI16(rec, 0x10, -1); // slot: -1 until SlotForBitmap creates the GXM texture
    PutU16(rec, 0x12, 0);  // kind 0 = 2D
    PutI32(rec, 0x14, w);
    PutI32(rec, 0x18, h);
    PutI32(rec, 0x1C, dataSize);
    rec[0x20] = filterFlags; // bit 0x04 clear -> forced point filter
    PutF32(rec, 0x24, 0.0f);
    rec[0x29] = mipsMinusOne;
    rec[0x2C] = formatCode;
}

void InitMaterialRecord(uint8_t* mat, uint32_t texHandle0, uint32_t flags = 0x300u /* ClampU | ClampV */)
{
    memset(mat, 0, kMaterialRecordBytes);
    PutF32(mat, 0x0C, 1.0f); // diffuse R
    PutF32(mat, 0x10, 1.0f); // diffuse G
    PutF32(mat, 0x14, 1.0f); // diffuse B
    PutF32(mat, 0x18, 1.0f); // fade = 1.0 (opaque)
    PutF32(mat, 0x2C, 1.0f); // UV transform (0,0)
    PutF32(mat, 0x40, 1.0f); // UV transform (1,1)
    PutU16(mat, 0x44, 1u);   // feature bits
    PutU32(mat, 0x48, flags);
    PutU32(mat, 0x9C, texHandle0);
}

EngineBitmap* AsBitmap(uint8_t* rec) { return reinterpret_cast<EngineBitmap*>(rec); }
const EngineMaterial* AsMaterial(const uint8_t* rec) { return reinterpret_cast<const EngineMaterial*>(rec); }

void WriteDdsHeader(uint8_t* d, uint32_t w, uint32_t h, uint32_t fourcc, bool argb32)
{
    memset(d, 0, 128);
    memcpy(d, "DDS ", 4);
    PutU32(d, 4, 124);
    PutU32(d, 8, 0x1u | 0x2u | 0x4u | 0x1000u); // CAPS | HEIGHT | WIDTH | PIXELFORMAT
    PutU32(d, 12, h);
    PutU32(d, 16, w);
    PutU32(d, 28, 1);  // 1 mip level
    PutU32(d, 76, 32); // ddspf.dwSize
    if (fourcc)
    {
        PutU32(d, 80, 0x4u); // DDPF_FOURCC
        PutU32(d, 84, fourcc);
    }
    else if (argb32)
    {
        PutU32(d, 80, 0x41u); // DDPF_RGB | DDPF_ALPHAPIXELS
        PutU32(d, 88, 32);
        PutU32(d, 92, 0x00FF0000u);
        PutU32(d, 96, 0x0000FF00u);
        PutU32(d, 100, 0x000000FFu);
        PutU32(d, 104, 0xFF000000u);
    }
    PutU32(d, 108, 0x1000u); // DDSCAPS_TEXTURE
}

QuadVertexRecord MakePoolRecord(float x, float y, float z, float r, float g, float b, float a)
{
    QuadVertexRecord rec = {};
    memcpy(&rec.dword[0], &x, 4);
    memcpy(&rec.dword[1], &y, 4);
    memcpy(&rec.dword[2], &z, 4);
    memcpy(&rec.dword[4], &r, 4);
    memcpy(&rec.dword[5], &g, 4);
    memcpy(&rec.dword[6], &b, 4);
    memcpy(&rec.dword[7], &a, 4);
    return rec;
}

// ---- 3. Scene assets ------------------------------------------------------------------------------------------------
// A8R8G8B8 in GXM memory order is B, G, R, A (0xAARRGGBB on little-endian ARM32).
constexpr uint32_t kArgbRed = 0xFFFF0000u;
constexpr uint32_t kArgbGreen = 0xFF00FF00u;
constexpr uint32_t kArgbBlue = 0xFF0000FFu;
constexpr uint32_t kArgbYellow = 0xFFFFFF00u;
constexpr uint32_t kArgbWhite = 0xFFFFFFFFu;

uint32_t g_pxQuad1[4 * 4];          // Format 12: 4x4 quadrants TL red, TR green, BL blue, BR white
uint8_t g_pxQuad2Rgb24[4 * 4 * 3];  // Format 13: 4x4 24-bit B, G, R cyan (255, 255, 0) -> Expand24To32
uint8_t g_ddsArgbGreen[128 + 64];   // Format 30: embedded DDS A8R8G8B8 4x4 solid green
uint8_t g_ddsDxt1Red[128 + 8];      // Format 30: embedded DDS DXT1 4x4 solid red
uint32_t g_pxDefaultYellow[4 * 4];  // Format 12: defaultMaterial's bitmap (solid yellow)
uint32_t g_pxDefaultBlue[4 * 4];    // Format 12: defaultBitmap fallback (solid blue)
uint32_t g_pxFontSheet[32 * 16];    // Format 12: 32x16 font bitmap ('A' [0..16,0..16] white, 'B' [16..32,0..16] white)
uint32_t g_pxLightCookie[4 * 4];    // Format 12: light cookie bitmap resolved by SetLights

alignas(16) uint8_t g_bmQuad1[kBitmapRecordBytes];
alignas(16) uint8_t g_bmQuad2[kBitmapRecordBytes];
alignas(16) uint8_t g_bmQuad3[kBitmapRecordBytes];
alignas(16) uint8_t g_bmQuad4[kBitmapRecordBytes];
alignas(16) uint8_t g_bmDefaultYellow[kBitmapRecordBytes];
alignas(16) uint8_t g_bmDefaultBlue[kBitmapRecordBytes];
alignas(16) uint8_t g_bmFont[kBitmapRecordBytes];
alignas(16) uint8_t g_bmLightCookie[kBitmapRecordBytes];

alignas(16) uint8_t g_matQuad1[kMaterialRecordBytes];
alignas(16) uint8_t g_matQuad2[kMaterialRecordBytes];
alignas(16) uint8_t g_matQuad3[kMaterialRecordBytes];
alignas(16) uint8_t g_matQuad4[kMaterialRecordBytes];
alignas(16) uint8_t g_matDefaultYellow[kMaterialRecordBytes];
alignas(16) uint8_t g_matStale[kMaterialRecordBytes];
alignas(16) uint8_t g_matFont[kMaterialRecordBytes];
alignas(16) uint8_t g_objLightCookieMat[kMaterialRecordBytes];

// Synthetic Camera_Z (+0x98 -> g_camData), raw 0x22C W5Viewport, and M4Font (+0x00 mat handle, +0x04 256 FontGlyphs).
alignas(16) uint8_t g_camObj[0xA0];
alignas(16) uint8_t g_camData[0x840];
alignas(16) uint8_t g_rawEngineVp0[kEngineViewportBytes];
alignas(16) uint8_t g_m4FontRecord[4 + 256 * sizeof(FontGlyph)];
ViewportRecord g_engineVp0;

FontGlyph g_glyphs[256];

uint32_t g_hQuad1 = 0;
uint32_t g_hQuad2 = 0;
uint32_t g_hQuad3 = 0;
uint32_t g_hQuad4 = 0;
uint32_t g_hDefaultYellow = 0;
uint32_t g_hFont = 0;
uint32_t g_hStale = 0;
uint32_t g_hLightCookieMat = 0;
uint32_t g_hLightCookieBm = 0;
uint32_t g_hCamera = 0;
uint32_t g_hRenderedObj = 0;
uint32_t g_hFontMat = 0;
uint32_t g_hM4Font = 0;

void BuildEngineCameraAndViewport()
{
    memset(g_camObj, 0, sizeof(g_camObj));
    memset(g_camData, 0, sizeof(g_camData));
    memset(g_rawEngineVp0, 0, sizeof(g_rawEngineVp0));

    // Camera_Z object: +0x98 points to g_camData.
    const uint8_t* camDataPtr = g_camData;
    memcpy(g_camObj + 0x98, &camDataPtr, sizeof(camDataPtr));

    // Camera at world (-20, 5, 10) rotated +90 deg about Y so camera forward (+Z local) is world +X (1, 0, 0),
    // up (+Y local) is world +Y (0, 1, 0), and right (+X local) is world (0, 0, -1).
    PutF32(g_camData, 0x728, 0.1f);   // raw near -> nearZ = 0.099, nearGlobal = 0.1
    PutF32(g_camData, 0x730, 500.0f); // farZ
    PutF32(g_camData, 0x82C, -20.0f);
    PutF32(g_camData, 0x830, 5.0f);
    PutF32(g_camData, 0x834, 10.0f);

    const float camWorld[16] = {
          0.0f, 0.0f, -1.0f, 0.0f,
          0.0f, 1.0f,  0.0f, 0.0f,
          1.0f, 0.0f,  0.0f, 0.0f,
        -20.0f, 5.0f, 10.0f, 1.0f,
    };
    // Inverse(camWorld) cached at +0x798 (column 2 = {1, 0, 0} = world forward).
    const float camView[16] = {
         0.0f,  0.0f,  1.0f, 0.0f,
         0.0f,  1.0f,  0.0f, 0.0f,
        -1.0f,  0.0f,  0.0f, 0.0f,
        10.0f, -5.0f, 20.0f, 1.0f,
    };
    memcpy(g_camData + 0x758, camWorld, sizeof(camWorld));
    memcpy(g_camData + 0x798, camView, sizeof(camView));

    // Raw 0x22C-byte W5Viewport record unpacked by ViewportRecordFromEngine.
    PutI32(g_rawEngineVp0, 0x04, 0);
    PutI32(g_rawEngineVp0, 0x08, 0);
    PutI32(g_rawEngineVp0, 0x0C, 960);
    PutI32(g_rawEngineVp0, 0x10, 544);
    PutU32(g_rawEngineVp0, 0x14, 0u);
    PutU32(g_rawEngineVp0, 0x20, g_hCamera);
    PutU32(g_rawEngineVp0, 0x28, g_hRenderedObj);
    PutF32(g_rawEngineVp0, 0x3C, 1.0f);    // projX
    PutF32(g_rawEngineVp0, 0x40, 1.0f);    // projY
    PutF32(g_rawEngineVp0, 0x4C, 1.25f);   // frustumParams[0]
    PutF32(g_rawEngineVp0, 0x50, 0.75f);   // frustumParams[1]
    PutF32(g_rawEngineVp0, 0x54, 0.1f);    // frustumParams[2]
    PutF32(g_rawEngineVp0, 0x58, 500.0f);  // frustumParams[3]

    // Camera scatter input state at +0x60..+0x187 (0x128 bytes).
    uint8_t* cs = g_rawEngineVp0 + 0x60;
    PutF32(cs, 0x00, 0.0f);   // scatter origin X
    PutF32(cs, 0x04, 50.0f);  // scatter origin Y
    PutF32(cs, 0x08, 0.0f);   // scatter origin Z
    PutF32(cs, 0x0C, 0.3f);   // s4
    PutF32(cs, 0x10, 2.0f);   // s2 factor B
    PutF32(cs, 0x14, 1.5f);   // s3
    PutF32(cs, 0x18, 0.5f);   // s0 (nearScale)
    PutF32(cs, 0x1C, 100.0f); // s1 (farScale)
    PutF32(cs, 0x20, 3.5f);   // s2 factor A -> s2 = 7.0
    PutF32(cs, 0x24, 200.0f); // s5
    PutF32(cs, 0x28, 0.01f);  // s6
    PutF32(cs, 0x2C, 400.0f); // s7
    PutF32(cs, 0x30, 0.005f); // s8
    PutF32(cs, 0x34, 0.85f);  // s12
    PutF32(cs, 0x3C, 0.02f);  // s9
    PutF32(cs, 0x40, 10.0f);  // s10
    PutF32(cs, 0x44, 300.0f); // s11
    const float rays[12] = {
        -1.0f,  1.0f, 1.0f,
         1.0f,  1.0f, 1.0f,
         0.2f,  0.3f, 1.0f,
        -0.2f, -0.3f, 1.0f,
    };
    memcpy(cs + 0x48, rays, sizeof(rays));

    for (uint32_t i = 0; i < 8; ++i)
        PutF32(g_rawEngineVp0, 0x188u + 4u * i, 10.0f + static_cast<float>(i));
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(g_rawEngineVp0, 0x1A8u + 4u * i, 20.0f + static_cast<float>(i));
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(g_rawEngineVp0, 0x1B8u + 4u * i, 30.0f + static_cast<float>(i));
    for (uint32_t i = 0; i < 4; ++i)
        PutF32(g_rawEngineVp0, 0x1C8u + 4u * i, 40.0f + static_cast<float>(i));
    PutF32(g_rawEngineVp0, 0x1D8, 0.625f);
    PutF32(g_rawEngineVp0, 0x1DC, 3.5f);

    ViewportRecordFromEngine(g_rawEngineVp0, &g_engineVp0);
}

void BuildEngineAssets()
{
    // Quad 1: 4x4 A8R8G8B8 quadrants: TL red, TR green, BL blue, BR white.
    for (int y = 0; y < 4; ++y)
        for (int x = 0; x < 4; ++x)
        {
            const int q = (x >= 2 ? 1 : 0) + (y >= 2 ? 2 : 0);
            const uint32_t cols[4] = {kArgbRed, kArgbGreen, kArgbBlue, kArgbWhite};
            g_pxQuad1[y * 4 + x] = cols[q];
        }
    InitBitmapRecord(g_bmQuad1, 0xE1000001u, g_pxQuad1, 4, 4, sizeof(g_pxQuad1), 0 /* point */, 0, 12);

    // Quad 2: 4x4 X8R8G8B8 (code 13), 3 bytes per texel B=255, G=255, R=0 (cyan) -> exercises Expand24To32.
    for (int i = 0; i < 16; ++i)
    {
        g_pxQuad2Rgb24[i * 3 + 0] = 255; // B
        g_pxQuad2Rgb24[i * 3 + 1] = 255; // G
        g_pxQuad2Rgb24[i * 3 + 2] = 0;   // R
    }
    InitBitmapRecord(g_bmQuad2, 0xE1000002u, g_pxQuad2Rgb24, 4, 4, sizeof(g_pxQuad2Rgb24), 0 /* point */, 0, 13);

    // Quad 3: format 30 embedded DDS A8R8G8B8 4x4 solid green (record w/h left 0 so ParseDds supplies them).
    WriteDdsHeader(g_ddsArgbGreen, 4, 4, 0, true);
    for (int i = 0; i < 16; ++i)
        PutU32(g_ddsArgbGreen, 128 + i * 4, kArgbGreen);
    InitBitmapRecord(g_bmQuad3, 0xE1000003u, g_ddsArgbGreen, 0, 0, sizeof(g_ddsArgbGreen), 0 /* point */, 0, 30);

    // Quad 4: format 30 embedded DDS DXT1 4x4 solid red (c0 = 0xF800 > c1 = 0x0000, 16 texel indices = 0).
    WriteDdsHeader(g_ddsDxt1Red, 4, 4, 0x31545844u /* 'DXT1' */, false);
    PutU16(g_ddsDxt1Red, 128 + 0, 0xF800u); // c0 = pure red in RGB565
    PutU16(g_ddsDxt1Red, 128 + 2, 0x0000u); // c1 = black (< c0: opaque 4-colour mode, alpha = 1)
    PutU32(g_ddsDxt1Red, 128 + 4, 0x00000000u);
    InitBitmapRecord(g_bmQuad4, 0xE1000004u, g_ddsDxt1Red, 0, 0, sizeof(g_ddsDxt1Red), 0 /* point */, 0, 30);

    // Default material's bitmap (solid yellow) & default bitmap fallback (solid blue).
    for (int i = 0; i < 16; ++i)
    {
        g_pxDefaultYellow[i] = kArgbYellow;
        g_pxDefaultBlue[i] = kArgbBlue;
        g_pxLightCookie[i] = kArgbWhite;
    }
    InitBitmapRecord(g_bmDefaultYellow, 0xE1000005u, g_pxDefaultYellow, 4, 4, sizeof(g_pxDefaultYellow), 0, 0, 12);
    InitBitmapRecord(g_bmDefaultBlue, 0xE1000006u, g_pxDefaultBlue, 4, 4, sizeof(g_pxDefaultBlue), 0, 0, 12);
    InitBitmapRecord(g_bmLightCookie, 0xE1000008u, g_pxLightCookie, 4, 4, sizeof(g_pxLightCookie), 0, 0, 12);

    // 32x16 A8R8G8B8 font sheet: glyph 'A' filled block [0..16, 0..16] white, glyph 'B' filled block [16..32, 0..16] white.
    for (int y = 0; y < 16; ++y)
        for (int x = 0; x < 32; ++x)
            g_pxFontSheet[y * 32 + x] = kArgbWhite;
    InitBitmapRecord(g_bmFont, 0xE1000007u, g_pxFontSheet, 32, 16, sizeof(g_pxFontSheet), 0 /* point */, 0, 12);

    // Register engine handles.
    for (HandleEntry& e : g_handleTable)
        e = HandleEntry();
    g_hQuad1 = RegisterHandle(1, 0x11, g_bmQuad1);
    g_hQuad2 = RegisterHandle(2, 0x22, g_bmQuad2);
    g_hQuad3 = RegisterHandle(3, 0x33, g_bmQuad3);
    g_hQuad4 = RegisterHandle(4, 0x44, g_bmQuad4);
    g_hDefaultYellow = RegisterHandle(5, 0x55, g_bmDefaultYellow);
    g_hFont = RegisterHandle(6, 0x66, g_bmFont);
    g_hLightCookieBm = RegisterHandle(7, 0x77, g_bmLightCookie);
    g_hLightCookieMat = RegisterHandle(8, 0x88, g_objLightCookieMat);
    g_hCamera = RegisterHandle(10, 0xA1, g_camObj);
    g_hRenderedObj = RegisterHandle(11, 0xB2, g_matDefaultYellow);
    g_hFontMat = RegisterHandle(12, 0xC3, g_matFont);
    g_hM4Font = RegisterHandle(13, 0xD4, g_m4FontRecord);
    // Entry 1 has tag 0x11; tag 0xEE is stale and must resolve to nullptr.
    g_hStale = MakeHandle(1, 0xEE);

    InitMaterialRecord(g_matQuad1, g_hQuad1);
    InitMaterialRecord(g_matQuad2, g_hQuad2);
    InitMaterialRecord(g_matQuad3, g_hQuad3);
    InitMaterialRecord(g_matQuad4, g_hQuad4);
    InitMaterialRecord(g_matDefaultYellow, g_hDefaultYellow);
    InitMaterialRecord(g_matStale, g_hStale);
    InitMaterialRecord(g_matFont, g_hFont);
    InitMaterialRecord(g_objLightCookieMat, g_hLightCookieBm);

    memset(g_glyphs, 0, sizeof(g_glyphs));
    g_glyphs['A'] = {0.0f, 0.0f, 0.5f, 1.0f, 48.0f, 48.0f, 1, {0, 0, 0}};
    g_glyphs['B'] = {0.5f, 0.0f, 1.0f, 1.0f, 48.0f, 48.0f, 1, {0, 0, 0}};
    g_glyphs[' '] = {0.0f, 0.0f, 0.0f, 0.0f, 24.0f, 48.0f, 0, {0, 0, 0}};

    // Synthetic M4Font (0x00851ED0): +0x00 material handle, +0x04 256 FontGlyph entries.
    PutU32(g_m4FontRecord, 0x00, g_hFontMat);
    memcpy(g_m4FontRecord + 0x04, g_glyphs, sizeof(g_glyphs));

    BuildEngineCameraAndViewport();
}

// ---- 4. CPU verification steps --------------------------------------------------------------------------------------
bool CheckHandleResolver()
{
    SetEngineHandleResolver(ResolveEngineHandleCb);
    ResetHandleTrace();

    const void* okPtr = ResolveEngineHandleCb(g_hQuad1);
    const void* stalePtr = ResolveEngineHandleCb(g_hStale);
    const void* oobPtr = ResolveEngineHandleCb(MakeHandle(63, 0x99));
    const void* zeroTagPtr = ResolveEngineHandleCb(MakeHandle(1, 0x00));
    const bool ok = (okPtr == g_bmQuad1) && (stalePtr == nullptr) && (oobPtr == nullptr) && (zeroTagPtr == nullptr) &&
                    (g_resolveCalls == 4) && (g_resolveHits == 1) && (g_resolveMisses == 3);
    LOG("STEP 2 %s: handle resolver valid=%p (want %p) stale=%p oob=%p zeroTag=%p hits=%u misses=%u\n",
        ok ? "PASS" : "FAIL", okPtr, (void*)g_bmQuad1, stalePtr, oobPtr, zeroTagPtr, (unsigned)g_resolveHits,
        (unsigned)g_resolveMisses);
    return ok;
}

bool Near(float a, float b, float eps = 1e-4f) { return fabsf(a - b) <= eps; }

bool CheckObjectMatrixEx(Renderer* r)
{
    // Configure full-screen viewport 0 first so state block 0 has valid 2D half-size / centre (+0x10..+0x24).
    ViewportRecord vr = {};
    vr.x = 0;
    vr.y = 0;
    vr.w = 960;
    vr.h = 544;
    SetViewportRecord(0, vr);
    r->SetupViewport(0, 0.0f);

    // Populate camera world position at state block 0 +0x30..+0x38.
    uint8_t* b0 = static_cast<uint8_t*>(r->AcquireStateBlock(0));
    if (!b0)
    {
        LOG("STEP 3 FAIL: AcquireStateBlock(0) returned null\n");
        return false;
    }
    PutF32(b0, 0x30, 10.0f);
    PutF32(b0, 0x34, 20.0f);
    PutF32(b0, 0x38, 30.0f);

    // View matrix with camera origin (1, 2, 3); object matrix with translation (11, 22, 33).
    Mat4 view = {};
    view.m[0] = view.m[5] = view.m[10] = view.m[15] = 1.0f;
    view.m[12] = 1.0f;
    view.m[13] = 2.0f;
    view.m[14] = 3.0f;
    r->SetViewMatrix(view);

    Mat4 obj = {};
    obj.m[0] = obj.m[5] = obj.m[10] = obj.m[15] = 1.0f;
    obj.m[12] = 11.0f;
    obj.m[13] = 22.0f;
    obj.m[14] = 33.0f;

    // Sentinel at block 12 +0x50..+0x5C: SetObjectMatrix (extra = null) must leave it untouched.
    uint8_t* b12Init = static_cast<uint8_t*>(r->AcquireStateBlock(12));
    for (uint32_t off = 0x50; off <= 0x5C; off += 4)
        PutF32(b12Init, off, -99.0f);
    r->SetObjectMatrix(obj);
    const uint8_t* b12AfterPlain = static_cast<const uint8_t*>(r->AcquireStateBlock(12));
    const bool untouched = Near(GetF32(b12AfterPlain, 0x50), -99.0f) && Near(GetF32(b12AfterPlain, 0x5C), -99.0f);

    // Extra matrix:
    //   x' = 2*10 + 0*20 + 1*30 + 5     = 55
    //   y' = 0.5*10 + 3*20 + (-2)*30 - 7 = -2
    //   z' = (-1)*10 + 0.25*20 + 4*30 + 9 = 124
    //   w' = 1
    const Mat4 extra = {{
        2.0f, 0.5f, -1.0f, 0.0f,
        0.0f, 3.0f,  0.25f, 0.0f,
        1.0f, -2.0f, 4.0f, 0.0f,
        5.0f, -7.0f, 9.0f, 1.0f,
    }};
    r->SetObjectMatrixEx(obj, &extra); // calls the 32-bit convenience pointer overload on Renderer

    const uint8_t* b12 = static_cast<const uint8_t*>(r->AcquireStateBlock(12));
    const float rx = GetF32(b12, 0x50);
    const float ry = GetF32(b12, 0x54);
    const float rz = GetF32(b12, 0x58);
    const float rw = GetF32(b12, 0x5C);
    const float tx = GetF32(b12, 0x1C); // camera-relative x: 11 - 1 = 10
    const float ty = GetF32(b12, 0x2C); // camera-relative y: 22 - 2 = 20
    const float tz = GetF32(b12, 0x3C); // camera-relative z: 33 - 3 = 30

    const bool ok = untouched && Near(rx, 55.0f) && Near(ry, -2.0f) && Near(rz, 124.0f) && Near(rw, 1.0f) &&
                    Near(tx, 10.0f) && Near(ty, 20.0f) && Near(tz, 30.0f);
    LOG("STEP 3 %s: SetObjectMatrixEx(&extra) -> b12+0x50=(%.2f, %.2f, %.2f, %.2f) want (55, -2, 124, 1), camRel=(%.1f, %.1f, %.1f)\n",
        ok ? "PASS" : "FAIL", rx, ry, rz, rw, tx, ty, tz);
    return ok;
}

bool CheckLightCookies(Renderer* r)
{
    static uint8_t lightSet[0x3084];
    static uint8_t lightObj[0x60];
    static uint8_t lightHolder[0x70];
    static uint8_t lightData[0x140];
    memset(lightSet, 0, sizeof(lightSet));
    memset(lightObj, 0, sizeof(lightObj));
    memset(lightHolder, 0, sizeof(lightHolder));
    memset(lightData, 0, sizeof(lightData));

    // 1-light set: lightSet +0x3070 = 1, +0x3078 -> lightObj -> +0x4C -> lightHolder -> +0x60 -> lightData.
    PutI32(lightSet, 0x3070, 1);
    PutU32(lightSet, 0x3078, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightObj)));
    PutF32(lightObj, 0x10, 4.0f);
    PutF32(lightObj, 0x14, 5.0f);
    PutF32(lightObj, 0x18, 6.0f);
    PutU32(lightObj, 0x4C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightHolder)));
    PutU32(lightHolder, 0x60, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightData)));
    PutF32(lightData, 0xFC, 0.25f);
    PutF32(lightData, 0x100, 0.5f);
    PutF32(lightData, 0x104, 0.75f);
    // Light cookie chain: lightData +0x134 holds h1 -> g_objLightCookieMat (+0x9C holds h2 -> g_bmLightCookie).
    PutU32(lightData, 0x134, g_hLightCookieMat);

    ResetHandleTrace();
    r->SetLights(reinterpret_cast<const EngineObject*>(lightSet));

    const uint8_t* b23 = static_cast<const uint8_t*>(r->AcquireStateBlock(23));
    const uint8_t* b24 = static_cast<const uint8_t*>(r->AcquireStateBlock(24));
    const bool validChain = (g_resolveCalls == 2) && (g_resolveHits == 2) && (g_traceCount == 2) &&
                            (g_traceHandles[0] == g_hLightCookieMat) && (g_traceResults[0] == g_objLightCookieMat) &&
                            (g_traceHandles[1] == g_hLightCookieBm) && (g_traceResults[1] == g_bmLightCookie) &&
                            Near(GetF32(b23, 0x10), 4.0f) && Near(GetF32(b23, 0x30), 0.25f) &&
                            Near(GetF32(b24, 0x24), 1.0f);

    // Stale h1 at lightData +0x134: stops after 1 failed lookup without reading +0x9C.
    PutU32(lightData, 0x134, g_hStale);
    ResetHandleTrace();
    r->SetLights(reinterpret_cast<const EngineObject*>(lightSet));
    const bool staleChain = (g_resolveCalls == 1) && (g_resolveMisses == 1) && (g_traceResults[0] == nullptr);

    r->SetLights(nullptr);
    const bool ok = validChain && staleChain;
    LOG("STEP 4 %s: SetLights cookie chain valid=%d (2 lookups: 0x%X->%p, 0x%X->%p) staleStop=%d\n",
        ok ? "PASS" : "FAIL", (int)validChain, (unsigned)g_hLightCookieMat, (void*)g_objLightCookieMat,
        (unsigned)g_hLightCookieBm, (void*)g_bmLightCookie, (int)staleChain);
    return ok;
}

bool CheckGameNameTable()
{
    using namespace gameshader;
    const uint32_t count = UniformEntryCount();
    uint32_t unmapped = 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const UniformEntry* e = UniformEntryAt(i);
        if (!e || e->status == UniformStatus::Unmapped)
            ++unmapped;
    }
    const char* const mustMapped[] = {
        "gViewRotMatrix", "gESMSettings", "gToneMapping", "gHDRSettings", "gBloom", "gBlueShift",
        "gTintLerp", "gGlobalWetness", "gMotionBlurSettings0", "gMotionBlurSettings1", "gAlphaTest",
    };
    bool ok = (count >= 60) && (unmapped == 0);
    for (const char* nm : mustMapped)
    {
        const UniformEntry* e = FindUniformEntry(nm);
        if (!e || e->status != UniformStatus::Mapped)
            ok = false;
    }
    const UniformEntry* o3 = FindUniformEntry("gOmni3.Pos");
    const UniformEntry* o4 = FindUniformEntry("gOmni4.Color");
    if (!o3 || o3->status != UniformStatus::MappedNoData || !o4 || o4->status != UniformStatus::MappedNoData)
        ok = false;

    const char* const mustSamplers[] = {
        "sDiffuse", "sEnvmap", "sOcclusion", "sNormal", "sSpecular", "sNormalLocal", "sDirt", "sAddNormalLocal",
        "sScreenCopy", "sShrinkedScreenCopy", "sRadiosityMap", "sRenderTarget", "sShadowMap", "sDiffuseShadowMap",
        "sGlobalCube", "sZBuffer", "sGBuffer0", "sLightBuffer", "sProjSpotMap0", "sProjSpotMap1", "sProjSpotMap2",
        "sProjSpotMap3", "sProjSpotMap4", "sBumpMap0", "sBumpMap1", "sBumpMap2", "s0", "s4", "sBlendScreenMap",
    };
    for (const char* s : mustSamplers)
        if (SamplerInput(s)[0] == '\0')
            ok = false;
    if (strcmp(kTextureInputs[1].name, "sEnvmap") != 0 || strcmp(kTextureInputs[10].name, "sRadiosityMap") != 0 ||
        strcmp(kTextureInputs[12].name, "sShadowMap") != 0 || kTextureInputs[15].name[0] != '\0')
        ok = false;

    LOG("STEP 5 %s: 0x00875DB0 name table entries=%u unmapped=%u samplers+kTextureInputs verified\n",
        ok ? "PASS" : "FAIL", (unsigned)count, (unsigned)unmapped);
    return ok;
}

bool CheckSlabSubAllocator(Renderer* r)
{
    FlushReleasedTextures();
    FuelgxMemoryStats base = {};
    fuelgx_get_memory_stats(&base);

    uint32_t px8x8[64];
    for (uint32_t i = 0; i < 64u; ++i)
        px8x8[i] = kArgbWhite;

    TextureCreateDesc desc = {};
    desc.engineFormat = 12; // A8R8G8B8 (8x8 linear -> 256 B per slice, 4096 B aligned)
    desc.width = 8;
    desc.height = 8;
    desc.mipCount = 1;
    desc.pixels = px8x8;

    uint16_t slots[32] = {};
    bool ok = true;
    for (int i = 0; i < 32; ++i)
    {
        slots[i] = CreateTextureSlot(desc);
        if (slots[i] == kNoTextureSlot || !IsTextureSlotValid(slots[i]))
            ok = false;
    }

    FuelgxMemoryStats after32 = {};
    fuelgx_get_memory_stats(&after32);
    const unsigned lpddrBlockDelta =
        (after32.lpddrLiveBlocks >= base.lpddrLiveBlocks) ? (after32.lpddrLiveBlocks - base.lpddrLiveBlocks) : 999u;
    const unsigned lpddrSliceDelta =
        (after32.lpddrLiveSlices >= base.lpddrLiveSlices) ? (after32.lpddrLiveSlices - base.lpddrLiveSlices) : 0u;
    const unsigned lpddrBytesDelta =
        (after32.lpddrLiveSliceBytes >= base.lpddrLiveSliceBytes)
            ? (after32.lpddrLiveSliceBytes - base.lpddrLiveSliceBytes)
            : 0u;
    if (lpddrBlockDelta > 2u || lpddrSliceDelta != 32u || lpddrBytesDelta != 32u * 256u ||
        after32.lpddrLiveBytes != base.lpddrLiveBytes + 32u * 256u)
        ok = false;

    for (int i = 0; i < 32; ++i)
        r->ReleaseTextureSlot(slots[i]);
    FlushReleasedTextures();

    FuelgxMemoryStats afterFree1 = {};
    fuelgx_get_memory_stats(&afterFree1);
    if (afterFree1.lpddrLiveSlices != base.lpddrLiveSlices ||
        afterFree1.lpddrLiveSliceBytes != base.lpddrLiveSliceBytes ||
        afterFree1.lpddrLiveBytes != base.lpddrLiveBytes)
        ok = false;

    // Also verify CDRAM 2 MiB slab sub-allocation (8 x 64 KiB slices in <= 1 new CDRAM kernel memblock) + VB RW pool
    // + second 32-texture pass after free-list coalescing.
    void* cdPtrs[8] = {};
    SceUID cdUids[8] = {};
    for (int i = 0; i < 8; ++i)
    {
        cdPtrs[i] = fuelgx_gpu_alloc(FUELGX_MEM_CDRAM, 64u * 1024u, 4096u, SCE_GXM_MEMORY_ATTRIB_RW, &cdUids[i]);
        if (!cdPtrs[i] || cdUids[i] < 0)
            ok = false;
    }
    VertexBuffer* vbs[4] = {};
    for (int i = 0; i < 4; ++i)
    {
        vbs[i] = r->CreateVertexBuffer(512u, BufferPoolManaged);
        if (!vbs[i])
            ok = false;
    }
    FuelgxMemoryStats afterCdram = {};
    fuelgx_get_memory_stats(&afterCdram);
    const unsigned cdramBlockDelta =
        (afterCdram.cdramLiveBlocks >= base.cdramLiveBlocks) ? (afterCdram.cdramLiveBlocks - base.cdramLiveBlocks) : 99u;
    if (cdramBlockDelta > 1u || afterCdram.cdramLiveSlices != base.cdramLiveSlices + 8u ||
        afterCdram.cdramLiveSliceBytes != base.cdramLiveSliceBytes + 8u * 64u * 1024u)
        ok = false;

    for (int i = 0; i < 8; ++i)
        fuelgx_gpu_free(cdPtrs[i], cdUids[i], 1);
    for (int i = 0; i < 4; ++i)
        r->DestroyVertexBuffer(vbs[i]);

    // Second pass of 32 x 8x8 textures reuses coalesced slab spans with 0 extra kernel blocks.
    for (int i = 0; i < 32; ++i)
    {
        slots[i] = CreateTextureSlot(desc);
        if (slots[i] == kNoTextureSlot)
            ok = false;
    }
    for (int i = 0; i < 32; ++i)
        r->ReleaseTextureSlot(slots[i]);
    FlushReleasedTextures();

    FuelgxMemoryStats afterFree2 = {};
    fuelgx_get_memory_stats(&afterFree2);
    if (afterFree2.lpddrLiveBytes != base.lpddrLiveBytes ||
        afterFree2.lpddrLiveSliceBytes != base.lpddrLiveSliceBytes ||
        afterFree2.lpddrLiveSlices != base.lpddrLiveSlices ||
        afterFree2.cdramLiveBytes != base.cdramLiveBytes ||
        afterFree2.cdramLiveSliceBytes != base.cdramLiveSliceBytes ||
        afterFree2.cdramLiveBlocks != base.cdramLiveBlocks)
        ok = false;

    LOG("STEP 6 %s: slab sub-allocator 32x8x8 tex lpddrBlkDelta=%u (<=2) sliceDelta=+%u (+%u B) cdramBlkDelta=%u reclaimed=1\n",
        ok ? "PASS" : "FAIL", lpddrBlockDelta, lpddrSliceDelta, lpddrBytesDelta, cdramBlockDelta);
    return ok;
}

bool CheckCameraSetupViewport(Renderer* r)
{
    SetViewportRecord(0, g_engineVp0);
    r->SetupViewport(0, 1.0f / 30.0f);

    const uint8_t* b0 = static_cast<const uint8_t*>(r->AcquireStateBlock(0));
    const uint8_t* b2 = static_cast<const uint8_t*>(r->AcquireStateBlock(2));
    const uint8_t* b3 = static_cast<const uint8_t*>(r->AcquireStateBlock(3));
    const uint8_t* b4 = static_cast<const uint8_t*>(r->AcquireStateBlock(4));
    const uint8_t* b32 = static_cast<const uint8_t*>(r->AcquireStateBlock(32));
    if (!b0 || !b2 || !b3 || !b4 || !b32)
    {
        LOG("STEP 7 FAIL: state blocks missing after camera SetupViewport\n");
        return false;
    }

    // Slot 0: 2D half/centre + camera world pos (-20, 5, 10, 1), up (0, 1, 0, 1), -right (0, 0, -1, 1).
    const bool ok0 = Near(GetF32(b0, 0x10), 480.0f) && Near(GetF32(b0, 0x14), -272.0f) &&
                     Near(GetF32(b0, 0x30), -20.0f) && Near(GetF32(b0, 0x34), 5.0f) && Near(GetF32(b0, 0x38), 10.0f) &&
                     Near(GetF32(b0, 0x3C), 1.0f) && Near(GetF32(b0, 0x40), 0.0f) && Near(GetF32(b0, 0x44), 1.0f) &&
                     Near(GetF32(b0, 0x50), 0.0f) && Near(GetF32(b0, 0x58), -1.0f) && Near(GetF32(b0, 0x5C), 1.0f);

    // Slot 2 (view): rotation rows (0,0,-1), (0,1,0), (1,0,0) and camera origin (-20, 5, 10, 0) at +0x50.
    const bool ok2 = Near(GetF32(b2, 0x18), -1.0f) && Near(GetF32(b2, 0x24), 1.0f) && Near(GetF32(b2, 0x30), 1.0f) &&
                     Near(GetF32(b2, 0x50), -20.0f) && Near(GetF32(b2, 0x54), 5.0f) && Near(GetF32(b2, 0x58), 10.0f);

    // Slot 3 (transposed D3D projection): P11 = 1, P22 = 1, P33 = 500 / (500 - 0.099), P43 = -P33 * 0.099, P34 = 1.
    const float q = 500.0f / (500.0f - 0.099f);
    const bool ok3 = Near(GetF32(b3, 0x10), 1.0f) && Near(GetF32(b3, 0x24), 1.0f) && Near(GetF32(b3, 0x38), q) &&
                     Near(GetF32(b3, 0x3C), -q * 0.099f) && Near(GetF32(b3, 0x48), 1.0f);

    // Slot 4 (ScatterConstant_Z, 11 vec4s at +0x10..+0xBF; copied from cameraState + 0x78).
    const float u = GetF32(b4, 0x10);
    const bool ok4 = (u >= 0.1f - 1e-5f && u <= 1.0f + 1e-5f) && Near(GetF32(b4, 0x14), 10.0f) &&
                     Near(GetF32(b4, 0x18), u * 4.0f) &&
                     Near(GetF32(b4, 0x20), static_cast<float>(1.0 / log(2.0))) && Near(GetF32(b4, 0x30), 1.5f) &&
                     Near(GetF32(b4, 0x34), 7.0f) && Near(GetF32(b4, 0x9C), 100000.0f, 1.0f) &&
                     Near(GetF32(b4, 0xA0), 0.7f) && Near(GetF32(b4, 0xBC), 0.85f);

    // Slot 32 (ThreadViewportConstant_Z): tone/blue/bloom/HDR(pow(0.94, 1))/tint/wetness/rect/renderedObj.
    const void* renderedPtr = nullptr;
    memcpy(&renderedPtr, b32 + 0x8C, sizeof(renderedPtr));
    const bool ok32 = Near(GetF32(b32, 0x10), 30.0f) && Near(GetF32(b32, 0x20), 40.0f) &&
                      Near(GetF32(b32, 0x30), 10.0f) && Near(GetF32(b32, 0x40), 0.94f) &&
                      Near(GetF32(b32, 0x50), 20.0f) && Near(GetF32(b32, 0x60), 0.625f) &&
                      (GetI32(b32, 0x78) == 960) && (GetI32(b32, 0x7C) == 544) &&
                      (renderedPtr == g_matDefaultYellow);

    // No-camera engine viewport on slot 2 installs the original's default projection, then restore viewport 0.
    ViewportRecord vpNoCam = g_engineVp0;
    vpNoCam.targetHandle = g_hStale;
    SetViewportRecord(2, vpNoCam);
    r->SetupViewport(2, 1.0f / 30.0f);
    const uint8_t* b3NoCam = static_cast<const uint8_t*>(r->AcquireStateBlock(3));
    const bool okNoCam = Near(GetF32(b3NoCam, 0x38), 1.00049019f) && Near(GetF32(b3NoCam, 0x3C), -0.0490240231f);
    r->SetupViewport(0, 1.0f / 30.0f);

    const bool ok = ok0 && ok2 && ok3 && ok4 && ok32 && okNoCam;
    LOG("STEP 7 %s: camera SetupViewport slot0=%d slot2=%d slot3=%d slot4=%d(u=%.3f) slot32=%d noCamProj=%d\n",
        ok ? "PASS" : "FAIL", (int)ok0, (int)ok2, (int)ok3, (int)ok4, u, (int)ok32, (int)okNoCam);
    return ok;
}

bool CheckBoundedVirtuals(Renderer* r)
{
    // 1. Virtual16 + SetRendererFrustumParams + SetupViewport sync (0x00651770 updates [0,1,3,4], keeps [2]).
    gxm::SetRendererFrustumParams(9.0f, 8.0f, 3.33f, 7.0f, 6.0f);
    r->SetupViewport(0, 1.0f / 30.0f);
    float f0 = 0, f1 = 0, f2 = 0, f3 = 0, f4 = 0;
    r->Virtual16(&f0, &f1, &f2, &f3, &f4);
    bool ok16 = Near(f0, 1.25f) && Near(f1, -0.75f) && Near(f2, 3.33f) && Near(f3, 0.1f) && Near(f4, 500.0f);
    gxm::SetRendererFrustumParams(2.0f, 4.0f, 6.0f, 8.0f, 10.0f);
    r->Virtual16(&f0, &f1, nullptr, &f3, nullptr);
    ok16 = ok16 && Near(f0, 2.0f) && Near(f1, -4.0f) && Near(f3, 8.0f);

    // 2. Virtual17: live camera handle on viewport 0 -> true; stale handle on viewport 2 & OOB -> false, outputs untouched.
    float a0 = 0, a1 = 0, a2 = 0, a3 = 0, a4 = 0;
    const bool hit17 = r->Virtual17(0, &a0, &a1, &a2, &a3, &a4);
    float s0 = -77.0f, s1 = -77.0f, s2 = -77.0f, s3 = -77.0f, s4 = -77.0f;
    const bool missStale = r->Virtual17(2, &s0, &s1, &s2, &s3, &s4);
    const bool missOob = r->Virtual17(-1, &s0, &s1, &s2, &s3, &s4) ||
                         r->Virtual17(kViewportCount, &s0, &s1, &s2, &s3, &s4);
    const bool ok17 = hit17 && Near(a0, 1.25f) && Near(a1, -0.75f) && Near(a2, 1.0f) && Near(a3, 0.1f) &&
                      Near(a4, 500.0f) && !missStale && !missOob && Near(s0, -77.0f) && Near(s2, -77.0f) &&
                      Near(s4, -77.0f);

    // 3. Virtual8(dt): updates active engine viewport 0 (pow(0.94, 2) = 0.8836), skips disabled viewport 1 (0x200000).
    ViewportRecord vpDisabled = g_engineVp0;
    vpDisabled.flags = 0x200000u;
    vpDisabled.block1B8[0] = 999.0f;
    SetViewportRecord(1, vpDisabled);
    ViewportRecord vpPlain = {};
    SetViewportRecord(2, vpPlain);
    r->Virtual8(2.0f / 30.0f);
    const uint8_t* b32After8 = static_cast<const uint8_t*>(r->AcquireStateBlock(32));
    const bool ok8 = Near(GetF32(b32After8, 0x10), 30.0f) && Near(GetF32(b32After8, 0x40), powf(0.94f, 2.0f));
    SetViewportRecord(1, vpPlain);

    // 4. Virtual35(m, v): writes Transpose4(m) and {v, 0} (or zeros when v is null) to slot 2.
    Mat4 m35 = {};
    for (int i = 0; i < 16; ++i)
        m35.m[i] = static_cast<float>(i + 1);
    const Vec3f v35 = {7.5f, -8.5f, 9.5f};
    r->Virtual35(m35, &v35);
    const uint8_t* b2After35 = static_cast<const uint8_t*>(r->AcquireStateBlock(2));
    bool ok35 = Near(GetF32(b2After35, 0x14), 5.0f) && Near(GetF32(b2After35, 0x20), 2.0f) &&
                Near(GetF32(b2After35, 0x50), 7.5f) && Near(GetF32(b2After35, 0x54), -8.5f) &&
                Near(GetF32(b2After35, 0x58), 9.5f) && Near(GetF32(b2After35, 0x5C), 0.0f);
    r->Virtual35(m35, nullptr);
    b2After35 = static_cast<const uint8_t*>(r->AcquireStateBlock(2));
    ok35 = ok35 && Near(GetF32(b2After35, 0x50), 0.0f) && Near(GetF32(b2After35, 0x58), 0.0f);
    r->SetupViewport(0, 1.0f / 30.0f); // restore viewport 0's camera view matrix in slot 2

    // 5. Virtual38(lightSet): populates omni slot 23, directional/sky slot 14, fog slot 15, and special bitmaps 2 & 3.
    static uint8_t lightSet[0x3084];
    static uint8_t lightObj[0x60];
    static uint8_t lightHolder[0x70];
    static uint8_t lightData[0x140];
    static uint8_t obj124[0xE0];
    static uint8_t obj128[0x50];
    static uint8_t obj12C[0x48];
    static uint8_t obj134[0x60];
    memset(lightSet, 0, sizeof(lightSet));
    memset(lightObj, 0, sizeof(lightObj));
    memset(lightHolder, 0, sizeof(lightHolder));
    memset(lightData, 0, sizeof(lightData));
    memset(obj124, 0, sizeof(obj124));
    memset(obj128, 0, sizeof(obj128));
    memset(obj12C, 0, sizeof(obj12C));
    memset(obj134, 0, sizeof(obj134));

    PutI32(lightSet, 0x3070, 1);
    PutU32(lightSet, 0x3078, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightObj)));
    PutF32(lightObj, 0x10, 4.0f);
    PutU32(lightObj, 0x4C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightHolder)));
    PutU32(lightHolder, 0x60, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(lightData)));
    PutF32(lightData, 0xFC, 0.25f);
    PutU32(lightData, 0x134, g_hLightCookieMat);

    // Quaternion q = (0, sin(45 deg), 0, cos(45 deg)): conjugate rotation maps (1, 0, 0) -> (0, 0, 1).
    const float s45 = 0.70710678f;
    PutF32(obj124, 0x10, 0.0f);
    PutF32(obj124, 0x14, s45);
    PutF32(obj124, 0x18, 0.0f);
    PutF32(obj124, 0x1C, s45);
    PutU32(obj124, 0x94, 1u);
    PutU32(obj124, 0xB8, 0x11112222u);
    PutU32(obj124, 0xBC, 0x33334444u);
    PutF32(obj124, 0xC0, 0.65f);

    PutF32(obj128, 0x10, 1.0f); // dir X -> rotated to +Z
    PutF32(obj128, 0x1C, 0.9f); // sun R
    PutF32(obj128, 0x20, 0.8f); // sun G
    PutF32(obj128, 0x24, 0.7f); // sun B
    PutF32(obj128, 0x38, 0.2f); // ambient R
    PutF32(obj128, 0x3C, 0.3f); // ambient G
    PutF32(obj128, 0x40, 0.4f); // ambient B
    PutF32(obj128, 0x44, 0.55f);

    PutF32(obj12C, 0x14, 1.0f); // sky dir (0, 1, 0) -> invariant around Y
    PutF32(obj12C, 0x1C, 0.4f); // sky colour R
    PutF32(obj12C, 0x20, 0.6f); // sky colour G
    PutF32(obj12C, 0x24, 0.9f); // sky colour B
    PutF32(obj12C, 0x38, 0.1f); // sky ambient R

    // Fog plane transform at obj134 + 0x10: row 1 = (0, 2, 0, 0), row 3 = (0, 10, 0, 1) -> ny = 0.5, nw = -5.0.
    PutF32(obj134, 0x10 + 0, 1.0f);
    PutF32(obj134, 0x10 + 20, 2.0f);
    PutF32(obj134, 0x10 + 40, 1.0f);
    PutF32(obj134, 0x10 + 52, 10.0f);
    PutF32(obj134, 0x10 + 60, 1.0f);
    PutF32(obj134, 0x50, 0.5f);
    PutF32(obj134, 0x54, 0.6f);
    PutF32(obj134, 0x58, 0.7f);
    obj134[0x5C] = 1u;

    PutU32(lightSet, 0x110, 0u);
    PutU32(lightSet, 0x124, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj124)));
    PutU32(lightSet, 0x128, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj128)));
    PutU32(lightSet, 0x12C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj12C)));
    PutU32(lightSet, 0x134, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(obj134)));
    PutF32(lightSet, 0x160, 0.8f);

    r->Virtual38(reinterpret_cast<const EngineObject*>(lightSet));
    const uint8_t* b14 = static_cast<const uint8_t*>(r->AcquireStateBlock(14));
    const uint8_t* b15 = static_cast<const uint8_t*>(r->AcquireStateBlock(15));
    const uint8_t* b23 = static_cast<const uint8_t*>(r->AcquireStateBlock(23));
    const bool ok38 = Near(GetF32(b23, 0x10), 4.0f) && Near(GetF32(b23, 0x30), 0.25f) &&
                      Near(GetF32(b14, 0x10), 1.0f) && Near(GetF32(b14, 0x1C), 0.8f) &&
                      Near(GetF32(b14, 0x20), 0.0f) && Near(GetF32(b14, 0x28), 1.0f) &&
                      Near(GetF32(b14, 0x30), 0.2f) && Near(GetF32(b14, 0x3C), 0.65f) &&
                      Near(GetF32(b14, 0x40), 0.9f) && Near(GetF32(b14, 0x54), 1.0f) &&
                      Near(GetF32(b14, 0x60), 0.4f) && Near(GetF32(b14, 0x6C), 0.55f) &&
                      Near(GetF32(b14, 0x70), 0.1f) &&
                      Near(GetF32(b15, 0x14), 0.5f) && Near(GetF32(b15, 0x1C), -5.0f) &&
                      Near(GetF32(b15, 0x20), 0.5f) && Near(GetF32(b15, 0x2C), 1.0f) &&
                      (CurrentQueueItem().specialBitmap(2) == 0x11112222u) &&
                      (CurrentQueueItem().specialBitmap(3) == 0x33334444u);
    CurrentQueueItem().setSpecialBitmap(2, 0);
    CurrentQueueItem().setSpecialBitmap(3, 0);
    r->SetLights(nullptr);

    // 6. Virtual77: M4Font handle resolution + built-in 8x8 ASCII fallback installation with 0 stubs.
    SetFont(nullptr, nullptr);
    gxm::SetDebugFontHandle(g_hM4Font);
    r->Virtual77();
    gxm::SetDebugFontHandle(0);
    SetFont(nullptr, nullptr);
    r->Virtual77();

    unsigned stubFuncs = 0, stubCalls = 0;
    GetStubTotals(&stubFuncs, &stubCalls);
    const bool ok77 = (stubFuncs == 0) && (stubCalls == 0);

    const bool ok = ok8 && ok16 && ok17 && ok35 && ok38 && ok77;
    LOG("STEP 8 %s: bounded virtuals v8=%d v16=%d v17=%d v35=%d v38=%d v77=%d stubs=%u/%u\n",
        ok ? "PASS" : "FAIL", (int)ok8, (int)ok16, (int)ok17, (int)ok35, (int)ok38, (int)ok77, stubFuncs, stubCalls);
    return ok;
}

// ---- 5. Queued 2D + camera-driven 3D scene & probes -----------------------------------------------------------------
struct Probe
{
    int x, y;
    const char* want;
    const char* label;
};

const Probe kProbes[] = {
    // Quad 1 (40,40)-(160,160): format 12 A8R8G8B8 4x4 quadrants, point filter (+0x20 bit 0x04 clear)
    { 70,  70, "red",     "q1_a8r8g8b8_tl_red"},
    {130,  70, "green",   "q1_a8r8g8b8_tr_green"},
    { 70, 130, "blue",    "q1_a8r8g8b8_bl_blue"},
    {130, 130, "white",   "q1_a8r8g8b8_br_white"},
    { 96,  70, "red",     "q1_point_filter_4px_left_of_edge"},
    {104,  70, "green",   "q1_point_filter_4px_right_of_edge"},
    // Quad 2 (200,40)-(320,160): format 13 X8R8G8B8 24-bit B,G,R -> Expand24To32, cyan
    {260, 100, "cyan",    "q2_x8r8g8b8_24bit_expand_cyan"},
    // Quad 3 (360,40)-(480,160): format 30 embedded DDS A8R8G8B8 4x4, green
    {420, 100, "green",   "q3_dds_a8r8g8b8_green"},
    // Quad 4 (520,40)-(640,160): format 30 embedded DDS DXT1 4x4 swizzled block, red
    {580, 100, "red",     "q4_dds_dxt1_swizzled_red"},
    // Quad 5 (40,220)-(160,340): SetMaterial(nullptr) -> defaultMaterial (yellow)
    {100, 280, "yellow",  "q5_null_material_default_yellow"},
    // Quad 6 (200,220)-(320,340): stale handle -> nullptr -> defaultBitmap (blue)
    {260, 280, "blue",    "q6_stale_handle_default_bitmap_blue"},
    // SetFont + DrawString at (380,240): "A ^900B" (48x48 glyphs, 24px space)
    {404, 264, "white",   "font_plain_A_white"},
    {379, 264, "clear",   "font_plain_A_left_no_outline_clear"},
    {440, 264, "clear",   "font_space_advance_clear"},
    {476, 264, "red",     "font_caret_900_B_red"},
    // DrawString at (560,240): "\xB5A" (white 48x48 glyph with 1-px black outline)
    {584, 264, "white",   "font_outlined_A_interior_white"},
    {559, 264, "black",   "font_outlined_A_left_1px_black"},
    {608, 264, "black",   "font_outlined_A_right_1px_black"},
    {584, 239, "black",   "font_outlined_A_top_1px_black"},
    {584, 288, "black",   "font_outlined_A_bottom_1px_black"},
    {557, 264, "clear",   "font_outlined_A_outside_left_clear"},
    {610, 264, "clear",   "font_outlined_A_outside_right_clear"},
    // DrawString at (660,240): "\xB5^900B" (red 48x48 glyph with 1-px black outline)
    {684, 264, "red",     "font_outlined_900_B_interior_red"},
    {659, 264, "black",   "font_outlined_900_B_left_1px_black"},
    {708, 264, "black",   "font_outlined_900_B_right_1px_black"},
    // Camera-driven SetupViewport 3D YZ-plane quad projected to (60,400)-(140,480) without manual SetView/Projection
    {100, 440, "magenta", "cam_vp_3d_quad_center_magenta"},
    { 70, 410, "magenta", "cam_vp_3d_quad_tl_magenta"},
    {130, 470, "magenta", "cam_vp_3d_quad_br_magenta"},
    { 45, 440, "clear",   "cam_vp_3d_quad_outside_left_clear"},
    {155, 440, "clear",   "cam_vp_3d_quad_outside_right_clear"},
    // Virtual77 built-in 8x8 ASCII fallback debug font at (600,420) "H ^090H" and (660,420) "\xB5H"
    {600, 421, "white",   "v77_builtin_H_stem_white"},
    {603, 421, "clear",   "v77_builtin_H_hollow_clear"},
    {619, 423, "green",   "v77_builtin_caret_090_H_crossbar_green"},
    {663, 423, "white",   "v77_builtin_outlined_H_crossbar_white"},
    {659, 423, "black",   "v77_builtin_outlined_H_left_1px_black"},
    {663, 422, "black",   "v77_builtin_outlined_H_above_bar_1px_black"},
    {657, 423, "clear",   "v77_builtin_outlined_H_outside_clear"},
    // Clear background & strip-join gaps
    { 15,  15, "clear",   "clear_top_left"},
    {180, 100, "clear",   "clear_between_q1_q2"},
    {340, 100, "clear",   "clear_between_q2_q3"},
    {500, 100, "clear",   "clear_between_q3_q4"},
    {180, 280, "clear",   "clear_between_q5_q6"},
    {480, 450, "clear",   "clear_bottom_area"},
};

void DrawQuad(Renderer* r, float x0, float y0, float x1, float y1, const Vec4f& color)
{
    const Vec2f p = {x0, y0}, q = {x1, y1};
    const float uv0[2] = {0.0f, 0.0f}, uv1[2] = {1.0f, 1.0f};
    r->DrawQuadRect(&p, &q, uv0, uv1, &color, &color, 0.5f, 0);
}

void DrawScene(Renderer* r)
{
    r->Virtual5(); // frame reset: queue lists and dynamic batch start empty
    // Apply camera-driven engine viewport 0 (no manual SetViewMatrix / SetProjectionMatrix).
    r->SetupViewport(0, 1.0f / 30.0f);

    const Vec4f clear = {0.2f, 0.2f, 0.2f, 1.0f};
    r->Clear(0, 0, 960, 544, &clear, 1.0f, 0, ClearTarget | ClearDepth | ClearStencil);

    // Under 2D x2 modulation (2 * vColor.rgb * tex.rgb), 0.5 vertex colour outputs exact 1.0 * tex.rgb.
    const Vec4f half = {0.5f, 0.5f, 0.5f, 1.0f};
    const Vec4f white = {1.0f, 1.0f, 1.0f, 1.0f};

    // Row 1: SlotForBitmap formats 12, 13 (24-bit expand), 30 (DDS A8R8G8B8), 30 (DDS DXT1).
    r->SetMaterial(AsMaterial(g_matQuad1));
    DrawQuad(r, 40.0f, 40.0f, 160.0f, 160.0f, half);

    r->SetMaterial(AsMaterial(g_matQuad2));
    DrawQuad(r, 200.0f, 40.0f, 320.0f, 160.0f, half);

    r->SetMaterial(AsMaterial(g_matQuad3));
    DrawQuad(r, 360.0f, 40.0f, 480.0f, 160.0f, half);

    r->SetMaterial(AsMaterial(g_matQuad4));
    DrawQuad(r, 520.0f, 40.0f, 640.0f, 160.0f, half);

    // Row 2: SetMaterial(nullptr) -> defaultMaterial (yellow), stale handle -> defaultBitmap (blue).
    r->SetMaterial(nullptr);
    DrawQuad(r, 40.0f, 220.0f, 160.0f, 340.0f, half);

    r->SetMaterial(AsMaterial(g_matStale));
    DrawQuad(r, 200.0f, 220.0f, 320.0f, 340.0f, half);

    // Row 2 right: custom 48x48 SetFont + DrawString through real EngineMaterial + 32x16 EngineBitmap.
    SetFont(AsMaterial(g_matFont), g_glyphs);
    const Vec2f pos1 = {380.0f, 240.0f};
    r->DrawString(&pos1, "A ^900B", &white, 0.5f, 0, 0);

    const Vec2f pos2 = {560.0f, 240.0f};
    r->DrawString(&pos2, "\xB5" "A", &white, 0.5f, 0, 0);

    const Vec2f pos3 = {660.0f, 240.0f};
    r->DrawString(&pos3, "\xB5^900B", &white, 0.5f, 0, 0);

    // Row 3 left: 3D world-space YZ-plane quad at world X = -10 (10 units in front of camera at (-20, 5, 10)
    // rotated +90 deg looking along +X), projected via SetupViewport's c[20..22] & c[25..28] to (60,400)-(140,480).
    Mat4 obj3d = {};
    obj3d.m[0] = obj3d.m[5] = obj3d.m[10] = obj3d.m[15] = 1.0f;
    obj3d.m[12] = -10.0f;
    obj3d.m[13] = -1.1764706f;
    obj3d.m[14] = 17.9166667f;
    r->SetMaterial(AsMaterial(g_matDefaultYellow)); // opaque material (flags 0x300, no blend)
    r->SetObjectMatrix(obj3d);
    const float ly = 1.4705882f, lz = 0.8333333f;
    const QuadVertexRecord quad3d[4] = {
        MakePoolRecord(0.0f, +ly, +lz, 1.0f, 0.0f, 1.0f, 1.0f), // TL ( 60, 400)
        MakePoolRecord(0.0f, +ly, -lz, 1.0f, 0.0f, 1.0f, 1.0f), // TR (140, 400)
        MakePoolRecord(0.0f, -ly, +lz, 1.0f, 0.0f, 1.0f, 1.0f), // BL ( 60, 480)
        MakePoolRecord(0.0f, -ly, -lz, 1.0f, 0.0f, 1.0f, 1.0f), // BR (140, 480)
    };
    r->DrawStripRecords(quad3d, 2, 0);

    // Row 3 right: Virtual77 built-in 8x8 ASCII fallback debug font when no engine font is installed.
    gxm::SetDebugFontHandle(0);
    SetFont(nullptr, nullptr);
    r->Virtual77();
    const Vec2f posBuiltin1 = {600.0f, 420.0f};
    r->DrawString(&posBuiltin1, "H ^090H", &white, 0.5f, 0, 0);
    const Vec2f posBuiltin2 = {660.0f, 420.0f};
    r->DrawString(&posBuiltin2, "\xB5" "H", &white, 0.5f, 0, 0);
}

bool VerifyBitmapSlotsAndStubs()
{
    uint8_t* const bitmaps[7] = {
        g_bmQuad1, g_bmQuad2, g_bmQuad3, g_bmQuad4, g_bmDefaultYellow, g_bmDefaultBlue, g_bmFont,
    };
    int16_t slots[7] = {};
    bool ok = true;
    for (int i = 0; i < 7; ++i)
    {
        slots[i] = ReadBitmapSlot(bitmaps[i]);
        if (slots[i] < 0 || !IsTextureSlotValid(static_cast<uint16_t>(slots[i])))
            ok = false;
        for (int j = 0; j < i; ++j)
            if (slots[i] == slots[j])
                ok = false;
    }
    unsigned stubFuncs = 0, stubCalls = 0;
    GetStubTotals(&stubFuncs, &stubCalls);
    if (stubFuncs != 0 || stubCalls != 0)
        ok = false;

    LOG("STEP 9 %s: SlotForBitmap slots=[%d,%d,%d,%d,%d,%d,%d] stubs=%u/%u\n", ok ? "PASS" : "FAIL",
        (int)slots[0], (int)slots[1], (int)slots[2], (int)slots[3], (int)slots[4], (int)slots[5], (int)slots[6],
        stubFuncs, stubCalls);
    return ok;
}

} // namespace

int main(void)
{
    LOG("start\n");
    BuildEngineAssets();

    Renderer* r = CreateGxmRenderer();
    if (!r || !r->Initialize(960, 544, 0, false))
    {
        LOG("STEP 1 FAIL: Initialize returned false\n");
        sceKernelDelayThread(1000000);
        sceKernelExitProcess(1);
        return 1;
    }
    LOG("STEP 1 PASS: Initialize returned true\n");

    bool allOk = true;
    allOk = CheckHandleResolver() && allOk;
    allOk = CheckObjectMatrixEx(r) && allOk;
    allOk = CheckLightCookies(r) && allOk;
    allOk = CheckGameNameTable() && allOk;
    allOk = CheckSlabSubAllocator(r) && allOk;
    allOk = CheckCameraSetupViewport(r) && allOk;
    allOk = CheckBoundedVirtuals(r) && allOk;

    // Install engine data hooks (WITHOUT calling gxm::Draw2DSetTexture).
    SetDefaultMaterial(AsMaterial(g_matDefaultYellow));
    SetDefaultBitmap(AsBitmap(g_bmDefaultBlue));
    SetFont(AsMaterial(g_matFont), g_glyphs);
    SetViewportRecord(0, g_engineVp0);

    if (ReadBitmapSlot(g_bmQuad1) != -1 || ReadBitmapSlot(g_bmQuad3) != -1 || ReadBitmapSlot(g_bmQuad4) != -1)
    {
        LOG("STEP 9 FAIL: bitmap slot was non-negative before first draw\n");
        allOk = false;
    }

    for (int frame = 0; frame < 60; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    allOk = VerifyBitmapSlotsAndStubs() && allOk;

    for (const Probe& p : kProbes)
        LOG("ENGINE PROBE %d %d %s %s\n", p.x, p.y, p.want, p.label);

    LOG("HOLD start\n");
    for (int frame = 0; frame < 150; ++frame)
    {
        DrawScene(r);
        r->RenderAndPresent(1.0f / 60.0f);
    }
    LOG("STEP 10 PASS: hold finished\n");

    {
        uint8_t* capBuf = nullptr;
        int32_t cw = 0, ch = 0, cbpp = 0;
        const bool okAlloc = r->CaptureFrame(&capBuf, &cw, &ch, &cbpp, false) && capBuf != nullptr &&
                             cw == 960 && ch == 544 && cbpp == 32;
        uint8_t* const savedPtr = capBuf;
        uint8_t bgra[4] = {0, 0, 0, 0};
        if (capBuf)
            memcpy(bgra, capBuf, 4);
        const bool okReuse = okAlloc && r->CaptureFrame(&capBuf, &cw, &ch, &cbpp, true) &&
                             capBuf == savedPtr && cw == 960 && ch == 544 && cbpp == 32;
        free(capBuf);
        if (okAlloc && okReuse)
            LOG("STEP 10b PASS: CaptureFrame 960x544x32 ok (sample BGRA=%u,%u,%u,%u)\n",
                (unsigned)bgra[0], (unsigned)bgra[1], (unsigned)bgra[2], (unsigned)bgra[3]);
        else
        {
            LOG("STEP 10b FAIL: CaptureFrame alloc=%d reuse=%d %dx%dx%d\n",
                (int)okAlloc, (int)okReuse, (int)cw, (int)ch, (int)cbpp);
            allOk = false;
        }
    }

    LogStubSummary();
    const int16_t s1 = ReadBitmapSlot(g_bmQuad1);
    if (s1 >= 0)
    {
        r->ReleaseTextureSlot(static_cast<uint32_t>(s1));
        if (IsTextureSlotValid(static_cast<uint16_t>(s1)))
        {
            LOG("STEP 11 FAIL: ReleaseTextureSlot(%d) stayed valid\n", (int)s1);
            allOk = false;
        }
    }
    r->Shutdown();
    delete r;
    if (allOk)
        LOG("STEP 11 PASS: shutdown done\n");
    else
        LOG("STEP 11 FAIL: one or more checks failed\n");
    LOG("done\n");
    sceKernelExitProcess(allOk ? 0 : 1);
    return allOk ? 0 : 1;
}
