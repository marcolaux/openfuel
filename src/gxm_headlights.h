#pragma once
// Internal interface between the headlights and the renderer.
#include <psp2/gxm.h>

#include <stdint.h>

namespace fuelgx
{
namespace gxm
{
constexpr int kPassHeadlight = 0x100; // TargetDescriptor::passOverride of the light target: its own fragment program

void HeadlightInit(SceGxmShaderPatcher* patcher);
void HeadlightTerm(SceGxmShaderPatcher* patcher);
// Sets the fragment program and its uniforms for a draw into the light target. nullptr: keep what is set.
SceGxmFragmentProgram* BindHeadlightProgram(SceGxmContext* ctx, const SceGxmProgram* vertexProgram);
// The texture read as sLightBuffer by draws into the main scene; kNoTextureSlot: black, as by day.
void SetLightBufferSlot(uint16_t slot);
// false: the present settings draw ground and objects with shaders that never read sLightBuffer (src/fast_shaders).
bool SceneReadsLightBuffer();
// true: ground or objects are drawn with fast pairs, whose night forms take the headlights per vertex.
bool SceneHasFastHeadlights();
void SetFastHeadlights(bool on); // until the end of the frame
} // namespace gxm
} // namespace fuelgx
