// What it takes to give textures and buffers to the GPU while something loads (load_turn.h). Written with the turn only.
#pragma once

#include "fuelgx/load_turn.h"

#include <stdint.h>
#ifdef __vita__
#include <psp2/kernel/processmgr.h>
#endif

namespace fuelgx
{
namespace upload_meter
{

struct Sums // since the start; the differences count
{
    uint32_t textures = 0u, textureKiB = 0u, buffers = 0u;
    uint32_t memoryUs = 0u; // room for textures in the graphics memory
    uint32_t copyUs = 0u;   // cleared, swizzled and copied
    uint32_t alphaUs = 0u;  // looked through for the least alpha
    uint32_t bufferUs = 0u; // new vertex and index buffers
    // The same time once more, by what is given: that of the map and of the archives of camps and races
    uint32_t mapTexturesUs = 0u, mapMaterialsUs = 0u, mapMeshesUs = 0u;
    uint32_t archiveTexturesUs = 0u, archiveMaterialsUs = 0u, archiveMeshesUs = 0u, archiveListsUs = 0u;
};
inline Sums sums;

// Adds the time since the last lap to a sum; does nothing while nothing loads.
class Laps
{
public:
    Laps() : on_(load_turn::Active()), last_(on_ ? Now() : 0u) {}
    void To(uint32_t* sum)
    {
        if (!on_)
            return;
        const uint32_t now = Now();
        if (sum)
            *sum += now - last_;
        last_ = now;
    }
    void Skip() { last_ = on_ ? Now() : 0u; }
    bool On() const { return on_; }

private:
    static uint32_t Now()
    {
#ifdef __vita__
        return static_cast<uint32_t>(sceKernelGetProcessTimeWide());
#else
        return 0u;
#endif
    }
    bool on_;
    uint32_t last_;
};

} // namespace upload_meter
} // namespace fuelgx
