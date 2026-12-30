// fuelgx/gxm_buffers.h -- public, non-virtual side of the buffer and quad-pool code of the GXM back end.
//
// The renderer interface has no Lock / Unlock for vertex and index buffers: in the original they are virtuals of the
// buffer wrapper (D3DTnL_VertexBuffer_Z, slot 1 = Lock, slot 3 = Unlock; docs/INTERFACE.md "Buffer wrapper interface"),
// not of the renderer. These functions are the stand-in, like gxm_textures.h is for textures.
#pragma once

#include <stdint.h>

#include "fuelgx/gxm_backend.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{
namespace gxm
{

// D3DLOCK_* values of the original's Lock(offset, size, &data, flags) (inference: the wrapper passes them to Direct3D).
constexpr uint32_t kLockReadOnly = 0x00000010;
constexpr uint32_t kLockNoOverwrite = 0x00001000; // caller promises not to touch data the GPU may still read: never renamed
constexpr uint32_t kLockDiscard = 0x00002000;     // old contents not needed: a rename does not copy them

// Lock the range [offset, offset + size) (size 0 = to the end, as the original's Lock(0, 0, ...)). Returns a CPU
// pointer to the data or nullptr (buffer already locked, range outside the buffer, out of memory). If the buffer was
// referenced by a scene that the GPU may still be executing (see NoteVertexBufferUse) and the lock is neither
// read-only nor no-overwrite, the buffer is RENAMED first: new GPU memory, old contents copied unless kLockDiscard,
// old memory freed after FUELGX_DISPLAY_BUFFERS frames. The pointer returned by an earlier lock is then stale.
void* LockVertexBuffer(VertexBuffer* b, uint32_t offset, uint32_t size, uint32_t flags);
void UnlockVertexBuffer(VertexBuffer* b);
void* LockIndexBuffer(IndexBuffer* b, uint32_t offset, uint32_t size, uint32_t flags);
void UnlockIndexBuffer(IndexBuffer* b);

// Records that the current scene reads the buffer (a draw that uses it must call this). The back end has no consumer
// of buffer objects yet (EnqueueDrawItem is a stub); the call exists so that the renaming rule above is testable now.
void NoteVertexBufferUse(VertexBuffer* b);
void NoteIndexBufferUse(IndexBuffer* b);

// Current GPU address of the buffer's data (changes when the buffer is renamed), nullptr for a null buffer.
const void* VertexBufferGpuData(const VertexBuffer* b);
const void* IndexBufferGpuData(const IndexBuffer* b);
// Converts D3DCOLOR (BGRA -> RGBA) elements of `stream` in vertex declaration `decl` once after each write lock.
// Returns true if elements were converted by this call, false if already converted or not applicable.
bool EnsureVertexBufferD3dColorSwapped(VertexBuffer* b, int decl, int stream = 0);
// Says that all D3DCOLOR elements of `stream` were written in R, G, B, A order, so they are not converted on the next draw.
void MarkVertexBufferD3dColorSwapped(VertexBuffer* b, int decl, int stream = 0);
// Writes vertices of `decl` (stream 0, D3DCOLOR in R, G, B, A order) to a range that no picture reads any more. Does not wait for
// the submit thread: what that thread reads of the buffer stays as it is. Needs MarkVertexBufferD3dColorSwapped right after the
// buffer is made; without it the first write takes a lock, waits and says FAIL.
bool WriteUnusedVertices(VertexBuffer* b, uint32_t offset, const void* vertices, uint32_t bytes, int decl);
// How many times the buffer has been renamed since it was created.
uint32_t VertexBufferRenameCount(const VertexBuffer* b);
uint32_t IndexBufferRenameCount(const IndexBuffer* b);

// Which of kFrameSets buffers this picture writes: the GPU is through with it, so a lock need not rename it.
uint32_t FrameSet();

// Memory of renamed buffers that is waiting for its release frame.
uint32_t DeferredBufferBlocks();

constexpr uint32_t kQuadPoolSets = FUELGX_DISPLAY_BUFFERS;

struct QuadPoolStats
{
    uint32_t sets;                       // number of per-frame sets
    uint32_t buffers[kQuadPoolSets];     // 0x50000-byte vertex buffers allocated per set
    uint32_t capacity[kQuadPoolSets];    // size of the buffer-pointer array per set (TrimPools shrinks it to `buffers`)
    uint32_t recordsHighWater;           // most records one frame has reserved
    uint32_t bytesAllocated;             // GPU memory of the vertex buffers and the two index lists
    uint32_t trimCalls;
};
void GetQuadPoolStats(QuadPoolStats* out);

} // namespace gxm
} // namespace fuelgx
