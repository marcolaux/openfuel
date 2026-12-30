// fuelgx/vehicle_debris.h
//
// Bolts, rods and plates that fly off when the player's vehicle hits something hard (0x0051ED0A, 0x0052EE60). A piece
// only falls and spins: the original gives it no collision and no drag. docs/VEHICLE_EFFECTS.md
#pragma once

#include <stdint.h>

#include "fuelgx/dpc_mesh.h"
#include "fuelgx/renderer.h"

namespace fuelgx
{

constexpr uint32_t kDebrisKinds = 4u;
// DpcNameId("IT_DYN_GrosBoulon"), "IT_DYN_GrosseTige", "IT_DYN_PetiteTige", "IT_DYN_PetitePlaque" in DATAS/FONTES.DPC
constexpr uint32_t kDebrisNames[kDebrisKinds] = {0x8987B051u, 0x80A019ACu, 0x7D3A8220u, 0x70D4B424u};
constexpr uint32_t kMaxDebris = 64u; // At most 20 a second, none older than 2.14 s

struct DebrisPiece
{
    Vec3f origin = {0.0f, 0.0f, 0.0f}, velocity = origin; // At the launch
    Vec3f spin = origin;                                  // rad/s, constant
    float yaw = 0.0f;                                     // Of the launch
    float age = 0.0f, life = 0.0f;                        // life 0: free
    uint8_t kind = 0u;
};

struct VehicleDebris
{
    DebrisPiece pieces[kMaxDebris];
    uint32_t random = 0x6C078965u;
    uint32_t live = 0u;
};

void ThrowDebris(VehicleDebris* debris, const Vec3f& point, int count);
void StepDebris(VehicleDebris* debris, float dt);

// Mesh space -> world. `centre`: the point of the mesh the piece turns about.
Mat4 DebrisPose(const DebrisPiece& piece, const Vec3f& centre);

// Keeps only the four pieces of the archive.
bool TakeDebrisScene(const DpcScene& archive, DpcScene* out);

#ifdef __vita__
struct GxmVehicleDebris
{
    GxmUploadedScene gpu;
    int32_t submesh[kDebrisKinds] = {-1, -1, -1, -1};
    Vec3f centre[kDebrisKinds] = {};
    float radius[kDebrisKinds] = {};
    bool built = false;
};
bool BuildGxmVehicleDebris(Renderer* r, GxmVehicleDebris* out, const char* archivePath, uint32_t handleBase);
void ReleaseGxmVehicleDebris(Renderer* r, GxmVehicleDebris* pack);
// Leaves out what is behind the camera or smaller than a pixel. Returns the draws.
uint32_t DrawVehicleDebris(Renderer* r, const GxmVehicleDebris& pack, const VehicleDebris& debris, const Vec3f& eye,
                           const Vec3f& forward);
#endif

} // namespace fuelgx
