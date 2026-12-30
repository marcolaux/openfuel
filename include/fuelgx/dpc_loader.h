// fuelgx/dpc_loader.h
//
// Portable Zouna .DPC BigFile container parser, UnPack_Z RS LZ77 decompressor (0x00696960),
// Name_Z::GetID case-insensitive CRC32 (0x00669160), StreamBuffer_Z cursor, link-ID / handle table,
// and resource loaders for Bitmap_Z (0x00728630 / 0x007286A0), Material_Z (0x006DDC50 / 0x006DDCA0 /
// 0x00695F70), MaterialObj_Z (0x007B77A0 / 0x007B7840), and Fonts_Z (0x006979F0 / 0x00697AD0).
//
// Compiles cleanly on both 64-bit host (tests/dpc_parse_test.cpp) and 32-bit ARMv7-A PS Vita
// (-fno-exceptions -fno-rtti -Wall -Wextra). Zero retail game bytes or strings are embedded here.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "fuelgx/gxm_engine.h"
#include "fuelgx/gxm_textures.h"

namespace fuelgx
{
namespace dpc
{

// ---- Known Name_Z::GetID class CRCs ---------------------------------------------------------------------------------
constexpr uint32_t kClassBitmapZ = 0x57B1F99Eu;       // NameZGetID("Bitmap_Z")
constexpr uint32_t kClassMaterialZ = 0x8362982Bu;     // NameZGetID("Material_Z")
constexpr uint32_t kClassMaterialAnimZ = 0xE48C96A6u; // NameZGetID("MaterialAnim_Z")
constexpr uint32_t kClassMaterialObjZ = 0x32A7DC67u;  // NameZGetID("MaterialObj_Z")
constexpr uint32_t kClassFontsZ = 0x5B8D8B5Eu;        // NameZGetID("Fonts_Z")

constexpr uint32_t kBigFileSectorBytes = 2048u; // 0x800-byte sector alignment (0x007C36A4 / 0x00830690)
constexpr uint32_t kBigFileVersionBytes = 0x100u;
constexpr uint32_t kBigFileMaxBlocks = 64u;     // 0x120..0x720 (24 bytes per block entry)
constexpr uint32_t kObjectRecordHeaderBytes = 0x18u;

// ---- Name_Z::GetID (0x00669160) & UnPack_Z::DecodeRS (0x00696960) ---------------------------------------------------
uint32_t NameZGetID(const char* name, uint32_t continueCrc = 0);
uint32_t NameZGetIDBytes(const uint8_t* data, size_t len, uint32_t continueCrc = 0);

// Reads the 8-byte UnPack_Z RS header (little-endian unpackedSize at +0x00, packedSize at +0x04).
bool UnpackReadHeaderRS(const uint8_t* src, uint32_t srcSize, uint32_t* outUnpackedSize, uint32_t* outPackedSize);

// Bounds-checked port of UnPack_Z::DecodeRS (0x00696960). `src` points to the 8-byte RS header followed by compressed
// tokens (`packedSize` total bytes). Decompresses `unpackedSize` bytes into `dst` (`dstCapacity >= unpackedSize`).
bool UnpackDecodeRS(const uint8_t* src, uint32_t srcSize, uint8_t* dst, uint32_t dstCapacity,
                    uint32_t* outUnpackedSize = nullptr, const char** outWhy = nullptr);

// ---- StreamBuffer_Z cursor ------------------------------------------------------------------------------------------
class StreamBufferReader
{
public:
    StreamBufferReader() = default;
    StreamBufferReader(const uint8_t* data, uint32_t size) : data_(data), size_(size), pos_(0) {}

    const uint8_t* data() const { return data_; }
    const uint8_t* current() const { return data_ ? data_ + pos_ : nullptr; }
    uint32_t size() const { return size_; }
    uint32_t pos() const { return pos_; }
    uint32_t remaining() const { return pos_ <= size_ ? size_ - pos_ : 0u; }
    bool eof() const { return pos_ == size_; }

    bool ReadBytes(void* dst, uint32_t count)
    {
        if (count > remaining())
            return false;
        if (count > 0)
        {
            if (!data_ || !dst)
                return false;
            memcpy(dst, data_ + pos_, count);
            pos_ += count;
        }
        return true;
    }

    bool Skip(uint32_t count)
    {
        if (count > remaining())
            return false;
        pos_ += count;
        return true;
    }

    bool ReadU8(uint8_t* out) { return ReadBytes(out, 1); }
    bool ReadU16(uint16_t* out) { return ReadBytes(out, 2); }
    bool ReadI16(int16_t* out) { return ReadBytes(out, 2); }
    bool ReadU32(uint32_t* out) { return ReadBytes(out, 4); }
    bool ReadI32(int32_t* out) { return ReadBytes(out, 4); }
    bool ReadF32(float* out) { return ReadBytes(out, 4); }

private:
    const uint8_t* data_ = nullptr;
    uint32_t size_ = 0;
    uint32_t pos_ = 0;
};

// ---- BigFile block & raw object records -----------------------------------------------------------------------------
struct BlockDesc
{
    uint32_t objectCount = 0;   // +0x00: objects stored sequentially in this block
    uint32_t paddedBytes = 0;   // +0x04: sector-aligned read byte count ((dataBytes + 0x7FF) & ~0x7FF)
    uint32_t dataBytes = 0;     // +0x08: exact byte sum of all (0x18 + dataSize) object records in block
    uint32_t inplaceOffset = 0; // +0x0C: offset in ping-pong buffer when BigFile flags bit 0 is set
    uint32_t checksum = 0;      // +0x10: block checksum / ID
    uint32_t reserved = 0;      // +0x14
    uint32_t fileOffset = 0;    // byte offset of block start inside the .DPC file
};

struct ObjectRecord
{
    uint32_t archiveIndex = 0;
    uint32_t blockIndex = 0;
    uint32_t indexInBlock = 0;
    uint32_t fileOffset = 0;
    uint32_t dataSize = 0;       // +0x00: headerSize + (compressedSize ? compressedSize : unpackedSize)
    uint32_t headerSize = 0;     // +0x04: uncompressed LoadHeader slice at record + 0x18
    uint32_t unpackedSize = 0;   // +0x08: decompressed Load body size
    uint32_t compressedSize = 0; // +0x0C: RS stream size (0 = body is stored uncompressed)
    uint32_t classCrc = 0;       // +0x10: Name_Z::GetID(className)
    uint32_t linkId = 0;         // +0x14: BigFile link-ID resolved into 32-bit handles during EndLoad
    uint32_t nameHash = 0;       // first u32 of headerData when headerSize >= 4 (BaseObject_Z::LoadHeader)
    uint32_t handle = 0;         // assigned 32-bit engine handle ((entry << 8) | tag)
    uint8_t* headerData = nullptr;
    uint8_t* bodyData = nullptr; // decompressed body bytes (length == unpackedSize)

    ~ObjectRecord();
};

// ---- Decoded engine-compatible resources ----------------------------------------------------------------------------
struct LoadedBitmap
{
    static constexpr uint32_t kRecordBytes = 0x34u;

    // Live 32-bit EngineBitmap record layout expected by SlotForBitmap / ReadBitmapView:
    //   +0x04 nameHash, +0x08 selfHandle, +0x0C 32-bit pixel pointer (on 32-bit targets),
    //   +0x10 int16_t slot (-1), +0x12 uint16_t kind, +0x14 width, +0x18 height, +0x1C dataSize,
    //   +0x20 flags/filterFlags, +0x24 float lodBias, +0x29 mipsMinusOne, +0x2C formatCode,
    //   +0x2D alphaKind (0 opaque, 1 alpha-test, 2 alpha-blend), +0x30 32-bit palette pointer.
    alignas(16) uint8_t record[kRecordBytes] = {};
    uint32_t linkId = 0;
    uint32_t nameHash = 0;
    uint32_t handle = 0;
    uint8_t* pixels = nullptr;
    uint32_t pixelSize = 0;
    uint8_t* palette = nullptr;
    uint32_t paletteSize = 0;

    ~LoadedBitmap();

    EngineBitmap* asEngineBitmap() { return reinterpret_cast<EngineBitmap*>(record); }
    const EngineBitmap* asEngineBitmap() const { return reinterpret_cast<const EngineBitmap*>(record); }

    int16_t slot() const
    {
        int16_t s = -1;
        memcpy(&s, record + 0x10, 2);
        return s;
    }
    uint16_t kind() const
    {
        uint16_t v = 0;
        memcpy(&v, record + 0x12, 2);
        return v;
    }
    int32_t width() const
    {
        int32_t v = 0;
        memcpy(&v, record + 0x14, 4);
        return v;
    }
    int32_t height() const
    {
        int32_t v = 0;
        memcpy(&v, record + 0x18, 4);
        return v;
    }
    int32_t dataSize() const
    {
        int32_t v = 0;
        memcpy(&v, record + 0x1C, 4);
        return v;
    }
    uint32_t flags() const
    {
        uint32_t v = 0;
        memcpy(&v, record + 0x20, 4);
        return v;
    }
    uint8_t filterFlags() const { return record[0x20]; }
    float lodBias() const
    {
        float v = 0.0f;
        memcpy(&v, record + 0x24, 4);
        return v;
    }
    uint8_t mipsMinusOne() const { return record[0x29]; }
    uint8_t formatCode() const { return record[0x2C]; }
    uint8_t alphaKind() const { return record[0x2D]; }
};

// Host + Vita validation helper wrapping fuelgx::bitmap::ReadBitmapView + PlanTexture against LoadedBitmap's pixel slice.
bool ValidateBitmapTexturePlan(const LoadedBitmap& bm, TextureCreateDesc* outDesc = nullptr,
                               uint32_t* outSourceBytes = nullptr, const char** outWhy = nullptr);

struct LoadedMaterial
{
    static constexpr uint32_t kRecordBytes = 0xC0u;
    static constexpr uint32_t kTextureSlots = 9u;

    // Live 32-bit EngineMaterial record layout (0xC0 bytes, 0x00820230 / 0x006DDC50 / 0x00695F70):
    //   +0x04 nameHash, +0x08 selfHandle, +0x0C..+0x93 0x88-byte material parameters (+0x0C diffuse,
    //   +0x18 fade, +0x1C emissive, +0x2C..+0x50 UV transform, +0x44 u16 materialBits, +0x48 u32 flags),
    //   +0x9C..+0xBF 9 resolved 32-bit texture handles.
    alignas(16) uint8_t record[kRecordBytes] = {};
    uint32_t linkId = 0;
    uint32_t nameHash = 0;
    uint32_t handle = 0;
    uint32_t texLinkIds[kTextureSlots] = {};
    uint32_t texHandles[kTextureSlots] = {};

    EngineMaterial* asEngineMaterial() { return reinterpret_cast<EngineMaterial*>(record); }
    const EngineMaterial* asEngineMaterial() const { return reinterpret_cast<const EngineMaterial*>(record); }

    float diffuseR() const { float v; memcpy(&v, record + 0x0C, 4); return v; }
    float diffuseG() const { float v; memcpy(&v, record + 0x10, 4); return v; }
    float diffuseB() const { float v; memcpy(&v, record + 0x14, 4); return v; }
    float fade() const { float v; memcpy(&v, record + 0x18, 4); return v; }
    uint16_t materialBits() const { uint16_t v; memcpy(&v, record + 0x44, 2); return v; }
    uint32_t materialFlags() const { uint32_t v; memcpy(&v, record + 0x48, 4); return v; }
    uint32_t texHandle(uint32_t idx) const { return idx < kTextureSlots ? texHandles[idx] : 0u; }
};

struct LoadedMaterialAnim
{
    struct TexKey
    {
        float time = 0.0f;
        uint32_t texLinkId = 0;
        uint32_t texHandle = 0;
    };

    uint32_t linkId = 0;
    uint32_t nameHash = 0;
    uint32_t handle = 0;
    uint32_t matLinkId = 0;
    uint32_t matHandle = 0;
    float maxTime = 0.0f;
    uint8_t playFlags = 0;
    TexKey* texKeys = nullptr;
    uint32_t texKeyCount = 0;

    ~LoadedMaterialAnim();
};

struct LoadedMaterialObj
{
    struct Entry
    {
        uint32_t nameCrc = 0;
        uint32_t count = 0;
        uint32_t* matLinkIds = nullptr;
        uint32_t* matHandles = nullptr;
    };

    uint32_t linkId = 0;
    uint32_t nameHash = 0;
    uint32_t handle = 0;
    Entry* entries = nullptr;
    uint32_t entryCount = 0;

    ~LoadedMaterialObj();
};

struct LoadedFont
{
    // 28-byte serialized glyph entry in Fonts_Z::Load (0x006979F0):
    //   charKey = big-endian packed UTF-8 bytes as produced by 0x00696ED0.
    struct RawGlyph
    {
        uint32_t charKey = 0;
        uint32_t materialIndex = 0;
        float descentOffset = 0.0f;
        float x0 = 0.0f;
        float y0 = 0.0f;
        float x1 = 0.0f;
        float y1 = 0.0f;
    };

    // Prebuilt renderer FontGlyph[256] page for one atlas Material_Z of Fonts_Z.
    struct Page
    {
        const LoadedMaterial* loadedMaterial = nullptr;
        const EngineMaterial* material = nullptr;
        const LoadedBitmap* bitmap = nullptr;
        FontGlyph glyphs[256] = {};
    };

    uint32_t linkId = 0;
    uint32_t nameHash = 0;
    uint32_t handle = 0;
    RawGlyph* rawGlyphs = nullptr;
    uint32_t rawGlyphCount = 0;
    uint32_t* matLinkIds = nullptr;
    uint32_t* matHandles = nullptr;
    uint32_t materialCount = 0;
    Page* pages = nullptr;
    uint32_t pageCount = 0;

    ~LoadedFont();

    const RawGlyph* FindRawGlyph(uint32_t charKey) const;
    int32_t FindPageForChar(uint8_t latin1Char) const;
};

// Maps a Fonts_Z packed UTF-8 key (0x00696ED0) to a 0..255 Latin-1 byte index, or -1 if outside U+0000..U+00FF.
int DecodeFontCharKeyToLatin1(uint32_t charKey);

// ---- Archive --------------------------------------------------------------------------------------------------------
struct Archive
{
    char version[kBigFileVersionBytes] = {};
    uint32_t headerFlags = 0;
    uint32_t blockCount = 0;
    uint32_t maxEvenBytes = 0;
    uint32_t maxOddBytes = 0;
    uint32_t streamMeta[5] = {}; // +0x720..+0x730 (StreamBigFileLoader_Z)
    uint32_t fileBytes = 0;
    uint32_t accountedFileBytes = 0;
    bool isRetailClassSchema = false; // true for v1.381.* retail class serialization

    BlockDesc blocks[kBigFileMaxBlocks] = {};

    ObjectRecord** objects = nullptr;
    uint32_t objectCount = 0;

    LoadedBitmap** bitmaps = nullptr;
    uint32_t bitmapCount = 0;

    LoadedMaterial** materials = nullptr;
    uint32_t materialCount = 0;

    LoadedMaterialAnim** materialAnims = nullptr;
    uint32_t materialAnimCount = 0;

    LoadedMaterialObj** materialObjs = nullptr;
    uint32_t materialObjCount = 0;

    LoadedFont** fonts = nullptr;
    uint32_t fontCount = 0;

    ~Archive();
};

// ---- Multi-archive ResourceRegistry & EngineHandleResolver ----------------------------------------------------------
class ResourceRegistry
{
public:
    ResourceRegistry() = default;
    ~ResourceRegistry();

    ResourceRegistry(const ResourceRegistry&) = delete;
    ResourceRegistry& operator=(const ResourceRegistry&) = delete;

    void Clear();

    // Loads a .DPC BigFile from disk (`stdio` on host, `sceIo*` on PS Vita) or from a memory buffer,
    // registers handles for every object, decodes known resource classes, and runs EndLoad link resolution
    // across all archives loaded into this registry.
    bool LoadArchiveFromFile(const char* path, const Archive** outArchive = nullptr, const char** outWhy = nullptr);
    bool LoadArchiveFromMemory(const uint8_t* data, size_t size, const Archive** outArchive = nullptr,
                               const char** outWhy = nullptr);

    uint32_t archiveCount() const { return archiveCount_; }
    const Archive* archive(uint32_t idx) const { return idx < archiveCount_ ? archives_[idx] : nullptr; }

    uint32_t totalObjects() const;
    uint32_t totalBitmaps() const;
    uint32_t totalMaterials() const;
    uint32_t totalMaterialAnims() const;
    uint32_t totalMaterialObjs() const;
    uint32_t totalFonts() const;

    // Resolves a 32-bit engine handle ((entry << 8) | tag): returns EngineBitmap*, EngineMaterial*,
    // LoadedMaterialAnim*, LoadedMaterialObj*, LoadedFont*, or ObjectRecord* (nullptr for 0 / invalid / stale tag).
    void* ResolveHandle(uint32_t handle) const;

    // Global link-ID lookup (first loaded archive defining `linkId`, matching ClassManager_Z 0x00773E10).
    uint32_t FindHandleByLinkId(uint32_t linkId) const;

    const LoadedBitmap* FindBitmapByHandle(uint32_t handle) const;
    LoadedBitmap* FindBitmapByHandle(uint32_t handle);
    const LoadedMaterial* FindMaterialByHandle(uint32_t handle) const;
    const LoadedMaterialAnim* FindMaterialAnimByHandle(uint32_t handle) const;
    // Follows either a direct Material_Z handle or a MaterialAnim_Z handle (via matHandle at +0x84) to LoadedMaterial*.
    const LoadedMaterial* ResolveMaterialFromHandle(uint32_t handle) const;

    // Builds a 256-entry FontGlyph table for `font` and `materialIndex` (following 0x0069883D / 0x00851ED0:
    // +0.25f texel bias divided by the resolved Bitmap_Z width/height, advance = x1 - x0, height = y1 - y0).
    bool BuildFontGlyphs(const LoadedFont& font, uint32_t materialIndex, FontGlyph outGlyphs[256],
                         const EngineMaterial** outMaterial = nullptr,
                         const LoadedBitmap** outBitmap = nullptr) const;

    // Static active-registry thunk for fuelgx::SetEngineHandleResolver.
    static void SetActive(const ResourceRegistry* registry);
    static const ResourceRegistry* Active();
    static void* ResolveActiveHandle(uint32_t handle);

private:
    enum class EntryKind : uint8_t
    {
        None = 0,
        RawObject,
        Bitmap,
        Material,
        MaterialAnim,
        MaterialObj,
        Font,
    };

    struct HandleEntry
    {
        void* enginePtr = nullptr; // pointer returned by ResolveHandle (EngineBitmap* / EngineMaterial* / ...)
        void* wrapperPtr = nullptr;
        uint32_t linkId = 0;
        uint32_t archiveIndex = 0;
        uint8_t tag = 0;
        EntryKind kind = EntryKind::None;
    };

    uint32_t AllocateHandle(void* enginePtr, void* wrapperPtr, uint32_t linkId, uint32_t archiveIndex, EntryKind kind);
    uint32_t ResolveLinkForArchive(uint32_t archiveIndex, uint32_t linkId) const;
    void RelinkAll();

    Archive** archives_ = nullptr;
    uint32_t archiveCount_ = 0;
    uint32_t archiveCap_ = 0;

    HandleEntry* handles_ = nullptr;
    uint32_t handleCount_ = 0; // slot 0 is unused sentinel
    uint32_t handleCap_ = 0;
};

// Installs `registry` as the active fuelgx::SetEngineHandleResolver callback (pass nullptr to detach).
inline void BindEngineHandleResolver(const ResourceRegistry* registry)
{
    ResourceRegistry::SetActive(registry);
    SetEngineHandleResolver(registry ? &ResourceRegistry::ResolveActiveHandle : nullptr);
}

} // namespace dpc
} // namespace fuelgx
