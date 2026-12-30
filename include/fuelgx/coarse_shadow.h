// The player's vehicle and driver cast their shadow with fewer triangles (`coarseshadow`): index lists of coarse_mesh.h over the
// vertices they have anyway, made in a thread of their own after the upload. Until they are there, the full mesh casts.
#pragma once

#include <stddef.h>
#include <stdint.h>

namespace fuelgx
{

class Renderer;
struct DpcScene;
struct EngineMesh;
struct GxmUploadedScene;

#ifdef __vita__
// Takes a copy of what it needs of `scene`, from which `target` has just been uploaded. Nothing with `coarseshadow` 0.
void AskCoarseShadow(const DpcScene& scene, GxmUploadedScene* target);
void ForgetCoarseShadow(const GxmUploadedScene* target); // it is released: ReleaseUploadedScene
// Once a picture on the game's thread, before the casters are queued.
void StepCoarseShadow(Renderer* r);
// The mesh that casts for submesh `index`: the coarse one, or its own.
const EngineMesh* CasterMesh(const GxmUploadedScene& scene, size_t index);
#endif

} // namespace fuelgx
