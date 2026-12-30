// See bitmap_adapt.h. No sceGxm call here; compiled into the library and into the host test.
#include "bitmap_adapt.h"

#include <string.h>

namespace fuelgx
{
namespace bitmap
{

namespace
{
uint32_t Rd32(const uint8_t* p)
{
    uint32_t v;
    memcpy(&v, p, 4);
    return v;
}
uint32_t Max1(uint32_t x) { return x ? x : 1; }
} // namespace

void ReadBitmapView(const uint8_t* r, BitmapView* o)
{
    o->nameHash = Rd32(r + kOffNameHash);
    o->dataAddr = Rd32(r + kOffData);
    memcpy(&o->slot, r + kOffSlot, 2);
    memcpy(&o->kind, r + kOffKind, 2);
    o->width = (int32_t)Rd32(r + kOffWidth);
    o->height = (int32_t)Rd32(r + kOffHeight);
    o->dataSize = (int32_t)Rd32(r + kOffDataSize);
    memcpy(&o->lodBias, r + kOffLodBias, 4);
    o->mipsMinusOne = r[kOffMipsMinusOne];
    o->formatCode = r[kOffFormat];
}

uint32_t LevelBytes(const TextureFormatRow& f, uint32_t w, uint32_t h, uint32_t srcBytesPerTexel)
{
    if (f.blockBytes)
        return Max1((w + 3) / 4) * Max1((h + 3) / 4) * f.blockBytes;
    return w * h * (srcBytesPerTexel ? srcBytesPerTexel : f.bitsPerPixel / 8u);
}

bool ParseDds(const uint8_t* d, uint32_t size, DdsInfo* out, const char** why)
{
    auto fail = [&](const char* m) {
        if (why) *why = m;
        return false;
    };
    if (!d || size < 128) return fail("DDS shorter than its header");
    if (memcmp(d, "DDS ", 4) != 0 || Rd32(d + 4) != 124) return fail("not a DDS header");
    const uint32_t flags = Rd32(d + 8), h = Rd32(d + 12), w = Rd32(d + 16), mips = Rd32(d + 28);
    const uint32_t pfFlags = Rd32(d + 80), fourcc = Rd32(d + 84), bits = Rd32(d + 88);
    const uint32_t caps2 = Rd32(d + 112);
    if (!(flags & 0x2) || !(flags & 0x4) || !w || !h) return fail("DDS without a size");
    if (caps2 & 0x200) return fail("DDS cube map (the original has no cube path for code 30)");
    if (caps2 & 0x200000) return fail("DDS volume texture");
    uint8_t fmt = 0;
    if (pfFlags & 0x4) // DDPF_FOURCC
    {
        if (fourcc == 0x31545844) fmt = 14;      // 'DXT1'
        else if (fourcc == 0x33545844) fmt = 15; // 'DXT3'
        else if (fourcc == 0x35545844) fmt = 16; // 'DXT5'
        else return fail("DDS four-character code is not DXT1 / DXT3 / DXT5 (DX10 header and others refused)");
    }
    else if ((pfFlags & 0x40) && bits == 32 && Rd32(d + 92) == 0x00FF0000u && Rd32(d + 96) == 0x0000FF00u &&
             Rd32(d + 100) == 0x000000FFu && (pfFlags & 0x1) && Rd32(d + 104) == 0xFF000000u)
        fmt = 12; // A8R8G8B8
    else
        return fail("DDS pixel format is not A8R8G8B8 or DXT1 / DXT3 / DXT5");
    out->width = w;
    out->height = h;
    out->mips = (flags & 0x20000) && mips ? mips : 1; // DDSD_MIPMAPCOUNT
    out->engineFormat = fmt;
    out->dataOffset = 128;
    return true;
}

void Expand24To32(const uint8_t* src, uint32_t texels, uint8_t* dst)
{
    for (uint32_t i = 0; i < texels; ++i)
    {
        dst[0] = src[0];
        dst[1] = src[1];
        dst[2] = src[2];
        dst[3] = 0;
        dst += 4;
        src += 3;
    }
}

bool PlanTexture(const BitmapView& bm, const uint8_t* data, uint32_t dataSize, TexturePlan* out, const char** why)
{
    auto fail = [&](const char* m) {
        if (why) *why = m;
        return false;
    };
    *out = TexturePlan();
    out->lodBias = kD3dMipLodBias + bm.lodBias;
    uint32_t w = bm.width > 0 ? (uint32_t)bm.width : 0, h = bm.height > 0 ? (uint32_t)bm.height : 0;
    uint8_t code = bm.formatCode;
    uint32_t mips = (uint32_t)bm.mipsMinusOne + 1u; // T3: the field holds levels - 1
    if (code == kFormatDds)
    {
        DdsInfo di;
        if (!ParseDds(data, dataSize, &di, why)) return false;
        code = di.engineFormat;
        w = di.width;
        h = di.height;
        mips = di.mips;
        out->pixelOffset = di.dataOffset;
    }
    const TextureFormatRow* f = FindTextureFormat(code);
    if (!f || f->gxmFormat == kNoGxmFormat) return fail("engine format code has no GXM equivalent (24, 30 inside, unknown)");
    if (!w || !h) return fail("bitmap without a size");
    if (bm.kind != kKind2D && bm.kind != kKindCube) return fail("bitmap kind is neither 2D (0) nor cube (2)");

    out->desc.engineFormat = code;
    out->desc.width = (uint16_t)w;
    out->desc.height = (uint16_t)h;
    const bool dds = bm.formatCode == kFormatDds;
    if (bm.kind == kKindCube)
    {
        // T7: six faces of level 0 only, faces in D3D order; no mip data is uploaded, so one level is created.
        out->desc.cube = true;
        out->desc.mipCount = 1;
        out->sourceBytes = 6 * LevelBytes(*f, w, h);
        return true;
    }
    out->desc.mipCount = (uint8_t)(mips > 13 ? 13 : mips);
    out->expand24 = code == kFormatX8R8G8B8 && !dds;
    uint32_t total = 0;
    for (uint32_t l = 0; l < mips; ++l)
        total += LevelBytes(*f, Max1(w >> l), Max1(h >> l), out->expand24 ? 3u : 0u);
    out->sourceBytes = total;
    return true;
}

} // namespace bitmap
} // namespace fuelgx
