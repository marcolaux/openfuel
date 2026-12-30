// Texture path: slot table, creation from a bitmap description, GXM layout (linear / swizzled), sampler state, bind.
// The renderer interface has no texture-creation virtual (docs/INTERFACE.md open question 1); the entry point is
// CreateTextureSlot in fuelgx/gxm_textures.h. Checked with samples/backend_texture, see docs/BACKEND.md.
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>

#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <new>

#include "fuelgx/load_turn.h"
#include "fuelgx/upload_meter.h"
#include "fuelgx/upload_pieces.h"
#include "fuelgx/tunable.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/gxm_textures.h"
#include "gxm_internal.h"
#include "gxm_shader_build.h"
#include "gxm_targets_internal.h"

// ---------------------------------------------------------------------------------------------------------
// Slot table
// ---------------------------------------------------------------------------------------------------------
namespace
{
using namespace fuelgx;
using namespace fuelgx::gxm;

constexpr uint32_t kMaxSlots = 4096;
constexpr uint32_t kMaxDeferred = 512;
constexpr uint64_t kDeferMicros = 250000; // GPU may read a released texture for up to ~3 queued frames

struct Slot
{
    Texture tex;
    SceGxmTexture cachedTex;
    SamplerState cachedState;
    bool cacheValid = false;
    bool linearStrided = false;
    bool used = false;
    uint8_t mips = 1;
    bool cube = false;
    uint8_t minAlpha = 0; // minimum mip-0 alpha (255 = guaranteed opaque, alpha test cannot discard)
};

inline bool SameSamplerState(const SamplerState& a, const SamplerState& b)
{
    return a.minFilter == b.minFilter && a.magFilter == b.magFilter && a.mipFilter == b.mipFilter &&
           a.addrU == b.addrU && a.addrV == b.addrV && a.lodBiasRaw == b.lodBiasRaw && a.lodBias == b.lodBias;
}
Slot* g_slots = nullptr;
uint16_t g_serials[kMaxSlots]; // of each slot: goes up when it holds another texture, or none
uint32_t g_nextSlot = 0;

struct Deferred
{
    GpuBlock mem;
    uint64_t when = 0;
};
Deferred g_deferred[kMaxDeferred];
uint32_t g_deferredCount = 0;

inline uint32_t Align(uint32_t x, uint32_t a) { return (x + a - 1) & ~(a - 1); }
inline bool IsPot(uint32_t x) { return x && !(x & (x - 1)); }
inline uint32_t Log2(uint32_t x)
{
    uint32_t n = 0;
    while ((1u << n) < x)
        n++;
    return n;
}
inline uint32_t Max1(uint32_t x) { return x ? x : 1; }

tune::Tunable g_failTextures("failtex", 0); // for tests: the first N textures from now on are refused, as without memory

void ReapDeferred(bool all)
{
    const uint64_t now = sceKernelGetProcessTimeWide();
    uint32_t keep = 0;
    for (uint32_t i = 0; i < g_deferredCount; ++i)
    {
        if (all || now - g_deferred[i].when >= kDeferMicros)
            GpuBlockFree(g_deferred[i].mem);
        else
            g_deferred[keep++] = g_deferred[i];
    }
    for (uint32_t i = keep; i < g_deferredCount; ++i)
        g_deferred[i] = Deferred();
    g_deferredCount = keep;
}

// Where the next texture goes: user memory first. When little of it is left the rest is for vertices and indices, which have
// no other place, and textures go to the video memory, half of which nobody uses; a part of that stays for render targets.
int TextureMemoryKind(uint32_t bytes)
{
    constexpr uint64_t kUserReserve = 24u * 1024u * 1024u, kVideoReserve = 16u * 1024u * 1024u;
    SceKernelFreeMemorySizeInfo free;
    memset(&free, 0, sizeof(free));
    free.size = sizeof(free);
    // Below zero when the program has more than its share (seen on the console: -1 MiB). Without a sign that is 4 GiB.
    if (sceKernelGetFreeMemorySize(&free) < 0 || static_cast<int64_t>(free.size_user) >= static_cast<int64_t>(kUserReserve + bytes))
        return FUELGX_MEM_LPDDR;
    return static_cast<int64_t>(free.size_cdram) >= static_cast<int64_t>(kVideoReserve + bytes) ? FUELGX_MEM_CDRAM : FUELGX_MEM_LPDDR;
}

// Byte size of one level of `w` x `h` in the source (tight) layout.
uint32_t LevelBytesTight(const TextureFormatRow& f, uint32_t w, uint32_t h)
{
    if (f.blockBytes)
        return Max1((w + 3) / 4) * Max1((h + 3) / 4) * f.blockBytes;
    return w * h * (f.bitsPerPixel / 8u);
}

// Morton (Z-order) offset tables for the swizzled layout. Element = texel, or 4x4 block for UBC. For a W x H grid
// (both powers of two) the low m = min(log W, log H) bits of x and y interleave (y in the even bits, x in the odd
// bits), the remaining high bits of the longer axis sit above them. Observed in Vita3K only (x in the even bits
// gave swapped top-right / bottom-left quadrants there); not seen on a console. docs/BACKEND.md.
void BuildMortonTables(uint32_t gw, uint32_t gh, uint32_t* xo, uint32_t* yo)
{
    const uint32_t nx = Log2(gw), ny = Log2(gh), m = nx < ny ? nx : ny;
    for (uint32_t x = 0; x < gw; ++x)
    {
        uint32_t o = 0;
        for (uint32_t b = 0; b < m; ++b)
            o |= ((x >> b) & 1u) << (2 * b + 1);
        o |= (x >> m) << (2 * m);
        xo[x] = o;
    }
    for (uint32_t y = 0; y < gh; ++y)
    {
        uint32_t o = 0;
        for (uint32_t b = 0; b < m; ++b)
            o |= ((y >> b) & 1u) << (2 * b);
        o |= (y >> m) << (2 * m);
        yo[y] = o;
    }
}

// Copies one level from tight rows to the Morton layout at `dst`, or only the rows of elements from `*row` on, about `most` bytes of them:
// then `*row` is where it goes on, 0 when the level is done.
bool SwizzleLevel(const TextureFormatRow& f, uint32_t w, uint32_t h, const uint8_t* src, uint8_t* dst, uint32_t* row = nullptr,
                  uint32_t most = UINT32_MAX)
{
    const uint32_t es = f.blockBytes ? f.blockBytes : f.bitsPerPixel / 8u;
    const uint32_t gw = f.blockBytes ? Max1(w / 4) : w, gh = f.blockBytes ? Max1(h / 4) : h;
    uint32_t* tab = (uint32_t*)malloc((gw + gh) * sizeof(uint32_t));
    if (!tab)
        return false;
    uint32_t *xo = tab, *yo = tab + gw;
    BuildMortonTables(gw, gh, xo, yo);
    // `dst` is not cached, single small writes there are slow. A square of 8 x 8 elements lies in one piece: it is put in
    // order here and goes there in one copy.
    if (gw >= 8u && gh >= 8u && es <= 16u)
    {
        alignas(16) uint8_t square[64u * 16u];
        const uint32_t from = row ? *row : 0u, bands = Max1(most / (8u * gw * es));
        const uint32_t end = bands < (gh - from) / 8u ? from + bands * 8u : gh;
        if (row)
            *row = end < gh ? end : 0u;
        for (uint32_t y = from; y < end; y += 8u)
            for (uint32_t x = 0; x < gw; x += 8u)
            {
                for (uint32_t j = 0; j < 8u; ++j)
                {
                    const uint8_t* line = src + ((size_t)(y + j) * gw + x) * es;
                    if (es == 8u)
                        for (uint32_t i = 0; i < 8u; ++i)
                            memcpy(square + (xo[i] | yo[j]) * 8u, line + i * 8u, 8u);
                    else if (es == 16u)
                        for (uint32_t i = 0; i < 8u; ++i)
                            memcpy(square + (xo[i] | yo[j]) * 16u, line + i * 16u, 16u);
                    else
                        for (uint32_t i = 0; i < 8u; ++i)
                            memcpy(square + (xo[i] | yo[j]) * es, line + i * es, es);
                }
                memcpy(dst + (size_t)(xo[x] | yo[y]) * es, square, 64u * es);
            }
    }
    else
        for (uint32_t y = 0; y < gh; ++y)
            for (uint32_t x = 0; x < gw; ++x)
                memcpy(dst + (size_t)(xo[x] | yo[y]) * es, src + ((size_t)y * gw + x) * es, es);
    free(tab);
    return true;
}

// The large texture that is filled over several pictures: one at a time (gxm_internal.h, FillLater).
struct TextureFill
{
    const TextureFormatRow* format = nullptr; // null: none
    uint16_t slot = kNoTextureSlot;
    uint8_t engineFormat = 0u, minAlpha = 255u; // of the rows of level 0 so far
    uint32_t w = 0u, h = 0u, mips = 0u, level = 0u, row = 0u;
    const uint8_t* src = nullptr;
    uint8_t* dst = nullptr;
    std::vector<uint8_t> pixels; // `src` lies in one of the two
    uint8_t* allocated = nullptr;
};
TextureFill g_fill;
bool g_fillLater = false;

void EndFill()
{
    free(g_fill.allocated);
    g_fill = TextureFill();
}

bool ValidSlot(uint16_t id) { return g_slots && id < kMaxSlots && g_slots[id].used; }

uint8_t ComputeMinAlpha(uint8_t engineFormat, uint32_t w, uint32_t h, const uint8_t* src)
{
    if (!src || !w || !h)
        return 0u;
    if (engineFormat == 8u || engineFormat == 13u || engineFormat == 20u || engineFormat == 26u)
        return 255u; // R5G6B5 / X8R8G8B8 / R32F / L8: hardware swizzle forces alpha = 1
    if (engineFormat == 14u)
    {
        // DXT1 / BC1: transparent texel exists iff c0 <= c1 and any 2-bit index == 3.
        const uint32_t blocks = Max1((w + 3u) / 4u) * Max1((h + 3u) / 4u);
        for (uint32_t i = 0; i < blocks; ++i)
        {
            const uint8_t* b = src + (size_t)i * 8u;
            const uint16_t c0 = (uint16_t)(b[0] | (b[1] << 8));
            const uint16_t c1 = (uint16_t)(b[2] | (b[3] << 8));
            if (c0 <= c1)
            {
                const uint32_t idx = (uint32_t)b[4] | ((uint32_t)b[5] << 8) | ((uint32_t)b[6] << 16) |
                                     ((uint32_t)b[7] << 24);
                if ((idx & (idx >> 1) & 0x55555555u) != 0u)
                    return 0u;
            }
        }
        return 255u;
    }
    if (engineFormat == 15u)
    {
        // DXT3 / BC2: 8-byte explicit 4-bit alpha block per 16-byte block.
        const uint32_t blocks = Max1((w + 3u) / 4u) * Max1((h + 3u) / 4u);
        uint8_t minNib = 15u;
        for (uint32_t i = 0; i < blocks; ++i)
        {
            const uint8_t* b = src + (size_t)i * 16u;
            for (int k = 0; k < 8; ++k)
            {
                const uint8_t lo = b[k] & 0x0Fu, hi = b[k] >> 4;
                if (lo < minNib) minNib = lo;
                if (hi < minNib) minNib = hi;
                if (minNib == 0u) return 0u;
            }
        }
        return (uint8_t)(minNib * 17u);
    }
    if (engineFormat == 16u || engineFormat == 17u)
    {
        // DXT5 / BC3: 2-byte endpoints + 48-bit 3-bit indices per 16-byte block.
        const uint32_t blocks = Max1((w + 3u) / 4u) * Max1((h + 3u) / 4u);
        uint8_t minA = 255u;
        for (uint32_t i = 0; i < blocks; ++i)
        {
            const uint8_t* b = src + (size_t)i * 16u;
            uint8_t pal[8];
            pal[0] = b[0];
            pal[1] = b[1];
            if (pal[0] > pal[1])
            {
                for (int k = 0; k < 6; ++k)
                    pal[2 + k] = (uint8_t)(((6 - k) * (int)pal[0] + (1 + k) * (int)pal[1]) / 7);
            }
            else
            {
                for (int k = 0; k < 4; ++k)
                    pal[2 + k] = (uint8_t)(((4 - k) * (int)pal[0] + (1 + k) * (int)pal[1]) / 5);
                pal[6] = 0u;
                pal[7] = 255u;
            }
            uint64_t bits = 0;
            for (int k = 0; k < 6; ++k)
                bits |= (uint64_t)b[2 + k] << (8 * k);
            for (int k = 0; k < 16; ++k)
            {
                const uint8_t a = pal[(bits >> (3 * k)) & 7u];
                if (a < minA)
                {
                    minA = a;
                    if (minA == 0u) return 0u;
                }
            }
        }
        return minA;
    }
    if (engineFormat == 12u)
    {
        // A8R8G8B8 (little-endian BGRA: alpha in byte 3).
        const uint32_t n = w * h;
        uint8_t minA = 255u;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint8_t a = src[(size_t)i * 4u + 3u];
            if (a < minA)
            {
                minA = a;
                if (minA == 0u) return 0u;
            }
        }
        return minA;
    }
    if (engineFormat == 7u)
    {
        const uint32_t n = w * h;
        for (uint32_t i = 0; i < n; ++i)
            if ((src[(size_t)i * 2u + 1u] & 0x80u) == 0u)
                return 0u;
        return 255u;
    }
    if (engineFormat == 10u)
    {
        const uint32_t n = w * h;
        uint8_t minNib = 15u;
        for (uint32_t i = 0; i < n; ++i)
        {
            const uint8_t a = src[(size_t)i * 2u + 1u] >> 4;
            if (a < minNib) minNib = a;
            if (minNib == 0u) return 0u;
        }
        return (uint8_t)(minNib * 17u);
    }
    return 0u;
}

} // namespace

namespace fuelgx
{

uint16_t CreateTextureSlot(const TextureCreateDesc& d)
{
    FinishSubmitFor("CreateTextureSlot");
    const load_turn::Hold turn("new texture");
    const TextureFormatRow* f = FindTextureFormat(d.engineFormat);
    if (!f || f->gxmFormat == kNoGxmFormat || (!f->blockBytes && !f->bitsPerPixel))
    {
        FUELGX_LOG("CreateTextureSlot: engine format %u has no GXM equivalent\n", (unsigned)d.engineFormat);
        return kNoTextureSlot;
    }
    const uint32_t w = d.width, h = d.height, mips = d.mipCount ? d.mipCount : 1;
    if (!w || !h || w > 4096 || h > 4096 || mips > 13)
    {
        FUELGX_LOG("CreateTextureSlot: bad size %u x %u, %u level(s)\n", w, h, mips);
        return kNoTextureSlot;
    }
    const bool pot = IsPot(w) && IsPot(h);
    // Real PS Vita GXM rejects REPEAT / MIRROR on LINEAR_STRIDED textures (leaving them clamped); power-of-two textures
    // under Auto therefore use Swizzled (Morton order), while NPOT 1-level textures stay linear via sceGxmTextureInitLinear.
    const bool swizzled = d.layout == TextureLayout::Swizzled || (d.layout == TextureLayout::Auto && pot) ||
                          mips > 1 || d.cube || f->blockBytes;
    if (swizzled && !pot)
    {
        FUELGX_LOG("CreateTextureSlot: %u x %u needs the swizzled layout (mip chain, cube, block compressed) but is not "
                   "a power of two; not supported\n", w, h);
        return kNoTextureSlot;
    }
    if (d.cube && w != h)
    {
        FUELGX_LOG("CreateTextureSlot: cube map must be square\n");
        return kNoTextureSlot;
    }
    if (f->blockBytes && (w < 4 || h < 4))
    {
        FUELGX_LOG("CreateTextureSlot: block compressed texture smaller than 4 x 4\n");
        return kNoTextureSlot;
    }
    if (mips > Log2(w > h ? w : h) + 1)
    {
        FUELGX_LOG("CreateTextureSlot: %u levels is more than %u x %u has\n", mips, w, h);
        return kNoTextureSlot;
    }

    if (!g_slots)
    {
        g_slots = new (std::nothrow) Slot[kMaxSlots];
        if (!g_slots)
            return kNoTextureSlot;
    }
    ReapDeferred(false);
    uint32_t id = kMaxSlots;
    for (uint32_t i = 0; i < kMaxSlots; ++i)
    {
        const uint32_t c = (g_nextSlot + i) % kMaxSlots;
        if (!g_slots[c].used)
        {
            id = c;
            break;
        }
    }
    if (id == kMaxSlots)
    {
        FUELGX_LOG("CreateTextureSlot: slot table full (%u)\n", kMaxSlots);
        return kNoTextureSlot;
    }

    // Destination sizes. Linear: padded stride (8 pixels, the sceGxmTextureInitLinear convention), one level.
    // Swizzled: levels back to back, tight, level 0 first; cube faces back to back at the size of one chain.
    const uint32_t bpp = f->bitsPerPixel / 8u;
    const uint32_t stride = Align(w, 8) * bpp;
    uint32_t chainBytes = 0, srcChainBytes = 0;
    for (uint32_t l = 0; l < mips; ++l)
    {
        const uint32_t lw = Max1(w >> l), lh = Max1(h >> l);
        srcChainBytes += LevelBytesTight(*f, lw, lh);
        chainBytes += LevelBytesTight(*f, f->blockBytes ? Max1(lw / 4) * 4 : lw, f->blockBytes ? Max1(lh / 4) * 4 : lh);
    }
    const uint32_t faces = d.cube ? 6 : 1;
    const uint32_t srcFaceBytes = d.cube ? LevelBytesTight(*f, w, h) : srcChainBytes; // cube: level 0 only
    // Cube face stride, as observed in Vita3K (cube probes of samples/backend_texture): the tight size of the FULL mip
    // chain down to 1x1 whatever the mip count, rounded up to 2048 bytes once it is large. Tight up to 340 bytes (8x8 of
    // 4 bytes), rounded from 680 (8x8 of 8 bytes); the limit in between is not known. A block smaller than
    // faces * stride makes the last faces read foreign memory. Checked on a console for 4 byte texels only.
    uint32_t fullChain = 0;
    for (uint32_t l = 0; l <= Log2(w > h ? w : h); ++l)
    {
        const uint32_t lw = Max1(w >> l), lh = Max1(h >> l);
        fullChain += LevelBytesTight(*f, f->blockBytes ? Max1(lw / 4) * 4 : lw, f->blockBytes ? Max1(lh / 4) * 4 : lh);
    }
    const uint32_t faceStride = d.cube ? gxm::CubeFaceStride(fullChain)
                                       : Align(chainBytes, 4);
    const uint32_t total = swizzled ? faceStride * faces : stride * h;

    upload_meter::Laps laps;
    Slot& s = g_slots[id];
    s.tex = Texture();
    static uint32_t refused = 0u;
    const bool refuse = refused < static_cast<uint32_t>(std::max(g_failTextures.get(), 0));
    refused += refuse ? 1u : 0u;
    if (refuse || !GpuBlockAlloc(s.tex.mem, TextureMemoryKind(total), total, 4096, SCE_GXM_MEMORY_ATTRIB_READ))
    {
        // At a change of races the old textures still wait for the GPU (kDeferMicros) when the new ones come.
        if (refuse || g_deferredCount == 0u || !g_tt.ctx || (g_tt.active >= 0 && g_tt.t[g_tt.active].sceneOpen))
            return kNoTextureSlot;
        sceGxmFinish(g_tt.ctx);
        ReapDeferred(true);
        if (!GpuBlockAlloc(s.tex.mem, TextureMemoryKind(total), total, 4096, SCE_GXM_MEMORY_ATTRIB_READ))
            return kNoTextureSlot;
    }
    laps.To(&upload_meter::sums.memoryUs);
    uint8_t* dst = (uint8_t*)s.tex.mem.base;
    const bool later = g_fillLater && !g_fill.format && d.pixels && swizzled && !d.cube && total > gxm::kFillAtOnce;
    if (later)
    {
        g_fill.format = f, g_fill.slot = static_cast<uint16_t>(id);
        g_fill.engineFormat = d.engineFormat, g_fill.w = w, g_fill.h = h, g_fill.mips = mips;
        g_fill.src = static_cast<const uint8_t*>(d.pixels), g_fill.dst = dst;
    }
    else
        memset(dst, 0, total);

    if (d.pixels && !later)
    {
        const uint8_t* src = (const uint8_t*)d.pixels;
        if (!swizzled)
        {
            for (uint32_t y = 0; y < h; ++y)
                memcpy(dst + (size_t)y * stride, src + (size_t)y * w * bpp, w * bpp);
        }
        else
        {
            for (uint32_t face = 0; face < faces; ++face)
            {
                uint8_t* fd = dst + (size_t)face * faceStride;
                const uint8_t* fs = src + (size_t)face * srcFaceBytes;
                // Cube input is level 0 of each face only (CONVENTIONS_CHECK T7); levels above 0 stay zero.
                for (uint32_t l = 0; l < (d.cube ? 1u : mips); ++l)
                {
                    const uint32_t lw = Max1(w >> l), lh = Max1(h >> l);
                    if (!SwizzleLevel(*f, lw, lh, fs, fd))
                    {
                        GpuBlockFree(s.tex.mem);
                        return kNoTextureSlot;
                    }
                    fs += LevelBytesTight(*f, lw, lh);
                    fd += LevelBytesTight(*f, f->blockBytes ? Max1(lw / 4) * 4 : lw, f->blockBytes ? Max1(lh / 4) * 4 : lh);
                }
            }
        }
    }

    laps.To(&upload_meter::sums.copyUs);

    int r;
    const SceGxmTextureFormat fmt = (SceGxmTextureFormat)f->gxmFormat;
    if (d.cube)
        r = sceGxmTextureInitCube(&s.tex.tex, dst, fmt, w, h, mips);
    else if (swizzled)
        r = sceGxmTextureInitSwizzled(&s.tex.tex, dst, fmt, w, h, mips);
    else
        r = sceGxmTextureInitLinear(&s.tex.tex, dst, fmt, w, h, 1);
    if (r < 0)
    {
        FUELGX_LOG("FAIL sceGxmTexture%s (format %u, %u x %u, %u level(s)) -> 0x%08X\n",
                   d.cube ? "InitCube" : swizzled ? "InitSwizzled" : "InitLinear", (unsigned)d.engineFormat, w, h,
                   mips, (unsigned)r);
        if (later)
            EndFill();
        GpuBlockFree(s.tex.mem);
        return kNoTextureSlot;
    }
    s.tex.valid = true;
    s.cacheValid = false;
    s.linearStrided = false;
    s.used = true;
    ++g_serials[id];
    s.mips = (uint8_t)mips;
    s.cube = d.cube;
    laps.Skip();
    s.minAlpha = (!d.cube && d.pixels && !later) ? ComputeMinAlpha(d.engineFormat, w, h, static_cast<const uint8_t*>(d.pixels)) : 0u;
    laps.To(&upload_meter::sums.alphaUs);
    if (laps.On())
        ++upload_meter::sums.textures, upload_meter::sums.textureKiB += total / 1024u;
    g_nextSlot = id + 1;
    return (uint16_t)id;
}

bool IsTextureSlotValid(uint16_t slot) { return ValidSlot(slot); }

void FlushReleasedTextures() { ReapDeferred(true); }

int FreeGraphicsMemoryMiB()
{
    SceKernelFreeMemorySizeInfo free;
    memset(&free, 0, sizeof(free));
    free.size = sizeof(free);
    if (sceKernelGetFreeMemorySize(&free) < 0)
        return 0;
    return static_cast<int>((static_cast<int64_t>(free.size_user) + static_cast<int64_t>(free.size_cdram)) / (1024 * 1024));
}

void GiveBackReleased()
{
    const load_turn::Hold turn("giving back memory");
    FinishSubmit();
    if (!g_tt.ctx || (g_tt.active >= 0 && g_tt.t[g_tt.active].sceneOpen))
        return;
    sceGxmFinish(g_tt.ctx);
    ReapDeferred(true);
    gxm::FreeReleasedBuffers();
}

void GxmRenderer::ReleaseTextureSlot(uint32_t slotId)
{
    const load_turn::Hold turn("texture release");
    if (slotId >= kMaxSlots || !ValidSlot((uint16_t)slotId)) // 0xFFFF and unused slots: nothing to do
        return;
    FinishSubmitFor("ReleaseTextureSlot");
    if (gxm::TargetOwnsTextureSlot((uint16_t)slotId))
    {
        FUELGX_LOG("ReleaseTextureSlot(%u): refused, slot is owned by an active render target\n", (unsigned)slotId);
        return;
    }
    if (g_fill.format && g_fill.slot == slotId)
        EndFill();
    Slot& s = g_slots[slotId];
    ReapDeferred(false);
    if (g_deferredCount == kMaxDeferred) // table full: the oldest goes now
    {
        GpuBlockFree(g_deferred[0].mem);
        memmove(&g_deferred[0], &g_deferred[1], (kMaxDeferred - 1) * sizeof(Deferred));
        g_deferredCount--;
    }
    g_deferred[g_deferredCount].mem = s.tex.mem;
    g_deferred[g_deferredCount].when = sceKernelGetProcessTimeWide();
    g_deferredCount++;
    s = Slot();
    ++g_serials[slotId];
    BitmapSlotForget((uint16_t)slotId);
}

namespace gxm
{

void FillLater(bool on) { g_fillLater = on; }

bool KeepFillPixels(std::vector<uint8_t>* pixels)
{
    if (!g_fill.format || g_fill.src < pixels->data() || g_fill.src >= pixels->data() + pixels->size())
        return false;
    g_fill.pixels.swap(*pixels); // they stay where they are
    return true;
}

bool KeepFillPixels(uint8_t* allocated)
{
    if (!g_fill.format || g_fill.src != allocated)
        return false;
    g_fill.allocated = allocated;
    return true;
}

bool FillTexture(UploadPieces* pieces)
{
    TextureFill& t = g_fill;
    while (t.format)
    {
        if (!pieces->More())
            return false;
        const uint32_t lw = Max1(t.w >> t.level), lh = Max1(t.h >> t.level), bytes = LevelBytesTight(*t.format, lw, lh);
        const uint32_t from = t.row;
        if (!SwizzleLevel(*t.format, lw, lh, t.src, t.dst, &t.row, 16u * 1024u))
            return false; // no memory for its table: again in the next picture
        const uint32_t rows = t.format->blockBytes ? Max1(lh / 4u) : lh;
        const uint32_t done = (t.row ? t.row : rows) - from;
        if (t.level == 0u && t.minAlpha != 0u)
            t.minAlpha = std::min(t.minAlpha, ComputeMinAlpha(t.engineFormat, lw, t.format->blockBytes ? done * 4u : done, t.src + bytes / rows * from));
        pieces->Spent(static_cast<uint32_t>(static_cast<uint64_t>(bytes) * done / rows));
        if (t.row != 0u)
            continue;
        t.src += bytes;
        t.dst += LevelBytesTight(*t.format, t.format->blockBytes ? Max1(lw / 4) * 4 : lw, t.format->blockBytes ? Max1(lh / 4) * 4 : lh);
        if (++t.level == t.mips)
        {
            g_slots[t.slot].minAlpha = t.minAlpha;
            EndFill();
        }
    }
    return true;
}

void TextureTableTerm()
{
    EndFill();
    if (g_slots)
    {
        for (uint32_t i = 0; i < kMaxSlots; ++i)
            if (g_slots[i].used)
                GpuBlockFree(g_slots[i].tex.mem);
        delete[] g_slots;
        g_slots = nullptr;
    }
    g_nextSlot = 0;
    ReapDeferred(true);
    BitmapSlotForgetAll();
}

const SceGxmTexture* TextureSlotGet(uint16_t slot) { return ValidSlot(slot) ? &g_slots[slot].tex.tex : nullptr; }

// Re-points the slot's texture at memory the table does not own (a render target's colour surface): the slot keeps its own
// small block, which ReleaseTextureSlot still frees. The sampled format, size and layout become those given.
int TextureSlotInitLinearStrided(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h,
                                 uint32_t strideBytes)
{
    if (!ValidSlot(slot))
        return -1;
    Slot& s = g_slots[slot];
    const int r = sceGxmTextureInitLinearStrided(&s.tex.tex, mem, (SceGxmTextureFormat)gxmTexFormat, w, h, strideBytes);
    if (r >= 0)
    {
        s.cacheValid = false;
        ++g_serials[slot];
        s.linearStrided = true;
        s.mips = 1;
        s.cube = false;
    }
    return r;
}

uint32_t CubeFaceStride(uint32_t fullChainBytes)
{
    return fullChainBytes > 512u ? Align(fullChainBytes, 2048) : Align(fullChainBytes, 4);
}

int TextureSlotInitCube(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t size)
{
    if (!ValidSlot(slot))
        return -1;
    Slot& s = g_slots[slot];
    const int r = sceGxmTextureInitCube(&s.tex.tex, mem, (SceGxmTextureFormat)gxmTexFormat, size, size, 1);
    if (r >= 0)
    {
        s.cacheValid = false;
        ++g_serials[slot];
        s.linearStrided = false;
        s.mips = 1;
        s.cube = true;
    }
    return r;
}

int TextureSlotInitTiled(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h)
{
    if (!ValidSlot(slot))
        return -1;
    Slot& s = g_slots[slot];
    const int r = sceGxmTextureInitTiled(&s.tex.tex, mem, (SceGxmTextureFormat)gxmTexFormat, w, h, 0);
    if (r >= 0)
    {
        s.cacheValid = false;
        ++g_serials[slot];
        s.linearStrided = false;
        s.mips = 1;
        s.cube = false;
        s.minAlpha = 0u;
    }
    return r;
}

int TextureSlotInitLinear(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h)
{
    if (!ValidSlot(slot))
        return -1;
    Slot& s = g_slots[slot];
    const int r = sceGxmTextureInitLinear(&s.tex.tex, mem, (SceGxmTextureFormat)gxmTexFormat, w, h, 0);
    if (r >= 0)
    {
        s.cacheValid = false;
        ++g_serials[slot];
        s.linearStrided = false;
        s.mips = 1;
        s.cube = false;
    }
    return r;
}

int TextureSlotInitSwizzled(uint16_t slot, const void* mem, uint32_t gxmTexFormat, uint32_t w, uint32_t h)
{
    if (!ValidSlot(slot))
        return -1;
    Slot& s = g_slots[slot];
    const int r = sceGxmTextureInitSwizzled(&s.tex.tex, mem, (SceGxmTextureFormat)gxmTexFormat, w, h, 0);
    if (r >= 0)
    {
        s.cacheValid = false;
        ++g_serials[slot];
        s.mips = 1;
        s.cube = false;
        s.minAlpha = 0u;
    }
    return r;
}

const uint16_t* TextureSlotSerials() { return g_serials; }
uint8_t TextureSlotMinAlpha(uint16_t slot) { return ValidSlot(slot) ? g_slots[slot].minAlpha : 0u; }

bool BindFragmentTexture(SceGxmContext* ctx, uint32_t unit, uint16_t slot, const SamplerState& st)
{
    if (!ValidSlot(slot))
        return false;
    // A render target whose scene is still open cannot be sampled (the scene writes what the draw would read).
    if (TargetSlotInOpenScene(slot))
    {
        static uint16_t lastLogged = kNoTextureSlot;
        if (lastLogged != slot)
            FUELGX_LOG("BindFragmentTexture: slot %u is the colour surface of a target whose scene is open; bind refused\n",
                       (unsigned)slot);
        lastLogged = slot;
        return false;
    }
    Slot& s = g_slots[slot];
    if (s.cacheValid && SameSamplerState(s.cachedState, st))
        return sceGxmSetFragmentTexture(ctx, unit, &s.cachedTex) >= 0;
    SceGxmTexture t = s.tex.tex;
    if (s.cube)
    {
        // Vita3K answers SCE_GXM_ERROR_UNSUPPORTED to the min filter, mip filter and both address setters on a cube
        // texture (logged once each); only the mag filter is applied. The cube keeps the filter and address state of
        // sceGxmTextureInitCube (not observed on a console).
        sceGxmTextureSetMagFilter(&t, (SceGxmTextureFilter)st.magFilter);
    }
    else
    {
        sceGxmTextureSetMinFilter(&t, (SceGxmTextureFilter)st.minFilter);
        sceGxmTextureSetMagFilter(&t, (SceGxmTextureFilter)st.magFilter);
        sceGxmTextureSetMipFilter(&t, s.mips > 1 ? (SceGxmTextureMipFilter)st.mipFilter
                                                 : SCE_GXM_TEXTURE_MIP_FILTER_DISABLED);
        const bool isLinearStrided = s.linearStrided;
        auto sanitizeAddr = [isLinearStrided](uint32_t m) -> SceGxmTextureAddrMode {
            if (isLinearStrided && (m == kAddrRepeat || m == kAddrMirror))
                return SCE_GXM_TEXTURE_ADDR_CLAMP;
            // Real SGX543MP4+ hardware treats all *_BORDER modes (4..7) on SWIZZLED textures as having a prepended GXT
            // border table in memory before mip 0 (shifting [0, 1] UV reads when no border block exists). Since
            // CreateTextureSlot uploads borderless textures, map border modes to CLAMP.
            if (m == SCE_GXM_TEXTURE_ADDR_REPEAT_IGNORE_BORDER)
                return isLinearStrided ? SCE_GXM_TEXTURE_ADDR_CLAMP : SCE_GXM_TEXTURE_ADDR_REPEAT;
            if (m == SCE_GXM_TEXTURE_ADDR_CLAMP_FULL_BORDER || m == SCE_GXM_TEXTURE_ADDR_CLAMP_IGNORE_BORDER ||
                m == SCE_GXM_TEXTURE_ADDR_CLAMP_HALF_BORDER)
                return SCE_GXM_TEXTURE_ADDR_CLAMP;
            return (SceGxmTextureAddrMode)m;
        };
        // A strided texture keeps part of its stride in the bias bits. ShaderLodBias: the pixel shader adds the bias.
        if (s.mips > 1 && !isLinearStrided && (st.lodBiasRaw >= 0 || !sb::ShaderLodBias()))
            sceGxmTextureSetLodBias(&t, st.lodBiasRaw >= 0 ? static_cast<unsigned>(st.lodBiasRaw)
                                                           : LodBiasToGxm(st.lodBias + gxm::ExtraLodBias()));
        const SceGxmTextureAddrMode addrU = sanitizeAddr(st.addrU);
        const SceGxmTextureAddrMode addrV = sanitizeAddr(st.addrV);
        int ru = sceGxmTextureSetUAddrMode(&t, addrU);
        int rv = sceGxmTextureSetVAddrMode(&t, addrV);
        if (ru < 0 || rv < 0)
        {
            static bool warnedAddr = false;
            if (!warnedAddr)
                FUELGX_LOG("BindFragmentTexture: SetUAddrMode(%u)->0x%08X SetVAddrMode(%u)->0x%08X on slot %u\n",
                           (unsigned)addrU, (unsigned)ru, (unsigned)addrV, (unsigned)rv, (unsigned)slot);
            warnedAddr = true;
        }
    }
    s.cachedTex = t;
    s.cachedState = st;
    s.cacheValid = true;
    return sceGxmSetFragmentTexture(ctx, unit, &s.cachedTex) >= 0;
}

} // namespace gxm
} // namespace fuelgx
