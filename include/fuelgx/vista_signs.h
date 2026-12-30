// fuelgx/vista_signs.h
//
// The sign at a vista point (docs/WORLD_OBJECTS.md, "The signs at vista points"): a post with a flag that hangs rolled up until
// the point is found and waves from then on (0x004ED2D0). One model of USA1.DPC, found by name.
#pragma once

#include <cstdint>
#include <vector>

#include "fuelgx/world_scene.h"

namespace fuelgx
{

constexpr const char* kVistaSignName = "IT_DISCOVERY";
constexpr float kVistaSignReach = 1000.0f; // On the map (0x009DC2B4 is its square)

// Clips of the model, in the order of its Lod_Z (keys 0 and 0x14F)
constexpr uint8_t kVistaClipRolledUp = 0u;
constexpr uint8_t kVistaClipWaving = 1u;

// `ground`: where the post stands. Upright and never turned (0x004FBF10); nothing hits it (0x004FB980).
void AddVistaSign(uint32_t lod, const Vec3f& ground, bool found, std::vector<MovedObjects::Piece>* out);

// In every picture. The sign of a found point thins out in front of a player who comes nearer than 20 m, down to a tenth.
void FadeVistaSigns(uint32_t lod, const Vec3f& player, std::vector<MovedObjects::Piece>* signs);

} // namespace fuelgx
