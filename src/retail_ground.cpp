#include "retail_ground.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <utility>

namespace fuelgx
{
namespace retail_ground
{

static std::atomic<uint32_t> s_lastGround{0u};

Ground::Ground(std::shared_ptr<const GroundWorld> world)
    : m_world(std::move(world)), m_id(++s_lastGround), m_field(m_world.get()),
      m_nodes(static_cast<size_t>(kNodeMask + 1) * (kNodeMask + 1) * 2u),
      m_driveNodes(static_cast<size_t>(kDriveMask + 1) * (kDriveMask + 1))
{
}

const Ground::Node& Ground::At(int32_t ix, int32_t iz)
{
    Node* const pair = &m_nodes[static_cast<size_t>((iz & kNodeMask) * (kNodeMask + 1) + (ix & kNodeMask)) * 2u];
    Node& node = pair[0]; // The one asked for last
    if (node.ix != ix || node.iz != iz)
    {
        std::swap(pair[0], pair[1]);
        if (node.ix == ix && node.iz == iz)
            return node;
        GroundPoint point;
        m_field.Evaluate(static_cast<float>(ix), static_cast<float>(iz), &point);
        node.ix = ix;
        node.iz = iz;
        node.y = point.height;
        node.onRoad = point.onRoad;
    }
    return node;
}

float Ground::Interpolate(float x, float z)
{
    const int32_t ix = FloorToInt(x), iz = FloorToInt(z);
    const float fx = x - static_cast<float>(ix), fz = z - static_cast<float>(iz);
    // Collision and normals ask for lattice points, which need no neighbours; evaluating those is what costs
    const auto row = [&](int32_t z0)
    {
        const float a = At(ix, z0).y;
        return fx == 0.0f ? a : Lerp(a, At(ix + 1, z0).y, fx);
    };
    const float a = row(iz);
    return fz == 0.0f ? a : Lerp(a, row(iz + 1), fz);
}

float Ground::Height(float x, float z)
{
    m_lock.Lock();
    const float y = Interpolate(x, z);
    m_lock.Unlock();
    return y;
}

float Ground::MarkerHeight(float x, float z)
{
    if (m_world->FormsLoaded(x, z) && m_world->FormsLoaded(x + 1.0f, z + 1.0f))
        return Height(x, z);
    GroundPoint point;
    m_lock.Lock();
    m_field.EvaluateDistant(x, z, &point);
    m_lock.Unlock();
    return point.height;
}

float Ground::MapHeight(float x, float z)
{
    m_lock.Lock();
    const float y = m_field.Map(0, x, z);
    m_lock.Unlock();
    return y;
}

float Ground::Map(uint32_t slot, float x, float z)
{
    m_lock.Lock();
    const float v = m_field.Map(slot, x, z);
    m_lock.Unlock();
    return v;
}

Vec3f Ground::Normal(float x, float z)
{
    const float dx = Interpolate(x - 1.0f, z) - Interpolate(x + 1.0f, z);
    const float dz = Interpolate(x, z - 1.0f) - Interpolate(x, z + 1.0f);
    const float inv = 1.0f / std::sqrt(dx * dx + dz * dz + 4.0f);
    return {dx * inv, 2.0f * inv, dz * inv};
}

float Ground::HeightNormal(float x, float z, Vec3f* normal)
{
    m_lock.Lock();
    const float y = Interpolate(x, z);
    *normal = Normal(x, z);
    m_lock.Unlock();
    return y;
}

bool Ground::OnRoad(float x, float z)
{
    m_lock.Lock();
    const bool on = At(FloorToInt(x + 0.5f), FloorToInt(z + 0.5f)).onRoad;
    m_lock.Unlock();
    return on;
}

void Ground::Surface(float x, float z, float canopyLight, GroundPoint* point, GroundSurface* surface)
{
    m_lock.Lock();
    m_field.Evaluate(x, z, point);
    m_field.Surface(*point, Normal(x, z), canopyLight, surface);
    m_lock.Unlock();
}

void Ground::DriveSurface(float x, float y, float z, float weights[kSurfaceTypeCount], float* waterDepth,
                          GroundColour* colour)
{
    const int32_t ix = FloorToInt(x + 0.5f), iz = FloorToInt(z + 0.5f);
    m_lock.Lock();
    DriveNode& node = m_driveNodes[static_cast<size_t>((iz & kDriveMask) * (kDriveMask + 1) + (ix & kDriveMask))];
    if (node.ix != ix || node.iz != iz)
    {
        const float px = static_cast<float>(ix), pz = static_cast<float>(iz);
        GroundPoint point;
        GroundSurface surface;
        m_field.Evaluate(px, pz, &point);
        m_field.Surface(point, Normal(px, pz), 1.0f, &surface);
        node.ix = ix;
        node.iz = iz;
        node.height = point.height;
        node.waterLevel = WaterLevel(point, surface);
        node.holes = surface.holes;
        node.colour = surface.mid;
        SurfaceTypes(point, surface, node.weights);
    }
    const bool raised = y > node.height + 1.0f;
    for (uint32_t i = 0; i < kSurfaceTypeCount; ++i)
        weights[i] = raised ? (i == 0u ? 1.0f : 0.0f) : node.weights[i];
    if (colour)
        *colour = raised ? GroundColour{0.5f, 0.5f, 0.5f} : node.colour;
    // Puddles stand in the potholes (0x005C6790)
    *waterDepth = std::max(0.0f, std::max(0.0f, node.waterLevel - y) + std::max(0.0f, node.holes - 0.05f) - 0.01f);
    m_lock.Unlock();
}

float Ground::MicroNoise(float x, float z)
{
    m_lock.Lock();
    const float v = Clamp01(m_field.Plasma(GroundField::kMat066, x, z));
    m_lock.Unlock();
    return v;
}

bool Ground::Water(float x, float z, bool distant, float* level)
{
    GroundSurface surface;
    m_lock.Lock();
    *level = VisibleWater(*m_world, m_field, x, z, distant, &surface);
    m_lock.Unlock();
    return *level != kNoWater;
}

float VisibleWater(const GroundWorld& world, GroundField& field, float x, float z, bool distant,
                   GroundSurface* surface)
{
    if (!world.NearLake(x, z) && (distant || !field.HasGulches(x, z)))
        return kNoWater;
    GroundPoint point;
    if (distant)
        field.EvaluateDistant(x, z, &point);
    else
        field.Evaluate(x, z, &point);
    // The plane lies 2 m or more below the undisturbed level (0x006ACF80): shallower spots cannot show water.
    if (!(point.gulchDepth > 2.0f) && !(world.LakeDepth(x, point.height, z) > 2.0f))
        return kNoWater;
    // The level does not depend on the normal; the colour takes the one of the height map.
    field.Surface(point, point.mapNormal, 1.0f, surface);
    return WaterLevel(point, *surface);
}

} // namespace retail_ground
} // namespace fuelgx
