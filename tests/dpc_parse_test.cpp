// Host unit & retail integration test for src/dpc_loader.{h,cpp}.
//
// Always tests NameZGetID, UnpackDecodeRS (including synthetic multi-word & overlapping RLE streams),
// StreamBufferReader, and synthetic in-memory BigFile / handle resolution.
// When $FUEL_GAME_DIR (or $HOME/Projects/fuel-game) exists on disk, opens the 7 retail .DPC starter
// archives directly at runtime and verifies 0 parse/decompression errors, 100% byte accounting,
// Bitmap_Z texture plans, Material_Z / MaterialObj_Z link-ID handle resolution, and Fonts_Z glyph tables.
// If the retail directory is absent, exits 0 with a SKIPPED message.
//
// Zero retail game bytes, strings, or extracted assets are embedded in this file.
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "bitmap_adapt.h"
#include "fuelgx/dpc_loader.h"

using namespace fuelgx;
using namespace fuelgx::dpc;

static int g_checks = 0;
static int g_fails = 0;

#define CHECK(cond)                                                \
    do                                                             \
    {                                                              \
        ++g_checks;                                                \
        if (!(cond))                                               \
        {                                                          \
            ++g_fails;                                             \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
        }                                                          \
    } while (0)

static void PutU16(uint8_t* dst, uint32_t off, uint16_t v) { memcpy(dst + off, &v, 2); }
static void PutU32(uint8_t* dst, uint32_t off, uint32_t v) { memcpy(dst + off, &v, 4); }
static void PutF32(uint8_t* dst, uint32_t off, float v) { memcpy(dst + off, &v, 4); }

static void PutBE32(uint8_t* dst, uint32_t off, uint32_t v)
{
    dst[off + 0] = static_cast<uint8_t>(v >> 24);
    dst[off + 1] = static_cast<uint8_t>(v >> 16);
    dst[off + 2] = static_cast<uint8_t>(v >> 8);
    dst[off + 3] = static_cast<uint8_t>(v);
}

static void PutBE16(uint8_t* dst, uint32_t off, uint16_t v)
{
    dst[off + 0] = static_cast<uint8_t>(v >> 8);
    dst[off + 1] = static_cast<uint8_t>(v);
}

static void TestNameZGetID()
{
    CHECK(NameZGetID(nullptr, 0x12345678u) == 0x12345678u);
    CHECK(NameZGetID("", 0) == 0u);
    CHECK(NameZGetID("Bitmap_Z") == kClassBitmapZ);
    CHECK(NameZGetID("Material_Z") == kClassMaterialZ);
    CHECK(NameZGetID("MaterialAnim_Z") == kClassMaterialAnimZ);
    CHECK(NameZGetID("MaterialObj_Z") == kClassMaterialObjZ);
    CHECK(NameZGetID("Fonts_Z") == kClassFontsZ);

    // Case-insensitive folding for ASCII letters ('A'..'Z' == 'a'..'z').
    CHECK(NameZGetID("BITMAP_Z") == kClassBitmapZ);
    CHECK(NameZGetID("bitmap_z") == kClassBitmapZ);
    CHECK(NameZGetID("mAtErIaLoBj_Z") == kClassMaterialObjZ);

    // Chained ContinueCRC parity.
    const uint32_t part = NameZGetID("Material", 0);
    CHECK(NameZGetID("Obj_Z", part) == kClassMaterialObjZ);
    CHECK(NameZGetIDBytes(reinterpret_cast<const uint8_t*>("FONTS_Z"), 7, 0) == kClassFontsZ);
}

static void TestUnpackDecodeRS()
{
    // Build a synthetic RS stream spanning two 32-bit flag words (32 tokens total):
    //   Word 0 (30 tokens, mode = 0 -> shift = 14, mask = 0x3FFF):
    //     - Token 0..3:   4 literals 'A', 'B', 'C', 'D'
    //     - Token 4:      back-ref dist = 4 (raw 3), count = 5 (raw 2) -> "ABCDA" (output len = 9)
    //     - Token 5:      literal 'Z' (output len = 10)
    //     - Token 6:      overlapping RLE back-ref dist = 1 (raw 0), count = 6 (raw 3) -> "ZZZZZZ" (output len = 16)
    //     - Token 7..29:  23 literals 'a'..'w' (output len = 39)
    //   Word 1 (mode = 2 -> shift = 12, mask = 0x0FFF):
    //     - Token 0:      back-ref dist = 39 (raw 38), count = 4 (raw 1) -> "ABCD" (output len = 43)
    //     - Token 1:      literal '!' (output len = 44, loop terminates mid-word)
    uint8_t rs[128] = {};
    uint32_t wp = 8;

    uint32_t flags0 = 0u; // mode = 0 in low 2 bits
    flags0 |= (1u << (31 - 4));
    flags0 |= (1u << (31 - 6));
    PutBE32(rs, wp, flags0);
    wp += 4;
    rs[wp++] = 'A';
    rs[wp++] = 'B';
    rs[wp++] = 'C';
    rs[wp++] = 'D';
    PutBE16(rs, wp, static_cast<uint16_t>((2u << 14) | 3u)); // count = 2 + 3 = 5, dist = 3 + 1 = 4
    wp += 2;
    rs[wp++] = 'Z';
    PutBE16(rs, wp, static_cast<uint16_t>((3u << 14) | 0u)); // count = 3 + 3 = 6, dist = 0 + 1 = 1
    wp += 2;
    for (int i = 0; i < 23; ++i)
        rs[wp++] = static_cast<uint8_t>('a' + i);

    uint32_t flags1 = 2u; // mode = 2 -> shift = 12, mask = 0x0FFF
    flags1 |= (1u << 31); // token 0 = back-ref, token 1 = literal
    PutBE32(rs, wp, flags1);
    wp += 4;
    PutBE16(rs, wp, static_cast<uint16_t>((1u << 12) | 38u)); // count = 1 + 3 = 4, dist = 38 + 1 = 39
    wp += 2;
    rs[wp++] = '!';

    const uint32_t expectedLen = 44u;
    const char* expected = "ABCDABCDAZZZZZZZabcdefghijklmnopqrstuvwABCD!";
    CHECK(strlen(expected) == expectedLen);

    PutU32(rs, 0, expectedLen);
    PutU32(rs, 4, wp);

    uint8_t out[64] = {};
    uint32_t gotLen = 0;
    const char* why = nullptr;
    CHECK(UnpackDecodeRS(rs, wp, out, sizeof(out), &gotLen, &why));
    CHECK(gotLen == expectedLen);
    CHECK(memcmp(out, expected, expectedLen) == 0);

    // Negative bounds tests.
    CHECK(!UnpackDecodeRS(rs, 7, out, sizeof(out), &gotLen, &why));         // truncated header
    CHECK(!UnpackDecodeRS(rs, wp - 1, out, sizeof(out), &gotLen, &why));    // truncated payload
    CHECK(!UnpackDecodeRS(rs, wp, out, expectedLen - 1, &gotLen, &why));    // dstCapacity too small

    // Back-reference before start of output (token 0 as back-ref).
    uint8_t bad[16] = {};
    PutU32(bad, 0, 4);
    PutU32(bad, 4, 14);
    PutBE32(bad, 8, 0x80000000u);
    PutBE16(bad, 12, 0x0000u);
    CHECK(!UnpackDecodeRS(bad, 14, out, sizeof(out), &gotLen, &why));
}

static void TestSyntheticBigFileAndHandles()
{
    // Build a minimal 2-sector (4096-byte) synthetic v1.381.67.09 BigFile in memory containing:
    //   1) A 4x4 A8R8G8B8 (format 12) Bitmap_Z (linkId = 0x11110001)
    //   2) A Material_Z referencing that Bitmap_Z (linkId = 0x22220002)
    //   3) An unknown future class record (classCrc = 0xDEADBEEFu, linkId = 0x33330003)
    uint8_t dpcBuf[4096] = {};
    const char* banner = "v1.381.67.09 - Asobo Studio - Internal Cross Technology";
    memcpy(dpcBuf, banner, strlen(banner));
    PutU32(dpcBuf, 0x100, 1u); // flags
    PutU32(dpcBuf, 0x104, 1u); // 1 block

    uint32_t p = kBigFileSectorBytes;

    // Object 0: Bitmap_Z (32-byte header + 64-byte uncompressed 4x4 A8R8G8B8 body).
    PutU32(dpcBuf, p + 0x00, 32u + 64u);
    PutU32(dpcBuf, p + 0x04, 32u);
    PutU32(dpcBuf, p + 0x08, 64u);
    PutU32(dpcBuf, p + 0x0C, 0u);
    PutU32(dpcBuf, p + 0x10, kClassBitmapZ);
    PutU32(dpcBuf, p + 0x14, 0x11110001u);
    uint8_t* bh = dpcBuf + p + 0x18;
    PutU32(bh, 0x00, 0xAAAA0001u); // nameHash
    PutU16(bh, 0x04, 0u);          // kind 2D (+0x12)
    PutU32(bh, 0x06, 4u);          // width (+0x14)
    PutU32(bh, 0x0A, 4u);          // height (+0x18)
    PutU32(bh, 0x0E, 64u);         // dataSize (+0x1C)
    PutU32(bh, 0x12, 0x04u);       // filterFlags (+0x20)
    PutF32(bh, 0x16, 0.0f);        // lodBias (+0x24)
    bh[0x1B] = 0u;                 // mipsMinusOne (+0x29)
    bh[0x1E] = 12u;                // formatCode = A8R8G8B8 (+0x2C)
    bh[0x1F] = 2u;                 // alphaKind = 2 (blend) (+0x2D)
    memset(bh + 32u, 0xFF, 64u);
    p += 0x18u + 32u + 64u;

    // Object 1: Material_Z (4-byte header + 0xAC-byte uncompressed body).
    PutU32(dpcBuf, p + 0x00, 4u + 0xACu);
    PutU32(dpcBuf, p + 0x04, 4u);
    PutU32(dpcBuf, p + 0x08, 0xACu);
    PutU32(dpcBuf, p + 0x0C, 0u);
    PutU32(dpcBuf, p + 0x10, kClassMaterialZ);
    PutU32(dpcBuf, p + 0x14, 0x22220002u);
    PutU32(dpcBuf, p + 0x18, 0xBBBB0002u); // nameHash
    uint8_t* mb = dpcBuf + p + 0x1Cu;
    PutF32(mb, 0x0C - 0x0C, 1.0f);
    PutF32(mb, 0x10 - 0x0C, 1.0f);
    PutF32(mb, 0x14 - 0x0C, 1.0f);
    PutF32(mb, 0x18 - 0x0C, 1.0f); // fade = 1.0 (alphaKind == 2 on bitmap must promote flags |= 0x20!)
    PutU32(mb, 0x48 - 0x0C, 0x300u);
    PutU32(mb, 0x88, 0x11110001u); // slot 0 texture linkId
    p += 0x18u + 4u + 0xACu;

    // Object 2: Unknown class record (preserved as raw ObjectRecord).
    PutU32(dpcBuf, p + 0x00, 4u + 8u);
    PutU32(dpcBuf, p + 0x04, 4u);
    PutU32(dpcBuf, p + 0x08, 8u);
    PutU32(dpcBuf, p + 0x0C, 0u);
    PutU32(dpcBuf, p + 0x10, 0xDEADBEEFu);
    PutU32(dpcBuf, p + 0x14, 0x33330003u);
    PutU32(dpcBuf, p + 0x18, 0xCCCC0003u);
    p += 0x18u + 4u + 8u;

    const uint32_t dataBytes = p - kBigFileSectorBytes;
    PutU32(dpcBuf, 0x120 + 0x00, 3u);
    PutU32(dpcBuf, 0x120 + 0x04, kBigFileSectorBytes);
    PutU32(dpcBuf, 0x120 + 0x08, dataBytes);

    ResourceRegistry reg;
    const Archive* arc = nullptr;
    const char* why = nullptr;
    CHECK(reg.LoadArchiveFromMemory(dpcBuf, sizeof(dpcBuf), &arc, &why));
    CHECK(arc != nullptr && arc->objectCount == 3u && arc->bitmapCount == 1u && arc->materialCount == 1u);

    const LoadedBitmap* bm = arc->bitmaps[0];
    const LoadedMaterial* mat = arc->materials[0];
    CHECK(ValidateBitmapTexturePlan(*bm, nullptr, nullptr, &why));
    CHECK(mat->texHandle(0) == bm->handle);
    CHECK((mat->materialBits() & 1u) == 1u);
    CHECK((mat->materialFlags() & 0x20u) == 0x20u); // promoted by Material_Z::UpdateFlags from bm->alphaKind == 2!

    ResourceRegistry::SetActive(&reg);
    CHECK(ResourceRegistry::ResolveActiveHandle(bm->handle) == bm->asEngineBitmap());
    CHECK(ResourceRegistry::ResolveActiveHandle(mat->handle) == mat->asEngineMaterial());
    CHECK(ResourceRegistry::ResolveActiveHandle(bm->handle ^ 0xFFu) == nullptr); // stale tag rejected
    CHECK(ResourceRegistry::ResolveActiveHandle(0u) == nullptr);
    ResourceRegistry::SetActive(nullptr);
}

static bool IsDir(const char* path)
{
    struct stat st = {};
    return path && stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static bool FindRetailGameDir(char* outPath, size_t cap)
{
    const char* envDir = getenv("FUEL_GAME_DIR");
    if (envDir && envDir[0] != '\0')
    {
        if (!IsDir(envDir))
            return false;
        snprintf(outPath, cap, "%s", envDir);
        return true;
    }
    const char* home = getenv("HOME");
    if (!home || home[0] == '\0')
        return false;
    snprintf(outPath, cap, "%s/Projects/fuel-game", home);
    if (IsDir(outPath))
        return true;
    snprintf(outPath, cap, "%s/projects/fuel-game", home);
    return IsDir(outPath);
}

static void TestRetailDpcArchives()
{
    char gameDir[1024] = {};
    if (!FindRetailGameDir(gameDir, sizeof(gameDir)))
    {
        printf("dpc_parse_test: SKIPPED (no retail fuel-game dir)\n");
        return;
    }

    struct ArchiveExpect
    {
        const char* relPath;
        bool expectBitmaps;
        bool expectMaterials;
        bool expectMaterialObjs;
        bool expectFonts;
    };

    const ArchiveExpect kTargets[] = {
        {"DATAS/LMENU.DPC", true, true, true, false},
        {"DATAS/FONTES.DPC", true, true, false, true},
        {"DATAS/FONTESR.DPC", true, true, false, true},
        {"DATAS/RTCSYS.DPC", false, false, false, false},
        {"DATAS/P_BUGGY.DPC", false, false, false, false},
        {"DATAS/P_MOTO.DPC", false, false, false, false}, // pre-retail v1.220.50.07 container; 100% objects RS-unpacked
        {"DATAS/LWYOMING.DPC", true, true, true, false},
    };

    ResourceRegistry reg;
    ResourceRegistry::SetActive(&reg);

    for (const ArchiveExpect& tgt : kTargets)
    {
        char fullPath[1280] = {};
        snprintf(fullPath, sizeof(fullPath), "%s/%s", gameDir, tgt.relPath);

        const Archive* arc = nullptr;
        const char* why = nullptr;
        const bool loaded = reg.LoadArchiveFromFile(fullPath, &arc, &why);
        if (!loaded)
            printf("FAIL loading %s: %s\n", tgt.relPath, why ? why : "?");
        CHECK(loaded && arc != nullptr);
        if (!loaded || !arc)
            continue;

        // 100% file & chunk byte accounting.
        CHECK(arc->accountedFileBytes == arc->fileBytes);
        CHECK(arc->objectCount > 0);
        uint32_t objCursor = 0;
        for (uint32_t b = 0; b < arc->blockCount; ++b)
        {
            const BlockDesc& bd = arc->blocks[b];
            uint32_t sumBytes = 0;
            for (uint32_t o = 0; o < bd.objectCount; ++o)
            {
                CHECK(objCursor < arc->objectCount);
                const ObjectRecord* rec = arc->objects[objCursor++];
                sumBytes += kObjectRecordHeaderBytes + rec->dataSize;
                CHECK(rec->handle != 0u);
                CHECK(ResourceRegistry::ResolveActiveHandle(rec->handle) != nullptr);
            }
            CHECK(sumBytes == bd.dataBytes);
            CHECK(((bd.dataBytes + (kBigFileSectorBytes - 1u)) & ~(kBigFileSectorBytes - 1u)) == bd.paddedBytes);
        }
        CHECK(objCursor == arc->objectCount);

        // Validate every decoded Bitmap_Z with fuelgx::bitmap::PlanTexture.
        if (tgt.expectBitmaps)
            CHECK(arc->bitmapCount > 0);
        for (uint32_t i = 0; i < arc->bitmapCount; ++i)
        {
            const LoadedBitmap* bm = arc->bitmaps[i];
            TextureCreateDesc desc = {};
            uint32_t srcBytes = 0;
            const char* planWhy = nullptr;
            const bool planOk = ValidateBitmapTexturePlan(*bm, &desc, &srcBytes, &planWhy);
            if (!planOk)
                printf("FAIL Bitmap_Z plan in %s [idx %u]: %s\n", tgt.relPath, i, planWhy ? planWhy : "?");
            CHECK(planOk);
            CHECK(desc.width > 0 && desc.height > 0 && srcBytes > 0);
            CHECK(bm->slot() == -1);
            CHECK(reg.FindBitmapByHandle(bm->handle) == bm);
        }

        // Validate Material_Z -> Bitmap_Z handle resolution.
        if (tgt.expectMaterials)
            CHECK(arc->materialCount > 0);
        uint32_t resolvedMatBitmaps = 0;
        for (uint32_t i = 0; i < arc->materialCount; ++i)
        {
            const LoadedMaterial* mat = arc->materials[i];
            CHECK(reg.FindMaterialByHandle(mat->handle) == mat);
            if (mat->texLinkIds[0] != 0u)
            {
                const LoadedBitmap* bm0 = reg.FindBitmapByHandle(mat->texHandle(0));
                CHECK(bm0 != nullptr);
                CHECK((mat->materialBits() & 1u) == 1u);
                if (bm0)
                    ++resolvedMatBitmaps;
            }
        }
        if (tgt.expectMaterials)
            CHECK(resolvedMatBitmaps == arc->materialCount);

        // Validate MaterialAnim_Z -> Material_Z -> Bitmap_Z and MaterialObj_Z -> MaterialAnim_Z/Material_Z chains.
        for (uint32_t i = 0; i < arc->materialAnimCount; ++i)
        {
            const LoadedMaterialAnim* anim = arc->materialAnims[i];
            const LoadedMaterial* mat = reg.FindMaterialByHandle(anim->matHandle);
            CHECK(mat != nullptr);
            if (mat && mat->texLinkIds[0] != 0u)
                CHECK(reg.FindBitmapByHandle(mat->texHandle(0)) != nullptr);
        }
        if (tgt.expectMaterialObjs)
            CHECK(arc->materialObjCount > 0);
        for (uint32_t i = 0; i < arc->materialObjCount; ++i)
        {
            const LoadedMaterialObj* mo = arc->materialObjs[i];
            CHECK(mo->entryCount > 0);
            for (uint32_t e = 0; e < mo->entryCount; ++e)
            {
                CHECK(mo->entries[e].count > 0);
                for (uint32_t m = 0; m < mo->entries[e].count; ++m)
                {
                    const LoadedMaterial* mat = reg.ResolveMaterialFromHandle(mo->entries[e].matHandles[m]);
                    CHECK(mat != nullptr);
                    if (mat && mat->texLinkIds[0] != 0u)
                        CHECK(reg.FindBitmapByHandle(mat->texHandle(0)) != nullptr);
                }
            }
        }

        // Validate Fonts_Z glyph tables, UV bounds [0..1], and positive ASCII advances/heights.
        if (tgt.expectFonts)
            CHECK(arc->fontCount > 0);
        for (uint32_t i = 0; i < arc->fontCount; ++i)
        {
            const LoadedFont* font = arc->fonts[i];
            CHECK(font->rawGlyphCount > 0 && font->materialCount > 0 && font->pageCount == font->materialCount);
            for (uint32_t p = 0; p < font->pageCount; ++p)
            {
                const LoadedFont::Page& page = font->pages[p];
                CHECK(page.loadedMaterial != nullptr && page.material != nullptr && page.bitmap != nullptr);
                CHECK((page.loadedMaterial->materialFlags() & bitmap::kMatFlagBlend) != 0u);
                for (int c = 0; c < 256; ++c)
                {
                    const FontGlyph& g = page.glyphs[c];
                    if (g.visible)
                    {
                        CHECK(isfinite(g.u0) && isfinite(g.v0) && isfinite(g.u1) && isfinite(g.v1));
                        CHECK(g.u0 >= 0.0f && g.u0 < g.u1 && g.u1 <= 1.0f);
                        CHECK(g.v0 >= 0.0f && g.v0 < g.v1 && g.v1 <= 1.0f);
                        CHECK(g.advance > 0.0f && g.height > 0.0f);
                    }
                }
            }
            // Space (' ') must carry positive advance and visible == 0; digits and uppercase A-Z must resolve on some page.
            CHECK(font->pages[0].glyphs[static_cast<uint8_t>(' ')].visible == 0);
            CHECK(font->pages[0].glyphs[static_cast<uint8_t>(' ')].advance > 0.0f);
            CHECK(font->pages[0].glyphs[static_cast<uint8_t>(' ')].lineHeight > 0u);
            for (uint8_t ch = '0'; ch <= '9'; ++ch)
                CHECK(font->FindPageForChar(ch) >= 0);
            for (uint8_t ch = 'A'; ch <= 'Z'; ++ch)
                CHECK(font->FindPageForChar(ch) >= 0);
            for (uint8_t ch = 'a'; ch <= 'z'; ++ch)
                CHECK(font->FindPageForChar(ch) >= 0);

            // Stage R1c: Verify exact Fonts_Z baseline alignment (yOffset normalized to cap-top!).
            const int32_t pS = font->FindPageForChar('S');
            const int32_t pu = font->FindPageForChar('u');
            const int32_t pg = font->FindPageForChar('g');
            if (pS >= 0 && pu >= 0 && pg >= 0)
            {
                const FontGlyph& gS = font->pages[pS].glyphs[static_cast<uint8_t>('S')];
                const FontGlyph& gu = font->pages[pu].glyphs[static_cast<uint8_t>('u')];
                const FontGlyph& gg = font->pages[pg].glyphs[static_cast<uint8_t>('g')];
                const float baseS = static_cast<float>(gS.yOffset) + gS.height;
                const float baseu = static_cast<float>(gu.yOffset) + gu.height;
                const float botg  = static_cast<float>(gg.yOffset) + gg.height;
                CHECK(gS.yOffset == 0);
                CHECK(gu.yOffset > gS.yOffset);
                CHECK(fabsf(baseu - baseS) <= 2.0f); // 'S' and 'u' share the exact same baseline!
                CHECK(botg > baseS);                 // 'g' descends below the baseline!
                CHECK(gS.lineHeight >= static_cast<uint8_t>(gS.height));
            }
        }

        printf("  %-18s %-13s blocks=%u objs=%3u (bm=%2u mat=%2u anim=%u matObj=%u fonts=%u) bytes=%u\n", tgt.relPath,
               arc->isRetailClassSchema ? "v1.381-retail" : "legacy-v1", arc->blockCount, arc->objectCount,
               arc->bitmapCount, arc->materialCount, arc->materialAnimCount, arc->materialObjCount, arc->fontCount,
               arc->fileBytes);
    }

    ResourceRegistry::SetActive(nullptr);
}

int main()
{
    TestNameZGetID();
    TestUnpackDecodeRS();
    TestSyntheticBigFileAndHandles();
    TestRetailDpcArchives();
    printf("dpc_parse_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
