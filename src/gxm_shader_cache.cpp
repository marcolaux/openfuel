// Hashes, file helpers, the compiled-program blob cache and the request index (docs/SHADERS.md "Cache").
// Every write goes to a temporary name and is renamed, so a power cut or a crash leaves either the old file or the
// new one, never a truncated one; every read checks sizes and CRCs, so a damaged file is a miss, not a crash.
#include <algorithm>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>

#include "gxm_internal.h"
#include "gxm_shader_build.h"
#include "shader_places.h"

namespace fuelgx
{
namespace gxm
{
namespace sb
{

// ---------------------------------------------------------------------------------------------------------
// SHA-1, CRC-32
// ---------------------------------------------------------------------------------------------------------
static inline uint32_t Rol(uint32_t v, int s) { return (v << s) | (v >> (32 - s)); }

static void Sha1Block(uint32_t h[5], const uint8_t* p)
{
    uint32_t w[80];
    for (int i = 0; i < 16; ++i)
        w[i] = (uint32_t)p[4 * i] << 24 | (uint32_t)p[4 * i + 1] << 16 | (uint32_t)p[4 * i + 2] << 8 | p[4 * i + 3];
    for (int i = 16; i < 80; ++i)
        w[i] = Rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
    uint32_t a = h[0], b = h[1], c = h[2], d = h[3], e = h[4];
    for (int i = 0; i < 80; ++i)
    {
        uint32_t f, k;
        if (i < 20)
        {
            f = (b & c) | (~b & d);
            k = 0x5A827999u;
        }
        else if (i < 40)
        {
            f = b ^ c ^ d;
            k = 0x6ED9EBA1u;
        }
        else if (i < 60)
        {
            f = (b & c) | (b & d) | (c & d);
            k = 0x8F1BBCDCu;
        }
        else
        {
            f = b ^ c ^ d;
            k = 0xCA62C1D6u;
        }
        const uint32_t t = Rol(a, 5) + f + e + k + w[i];
        e = d;
        d = c;
        c = Rol(b, 30);
        b = a;
        a = t;
    }
    h[0] += a;
    h[1] += b;
    h[2] += c;
    h[3] += d;
    h[4] += e;
}

void Sha1Init(Sha1Ctx* c)
{
    c->h[0] = 0x67452301u;
    c->h[1] = 0xEFCDAB89u;
    c->h[2] = 0x98BADCFEu;
    c->h[3] = 0x10325476u;
    c->h[4] = 0xC3D2E1F0u;
    c->len = 0;
    c->used = 0;
}

void Sha1Update(Sha1Ctx* c, const void* data, size_t n)
{
    const uint8_t* p = (const uint8_t*)data;
    c->len += n;
    if (c->used)
    {
        const size_t take = n < 64 - c->used ? n : 64 - c->used;
        memcpy(c->buf + c->used, p, take);
        c->used += (uint32_t)take;
        p += take;
        n -= take;
        if (c->used == 64)
        {
            Sha1Block(c->h, c->buf);
            c->used = 0;
        }
    }
    while (n >= 64)
    {
        Sha1Block(c->h, p);
        p += 64;
        n -= 64;
    }
    if (n)
    {
        memcpy(c->buf, p, n);
        c->used = (uint32_t)n;
    }
}

void Sha1Final(Sha1Ctx* c, uint8_t out[20])
{
    const uint64_t bits = c->len * 8;
    uint8_t pad = 0x80;
    Sha1Update(c, &pad, 1);
    pad = 0;
    while (c->used != 56)
        Sha1Update(c, &pad, 1);
    uint8_t lenb[8];
    for (int i = 0; i < 8; ++i)
        lenb[i] = (uint8_t)(bits >> (56 - 8 * i));
    Sha1Update(c, lenb, 8);
    for (int i = 0; i < 5; ++i)
    {
        out[4 * i] = (uint8_t)(c->h[i] >> 24);
        out[4 * i + 1] = (uint8_t)(c->h[i] >> 16);
        out[4 * i + 2] = (uint8_t)(c->h[i] >> 8);
        out[4 * i + 3] = (uint8_t)c->h[i];
    }
}

void Sha1(const void* data, size_t n, uint8_t out[20])
{
    Sha1Ctx c;
    Sha1Init(&c);
    Sha1Update(&c, data, n);
    Sha1Final(&c, out);
}

uint32_t Crc32(const void* data, size_t n, uint32_t seed)
{
    struct Table
    {
        uint32_t v[256] = {};
        constexpr Table()
        {
            for (uint32_t i = 0; i < 256; ++i)
            {
                uint32_t c = i;
                for (int k = 0; k < 8; ++k)
                    c = (c & 1) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
                v[i] = c;
            }
        }
    };
    static constexpr Table table;
    uint32_t c = ~seed;
    const uint8_t* p = (const uint8_t*)data;
    for (size_t i = 0; i < n; ++i)
        c = table.v[(c ^ p[i]) & 0xFF] ^ (c >> 8);
    return ~c;
}

std::string Hex(const uint8_t* p, size_t n)
{
    static const char* d = "0123456789abcdef";
    std::string s;
    s.reserve(2 * n);
    for (size_t i = 0; i < n; ++i)
    {
        s += d[p[i] >> 4];
        s += d[p[i] & 15];
    }
    return s;
}

bool FromHex(const char* s, uint8_t* out, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        int v[2];
        for (int k = 0; k < 2; ++k)
        {
            const char ch = s[2 * i + k];
            v[k] = (ch >= '0' && ch <= '9') ? ch - '0' : (ch >= 'a' && ch <= 'f') ? ch - 'a' + 10 : -1;
            if (v[k] < 0)
                return false;
        }
        out[i] = (uint8_t)(v[0] << 4 | v[1]);
    }
    return true;
}

uint64_t NowUsec()
{
    return sceKernelGetProcessTimeWide();
}

// ---------------------------------------------------------------------------------------------------------
// Files
// ---------------------------------------------------------------------------------------------------------
static bool ReadFd(SceUID fd, void* buf, size_t len)
{
    size_t got = 0;
    while (got < len)
    {
        const int r = sceIoRead(fd, (char*)buf + got, (unsigned)(len - got));
        if (r <= 0)
            return false;
        got += (size_t)r;
    }
    return true;
}

bool ReadWholeFile(const char* path, std::string* out)
{
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff len = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    bool ok = len >= 0;
    if (ok)
    {
        out->resize((size_t)len);
        ok = len == 0 || ReadFd(fd, &(*out)[0], (size_t)len);
    }
    sceIoClose(fd);
    return ok;
}

bool ReadWholeFileAligned(const char* path, void** buf, size_t* size)
{
    SceUID fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (fd < 0)
        return false;
    const SceOff len = sceIoLseek(fd, 0, SCE_SEEK_END);
    sceIoLseek(fd, 0, SCE_SEEK_SET);
    if (len <= 0)
    {
        sceIoClose(fd);
        return false;
    }
    void* m = memalign(16, ((size_t)len + 15) & ~(size_t)15);
    bool ok = m && ReadFd(fd, m, (size_t)len);
    sceIoClose(fd);
    if (!ok)
    {
        free(m);
        return false;
    }
    *buf = m;
    *size = (size_t)len;
    return true;
}

bool WriteFileAtomic(const char* path, const void* const* parts, const size_t* sizes, int nparts)
{
    std::string tmp = std::string(path) + ".tmp";
    SceUID fd = sceIoOpen(tmp.c_str(), SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0666);
    if (fd < 0)
        return false;
    bool ok = true;
    for (int i = 0; i < nparts && ok; ++i)
    {
        size_t done = 0;
        while (done < sizes[i])
        {
            const int w = sceIoWrite(fd, (const char*)parts[i] + done, (unsigned)(sizes[i] - done));
            if (w <= 0)
            {
                ok = false;
                break;
            }
            done += (size_t)w;
        }
    }
    if (sceIoClose(fd) < 0)
        ok = false;
    if (ok)
    {
        sceIoRemove(path);
        ok = sceIoRename(tmp.c_str(), path) >= 0;
    }
    if (!ok)
        sceIoRemove(tmp.c_str());
    return ok;
}

bool AppendFile(const char* path, const char* data, size_t n)
{
    SceUID fd = sceIoOpen(path, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_APPEND, 0666);
    if (fd < 0)
        return false;
    const int w = sceIoWrite(fd, data, (unsigned)n);
    sceIoClose(fd);
    return w == (int)n;
}

void MakeDirs(const char* path)
{
    std::string p(path);
    for (size_t i = 0; i < p.size(); ++i)
    {
        if (p[i] == '/' && i > 0 && p[i - 1] != ':')
        {
            std::string sub = p.substr(0, i);
            sceIoMkdir(sub.c_str(), 0777);
        }
    }
    if (!p.empty() && p.back() != '/')
        sceIoMkdir(p.c_str(), 0777);
}

bool FileExists(const char* path)
{
    SceIoStat st;
    return sceIoGetstat(path, &st) >= 0;
}

// ---------------------------------------------------------------------------------------------------------
// Blobs
// ---------------------------------------------------------------------------------------------------------
std::string BlobName(uint32_t stage, const uint8_t sha1[20], uint32_t vtag)
{
    char tail[16];
    snprintf(tail, sizeof(tail), "_%08x.gxp", (unsigned)vtag);
    return std::string(stage ? "f_" : "v_") + Hex(sha1, 8) + tail;
}

static LoadResult BlobParseOwned(void* mem, size_t size, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
                                 const char* removePathOnCorrupt, const char* label, Blob* out)
{
    const BlobHeader* h = (const BlobHeader*)mem;
    bool bad = size < sizeof(BlobHeader) || memcmp(h->magic, "FXGP", 4) != 0 || h->format != kBlobFormat ||
               h->stage != stage || h->vtag != vtag;
    if (!bad)
    {
        const size_t metaOff = sizeof(BlobHeader) + (((size_t)h->programSize + 3) & ~(size_t)3);
        bad = h->programSize < 16 || metaOff > size || size - metaOff != h->metaSize ||
              Crc32((const uint8_t*)mem + sizeof(BlobHeader), h->programSize) != h->programCrc ||
              Crc32((const uint8_t*)mem + metaOff, h->metaSize) != h->metaCrc ||
              sceGxmProgramCheck((const SceGxmProgram*)((const uint8_t*)mem + sizeof(BlobHeader))) < 0;
    }
    if (bad)
    {
        free(mem);
        if (label)
            FUELGX_LOG("shader cache: %s damaged or not ours%s\n", label, removePathOnCorrupt ? ", removed" : "");
        if (removePathOnCorrupt)
            sceIoRemove(removePathOnCorrupt);
        return LoadResult::Corrupt;
    }
    if (compilerTag && h->compilerTag && h->compilerTag != compilerTag)
    {
        free(mem); // made by another libshacccg.suprx: valid but stale; rebuilt (the store replaces it)
        return LoadResult::Miss;
    }
    const size_t metaOff = sizeof(BlobHeader) + (((size_t)h->programSize + 3) & ~(size_t)3);
    out->mem = mem;
    out->program = (const SceGxmProgram*)((const uint8_t*)mem + sizeof(BlobHeader));
    out->programSize = h->programSize;
    out->meta.assign((const char*)mem + metaOff, h->metaSize);
    memcpy(out->sha1, h->sha1, 20);
    out->textLen = h->textLen;
    out->compilerTag = h->compilerTag;
    return LoadResult::Hit;
}

LoadResult BlobLoad(const char* dir, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag, Blob* out)
{
    const std::string path = std::string(dir) + name;
    void* mem = nullptr;
    size_t size = 0;
    if (!ReadWholeFileAligned(path.c_str(), &mem, &size))
        return LoadResult::Miss;
    return BlobParseOwned(mem, size, stage, vtag, compilerTag, path.c_str(), name.c_str(), out);
}

bool BlobStore(const char* dir, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
               const uint8_t sha1[20], uint32_t textLen, const void* program, uint32_t programSize, const std::string& meta)
{
    BlobHeader h;
    memset(&h, 0, sizeof(h));
    memcpy(h.magic, "FXGP", 4);
    h.format = kBlobFormat;
    h.stage = stage;
    h.programSize = programSize;
    h.metaSize = (uint32_t)meta.size();
    h.textLen = textLen;
    h.vtag = vtag;
    h.programCrc = Crc32(program, programSize);
    memcpy(h.sha1, sha1, 20);
    h.metaCrc = Crc32(meta.data(), meta.size());
    h.compilerTag = compilerTag;
    static const uint8_t zeros[4] = {0, 0, 0, 0};
    const size_t padLen = (4 - (programSize & 3)) & 3;
    const void* parts[4] = {&h, program, zeros, meta.data()};
    const size_t sizes[4] = {sizeof(h), programSize, padLen, meta.size()};
    return WriteFileAtomic((std::string(dir) + name).c_str(), parts, sizes, 4);
}

// ---------------------------------------------------------------------------------------------------------
// Single-file packed blob cache (shadercache.pack)
// ---------------------------------------------------------------------------------------------------------
void PackFree(Pack* pack)
{
    if (!pack)
        return;
    free(pack->mem);
    *pack = Pack();
}

bool PackLoad(const char* path, uint32_t vtag, uint32_t compilerTag, Pack* out)
{
    if (!out)
        return false;
    *out = Pack();
    void* mem = nullptr;
    size_t size = 0;
    if (!ReadWholeFileAligned(path, &mem, &size))
        return false;
    if (size < sizeof(PackHeader))
    {
        free(mem);
        return false;
    }
    const PackHeader* hdr = static_cast<const PackHeader*>(mem);
    if (memcmp(hdr->magic, "FXPK", 4) != 0 || hdr->format != kPackFormat || hdr->vtag != vtag ||
        hdr->totalBytes != size || hdr->entryCount == 0 || hdr->entryCount > 65536u)
    {
        free(mem);
        return false;
    }
    if (compilerTag && hdr->compilerTag && hdr->compilerTag != compilerTag)
    {
        free(mem);
        return false;
    }
    const size_t tableBytes = static_cast<size_t>(hdr->entryCount) * sizeof(PackEntry);
    if (hdr->tableOffset < sizeof(PackHeader) || (hdr->tableOffset & 15u) != 0u ||
        hdr->tableOffset > size || size - hdr->tableOffset != tableBytes)
    {
        free(mem);
        return false;
    }
    const uint32_t crc = Crc32(static_cast<const uint8_t*>(mem) + sizeof(PackHeader), size - sizeof(PackHeader));
    if (crc != hdr->payloadCrc)
    {
        free(mem);
        FUELGX_LOG("shader cache: %s CRC mismatch, ignoring pack\n", path);
        return false;
    }
    const PackEntry* entries = reinterpret_cast<const PackEntry*>(static_cast<const uint8_t*>(mem) + hdr->tableOffset);
    for (uint32_t i = 0; i < hdr->entryCount; ++i)
    {
        const PackEntry& e = entries[i];
        if (e.name[sizeof(e.name) - 1] != '\0' || (e.offset & 15u) != 0u || e.offset < sizeof(PackHeader) ||
            e.size < sizeof(BlobHeader) || e.offset > hdr->tableOffset || e.size > hdr->tableOffset - e.offset)
        {
            free(mem);
            return false;
        }
        if (i > 0 && strcmp(entries[i - 1].name, e.name) >= 0)
        {
            free(mem);
            return false;
        }
    }
    out->valid = true;
    out->mem = mem;
    out->size = size;
    out->entries = entries;
    out->entryCount = hdr->entryCount;
    return true;
}

static const PackEntry* FindPackEntry(const PackEntry* entries, uint32_t count, const std::string& name)
{
    if (!entries || name.empty() || name.size() >= sizeof(PackEntry::name))
        return nullptr;
    uint32_t lo = 0, hi = count;
    while (lo < hi)
    {
        const uint32_t mid = lo + (hi - lo) / 2u;
        const int cmp = strcmp(entries[mid].name, name.c_str());
        if (cmp == 0)
            return &entries[mid];
        if (cmp < 0)
            lo = mid + 1u;
        else
            hi = mid;
    }
    return nullptr;
}

LoadResult PackBlobLoad(const Pack& pack, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag, Blob* out)
{
    const PackEntry* hit = pack.valid ? FindPackEntry(pack.entries, pack.entryCount, name) : nullptr;
    if (!hit)
        return LoadResult::Miss;

    void* copy = memalign(16, (static_cast<size_t>(hit->size) + 15u) & ~static_cast<size_t>(15u));
    if (!copy)
        return LoadResult::Miss;
    memcpy(copy, static_cast<const uint8_t*>(pack.mem) + hit->offset, hit->size);
    return BlobParseOwned(copy, hit->size, stage, vtag, compilerTag, nullptr, name.c_str(), out);
}

static bool PreadFd(SceUID fd, void* buf, size_t len, SceOff at)
{
    size_t got = 0;
    while (got < len)
    {
        const int r = sceIoPread(fd, (char*)buf + got, (unsigned)(len - got), at + (SceOff)got);
        if (r <= 0)
            return false;
        got += (size_t)r;
    }
    return true;
}

void PackFileClose(PackFile* pack)
{
    if (!pack)
        return;
    if (pack->fd >= 0)
        sceIoClose(pack->fd);
    free(pack->entries);
    *pack = PackFile();
}

// The payload CRC is not checked here (that would read the whole file); every blob has its own, checked when it is loaded.
bool PackFileOpen(const char* path, uint32_t vtag, uint32_t compilerTag, PackFile* out)
{
    *out = PackFile();
    PackFile p;
    p.fd = sceIoOpen(path, SCE_O_RDONLY, 0);
    if (p.fd < 0)
        return false;
    const SceOff size = sceIoLseek(p.fd, 0, SCE_SEEK_END);
    PackHeader h;
    bool ok = size > (SceOff)sizeof(h) && PreadFd(p.fd, &h, sizeof(h), 0) && memcmp(h.magic, "FXPK", 4) == 0 &&
              h.format == kPackFormat && h.vtag == vtag && (SceOff)h.totalBytes == size && h.entryCount > 0 &&
              h.entryCount <= 65536u && !(compilerTag && h.compilerTag && h.compilerTag != compilerTag) &&
              h.tableOffset >= sizeof(h) && h.tableOffset <= h.totalBytes &&
              h.totalBytes - h.tableOffset == h.entryCount * sizeof(PackEntry);
    if (ok)
    {
        const size_t bytes = (size_t)h.entryCount * sizeof(PackEntry);
        p.entries = (PackEntry*)malloc(bytes);
        ok = p.entries && PreadFd(p.fd, p.entries, bytes, (SceOff)h.tableOffset);
    }
    for (uint32_t i = 0; ok && i < h.entryCount; ++i)
    {
        const PackEntry& e = p.entries[i];
        ok = e.name[sizeof(e.name) - 1] == '\0' && e.offset >= sizeof(h) && e.size >= sizeof(BlobHeader) &&
             e.offset <= h.tableOffset && e.size <= h.tableOffset - e.offset &&
             (i == 0 || strcmp(p.entries[i - 1].name, e.name) < 0);
    }
    if (!ok)
    {
        PackFileClose(&p);
        return false;
    }
    p.entryCount = h.entryCount;
    *out = p;
    return true;
}

static LoadResult SpotLoad(const BlobSpot& spot, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
                           Blob* out)
{
    void* mem = memalign(16, ((size_t)spot.size + 15u) & ~(size_t)15u);
    if (!mem || !PreadFd(spot.fd, mem, spot.size, (SceOff)spot.offset))
    {
        free(mem);
        return LoadResult::Miss;
    }
    return BlobParseOwned(mem, spot.size, stage, vtag, compilerTag, nullptr, name.c_str(), out);
}

LoadResult PackFileBlobLoad(const PackFile& pack, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
                            Blob* out)
{
    const PackEntry* hit = pack.fd >= 0 ? FindPackEntry(pack.entries, pack.entryCount, name) : nullptr;
    if (!hit)
        return LoadResult::Miss;
    return SpotLoad({pack.fd, hit->offset, hit->size}, name, stage, vtag, compilerTag, out);
}

// Both variant packs stay open: opening one reads its table (64 bytes a program), too much for a picture of a race.
struct VariantPacks
{
    PackFile pack[shaderplaces::kPlaces];
    bool tried = false;

    bool Open(unsigned place)
    {
        const std::string path = shaderplaces::ShaderFilePlace(place, CacheDir(), kVariantPackFileName);
        const uint64_t t0 = NowUsec();
        if (!PackFileOpen(path.c_str(), VersionTag(), CgIdentityTag(), &pack[place]))
            return false;
        FUELGX_LOG("shader cache: %s open (%u programs, %u us)\n", path.c_str(), (unsigned)pack[place].entryCount,
                   (unsigned)(NowUsec() - t0));
        return true;
    }
    bool Holds(unsigned place, const std::string& name)
    {
        if (!tried)
        {
            tried = true;
            for (unsigned i = 0; i < shaderplaces::kPlaces; ++i)
                Open(i);
        }
        return FindPackEntry(pack[place].entries, pack[place].entryCount, name) != nullptr;
    }
};
static VariantPacks g_variantPacks;

bool InVariantPack(const std::string& name)
{
    for (unsigned place = 0; place < shaderplaces::kPlaces; ++place)
        if (g_variantPacks.Holds(place, name))
            return true;
    return false;
}

bool FindInVariantPack(const std::string& name, BlobSpot* spot)
{
    for (unsigned place = 0; place < shaderplaces::kPlaces; ++place)
    {
        if (!g_variantPacks.Holds(place, name))
            continue;
        const PackFile& pack = g_variantPacks.pack[place];
        const PackEntry* e = FindPackEntry(pack.entries, pack.entryCount, name);
        *spot = {pack.fd, e->offset, e->size};
        return true;
    }
    return false;
}

LoadResult SpotBlobLoad(const BlobSpot& spot, const std::string& name, uint32_t stage, Blob* out)
{
    return SpotLoad(spot, name, stage, VersionTag(), CgIdentityTag(), out);
}

LoadResult LooseBlobLoad(const std::string& name, uint32_t stage, Blob* out)
{
    return BlobLoad(CacheDir(), name, stage, VersionTag(), CgIdentityTag(), out);
}

bool ExtraBlobExists(const std::string& name)
{
    return InVariantPack(name) || FileExists((std::string(CacheDir()) + name).c_str());
}

LoadResult ExtraBlobLoad(const std::string& name, uint32_t stage, Blob* out)
{
    const uint32_t vtag = VersionTag(), ctag = CgIdentityTag();
    for (unsigned place = 0; place < shaderplaces::kPlaces; ++place)
    {
        if (!g_variantPacks.Holds(place, name))
            continue;
        PackFile& pack = g_variantPacks.pack[place];
        if (PackFileBlobLoad(pack, name, stage, vtag, ctag, out) == LoadResult::Hit)
            return LoadResult::Hit;
        // The descriptor may not have survived a suspend: once more with a new one. The table stays when that fails too,
        // so that the next program tries again.
        PackFile fresh;
        if (PackFileOpen(shaderplaces::ShaderFilePlace(place, CacheDir(), kVariantPackFileName).c_str(), vtag, ctag, &fresh))
        {
            PackFileClose(&pack);
            pack = fresh;
            if (PackFileBlobLoad(pack, name, stage, vtag, ctag, out) == LoadResult::Hit)
                return LoadResult::Hit;
        }
    }
    return BlobLoad(CacheDir(), name, stage, vtag, ctag, out);
}

bool PackStore(const char* path, uint32_t vtag, uint32_t compilerTag, const PackStoreItem* items, uint32_t count)
{
    if (!path || !items || count == 0)
        return false;

    std::vector<uint32_t> order(count);
    for (uint32_t i = 0; i < count; ++i)
    {
        if (!items[i].name || !items[i].name[0] || strlen(items[i].name) >= sizeof(PackEntry::name) ||
            !items[i].program || items[i].programSize < 16u || !items[i].sha1)
            return false;
        order[i] = i;
    }
    std::sort(order.begin(), order.end(), [&](uint32_t a, uint32_t b) {
        return strcmp(items[a].name, items[b].name) < 0;
    });

    // Deduplicate any identical names and compute exact total pack size.
    std::vector<uint32_t> uniqueOrder;
    uniqueOrder.reserve(count);
    size_t offset = sizeof(PackHeader);
    for (size_t k = 0; k < order.size(); ++k)
    {
        const uint32_t idx = order[k];
        if (!uniqueOrder.empty() && strcmp(items[uniqueOrder.back()].name, items[idx].name) == 0)
            continue;
        uniqueOrder.push_back(idx);
        const PackStoreItem& it = items[idx];
        const size_t pad4 = (4u - (it.programSize & 3u)) & 3u;
        const size_t blobBytes = sizeof(BlobHeader) + it.programSize + pad4 + it.meta.size();
        offset = (offset + blobBytes + 15u) & ~static_cast<size_t>(15u);
    }
    if (uniqueOrder.empty() || offset > 0x3FFFFFFFu)
        return false;

    const uint32_t entryCount = static_cast<uint32_t>(uniqueOrder.size());
    const uint32_t tableOffset = static_cast<uint32_t>(offset);
    const size_t totalBytes = offset + static_cast<size_t>(entryCount) * sizeof(PackEntry);

    uint8_t* buf = static_cast<uint8_t*>(calloc(1, totalBytes));
    if (!buf)
        return false;

    PackEntry* table = reinterpret_cast<PackEntry*>(buf + tableOffset);
    size_t curOff = sizeof(PackHeader);
    for (uint32_t e = 0; e < entryCount; ++e)
    {
        const PackStoreItem& it = items[uniqueOrder[e]];
        const size_t pad4 = (4u - (it.programSize & 3u)) & 3u;
        const size_t blobBytes = sizeof(BlobHeader) + it.programSize + pad4 + it.meta.size();

        BlobHeader bh;
        memset(&bh, 0, sizeof(bh));
        memcpy(bh.magic, "FXGP", 4);
        bh.format = kBlobFormat;
        bh.stage = it.stage;
        bh.programSize = it.programSize;
        bh.metaSize = static_cast<uint32_t>(it.meta.size());
        bh.textLen = it.textLen;
        bh.vtag = vtag;
        bh.programCrc = Crc32(it.program, it.programSize);
        memcpy(bh.sha1, it.sha1, 20);
        bh.metaCrc = Crc32(it.meta.data(), it.meta.size());
        bh.compilerTag = compilerTag;

        uint8_t* dst = buf + curOff;
        memcpy(dst, &bh, sizeof(bh));
        memcpy(dst + sizeof(bh), it.program, it.programSize);
        if (!it.meta.empty())
            memcpy(dst + sizeof(bh) + it.programSize + pad4, it.meta.data(), it.meta.size());

        PackEntry& pe = table[e];
        memset(&pe, 0, sizeof(pe));
        snprintf(pe.name, sizeof(pe.name), "%s", it.name);
        pe.offset = static_cast<uint32_t>(curOff);
        pe.size = static_cast<uint32_t>(blobBytes);
        pe.stage = it.stage;

        curOff = (curOff + blobBytes + 15u) & ~static_cast<size_t>(15u);
    }

    PackHeader hdr;
    memset(&hdr, 0, sizeof(hdr));
    memcpy(hdr.magic, "FXPK", 4);
    hdr.format = kPackFormat;
    hdr.vtag = vtag;
    hdr.compilerTag = compilerTag;
    hdr.entryCount = entryCount;
    hdr.tableOffset = tableOffset;
    hdr.totalBytes = static_cast<uint32_t>(totalBytes);
    hdr.payloadCrc = Crc32(buf + sizeof(PackHeader), totalBytes - sizeof(PackHeader));
    memcpy(buf, &hdr, sizeof(hdr));

    const void* parts[1] = {buf};
    const size_t sizes[1] = {totalBytes};
    const bool ok = WriteFileAtomic(path, parts, sizes, 1);
    free(buf);
    return ok;
}

// ---------------------------------------------------------------------------------------------------------
// Request index (text)
//   fuelgx-shader-index 1
//   stamp <40 hex>
//   compiler <hex tag>
//   requests <n>
//   <id> TAB <status char> TAB <blob name or -> TAB <body sha1 hex> TAB <full sha1 hex>
// ---------------------------------------------------------------------------------------------------------
bool IndexLoad(const char* path, Index* out)
{
    std::string t;
    out->valid = false;
    out->entries.clear();
    if (!ReadWholeFile(path, &t))
        return false;
    size_t pos = 0;
    auto line = [&](std::string* l) {
        if (pos >= t.size())
            return false;
        size_t e = t.find('\n', pos);
        if (e == std::string::npos)
            e = t.size();
        l->assign(t, pos, e - pos);
        pos = e + 1;
        return true;
    };
    std::string l;
    if (!line(&l) || l != "fuelgx-shader-index 1")
        return false;
    unsigned n = 0, tag = 0;
    if (!line(&l) || l.compare(0, 6, "stamp ") != 0 || l.size() != 46 || !FromHex(l.c_str() + 6, out->stamp, 20))
        return false;
    if (!line(&l) || sscanf(l.c_str(), "compiler %x", &tag) != 1)
        return false;
    if (!line(&l) || sscanf(l.c_str(), "requests %u", &n) != 1 || n > 1000000)
        return false;
    out->compilerTag = tag;
    out->entries.assign(n, IndexEntry());
    unsigned seen = 0;
    while (line(&l))
    {
        if (l.empty())
            continue;
        // fields split by TAB
        std::vector<std::string> f;
        size_t s = 0;
        for (;;)
        {
            const size_t e = l.find('\t', s);
            f.push_back(l.substr(s, e == std::string::npos ? std::string::npos : e - s));
            if (e == std::string::npos)
                break;
            s = e + 1;
        }
        if (f.size() != 5 || f[1].size() != 1)
            return false;
        const unsigned id = (unsigned)strtoul(f[0].c_str(), nullptr, 10);
        if (id >= n)
            return false;
        IndexEntry& e = out->entries[id];
        e.status = f[1][0];
        e.blob = f[2] == "-" ? std::string() : f[2];
        if (f[3].size() != 40 || f[4].size() != 40 || !FromHex(f[3].c_str(), e.sha1Body, 20) || !FromHex(f[4].c_str(), e.sha1Full, 20))
            return false;
        seen++;
    }
    out->valid = seen > 0;
    return out->valid;
}

bool IndexStore(const char* path, const Index& idx)
{
    std::string t = "fuelgx-shader-index 1\nstamp " + Hex(idx.stamp, 20) + "\n";
    char b[64];
    snprintf(b, sizeof(b), "compiler %08x\nrequests %u\n", (unsigned)idx.compilerTag, (unsigned)idx.entries.size());
    t += b;
    for (size_t i = 0; i < idx.entries.size(); ++i)
    {
        const IndexEntry& e = idx.entries[i];
        if (e.status == '-')
            continue;
        snprintf(b, sizeof(b), "%u\t%c\t", (unsigned)i, e.status);
        t += b;
        t += e.blob.empty() ? "-" : e.blob;
        t += "\t" + Hex(e.sha1Body, 20) + "\t" + Hex(e.sha1Full, 20) + "\n";
    }
    const void* parts[1] = {t.data()};
    const size_t sizes[1] = {t.size()};
    return WriteFileAtomic(path, parts, sizes, 1);
}

} // namespace sb
} // namespace gxm
} // namespace fuelgx
