// Private header of the shader build (gxm_shader_cache.cpp, gxm_shader_build.cpp, gxm_shader.cpp).
// Design and file formats: docs/SHADERS.md.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

#include <psp2/gxm.h>

namespace fuelgx
{
namespace gxm
{
namespace sb
{

// ---- hashes and time -----------------------------------------------------------------------------------------
void Sha1(const void* data, size_t n, uint8_t out[20]);
uint32_t Crc32(const void* data, size_t n, uint32_t seed = 0);
std::string Hex(const uint8_t* p, size_t n);
bool FromHex(const char* s, uint8_t* out, size_t n);
uint64_t NowUsec();

// Streaming SHA-1 (the stamp hashes many pieces).
struct Sha1Ctx
{
    uint32_t h[5];
    uint64_t len;
    uint8_t buf[64];
    uint32_t used;
};
void Sha1Init(Sha1Ctx* c);
void Sha1Update(Sha1Ctx* c, const void* data, size_t n);
void Sha1Final(Sha1Ctx* c, uint8_t out[20]);

// ---- files -----------------------------------------------------------------------------------------------------
bool ReadWholeFile(const char* path, std::string* out);
// 16-byte aligned buffer from memalign; caller frees with free().
bool ReadWholeFileAligned(const char* path, void** buf, size_t* size);
// Writes the parts to path + ".tmp", closes, removes `path`, renames. False on any error (tmp removed).
bool WriteFileAtomic(const char* path, const void* const* parts, const size_t* sizes, int nparts);
// Appends one record (open / append / close).
bool AppendFile(const char* path, const char* data, size_t n);
void MakeDirs(const char* path); // every directory level of "ux0:/a/b/c/" or "ux0:/a/b/c"
bool FileExists(const char* path);
// Trying the shipped packs on a console that has the compiler (docs/SHADERS.md 11.11): with this file there the program
// acts as if there were no libshacccg.suprx and keeps its shader cache in kPackTestDir.
constexpr const char* kPackTestFlag = "ux0:/data/fuelgx/packtest.flag";
constexpr const char* kPackTestDir = "ux0:/data/fuelgx/packtest/";
bool PackTest(); // the file was there at the first question

// ---- blob cache --------------------------------------------------------------------------------------------------
// File: 64-byte header, program bytes (16-byte aligned in memory because the header is 64 bytes), padding to 4, meta text.
struct BlobHeader
{
    char magic[4];       // "FXGP"
    uint32_t format;     // kBlobFormat
    uint32_t stage;      // 0 vertex, 1 pixel
    uint32_t programSize;
    uint32_t metaSize;
    uint32_t textLen;    // length of the Cg body the blob was compiled from
    uint32_t vtag;       // crc of the format / translator / option string
    uint32_t programCrc;
    uint8_t sha1[20];    // SHA-1 of the Cg body
    uint32_t metaCrc;
    uint32_t compilerTag; // identity of libshacccg.suprx used (0 unknown)
    uint32_t reserved;
};
static_assert(sizeof(BlobHeader) == 64, "blob header size");
constexpr uint32_t kBlobFormat = 1;

struct Blob
{
    void* mem = nullptr; // whole file, memalign'ed; owned by the caller after a Hit (the program points into it)
    const SceGxmProgram* program = nullptr;
    uint32_t programSize = 0;
    std::string meta;
    uint8_t sha1[20] = {};
    uint32_t textLen = 0, compilerTag = 0;
};
enum class LoadResult
{
    Hit,
    Miss,    // no such file, or made by another compiler (valid file, not for us)
    Corrupt  // truncated / bad crc / sceGxmProgramCheck failed; the file has been removed
};
std::string BlobName(uint32_t stage, const uint8_t sha1[20], uint32_t vtag);
LoadResult BlobLoad(const char* dir, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag, Blob* out);
bool BlobStore(const char* dir, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
               const uint8_t sha1[20], uint32_t textLen, const void* program, uint32_t programSize, const std::string& meta);

// ---- single-file packed blob cache (shadercache.pack) ------------------------------------------------------------
// Eliminates 1,584 individual sceIoOpen/sceIoRead calls on SD2Vita exFAT (~167.5 s -> < 0.2 s).
// Layout: 32-byte PackHeader ("FXPK"), 16-byte-aligned raw FXGP blob images, then sorted PackEntry[entryCount] table.
constexpr const char* kPackFileName = "shadercache.pack";
constexpr uint32_t kPackFormat = 1;

struct PackHeader
{
    char magic[4];        // "FXPK"
    uint32_t format;      // kPackFormat
    uint32_t vtag;        // VersionTag()
    uint32_t compilerTag; // CgIdentityTag() (0 unknown)
    uint32_t entryCount;
    uint32_t tableOffset; // 16-byte aligned byte offset of PackEntry[entryCount]
    uint32_t payloadCrc;  // Crc32 of bytes [sizeof(PackHeader) .. totalBytes)
    uint32_t totalBytes;
};
static_assert(sizeof(PackHeader) == 32, "pack header size");

struct PackEntry
{
    char name[48];   // null-terminated blob file name ("f_<16hex>_<8hex>.gxp")
    uint32_t offset; // 16-byte aligned offset from start of file to raw FXGP blob
    uint32_t size;   // byte size of raw FXGP blob
    uint32_t stage;  // 0 vertex, 1 pixel
    uint32_t reserved;
};
static_assert(sizeof(PackEntry) == 64, "pack entry size");

struct Pack
{
    bool valid = false;
    void* mem = nullptr;
    size_t size = 0;
    const PackEntry* entries = nullptr;
    uint32_t entryCount = 0;
};

struct PackStoreItem
{
    const char* name = nullptr;
    uint32_t stage = 0;
    const uint8_t* sha1 = nullptr; // 20 bytes
    uint32_t textLen = 0;
    const void* program = nullptr;
    uint32_t programSize = 0;
    std::string meta;
};

bool PackLoad(const char* path, uint32_t vtag, uint32_t compilerTag, Pack* out);
void PackFree(Pack* pack);
LoadResult PackBlobLoad(const Pack& pack, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag, Blob* out);
bool PackStore(const char* path, uint32_t vtag, uint32_t compilerTag, const PackStoreItem* items, uint32_t count);

// The same format read on demand: only the table stays in memory, each blob is read from the open file when it is asked for.
// For the shader variants (kVariantPackFileName), of which a drive needs a few hundred out of several thousand.
constexpr const char* kVariantPackFileName = "shadervariants.pack";
struct PackFile
{
    int fd = -1;
    PackEntry* entries = nullptr; // malloc'ed
    uint32_t entryCount = 0;
};
bool PackFileOpen(const char* path, uint32_t vtag, uint32_t compilerTag, PackFile* out);
void PackFileClose(PackFile* pack);
LoadResult PackFileBlobLoad(const PackFile& pack, const std::string& name, uint32_t stage, uint32_t vtag, uint32_t compilerTag,
                            Blob* out);
// Programs outside the request table (pixel variants, built-in programs): the variant pack of the program package, the one on the
// card, then a loose file on the card (shader_places.h).
bool InVariantPack(const std::string& name);    // of either place
bool ExtraBlobExists(const std::string& name); // in the variant pack or the cache folder; its content is checked on load
LoadResult ExtraBlobLoad(const std::string& name, uint32_t stage, Blob* out);
// The same in two steps, for a thread that loads beside another one (load_turn.h): the place is looked up with the turn, the
// card is read without it. A blob is checked as ever, so a descriptor that was closed meanwhile is a miss and no wrong program.
struct BlobSpot
{
    SceUID fd = -1;
    uint32_t offset = 0, size = 0;
};
bool FindInVariantPack(const std::string& name, BlobSpot* spot);
LoadResult SpotBlobLoad(const BlobSpot& spot, const std::string& name, uint32_t stage, Blob* out);
LoadResult LooseBlobLoad(const std::string& name, uint32_t stage, Blob* out); // from the cache folder only
// Reports a program that had to be compiled after the start-up build: with a pre-built cache (tools/prebuild_shaders.sh)
// there is none. One log line "shader MISS ..." each, counted in BuildStats::misses.
void NoteMiss(const char* name, const char* what, uint32_t translateUsec, uint32_t compileUsec);
// Names of the built-in programs asked for so far (they go into the variant pack too).
const std::vector<std::string>& BuiltinBlobNames();

// ---- request index -----------------------------------------------------------------------------------------------
struct IndexEntry
{
    char status = '-';       // 'o' ok, 'm' two colour, 'c' compile failed, 't' translate failed
    std::string blob;
    uint8_t sha1Body[20] = {};
    uint8_t sha1Full[20] = {};
};
struct Index
{
    bool valid = false;
    uint8_t stamp[20] = {};
    uint32_t compilerTag = 0;
    std::vector<IndexEntry> entries; // by request id; status '-' = not present
};
bool IndexLoad(const char* path, Index* out);
bool IndexStore(const char* path, const Index& idx);

// ---- compiler (gxm_shader.cpp) -------------------------------------------------------------------------------------
struct CgResult
{
    const SceGxmProgram* program = nullptr; // malloc'ed copy
    unsigned size = 0;
    unsigned warnings = 0;
    unsigned errors = 0;
    char firstError[200] = {};
    unsigned usec = 0;
};
bool CgEnsure();                         // loads module and sets the compiler up (once)
bool CgLoaded();
uint32_t CgIdentityTag();                // crc of path + size of libshacccg.suprx, 0 when none found; does not load
const char* CgVersion();                 // "" until loaded
uint32_t CgModuleKiB();
bool CgCompileEx(const char* name, const char* entry, const char* src, SceShaccCgTargetProfile profile, bool quiet, CgResult* out,
                 int ccFlags = 0); // 1: optimisation level 3, 2: fast math, 4: fast precision

// ---- the cache version tag ------------------------------------------------------------------------------------------
uint32_t VersionTag(); // crc of "format|translator|options", with ShaderLodBias() of "...|lodbias" too

// Vita3K ignores the LOD bias of the texture control words. When ux0:/data/fuelgx/shader_lod_bias.flag exists (the
// emulator run scripts create it) the pixel shaders of the scene fetch the material textures with the bias instead, and
// BindFragmentTexture leaves the control words alone. Never for the console: such a fetch cannot be prefetched. Read once.
bool ShaderLodBias();

// Blob-cache path used by CompileOrLoad (the built-in programs) and the build.
const char* CacheDir();

} // namespace sb
} // namespace gxm
} // namespace fuelgx
