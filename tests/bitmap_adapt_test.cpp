// Host test of src/bitmap_adapt.*: the partial engine bitmap record, the plan from a record to a texture description
// (levels = byte + 1, cube = six faces of level 0 only, X8R8G8B8 expansion, format code 30 = a DDS file) and the DDS
// reader. No Vita SDK. docs/CONVENTIONS_CHECK.md T2, T3, T5, T7, T8.
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "bitmap_adapt.h"

using namespace fuelgx;
using namespace fuelgx::bitmap;

static int g_checks = 0, g_fails = 0;
#define CHECK(cond)                                                          \
    do                                                                       \
    {                                                                        \
        ++g_checks;                                                          \
        if (!(cond))                                                         \
        {                                                                    \
            ++g_fails;                                                       \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond);           \
        }                                                                    \
    } while (0)

static void Put(uint8_t* r, uint32_t off, const void* v, unsigned n) { memcpy(r + off, v, n); }

static void MakeRecord(uint8_t* r, uint16_t kind, int w, int h, uint8_t mipsMinusOne, uint8_t fmt, int dataSize = 0)
{
    memset(r, 0, kRecordBytes);
    const uint32_t hash = 0xCAFEF00D, data = 0x1000;
    const int16_t slot = -1;
    const float bias = 0.25f;
    Put(r, kOffNameHash, &hash, 4);
    Put(r, kOffData, &data, 4);
    Put(r, kOffSlot, &slot, 2);
    Put(r, kOffKind, &kind, 2);
    Put(r, kOffWidth, &w, 4);
    Put(r, kOffHeight, &h, 4);
    Put(r, kOffDataSize, &dataSize, 4);
    Put(r, kOffLodBias, &bias, 4);
    r[kOffMipsMinusOne] = mipsMinusOne;
    r[kOffFormat] = fmt;
}

static void TestRecordAndPlan()
{
    uint8_t rec[kRecordBytes];
    BitmapView v;
    TexturePlan p;
    const char* why = nullptr;

    MakeRecord(rec, kKind2D, 32, 16, 5, 12); // A8R8G8B8, 6 levels (field = 5)
    ReadBitmapView(rec, &v);
    CHECK(v.nameHash == 0xCAFEF00Du && v.dataAddr == 0x1000 && v.slot == -1 && v.kind == 0 && v.width == 32 && v.height == 16);
    CHECK(v.mipsMinusOne == 5 && v.formatCode == 12 && v.lodBias == 0.25f);
    CHECK(PlanTexture(v, nullptr, 0, &p, &why));
    CHECK(p.desc.mipCount == 6);                          // T3: levels = field + 1
    CHECK(p.desc.engineFormat == 12 && p.desc.width == 32 && p.desc.height == 16 && !p.desc.cube && !p.expand24);
    // 32x16, 16x8, 8x4, 4x2, 2x1, 1x1 texels x 4 bytes
    CHECK(p.sourceBytes == (512 + 128 + 32 + 8 + 2 + 1) * 4);
    CHECK(p.lodBias == -0.75f);                           // -1.0 + record bias (T11)

    MakeRecord(rec, kKind2D, 8, 8, 0, 13);                // X8R8G8B8: 3 bytes per texel in the record
    ReadBitmapView(rec, &v);
    CHECK(PlanTexture(v, nullptr, 0, &p, &why) && p.expand24 && p.desc.engineFormat == 13 && p.desc.mipCount == 1);
    CHECK(p.sourceBytes == 8 * 8 * 3);                    // T8
    uint8_t src[6] = {1, 2, 3, 4, 5, 6}, dst[8];
    Expand24To32(src, 2, dst);
    CHECK(dst[0] == 1 && dst[1] == 2 && dst[2] == 3 && dst[3] == 0 && dst[4] == 4 && dst[5] == 5 && dst[6] == 6 && dst[7] == 0);

    MakeRecord(rec, kKindCube, 16, 16, 4, 14);            // DXT1 cube with a "mip count": level 0 of six faces only
    ReadBitmapView(rec, &v);
    CHECK(PlanTexture(v, nullptr, 0, &p, &why) && p.desc.cube && p.desc.mipCount == 1);
    CHECK(p.sourceBytes == 6 * 4 * 4 * 8);                // T7: 6 x (16/4 x 16/4 blocks x 8 bytes)

    MakeRecord(rec, 1, 8, 8, 0, 12);                      // kind 1 fails
    ReadBitmapView(rec, &v);
    CHECK(!PlanTexture(v, nullptr, 0, &p, &why) && why);
    MakeRecord(rec, kKind2D, 8, 8, 0, 24);                // code 24: no GXM format
    ReadBitmapView(rec, &v);
    CHECK(!PlanTexture(v, nullptr, 0, &p, &why));
    MakeRecord(rec, kKind2D, 8, 8, 0, 99);
    ReadBitmapView(rec, &v);
    CHECK(!PlanTexture(v, nullptr, 0, &p, &why));
}

static void W32(uint8_t* d, uint32_t off, uint32_t v) { memcpy(d + off, &v, 4); }

static void MakeDds(uint8_t* d, uint32_t w, uint32_t h, uint32_t mips, uint32_t fourcc, bool argb, uint32_t caps2 = 0)
{
    memset(d, 0, 128);
    memcpy(d, "DDS ", 4);
    W32(d, 4, 124);
    W32(d, 8, 0x1 | 0x2 | 0x4 | 0x1000 | (mips > 1 ? 0x20000 : 0));
    W32(d, 12, h);
    W32(d, 16, w);
    W32(d, 28, mips);
    W32(d, 76, 32);
    if (fourcc)
    {
        W32(d, 80, 0x4);
        W32(d, 84, fourcc);
    }
    else if (argb)
    {
        W32(d, 80, 0x41);
        W32(d, 88, 32);
        W32(d, 92, 0x00FF0000);
        W32(d, 96, 0x0000FF00);
        W32(d, 100, 0x000000FF);
        W32(d, 104, 0xFF000000);
    }
    W32(d, 108, 0x1000);
    W32(d, 112, caps2);
}

static void TestDds()
{
    uint8_t d[256];
    DdsInfo info;
    const char* why = nullptr;
    MakeDds(d, 64, 32, 4, 0x35545844, false); // DXT5, 4 levels
    CHECK(ParseDds(d, sizeof(d), &info, &why) && info.width == 64 && info.height == 32 && info.mips == 4 &&
          info.engineFormat == 16 && info.dataOffset == 128);
    MakeDds(d, 16, 16, 1, 0x31545844, false);
    CHECK(ParseDds(d, sizeof(d), &info, &why) && info.engineFormat == 14 && info.mips == 1);
    MakeDds(d, 16, 16, 1, 0x33545844, false);
    CHECK(ParseDds(d, sizeof(d), &info, &why) && info.engineFormat == 15);
    MakeDds(d, 16, 16, 1, 0, true);
    CHECK(ParseDds(d, sizeof(d), &info, &why) && info.engineFormat == 12);
    MakeDds(d, 16, 16, 1, 0x30315844, false); // 'DX10'
    CHECK(!ParseDds(d, sizeof(d), &info, &why) && why);
    MakeDds(d, 16, 16, 1, 0x31545844, false, 0x200); // cube
    CHECK(!ParseDds(d, sizeof(d), &info, &why));
    MakeDds(d, 16, 16, 1, 0, false); // no pixel format
    CHECK(!ParseDds(d, sizeof(d), &info, &why));
    CHECK(!ParseDds(d, 100, &info, &why));
    d[0] = 'X';
    CHECK(!ParseDds(d, sizeof(d), &info, &why));

    // plan from a format-30 record
    uint8_t rec[kRecordBytes];
    BitmapView v;
    TexturePlan p;
    MakeDds(d, 16, 16, 3, 0x31545844, false);
    MakeRecord(rec, kKind2D, 0, 0, 0, kFormatDds, sizeof(d));
    ReadBitmapView(rec, &v);
    CHECK(PlanTexture(v, d, sizeof(d), &p, &why));
    CHECK(p.desc.engineFormat == 14 && p.desc.width == 16 && p.desc.mipCount == 3 && p.pixelOffset == 128);
    CHECK(p.sourceBytes == (16 + 4 + 1) * 8);   // blocks 4x4, 2x2, 1x1 at 8 bytes
}

int main()
{
    TestRecordAndPlan();
    TestDds();
    printf("bitmap_adapt_test: %d checks, %d failed\n", g_checks, g_fails);
    return g_fails ? 1 : 0;
}
