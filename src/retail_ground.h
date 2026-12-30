// Ground queries for the rest of the game: the surface that is drawn, as a function of the world position.
// Safe to call from any thread. Generators that evaluate many points should own a GroundField instead.
#pragma once

#include <memory>
#include <vector>

#include "retail_ground_field.h"

namespace fuelgx
{
namespace retail_ground
{

// The one visible water of the game, for drawing, driving and sound: the height of the water plane over (x, z),
// kNoWater on dry land. Where there is water, `surface` receives the cover behind it (colour and opacity). `distant`
// leaves the rivers out, which only stand in the streamed neighbourhood. `field` keeps the caches of one thread.
float VisibleWater(const GroundWorld& world, GroundField& field, float x, float z, bool distant,
                   GroundSurface* surface);

class Ground
{
public:
    explicit Ground(std::shared_ptr<const GroundWorld> world);

    const std::shared_ptr<const GroundWorld>& World() const { return m_world; }
    uint32_t Id() const { return m_id; } // Never 0, never given twice
    // Height of the 1 m lattice the near ground is drawn with, interpolated (0x0063EA40).
    float Height(float x, float z);
    // For markers and routes anywhere in the world: Height() where the ground around the point is loaded, elsewhere the
    // smooth landscape. Generating the roads and places around a far point takes milliseconds.
    float MarkerHeight(float x, float z);
    // The bare height map, without relief, cliffs, roads and places (0x00445500). The fog is based on it.
    float MapHeight(float x, float z);
    // Any other map of the world (GenWorld binary slot) as it is stored, 0..1.
    float Map(uint32_t slot, float x, float z);
    // Height and upward unit normal from central differences over 1 m (0x0064E130).
    float HeightNormal(float x, float z, Vec3f* normal);
    bool OnRoad(float x, float z);
    // Everything about one point: features under it (flat place, gulch, heap, road) and its cover. Costs a
    // full evaluation; many points should use an own GroundField.
    void Surface(float x, float z, float canopyLight, GroundPoint* point, GroundSurface* surface);

    // What a wheel at (x, y, z) drives on: the SP_* mix of the nearest 1 m lattice point and the water over it
    // (0x006B76A0). Anything more than a metre above the ground stands on something else, which counts as grey tarmac.
    void DriveSurface(float x, float y, float z, float weights[kSurfaceTypeCount], float* waterDepth,
                      GroundColour* colour = nullptr);
    // Unevenness of loose ground felt through the wheels, 0..1 (0x005300F0).
    float MicroNoise(float x, float z);
    // Visible water plane at a point that lies below it.
    // `distant` leaves the rivers out, which only stand in the streamed neighbourhood.
    bool Water(float x, float z, bool distant, float* level);

private:
    struct DriveNode
    {
        int32_t ix = INT32_MIN, iz = INT32_MIN;
        float height = 0.0f;
        float waterLevel = kNoWater;
        float holes = 0.0f; // Depth of the potholes
        GroundColour colour = {0.0f, 0.0f, 0.0f};
        float weights[kSurfaceTypeCount];
    };
    struct Node
    {
        int32_t ix = INT32_MIN, iz = INT32_MIN;
        float y = 0.0f;
        bool onRoad = false;
    };
    const Node& At(int32_t ix, int32_t iz);
    float Interpolate(float x, float z);
    Vec3f Normal(float x, float z);

    static constexpr int32_t kNodeMask = 127; // Two places each: racers 128 m apart share them
    std::shared_ptr<const GroundWorld> m_world;
    const uint32_t m_id;
    GroundLock m_lock;
    GroundField m_field;
    std::vector<Node> m_nodes;
    static constexpr int32_t kDriveMask = 31;
    std::vector<DriveNode> m_driveNodes;
};

} // namespace retail_ground
} // namespace fuelgx
