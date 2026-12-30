// Portable (host-testable) part of the uniform upload: state-block storage, register shadow with dirty tracking,
// matrix and clip-space conversion, packing of material / light / fragment constants. No sceGxm call and no
// include of a Vita header in here or in uniform_layout.cpp. Layout data comes from fuelgx/layout.h and formats.h.
// Conventions chosen and unconfirmed points: docs/BACKEND.md.
#pragma once

#include <stdint.h>

#include "fuelgx/formats.h"
#include "fuelgx/layout.h"

namespace fuelgx
{
namespace uniform
{

// ---- matrices (row-major float[16], D3DMATRIX memory layout) -------------------------------------------------
void Transpose4(const float in[16], float out[16]);
// General 4x4 inverse (cofactor form). Returns false (out = identity) when the determinant is below 1e-30.
bool Inverse4(const float in[16], float out[16]);

// Clip-space correction applied to the vertex registers of the projection matrix (c25..c28, a transposed D3D
// matrix: register i is column i of the D3D matrix, so c26 produces clip y, c27 clip z, c28 clip w).
enum class ZClip : uint8_t
{
    ZeroToW,     // D3D: z in [0, w]; leave the row alone
    MinusWToW    // GL style: z' = 2z - w; maps D3D z in [0, w] onto the [-w, w] volume GXM's default viewport expects
};
// Default: z' = 2z - w, no y flip (docs/BACKEND.md: y and winding need no fix-up in Vita3K; z is the choice that
// is right if the hardware clips to [-w, w] and harmless where the emulator does not clip at the near plane).
struct ClipFixup
{
    bool flipY = false;
    ZClip z = ZClip::MinusWToW;
};
// regs: 4 consecutive vec4 (16 floats) = c25..c28.
void ApplyClipFixup(float regs[16], const ClipFixup& f);

// ---- register shadow ----------------------------------------------------------------------------------------
class RegisterFile
{
public:
    RegisterFile() { Reset(); }
    void Reset();
    // Copies `count` vec4 to registers first..; a register is marked dirty only when its value changed. Returns the
    // number of registers that changed. Out-of-range writes are clipped; returns 0 for first < 0.
    int Write(int first, int count, const float* src);
    bool IsDirty(int reg) const;
    bool AnyDirty(int first, int count) const;
    bool AnyDirty(uint64_t blocks) const; // in the registers 4 i..4 i + 3 of any bit i
    // Lowest dirty register and the count up to the highest dirty one; false when nothing is dirty.
    bool DirtySpan(int* first, int* count) const;
    void ClearDirty();
    const float* Data() const { return regs_; }
    float* MutableData() { return regs_; } // no dirty marking: use only for scratch
    const float* Reg(int r) const { return regs_ + 4 * r; }

private:
    float regs_[kVertexRegisterCount * 4];
    uint64_t dirty_[kVertexRegisterCount / 64];
};

// ---- state blocks -------------------------------------------------------------------------------------------
// A block is what Renderer::AcquireStateBlock returns: raw 16-byte aligned memory, the engine writes fields by
// offset, the register data of the slot starts at +0x10 (layout.h kVertexSlots count vec4). Bookkeeping lives
// outside the block, bytes 0..0x0F are padding.
constexpr uint32_t kBlockHeaderBytes = 0x10;
// Room for the slot's vertex registers, or its fragment-side block when larger (slot 6: 17 vec4, slot 11: 8, slot 32: 6).
constexpr uint32_t BlockVec4Count(int slot)
{
    if (slot == 6) return 17u;
    if (slot == 11) return 8u;
    if (slot == 32) return 6u;
    return kVertexSlots[slot].count > 0 ? static_cast<uint32_t>(kVertexSlots[slot].count) : 1u;
}
constexpr uint32_t BlockBytes(int slot)
{
    return kBlockHeaderBytes + 16u * BlockVec4Count(slot);
}
constexpr uint32_t BlockOffset(int slot)
{
    uint32_t o = 0;
    for (int i = 0; i < slot; ++i) o += BlockBytes(i);
    return o;
}
constexpr uint32_t kAllBlocksBytes = BlockOffset(kStateSlotCount);
// The same as a table for run-time slots (every block access needs it).
struct BlockOffsetTable
{
    uint32_t at[kStateSlotCount] = {};
    constexpr BlockOffsetTable()
    {
        for (int i = 0; i < kStateSlotCount; ++i) at[i] = BlockOffset(i);
    }
};
inline constexpr BlockOffsetTable kBlockOffsets;

class StateBlockSet
{
public:
    StateBlockSet() { Reset(); }
    void Reset();
    // Marks the slot valid and dirty and returns the block; nullptr for slot >= 36. Contents are not cleared
    // (recycled pool memory in the original).
    uint8_t* Acquire(uint32_t slot);
    bool IsValid(uint32_t slot) const { return slot < kStateSlotCount && ((valid_ >> slot) & 1u); }
    void Invalidate(uint32_t slot);
    // Block base (or nullptr when invalid); data(slot) = base + 0x10.
    const uint8_t* Block(uint32_t slot) const;
    const float* Data(uint32_t slot) const;
    // Original 0x00856230: every other valid slot whose register range overlaps this one becomes invalid.
    // Returns how many were dropped.
    int ReleaseOverlapping(uint32_t slot);
    // Copies every valid, dirty slot with registers into the register file (slot order) and clears the dirty bits.
    // Returns the number of slots copied.
    int Flush(RegisterFile& rf);
    uint64_t DirtyMask() const { return dirty_; }
    uint64_t ValidMask() const { return valid_; }
    // Defaults before game code writes a slot (RENDERER_NOTES "What the engine-side helpers add"): slots 7, 13, 14, 15.
    // g1, g2: the two globals 0x00A7D368 / 0x00A7D364; their values are not known (callers pass what they have).
    void InitDefaults(float g1, float g2);

private:
    alignas(16) uint8_t storage_[kAllBlocksBytes];
    uint64_t valid_ = 0, dirty_ = 0;
};

// ---- material and lights (offsets are those of the decompiled slot 43 and helper 0x0084F240) -----------------
// src: engine material record. block: base of the slot-13 block. Copies as in 0x0084F470 (bit copies of dwords).
void PackMaterial(const uint8_t* src, uint8_t* block13, uint32_t materialFlags);
// Value of the fog switch (slot 15 data vec4 1, w): 0 when the material has blend flags 0x3000, else 1.
constexpr float FogSwitchFromMaterialFlags(uint32_t materialFlags) { return (materialFlags & 0x3000u) ? 0.0f : 1.0f; }
// src: engine light object, data: its data block (*(src+0x4C) + 0x60), block: base of slot 23 + i.
// useLightFlags = (renderer +0xD3C != 0): the two switches then come from the light's flags; else both are 1.
void PackOmniLight(const uint8_t* src, const uint8_t* data, uint8_t* block, bool useLightFlags);

// ---- view / object matrix writers (slots 2, 3, 12) ----------------------------------------------------------
// 0x0084F980: block 3 data = transpose(m). Original D3D matrix kept; clip fix-up is applied to the registers later.
void WriteProjection(uint8_t* block3, const float m[16]);
// 0x0084FA20: block 2: matrix = transpose(inverse(m with translation row zeroed)), vector (+0x50) = (m41, m42, m43, 0).
void WriteView(uint8_t* block2, const float m[16]);
// 0x0084FAD0: block 12 matrix = transpose(m); then translation row -= camera origin (view block +0x50 xyz).
// view2 may be null (nothing subtracted).
void WriteObject(uint8_t* block12, const float m[16], const uint8_t* view2);

// ---- fragment uniforms --------------------------------------------------------------------------------------
// Dense block: the 99 vec4 of kFragmentFields in table order, then one vec4 alpha test, then one vec4 colour correction.
constexpr int kAlphaTestVec4Index = 99;
constexpr int kColorCorrectionVec4Index = 100;
constexpr int kFragmentBlockVec4 = 101;
static_assert(FragmentUniformVec4Total() == kAlphaTestVec4Index, "fragment field total changed");

// Values of the engine globals 0x00A7D368 (g1, frame step in seconds) and 0x00A7D364 (g2, elapsed time) at start-up
// (CONVENTIONS_CHECK.md S8: g1 = 0.02 stored by 0x00688A20 and EngineMain; g2 = 0.0 by the x87 stack balance of
// 0x00688A20, the -1.0 loaded there goes to 0x00A7C91C / 0x00A7C920; the main loop then adds the step to g2 every
// iteration, 0x00688F6E..0x00688F8E).
constexpr float kDefaultGlobalG1 = 0.02f;
constexpr float kDefaultGlobalG2 = 0.0f;

// Renderer-sourced constants of fields 0x284 and 0x288 as SetupViewport (viewport 0) writes them:
// 0x284 = {1 / (b - a), -a / (b - a), c, d}, 0x288 = {e, 0, 0, 0}, with a = renderer +0x1148, b = +0x114C, c = +0x1150,
// e = +0x1154 and d = the viewport's camera field +0x1DC. out0 / out1: one vec4 each.
void ViewportDerivedConstants(float a, float b, float c, float d, float e, float out0[4], float out1[4]);
// Constructor defaults of those renderer floats (asm 0x0064FF38..0x0064FF74): a = 0, b = 1, c = 6, e = 0.95; d is camera
// state and unknown, 0 here.
constexpr float kDefaultViewportA = 0.0f, kDefaultViewportB = 1.0f, kDefaultViewportC = 6.0f, kDefaultViewportD = 0.0f,
                kDefaultViewportE = 0.95f;

// What a shadow leaves of the gloss of paint with a cube map (scat_mesh.phl): `specular *= shadow * .5 + .5`, then
// `cubemapInfluence *= shadow * .33 + .67`. `lit`: 0 in full shade. The highlight itself goes with the sun's colour.
inline float GlossInShade(float lit) { return (0.5f + 0.5f * lit) * (0.67f + 0.33f * lit); }

struct FragmentExtras
{
    FragmentExtras()
    {
        ViewportDerivedConstants(kDefaultViewportA, kDefaultViewportB, kDefaultViewportC, kDefaultViewportD,
                                 kDefaultViewportE, rendererConst[1], rendererConst[2]);
    }
    float globalPair[2] = {kDefaultGlobalG1, kDefaultGlobalG2}; // field 0x250: g1, g2
    // fields 0x25C, 0x284, 0x288 (renderer +0x3C61C + 0x588 / 0x598 / 0x5A8). 0x25C is {5000, 1, 0.5, 1} written once at
    // render-target creation (0x00837010); 0x284 / 0x288 are filled by the constructor from the viewport defaults.
    float rendererConst[3][4] = {{5000.0f, 1.0f, 0.5f, 1.0f}, {}, {}};
    float rendererBlock[16][4] = {};    // field 0x264 (renderer +0x3C61C + 0x488; filled per post-process pass, not modelled)
    float shadowSliceDist[4] = {17.5f, 77.5f, 315.0f, 1600.0f}; // field 0x258, constant at 0x00A05240 in the original
    AlphaTestUniform alphaTest = {0, static_cast<float>(D3dCmp::Greater), 0, 0};
    float sunShare = 1.0f; // field 0x23C: what hills and large buildings leave of the sun for this object (the port's own)
    float glossShare = 1.0f; // field 0x224, specular colour: what they leave of highlights and mirrored sky (GlossInShade)
    float colorCorrection[3] = {0, 1, 1}; // A (offset), B (contrast), C (gamma)
    // The vertex upload maps clip z to 2 z - w (ZClip::MinusWToW): field 0x220 then inverts that projection, so it
    // takes the depth 2 d - 1 that the translated texDepth2D returns.
    bool depthNdcSigned = false;
};

// Colour-correction vector for the post pass: (offset a clamped 0..0.5, contrast b clamped 0.5..2, 1 / gamma c
// clamped 0.5..6, 0), the same clamps as 0x00843A00 (which builds a gamma ramp, not a shader constant).
void ColorCorrectionVector(const float abc[3], float out[4]);

// ---- post-processing sample offset / weight kernels (ps+0x264, gSampleOffsetWeight, 16 vec4) -----------------
// 0x007A9150 (D3DTnL_Renderer_F3.cpp): writes n = ceil(sigma * 4) (clamped to maxCount) one-sided Gaussian
// weights w[i] = exp(-i*i / (2*sigma*sigma)), i = 0..n-1, normalised to sum 1. Returns n (0 for sigma <= 0).
int ComputeGaussianWeights(float* weights, int maxCount, float sigma);

// 0x00657450 (D3DTnL_Renderer_Y2.cpp): 11-tap bloom blur kernel. offsets[k][0] = (k - 6.5) / 128 for k = 0..10
// (other components zeroed), weights[5 +- i] = exp(-i*i / 18) * (scale / sqrt(18*pi)) normalised to sum 1
// (taps 11..15 zeroed). Returns 11 on valid scale > 0, else 0 (outputs zeroed).
int ComputeBlurKernel11(float offsets[16][4], float weights[16], float scale);

enum class BlurPassDir : uint8_t
{
    Horizontal, // (1, 0), 15 taps (pass 1 in 0x008562C0, scale 1.75)
    Vertical,   // (0, 1), 11 taps (pass 2, scale 1.75)
    Diag3,      // (3, 3), 11 taps (pass 3, scale 1.1)
    Diag6,      // (6, 6), 11 taps (pass 4, scale 1.1)
    AntiDiag3,  // (-3, 3), 11 taps (pass 5, scale 1.1)
    AntiDiag6,  // (-6, 6), 11 taps (pass 6, scale 1.1)
};

// Packs 0x00657450 offsets and weights into the 16 x float4 block at renderer + 0x3CAA4 (ps+0x264):
// out[i] = { offsets[i][0] * dirX, offsets[i][0] * dirY, weights[i], 0 } for i < tapCount, rest zero.
void BuildGaussianSampleBlock(float out[16][4], float scale, float dirX, float dirY, int tapCount = 11);
void BuildGaussianSampleBlock(float out[16][4], BlurPassDir dir);

// 0x006575F0 (D3DTnL_Renderer_Y2.cpp): four half-texel offsets for a 2x2 box downsample:
// out[0..3] = {(+-0.5/width, +-0.5/height, 0.25, 0)}, out[4..15] = 0.
void BuildTexelSizeSampleBlock(float out[16][4], uint32_t width, uint32_t height);

// 0x00657690 (D3DTnL_Renderer_Z1.cpp): 8-tap geometric-decay motion blur weights in out[0..7][2]:
// out[k][2] = decay^k / (1 + decay + ... + decay^7), all other components and taps 8..15 zero.
void BuildMotionBlurSampleBlock(float out[16][4], float decay);

// Packs `.xyz` of up to min(arraySize, vec4Count) consecutive vec4 into tightly packed float3[n] (outCap floats).
// Used by PackGameUniform (GameUniformShape::Vec3PerElement) for gSampleOffsetWeight (float3[16]).
uint32_t PackVec3PerElement(const float* srcVec4, uint32_t vec4Count, uint32_t arraySize, float* out, uint32_t outCap);

// Out: kFragmentBlockVec4 * 4 floats. The buffer is persistent: a field whose source state block is invalid is left as it
// was (the original skips the upload when a slot pointer is null, so the device keeps the last constants; CONVENTIONS_CHECK
// S10), so the caller zero-initialises it once and keeps it between calls. Exceptions: the light list (field 0x240) is
// zeroed first and filled up to the first invalid light, because no technique selection by light count exists here; the
// alpha-test and colour-correction vec4 are always written.
void GatherFragmentUniforms(const StateBlockSet& blocks, const FragmentExtras& extra, float* out);

// Same as GatherFragmentUniforms, but only updates fields whose bit is set in `fieldMask`:
// bits 0 .. kFragmentFieldCount-1 correspond to kFragmentFields[i],
// bit kFragmentFieldCount = alpha test (kAlphaTestVec4Index),
// bit kFragmentFieldCount + 1 = colour correction (kColorCorrectionVec4Index).
void GatherFragmentUniformsMasked(const StateBlockSet& blocks, const FragmentExtras& extra, float* out,
                                  uint64_t fieldMask);

// Bitmask of state slots (0..35) read when gathering kFragmentFields[fieldIndex], or 0 for constants/extras.
uint64_t FragmentFieldSlotMask(int fieldIndex);
// True if kFragmentFields[fieldIndex] (or alpha-test / colour-correction extras) reads from FragmentExtras.
bool FragmentFieldReadsExtras(int fieldIndex);
// Index in kFragmentFields covering dense vec4 index `vec4`, or -1 if out of range.
int FragmentFieldIndexForVec4(int vec4);

}  // namespace uniform
}  // namespace fuelgx
