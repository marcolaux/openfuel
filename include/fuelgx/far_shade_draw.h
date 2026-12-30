#pragma once
// Keeps the map of far_shade.h around the camera: takes the heights of the drawn ground, a few rows per picture, and the large solid
// objects, lets a thread of its own sweep them and hands the finished map to the shaders (`farshade`).
#include <stdint.h>

#include <memory>

#include "fuelgx/renderer.h"

namespace fuelgx
{
class RetailGroundRenderer;
class RetailVegetationRenderer;
struct PhysicWorldIndex;

struct FarShadeStats
{
    uint32_t maps = 0;         // finished so far
    uint32_t sweepMicros = 0;  // of the last one, in its thread
    uint32_t updateMicros = 0; // of the last Update
    uint32_t objects = 0;      // large ones in the collision index
    uint32_t raised = 0;       // cells they fill in the last map
    uint32_t trees = 0;        // that reach into the last map
};

class FarShadeRenderer
{
public:
    FarShadeRenderer();
    ~FarShadeRenderer();
    FarShadeRenderer(const FarShadeRenderer&) = delete;
    FarShadeRenderer& operator=(const FarShadeRenderer&) = delete;

    // Once per picture after RetailGroundRenderer::Update and FinishSubmit. `toLight`: RetailLight::lightDir. Not `on`: everything lit.
    void Update(const RetailGroundRenderer& ground, const PhysicWorldIndex& objects, const RetailVegetationRenderer& plants,
                const Mat4& cameraWorld, const Mat4& projection, const Vec3f& toLight, bool on);
    void Release(); // the GPU must be through
    const FarShadeStats& Stats() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace fuelgx
