#pragma once
// The tiles of ground and plants with ArenaWatch (tunable "arenacheck", a test aid): every write of a new tile is checked against
// the draws of the pictures that may still be on their way. A hit is a line "FAIL".

#include "arena_watch.h"
#include "fuelgx/gxm_buffers.h"
#include "fuelgx/submit_ahead.h"
#include "fuelgx/tunable.h"
#include "gxm_internal.h"

namespace fuelgx
{
namespace
{

tune::Tunable gArenaCheck("arenacheck", 0); // 1: check; 2: ranges are used again at once, so that the check must complain

template <uint32_t N> void NoteArenaDraw(ArenaWatch<N>* watch, uint32_t frame, const EngineMesh& mesh)
{
    if (gArenaCheck.get() > 0)
        watch->Note(frame, mesh.stream0, static_cast<const uint16_t*>(gxm::IndexBufferGpuData(mesh.indices)) + mesh.startIndex,
                    mesh.primCount * 3u, static_cast<uint32_t>(mesh.baseVertexIndex));
}

template <uint32_t N>
void CheckArenaWrite(ArenaWatch<N>* watch, const char* what, uint32_t frame, const VertexBuffer* buffer, uint32_t first, uint32_t count)
{
    if (gArenaCheck.get() <= 0)
        return;
    static uint32_t during = 0u;
    during += SubmitRunning() ? 1u : 0u;
    const uint32_t readers = watch->Readers(frame, buffer, first, count);
    if (readers > 0u && watch->hits <= 20u)
        FUELGX_LOG("FAIL arenacheck %s: picture %u writes %u vertices that %u pictures read\n", what, static_cast<unsigned>(frame),
                   static_cast<unsigned>(count), static_cast<unsigned>(readers));
    if (watch->writes % 100u == 0u)
        FUELGX_LOG("arenacheck %s: %u writes, %u of them while the submit thread worked, %u read by a picture, %u million indices looked through\n", what,
                   static_cast<unsigned>(watch->writes), static_cast<unsigned>(during), static_cast<unsigned>(watch->hits), static_cast<unsigned>(watch->looked / 1000000u));
}

} // namespace
} // namespace fuelgx
