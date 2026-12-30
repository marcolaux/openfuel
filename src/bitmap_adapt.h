// Portable (host-testable, no SDK call) part of the engine-bitmap path: the partial layout of the engine's bitmap and
// material records as far as docs/CONVENTIONS_CHECK.md T2 / D13 establish it, the plan from a bitmap record to a
// TextureCreateDesc (T1, T3, T5, T7, T8) and the DDS header reader for format code 30. Offsets are those of the 32-bit
// engine records (FD/D3DTnL_Renderer_M6.cpp:365-382, 392-620; W2.cpp:39-44). Fields not listed are unknown.
#pragma once

#include <stdint.h>

#include "fuelgx/gxm_textures.h"

namespace fuelgx
{
namespace bitmap
{

// ---- engine bitmap record ("Bitmap_Z"), partial -----------------------------------------------------------------
constexpr uint32_t kOffNameHash = 0x04;   // u32
constexpr uint32_t kOffData = 0x0C;       // 32-bit pointer to the level data (or the whole DDS file for code 30)
constexpr uint32_t kOffSlot = 0x10;       // i16, texture slot, -1 = none (the back end writes it, as the original)
constexpr uint32_t kOffKind = 0x12;       // u16: 0 = 2D, 2 = cube, others fail
constexpr uint32_t kOffWidth = 0x14;      // i32
constexpr uint32_t kOffHeight = 0x18;     // i32
constexpr uint32_t kOffDataSize = 0x1C;   // i32 bytes of data (read by the original only for DDS)
constexpr uint32_t kOffFilterFlags = 0x20; // u8, bit 4 clear: all three filters are forced to point (T1.cpp:262)
constexpr uint32_t kOffLodBias = 0x24;    // float, added to the D3D mip LOD bias
constexpr uint32_t kOffMipsMinusOne = 0x29; // u8, levels = value + 1
constexpr uint32_t kOffFormat = 0x2C;     // u8 engine format code (formats.h kTextureFormats)
constexpr uint32_t kRecordBytes = 0x30;   // bytes this header reads
// Unknown: +0x28 (u8), virtual 11 = load state (> 2 means not usable; not callable from here).
constexpr uint16_t kKind2D = 0, kKindCube = 2;
constexpr uint8_t kFormatDds = 30, kFormatX8R8G8B8 = 13;
constexpr float kD3dMipLodBias = -1.0f; // renderer +0x1104 + +0x1100 at start-up (T11)

// ---- engine material record ("Material_Z"), partial -------------------------------------------------------------
constexpr uint32_t kMatOffFade = 0x18;        // float, alpha multiplier (blend decision and quad alpha)
constexpr uint32_t kMatOffFlags = 0x48;       // u32: bits 0..4 type, 0x20 blend, 0x1000 / 0x2000 / 0x4000 blend mode, 0x3000 fog
constexpr uint32_t kMatOffTextureHandle0 = 0x9C; // first of the texture handles (+0x9C + 4 * i), 32-bit handles
constexpr uint32_t kMatTypeColorOff = 0x0B;   // type 0xB: colour write off (depth only)
constexpr uint32_t kMatTypeKeepDepth = 0x16;  // type 0x16: a blended draw keeps depth write
constexpr uint32_t kMatFlagBlend = 0x20;
constexpr uint32_t kMatFlagClampU = 0x100, kMatFlagClampV = 0x200, kMatFlagBorderU = 0x400, kMatFlagBorderV = 0x800;

struct BitmapView
{
    uint32_t nameHash;
    uint32_t dataAddr; // 32-bit pointer value
    int16_t slot;
    uint16_t kind;
    int32_t width, height, dataSize;
    float lodBias;
    uint8_t mipsMinusOne;
    uint8_t formatCode;
};
// Reads the fields above from a record (at least kRecordBytes bytes).
void ReadBitmapView(const uint8_t* record, BitmapView* out);

// ---- DDS (format code 30) ----------------------------------------------------------------------------------------
struct DdsInfo
{
    uint32_t width, height, mips;
    uint8_t engineFormat; // formats.h code the texels map to (12 A8R8G8B8, 14 DXT1, 15 DXT3, 16 DXT5)
    uint32_t dataOffset;  // 128
};
// Accepts a plain 2D DDS in DXT1 / DXT3 / DXT5 or 32-bit A8R8G8B8 (masks 00FF0000 0000FF00 000000FF FF000000). Anything else
// (cube, volume, DX10 header, other formats) is refused and `*why` says why.
bool ParseDds(const uint8_t* data, uint32_t size, DdsInfo* out, const char** why);

// ---- plan: bitmap record -> texture creation ------------------------------------------------------------------------
struct TexturePlan
{
    TextureCreateDesc desc;   // pixels left null
    uint32_t pixelOffset = 0; // from the start of the bitmap data
    uint32_t sourceBytes = 0; // bytes read from there
    bool expand24 = false;    // source texels are 3 bytes (B, G, R) per level, expand to 4 with X = 0 (T8)
    float lodBias = 0;        // D3D bias for this bitmap: kD3dMipLodBias + record +0x24 (T11)
};
// `data` / `dataSize`: the level data (needed for DDS only; may be null otherwise). Fails with `*why` for a kind other
// than 0 / 2, a format without a GXM equivalent (codes 24 and unknown ones) or a refused DDS.
bool PlanTexture(const BitmapView& bm, const uint8_t* data, uint32_t dataSize, TexturePlan* out, const char** why);

// Expands 3-byte texels (B, G, R) to 4 bytes (B, G, R, 0).
void Expand24To32(const uint8_t* src, uint32_t texels, uint8_t* dst);

// Tight byte size of one level (w x h) of an engine format; `srcBytesPerTexel` overrides the texel size (3 for X8R8G8B8).
uint32_t LevelBytes(const TextureFormatRow& f, uint32_t w, uint32_t h, uint32_t srcBytesPerTexel = 0);

} // namespace bitmap
} // namespace fuelgx
