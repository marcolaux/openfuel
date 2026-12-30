// Private header for src/gxm_postfx.cpp (hooked by QueueInit / QueueTerm / RunQueues in gxm_queue.cpp).
#pragma once

#include <psp2/gxm.h>
#include <stdint.h>

#include "fuelgx/gxm_postfx.h"

namespace fuelgx
{
class GxmRenderer;

namespace gxm
{

void PostFxInit(GxmRenderer* owner, SceGxmShaderPatcher* patcher);
void PostFxTerm(SceGxmShaderPatcher* patcher);

// Applies 0x008562C0 stencil enter/leave state transitions (kind 0x0E: 0x00877090 / 0x00877150).
void PostFxOnKindChange(GxmRenderer& r, uint8_t newKind, uint8_t oldKind, bool sceneOpen);

// Records screen-copy completion counters (+0x3C4F0 for kind 0x10, +0x3C4F5 for kinds 0x15/0x16/0x17).
void PostFxNoteScreenCopy(uint8_t triggerKind);

} // namespace gxm
} // namespace fuelgx
