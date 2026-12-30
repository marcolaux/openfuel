// fuelgx/gxm_textures.h
//
// Texture creation entry point of the GXM back end (docs/INTERFACE.md open question 1: renderer.h has no
// "bitmap to GPU texture" virtual). Non-virtual on purpose (docs/BACKEND.md).
//
// A texture lives in a slot of a 16-bit table (0xFFFF = none, as in Renderer::ReleaseTextureSlot). Release it with
// Renderer::ReleaseTextureSlot(slot). Single render thread assumed. Vita only (SDK headers).
#pragma once

#include <stdint.h>

#include "fuelgx/formats.h"

namespace fuelgx
{

constexpr uint16_t kNoTextureSlot = 0xFFFF;

enum class TextureLayout : uint8_t
{
    Auto,     // linear where GXM allows it, swizzled only where required (mip chain, cube, block compressed)
    Swizzled, // force swizzled (power-of-two sizes only); used by the self-test
};

struct TextureCreateDesc
{
    uint8_t engineFormat = 12;   // formats.h kTextureFormats engineCode (bitmap +0x2C)
    uint16_t width = 0;
    uint16_t height = 0;
    uint8_t mipCount = 1;        // levels including level 0
    bool cube = false;           // six square faces
    TextureLayout layout = TextureLayout::Auto;
    // Pixel data in the GXM memory order of the format (for A8R8G8B8 the bytes B,G,R,A: no channel conversion).
    // Rows tightly packed, block-compressed formats as rows of 4x4 blocks. Levels back to back, level 0 first; level
    // l is max(1, w >> l) x max(1, h >> l). For a cube map: six faces (+X, -X, +Y, -Y, +Z, -Z) of LEVEL 0 ONLY, back to
    // back, as the original uploads them (docs/CONVENTIONS_CHECK.md T7); levels above 0 of a cube stay zero, so a cube
    // made from an engine bitmap has mipCount 1. May be null (memory left zeroed).
    const void* pixels = nullptr;
};

// Creates a texture and returns its slot, or kNoTextureSlot (reason logged with the [fuelgx] prefix).
uint16_t CreateTextureSlot(const TextureCreateDesc& desc);

// True if the slot holds a live texture.
bool IsTextureSlotValid(uint16_t slot);

// Frees textures whose release was deferred. ReleaseTextureSlot keeps the memory for a short time because the GPU
// may still read it; call this after sceGxmFinish (or at shutdown) to free everything at once.
void FlushReleasedTextures();
// Waits for the GPU and frees the released textures, vertices and indices at once, which else wait some pictures. Only where no
// picture of the game is shown: at a jump, before the new place asks for memory.
void GiveBackReleased();
int FreeGraphicsMemoryMiB(); // main and video memory together
// The least that was free after a block was taken, and how many were refused, since the last call.
struct GpuMemoryLow
{
    int32_t mainKiB = INT32_MAX, videoKiB = INT32_MAX;
    uint32_t refused = 0u;
};
GpuMemoryLow TakeGpuMemoryLow();

} // namespace fuelgx

namespace fuelgx
{
namespace gxm
{

// Sampler state of one binding, GXM values (formats.h kFilter*, kMipFilter*, kAddr*). It is applied to a copy of the
// slot's SceGxmTexture, so one slot can be bound with different states.
struct SamplerState
{
    uint32_t minFilter = kFilterLinear;
    uint32_t magFilter = kFilterLinear;
    uint32_t mipFilter = kMipFilterDisabled; // ignored (forced off) for a texture with one level
    uint32_t addrU = kAddrRepeat;
    uint32_t addrV = kAddrRepeat;
    int32_t lodBiasRaw = -1; // raw sceGxmTextureSetLodBias argument for the self-test; -1 takes `lodBias`
    float lodBias = 0.0f;    // D3D bias in levels: -1.0 + the bitmap's own bias (T11)
};

// TEST-ONLY HOOK. The original has no such call: the 2D draws sample the texture of the current material
// (docs/CONVENTIONS_CHECK.md D13). The material path is in the back end (SetMaterial, handle resolver, bitmap records,
// gxm_engine.h) but nothing can feed it without the engine; the samples have no engine objects, so they set a slot here.
// While a slot is set it overrides the material lookup for every 2D draw; kNoTextureSlot (the initial state) removes the
// override. `slot` comes from CreateTextureSlot. The setting stays until it is changed. A draw whose slot is no longer
// valid draws nothing (logged once). Needs an initialised renderer.
void Draw2DSetTexture(uint16_t slot, const SamplerState& sampler = SamplerState());

} // namespace gxm
} // namespace fuelgx

#ifdef FUELGX_SELFTEST
// Library-internal self-test (CMake option FUELGX_SELFTEST). Owns its own device, patcher and Cg compiler, so it
// must not run next to a GxmRenderer. Creates one texture per supported format from generated pixels and draws
// them on quads with a private textured Cg program for `frames` frames. Prints "[fuelgx] SELFTEST ..." lines.
// Returns 0 if every texture was created and every frame was drawn, negative otherwise. Says nothing about the
// pixels: tools/check_backend_texture.py reads the window screenshot.
extern "C" int fuelgx_texture_selftest_run(unsigned frames, void (*onFirstFrame)(void));
#endif
