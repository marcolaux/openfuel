// What one sees of the damage of a vehicle: smoke (0x005CFDA0) and dents (0x005C7760, 0x007CB550). Reads the damage of the simulation, changes nothing in it. No Vita headers.
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr uint32_t kDamageParts = 10u; // kRetailDamageParts: eight around the vehicle, one on top, one for the engine

// ---- Smoke ----

// 0: none, 1: white smoke from 0.6 on, 2: black smoke from 0.85 on, by the worst part.
uint32_t DamageSmokeStage(const float (&damage)[kDamageParts]);

struct DamageSmokeWish
{
    uint32_t vehicle = 0u; // 0: the player
    uint32_t stage = 0u;
    Vec3f at = {0.0f, 0.0f, 0.0f};
    float distance = 0.0f; // from the camera
};

// Few smokes for many vehicles: the player first, then who has one already, then the nearest.
constexpr uint32_t kMaxDamageSmokes = 4u;
struct DamageSmokes
{
    uint32_t vehicle[kMaxDamageSmokes] = {~0u, ~0u, ~0u, ~0u}; // ~0: free
    uint32_t stage[kMaxDamageSmokes] = {};
    Vec3f at[kMaxDamageSmokes] = {};
};
void AssignDamageSmokes(DamageSmokes* s, const DamageSmokeWish* wishes, uint32_t count, uint32_t most);

// ---- Dents ----

// The one mesh of a vehicle that can be dented. Every point carries the offset the artists gave it, for all vertices on it.
struct VehicleDentMesh
{
    struct Point
    {
        int16_t at[3] = {};     // 1/1024 m, chassis at rest
        int16_t offset[3] = {}; // 1/4096 m, space of the mesh
        uint16_t first = 0u, count = 0u; // in `vertices`
    };
    uint32_t meshLinkId = 0u;
    uint32_t vertexBuffer = 0u; // of the packed mesh
    uint32_t vertexCount = 0u;  // of that buffer
    std::vector<Point> points;
    std::vector<uint16_t> vertices;
};

struct VehicleDents
{
    float shown[kDamageParts] = {}; // the damage that the shape stands for
    bool any = false;               // some point is moved
    std::vector<uint8_t> moved;     // by point
};

void ResetVehicleDents(VehicleDents* d);
bool VehicleDentsAreOld(const VehicleDents& d, const float (&damage)[kDamageParts]); // some part differs by more than 0.01

// Where a hit on damage part `part` reaches: a ball in the chassis (0x005C7760).
struct DamageBall
{
    Vec3f center = {0.0f, 0.0f, 0.0f};
    float radius = 0.0f;
};
DamageBall MakeDamageBall(const Vec3f& bodyCenter, const Vec3f& bodyHalf, uint32_t part, float damage);

// Moves the points inside any of the balls to their dented place and all others back; `moved` and `stream` as below.
// True when some point is dented.
bool DentPointsInBalls(const VehicleDentMesh& mesh, const DamageBall* balls, uint32_t count, std::vector<uint8_t>* moved,
                       float* stream);

// Brings the shape up to `damage` once a part has changed by more than 0.01. True when some point has moved.
bool UpdateVehicleDents(const VehicleDentMesh& mesh, const Vec3f& bodyCenter, const Vec3f& bodyHalf,
                        const float (&damage)[kDamageParts], VehicleDents* d);

// Writes the shape. `stream`: three floats for each vertex of the buffer, zero at the start; only vertices that can move are written.
void WriteVehicleDents(const VehicleDentMesh& mesh, const VehicleDents& d, float* stream);

} // namespace fuelgx
