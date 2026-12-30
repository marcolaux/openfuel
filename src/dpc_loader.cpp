// See include/fuelgx/dpc_loader.h.
#include "fuelgx/dpc_loader.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <new>

#ifdef __vita__
#include <psp2/io/fcntl.h>
#endif

#include "bitmap_adapt.h"

namespace fuelgx
{
namespace dpc
{
namespace
{

constexpr const char* kAsoboBannerSuffix = " - Asobo Studio - Internal Cross Technology";

// Exact 256-entry CRC32 table from Engine/Name_Z.cpp (0x00A01DC8).
constexpr uint32_t kNameZCrc32Tab[256] = {
    0x00000000u, 0x04C11DB7u, 0x09823B6Eu, 0x0D4326D9u, 0x130476DCu, 0x17C56B6Bu, 0x1A864DB2u, 0x1E475005u,
    0x2608EDB8u, 0x22C9F00Fu, 0x2F8AD6D6u, 0x2B4BCB61u, 0x350C9B64u, 0x31CD86D3u, 0x3C8EA00Au, 0x384FBDBDu,
    0x4C11DB70u, 0x48D0C6C7u, 0x4593E01Eu, 0x4152FDA9u, 0x5F15ADACu, 0x5BD4B01Bu, 0x569796C2u, 0x52568B75u,
    0x6A1936C8u, 0x6ED82B7Fu, 0x639B0DA6u, 0x675A1011u, 0x791D4014u, 0x7DDC5DA3u, 0x709F7B7Au, 0x745E66CDu,
    0x9823B6E0u, 0x9CE2AB57u, 0x91A18D8Eu, 0x95609039u, 0x8B27C03Cu, 0x8FE6DD8Bu, 0x82A5FB52u, 0x8664E6E5u,
    0xBE2B5B58u, 0xBAEA46EFu, 0xB7A96036u, 0xB3687D81u, 0xAD2F2D84u, 0xA9EE3033u, 0xA4AD16EAu, 0xA06C0B5Du,
    0xD4326D90u, 0xD0F37027u, 0xDDB056FEu, 0xD9714B49u, 0xC7361B4Cu, 0xC3F706FBu, 0xCEB42022u, 0xCA753D95u,
    0xF23A8028u, 0xF6FB9D9Fu, 0xFBB8BB46u, 0xFF79A6F1u, 0xE13EF6F4u, 0xE5FFEB43u, 0xE8BCCD9Au, 0xEC7DD02Du,
    0x34867077u, 0x30476DC0u, 0x3D044B19u, 0x39C556AEu, 0x278206ABu, 0x23431B1Cu, 0x2E003DC5u, 0x2AC12072u,
    0x128E9DCFu, 0x164F8078u, 0x1B0CA6A1u, 0x1FCDBB16u, 0x018AEB13u, 0x054BF6A4u, 0x0808D07Du, 0x0CC9CDCAu,
    0x7897AB07u, 0x7C56B6B0u, 0x71159069u, 0x75D48DDEu, 0x6B93DDDBu, 0x6F52C06Cu, 0x6211E6B5u, 0x66D0FB02u,
    0x5E9F46BFu, 0x5A5E5B08u, 0x571D7DD1u, 0x53DC6066u, 0x4D9B3063u, 0x495A2DD4u, 0x44190B0Du, 0x40D816BAu,
    0xACA5C697u, 0xA864DB20u, 0xA527FDF9u, 0xA1E6E04Eu, 0xBFA1B04Bu, 0xBB60ADFCu, 0xB6238B25u, 0xB2E29692u,
    0x8AAD2B2Fu, 0x8E6C3698u, 0x832F1041u, 0x87EE0DF6u, 0x99A95DF3u, 0x9D684044u, 0x902B669Du, 0x94EA7B2Au,
    0xE0B41DE7u, 0xE4750050u, 0xE9362689u, 0xEDF73B3Eu, 0xF3B06B3Bu, 0xF771768Cu, 0xFA325055u, 0xFEF34DE2u,
    0xC6BCF05Fu, 0xC27DEDE8u, 0xCF3ECB31u, 0xCBFFD686u, 0xD5B88683u, 0xD1799B34u, 0xDC3ABDEDu, 0xD8FBA05Au,
    0x690CE0EEu, 0x6DCDFD59u, 0x608EDB80u, 0x644FC637u, 0x7A089632u, 0x7EC98B85u, 0x738AAD5Cu, 0x774BB0EBu,
    0x4F040D56u, 0x4BC510E1u, 0x46863638u, 0x42472B8Fu, 0x5C007B8Au, 0x58C1663Du, 0x558240E4u, 0x51435D53u,
    0x251D3B9Eu, 0x21DC2629u, 0x2C9F00F0u, 0x285E1D47u, 0x36194D42u, 0x32D850F5u, 0x3F9B762Cu, 0x3B5A6B9Bu,
    0x0315D626u, 0x07D4CB91u, 0x0A97ED48u, 0x0E56F0FFu, 0x1011A0FAu, 0x14D0BD4Du, 0x19939B94u, 0x1D528623u,
    0xF12F560Eu, 0xF5EE4BB9u, 0xF8AD6D60u, 0xFC6C70D7u, 0xE22B20D2u, 0xE6EA3D65u, 0xEBA91BBCu, 0xEF68060Bu,
    0xD727BBB6u, 0xD3E6A601u, 0xDEA580D8u, 0xDA649D6Fu, 0xC423CD6Au, 0xC0E2D0DDu, 0xCDA1F604u, 0xC960EBB3u,
    0xBD3E8D7Eu, 0xB9FF90C9u, 0xB4BCB610u, 0xB07DABA7u, 0xAE3AFBA2u, 0xAAFBE615u, 0xA7B8C0CCu, 0xA379DD7Bu,
    0x9B3660C6u, 0x9FF77D71u, 0x92B45BA8u, 0x9675461Fu, 0x8832161Au, 0x8CF30BADu, 0x81B02D74u, 0x857130C3u,
    0x5D8A9099u, 0x594B8D2Eu, 0x5408ABF7u, 0x50C9B640u, 0x4E8EE645u, 0x4A4FFBF2u, 0x470CDD2Bu, 0x43CDC09Cu,
    0x7B827D21u, 0x7F436096u, 0x7200464Fu, 0x76C15BF8u, 0x68860BFDu, 0x6C47164Au, 0x61043093u, 0x65C52D24u,
    0x119B4BE9u, 0x155A565Eu, 0x18197087u, 0x1CD86D30u, 0x029F3D35u, 0x065E2082u, 0x0B1D065Bu, 0x0FDC1BECu,
    0x3793A651u, 0x3352BBE6u, 0x3E119D3Fu, 0x3AD08088u, 0x2497D08Du, 0x2056CD3Au, 0x2D15EBE3u, 0x29D4F654u,
    0xC5A92679u, 0xC1683BCEu, 0xCC2B1D17u, 0xC8EA00A0u, 0xD6AD50A5u, 0xD26C4D12u, 0xDF2F6BCBu, 0xDBEE767Cu,
    0xE3A1CBC1u, 0xE760D676u, 0xEA23F0AFu, 0xEEE2ED18u, 0xF0A5BD1Du, 0xF464A0AAu, 0xF9278673u, 0xFDE69BC4u,
    0x89B8FD09u, 0x8D79E0BEu, 0x803AC667u, 0x84FBDBD0u, 0x9ABC8BD5u, 0x9E7D9662u, 0x933EB0BBu, 0x97FFAD0Cu,
    0xAFB010B1u, 0xAB710D06u, 0xA6322BDFu, 0xA2F33668u, 0xBCB4666Du, 0xB8757BDAu, 0xB5365D03u, 0xB1F740B4u,
};

// g_ChartoLower (0x00A018F0): folds ASCII 'A'..'Z' (0x41..0x5A) to 'a'..'z' (0x61..0x7A); all other bytes unchanged.
inline uint8_t CharToLowerZ(uint8_t c)
{
    return (c >= 0x41u && c <= 0x5Au) ? static_cast<uint8_t>(c + 0x20u) : c;
}

inline uint32_t Rd32LE(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}

inline void Wr16LE(uint8_t* p, uint16_t v) { memcpy(p, &v, 2); }
inline void WrI16LE(uint8_t* p, int16_t v) { memcpy(p, &v, 2); }
inline void Wr32LE(uint8_t* p, uint32_t v) { memcpy(p, &v, 4); }

const ResourceRegistry* g_activeRegistry = nullptr;

// Exact byte-per-texel calculation of Bitmap_Z::GetDataSize (0x00726C80 / 0x00726BC0) when dataSize == 0 on disk.
bool ComputeBitmapRawBytes(const LoadedBitmap& bm, uint32_t* outBytes)
{
    // Format -> texel byte multiplier*2 table from 0x00726C38 / 0x00726C10:
    //   index: 0->0, 1->0.5, 2->1, 3->2, 4->4, 5->3, 6->8, 7->16, 8->1.5, 9->0
    static const uint8_t kFmtIdx[30] = {
        0, 1, 2, 9, 9, 9, 9, 3, 3, 9, 3, 3, 4, 5, 1, 2, 2, 2, 1, 3, 4, 4, 6, 6, 7, 4, 2, 8, 3, 3,
    };
    static const uint8_t kHalfBytes[10] = {0, 1, 2, 4, 8, 6, 16, 32, 3, 0};

    const uint8_t fmt = bm.formatCode();
    const int32_t w = bm.width();
    const int32_t h = bm.height();
    if (fmt >= 30u || w <= 0 || h <= 0)
        return false;
    const uint32_t hb = kHalfBytes[kFmtIdx[fmt]];
    if (hb == 0)
        return false;

    const uint64_t level0 = (static_cast<uint64_t>(static_cast<uint32_t>(w)) *
                             static_cast<uint64_t>(static_cast<uint32_t>(h)) * hb) /
                            2u;
    if (level0 == 0 || level0 > 0x7FFFFFFFull)
        return false;

    const uint32_t faces = (bm.kind() == 2u) ? 6u : 1u;
    const uint8_t mipsM1 = bm.mipsMinusOne();
    uint64_t total = 0;
    for (uint32_t f = 0; f < faces; ++f)
    {
        int32_t cur = static_cast<int32_t>(level0);
        total += static_cast<uint32_t>(cur);
        for (uint8_t m = 0; m < mipsM1; ++m)
        {
            cur >>= 2;
            total += static_cast<uint32_t>(cur);
        }
    }
    if (total > 0x7FFFFFFFull)
        return false;
    *outBytes = static_cast<uint32_t>(total);
    return true;
}

bool ReadEntireFile(const char* path, uint8_t** outBuf, size_t* outSize, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    if (!path || !outBuf || !outSize)
        return fail("invalid file read arguments");
    *outBuf = nullptr;
    *outSize = 0;

#ifdef __vita__
    const SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return fail("sceIoOpen failed");
    const SceOff end = sceIoLseek(fd, 0, SCE_SEEK_END);
    if (end <= 0 || sceIoLseek(fd, 0, SCE_SEEK_SET) < 0)
    {
        sceIoClose(fd);
        return fail("sceIoLseek failed or empty file");
    }
    const size_t sz = static_cast<size_t>(end);
    uint8_t* buf = static_cast<uint8_t*>(malloc(sz));
    if (!buf)
    {
        sceIoClose(fd);
        return fail("out of memory reading file");
    }
    size_t got = 0;
    while (got < sz)
    {
        const int r = sceIoRead(fd, buf + got, static_cast<unsigned>(sz - got));
        if (r <= 0)
        {
            free(buf);
            sceIoClose(fd);
            return fail("sceIoRead failed");
        }
        got += static_cast<size_t>(r);
    }
    sceIoClose(fd);
    *outBuf = buf;
    *outSize = sz;
    return true;
#else
    FILE* f = fopen(path, "rb");
    if (!f)
        return fail("fopen failed");
    if (fseek(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        return fail("fseek failed");
    }
    const long end = ftell(f);
    if (end <= 0 || fseek(f, 0, SEEK_SET) != 0)
    {
        fclose(f);
        return fail("ftell failed or empty file");
    }
    const size_t sz = static_cast<size_t>(end);
    uint8_t* buf = static_cast<uint8_t*>(malloc(sz));
    if (!buf)
    {
        fclose(f);
        return fail("out of memory reading file");
    }
    const size_t got = fread(buf, 1, sz, f);
    fclose(f);
    if (got != sz)
    {
        free(buf);
        return fail("fread short read");
    }
    *outBuf = buf;
    *outSize = sz;
    return true;
#endif
}

template <typename T>
bool PushPtr(T**& arr, uint32_t& count, uint32_t& cap, T* item)
{
    if (count == cap)
    {
        const uint32_t newCap = cap ? cap * 2u : 16u;
        T** grown = static_cast<T**>(realloc(arr, newCap * sizeof(T*)));
        if (!grown)
            return false;
        arr = grown;
        cap = newCap;
    }
    arr[count++] = item;
    return true;
}

bool DecodeBitmapObject(const ObjectRecord& obj, bool allowStreamedStub, LoadedBitmap** outBm, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    // Bitmap_Z::LoadHeader (0x00728630): 4-byte nameHash + 0x1C bytes into +0x12..+0x2D + optional palette.
    StreamBufferReader hs(obj.headerData, obj.headerSize);
    uint32_t nameHash = 0;
    if (!hs.ReadU32(&nameHash))
        return fail("Bitmap_Z header too short for nameHash");

    LoadedBitmap* bm = new (std::nothrow) LoadedBitmap();
    if (!bm)
        return fail("out of memory allocating LoadedBitmap");

    memset(bm->record, 0, sizeof(bm->record));
    Wr32LE(bm->record + 0x04, nameHash);
    Wr32LE(bm->record + 0x08, obj.handle);
    WrI16LE(bm->record + 0x10, -1); // GPU texture slot = -1 until SlotForBitmap uploads it
    if (!hs.ReadBytes(bm->record + 0x12, 0x1Cu))
    {
        delete bm;
        return fail("Bitmap_Z header too short for 0x1C descriptor");
    }

    const uint8_t fmt = bm->formatCode();
    if (fmt == 1u || fmt == 2u)
    {
        const uint32_t palBytes = (fmt == 1u) ? 64u : 1024u;
        bm->palette = static_cast<uint8_t*>(malloc(palBytes));
        if (!bm->palette || !hs.ReadBytes(bm->palette, palBytes))
        {
            delete bm;
            return fail("Bitmap_Z header truncated reading palette");
        }
        bm->paletteSize = palBytes;
        if (sizeof(void*) == 4)
            Wr32LE(bm->record + 0x30, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bm->palette)));
    }
    if (!hs.eof())
    {
        delete bm;
        return fail("Bitmap_Z header has trailing unread bytes");
    }

    // Bitmap_Z::Load (0x007286A0): reads dataSize bytes if dataSize != 0, else GetDataSize(this) (0x00726C80).
    uint32_t wantBytes = 0;
    if (bm->dataSize() != 0)
    {
        if (bm->dataSize() < 0)
        {
            delete bm;
            return fail("Bitmap_Z negative dataSize");
        }
        wantBytes = static_cast<uint32_t>(bm->dataSize());
    }
    else if (!ComputeBitmapRawBytes(*bm, &wantBytes))
    {
        delete bm;
        return fail("Bitmap_Z could not compute raw byte size for dataSize == 0");
    }

    StreamBufferReader bs(obj.bodyData, obj.unpackedSize);
    if (allowStreamedStub && obj.unpackedSize == 0u)
    {
        bm->pixels = nullptr;
        bm->pixelSize = 0u;
    }
    else
    {
        if (bs.remaining() != wantBytes)
        {
            delete bm;
            return fail("Bitmap_Z body size mismatch");
        }
        if (wantBytes > 0)
        {
            bm->pixels = static_cast<uint8_t*>(malloc(wantBytes));
            if (!bm->pixels || !bs.ReadBytes(bm->pixels, wantBytes))
            {
                delete bm;
                return fail("Bitmap_Z out of memory allocating pixels");
            }
        }
        bm->pixelSize = wantBytes;
    }
    bm->linkId = obj.linkId;
    bm->nameHash = nameHash;
    bm->handle = obj.handle;
    if (sizeof(void*) == 4)
        Wr32LE(bm->record + 0x0C, static_cast<uint32_t>(reinterpret_cast<uintptr_t>(bm->pixels)));

    *outBm = bm;
    return true;
}

bool DecodeMaterialObject(const ObjectRecord& obj, LoadedMaterial** outMat, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    // ResourceObject_Z::LoadHeader (0x0065CAF0): 4-byte nameHash.
    // Material_Z::Load (0x006DDC50): 0x88 bytes into +0x0C..+0x93, then 9 u32 texture link-IDs into +0x9C..+0xBF.
    if (obj.headerSize != 4u)
        return fail("Material_Z headerSize != 4");
    if (obj.unpackedSize != 0x88u + LoadedMaterial::kTextureSlots * 4u)
        return fail("Material_Z unpackedSize != 0xAC");

    StreamBufferReader hs(obj.headerData, obj.headerSize);
    StreamBufferReader bs(obj.bodyData, obj.unpackedSize);
    uint32_t nameHash = 0;
    if (!hs.ReadU32(&nameHash))
        return fail("Material_Z header read failed");

    LoadedMaterial* mat = new (std::nothrow) LoadedMaterial();
    if (!mat)
        return fail("out of memory allocating LoadedMaterial");

    memset(mat->record, 0, sizeof(mat->record));
    Wr32LE(mat->record + 0x04, nameHash);
    Wr32LE(mat->record + 0x08, obj.handle);
    if (!bs.ReadBytes(mat->record + 0x0C, 0x88u))
    {
        delete mat;
        return fail("Material_Z body read failed");
    }
    for (uint32_t i = 0; i < LoadedMaterial::kTextureSlots; ++i)
    {
        uint32_t lid = 0;
        if (!bs.ReadU32(&lid))
        {
            delete mat;
            return fail("Material_Z texture link read failed");
        }
        mat->texLinkIds[i] = lid;
        mat->texHandles[i] = 0;
    }
    if (!bs.eof())
    {
        delete mat;
        return fail("Material_Z trailing bytes");
    }

    mat->linkId = obj.linkId;
    mat->nameHash = nameHash;
    mat->handle = obj.handle;
    *outMat = mat;
    return true;
}

bool SkipKeyframerTrack(StreamBufferReader& bs, bool hasFlagWord, uint32_t elemBytes)
{
    uint16_t flag = 0;
    if (hasFlagWord && !bs.ReadU16(&flag))
        return false;
    uint32_t count = 0;
    if (!bs.ReadU32(&count))
        return false;
    if (elemBytes > 0 && count > bs.remaining() / elemBytes)
        return false;
    return bs.Skip(count * elemBytes);
}

bool DecodeMaterialAnimObject(const ObjectRecord& obj, LoadedMaterialAnim** outAnim, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    // ResourceObject_Z::LoadHeader (4 bytes) + MaterialAnim_Z::Load (0x00800570):
    //   1) KeyframerHdl_Z (+0x0C, 0x00804AB0): u32 count, count * {u32 texLinkId, f32 time}
    //   2..9) 8 flagged keyframer tracks: (12B, 12B, 8B, 16B, 16B, 8B, 20B, 20B)
    //   10..11) 2 unflagged keyframer tracks (+0x74, +0x7C, 0x00804B30): u32 count, count * 8B
    //   12) u32 matLinkId (+0x84), f32 maxTime (+0x8C), u8 playFlags (+0x90).
    if (obj.headerSize != 4u)
        return fail("MaterialAnim_Z headerSize != 4");
    StreamBufferReader hs(obj.headerData, obj.headerSize);
    StreamBufferReader bs(obj.bodyData, obj.unpackedSize);
    uint32_t nameHash = 0;
    uint32_t texKeyCount = 0;
    if (!hs.ReadU32(&nameHash) || !bs.ReadU32(&texKeyCount))
        return fail("MaterialAnim_Z header/texKeyCount read failed");
    if (texKeyCount > bs.remaining() / 8u)
        return fail("MaterialAnim_Z texKeyCount exceeds body size");

    LoadedMaterialAnim* anim = new (std::nothrow) LoadedMaterialAnim();
    if (!anim)
        return fail("out of memory allocating LoadedMaterialAnim");
    anim->linkId = obj.linkId;
    anim->nameHash = nameHash;
    anim->handle = obj.handle;
    if (texKeyCount > 0)
    {
        anim->texKeys = static_cast<LoadedMaterialAnim::TexKey*>(calloc(texKeyCount, sizeof(LoadedMaterialAnim::TexKey)));
        if (!anim->texKeys)
        {
            delete anim;
            return fail("out of memory allocating MaterialAnim_Z texKeys");
        }
        anim->texKeyCount = texKeyCount;
        for (uint32_t i = 0; i < texKeyCount; ++i)
        {
            if (!bs.ReadU32(&anim->texKeys[i].texLinkId) || !bs.ReadF32(&anim->texKeys[i].time))
            {
                delete anim;
                return fail("MaterialAnim_Z texKey read failed");
            }
        }
    }

    static const uint32_t kFlaggedTrackStrides[8] = {12u, 12u, 8u, 16u, 16u, 8u, 20u, 20u};
    for (uint32_t s : kFlaggedTrackStrides)
    {
        if (!SkipKeyframerTrack(bs, true, s))
        {
            delete anim;
            return fail("MaterialAnim_Z flagged keyframer track truncated");
        }
    }
    if (!SkipKeyframerTrack(bs, false, 8u) || !SkipKeyframerTrack(bs, false, 8u))
    {
        delete anim;
        return fail("MaterialAnim_Z unflagged keyframer track truncated");
    }
    if (!bs.ReadU32(&anim->matLinkId) || !bs.ReadF32(&anim->maxTime) || !bs.ReadU8(&anim->playFlags) || !bs.eof())
    {
        delete anim;
        return fail("MaterialAnim_Z footer mismatch or trailing bytes");
    }

    *outAnim = anim;
    return true;
}

bool DecodeMaterialObjObject(const ObjectRecord& obj, LoadedMaterialObj** outMo, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    // ResourceObject_Z::LoadHeader (4 bytes) + MaterialObj_Z::Load (0x007B77A0).
    if (obj.headerSize != 4u)
        return fail("MaterialObj_Z headerSize != 4");
    StreamBufferReader hs(obj.headerData, obj.headerSize);
    StreamBufferReader bs(obj.bodyData, obj.unpackedSize);
    uint32_t nameHash = 0;
    uint32_t entryCount = 0;
    if (!hs.ReadU32(&nameHash) || !bs.ReadU32(&entryCount))
        return fail("MaterialObj_Z header/count read failed");
    if (entryCount > bs.remaining() / 8u)
        return fail("MaterialObj_Z entryCount exceeds body size");

    LoadedMaterialObj* mo = new (std::nothrow) LoadedMaterialObj();
    if (!mo)
        return fail("out of memory allocating LoadedMaterialObj");
    mo->linkId = obj.linkId;
    mo->nameHash = nameHash;
    mo->handle = obj.handle;
    if (entryCount > 0)
    {
        mo->entries = static_cast<LoadedMaterialObj::Entry*>(calloc(entryCount, sizeof(LoadedMaterialObj::Entry)));
        if (!mo->entries)
        {
            delete mo;
            return fail("out of memory allocating MaterialObj_Z entries");
        }
        mo->entryCount = entryCount;
    }

    for (uint32_t i = 0; i < entryCount; ++i)
    {
        LoadedMaterialObj::Entry& e = mo->entries[i];
        if (!bs.ReadU32(&e.nameCrc) || !bs.ReadU32(&e.count))
        {
            delete mo;
            return fail("MaterialObj_Z entry truncated");
        }
        if (e.count > bs.remaining() / 4u)
        {
            delete mo;
            return fail("MaterialObj_Z material list exceeds body size");
        }
        if (e.count > 0)
        {
            e.matLinkIds = static_cast<uint32_t*>(calloc(e.count, sizeof(uint32_t)));
            e.matHandles = static_cast<uint32_t*>(calloc(e.count, sizeof(uint32_t)));
            if (!e.matLinkIds || !e.matHandles)
            {
                delete mo;
                return fail("out of memory allocating MaterialObj_Z links");
            }
            for (uint32_t m = 0; m < e.count; ++m)
            {
                if (!bs.ReadU32(&e.matLinkIds[m]))
                {
                    delete mo;
                    return fail("MaterialObj_Z link read failed");
                }
            }
        }
    }
    if (!bs.eof())
    {
        delete mo;
        return fail("MaterialObj_Z trailing bytes");
    }

    *outMo = mo;
    return true;
}

bool DecodeFontsObject(const ObjectRecord& obj, LoadedFont** outFont, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    // ResourceObject_Z::LoadHeader (4 bytes) + Fonts_Z::Load (0x006979F0):
    //   u32 glyphCount, glyphCount * 28-byte glyph records, u32 matCount, matCount * u32 material link-IDs.
    if (obj.headerSize != 4u)
        return fail("Fonts_Z headerSize != 4");
    StreamBufferReader hs(obj.headerData, obj.headerSize);
    StreamBufferReader bs(obj.bodyData, obj.unpackedSize);
    uint32_t nameHash = 0;
    uint32_t glyphCount = 0;
    if (!hs.ReadU32(&nameHash) || !bs.ReadU32(&glyphCount))
        return fail("Fonts_Z header/glyphCount read failed");
    if (glyphCount > bs.remaining() / 28u)
        return fail("Fonts_Z glyphCount exceeds body size");

    LoadedFont* font = new (std::nothrow) LoadedFont();
    if (!font)
        return fail("out of memory allocating LoadedFont");
    font->linkId = obj.linkId;
    font->nameHash = nameHash;
    font->handle = obj.handle;

    if (glyphCount > 0)
    {
        font->rawGlyphs = static_cast<LoadedFont::RawGlyph*>(calloc(glyphCount, sizeof(LoadedFont::RawGlyph)));
        if (!font->rawGlyphs)
        {
            delete font;
            return fail("out of memory allocating Fonts_Z glyphs");
        }
        font->rawGlyphCount = glyphCount;
    }
    for (uint32_t i = 0; i < glyphCount; ++i)
    {
        LoadedFont::RawGlyph& g = font->rawGlyphs[i];
        if (!bs.ReadU32(&g.charKey) || !bs.ReadU32(&g.materialIndex) || !bs.ReadF32(&g.descentOffset) ||
            !bs.ReadF32(&g.x0) || !bs.ReadF32(&g.y0) || !bs.ReadF32(&g.x1) || !bs.ReadF32(&g.y1))
        {
            delete font;
            return fail("Fonts_Z glyph read failed");
        }
    }

    uint32_t matCount = 0;
    if (!bs.ReadU32(&matCount) || matCount > bs.remaining() / 4u)
    {
        delete font;
        return fail("Fonts_Z materialCount invalid");
    }
    if (matCount > 0)
    {
        font->matLinkIds = static_cast<uint32_t*>(calloc(matCount, sizeof(uint32_t)));
        font->matHandles = static_cast<uint32_t*>(calloc(matCount, sizeof(uint32_t)));
        font->pages = new (std::nothrow) LoadedFont::Page[matCount];
        if (!font->matLinkIds || !font->matHandles || !font->pages)
        {
            delete font;
            return fail("out of memory allocating Fonts_Z materials/pages");
        }
        font->materialCount = matCount;
        font->pageCount = matCount;
        for (uint32_t m = 0; m < matCount; ++m)
        {
            if (!bs.ReadU32(&font->matLinkIds[m]))
            {
                delete font;
                return fail("Fonts_Z material link read failed");
            }
        }
    }
    if (!bs.eof())
    {
        delete font;
        return fail("Fonts_Z trailing bytes");
    }

    *outFont = font;
    return true;
}

} // namespace

// ---- Name_Z & UnPack_Z ----------------------------------------------------------------------------------------------

uint32_t NameZGetID(const char* name, uint32_t continueCrc)
{
    if (!name)
        return continueCrc;
    uint32_t crc = continueCrc;
    for (const uint8_t* p = reinterpret_cast<const uint8_t*>(name); *p != 0; ++p)
        crc = (crc >> 8) ^ kNameZCrc32Tab[(CharToLowerZ(*p) ^ crc) & 0xFFu];
    return crc;
}

uint32_t NameZGetIDBytes(const uint8_t* data, size_t len, uint32_t continueCrc)
{
    if (!data)
        return continueCrc;
    uint32_t crc = continueCrc;
    for (size_t i = 0; i < len; ++i)
        crc = (crc >> 8) ^ kNameZCrc32Tab[(CharToLowerZ(data[i]) ^ crc) & 0xFFu];
    return crc;
}

bool UnpackReadHeaderRS(const uint8_t* src, uint32_t srcSize, uint32_t* outUnpackedSize, uint32_t* outPackedSize)
{
    if (!src || srcSize < 8u)
        return false;
    const uint32_t u = Rd32LE(src);
    const uint32_t p = Rd32LE(src + 4);
    if (p < 8u || p > srcSize)
        return false;
    if (outUnpackedSize)
        *outUnpackedSize = u;
    if (outPackedSize)
        *outPackedSize = p;
    return true;
}

bool UnpackDecodeRS(const uint8_t* src, uint32_t srcSize, uint8_t* dst, uint32_t dstCapacity,
                    uint32_t* outUnpackedSize, const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    uint32_t unpackedSize = 0;
    uint32_t packedSize = 0;
    if (!UnpackReadHeaderRS(src, srcSize, &unpackedSize, &packedSize))
        return fail("RS header truncated or packedSize out of bounds");
    if (outUnpackedSize)
        *outUnpackedSize = unpackedSize;
    if (unpackedSize == 0)
        return packedSize == 8u ? true : fail("RS empty output with trailing packed bytes");
    if (!dst || dstCapacity < unpackedSize)
        return fail("RS destination buffer too small");

    uint32_t ip = 8u;
    uint32_t op = 0u;
    while (op < unpackedSize)
    {
        if (ip + 4u > packedSize)
            return fail("RS truncated reading 32-bit flag word");
        uint32_t flags = (static_cast<uint32_t>(src[ip]) << 24) | (static_cast<uint32_t>(src[ip + 1]) << 16) |
                         (static_cast<uint32_t>(src[ip + 2]) << 8) | static_cast<uint32_t>(src[ip + 3]);
        ip += 4u;
        const uint32_t shift = 14u - (flags & 3u);
        const uint32_t mask = 0x3FFFu >> (flags & 3u);

        for (uint32_t bit = 0; bit < 30u; ++bit)
        {
            if ((flags & 0x80000000u) == 0u)
            {
                if (ip >= packedSize)
                    return fail("RS truncated reading literal byte");
                dst[op++] = src[ip++];
            }
            else
            {
                if (ip + 2u > packedSize)
                    return fail("RS truncated reading back-reference token");
                const uint32_t temp = (static_cast<uint32_t>(src[ip]) << 8) | static_cast<uint32_t>(src[ip + 1]);
                ip += 2u;
                const uint32_t dist = (temp & mask) + 1u;
                const uint32_t count = (temp >> shift) + 3u;
                if (dist > op)
                    return fail("RS back-reference distance precedes output start");
                if (count > unpackedSize - op)
                    return fail("RS back-reference overflows unpackedSize");
                for (uint32_t k = 0; k < count; ++k)
                {
                    dst[op] = dst[op - dist];
                    ++op;
                }
            }
            if (op == unpackedSize)
                break;
            flags <<= 1;
        }
    }

    if (ip != packedSize)
        return fail("RS packedSize did not match consumed input bytes");
    return true;
}

// ---- Destructors & helpers ------------------------------------------------------------------------------------------

ObjectRecord::~ObjectRecord()
{
    free(headerData);
    free(bodyData);
}

LoadedBitmap::~LoadedBitmap()
{
    free(pixels);
    free(palette);
}

LoadedMaterialAnim::~LoadedMaterialAnim()
{
    free(texKeys);
}

LoadedMaterialObj::~LoadedMaterialObj()
{
    if (entries)
    {
        for (uint32_t i = 0; i < entryCount; ++i)
        {
            free(entries[i].matLinkIds);
            free(entries[i].matHandles);
        }
        free(entries);
    }
}

LoadedFont::~LoadedFont()
{
    free(rawGlyphs);
    free(matLinkIds);
    free(matHandles);
    delete[] pages;
}

const LoadedFont::RawGlyph* LoadedFont::FindRawGlyph(uint32_t charKey) const
{
    for (uint32_t i = 0; i < rawGlyphCount; ++i)
        if (rawGlyphs[i].charKey == charKey)
            return &rawGlyphs[i];
    return nullptr;
}

int32_t LoadedFont::FindPageForChar(uint8_t latin1Char) const
{
    for (uint32_t p = 0; p < pageCount; ++p)
        if (pages[p].glyphs[latin1Char].visible != 0)
            return static_cast<int32_t>(p);
    return -1;
}

Archive::~Archive()
{
    for (uint32_t i = 0; i < fontCount; ++i)
        delete fonts[i];
    free(fonts);
    for (uint32_t i = 0; i < materialObjCount; ++i)
        delete materialObjs[i];
    free(materialObjs);
    for (uint32_t i = 0; i < materialAnimCount; ++i)
        delete materialAnims[i];
    free(materialAnims);
    for (uint32_t i = 0; i < materialCount; ++i)
        delete materials[i];
    free(materials);
    for (uint32_t i = 0; i < bitmapCount; ++i)
        delete bitmaps[i];
    free(bitmaps);
    for (uint32_t i = 0; i < objectCount; ++i)
        delete objects[i];
    free(objects);
}

bool ValidateBitmapTexturePlan(const LoadedBitmap& bm, TextureCreateDesc* outDesc, uint32_t* outSourceBytes,
                               const char** outWhy)
{
    bitmap::BitmapView view = {};
    bitmap::ReadBitmapView(bm.record, &view);
    bitmap::TexturePlan plan = {};
    if (!bitmap::PlanTexture(view, bm.pixels, bm.pixelSize, &plan, outWhy))
        return false;
    if (plan.pixelOffset > bm.pixelSize || plan.sourceBytes > bm.pixelSize - plan.pixelOffset)
    {
        if (outWhy)
            *outWhy = "planned texture bytes exceed Bitmap_Z payload";
        return false;
    }
    if (outDesc)
        *outDesc = plan.desc;
    if (outSourceBytes)
        *outSourceBytes = plan.sourceBytes;
    return true;
}

int DecodeFontCharKeyToLatin1(uint32_t charKey)
{
    if (charKey < 0x80u)
        return static_cast<int>(charKey);
    // 2-byte UTF-8 sequence packed big-endian by 0x00696ED0: ((b0 << 8) | b1), with b0 = 110xxxxx, b1 = 10xxxxxx.
    if ((charKey & 0xFFFFE0C0u) == 0x0000C080u)
    {
        const uint32_t cp = (((charKey >> 8) & 0x1Fu) << 6) | (charKey & 0x3Fu);
        if (cp >= 0x80u && cp < 0x100u)
            return static_cast<int>(cp);
    }
    return -1;
}

// ---- ResourceRegistry -----------------------------------------------------------------------------------------------

ResourceRegistry::~ResourceRegistry()
{
    Clear();
}

void ResourceRegistry::Clear()
{
    if (g_activeRegistry == this)
        g_activeRegistry = nullptr;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        delete archives_[i];
    free(archives_);
    archives_ = nullptr;
    archiveCount_ = archiveCap_ = 0;

    free(handles_);
    handles_ = nullptr;
    handleCount_ = handleCap_ = 0;
}

uint32_t ResourceRegistry::AllocateHandle(void* enginePtr, void* wrapperPtr, uint32_t linkId, uint32_t archiveIndex,
                                          EntryKind kind)
{
    if (handleCount_ == 0)
    {
        handleCap_ = 64u;
        handles_ = static_cast<HandleEntry*>(malloc(handleCap_ * sizeof(HandleEntry)));
        if (!handles_)
            return 0;
        for (uint32_t i = 0; i < handleCap_; ++i)
            handles_[i] = HandleEntry();
        handleCount_ = 1u; // slot 0 is reserved null sentinel
    }
    if (handleCount_ == handleCap_)
    {
        const uint32_t newCap = handleCap_ * 2u;
        HandleEntry* grown = static_cast<HandleEntry*>(realloc(handles_, newCap * sizeof(HandleEntry)));
        if (!grown)
            return 0;
        for (uint32_t i = handleCap_; i < newCap; ++i)
            grown[i] = HandleEntry();
        handles_ = grown;
        handleCap_ = newCap;
    }
    const uint32_t entry = handleCount_++;
    const uint8_t tag = static_cast<uint8_t>((entry % 251u) + 1u); // non-zero tag byte (0x01..0xFB)
    HandleEntry& dst = handles_[entry];
    dst.enginePtr = enginePtr;
    dst.wrapperPtr = wrapperPtr;
    dst.linkId = linkId;
    dst.archiveIndex = archiveIndex;
    dst.tag = tag;
    dst.kind = kind;
    return (entry << 8) | static_cast<uint32_t>(tag);
}

void* ResourceRegistry::ResolveHandle(uint32_t handle) const
{
    if (handle == 0 || !handles_)
        return nullptr;
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    if (entry == 0 || entry >= handleCount_ || tag == 0 || handles_[entry].tag != tag)
        return nullptr;
    return handles_[entry].enginePtr;
}

uint32_t ResourceRegistry::FindHandleByLinkId(uint32_t linkId) const
{
    if (linkId == 0 || !handles_)
        return 0;
    for (uint32_t e = 1; e < handleCount_; ++e)
        if (handles_[e].linkId == linkId && handles_[e].tag != 0)
            return (e << 8) | static_cast<uint32_t>(handles_[e].tag);
    return 0;
}

uint32_t ResourceRegistry::ResolveLinkForArchive(uint32_t archiveIndex, uint32_t linkId) const
{
    if (linkId == 0 || !handles_)
        return 0;
    // Prefer intra-archive match first so shared link-IDs (such as per-screen placeholder bitmaps) bind to the
    // archive's own instance, then fall back to cross-archive definitions loaded earlier/later in the registry.
    for (uint32_t e = 1; e < handleCount_; ++e)
        if (handles_[e].archiveIndex == archiveIndex && handles_[e].linkId == linkId && handles_[e].tag != 0)
            return (e << 8) | static_cast<uint32_t>(handles_[e].tag);
    return FindHandleByLinkId(linkId);
}

const LoadedBitmap* ResourceRegistry::FindBitmapByHandle(uint32_t handle) const
{
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    if (!handles_ || entry == 0 || entry >= handleCount_ || tag == 0 || handles_[entry].tag != tag ||
        handles_[entry].kind != EntryKind::Bitmap)
        return nullptr;
    return static_cast<const LoadedBitmap*>(handles_[entry].wrapperPtr);
}

LoadedBitmap* ResourceRegistry::FindBitmapByHandle(uint32_t handle)
{
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    if (!handles_ || entry == 0 || entry >= handleCount_ || tag == 0 || handles_[entry].tag != tag ||
        handles_[entry].kind != EntryKind::Bitmap)
        return nullptr;
    return static_cast<LoadedBitmap*>(handles_[entry].wrapperPtr);
}

const LoadedMaterial* ResourceRegistry::FindMaterialByHandle(uint32_t handle) const
{
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    if (!handles_ || entry == 0 || entry >= handleCount_ || tag == 0 || handles_[entry].tag != tag ||
        handles_[entry].kind != EntryKind::Material)
        return nullptr;
    return static_cast<const LoadedMaterial*>(handles_[entry].wrapperPtr);
}

const LoadedMaterialAnim* ResourceRegistry::FindMaterialAnimByHandle(uint32_t handle) const
{
    const uint32_t entry = handle >> 8;
    const uint8_t tag = static_cast<uint8_t>(handle & 0xFFu);
    if (!handles_ || entry == 0 || entry >= handleCount_ || tag == 0 || handles_[entry].tag != tag ||
        handles_[entry].kind != EntryKind::MaterialAnim)
        return nullptr;
    return static_cast<const LoadedMaterialAnim*>(handles_[entry].wrapperPtr);
}

const LoadedMaterial* ResourceRegistry::ResolveMaterialFromHandle(uint32_t handle) const
{
    if (const LoadedMaterial* mat = FindMaterialByHandle(handle))
        return mat;
    if (const LoadedMaterialAnim* anim = FindMaterialAnimByHandle(handle))
        return FindMaterialByHandle(anim->matHandle);
    return nullptr;
}

bool ResourceRegistry::BuildFontGlyphs(const LoadedFont& font, uint32_t materialIndex, FontGlyph outGlyphs[256],
                                       const EngineMaterial** outMaterial, const LoadedBitmap** outBitmap) const
{
    if (!outGlyphs || materialIndex >= font.materialCount)
        return false;
    memset(outGlyphs, 0, sizeof(FontGlyph) * 256u);

    const uint32_t matHandle = font.matHandles[materialIndex];
    const LoadedMaterial* mat = FindMaterialByHandle(matHandle);
    if (!mat)
        return false;
    const LoadedBitmap* bm = FindBitmapByHandle(mat->texHandle(0));
    if (!bm || bm->width() <= 0 || bm->height() <= 0)
        return false;

    if (outMaterial)
        *outMaterial = mat->asEngineMaterial();
    if (outBitmap)
        *outBitmap = bm;

    const float invW = 1.0f / static_cast<float>(bm->width());
    const float invH = 1.0f / static_cast<float>(bm->height());

    // Compute font-wide cap-top Y-bearing and line height across all pages so multi-page fonts
    // (e.g. FONTES.DPC 0xEB0705D3) share one razor-sharp baseline across uppercase, lowercase, and descenders.
    bool hasCapYOff = false;
    float minCapYOff = 0.0f;
    float maxCapBot = 0.0f;
    bool hasAnyYOff = false;
    float minAnyYOff = 0.0f;
    float maxAnyBot = 0.0f;
    for (uint32_t i = 0; i < font.rawGlyphCount; ++i)
    {
        const LoadedFont::RawGlyph& src = font.rawGlyphs[i];
        const int code = DecodeFontCharKeyToLatin1(src.charKey);
        if (code < 0 || code >= 256 || code == ' ' || code == '\n' || code == '~' || code == '^' ||
            code == 0xA3 || code == 0xB5)
            continue;
        const float h = src.y1 - src.y0;
        if (h <= 0.0f)
            continue;
        const float bot = src.descentOffset + h;
        if (!hasAnyYOff || src.descentOffset < minAnyYOff)
            minAnyYOff = src.descentOffset;
        if (!hasAnyYOff || bot > maxAnyBot)
            maxAnyBot = bot;
        hasAnyYOff = true;
        if ((code >= 'A' && code <= 'Z') || (code >= '0' && code <= '9'))
        {
            if (!hasCapYOff || src.descentOffset < minCapYOff)
                minCapYOff = src.descentOffset;
            hasCapYOff = true;
        }
        if ((code >= 'A' && code <= 'Z') || (code >= 'a' && code <= 'z') || (code >= '0' && code <= '9'))
        {
            if (bot > maxCapBot)
                maxCapBot = bot;
        }
    }
    const float baseYOff = hasCapYOff ? minCapYOff : (hasAnyYOff ? minAnyYOff : 0.0f);
    const float rawLineSpan = (maxCapBot > baseYOff) ? (maxCapBot - baseYOff)
                            : ((maxAnyBot > baseYOff) ? (maxAnyBot - baseYOff) : 0.0f);
    int lineHeightInt = (rawLineSpan > 0.0f) ? static_cast<int>(rawLineSpan + 0.5f) : 0;
    if (lineHeightInt > 255)
        lineHeightInt = 255;
    const uint8_t lineHeightByte = static_cast<uint8_t>(lineHeightInt);

    auto quantizeYOffset = [&](float rawDescent) -> int8_t {
        float rel = rawDescent - baseYOff;
        if (rel < -120.0f)
            rel = -120.0f;
        else if (rel > 120.0f)
            rel = 120.0f;
        const float rounded = (rel >= 0.0f) ? (rel + 0.5f) : (rel - 0.5f);
        return static_cast<int8_t>(rounded);
    };

    // Populate space (' ') advance and lineHeight on every page so multi-page strings keep identical word spacing.
    if (const LoadedFont::RawGlyph* sp = font.FindRawGlyph(0x20u))
    {
        FontGlyph& dst = outGlyphs[0x20u];
        dst.advance = sp->x1 - sp->x0;
        dst.height = sp->y1 - sp->y0;
        dst.visible = 0;
        dst.yOffset = 0;
        dst.lineHeight = lineHeightByte;
    }
    else
    {
        outGlyphs[0x20u].lineHeight = lineHeightByte;
    }

    // Exact UV & advance conversion from Fonts_Z::Draw (0x0069883D..0x00698943) & 0x00851ED0:
    //   u = (pixX + 0.25f) / bmWidth, v = (pixY + 0.25f) / bmHeight, advance = x1 - x0, height = y1 - y0.
    //   yOffset = normalized Fonts_Z top Y-bearing (descentOffset - capTop) so baselines align across glyphs.
    for (uint32_t i = 0; i < font.rawGlyphCount; ++i)
    {
        const LoadedFont::RawGlyph& src = font.rawGlyphs[i];
        if (src.materialIndex != materialIndex)
            continue;
        const int code = DecodeFontCharKeyToLatin1(src.charKey);
        if (code < 0 || code >= 256)
            continue;
        // Skip DrawString control codes ('\n', '~', '^', 0xA3 right-align, 0xB5 outline toggle).
        if (code == '\n' || code == '~' || code == '^' || code == 0xA3 || code == 0xB5)
            continue;

        FontGlyph& dst = outGlyphs[code];
        dst.u0 = (src.x0 + 0.25f) * invW;
        dst.v0 = (src.y0 + 0.25f) * invH;
        dst.u1 = (src.x1 + 0.25f) * invW;
        dst.v1 = (src.y1 + 0.25f) * invH;
        dst.advance = src.x1 - src.x0;
        dst.height = src.y1 - src.y0;
        dst.visible = (code == ' ') ? 0 : 1;
        dst.yOffset = (code == ' ') ? 0 : quantizeYOffset(src.descentOffset);
        dst.lineHeight = lineHeightByte;
    }
    return true;
}

void ResourceRegistry::RelinkAll()
{
    // 1. Material_Z::EndLoad (0x006DDCA0) + Material_Z::UpdateFlags (0x00695F70).
    for (uint32_t a = 0; a < archiveCount_; ++a)
    {
        Archive* arc = archives_[a];
        for (uint32_t m = 0; m < arc->materialCount; ++m)
        {
            LoadedMaterial* mat = arc->materials[m];
            uint16_t bits = mat->materialBits();
            bits &= 0xFE00u;
            for (uint32_t s = 0; s < LoadedMaterial::kTextureSlots; ++s)
            {
                const uint32_t h = ResolveLinkForArchive(a, mat->texLinkIds[s]);
                mat->texHandles[s] = h;
                Wr32LE(mat->record + 0x9C + 4u * s, h);
                if (ResolveHandle(h) != nullptr)
                    bits |= static_cast<uint16_t>(1u << s);
            }
            float f8c = 0.0f, f90 = 0.0f;
            memcpy(&f8c, mat->record + 0x8C, 4);
            memcpy(&f90, mat->record + 0x90, 4);
            if (f8c + f90 > 0.0f)
                bits |= 0x0100u;
            Wr16LE(mat->record + 0x44, bits);

            uint32_t flags = mat->materialFlags();
            flags &= ~0x60u;
            if (mat->fade() < 1.0f || (flags & 0x3000u) != 0u)
            {
                flags |= 0x20u; // kMatFlagBlend
            }
            else if ((flags & 0x180000u) != 0u)
            {
                flags |= 0x40u; // alpha test
            }
            else if (const LoadedBitmap* bm0 = FindBitmapByHandle(mat->texHandles[0]))
            {
                if (bm0->alphaKind() == 2u)
                    flags |= 0x20u;
                else if (bm0->alphaKind() == 1u)
                    flags |= 0x40u;
            }
            Wr32LE(mat->record + 0x48, flags);
        }
    }

    // 2. MaterialAnim_Z::EndLoad (0x00800610), MaterialObj_Z::EndLoad (0x007B7840), & Fonts_Z::EndLoad (0x00697AD0).
    for (uint32_t a = 0; a < archiveCount_; ++a)
    {
        Archive* arc = archives_[a];
        for (uint32_t i = 0; i < arc->materialAnimCount; ++i)
        {
            LoadedMaterialAnim* anim = arc->materialAnims[i];
            anim->matHandle = ResolveLinkForArchive(a, anim->matLinkId);
            for (uint32_t k = 0; k < anim->texKeyCount; ++k)
                anim->texKeys[k].texHandle = ResolveLinkForArchive(a, anim->texKeys[k].texLinkId);
        }
        for (uint32_t i = 0; i < arc->materialObjCount; ++i)
        {
            LoadedMaterialObj* mo = arc->materialObjs[i];
            for (uint32_t e = 0; e < mo->entryCount; ++e)
                for (uint32_t m = 0; m < mo->entries[e].count; ++m)
                    mo->entries[e].matHandles[m] = ResolveLinkForArchive(a, mo->entries[e].matLinkIds[m]);
        }
        for (uint32_t i = 0; i < arc->fontCount; ++i)
        {
            LoadedFont* font = arc->fonts[i];
            for (uint32_t m = 0; m < font->materialCount; ++m)
            {
                const uint32_t h = ResolveLinkForArchive(a, font->matLinkIds[m]);
                font->matHandles[m] = h;
                LoadedFont::Page& page = font->pages[m];
                page.loadedMaterial = FindMaterialByHandle(h);
                page.material = nullptr;
                page.bitmap = nullptr;
                BuildFontGlyphs(*font, m, page.glyphs, &page.material, &page.bitmap);
            }
        }
    }
}

bool ResourceRegistry::LoadArchiveFromFile(const char* path, const Archive** outArchive, const char** outWhy)
{
    uint8_t* buf = nullptr;
    size_t sz = 0;
    if (!ReadEntireFile(path, &buf, &sz, outWhy))
        return false;
    const bool ok = LoadArchiveFromMemory(buf, sz, outArchive, outWhy);
    free(buf);
    return ok;
}

bool ResourceRegistry::LoadArchiveFromMemory(const uint8_t* data, size_t size, const Archive** outArchive,
                                             const char** outWhy)
{
    auto fail = [&](const char* msg) {
        if (outWhy)
            *outWhy = msg;
        return false;
    };
    if (outArchive)
        *outArchive = nullptr;
    if (!data || size < kBigFileSectorBytes)
        return fail("DPC buffer shorter than 2048-byte BigFile header sector");
#if SIZE_MAX > 0xFFFFFFFFu
    if (size > 0xFFFFFFFFull)
        return fail("DPC buffer exceeds 32-bit BigFile addressing");
#endif

    // 1. Validate 0x100-byte Asobo BigFile version banner (0x007C3A77 / 0x009C53A0).
    const void* nul = memchr(data, 0, kBigFileVersionBytes);
    if (!nul)
        return fail("DPC 256-byte version banner is not NUL-terminated");
    const size_t verLen = static_cast<size_t>( static_cast<const uint8_t*>(nul) - data );
    if (verLen < 12 || data[0] != 'v' || strstr(reinterpret_cast<const char*>(data), kAsoboBannerSuffix) == nullptr)
        return fail("DPC header does not carry Asobo BigFile banner");
    for (size_t i = verLen; i < kBigFileVersionBytes; ++i)
        if (data[i] != 0)
            return fail("DPC 256-byte version banner has non-zero padding");

    const uint32_t headerFlags = Rd32LE(data + 0x100);
    const uint32_t blockCount = Rd32LE(data + 0x104);
    const uint32_t maxEvenBytes = Rd32LE(data + 0x108);
    const uint32_t maxOddBytes = Rd32LE(data + 0x10C);
    if (blockCount == 0 || blockCount > kBigFileMaxBlocks)
        return fail("DPC blockCount out of valid [1..64] range");

    Archive* arc = new (std::nothrow) Archive();
    if (!arc)
        return fail("out of memory allocating Archive");
    memcpy(arc->version, data, verLen + 1u);
    arc->headerFlags = headerFlags;
    arc->blockCount = blockCount;
    arc->maxEvenBytes = maxEvenBytes;
    arc->maxOddBytes = maxOddBytes;
    for (uint32_t i = 0; i < 5u; ++i)
        arc->streamMeta[i] = Rd32LE(data + 0x720 + i * 4u);
    arc->fileBytes = static_cast<uint32_t>(size);
    arc->isRetailClassSchema = (strncmp(arc->version, "v1.381.", 7) == 0);

    // 2. Parse block table at +0x120 (24 bytes per block) and verify exact sector layout.
    uint32_t curSector = 1u; // block 0 starts at sector 1 (offset 0x800)
    uint32_t totalObjectsExpected = 0;
    for (uint32_t b = 0; b < blockCount; ++b)
    {
        const uint8_t* bp = data + 0x120u + b * 0x18u;
        BlockDesc& bd = arc->blocks[b];
        bd.objectCount = Rd32LE(bp + 0x00);
        bd.paddedBytes = Rd32LE(bp + 0x04);
        bd.dataBytes = Rd32LE(bp + 0x08);
        bd.inplaceOffset = Rd32LE(bp + 0x0C);
        bd.checksum = Rd32LE(bp + 0x10);
        bd.reserved = Rd32LE(bp + 0x14);
        bd.fileOffset = curSector * kBigFileSectorBytes;

        const uint32_t alignedData = (bd.dataBytes + (kBigFileSectorBytes - 1u)) & ~(kBigFileSectorBytes - 1u);
        if (bd.paddedBytes == 0 || (bd.paddedBytes & (kBigFileSectorBytes - 1u)) != 0 || bd.dataBytes > bd.paddedBytes ||
            alignedData != bd.paddedBytes)
        {
            delete arc;
            return fail("DPC block paddedBytes/dataBytes sector alignment mismatch");
        }
        if (static_cast<uint64_t>(bd.fileOffset) + bd.paddedBytes > size)
        {
            delete arc;
            return fail("DPC block extends past end of file");
        }
        curSector += bd.paddedBytes / kBigFileSectorBytes;
        totalObjectsExpected += bd.objectCount;
    }

    const bool hasStreamBank = (arc->streamMeta[0] > 0u);
    if (!hasStreamBank)
    {
        const uint64_t expectedFileBytes = static_cast<uint64_t>(curSector) * kBigFileSectorBytes;
        if (expectedFileBytes != size)
        {
            delete arc;
            return fail("DPC sector accounting does not match total file size");
        }
        arc->accountedFileBytes = static_cast<uint32_t>(expectedFileBytes);
    }
    else
    {
        // StreamBigFileLoader_Z::ReadHeader (0x007DA7A0):
        //   +0x720 streamIndexSectors, +0x724 streamIndexStartSector (== curSector after resident blocks),
        //   +0x73C totalFileBytes (resident blocks + StreamIndex_Z + streamed payload clusters).
        const uint32_t streamIndexStartSector = arc->streamMeta[1];
        const uint32_t declaredTotalFileBytes = Rd32LE(data + 0x73Cu);
        const uint64_t minStreamedFileBytes =
            (static_cast<uint64_t>(curSector) + static_cast<uint64_t>(arc->streamMeta[0])) * kBigFileSectorBytes;
        if (streamIndexStartSector != curSector || size < minStreamedFileBytes ||
            (size & (kBigFileSectorBytes - 1u)) != 0u ||
            (declaredTotalFileBytes != 0u && static_cast<uint64_t>(declaredTotalFileBytes) != size))
        {
            delete arc;
            return fail("DPC streamed-archive sector accounting mismatch");
        }
        arc->accountedFileBytes = static_cast<uint32_t>(size);
    }

    // 3. Walk every block and decompress every object record with 0 framing drift.
    const uint32_t archiveIndex = archiveCount_;
    const uint32_t savedHandleCount = handleCount_;
    auto rollbackAndFail = [&](const char* msg) {
        handleCount_ = savedHandleCount;
        delete arc;
        return fail(msg);
    };
    uint32_t objCap = 0, bmCap = 0, matCap = 0, maCap = 0, moCap = 0, fontCap = 0;

    for (uint32_t b = 0; b < blockCount; ++b)
    {
        const BlockDesc& bd = arc->blocks[b];
        uint32_t pos = bd.fileOffset;
        const uint32_t blockLimit = bd.fileOffset + bd.dataBytes;

        for (uint32_t o = 0; o < bd.objectCount; ++o)
        {
            if (pos + kObjectRecordHeaderBytes > blockLimit)
                return rollbackAndFail("DPC object 24-byte header extends past block dataBytes");
            const uint8_t* op = data + pos;
            const uint32_t dataSize = Rd32LE(op + 0x00);
            const uint32_t headerSize = Rd32LE(op + 0x04);
            const uint32_t unpackedSize = Rd32LE(op + 0x08);
            const uint32_t compressedSize = Rd32LE(op + 0x0C);
            const uint32_t classCrc = Rd32LE(op + 0x10);
            const uint32_t linkId = Rd32LE(op + 0x14);

            if (dataSize > blockLimit - (pos + kObjectRecordHeaderBytes) || headerSize > dataSize)
                return rollbackAndFail("DPC object payload size exceeds block dataBytes");
            const uint32_t rawBodyBytes = dataSize - headerSize;
            if (compressedSize != 0u)
            {
                if (rawBodyBytes != compressedSize)
                    return rollbackAndFail("DPC compressed object headerSize + compressedSize != dataSize");
            }
            else if (rawBodyBytes != unpackedSize)
            {
                return rollbackAndFail("DPC uncompressed object headerSize + unpackedSize != dataSize");
            }

            ObjectRecord* rec = new (std::nothrow) ObjectRecord();
            if (!rec)
                return rollbackAndFail("out of memory allocating ObjectRecord");
            rec->archiveIndex = archiveIndex;
            rec->blockIndex = b;
            rec->indexInBlock = o;
            rec->fileOffset = pos;
            rec->dataSize = dataSize;
            rec->headerSize = headerSize;
            rec->unpackedSize = unpackedSize;
            rec->compressedSize = compressedSize;
            rec->classCrc = classCrc;
            rec->linkId = linkId;

            const uint8_t* hdrSrc = op + kObjectRecordHeaderBytes;
            const uint8_t* bodySrc = hdrSrc + headerSize;
            if (headerSize > 0)
            {
                rec->headerData = static_cast<uint8_t*>(malloc(headerSize));
                if (!rec->headerData)
                {
                    delete rec;
                    return rollbackAndFail("out of memory allocating object headerData");
                }
                memcpy(rec->headerData, hdrSrc, headerSize);
                if (headerSize >= 4u)
                    rec->nameHash = Rd32LE(rec->headerData);
            }
            if (unpackedSize > 0)
            {
                rec->bodyData = static_cast<uint8_t*>(malloc(unpackedSize));
                if (!rec->bodyData)
                {
                    delete rec;
                    return rollbackAndFail("out of memory allocating object bodyData");
                }
                if (compressedSize != 0u)
                {
                    uint32_t actualUnpacked = 0;
                    if (!UnpackDecodeRS(bodySrc, compressedSize, rec->bodyData, unpackedSize, &actualUnpacked, outWhy) ||
                        actualUnpacked != unpackedSize)
                    {
                        delete rec;
                        handleCount_ = savedHandleCount;
                        delete arc;
                        return false;
                    }
                }
                else
                {
                    memcpy(rec->bodyData, bodySrc, unpackedSize);
                }
            }

            if (!PushPtr(arc->objects, arc->objectCount, objCap, rec))
            {
                delete rec;
                return rollbackAndFail("out of memory growing Archive::objects");
            }

            // Decode known retail v1.381.* resource classes and register their live handle pointers.
            if (arc->isRetailClassSchema && classCrc == kClassBitmapZ)
            {
                rec->handle = AllocateHandle(nullptr, nullptr, linkId, archiveIndex, EntryKind::Bitmap);
                LoadedBitmap* bm = nullptr;
                if (!rec->handle || !DecodeBitmapObject(*rec, hasStreamBank, &bm, outWhy) ||
                    !PushPtr(arc->bitmaps, arc->bitmapCount, bmCap, bm))
                {
                    delete bm;
                    handleCount_ = savedHandleCount;
                    delete arc;
                    return false;
                }
                handles_[rec->handle >> 8].enginePtr = bm->asEngineBitmap();
                handles_[rec->handle >> 8].wrapperPtr = bm;
            }
            else if (arc->isRetailClassSchema && classCrc == kClassMaterialZ)
            {
                rec->handle = AllocateHandle(nullptr, nullptr, linkId, archiveIndex, EntryKind::Material);
                LoadedMaterial* mat = nullptr;
                if (!rec->handle || !DecodeMaterialObject(*rec, &mat, outWhy) ||
                    !PushPtr(arc->materials, arc->materialCount, matCap, mat))
                {
                    delete mat;
                    handleCount_ = savedHandleCount;
                    delete arc;
                    return false;
                }
                handles_[rec->handle >> 8].enginePtr = mat->asEngineMaterial();
                handles_[rec->handle >> 8].wrapperPtr = mat;
            }
            else if (arc->isRetailClassSchema && classCrc == kClassMaterialAnimZ)
            {
                rec->handle = AllocateHandle(nullptr, nullptr, linkId, archiveIndex, EntryKind::MaterialAnim);
                LoadedMaterialAnim* anim = nullptr;
                if (!rec->handle || !DecodeMaterialAnimObject(*rec, &anim, outWhy) ||
                    !PushPtr(arc->materialAnims, arc->materialAnimCount, maCap, anim))
                {
                    delete anim;
                    handleCount_ = savedHandleCount;
                    delete arc;
                    return false;
                }
                handles_[rec->handle >> 8].enginePtr = anim;
                handles_[rec->handle >> 8].wrapperPtr = anim;
            }
            else if (arc->isRetailClassSchema && classCrc == kClassMaterialObjZ)
            {
                rec->handle = AllocateHandle(nullptr, nullptr, linkId, archiveIndex, EntryKind::MaterialObj);
                LoadedMaterialObj* mo = nullptr;
                if (!rec->handle || !DecodeMaterialObjObject(*rec, &mo, outWhy) ||
                    !PushPtr(arc->materialObjs, arc->materialObjCount, moCap, mo))
                {
                    delete mo;
                    handleCount_ = savedHandleCount;
                    delete arc;
                    return false;
                }
                handles_[rec->handle >> 8].enginePtr = mo;
                handles_[rec->handle >> 8].wrapperPtr = mo;
            }
            else if (arc->isRetailClassSchema && classCrc == kClassFontsZ)
            {
                rec->handle = AllocateHandle(nullptr, nullptr, linkId, archiveIndex, EntryKind::Font);
                LoadedFont* font = nullptr;
                if (!rec->handle || !DecodeFontsObject(*rec, &font, outWhy) ||
                    !PushPtr(arc->fonts, arc->fontCount, fontCap, font))
                {
                    delete font;
                    handleCount_ = savedHandleCount;
                    delete arc;
                    return false;
                }
                handles_[rec->handle >> 8].enginePtr = font;
                handles_[rec->handle >> 8].wrapperPtr = font;
            }
            else
            {
                rec->handle = AllocateHandle(rec, rec, linkId, archiveIndex, EntryKind::RawObject);
                if (!rec->handle)
                    return rollbackAndFail("out of memory allocating handle entry");
            }

            pos += kObjectRecordHeaderBytes + dataSize;
        }

        if (pos != blockLimit)
            return rollbackAndFail("DPC block consumed object bytes did not equal block dataBytes");
    }

    if (arc->objectCount != totalObjectsExpected)
        return rollbackAndFail("DPC total object count mismatch");

    if (!PushPtr(archives_, archiveCount_, archiveCap_, arc))
        return rollbackAndFail("out of memory growing ResourceRegistry::archives");

    RelinkAll();
    if (outArchive)
        *outArchive = arc;
    return true;
}

uint32_t ResourceRegistry::totalObjects() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->objectCount;
    return n;
}

uint32_t ResourceRegistry::totalBitmaps() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->bitmapCount;
    return n;
}

uint32_t ResourceRegistry::totalMaterials() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->materialCount;
    return n;
}

uint32_t ResourceRegistry::totalMaterialAnims() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->materialAnimCount;
    return n;
}

uint32_t ResourceRegistry::totalMaterialObjs() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->materialObjCount;
    return n;
}

uint32_t ResourceRegistry::totalFonts() const
{
    uint32_t n = 0;
    for (uint32_t i = 0; i < archiveCount_; ++i)
        n += archives_[i]->fontCount;
    return n;
}

void ResourceRegistry::SetActive(const ResourceRegistry* registry)
{
    g_activeRegistry = registry;
}

const ResourceRegistry* ResourceRegistry::Active()
{
    return g_activeRegistry;
}

void* ResourceRegistry::ResolveActiveHandle(uint32_t handle)
{
    return g_activeRegistry ? g_activeRegistry->ResolveHandle(handle) : nullptr;
}

} // namespace dpc
} // namespace fuelgx
